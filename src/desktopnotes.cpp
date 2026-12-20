#include "desktopnotes.h"

#include "backend.h"

#include <LayerShellQt/Window>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QSaveFile>
#include <QScreen>
#include <QTimer>
#include <cmath>

namespace {

constexpr int MinDesktopWidth = 220;
constexpr int MinDesktopHeight = 160;
constexpr int MaxDesktopWidth = 900;
constexpr int MaxDesktopHeight = 900;

} // namespace

DesktopNotes::DesktopNotes(QQmlEngine *engine, Backend *backend, QObject *parent)
    : QObject(parent), m_engine(engine), m_backend(backend) {
    m_layerShell = QGuiApplication::platformName().contains(QStringLiteral("wayland"), Qt::CaseInsensitive);
    m_component = new QQmlComponent(m_engine, QUrl(QStringLiteral("qrc:/DesktopNote.qml")), this);
    if (m_component->isError()) {
        for (const QQmlError &error : m_component->errors())
            qWarning().noquote() << error.toString();
    }
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(250);
    connect(&m_saveTimer, &QTimer::timeout, this, &DesktopNotes::save);
    connect(m_backend, &Backend::noteRemoved, this, &DesktopNotes::unpin);
}

DesktopNotes::~DesktopNotes() {
    m_quitting = true;
    m_saveTimer.stop();
    for (Pin &pin : m_pins) {
        if (pin.window) {
            pin.window->close();
            delete pin.window.data();
        }
    }
    m_pins.clear();
}

QString DesktopNotes::geometryFilePath() const {
    return m_backend->dataDirectory() + QStringLiteral("/desktop.json");
}

QStringList DesktopNotes::pinnedIds() const {
    QStringList ids;
    for (const Pin &pin : m_pins)
        ids << pin.id;
    return ids;
}

int DesktopNotes::indexOf(const QString &id) const {
    for (int i = 0; i < m_pins.size(); ++i)
        if (m_pins.at(i).id == id)
            return i;
    return -1;
}

bool DesktopNotes::isPinned(const QString &id) const {
    return indexOf(id) >= 0;
}

QQuickWindow *DesktopNotes::firstWindow() const {
    for (const Pin &pin : m_pins)
        if (pin.window)
            return pin.window;
    return nullptr;
}

QScreen *DesktopNotes::screenFor(const Geometry &geometry) const {
    for (QScreen *screen : QGuiApplication::screens())
        if (screen->name() == geometry.screen)
            return screen;
    return QGuiApplication::primaryScreen();
}

void DesktopNotes::clampGeometry(Geometry &geometry) const {
    QScreen *screen = nullptr;
    for (QScreen *candidate : QGuiApplication::screens()) {
        if (candidate->name() == geometry.screen) {
            screen = candidate;
            break;
        }
    }
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    if (!screen)
        return;
    geometry.screen = screen->name();
    const QSize area = screen->geometry().size();
    geometry.width = qBound(MinDesktopWidth, geometry.width, qMin(MaxDesktopWidth, qMax(MinDesktopWidth, area.width())));
    geometry.height = qBound(MinDesktopHeight, geometry.height, qMin(MaxDesktopHeight, qMax(MinDesktopHeight, area.height())));
    geometry.x = qBound(0, geometry.x, qMax(0, area.width() - geometry.width));
    geometry.y = qBound(0, geometry.y, qMax(0, area.height() - geometry.height));
}

DesktopNotes::Geometry DesktopNotes::defaultGeometry() const {
    Geometry geometry;
    QScreen *screen = m_mainWindow ? m_mainWindow->screen() : nullptr;
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    if (!screen)
        return geometry;
    geometry.screen = screen->name();
    geometry.width = 300;
    geometry.height = 260;
    const QSize area = screen->geometry().size();
    const int offset = (m_pins.size() % 6) * 28;
    geometry.x = area.width() - geometry.width - 44 - offset;
    geometry.y = 72 + offset;
    clampGeometry(geometry);
    return geometry;
}

void DesktopNotes::load() {
    m_pins.clear();
    QFile file(geometryFilePath());
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    for (const QJsonValue &value : root.value(QStringLiteral("notes")).toArray()) {
        const QJsonObject object = value.toObject();
        const QString id = object.value(QStringLiteral("id")).toString();
        if (!NoteStore::validId(id) || indexOf(id) >= 0 || !m_backend->hasNoteId(id))
            continue;
        Pin pin;
        pin.id = id;
        pin.geometry.screen = object.value(QStringLiteral("screen")).toString();
        pin.geometry.x = object.value(QStringLiteral("x")).toInt();
        pin.geometry.y = object.value(QStringLiteral("y")).toInt();
        pin.geometry.width = object.value(QStringLiteral("width")).toInt(300);
        pin.geometry.height = object.value(QStringLiteral("height")).toInt(260);
        clampGeometry(pin.geometry);
        m_pins.append(pin);
    }
}

