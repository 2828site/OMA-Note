#pragma once

#include <QList>
#include <QLocalSocket>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>
#include <QWindow>

class Backend;
class QEvent;
class QQmlComponent;
class QQmlEngine;
class QQuickWindow;
class QScreen;

// Desktop notes: pinned notes are drawn as cards inside one transparent,
// full-screen layer-shell surface per monitor, on the bottom layer (above the
// wallpaper, below normal windows). The surface's input mask covers only the
// cards, so the rest of the desktop stays click-through, and because the
// surface itself never moves, dragging and resizing cards inside it stays
// smooth. Omarchy's animated video background opens a click-catching bottom
// layer of its own; when that layer opens, our canvases are remapped to stay
// above it in the same bottom layer. Elsewhere (tests, X11, offscreen) a
// full-screen always-at-the-bottom window stands in for the layer surface.
// Positions, sizes and the set of pinned notes are kept in desktop.json.
class DesktopNotes : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList pinnedIds READ pinnedIds NOTIFY pinnedChanged)
    Q_PROPERTY(QVariantMap notesByScreen READ notesByScreen NOTIFY notesChanged)
    Q_PROPERTY(bool quitting READ quitting NOTIFY quittingChanged)

public:
    explicit DesktopNotes(QQmlEngine *engine, Backend *backend, QObject *parent = nullptr);
    ~DesktopNotes() override;

    // Load desktop.json and open its notes. Call once the engine's context
    // properties (backend, theme, desktopNotes) are in place.
    void restore();

    QStringList pinnedIds() const;
    QVariantMap notesByScreen() const;
    bool quitting() const { return m_quitting; }
    void setQuitting(bool quitting);
    QQuickWindow *firstWindow() const;
    QRect firstNoteRect() const;

    Q_INVOKABLE bool isPinned(const QString &id) const;
    Q_INVOKABLE void toggle(const QString &id);
    Q_INVOKABLE void pin(const QString &id);
    Q_INVOKABLE void unpin(const QString &id);
    Q_INVOKABLE void openInMain(const QString &id);
    Q_INVOKABLE void showMain();
    Q_INVOKABLE void setMainWindow(QObject *window);
    // Cards report their new rectangle while moving or resizing; the final
    // commit also refreshes the input mask and writes desktop.json at once.
    Q_INVOKABLE void updateGeometry(const QString &id, int x, int y, int width, int height, bool commit);
    Q_INVOKABLE void prepareToQuit();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

signals:
    void pinnedChanged();
    void notesChanged();
    void quittingChanged();
    void openRequested(const QString &noteId);

private:
    struct Geometry {
        QString screen;
        int x = 0;
        int y = 0;
        int width = 300;
        int height = 260;
    };
    struct Pin {
        QString id;
        Geometry geometry;
    };
    struct Canvas {
        QString screenKey;
        QPointer<QQuickWindow> window;
    };

    int indexOf(const QString &id) const;
    static QString screenKey(QScreen *screen);
    QScreen *screenFor(const Geometry &geometry) const;
    QString canvasKeyFor(const Pin &pin) const;
    void clampGeometry(Geometry &geometry) const;
    Geometry defaultGeometry() const;
    void ensureCanvas(const QString &key);
    void syncCanvases();
    void remapCanvases();
    void watchHyprlandEvents();
    void load();
    void save();
    void scheduleSave();
    QString geometryFilePath() const;

    QQmlEngine *m_engine = nullptr;
    Backend *m_backend = nullptr;
    QQmlComponent *m_component = nullptr;
    QPointer<QWindow> m_mainWindow;
    QList<Pin> m_pins;
    QList<Canvas> m_canvases;
    QTimer m_saveTimer;
    QTimer m_remapTimer;
    QTimer m_reconnectTimer;
    QLocalSocket m_events;
    bool m_restored = false;
    bool m_layerShell = false;
    bool m_windowMasks = false;
    bool m_quitting = false;
};
