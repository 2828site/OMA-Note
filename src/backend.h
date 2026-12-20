#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QVariantList>

#include "notestore.h"

class QQuickItem;
class QTextDocument;

// The notes collection, the current note and its autosave. QML attaches its
// text editor so the backend reads and replaces the document directly.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList notes READ notes NOTIFY notesChanged)
    Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY queryChanged)
    Q_PROPERTY(int currentIndex READ currentIndex NOTIFY currentChanged)
    Q_PROPERTY(QString currentTitle READ currentTitle NOTIFY currentChanged)
    Q_PROPERTY(int totalCount READ totalCount NOTIFY totalCountChanged)
    Q_PROPERTY(bool hasNote READ hasNote NOTIFY currentChanged)
    Q_PROPERTY(bool pending READ pending NOTIFY pendingChanged)
    Q_PROPERTY(QString problem READ problem NOTIFY problemChanged)
    Q_PROPERTY(QString problemDetail READ problemDetail NOTIFY problemChanged)

public:
    // Tests pass their own data directory; empty means the user's XDG data dir.
    explicit Backend(const QString &dataDirectory = {}, QObject *parent = nullptr);
    ~Backend() override;

    QVariantList notes() const { return m_visibleNotes; }
    QString query() const { return m_query; }
    void setQuery(const QString &query);
    int currentIndex() const;
    QString currentTitle() const;
    int totalCount() const { return m_entries.size(); }
    bool hasNote() const { return currentIndex() >= 0; }
    bool pending() const { return m_pending; }
    QString problem() const { return m_problem; }
    QString problemDetail() const { return m_problemDetail; }

    Q_INVOKABLE void attachEditor(QQuickItem *editor);
    Q_INVOKABLE void createNote();
    Q_INVOKABLE void selectNote(int index);
    Q_INVOKABLE void selectRelative(int delta);
    Q_INVOKABLE void deleteCurrent();
    Q_INVOKABLE bool flush();
    Q_INVOKABLE void dismissProblem();

signals:
    void notesChanged();
    void queryChanged();
    void currentChanged();
    void totalCountChanged();
    void pendingChanged();
    void problemChanged();
    void noteLoaded();

private:
    struct Entry {
        QString id;
        QString text;
        QString savedText;
        QString title;
        QString preview;
        qint64 modified = 0;
        bool onDisk = false;
        bool dirty = false;
    };

    Entry entryFor(const Note &note, bool onDisk) const;
    int indexOf(const QString &id) const;
    void rebuildVisible();
    void loadCurrentIntoEditor();
    void documentChanged();
    void savePending();
    void flushCurrent();
    void removeEmptyDraft(const QString &id);
    bool saveEntry(int index, QString *error);
    QString documentText() const;
    void setPending(bool pending);
    void setProblem(const QString &problem, const QString &detail);

    NoteStore m_store;
    QList<Entry> m_entries;
    QList<int> m_visible;
    QVariantList m_visibleNotes;
    QString m_currentId;
    QString m_query;
    QPointer<QQuickItem> m_editor;
    QPointer<QTextDocument> m_document;
    QTimer m_saveTimer;
    bool m_loading = false;
    bool m_pending = false;
    QString m_problem;
    QString m_problemDetail;
};
