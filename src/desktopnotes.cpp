#include "desktopnotes.h"

#include "backend.h"

#include <LayerShellQt/Window>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMouseEvent>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QRegion>
#include <QSaveFile>
#include <QScreen>
#include <QTimer>
#include <algorithm>

namespace {

constexpr int MinDesktopWidth = 220;
constexpr int MinDesktopHeight = 160;
constexpr int MaxDesktopWidth = 900;
constexpr int MaxDesktopHeight = 900;

} // namespace

DesktopNotes::DesktopNotes(QQmlEngine *engine, Backend *backend, QObject *parent)
    : QObject(parent), m_engine(engine), m_backend(backend) {
    m_layerShell = QGuiApplication::platformName().contains(QStringLiteral("wayland"), Qt::CaseInsensitive);
    // The offscreen test platform has no input masks (and says so on every
    // call); Wayland and X11 do.
    m_windowMasks = QGuiApplication::platformName().compare(QStringLiteral("offscreen"), Qt::CaseInsensitive) != 0;
    m_component = new QQmlComponent(m_engine, QUrl(QStringLiteral("qrc:/DesktopCanvas.qml")), this);
    if (m_component->isError()) {
        for (const QQmlError &error : m_component->errors())
            qWarning().noquote() << error.toString();
    }
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(250);
    connect(&m_saveTimer, &QTimer::timeout, this, &DesktopNotes::save);
    connect(m_backend, &Backend::noteRemoved, this, &DesktopNotes::unpin);

    // Hyprland stacks layers on the same level chronologically: newer on top.
    // Omarchy's animated background opens a transparent click-catcher named
    // omarchy-background on the bottom layer; if it opens after our canvases it
    // would swallow notes' mouse input. Remapping the canvases when that
    // layer opens keeps them above it while staying on the bottom layer.
    m_remapTimer.setSingleShot(true);
    m_remapTimer.setInterval(60);
    connect(&m_remapTimer, &QTimer::timeout, this, &DesktopNotes::remapCanvases);
    if (m_layerShell)
        watchHyprlandEvents();
}

DesktopNotes::~DesktopNotes() {
    m_quitting = true;
    m_saveTimer.stop();
    m_remapTimer.stop();
    m_reconnectTimer.stop();
    m_events.disconnect(this);
    for (Canvas &canvas : m_canvases) {
        if (canvas.window) {
            canvas.window->close();
            delete canvas.window.data();
        }
    }
    m_canvases.clear();
}

void DesktopNotes::watchHyprlandEvents() {
    const QString signature = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
    if (signature.isEmpty())
        return;
    const QString events = qEnvironmentVariable("XDG_RUNTIME_DIR") + QStringLiteral("/hypr/") + signature
        + QStringLiteral("/.socket2.sock");
    connect(&m_events, &QLocalSocket::readyRead, this, [this] {
        while (m_events.canReadLine()) {
            if (m_events.readLine().trimmed() == QByteArrayLiteral("openlayer>>omarchy-background"))
                m_remapTimer.start();
        }
    });
    connect(&m_events, &QLocalSocket::connected, this, [this] {
        m_reconnectTimer.setInterval(1000);
    });
    // A socket that can't be reached or drops is tried again, less often each time.
    m_reconnectTimer.setSingleShot(true);
    m_reconnectTimer.setInterval(1000);
    connect(&m_events, &QLocalSocket::disconnected, &m_reconnectTimer, qOverload<>(&QTimer::start));
    connect(&m_events, &QLocalSocket::errorOccurred, &m_reconnectTimer, qOverload<>(&QTimer::start));
    connect(&m_reconnectTimer, &QTimer::timeout, this, [this, events] {
        m_reconnectTimer.setInterval(std::min(m_reconnectTimer.interval() * 2, 60000));
        m_events.abort();
        m_events.connectToServer(events, QIODevice::ReadOnly);
    });
    m_events.connectToServer(events, QIODevice::ReadOnly);
}

