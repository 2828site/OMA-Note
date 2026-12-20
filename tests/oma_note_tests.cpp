#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPointer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QQmlApplicationEngine>
#include <QScreen>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "desktopnotes.h"
#include "notestore.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

QByteArray readAll(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

QList<QQuickItem *> items(QQuickItem *from, const QString &name) {
    QList<QQuickItem *> found;
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            found.append(child);
        found.append(items(child, name));
    }
    return found;
}

// QTest types only into widgets; a QWindow takes the same key events sent
// directly, with the text a real keyboard would produce.
void typeText(QWindow *window, const QString &text) {
    for (const QChar c : text) {
        Qt::Key key = Qt::Key_unknown;
        Qt::KeyboardModifiers modifiers = Qt::NoModifier;
        if (c.isLetter() && c.unicode() < 128) {
            key = Qt::Key(Qt::Key_A + (c.toLower().unicode() - 'a'));
            if (c.isUpper())
                modifiers = Qt::ShiftModifier;
        } else if (c.isDigit() && c.unicode() < 128) {
            key = Qt::Key(Qt::Key_0 + (c.unicode() - '0'));
        } else if (c == ' ') {
            key = Qt::Key_Space;
        } else if (c == '!') {
            key = Qt::Key_Exclam;
            modifiers = Qt::ShiftModifier;
        }
        const QString characters(c);
        QKeyEvent press(QEvent::KeyPress, key, modifiers, characters);
        QCoreApplication::sendEvent(window, &press);
        QKeyEvent release(QEvent::KeyRelease, key, modifiers, characters);
        QCoreApplication::sendEvent(window, &release);
    }
}

void clickItem(QQuickItem *target) {
    QVERIFY(target);
    QVERIFY(target->window());
    const QPointF center = target->mapToScene(QPointF(target->width() / 2, target->height() / 2));
    QTest::mouseClick(target->window(), Qt::LeftButton, Qt::NoModifier, center.toPoint());
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

QString seedNote(const QString &dataDirectory, const QString &text) {
    NoteStore store(dataDirectory);
    Note note;
    QString error;
    if (!store.create(text, &note, &error))
        return {};
    return note.id;
}

bool openWindow(QQmlApplicationEngine &engine, Translator &translator, Theme &theme, Backend &backend,
                DesktopNotes &desktopNotes, QQuickWindow *&window, QStringList &warnings) {
    QCoreApplication::installTranslator(&translator);
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    QObject::connect(&engine, &QQmlEngine::warnings, [&](const QList<QQmlError> &errors) {
        for (const auto &error : errors)
            warnings << error.toString();
    });
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.rootContext()->setContextProperty("desktopNotes", &desktopNotes);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return false;
    window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    if (!window || !QTest::qWaitForWindowExposed(window))
        return false;
    window->requestActivate();
    if (!QTest::qWaitForWindowActive(window))
        return false;
    desktopNotes.restore();
    return true;
}

struct CliResult {
    int code = -1;
    QString out;
    QString err;
};

CliResult runOmaNote(const QString &dataHome, const QStringList &arguments, const QByteArray &input = {},
                 const QString &homeDirectory = {}) {
    QProcess process;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("XDG_DATA_HOME", dataHome);
    env.insert("LANG", "C");
    env.insert("LC_ALL", "C");
    env.insert("QT_QPA_PLATFORM", "offscreen");
    if (!homeDirectory.isEmpty())
        env.insert("HOME", homeDirectory);
    process.setProcessEnvironment(env);
    process.start(QStringLiteral(OMA_NOTE_BINARY), arguments);
    if (!process.waitForStarted(5000))
        return {-1, {}, "oma-note did not start"};
    if (!input.isEmpty())
        process.write(input);
    process.closeWriteChannel();
    if (!process.waitForFinished(10000)) {
        process.kill();
        process.waitForFinished();
        return {-2, {}, "oma-note timed out"};
    }
    return {process.exitCode(), QString::fromUtf8(process.readAllStandardOutput()),
            QString::fromUtf8(process.readAllStandardError())};
}

QJsonObject parseJson(const QString &text) {
    return QJsonDocument::fromJson(text.toUtf8()).object();
}

QJsonObject firstPin(const QString &dataDirectory) {
    QFile file(dataDirectory + QStringLiteral("/desktop.json"));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object()
        .value(QStringLiteral("notes")).toArray().at(0).toObject();
}

} // namespace

class OmaNoteTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void storeRoundTripsAndDerivesText() {
        QTemporaryDir dir;
        NoteStore store(dir.path());
        QVERIFY(store.load().isEmpty());

        Note note;
        QString error;
        const QString text = QString::fromUtf8("  First   line  \n\nSecond line\nCafé\u00a0third");
        QVERIFY2(store.create(text, &note, &error), qPrintable(error));
        QVERIFY(NoteStore::validId(note.id));
        QVERIFY(QFileInfo::exists(store.notesDirectory() + "/" + note.id + ".txt"));
        QCOMPARE(NoteStore::title(note.text), QString("First line"));
        QCOMPARE(NoteStore::preview(note.text), QString::fromUtf8("Second line Café third"));
        QVERIFY(NoteStore::matches(note.text, "cafe"));
        QVERIFY(NoteStore::matches(note.text, "FIRST third"));
        QVERIFY(!NoteStore::matches(note.text, "first missing"));

        Note loaded;
        QVERIFY2(store.read(note.id, &loaded, &error), qPrintable(error));
        QCOMPARE(loaded.text, text);

