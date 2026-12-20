#include "notestore.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStringDecoder>
#include <QUuid>

namespace {

constexpr int TitleLimit = 100;
constexpr int PreviewLimit = 140;

QString shortened(const QString &text, int limit) {
    return text.size() > limit ? text.left(limit).trimmed() + QStringLiteral("…") : text;
}

QString folded(const QString &text) {
    const QString decomposed = text.normalized(QString::NormalizationForm_D).toCaseFolded();
    QString folded;
    folded.reserve(decomposed.size());
    for (const QChar c : decomposed)
        if (!c.isMark())
            folded += c;
    return folded;
}

QString defaultDataDirectory() {
    const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    const QString current = base + QStringLiteral("/oma-note");
    const QString legacy = base + QStringLiteral("/jot");
    if (!QFileInfo::exists(current) && QFileInfo::exists(legacy)) {
        // Jot's notes carry over under the new name without copying or losing
        // anything. If the move fails, keep using the old folder so the notes
        // stay readable and writable.
        if (!QDir().rename(legacy, current))
            return legacy;
    }
    return current;
}

} // namespace

NoteStore::NoteStore(const QString &dataDirectory) {
    m_dataDirectory = dataDirectory.isEmpty() ? defaultDataDirectory() : dataDirectory;
    m_notesDirectory = m_dataDirectory + QStringLiteral("/notes");
}

QString NoteStore::newId() {
    const QString stamp = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    const QString random = QUuid::createUuid().toString(QUuid::WithoutBraces).remove('-').left(12);
    return stamp + '-' + random;
}

bool NoteStore::validId(const QString &id) {
    if (id.size() != 28)
        return false;
    for (int i = 0; i < id.size(); ++i) {
        const QChar c = id.at(i);
        if (i == 8 || i == 15) {
            if (c != '-')
                return false;
        } else if (i < 8 || (i >= 9 && i < 15)) {
            if (!c.isDigit())
                return false;
        } else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return false;
        }
    }
    return true;
}

QString NoteStore::pathFor(const QString &id) const {
    return m_notesDirectory + '/' + id + QStringLiteral(".txt");
}

QList<Note> NoteStore::load(QString *error) const {
    if (error)
        error->clear();
    QList<Note> notes;
    const QDir directory(m_notesDirectory);
    if (!directory.exists())
        return notes;

    QStringList problems;
    const QFileInfoList files = directory.entryInfoList({QStringLiteral("*.txt")}, QDir::Files);
    for (const QFileInfo &info : files) {
        const QString id = info.completeBaseName();
        if (!validId(id)) {
            problems << info.fileName() + QStringLiteral(": not an OMA Note name");
            continue;
        }
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly)) {
            problems << info.fileName() + QStringLiteral(": ") + file.errorString();
            continue;
        }
        const QByteArray bytes = file.readAll();
        QStringDecoder decoder(QStringConverter::Utf8, QStringConverter::Flag::Stateless);
        const QString text = decoder.decode(bytes);
        if (decoder.hasError() || text.contains(QChar(u'\0'))) {
            problems << info.fileName() + QStringLiteral(": not valid UTF-8 text");
            continue;
        }
        notes.append(Note{id, text, info.lastModified().toMSecsSinceEpoch()});
    }
    if (error && !problems.isEmpty())
        *error = problems.join(QStringLiteral("; "));
    return notes;
}

bool NoteStore::read(const QString &id, Note *note, QString *error) const {
    if (error)
        error->clear();
    if (!validId(id)) {
        if (error)
            *error = QStringLiteral("Not a note id: ") + id;
        return false;
    }
    const QString path = pathFor(id);
    if (!QFileInfo::exists(path)) {
        if (error)
            *error = QStringLiteral("No note with id ") + id;
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = file.errorString();
        return false;
    }
    const QByteArray bytes = file.readAll();
    QStringDecoder decoder(QStringConverter::Utf8, QStringConverter::Flag::Stateless);
    const QString text = decoder.decode(bytes);
    if (decoder.hasError() || text.contains(QChar(u'\0'))) {
        if (error)
            *error = QStringLiteral("Not valid UTF-8 text");
        return false;
    }
    if (note)
        *note = Note{id, text, QFileInfo(path).lastModified().toMSecsSinceEpoch()};
    return true;
}

bool NoteStore::write(Note *note, QString *error) const {
    if (error)
        error->clear();
    if (!note || !validId(note->id)) {
        if (error)
            *error = QStringLiteral("Not a note id");
        return false;
    }
    if (!QDir().mkpath(m_notesDirectory)) {
        if (error)
            *error = QStringLiteral("Could not create ") + m_notesDirectory;
        return false;
    }
    const QString path = pathFor(note->id);
    QSaveFile file(path);
    // A folder that can't hold the temporary file must fail the save rather
    // than let QSaveFile fall back to truncating the note in place.
    file.setDirectWriteFallback(false);
    const QByteArray bytes = note->text.toUtf8();
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    note->modified = QFileInfo(path).lastModified().toMSecsSinceEpoch();
    return true;
}

bool NoteStore::create(const QString &text, Note *note, QString *error) const {
    if (error)
        error->clear();
    if (!note) {
        if (error)
            *error = QStringLiteral("No note to fill in");
        return false;
    }
    for (int attempt = 0; attempt < 4; ++attempt) {
        Note created{newId(), text, 0};
        if (QFileInfo::exists(pathFor(created.id)))
            continue;
        if (!write(&created, error))
            return false;
        *note = created;
        return true;
    }
    if (error)
        *error = QStringLiteral("Could not choose a free note id");
    return false;
}

bool NoteStore::remove(const QString &id, QString *error) const {
    if (error)
        error->clear();
    if (!validId(id)) {
        if (error)
            *error = QStringLiteral("Not a note id: ") + id;
        return false;
    }
    const QString path = pathFor(id);
    if (!QFileInfo::exists(path))
        return true;
    QFile file(path);
    if (!file.remove()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    return true;
}

QString NoteStore::title(const QString &text) {
    static const QRegularExpression spaces(QStringLiteral("\\s+"));
    for (const QString &line : text.split('\n')) {
        const QString simplified = line.simplified();
        if (!simplified.isEmpty())
            return shortened(simplified, TitleLimit);
    }
    return {};
}

QString NoteStore::preview(const QString &text) {
    QStringList lines;
    bool foundTitle = false;
    for (const QString &line : text.split('\n')) {
        const QString simplified = line.simplified();
        if (simplified.isEmpty())
            continue;
        if (!foundTitle) {
            foundTitle = true;
            continue;
        }
        lines << simplified;
        if (lines.join(QStringLiteral(" ")).size() >= PreviewLimit)
            break;
    }
    return shortened(lines.join(QStringLiteral(" ")), PreviewLimit);
}

bool NoteStore::matches(const QString &text, const QString &query) {
    const QStringList words = folded(query).split(QStringLiteral(" "), Qt::SkipEmptyParts);
    if (words.isEmpty())
        return true;
    const QString haystack = folded(text);
    for (const QString &word : words)
        if (!haystack.contains(word))
            return false;
    return true;
}