void DesktopNotes::remapCanvases() {
    if (m_canvases.isEmpty() || !m_restored || m_quitting)
        return;
    // Create the new surfaces first so the app is never momentarily without a
    // window while the main window is hidden, then close the old ones. A
    // freshly mapped layer surface lands after the background layer in
    // Hyprland's bottom layer.
    const QList<Canvas> old = m_canvases;
    m_canvases.clear();
    syncCanvases();
    for (const Canvas &canvas : old) {
        if (canvas.window) {
            canvas.window->close();
            canvas.window->deleteLater();
        }
    }
}

QString DesktopNotes::geometryFilePath() const {
    return m_backend->dataDirectory() + QStringLiteral("/desktop.json");
}

QString DesktopNotes::screenKey(QScreen *screen) {
    return screen && !screen->name().isEmpty() ? screen->name() : QStringLiteral("@primary");
}

QStringList DesktopNotes::pinnedIds() const {
    QStringList ids;
    for (const Pin &pin : m_pins)
        ids << pin.id;
    return ids;
}

QVariantMap DesktopNotes::notesByScreen() const {
    QVariantMap map;
    for (const Pin &pin : m_pins) {
        const QString key = canvasKeyFor(pin);
        QVariantList notes = map.value(key).toList();
        notes.append(QVariantMap{{QStringLiteral("id"), pin.id},
                                 {QStringLiteral("x"), pin.geometry.x},
                                 {QStringLiteral("y"), pin.geometry.y},
                                 {QStringLiteral("width"), pin.geometry.width},
                                 {QStringLiteral("height"), pin.geometry.height}});
        map.insert(key, notes);
    }
    return map;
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
    for (const Canvas &canvas : m_canvases)
        if (canvas.window)
            return canvas.window;
    return nullptr;
}

QRect DesktopNotes::firstNoteRect() const {
    if (m_pins.isEmpty())
        return {};
    const Geometry &geometry = m_pins.constFirst().geometry;
    return QRect(geometry.x, geometry.y, geometry.width, geometry.height);
}

QScreen *DesktopNotes::screenFor(const Geometry &geometry) const {
    for (QScreen *screen : QGuiApplication::screens())
        if (screen->name() == geometry.screen)
            return screen;
    return QGuiApplication::primaryScreen();
}

QString DesktopNotes::canvasKeyFor(const Pin &pin) const {
    return screenKey(screenFor(pin.geometry));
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

void DesktopNotes::ensureCanvas(const QString &key) {
    for (const Canvas &canvas : m_canvases)
        if (canvas.screenKey == key)
            return;
    if (!m_component || m_component->isError())
        return;
    QScreen *screen = nullptr;
    for (QScreen *candidate : QGuiApplication::screens()) {
        if (screenKey(candidate) == key) {
            screen = candidate;
            break;
        }
    }
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    if (!screen)
        return;

    QObject *object = m_component->createWithInitialProperties({{QStringLiteral("screenKey"), key}});
    auto *window = qobject_cast<QQuickWindow *>(object);
    if (!window) {
        delete object;
        return;
    }
    Canvas canvas;
    canvas.screenKey = key;
    canvas.window = window;
    m_canvases.append(canvas);

    QRegion mask;
    for (const Pin &pin : m_pins) {
        if (canvasKeyFor(pin) == key)
            mask += QRect(pin.geometry.x, pin.geometry.y, pin.geometry.width, pin.geometry.height);
    }

    if (m_layerShell) {
        if (auto *layer = LayerShellQt::Window::get(window)) {
            // One full-screen surface on the bottom layer: above the wallpaper
            // and below normal windows. The input mask keeps everything but
            // the cards click-through.
            layer->setLayer(LayerShellQt::Window::LayerBottom);
            layer->setAnchors(LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop)
                              | LayerShellQt::Window::AnchorLeft | LayerShellQt::Window::AnchorRight
                              | LayerShellQt::Window::AnchorBottom);
            layer->setExclusiveZone(-1);
            layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityOnDemand);
            layer->setScope(QStringLiteral("oma-note"));
            layer->setActivateOnShow(false);
            layer->setCloseOnDismissed(false);
            layer->setScreen(screen);
            layer->setMargins(QMargins(0, 0, 0, 0));
            layer->setDesiredSize(screen->geometry().size());
        }
        window->resize(screen->geometry().size());
    } else {
        // Offscreen tests, X11 and other platforms: a full-screen frameless
        // tool window kept at the bottom, with the same input mask.
        window->setFlags(window->flags() | Qt::FramelessWindowHint | Qt::WindowStaysOnBottomHint | Qt::Tool);
        window->setPosition(screen->geometry().topLeft());
        window->resize(screen->geometry().size());
    }
    if (m_windowMasks)
        window->setMask(mask);
    window->installEventFilter(this);
    window->show();
}

