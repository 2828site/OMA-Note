#include "backend.h"

#include <QDateTime>
#include <QQuickItem>
#include <QQuickTextDocument>
#include <QTextDocument>
#include <QVariantMap>
#include <algorithm>

namespace {

QVariantMap visibleEntry(const QString &id, const QString &title, const QString &preview, qint64 modified) {
    return QVariantMap{{QStringLiteral("id"), id},
                       {QStringLiteral("title"), title},
                       {QStringLiteral("preview"), preview},
                       {QStringLiteral("modified"), modified}};
}

} // namespace

Backend::Backend(const QString &dataDirectory, QObject *parent)
    : QObject(parent), m_store(dataDirectory) {
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(500);
    connect(&m_saveTimer, &QTimer::timeout, this, &Backend::savePending);

    QString error;
    const QList<Note> loaded = m_store.load(&error);
    m_entries.reserve(loaded.size());
    for (const Note &note : loaded)
        m_entries.append(entryFor(note, true));
    if (!error.isEmpty())
        setProblem(QStringLiteral("read"), error);

    rebuildVisible();
    if (m_entries.isEmpty()) {
        const Note draft{NoteStore::newId(), {}, QDateTime::currentMSecsSinceEpoch()};
        m_entries.append(entryFor(draft, false));
        m_currentId = m_entries.constLast().id;
        rebuildVisible();
    } else {
        m_currentId = m_entries.at(m_visible.constFirst()).id;
    }
}

Backend::~Backend() {
    // The windows flush on closing; this catches anything still pending if
    // the backend is destroyed directly.
    if (m_saveTimer.isActive() || std::any_of(m_entries.cbegin(), m_entries.cend(),
                                             [](const Entry &entry) { return entry.dirty; }))
        flush();
}

Backend::Entry Backend::entryFor(const Note &note, bool onDisk) const {
    Entry entry;
    entry.id = note.id;
    entry.text = note.text;
    entry.savedText = onDisk ? note.text : QString();
    entry.title = NoteStore::title(note.text);
    entry.preview = NoteStore::preview(note.text);
    entry.modified = note.modified;
    entry.onDisk = onDisk;
    entry.dirty = false;
    return entry;
}

int Backend::indexOf(const QString &id) const {
    if (id.isEmpty())
        return -1;
    for (int i = 0; i < m_entries.size(); ++i)
        if (m_entries.at(i).id == id)
            return i;
    return -1;
}

void Backend::rebuildVisible() {
    QList<int> order;
    for (int i = 0; i < m_entries.size(); ++i) {
        const Entry &entry = m_entries.at(i);
        if (m_query.trimmed().isEmpty() || NoteStore::matches(entry.text, m_query))
            order.append(i);
    }
    std::sort(order.begin(), order.end(), [this](int left, int right) {
        const Entry &a = m_entries.at(left), &b = m_entries.at(right);
        if (a.modified != b.modified)
            return a.modified > b.modified;
        return a.id > b.id;
    });
    m_visible = order;
    m_visibleNotes.clear();
    for (const int index : std::as_const(m_visible)) {
        const Entry &entry = m_entries.at(index);
        m_visibleNotes.append(visibleEntry(entry.id, entry.title, entry.preview, entry.modified));
    }
}

int Backend::currentIndex() const {
    const int index = indexOf(m_currentId);
    return index < 0 ? -1 : int(m_visible.indexOf(index));
}

QString Backend::currentTitle() const {
    const int index = indexOf(m_currentId);
    return index < 0 ? QString() : m_entries.at(index).title;
}

bool Backend::hasNoteId(const QString &id) const {
    return indexOf(id) >= 0;
}

void Backend::attach(QQuickItem *editor, const QString &noteId, bool followsCurrent) {
    if (!editor)
        return;
    for (int i = m_attachments.size() - 1; i >= 0; --i) {
        if (m_attachments.at(i).editor == editor) {
            if (m_attachments.at(i).document)
                disconnect(m_attachments.at(i).document, nullptr, this, nullptr);
            m_attachments.removeAt(i);
        }
    }
    Attachment attachment;
    attachment.editor = editor;
    attachment.noteId = noteId;
    attachment.followsCurrent = followsCurrent;
    if (auto *quickDocument = editor->property("textDocument").value<QQuickTextDocument *>()) {
        attachment.document = quickDocument->textDocument();
        QTextDocument *document = attachment.document;
        connect(document, &QTextDocument::contentsChanged, this, [this, document] { documentChangedFor(document); });
    }
    m_attachments.append(attachment);
    if (followsCurrent) {
        loadCurrentIntoEditor();
    } else {
        const int index = indexOf(noteId);
        if (index >= 0 && m_attachments.constLast().document)
            applyTextToAttachment(m_attachments.last(), m_entries.at(index).text, false);
    }
}