        note.text = QString::fromUtf8("Changed\nwith two lines");
        QVERIFY2(store.write(&note, &error), qPrintable(error));
        const QList<Note> all = store.load(&error);
        QCOMPARE(all.size(), 1);
        QCOMPARE(all.first().text, note.text);
        QCOMPARE(NoteStore::title(all.first().text), QString("Changed"));
        QCOMPARE(NoteStore::preview(all.first().text), QString("with two lines"));

        QVERIFY2(store.remove(note.id, &error), qPrintable(error));
        QVERIFY(!store.read(note.id, &loaded, &error));
        QVERIFY(store.load(&error).isEmpty());
        // Removing a note that is already gone is still fine.
        QVERIFY(store.remove(note.id, &error));
    }

    void storeRefusesBadFilesAndBadIds() {
        QTemporaryDir dir;
        NoteStore store(dir.path());
        Note good, bad;
        QString error;
        QVERIFY(seedNote(dir.path(), "Good note").size() == 28);
        QVERIFY(store.create("Another good note", &good, &error));
        QVERIFY(QDir().mkpath(store.notesDirectory()));
        QVERIFY(write(store.notesDirectory() + "/" + NoteStore::newId() + ".txt", QByteArray("bad \xff bytes")));
        QVERIFY(write(store.notesDirectory() + "/notes.txt", "ignored"));

        const QList<Note> loaded = store.load(&error);
        QCOMPARE(loaded.size(), 2);
        QVERIFY(error.contains("not valid UTF-8"));

        QVERIFY(!store.read("../outside", &bad, &error));
        QVERIFY(!store.read("not-an-id", &bad, &error));
        QVERIFY(!NoteStore::validId("../../etc/passwd"));
        Note invalid{};
        invalid.id = "../escape";
        invalid.text = "no";
        QVERIFY(!store.write(&invalid, &error));

        // A regular file where the notes folder should be makes every save fail
        // rather than silently falling back to writing in place.
        QTemporaryDir blocked;
        QVERIFY(write(blocked.path() + "/notes", "not a directory"));
        NoteStore broken(blocked.path());
        QVERIFY(!broken.create("Can't be saved", &bad, &error));
        QVERIFY(!error.isEmpty());
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
        QCOMPARE(theme.textSize(), 12);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void themeFollowsTextSize() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        // The theme's shell settings give a base until the user's override exists.
        QVERIFY(write(dir.path() + "/theme/shell.toml", "[font]\nbase-size = 14\n"));
        Theme theme(dir.path());
        QCOMPARE(theme.textSize(), 14);

        QVERIFY(write(dir.path() + "/shell.toml", "[font]\nbase-size = 16\n"));
        QTRY_COMPARE(theme.textSize(), 16);

        // Only base-size under [font] counts, not another section's key.
        QVERIFY(write(dir.path() + "/shell.toml", "[other]\nbase-size = 30\n[font]\nbase-size = 18\n"));
        QTRY_COMPARE(theme.textSize(), 18);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowStartsOnTheLatestNote() {
        QTemporaryDir dir, data;
        QVERIFY(!seedNote(data.path(), "Older note\nfirst body").isEmpty());
        QTest::qWait(10);
        QVERIFY(!seedNote(data.path(), "Newer note\nsecond body").isEmpty());

        Translator translator(dir.path() + "/language");
        Theme theme(dir.path());
        Backend backend(data.path());
        QQmlApplicationEngine engine;
        DesktopNotes desktopNotes(&engine, &backend);
        QQuickWindow *window = nullptr;
        QStringList warnings;
        QVERIFY(openWindow(engine, translator, theme, backend, desktopNotes, window, warnings));

        QCOMPARE(backend.totalCount(), 2);
        QCOMPARE(backend.currentIndex(), 0);
        QCOMPARE(backend.currentTitle(), QString("Newer note"));
        auto *editor = item(window->contentItem(), "editor");
        QVERIFY(editor);
        QCOMPARE(editor->property("text").toString(), QString("Newer note\nsecond body"));
        QCOMPARE(editor->property("cursorPosition").toInt(), editor->property("length").toInt());
        QVERIFY(editor->hasActiveFocus());
        auto *list = item(window->contentItem(), "noteList");
        QVERIFY(list);
        QCOMPARE(list->property("count").toInt(), 2);
        QCOMPARE(list->property("currentIndex").toInt(), 0);
        auto *status = item(window->contentItem(), "statusLabel");
        QVERIFY(status);
        QCOMPARE(status->property("text").toString(), QString("Saved"));
        QCOMPARE(window->title(), QString("Newer note — OMA Note"));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowTypesAndAutosavesAtomically() {
        QTemporaryDir dir, data;
        Translator translator(dir.path() + "/language");
        Theme theme(dir.path());
        Backend backend(data.path());
        QQmlApplicationEngine engine;
        DesktopNotes desktopNotes(&engine, &backend);
        QQuickWindow *window = nullptr;
        QStringList warnings;
        QVERIFY(openWindow(engine, translator, theme, backend, desktopNotes, window, warnings));

        // A first run opens on an empty draft, ready to type.
        QCOMPARE(backend.totalCount(), 1);
        QCOMPARE(backend.notes().size(), 1);
        QCOMPARE(backend.currentIndex(), 0);
        auto *editor = item(window->contentItem(), "editor");
        QVERIFY(editor);
        QVERIFY(editor->hasActiveFocus());
        QVERIFY(NoteStore(data.path()).load().isEmpty());

        typeText(window, "shopping list");
        QTest::keyClick(window, Qt::Key_Return);
        typeText(window, "Milk and eggs");
        QVERIFY(backend.pending());
        auto *status = item(window->contentItem(), "statusLabel");
        QVERIFY(status);
        QCOMPARE(status->property("text").toString(), QString::fromUtf8("Saving…"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.pending(), 3000);
        QCOMPARE(status->property("text").toString(), QString("Saved"));

        NoteStore store(data.path());
        QList<Note> notes = store.load();
        QCOMPARE(notes.size(), 1);
        QCOMPARE(notes.first().text, QString("shopping list\nMilk and eggs"));
        QCOMPARE(backend.currentTitle(), QString("shopping list"));
        const QVariantMap listed = backend.notes().first().toMap();
        QCOMPARE(listed.value("title").toString(), QString("shopping list"));
        QCOMPARE(listed.value("preview").toString(), QString("Milk and eggs"));
        QCOMPARE(store.load().size(), 1);

        // Non-breaking spaces pasted or typed stay non-breaking on disk.
        QTest::keyClick(window, Qt::Key_Return);
        typeText(window, QString::fromUtf8("Café\u00a0time"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.pending(), 3000);
        notes = store.load();
        QCOMPARE(notes.first().text, QString::fromUtf8("shopping list\nMilk and eggs\nCafé\u00a0time"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowCloseFlushesTextFirst() {
        QTemporaryDir dir, data;
        Translator translator(dir.path() + "/language");
        Theme theme(dir.path());
        Backend backend(data.path());
        QQmlApplicationEngine engine;
        DesktopNotes desktopNotes(&engine, &backend);
        QQuickWindow *window = nullptr;
        QStringList warnings;
        QVERIFY(openWindow(engine, translator, theme, backend, desktopNotes, window, warnings));

        typeText(window, "quick note");
        QVERIFY(backend.pending());
        QTest::keyClick(window, Qt::Key_Q, Qt::ControlModifier);
        QTRY_VERIFY(!window->isVisible());
        QCOMPARE(NoteStore(data.path()).load().first().text, QString("quick note"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowUndoBackToSavedIsClean() {
        QTemporaryDir dir, data;
        Translator translator(dir.path() + "/language");
        Theme theme(dir.path());
        Backend backend(data.path());
        QQmlApplicationEngine engine;
        DesktopNotes desktopNotes(&engine, &backend);
        QQuickWindow *window = nullptr;
        QStringList warnings;
        QVERIFY(openWindow(engine, translator, theme, backend, desktopNotes, window, warnings));
        auto *editor = item(window->contentItem(), "editor");
        QVERIFY(editor);

        typeText(window, "hello");
        QTRY_VERIFY_WITH_TIMEOUT(!backend.pending(), 3000);
        QCOMPARE(NoteStore(data.path()).load().first().text, QString("hello"));
        // A pause longer than TextEdit's undo-grouping interval, so the next
        // keystroke is its own undo step regardless of machine timing.
        QTest::qWait(120);

        typeText(window, "!");
        QCOMPARE(editor->property("text").toString(), QString("hello!"));
        QVERIFY(backend.pending());
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(editor->property("text").toString(), QString("hello"));
        // Back at the saved text, so nothing is waiting to be written.
        QVERIFY(!backend.pending());
        QTest::qWait(700);
        QCOMPARE(NoteStore(data.path()).load().first().text, QString("hello"));
        QVERIFY(backend.flush());

        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(editor->property("text").toString(), QString("hello!"));
        QVERIFY(backend.pending());
        QTRY_VERIFY_WITH_TIMEOUT(!backend.pending(), 3000);
        QCOMPARE(NoteStore(data.path()).load().first().text, QString("hello!"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowCreatesSwitchesAndSearches() {
        QTemporaryDir dir, data;
        QVERIFY(!seedNote(data.path(), "Alpha note\nfirst body").isEmpty());
        QTest::qWait(10);
        QVERIFY(!seedNote(data.path(), "Beta note\nsecond body").isEmpty());

        Translator translator(dir.path() + "/language");
        Theme theme(dir.path());
        Backend backend(data.path());
        QQmlApplicationEngine engine;
        DesktopNotes desktopNotes(&engine, &backend);
        QQuickWindow *window = nullptr;
        QStringList warnings;
        QVERIFY(openWindow(engine, translator, theme, backend, desktopNotes, window, warnings));
        auto *editor = item(window->contentItem(), "editor");
        auto *list = item(window->contentItem(), "noteList");
        auto *search = item(window->contentItem(), "searchField");
        QVERIFY(editor && list && search);

        // Ctrl+N adds a fresh draft above the two saved notes.
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QCOMPARE(backend.totalCount(), 3);
        QCOMPARE(backend.currentIndex(), 0);
        QCOMPARE(editor->property("text").toString(), QString());
        QVERIFY(editor->hasActiveFocus());
        // Pressing it again on an empty note doesn't pile up more untitled notes.
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QCOMPARE(backend.totalCount(), 3);

        typeText(window, "Gamma note");
        QTest::keyClick(window, Qt::Key_Return);
        typeText(window, "third body");
        QTRY_VERIFY_WITH_TIMEOUT(!backend.pending(), 3000);
        QCOMPARE(backend.currentTitle(), QString("Gamma note"));
        QCOMPARE(backend.notes().size(), 3);

        // Alt+Down and Alt+Up move between notes with the editor still focused.
        QTest::keyClick(window, Qt::Key_Down, Qt::AltModifier);
        QTRY_COMPARE(backend.currentIndex(), 1);
        QCOMPARE(backend.currentTitle(), QString("Beta note"));
        QCOMPARE(editor->property("text").toString(), QString("Beta note\nsecond body"));
        QVERIFY(editor->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Up, Qt::AltModifier);
        QTRY_COMPARE(backend.currentIndex(), 0);
        QCOMPARE(backend.currentTitle(), QString("Gamma note"));

        // Ctrl+F searches; a matching current note stays open, and the field keeps focus.
        QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
        QTRY_VERIFY(search->hasActiveFocus());
        typeText(window, "alpha");
        QTRY_COMPARE(backend.query(), QString("alpha"));
        QCOMPARE(backend.notes().size(), 1);
        QCOMPARE(list->property("count").toInt(), 1);
        QCOMPARE(backend.currentIndex(), 0);
        QCOMPARE(backend.currentTitle(), QString("Alpha note"));
        QCOMPARE(editor->property("text").toString(), QString("Alpha note\nfirst body"));
        QVERIFY(search->hasActiveFocus());

        // Escape clears a search and returns to the editor.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(backend.query(), QString());
        QCOMPARE(backend.notes().size(), 3);
        QCOMPARE(backend.currentTitle(), QString("Alpha note"));
        QTRY_COMPARE(backend.currentIndex(), 2);
        QTRY_VERIFY(editor->hasActiveFocus());

        // A search with no matches shows the empty state and its Clear button.
        QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
        QTRY_VERIFY(search->hasActiveFocus());
        typeText(window, "zzzz");
        QTRY_COMPARE(backend.notes().size(), 0);
        QVERIFY(!backend.hasNote());
        QCOMPARE(backend.currentIndex(), -1);
        auto *clear = item(window->contentItem(), "clearButton");
        QVERIFY(clear);
        QTRY_VERIFY(clear->isVisible());
        clickItem(clear);
        QTRY_COMPARE(backend.query(), QString());
        QCOMPARE(backend.notes().size(), 3);
        QVERIFY(backend.hasNote());
        QTRY_VERIFY(editor->hasActiveFocus());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowShowsShortcutsOnF1AndCtrlQuestion() {
        QTemporaryDir dir, data;
        QVERIFY(!seedNote(data.path(), "A note\nwith something to read").isEmpty());
        Translator translator(dir.path() + "/language");
        Theme theme(dir.path());
        Backend backend(data.path());
        QQmlApplicationEngine engine;
        DesktopNotes desktopNotes(&engine, &backend);
        QQuickWindow *window = nullptr;
        QStringList warnings;
        QVERIFY(openWindow(engine, translator, theme, backend, desktopNotes, window, warnings));
        auto *help = window->findChild<QObject *>("help");
        QVERIFY(help);
        auto *editor = item(window->contentItem(), "editor");
        QVERIFY(editor);

        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());
        QTRY_VERIFY(editor->hasActiveFocus());

        QTest::keyClick(window, Qt::Key_Question, Qt::ControlModifier);
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());
        QTRY_VERIFY(editor->hasActiveFocus());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowDeleteAsksFirst() {
        QTemporaryDir dir, data;
        QVERIFY(!seedNote(data.path(), "Keep me\nbody").isEmpty());
        Translator translator(dir.path() + "/language");
        Theme theme(dir.path());
        Backend backend(data.path());
        QQmlApplicationEngine engine;
        DesktopNotes desktopNotes(&engine, &backend);
        QQuickWindow *window = nullptr;
        QStringList warnings;
        QVERIFY(openWindow(engine, translator, theme, backend, desktopNotes, window, warnings));
        auto *dialog = window->findChild<QObject *>("deleteDialog");
        QVERIFY(dialog);
        NoteStore store(data.path());
        QCOMPARE(store.load().size(), 1);

        QTest::keyClick(window, Qt::Key_Delete, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(dialog->property("opened").toBool());
        // The note is still there until confirmed.
        QCOMPARE(store.load().size(), 1);

        // Escape cancels and changes nothing.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(store.load().size(), 1);

        QTest::keyClick(window, Qt::Key_Delete, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(dialog->property("opened").toBool());
        auto *confirm = window->findChild<QQuickItem *>("confirmDeleteButton");
        QVERIFY(confirm);
        clickItem(confirm);
        QTRY_VERIFY(store.load().isEmpty());
        // Deleting the last note leaves a fresh empty note to type into.
        QCOMPARE(backend.totalCount(), 1);
        QCOMPARE(backend.currentIndex(), 0);
        QCOMPARE(backend.currentTitle(), QString());
        QCOMPARE(backend.notes().first().toMap().value("title").toString(), QString());
        auto *editor = item(window->contentItem(), "editor");
        QVERIFY(editor);
        QCOMPARE(editor->property("text").toString(), QString());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowDeletingSelectsTheNeighbour() {
        QTemporaryDir dir, data;
        QVERIFY(!seedNote(data.path(), "Older\nbody").isEmpty());
        QTest::qWait(10);
        QVERIFY(!seedNote(data.path(), "Newer\nbody").isEmpty());
        Translator translator(dir.path() + "/language");
        Theme theme(dir.path());
        Backend backend(data.path());
        QQmlApplicationEngine engine;
        DesktopNotes desktopNotes(&engine, &backend);
        QQuickWindow *window = nullptr;
        QStringList warnings;
        QVERIFY(openWindow(engine, translator, theme, backend, desktopNotes, window, warnings));
        QCOMPARE(backend.currentTitle(), QString("Newer"));

        backend.deleteCurrent();
        QTRY_COMPARE(backend.totalCount(), 1);
        QCOMPARE(backend.currentIndex(), 0);
        QCOMPARE(backend.currentTitle(), QString("Older"));
        auto *editor = item(window->contentItem(), "editor");
        QVERIFY(editor);
        QCOMPARE(editor->property("text").toString(), QString("Older\nbody"));
        QCOMPARE(NoteStore(data.path()).load().size(), 1);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowSaveFailureIsShownAndBlocksSilentClose() {
        QTemporaryDir dir, data;
        // A file where the notes folder belongs: loading starts empty and every
        // save fails, the way a full or read-only disk would.
        QVERIFY(write(data.path() + "/notes", "not a directory"));
        Translator translator(dir.path() + "/language");
        Theme theme(dir.path());
        Backend backend(data.path());
        QQmlApplicationEngine engine;
        DesktopNotes desktopNotes(&engine, &backend);
        QQuickWindow *window = nullptr;
        QStringList warnings;
        QVERIFY(openWindow(engine, translator, theme, backend, desktopNotes, window, warnings));
        auto *editor = item(window->contentItem(), "editor");
        QVERIFY(editor);

        typeText(window, "important");
        QTRY_COMPARE(backend.problem(), QString("save"));
        QVERIFY(backend.hasNote());
        QCOMPARE(editor->property("text").toString(), QString("important"));
        auto *problemLabel = item(window->contentItem(), "problemLabel");
        QVERIFY(problemLabel);
        QVERIFY(problemLabel->property("text").toString().startsWith("Couldn't save"));
        QVERIFY(!backend.flush());

        auto *closeDialog = window->findChild<QObject *>("closeDialog");
        QVERIFY(closeDialog);
        window->close();
        QTRY_VERIFY(closeDialog->property("opened").toBool());
        QVERIFY(window->isVisible());
        QCOMPARE(editor->property("text").toString(), QString("important"));

        // Escape keeps the window and the text.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!closeDialog->property("visible").toBool());
        QVERIFY(window->isVisible());
        QCOMPARE(editor->property("text").toString(), QString("important"));

        // Closing again and choosing Close anyway lets the window go.
        window->close();
        QTRY_VERIFY(closeDialog->property("opened").toBool());
        auto *closeAnyway = window->findChild<QQuickItem *>("closeAnywayButton");
        QVERIFY(closeAnyway);
        clickItem(closeAnyway);
        QTRY_VERIFY(!window->isVisible());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowFollowsLiveLanguageAndDirection() {
        QTemporaryDir dir, data;
        QVERIFY(!seedNote(data.path(), "A note").isEmpty());
        const QString languageFile = dir.path() + "/language";
        Translator translator(languageFile);
        Theme theme(dir.path());
        Backend backend(data.path());
        QQmlApplicationEngine engine;
        DesktopNotes desktopNotes(&engine, &backend);
        QQuickWindow *window = nullptr;
        QStringList warnings;
        QVERIFY(openWindow(engine, translator, theme, backend, desktopNotes, window, warnings));
        auto *status = item(window->contentItem(), "statusLabel");
        auto *search = item(window->contentItem(), "searchField");
        QVERIFY(status && search);
        QCOMPARE(status->property("text").toString(), QString("Saved"));
        QCOMPARE(search->property("placeholderText").toString(), QString("Search notes"));
        QVERIFY(!window->property("rightToLeft").toBool());

        QVERIFY(write(languageFile, "da\n"));
        QTRY_COMPARE(status->property("text").toString(), QString("Gemt"));
        QCOMPARE(search->property("placeholderText").toString(), QString("Søg i noter"));
        QVERIFY(!window->property("rightToLeft").toBool());

        QVERIFY(write(languageFile, "ar\n"));
        QTRY_VERIFY(window->property("rightToLeft").toBool());
        QTRY_COMPARE(status->property("text").toString(), QString("تم الحفظ"));
        QCOMPARE(search->property("placeholderText").toString(), QString("ابحث في الملاحظات"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void desktopPinCreatesAnEditableWindow() {
        QTemporaryDir dir, data;
        Translator translator(dir.path() + "/language");
        Theme theme(dir.path());
        Backend backend(data.path());
        QQmlApplicationEngine engine;
        DesktopNotes desktopNotes(&engine, &backend);
        QQuickWindow *window = nullptr;
        QStringList warnings;
        QVERIFY(openWindow(engine, translator, theme, backend, desktopNotes, window, warnings));

        const QString noteId = backend.currentId();
        QVERIFY(NoteStore::validId(noteId));
        QCOMPARE(desktopNotes.pinnedIds().size(), 0);
        // The empty draft isn't written until it is pinned.
        QVERIFY(NoteStore(data.path()).load().isEmpty());
        auto *desktopButton = item(window->contentItem(), "desktopButton");
        QVERIFY(desktopButton);
        QCOMPARE(desktopButton->property("text").toString(), QString("Put on desktop"));

        // Ctrl+D pins the current note; its empty draft is saved so the pin
        // still points at a note after a restart.
        QTest::keyClick(window, Qt::Key_D, Qt::ControlModifier);
        QTRY_VERIFY(desktopNotes.isPinned(noteId));
        QCOMPARE(desktopNotes.pinnedIds().size(), 1);
        QCOMPARE(desktopButton->property("text").toString(), QString("On desktop"));
        QCOMPARE(NoteStore(data.path()).load().size(), 1);
        QCOMPARE(NoteStore(data.path()).load().first().id, noteId);

        QPointer<QQuickWindow> desktopWindow = desktopNotes.firstWindow();
        QVERIFY(desktopWindow);
        QVERIFY(desktopWindow != window);
        QTRY_VERIFY(desktopWindow->isVisible());
        auto *desktopEditor = item(desktopWindow->contentItem(), "desktopEditor");
        QVERIFY(desktopEditor);
        QCOMPARE(desktopEditor->property("text").toString(), QString());
        const QJsonObject pin = firstPin(data.path());
        QCOMPARE(pin.value("id").toString(), noteId);
        QVERIFY(pin.value("width").toInt() >= 220);
        QVERIFY(pin.value("height").toInt() >= 160);

        // Typing in the desktop note updates the main editor and the file.
        desktopWindow->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(desktopWindow));
        desktopEditor->forceActiveFocus();
        QVERIFY(desktopEditor->hasActiveFocus());
        typeText(desktopWindow, "sticky idea");
        QTRY_COMPARE(desktopEditor->property("text").toString(), QString("sticky idea"));
        auto *mainEditor = item(window->contentItem(), "editor");
        QVERIFY(mainEditor);
        QTRY_COMPARE(mainEditor->property("text").toString(), QString("sticky idea"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.pending(), 3000);
        QCOMPARE(backend.currentTitle(), QString("sticky idea"));
        QCOMPARE(NoteStore(data.path()).load().first().text, QString("sticky idea"));

        // The main window's Ctrl+D takes it off the desktop without deleting it.
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QTest::keyClick(window, Qt::Key_D, Qt::ControlModifier);
        QTRY_VERIFY(!desktopNotes.isPinned(noteId));
        QCOMPARE(desktopNotes.pinnedIds().size(), 0);
        QTRY_VERIFY(desktopWindow.isNull() || !desktopWindow->isVisible());
        QCOMPARE(NoteStore(data.path()).load().size(), 1);
        QCOMPARE(NoteStore(data.path()).load().first().text, QString("sticky idea"));
        const QJsonObject after = parseJson(QString::fromUtf8(readAll(data.path() + "/desktop.json")));
        QCOMPARE(after.value("notes").toArray().size(), 0);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void desktopPinRestoresGeometryAndKeepsIt() {
        QTemporaryDir dir, data;
        const QString noteId = seedNote(data.path(), "On the desk\nbody");
        QVERIFY(NoteStore::validId(noteId));
        QScreen *screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        const QRect screenGeometry = screen->geometry();
        const int startX = qBound(5, 30, qMax(5, screenGeometry.width() - 430));
        const int startY = qBound(5, 40, qMax(5, screenGeometry.height() - 430));
        const QJsonObject stored{
            {QStringLiteral("version"), 1},
            {QStringLiteral("notes"),
             QJsonArray{QJsonObject{{QStringLiteral("id"), noteId},
                                    {QStringLiteral("screen"), screen->name()},
                                    {QStringLiteral("x"), startX},
                                    {QStringLiteral("y"), startY},
                                    {QStringLiteral("width"), 300},
                                    {QStringLiteral("height"), 280}}}}};
        QVERIFY(write(data.path() + "/desktop.json", QJsonDocument(stored).toJson()));

        Translator translator(dir.path() + "/language");
        Theme theme(dir.path());
        Backend backend(data.path());
        QQmlApplicationEngine engine;
        DesktopNotes desktopNotes(&engine, &backend);
        QQuickWindow *window = nullptr;
        QStringList warnings;
        QVERIFY(openWindow(engine, translator, theme, backend, desktopNotes, window, warnings));

        QCOMPARE(desktopNotes.pinnedIds(), QStringList{noteId});
        QPointer<QQuickWindow> desktopWindow = desktopNotes.firstWindow();
        QVERIFY(desktopWindow);
        QCOMPARE(desktopWindow->size(), screenGeometry.size());
        auto *card = item(desktopWindow->contentItem(), "desktopCard");
        QVERIFY(card);
        QCOMPARE(card->x(), qreal(startX));
        QCOMPARE(card->y(), qreal(startY));
        QCOMPARE(card->size(), QSizeF(300, 280));

        // Dragging the header in steps moves the card inside the full-screen
        // surface, and releasing writes its place to desktop.json.
        const QPoint headerFrom(startX + 60, startY + 20);
        const QPoint headerTo = headerFrom + QPoint(60, 60);
        QTest::mousePress(desktopWindow, Qt::LeftButton, Qt::NoModifier, headerFrom);
        for (int step = 1; step <= 4; ++step)
            QTest::mouseMove(desktopWindow, headerFrom + QPoint(15 * step, 15 * step));
        QCOMPARE(card->x(), qreal(startX + 60));
        QCOMPARE(card->y(), qreal(startY + 60));
        QTest::mouseRelease(desktopWindow, Qt::LeftButton, Qt::NoModifier, headerTo);
        QCOMPARE(firstPin(data.path()).value("x").toInt(), startX + 60);
        QCOMPARE(firstPin(data.path()).value("y").toInt(), startY + 60);

        // Resizing from the bottom-right grip does the same for the size.
        const int movedX = startX + 60, movedY = startY + 60;
        const QPoint resizeFrom(movedX + 300 - 6, movedY + 280 - 6);
        const QPoint resizeTo = resizeFrom + QPoint(40, 32);
        QTest::mousePress(desktopWindow, Qt::LeftButton, Qt::NoModifier, resizeFrom);
        for (int step = 1; step <= 4; ++step)
            QTest::mouseMove(desktopWindow, resizeFrom + QPoint(10 * step, 8 * step));
        QCOMPARE(card->size(), QSizeF(340, 312));
        QTest::mouseRelease(desktopWindow, Qt::LeftButton, Qt::NoModifier, resizeTo);
        QCOMPARE(firstPin(data.path()).value("width").toInt(), 340);
        QCOMPARE(firstPin(data.path()).value("height").toInt(), 312);

        // Deleting the note takes its desktop window and pin with it.
        backend.deleteCurrent();
        QTRY_VERIFY(!desktopNotes.isPinned(noteId));
        QVERIFY(desktopNotes.pinnedIds().isEmpty());
        QTRY_VERIFY(desktopWindow.isNull() || !desktopWindow->isVisible());
        QTRY_COMPARE_WITH_TIMEOUT(parseJson(QString::fromUtf8(readAll(data.path() + "/desktop.json")))
                                      .value("notes")
                                      .toArray()
                                      .size(),
                                  0, 2000);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void desktopClickingANoteBringsItToFront() {
        QTemporaryDir dir, data;
        const QString noteA = seedNote(data.path(), "Alpha note\nbody alpha");
        QTest::qWait(10);
        const QString noteB = seedNote(data.path(), "Beta note\nbody beta");
        QVERIFY(NoteStore::validId(noteA) && NoteStore::validId(noteB));
        Translator translator(dir.path() + "/language");
        Theme theme(dir.path());
        Backend backend(data.path());
        QQmlApplicationEngine engine;
        DesktopNotes desktopNotes(&engine, &backend);
        QQuickWindow *window = nullptr;
        QStringList warnings;
        QVERIFY(openWindow(engine, translator, theme, backend, desktopNotes, window, warnings));

        desktopNotes.pin(noteA);
        desktopNotes.pin(noteB);
        QPointer<QQuickWindow> desktopWindow = desktopNotes.firstWindow();
        QVERIFY(desktopWindow);
        const QList<QQuickItem *> cards = items(desktopWindow->contentItem(), "desktopCard");
        QCOMPARE(cards.size(), 2);
        QQuickItem *cardA = nullptr, *cardB = nullptr;
        for (QQuickItem *card : cards) {
            const QString id = card->property("modelData").toMap().value("id").toString();
            if (id == noteA)
                cardA = card;
            else if (id == noteB)
                cardB = card;
        }
        QVERIFY(cardA && cardB);
        // The note pinned last starts on top.
        QVERIFY(cardB->z() > cardA->z());

        desktopWindow->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(desktopWindow));

        // Clicking the lower note's header brings it above the other one, and
        // it stays there after the mouse is released.
        const QPoint headerA(qRound(cardA->x()) + 20, qRound(cardA->y()) + 20);
        QTest::mouseClick(desktopWindow, Qt::LeftButton, Qt::NoModifier, headerA);
        QTRY_VERIFY(cardA->z() > cardB->z());

        // Clicking in the exposed part of the other note's editor also raises
        // it, without the handler swallowing the click meant for the editor.
        const QPoint editorB(qRound(cardB->x()) + 10, qRound(cardB->y()) + 80);
        QVERIFY(QRectF(cardB->position(), cardB->size()).contains(editorB));
        QVERIFY(!QRectF(cardA->position(), cardA->size()).contains(editorB));
        QTest::mouseClick(desktopWindow, Qt::LeftButton, Qt::NoModifier, editorB);
        QTRY_VERIFY(cardB->z() > cardA->z());
        auto *editor = item(cardB, "desktopEditor");
        QVERIFY(editor);
        QTRY_VERIFY(editor->hasActiveFocus());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowHidesToDesktopAndReopens() {
        QTemporaryDir dir, data;
        const QString noteId = seedNote(data.path(), "Keep handy\nremember this");
        QVERIFY(NoteStore::validId(noteId));
        Translator translator(dir.path() + "/language");
        Theme theme(dir.path());
        Backend backend(data.path());
        QQmlApplicationEngine engine;
        DesktopNotes desktopNotes(&engine, &backend);
        QQuickWindow *window = nullptr;
        QStringList warnings;
        QVERIFY(openWindow(engine, translator, theme, backend, desktopNotes, window, warnings));

        QTest::keyClick(window, Qt::Key_D, Qt::ControlModifier);
        QTRY_VERIFY(desktopNotes.isPinned(noteId));
        QPointer<QQuickWindow> desktopWindow = desktopNotes.firstWindow();
        QVERIFY(desktopWindow);
        QTRY_VERIFY(desktopWindow->isVisible());

        // Closing the main window with a desktop note open only hides it; the
        // note stays on the desktop.
        window->close();
        QTRY_VERIFY(!window->isVisible());
        QVERIFY(desktopWindow && desktopWindow->isVisible());

        // Launching the app again (the single-instance signal) brings it back.
        desktopNotes.showMain();
        QTRY_VERIFY(window->isVisible());
        QVERIFY(QTest::qWaitForWindowExposed(window));

        // The desktop note's own close button takes it off the desktop and
        // leaves the note itself in the collection.
        auto *closeButton = item(desktopWindow->contentItem(), "desktopCloseButton");
        QVERIFY(closeButton);
        clickItem(closeButton);
        QTRY_VERIFY(desktopNotes.pinnedIds().isEmpty());
        QTRY_VERIFY(desktopWindow.isNull() || !desktopWindow->isVisible());
        QCOMPARE(NoteStore(data.path()).load().size(), 1);
        QCOMPARE(NoteStore(data.path()).load().first().id, noteId);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void cliMigratesJotNotes() {
        QTemporaryDir base;
        const QString dataHome = base.path();
        const QString legacyNotes = dataHome + "/jot/notes";
        QVERIFY(QDir().mkpath(legacyNotes));
        const QString id = NoteStore::newId();
        QVERIFY(write(legacyNotes + "/" + id + ".txt", "Old Jot note"));

        auto result = runOmaNote(dataHome, {"list", "--json"});
        QCOMPARE(result.code, 0);
        const QJsonObject listed = parseJson(result.out);
        QCOMPARE(listed.value("count").toInt(), 1);
        QCOMPARE(listed.value("notes").toArray().first().toObject().value("id").toString(), id);
        QVERIFY(QFileInfo::exists(dataHome + "/oma-note/notes/" + id + ".txt"));
        QVERIFY(!QFileInfo::exists(dataHome + "/jot"));

        result = runOmaNote(dataHome, {"read", id, "--json"});
        QCOMPARE(result.code, 0);
        QCOMPARE(parseJson(result.out).value("text").toString(), QString("Old Jot note"));
    }

    void cliCreatesListsSearchesAndAppends() {
        QTemporaryDir home;
        const QString dataHome = home.path();

        auto result = runOmaNote(dataHome, {"new", "--json", "First note\nbody"});
        QCOMPARE(result.code, 0);
        const QJsonObject created = parseJson(result.out);
        const QString id = created.value("id").toString();
        QVERIFY(NoteStore::validId(id));
        QCOMPARE(created.value("title").toString(), QString("First note"));
        QCOMPARE(created.value("text").toString(), QString("First note\nbody"));

        result = runOmaNote(dataHome, {"list", "--json"});
        QCOMPARE(result.code, 0);
        QJsonObject listed = parseJson(result.out);
        QCOMPARE(listed.value("count").toInt(), 1);
        QCOMPARE(listed.value("notes").toArray().first().toObject().value("id").toString(), id);

        // Append adds a new line; the unique id prefix is enough.
        result = runOmaNote(dataHome, {"append", id.left(19), "second line", "--json"});
        QCOMPARE(result.code, 0);
        QCOMPARE(parseJson(result.out).value("text").toString(), QString("First note\nbody\nsecond line"));

        result = runOmaNote(dataHome, {"read", id, "--json"});
        QCOMPARE(result.code, 0);
        QCOMPARE(parseJson(result.out).value("text").toString(), QString("First note\nbody\nsecond line"));

        result = runOmaNote(dataHome, {"read", id});
        QCOMPARE(result.code, 0);
        QCOMPARE(result.out, QString("First note\nbody\nsecond line\n"));

        result = runOmaNote(dataHome, {"search", "SECOND", "--json"});
        QCOMPARE(result.code, 0);
        QCOMPARE(parseJson(result.out).value("count").toInt(), 1);

        result = runOmaNote(dataHome, {"search", "nothing-here", "--json"});
        QCOMPARE(result.code, 0);
        QCOMPARE(parseJson(result.out).value("count").toInt(), 0);

        // Piped text works for new notes and appends, keeping its lines.
        result = runOmaNote(dataHome, {"new", "--json", "-"}, "Piped first line\nPiped second line\n");
        QCOMPARE(result.code, 0);
        const QJsonObject piped = parseJson(result.out);
        const QString pipedId = piped.value("id").toString();
        QCOMPARE(piped.value("text").toString(), QString("Piped first line\nPiped second line\n"));
        QCOMPARE(piped.value("title").toString(), QString("Piped first line"));

        result = runOmaNote(dataHome, {"append", "--json", pipedId}, "Piped third line\n");
        QCOMPARE(result.code, 0);
        QCOMPARE(parseJson(result.out).value("text").toString(),
                 QString("Piped first line\nPiped second line\nPiped third line\n"));

        result = runOmaNote(dataHome, {"list"});
        QCOMPARE(result.code, 0);
        QCOMPARE(result.out.count('\n'), 2);

        // Mistakes exit 1 with an error on stderr.
        result = runOmaNote(dataHome, {"new", ""});
        QCOMPARE(result.code, 1);
        QVERIFY(result.err.contains("needs some text"));
        result = runOmaNote(dataHome, {"read", "no-such-id"});
        QCOMPARE(result.code, 1);
        QVERIFY(result.err.contains("No note matches"));
        result = runOmaNote(dataHome, {"frobnicate"});
        QCOMPARE(result.code, 1);
        QVERIFY(result.err.contains("Unknown command"));

        result = runOmaNote(dataHome, {"--help"});
        QCOMPARE(result.code, 0);
        QVERIFY(result.out.contains("new"));
        result = runOmaNote(dataHome, {"help", "append"});
        QCOMPARE(result.code, 0);
        QVERIFY(result.out.contains("--json"));
        result = runOmaNote(dataHome, {"--version"});
        QCOMPARE(result.code, 0);
        QVERIFY(result.out.startsWith("oma-note "));
    }

    void cliInstallsTheAgentSkill() {
        QTemporaryDir home;
        const QString dataHome = home.path() + "/data";
        QVERIFY(QDir(home.path()).mkpath(".claude"));

        auto result = runOmaNote(dataHome, {"skill"});
        QCOMPARE(result.code, 0);
        QVERIFY(result.out.contains("name: oma-note"));
        QVERIFY(result.out.contains("oma-note new"));

        result = runOmaNote(dataHome, {"skill", "install"}, {}, home.path());
        QCOMPARE(result.code, 0);
        const QString skillFile = home.path() + "/.agents/skills/oma-note/SKILL.md";
        QVERIFY(QFileInfo::exists(skillFile));
        QFile file(skillFile);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.readAll().contains("oma-note append"));
        const QFileInfo link(home.path() + "/.claude/skills/oma-note");
        QVERIFY(link.isSymLink());
        QVERIFY(QFileInfo::exists(home.path() + "/.claude/skills/oma-note/SKILL.md"));
    }
};

QTEST_MAIN(OmaNoteTests)
#include "oma_note_tests.moc"