void DesktopNotes::save() {
    m_saveTimer.stop();
    const QString directory = m_backend->dataDirectory();
    if (!QDir().mkpath(directory)) {
        qWarning().noquote() << "oma-note: could not create" << directory;
        return;
    }
    QJsonArray notes;
    for (const Pin &pin : m_pins) {
        notes.append(QJsonObject{{QStringLiteral("id"), pin.id},
                                 {QStringLiteral("screen"), pin.geometry.screen},
                                 {QStringLiteral("x"), pin.geometry.x},
                                 {QStringLiteral("y"), pin.geometry.y},
                                 {QStringLiteral("width"), pin.geometry.width},
                                 {QStringLiteral("height"), pin.geometry.height}});
    }
    const QJsonObject root{{QStringLiteral("version"), 1}, {QStringLiteral("notes"), notes}};
    QSaveFile file(geometryFilePath());
    // A folder that can't hold the temporary file must fail rather than
    // truncate the saved layout in place.
    file.setDirectWriteFallback(false);
    const QByteArray bytes = QJsonDocument(root).toJson();
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        qWarning().noquote() << "oma-note: could not save" << file.fileName() << ":" << file.errorString();
}

void DesktopNotes::scheduleSave() {
    m_saveTimer.start();
}

void DesktopNotes::createWindow(Pin &pin) {
    if (!m_component || m_component->isError())
        return;
    QObject *object = m_component->createWithInitialProperties({{QStringLiteral("noteId"), pin.id}});
    auto *window = qobject_cast<QQuickWindow *>(object);
    if (!window) {
        delete object;
        return;
    }
    pin.window = window;
    QScreen *screen = screenFor(pin.geometry);
    if (m_layerShell) {
        if (auto *layer = LayerShellQt::Window::get(window)) {
            // Bottom sits above the background and below normal windows:
            // other programs cover the note, and the note never covers them.
            layer->setLayer(LayerShellQt::Window::LayerBottom);
            layer->setAnchors(LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop)
                              | LayerShellQt::Window::AnchorLeft);
            layer->setExclusiveZone(-1);
            layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityOnDemand);
            layer->setScope(QStringLiteral("oma-note"));
            layer->setActivateOnShow(false);
            layer->setCloseOnDismissed(false);
            if (screen)
                layer->setScreen(screen);
            layer->setMargins(QMargins(pin.geometry.x, pin.geometry.y, 0, 0));
            layer->setDesiredSize(QSize(pin.geometry.width, pin.geometry.height));
        }
        window->resize(pin.geometry.width, pin.geometry.height);
    } else {
        // Offscreen tests, X11 and other platforms: an ordinary frameless
        // tool window kept at the bottom in the same place.
        window->setFlags(window->flags() | Qt::FramelessWindowHint | Qt::WindowStaysOnBottomHint | Qt::Tool);
        if (screen)
            window->setPosition(screen->geometry().topLeft() + QPoint(pin.geometry.x, pin.geometry.y));
        window->resize(pin.geometry.width, pin.geometry.height);
    }
    window->show();
}

void DesktopNotes::applyGeometry(const Pin &pin) {
    if (!pin.window)
        return;
    QQuickWindow *window = pin.window;
    QScreen *screen = screenFor(pin.geometry);
    if (m_layerShell) {
        if (auto *layer = LayerShellQt::Window::get(window)) {
            layer->setMargins(QMargins(pin.geometry.x, pin.geometry.y, 0, 0));
            const QSize size(pin.geometry.width, pin.geometry.height);
            if (window->size() != size) {
                layer->setDesiredSize(size);
                window->resize(size);
            }
        }
    } else {
        if (screen)
            window->setPosition(screen->geometry().topLeft() + QPoint(pin.geometry.x, pin.geometry.y));
        window->resize(pin.geometry.width, pin.geometry.height);
    }
}

void DesktopNotes::restore() {
    if (m_restored)
        return;
    m_restored = true;
    load();
    for (Pin &pin : m_pins)
        createWindow(pin);
}

