#pragma once

#include <QList>
#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QWindow>

class Backend;
class QQmlComponent;
class QQmlEngine;
class QQuickWindow;
class QScreen;

// Desktop notes: each pinned note gets its own small, frameless window. On
// Wayland it is a layer-shell surface on the bottom layer: above the wallpaper
// and below normal windows, so it sits on the desktop without covering other
// programs or joining the tiling layout. Elsewhere (tests, X11, offscreen) a
// normal always-at-the-bottom window stands in for it. Positions, sizes and
// the set of pinned notes are kept in desktop.json.
class DesktopNotes : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList pinnedIds READ pinnedIds NOTIFY pinnedChanged)
    Q_PROPERTY(bool quitting READ quitting NOTIFY quittingChanged)

public:
    explicit DesktopNotes(QQmlEngine *engine, Backend *backend, QObject *parent = nullptr);
    ~DesktopNotes() override;

    // Load desktop.json and open its notes. Call once the engine's context
    // properties (backend, theme, desktopNotes) are in place.
    void restore();

    QStringList pinnedIds() const;
    bool quitting() const { return m_quitting; }
    void setQuitting(bool quitting);
    QQuickWindow *firstWindow() const;

    Q_INVOKABLE bool isPinned(const QString &id) const;
    Q_INVOKABLE void toggle(const QString &id);
    Q_INVOKABLE void pin(const QString &id);
    Q_INVOKABLE void unpin(const QString &id);
    Q_INVOKABLE void openInMain(const QString &id);
    Q_INVOKABLE void showMain();
    Q_INVOKABLE void setMainWindow(QObject *window);
    Q_INVOKABLE void startDrag(const QString &id, qreal globalX, qreal globalY);
    Q_INVOKABLE void dragTo(const QString &id, qreal globalX, qreal globalY);
    Q_INVOKABLE void startResize(const QString &id, qreal globalX, qreal globalY);
    Q_INVOKABLE void resizeTo(const QString &id, qreal globalX, qreal globalY);
    Q_INVOKABLE void prepareToQuit();

signals:
    void pinnedChanged();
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
        QPointer<QQuickWindow> window;
        QPoint dragOffset;
        QPoint resizeCursor;
        QSize resizeStart;
    };

    int indexOf(const QString &id) const;
    QScreen *screenFor(const Geometry &geometry) const;
    void clampGeometry(Geometry &geometry) const;
    Geometry defaultGeometry() const;
    void createWindow(Pin &pin);
    void applyGeometry(const Pin &pin);
    void load();
    void save();
    void scheduleSave();
    QString geometryFilePath() const;

    QQmlEngine *m_engine = nullptr;
    Backend *m_backend = nullptr;
    QQmlComponent *m_component = nullptr;
    QPointer<QWindow> m_mainWindow;
    QList<Pin> m_pins;
    QTimer m_saveTimer;
    bool m_restored = false;
    bool m_layerShell = false;
    bool m_quitting = false;
};