void Backend::attachEditor(QQuickItem *editor) {
    attach(editor, {}, true);
}

void Backend::attachNoteEditor(QQuickItem *editor, const QString &noteId) {
    attach(editor, noteId, false);
}

void Backend::pruneAttachments() {
    for (int i = m_attachments.size() - 1; i >= 0; --i) {
        if (!m_attachments.at(i).editor || !m_attachments.at(i).document)
            m_attachments.removeAt(i);
    }
}

QString Backend::documentText(const QTextDocument *document) const {
    if (!document)
        return {};
    // toRawText() keeps non-breaking spaces and line separators as typed;
    // only paragraph separators stand for the newlines between blocks.
    QString text = document->toRawText();
    text.replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
    return text;
}

void Backend::applyTextToAttachment(Attachment &attachment, const QString &text, bool preserveCursor) {
    if (!attachment.editor || !attachment.document)
        return;
    const int previousCursor = attachment.editor->property("cursorPosition").toInt();
    m_loadingDocuments.insert(attachment.document);
    attachment.editor->setProperty("text", text);
    if (preserveCursor)
        attachment.editor->setProperty("cursorPosition", qBound(0, previousCursor, int(text.size())));
    if (attachment.document) {
        attachment.document->clearUndoRedoStacks();
        attachment.document->setModified(false);
    }
    m_loadingDocuments.remove(attachment.document);
}

void Backend::loadCurrentIntoEditor() {
    pruneAttachments();
    const int index = indexOf(m_currentId);
    const QString text = index >= 0 ? m_entries.at(index).text : QString();
    for (Attachment &attachment : m_attachments)
        if (attachment.followsCurrent)
            applyTextToAttachment(attachment, text, false);
    if (index >= 0)
        emit noteLoaded();
}

void Backend::syncNoteDocuments(const QString &noteId, QTextDocument *source, const QString &text) {
    for (Attachment &attachment : m_attachments) {
        if (!attachment.editor || !attachment.document || attachment.document == source)
            continue;
        const QString shownId = attachment.followsCurrent ? m_currentId : attachment.noteId;
        if (shownId == noteId)
            applyTextToAttachment(attachment, text, true);
    }
}

void Backend::documentChangedFor(QTextDocument *document) {
    if (m_loadingDocuments.contains(document))
        return;
    int sourceIndex = -1;
    for (int i = 0; i < m_attachments.size(); ++i) {
        if (m_attachments.at(i).document == document) {
            sourceIndex = i;
            break;
        }
    }
    if (sourceIndex < 0)
        return;
    const QString noteId = m_attachments.at(sourceIndex).followsCurrent ? m_currentId : m_attachments.at(sourceIndex).noteId;
    const int index = indexOf(noteId);
    if (index < 0)
        return;
    Entry &entry = m_entries[index];
    const QString text = documentText(document);
    if (text == entry.text)
        return;
    entry.text = text;
    entry.dirty = entry.text != entry.savedText;
    const QString title = NoteStore::title(text);
    const QString preview = NoteStore::preview(text);
    const bool titleChanged = title != entry.title;
    const bool listedChanged = titleChanged || preview != entry.preview;
    entry.title = title;
    entry.preview = preview;

    // The same note can be open in the main window and on the desktop. Keep
    // the other views in step without touching the document being typed in.
    syncNoteDocuments(noteId, document, text);
    if (entry.dirty) {
        m_saveTimer.start();
        setPending(true);
    } else {
        m_saveTimer.stop();
        setPending(false);
    }
    if (listedChanged) {
        rebuildVisible();
        emit notesChanged();
    }
    if (titleChanged)
        emit currentChanged();
}

void Backend::setQuery(const QString &query) {
    if (query == m_query)
        return;
    m_query = query;
    emit queryChanged();
    rebuildVisible();
    emit notesChanged();

    const int current = indexOf(m_currentId);
    if (current >= 0 && m_visible.contains(current)) {
        emit currentChanged();
        return;
    }

    const QString previousId = m_currentId;
    flushCurrent();
    removeEmptyDraft(previousId);
    if (!m_visible.isEmpty()) {
        m_currentId = m_entries.at(m_visible.constFirst()).id;
        loadCurrentIntoEditor();
    } else {
        m_currentId.clear();
        loadCurrentIntoEditor();
    }
    emit currentChanged();
}

