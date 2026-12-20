// oma-note — quick notes that save as you type, and can sit on the desktop.

#include <QGuiApplication>
#include <QIcon>
#include <QImage>
#include <QKeySequence>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>
#include <unistd.h>

#include "backend.h"
#include "cli.h"
#include "desktopnotes.h"
#include "theme.h"
#include "translator.h"

namespace {

// One running instance per user. `oma-note open` while the app is already
// running (maybe only with desktop notes, its main window closed) brings the
// main window forward instead of starting a second writer on the same notes.
QString serverName() {
    // A test can run beside an already running copy without taking its socket.
    const QString override = qEnvironmentVariable("OMA_NOTE_SOCKET");
    if (!override.isEmpty())
        return override;
    return QStringLiteral("oma-note-%1").arg(static_cast<qulonglong>(::getuid()));
}

bool notifyRunningInstance(const QString &name) {
    QLocalSocket socket;
    socket.connectToServer(name);
    if (!socket.waitForConnected(300))
        return false;
    socket.write("open\n");
    socket.waitForBytesWritten(300);
    socket.disconnectFromServer();
    return true;
}

} // namespace

int main(int argc, char *argv[]) {
    // Only `oma-note open` (which the launcher runs) shows the window. Bare
    // `oma-note`, the note commands, help and version need no display, so they
    // must not wait on Wayland when run from a script.
    const bool windowed = argc > 1 && qstrcmp(argv[1], "open") == 0;
    if (!windowed)
        qputenv("QT_QPA_PLATFORM", "offscreen");

    QGuiApplication app(argc, argv);
    app.setApplicationName("oma-note");
    app.setApplicationVersion("0.2.0");
    if (!windowed)
        return runCli(app.arguments());

    const QString socketName = serverName();
    if (notifyRunningInstance(socketName))
        return 0;

    // Matches the window to oma-note.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon. The compiled-in copy covers
    // a run from build/, and needs qt6-svg's icon engine.
    app.setDesktopFileName("oma-note");
    app.setWindowIcon(QIcon::fromTheme("oma-note", QIcon(":/oma-note.svg")));

    QQuickStyle::setStyle("Material");

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    Backend backend;

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);

    // The desktop note windows are created from the same QML engine, once its
    // context has the objects they read.
    DesktopNotes desktopNotes(&engine, &backend);
    engine.rootContext()->setContextProperty("desktopNotes", &desktopNotes);

    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;
    desktopNotes.restore();

    QLocalServer server;
    QObject::connect(&server, &QLocalServer::newConnection, &app, [&server, &desktopNotes] {
        while (QLocalSocket *connection = server.nextPendingConnection()) {
            QObject::connect(connection, &QLocalSocket::disconnected, connection, &QObject::deleteLater);
            connection->readAll();
            desktopNotes.showMain();
        }
    });
    QLocalServer::removeServer(socketName);
    if (!server.listen(socketName))
        qWarning().noquote() << "oma-note: could not listen on" << socketName << ":" << server.errorString();

    // Whatever path ends the app, pending edits and the desktop note layout
    // are written before it exits, and desktop windows must not misread the
    // teardown as the person unpinning them.
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, [&desktopNotes, &backend] {
        desktopNotes.prepareToQuit();
        backend.flush();
    });

    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display: size it to OMARCHY_LOOK_SIZE when given,
    // press the keys in OMARCHY_LOOK_KEYS through the window's Shortcuts,
    // save it once it has settled, and quit. OMARCHY_LOOK_DESKTOP=1 captures
    // a desktop note instead of the main window.
    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()); window && size.size() == 2)
            window->resize(size[0].toInt(), size[1].toInt());
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [&engine, key = QKeySequence(keys[i])] {
                for (QObject *shortcut : engine.rootObjects().constFirst()->findChildren<QObject *>()) {
                    if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
                        && shortcut->property("enabled").toBool()
                        && QKeySequence(shortcut->property("sequence").toString()) == key) {
                        QMetaObject::invokeMethod(shortcut, "activated");
                        break;
                    }
                }
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [&engine, &desktopNotes, shot] {
            if (qEnvironmentVariableIsSet("OMARCHY_LOOK_DESKTOP")) {
                if (QQuickWindow *desktopWindow = desktopNotes.firstWindow()) {
                    // The desktop notes live as cards in a full-screen surface;
                    // crop the capture to the first card.
                    QImage image = desktopWindow->grabWindow();
                    const QRect noteRect = desktopNotes.firstNoteRect();
                    if (!noteRect.isEmpty() && image.rect().contains(noteRect))
                        image = image.copy(noteRect);
                    image.save(shot);
                    QCoreApplication::quit();
                    return;
                }
            }
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()))
                window->grabWindow().save(shot);
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
