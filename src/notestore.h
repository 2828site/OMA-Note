#pragma once

#include <QList>
#include <QString>

// One quick note: its file id, its exact text and when its file last changed.
struct Note {
    QString id;
    QString text;
    qint64 modified = 0; // milliseconds since the Unix epoch
};

// The notes as plain UTF-8 files, one per note, under <data>/oma-note/notes.
// Writes replace a note atomically through QSaveFile, never in place.
class NoteStore {
public:
    // Empty means $XDG_DATA_HOME/oma-note (usually ~/.local/share/oma-note),
    // moving Jot's old ~/.local/share/jot there the first time it is found.
    explicit NoteStore(const QString &dataDirectory = {});

    QString dataDirectory() const { return m_dataDirectory; }
    QString notesDirectory() const { return m_notesDirectory; }
    QList<Note> load(QString *error = nullptr) const;
    bool read(const QString &id, Note *note, QString *error = nullptr) const;
    bool write(Note *note, QString *error = nullptr) const;
    bool create(const QString &text, Note *note, QString *error = nullptr) const;
    bool remove(const QString &id, QString *error = nullptr) const;

    static QString newId();
    static bool validId(const QString &id);
    // First non-empty line, whitespace collapsed.
    static QString title(const QString &text);
    // The next non-empty lines, whitespace collapsed.
    static QString preview(const QString &text);
    // Every whitespace-separated word appears in the text, ignoring case and accents.
    static bool matches(const QString &text, const QString &query);

private:
    QString pathFor(const QString &id) const;

    QString m_dataDirectory;
    QString m_notesDirectory;
};