void DesktopNotes::pin(const QString &id) {
    if (indexOf(id) >= 0)
        return;
    if (!m_restored) {
        m_restored = true;
        load();
    }
    if (!m_backend->hasNoteId(id))
        return;
    // An empty new note is written before it is pinned, so the pin still has
    // a note to point at after a restart.
    if (!m_backend->persistNote(id))
        return;
    Pin pin;
    pin.id = id;
    pin.geometry = defaultGeometry();
    m_pins.append(pin);
    createWindow(m_pins.last());
    save();
    emit pinnedChanged();
}

void DesktopNotes::unpin(const QString &id) {
    const int index = indexOf(id);
    if (index < 0)
        return;
    QPointer<QQuickWindow> window = m_pins.at(index).window;
    m_pins.removeAt(index);
    if (window) {
        window->close();
        window->deleteLater();
    }
    save();
    emit pinnedChanged();
    // With the main window hidden, the last desktop note leaving means there
    // is nothing left to show.
    if (!m_quitting && m_pins.isEmpty() && m_mainWindow && !m_mainWindow->isVisible())
        QTimer::singleShot(0, qApp, &QCoreApplication::quit);
}

void DesktopNotes::toggle(const QString &id) {
    if (indexOf(id) >= 0)
        unpin(id);
    else
        pin(id);
}

void DesktopNotes::openInMain(const QString &id) {
    emit openRequested(id);
}

void DesktopNotes::showMain() {
    emit openRequested(QString());
}

void DesktopNotes::setMainWindow(QObject *window) {
    m_mainWindow = qobject_cast<QWindow *>(window);
}

void DesktopNotes::startDrag(const QString &id, qreal globalX, qreal globalY) {
    const int index = indexOf(id);
    if (index < 0)
        return;
    Pin &pin = m_pins[index];
    QScreen *screen = screenFor(pin.geometry);
    if (!screen)
        return;
    const QPoint topLeft = screen->geometry().topLeft() + QPoint(pin.geometry.x, pin.geometry.y);
    pin.dragOffset = QPoint(qRound(globalX), qRound(globalY)) - topLeft;
}

void DesktopNotes::dragTo(const QString &id, qreal globalX, qreal globalY) {
    const int index = indexOf(id);
    if (index < 0)
        return;
    Pin &pin = m_pins[index];
    QScreen *screen = screenFor(pin.geometry);
    if (!screen)
        return;
    const QPoint topLeft = QPoint(qRound(globalX), qRound(globalY)) - pin.dragOffset;
    const QPoint local = topLeft - screen->geometry().topLeft();
    const QSize area = screen->geometry().size();
    pin.geometry.x = qBound(0, local.x(), qMax(0, area.width() - pin.geometry.width));
    pin.geometry.y = qBound(0, local.y(), qMax(0, area.height() - pin.geometry.height));
    applyGeometry(pin);
    scheduleSave();
}

void DesktopNotes::startResize(const QString &id, qreal globalX, qreal globalY) {
    const int index = indexOf(id);
    if (index < 0)
        return;
    Pin &pin = m_pins[index];
    pin.resizeCursor = QPoint(qRound(globalX), qRound(globalY));
    pin.resizeStart = QSize(pin.geometry.width, pin.geometry.height);
}

void DesktopNotes::resizeTo(const QString &id, qreal globalX, qreal globalY) {
    const int index = indexOf(id);
    if (index < 0)
        return;
    Pin &pin = m_pins[index];
    QScreen *screen = screenFor(pin.geometry);
    if (!screen)
        return;
    const QPoint delta = QPoint(qRound(globalX), qRound(globalY)) - pin.resizeCursor;
    const QSize area = screen->geometry().size();
    const int maxWidth = qBound(MinDesktopWidth, qMin(MaxDesktopWidth, area.width() - pin.geometry.x), MaxDesktopWidth);
    const int maxHeight = qBound(MinDesktopHeight, qMin(MaxDesktopHeight, area.height() - pin.geometry.y), MaxDesktopHeight);
    pin.geometry.width = qBound(MinDesktopWidth, pin.resizeStart.width() + delta.x(), maxWidth);
    pin.geometry.height = qBound(MinDesktopHeight, pin.resizeStart.height() + delta.y(), maxHeight);
    applyGeometry(pin);
    scheduleSave();
}

void DesktopNotes::setQuitting(bool quitting) {
    if (m_quitting == quitting)
        return;
    m_quitting = quitting;
    emit quittingChanged();
}

void DesktopNotes::prepareToQuit() {
    if (m_saveTimer.isActive())
        save();
    setQuitting(true);
}