void Backend::savePending() {
    setPending(false);
    bool ok = true;
    QString firstError;
    for (int i = 0; i < m_entries.size(); ++i) {
        if (!m_entries.at(i).dirty)
            continue;
        QString error;
        if (!saveEntry(i, &error)) {
            ok = false;
            if (firstError.isEmpty())
                firstError = error;
        }
    }
    if (!ok)
        setProblem(QStringLiteral("save"), firstError);
    else if (m_problem == QStringLiteral("save"))
        setProblem({}, {});
}

void Backend::flushCurrent() {
    m_saveTimer.stop();
    setPending(false);
    const int index = indexOf(m_currentId);
    if (index < 0 || !m_entries.at(index).dirty)
        return;
    QString error;
    if (saveEntry(index, &error)) {
        if (m_problem == QStringLiteral("save"))
            setProblem({}, {});
    } else {
        setProblem(QStringLiteral("save"), error);
    }
}

bool Backend::saveEntry(int index, QString *error) {
    Entry &entry = m_entries[index];
    if (!entry.dirty)
        return true;
    if (!entry.onDisk && entry.text.isEmpty()) {
        entry.dirty = false;
        return true;
    }
    Note note{entry.id, entry.text, entry.modified};
    if (!m_store.write(&note, error))
        return false;
    entry.savedText = entry.text;
    entry.modified = note.modified;
    entry.onDisk = true;
    entry.dirty = false;
    // A saved document is clean again, which also ends TextEdit's current
    // undo group so the next edit can be undone on its own.
    for (Attachment &attachment : m_attachments) {
        const QString shownId = attachment.followsCurrent ? m_currentId : attachment.noteId;
        if (attachment.document && shownId == entry.id)
            attachment.document->setModified(false);
    }
    rebuildVisible();
    emit notesChanged();
    emit currentChanged();
    return true;
}

bool Backend::persistNote(const QString &id) {
    const int index = indexOf(id);
    if (index < 0)
        return false;
    Entry &entry = m_entries[index];
    if (entry.onDisk && !entry.dirty)
        return true;
    QString error;
    if (!entry.onDisk && entry.text.isEmpty()) {
        Note note{entry.id, {}, entry.modified};
        if (!m_store.write(&note, &error)) {
            setProblem(QStringLiteral("save"), error);
            return false;
        }
        entry.savedText.clear();
        entry.modified = note.modified;
        entry.onDisk = true;
        entry.dirty = false;
        for (Attachment &attachment : m_attachments) {
            const QString shownId = attachment.followsCurrent ? m_currentId : attachment.noteId;
            if (attachment.document && shownId == entry.id)
                attachment.document->setModified(false);
        }
        if (m_problem == QStringLiteral("save"))
            setProblem({}, {});
        rebuildVisible();
        emit notesChanged();
        emit currentChanged();
        return true;
    }
    if (!saveEntry(index, &error)) {
        setProblem(QStringLiteral("save"), error);
        return false;
    }
    if (m_problem == QStringLiteral("save"))
        setProblem({}, {});
    return true;
}

void Backend::removeEmptyDraft(const QString &id) {
    const int index = indexOf(id);
    if (index < 0)
        return;
    const Entry &entry = m_entries.at(index);
    if (entry.onDisk || !entry.text.isEmpty())
        return;
    m_entries.removeAt(index);
    if (m_currentId == id)
        m_currentId.clear();
    rebuildVisible();
    emit totalCountChanged();
    emit notesChanged();
}

void Backend::createNote() {
    const int current = indexOf(m_currentId);
    // An empty note is already a fresh page; another Ctrl+N just stays on it.
    if (m_query.isEmpty() && current >= 0 && m_entries.at(current).text.isEmpty())
        return;

    const QString previousId = m_currentId;
    flushCurrent();
    removeEmptyDraft(previousId);

    if (!m_query.isEmpty()) {
        m_query.clear();
        emit queryChanged();
    }

    int empty = -1;
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries.at(i).text.isEmpty()) {
            empty = i;
            break;
        }
    }
    if (empty < 0) {
        const Note draft{NoteStore::newId(), {}, QDateTime::currentMSecsSinceEpoch()};
        m_entries.append(entryFor(draft, false));
        empty = m_entries.size() - 1;
        emit totalCountChanged();
    }
    const bool changed = m_currentId != m_entries.at(empty).id;
    m_currentId = m_entries.at(empty).id;
    rebuildVisible();
    emit notesChanged();
    if (changed)
        loadCurrentIntoEditor();
    emit currentChanged();
}