bool DesktopNotes::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() == QEvent::MouseButtonPress) {
        auto *window = qobject_cast<QQuickWindow *>(watched);
        if (window && m_canvases.end() != std::find_if(m_canvases.begin(), m_canvases.end(), [window](const Canvas &c) {
                return c.window == window;
            })) {
            const auto *mouse = static_cast<QMouseEvent *>(event);
            QMetaObject::invokeMethod(window, "raiseCardAt", Q_ARG(QVariant, mouse->position().x()),
                                      Q_ARG(QVariant, mouse->position().y()));
        }
    }
    return QObject::eventFilter(watched, event);
}

void DesktopNotes::syncCanvases() {
    for (const Pin &pin : m_pins)
        ensureCanvas(canvasKeyFor(pin));
    emit notesChanged();
    for (int i = m_canvases.size() - 1; i >= 0; --i) {
        const Canvas &canvas = m_canvases.at(i);
        QRegion mask;
        for (const Pin &pin : m_pins) {
            if (canvasKeyFor(pin) == canvas.screenKey)
                mask += QRect(pin.geometry.x, pin.geometry.y, pin.geometry.width, pin.geometry.height);
        }
        if (mask.isEmpty()) {
            if (canvas.window) {
                canvas.window->close();
                canvas.window->deleteLater();
            }
            m_canvases.removeAt(i);
        } else if (canvas.window && m_windowMasks) {
            canvas.window->setMask(mask);
        }
    }
}

void DesktopNotes::restore() {
    if (m_restored)
        return;
    m_restored = true;
    load();
    emit pinnedChanged();
    if (!m_pins.isEmpty())
        syncCanvases();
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
    save();
    emit pinnedChanged();
    syncCanvases();
}

void DesktopNotes::unpin(const QString &id) {
    const int index = indexOf(id);
    if (index < 0)
        return;
    m_pins.removeAt(index);
    save();
    emit pinnedChanged();
    syncCanvases();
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

void DesktopNotes::updateGeometry(const QString &id, int x, int y, int width, int height, bool commit) {
    const int index = indexOf(id);
    if (index < 0)
        return;
    Pin &pin = m_pins[index];
    QScreen *screen = screenFor(pin.geometry);
    if (!screen)
        return;
    const QSize area = screen->geometry().size();
    pin.geometry.width = qBound(MinDesktopWidth, width, qMin(MaxDesktopWidth, qMax(MinDesktopWidth, area.width())));
    pin.geometry.height = qBound(MinDesktopHeight, height, qMin(MaxDesktopHeight, qMax(MinDesktopHeight, area.height())));
    pin.geometry.x = qBound(0, x, qMax(0, area.width() - pin.geometry.width));
    pin.geometry.y = qBound(0, y, qMax(0, area.height() - pin.geometry.height));
    if (!commit) {
        scheduleSave();
        return;
    }
    m_saveTimer.stop();
    const QString key = canvasKeyFor(pin);
    for (const Canvas &canvas : m_canvases) {
        if (canvas.screenKey != key || !canvas.window || !m_windowMasks)
            continue;
        QRegion mask;
        for (const Pin &other : m_pins) {
            if (canvasKeyFor(other) == key)
                mask += QRect(other.geometry.x, other.geometry.y, other.geometry.width, other.geometry.height);
        }
        canvas.window->setMask(mask);
    }
    save();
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
