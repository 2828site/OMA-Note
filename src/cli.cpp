#include "cli.h"

#include "notestore.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QSaveFile>
#include <QTimeZone>
#include <algorithm>
#include <cstdio>
#include <unistd.h>

namespace {

void print(FILE *stream, const QString &text) {
    fprintf(stream, "%s\n", text.toUtf8().constData());
}

void printJson(const QJsonObject &object) {
    const QByteArray json = QJsonDocument(object).toJson(QJsonDocument::Compact);
    fwrite(json.constData(), 1, size_t(json.size()), stdout);
    fputc('\n', stdout);
}

int fail(const QString &message) {
    print(stderr, message);
    return 1;
}

// A command's parser sees the program name and only that command's arguments,
// so the command word itself is not taken for a positional argument.
QStringList commandArguments(const QStringList &arguments) {
    return QStringList{arguments.value(0)} + arguments.mid(2);
}

QString formatTime(qint64 milliseconds) {
    return QDateTime::fromMSecsSinceEpoch(milliseconds, QTimeZone::UTC).toString(Qt::ISODate);
}

QJsonObject jsonFor(const Note &note, bool withText) {
    QJsonObject object{{QStringLiteral("id"), note.id},
                       {QStringLiteral("title"), NoteStore::title(note.text)},
                       {QStringLiteral("preview"), NoteStore::preview(note.text)},
                       {QStringLiteral("modified"), formatTime(note.modified)}};
    if (withText)
        object.insert(QStringLiteral("text"), note.text);
    return object;
}

void sortNewestFirst(QList<Note> &notes) {
    std::sort(notes.begin(), notes.end(), [](const Note &a, const Note &b) {
        if (a.modified != b.modified)
            return a.modified > b.modified;
        return a.id > b.id;
    });
}

bool loadNotes(const NoteStore &store, QList<Note> &notes) {
    QString error;
    notes = store.load(&error);
    if (!error.isEmpty()) {
        print(stderr, error);
        return false;
    }
    sortNewestFirst(notes);
    return true;
}

QString readStdin() {
    QFile input;
    if (!input.open(stdin, QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(input.readAll());
}

bool stdinHasData() {
    return !isatty(STDIN_FILENO);
}

// Text from arguments joined with spaces, or from stdin when the arguments are
// "-" or, for a new note, when something is piped in and no words are given.
QString textFrom(const QStringList &words, bool allowImplicitStdin) {
    if (words.size() == 1 && words.first() == QStringLiteral("-"))
        return readStdin();
    if (words.isEmpty() && allowImplicitStdin && stdinHasData())
        return readStdin();
    return words.join(QLatin1Char(' '));
}

void printNoteList(const QList<Note> &notes, bool json, const QString &query = {}) {
    if (json) {
        QJsonArray array;
        for (const Note &note : notes)
            array.append(jsonFor(note, false));
        QJsonObject object{{QStringLiteral("notes"), array}, {QStringLiteral("count"), int(array.size())}};
        if (!query.isEmpty())
            object.insert(QStringLiteral("query"), query);
        printJson(object);
        return;
    }
    for (const Note &note : notes) {
        const QString title = NoteStore::title(note.text);
        print(stdout, QStringLiteral("%1\t%2\t%3")
                           .arg(note.id, formatTime(note.modified),
                                title.isEmpty() ? QStringLiteral("(untitled)") : title));
    }
}

// Notes loaded into memory, then matched by full id or a unique prefix.
bool findNote(const QList<Note> &notes, const QString &wanted, Note *found, QString *error) {
    if (wanted.isEmpty()) {
        *error = QStringLiteral("Name a note id; `oma-note list` shows them.");
        return false;
    }
    for (const Note &note : notes) {
        if (note.id == wanted) {
            *found = note;
            return true;
        }
    }
    QList<Note> matches;
    for (const Note &note : notes)
        if (note.id.startsWith(wanted))
            matches.append(note);
    if (matches.isEmpty()) {
        *error = QStringLiteral("No note matches id ") + wanted;
        return false;
    }
    if (matches.size() > 1) {
        QStringList ids;
        for (const Note &note : matches)
            ids << note.id;
        *error = QStringLiteral("Id prefix ") + wanted + QStringLiteral(" is ambiguous: ") + ids.join(QStringLiteral(", "));
        return false;
    }
    *found = matches.first();
    return true;
}

int create(const QStringList &arguments) {
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Create a note and print its id."));
    parser.addHelpOption();
    parser.addOption({QStringLiteral("json"), QStringLiteral("Print the note as JSON.")});
    parser.addPositionalArgument(QStringLiteral("text"), QStringLiteral("The note's text; - or piped input reads stdin."),
                                 QStringLiteral("[text...]"));
    parser.process(commandArguments(arguments));
    const QString text = textFrom(parser.positionalArguments(), true);
    if (text.trimmed().isEmpty())
        return fail(QStringLiteral("A note needs some text. Pass it as arguments or on stdin."));

    NoteStore store;
    Note note;
    QString error;
    if (!store.create(text, &note, &error))
        return fail(QStringLiteral("Could not save the note: ") + error);
    if (parser.isSet(QStringLiteral("json")))
        printJson(jsonFor(note, true));
    else
        print(stdout, note.id);
    return 0;
}

int list(const QStringList &arguments) {
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("List notes, newest first."));
    parser.addHelpOption();
    parser.addOption({QStringLiteral("json"), QStringLiteral("Print the notes as JSON.")});
    parser.process(commandArguments(arguments));
    NoteStore store;
    QList<Note> notes;
    if (!loadNotes(store, notes))
        return 1;
    printNoteList(notes, parser.isSet(QStringLiteral("json")));
    return 0;
}

int search(const QStringList &arguments) {
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Find notes containing every word, ignoring case and accents."));
    parser.addHelpOption();
    parser.addOption({QStringLiteral("json"), QStringLiteral("Print the matching notes as JSON.")});
    parser.addPositionalArgument(QStringLiteral("query"), QStringLiteral("Words to look for."), QStringLiteral("<query...>"));
    parser.process(commandArguments(arguments));
    const QString query = parser.positionalArguments().join(QLatin1Char(' ')).trimmed();
    if (query.isEmpty())
        return fail(QStringLiteral("Name some words to search for."));

    NoteStore store;
    QList<Note> notes;
    if (!loadNotes(store, notes))
        return 1;
    QList<Note> matches;
    for (const Note &note : notes)
        if (NoteStore::matches(note.text, query))
            matches.append(note);
    printNoteList(matches, parser.isSet(QStringLiteral("json")), query);
    return 0;
}

int read(const QStringList &arguments) {
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Print a note's text."));
    parser.addHelpOption();
    parser.addOption({QStringLiteral("json"), QStringLiteral("Print the note as JSON.")});
    parser.addPositionalArgument(QStringLiteral("id"), QStringLiteral("The note's id, or a unique prefix."), QStringLiteral("<id>"));
    parser.process(commandArguments(arguments));
    NoteStore store;
    QList<Note> notes;
    if (!loadNotes(store, notes))
        return 1;
    Note note;
    QString error;
    if (!findNote(notes, parser.positionalArguments().value(0), &note, &error))
        return fail(error);
    if (parser.isSet(QStringLiteral("json"))) {
        printJson(jsonFor(note, true));
    } else {
        const QByteArray bytes = note.text.toUtf8();
        fwrite(bytes.constData(), 1, size_t(bytes.size()), stdout);
        if (!note.text.endsWith(QLatin1Char('\n')))
            fputc('\n', stdout);
    }
    return 0;
}

int append(const QStringList &arguments) {
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Add text to a note as a new line and print its id."));
    parser.addHelpOption();
    parser.addOption({QStringLiteral("json"), QStringLiteral("Print the note as JSON.")});
    parser.addPositionalArgument(QStringLiteral("id"), QStringLiteral("The note's id, or a unique prefix."), QStringLiteral("<id>"));
    parser.addPositionalArgument(QStringLiteral("text"), QStringLiteral("Text to add; - or piped input reads stdin."),
                                 QStringLiteral("<text...>"));
    parser.process(commandArguments(arguments));
    const QStringList positional = parser.positionalArguments();
    const QString wanted = positional.value(0);
    const QString addition = textFrom(positional.mid(1), true);
    if (addition.trimmed().isEmpty())
        return fail(QStringLiteral("Name the text to add, or pipe it on stdin."));

    NoteStore store;
    QList<Note> notes;
    if (!loadNotes(store, notes))
        return 1;
    Note note;
    QString error;
    if (!findNote(notes, wanted, &note, &error))
        return fail(error);
    if (note.text.isEmpty()) {
        note.text = addition;
    } else if (note.text.endsWith(QLatin1Char('\n'))) {
        note.text += addition;
    } else {
        note.text += QLatin1Char('\n') + addition;
    }
    if (!store.write(&note, &error))
        return fail(QStringLiteral("Could not save the note: ") + error);
    if (parser.isSet(QStringLiteral("json")))
        printJson(jsonFor(note, true));
    else
        print(stdout, note.id);
    return 0;
}

// As Hype does: one shared copy in ~/.agents/skills, linked into Claude Code
// when that folder exists.
int skill(const QStringList &arguments) {
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Print the agent skill, or install it with: skill install."));
    parser.addHelpOption();
    parser.addPositionalArgument(QStringLiteral("install"), QStringLiteral("Copy to ~/.agents/skills/oma-note and link into ~/.claude/skills."),
                                 QStringLiteral("[install]"));
    parser.process(commandArguments(arguments));
    QFile bundled(QStringLiteral(":/skill.md"));
    if (!bundled.open(QIODevice::ReadOnly))
        return fail(QStringLiteral("The bundled skill is missing."));
    const QByteArray text = bundled.readAll();
    const QString action = parser.positionalArguments().value(0);
    if (action.isEmpty()) {
        fwrite(text.constData(), 1, size_t(text.size()), stdout);
        return 0;
    }
    if (action != QStringLiteral("install"))
        return fail(QStringLiteral("Use oma-note skill to print the skill, or oma-note skill install."));
    const QDir home = QDir::home();
    const QString directory = home.filePath(QStringLiteral(".agents/skills/oma-note"));
    QSaveFile file(directory + QStringLiteral("/SKILL.md"));
    if (!QDir().mkpath(directory) || !file.open(QIODevice::WriteOnly) || file.write(text) < 0 || !file.commit())
        return fail(QStringLiteral("Could not write ") + file.fileName());
    print(stdout, QStringLiteral("Installed ") + file.fileName());
    if (!home.exists(QStringLiteral(".claude")))
        return 0;
    const QString link = home.filePath(QStringLiteral(".claude/skills/oma-note"));
    const QFileInfo existing(link);
    if (existing.isSymLink())
        QFile::remove(link);
    else if (existing.exists())
        return fail(link + QStringLiteral(" exists and is not a link; leaving it alone."));
    if (!home.mkpath(QStringLiteral(".claude/skills")) || !QFile::link(QStringLiteral("../../.agents/skills/oma-note"), link))
        return fail(QStringLiteral("Could not link ") + link);
    print(stdout, QStringLiteral("Linked ") + link);
    return 0;
}

int help(const QStringList &arguments) {
    const QString topic = arguments.value(2);
    if (topic.isEmpty()) {
        print(stdout, cliSummary());
        return 0;
    }
    if (isCliCommand(topic) && topic != QStringLiteral("help"))
        return runCli({arguments.value(0), topic, QStringLiteral("--help")});
    return fail(QStringLiteral("No help for ") + topic + QStringLiteral(".\n\n") + cliSummary());
}

} // namespace

QString cliSummary() {
    return QStringLiteral(
        "OMA Note — quick notes that save as you type.\n"
        "\n"
        "Usage: oma-note <command> [options]\n"
        "\n"
        "  open                      Open the OMA Note window\n"
        "  new [text...]             Create a note and print its id\n"
        "  list                      List notes, newest first\n"
        "  search <query...>         Find notes containing every word\n"
        "  read <id>                 Print a note's text\n"
        "  append <id> <text...>     Add a line to a note\n"
        "  skill [install]           Print the agent skill, or install it\n"
        "  help [command]            Show this help or one command's options\n"
        "\n"
        "Every command takes --json. `oma-note help <command>` shows its options.");
}

bool isCliCommand(const QString &word) {
    return QStringList{QStringLiteral("new"), QStringLiteral("list"), QStringLiteral("search"), QStringLiteral("read"),
                       QStringLiteral("append"), QStringLiteral("skill"), QStringLiteral("help")}
        .contains(word);
}

int runCli(const QStringList &arguments) {
    // Command output and Qt's generated option help stay in English for the
    // scripts and agents that read them; only the window is translated.
    QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
    const QString command = arguments.value(1);
    if (command.isEmpty() || command == QStringLiteral("--help") || command == QStringLiteral("-h")) {
        print(stdout, cliSummary());
        return 0;
    }
    if (command == QStringLiteral("--version") || command == QStringLiteral("-v")) {
        print(stdout, QStringLiteral("oma-note ") + QCoreApplication::applicationVersion());
        return 0;
    }
    if (command == QStringLiteral("new"))
        return create(arguments);
    if (command == QStringLiteral("list"))
        return list(arguments);
    if (command == QStringLiteral("search"))
        return search(arguments);
    if (command == QStringLiteral("read"))
        return read(arguments);
    if (command == QStringLiteral("append"))
        return append(arguments);
    if (command == QStringLiteral("skill"))
        return skill(arguments);
    if (command == QStringLiteral("help"))
        return help(arguments);
    return fail(QStringLiteral("Unknown command: ") + command + QStringLiteral("\n\n") + cliSummary());
}