void Backend::selectNote(int index) {
    if (index < 0 || index >= m_visible.size())
        return;
    const QString targetId = m_entries.at(m_visible.at(index)).id;
    if (targetId == m_currentId)
        return;
    const QString previousId = m_currentId;
    flushCurrent();
    removeEmptyDraft(previousId);
    if (indexOf(targetId) < 0)
        return;
    m_currentId = targetId;
    loadCurrentIntoEditor();
    emit currentChanged();
}

void Backend::selectNoteById(const QString &id) {
    if (indexOf(id) < 0)
        return;
    if (!m_query.isEmpty()) {
        m_query.clear();
        emit queryChanged();
    }
    if (m_currentId != id) {
        const QString previousId = m_currentId;
        flushCurrent();
        removeEmptyDraft(previousId);
        if (indexOf(id) < 0)
            return;
        m_currentId = id;
        rebuildVisible();
        emit notesChanged();
        loadCurrentIntoEditor();
    } else {
        rebuildVisible();
        emit notesChanged();
    }
    emit currentChanged();
}

void Backend::selectRelative(int delta) {
    if (m_visible.isEmpty())
        return;
    const int current = currentIndex();
    const int next = current < 0 ? (delta < 0 ? m_visible.size() - 1 : 0)
                                 : qBound(0, current + delta, m_visible.size() - 1);
    if (next != current)
        selectNote(next);
}

void Backend::deleteCurrent() {
    const int index = indexOf(m_currentId);
    if (index < 0)
        return;
    const QString removedId = m_entries.at(index).id;
    const Entry entry = m_entries.at(index);
    if (entry.onDisk) {
        QString error;
        if (!m_store.remove(entry.id, &error)) {
            setProblem(QStringLiteral("delete"), error);
            return;
        }
    }
    m_saveTimer.stop();
    setPending(false);
    if (m_problem == QStringLiteral("delete"))
        setProblem({}, {});

    const int oldVisible = int(m_visible.indexOf(index));
    m_entries.removeAt(index);
    m_currentId.clear();
    // A failed autosave belonged to the note just deleted unless another
    // unsaved note is still waiting.
    if (m_problem == QStringLiteral("save")) {
        const bool anyDirty = std::any_of(m_entries.cbegin(), m_entries.cend(),
                                          [](const Entry &remaining) { return remaining.dirty; });
        if (!anyDirty)
            setProblem({}, {});
    }
    emit totalCountChanged();
    emit noteRemoved(removedId);
    rebuildVisible();
    emit notesChanged();

    if (!m_visible.isEmpty()) {
        const int next = oldVisible < 0 ? 0 : qBound(0, oldVisible, int(m_visible.size()) - 1);
        m_currentId = m_entries.at(m_visible.at(next)).id;
        loadCurrentIntoEditor();
    } else if (m_query.isEmpty()) {
        const Note draft{NoteStore::newId(), {}, QDateTime::currentMSecsSinceEpoch()};
        m_entries.append(entryFor(draft, false));
        m_currentId = m_entries.constLast().id;
        emit totalCountChanged();
        rebuildVisible();
        emit notesChanged();
        loadCurrentIntoEditor();
    } else {
        loadCurrentIntoEditor();
    }
    emit currentChanged();
}

bool Backend::flush() {
    m_saveTimer.stop();
    setPending(false);
    bool ok = true;
    QString firstError;
    for (int i = 0; i < m_entries.size(); ++i) {
        if (!m_entries.at(i).dirty)
            continue;
        QString error;
        if (!saveEntry(i, &error)) {
            ok = false;
            if (firstError.isEmpty())
                firstError = error;
        }
    }
    if (!ok)
        setProblem(QStringLiteral("save"), firstError);
    else if (m_problem == QStringLiteral("save"))
        setProblem({}, {});
    return ok;
}

void Backend::dismissProblem() {
    setProblem({}, {});
}

void Backend::setPending(bool pending) {
    if (pending == m_pending)
        return;
    m_pending = pending;
    emit pendingChanged();
}

void Backend::setProblem(const QString &problem, const QString &detail) {
    if (problem == m_problem && detail == m_problemDetail)
        return;
    m_problem = problem;
    m_problemDetail = detail;
    emit problemChanged();
}
