// omasip — one line on what it does.

#include <QFont>
#include <QGuiApplication>
#include <QIcon>
#include <QKeySequence>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>
#ifdef OMASIP_HAS_DBUS
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVariant>
#endif

#include "backend.h"
#include "instance.h"
#include "linkhints.h"
#include "theme.h"
#include "translator.h"
#include "updater.h"

#ifdef OMASIP_HAS_DBUS
// Adopt the desktop's interface font (e.g. "Adwaita Sans 11") from the portal,
// matching Omajim and Omapass so typography is identical across Omarchy apps.
static void adoptDesktopFont() {
    auto call = QDBusMessage::createMethodCall("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                               "org.freedesktop.portal.Settings", "ReadOne");
    call.setArguments({"org.gnome.desktop.interface", "font-name"});
    const auto reply = QDBusConnection::sessionBus().call(call, QDBus::Block, 500);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return;
    const QString name = reply.arguments().first().value<QDBusVariant>().variant().toString();
    const int space = name.lastIndexOf(' ');
    const double size = name.mid(space + 1).toDouble();
    if (space <= 0 || size <= 0)
        return;
    QFont font(name.left(space));
    font.setPointSizeF(size);
    QGuiApplication::setFont(font);
}
#endif

int main(int argc, char *argv[]) {
    QGuiApplication app(argc, argv);
    app.setApplicationName("omasip");
    app.setApplicationVersion("0.1.0");
    // Keep Omasip alive in the system tray when the window is closed so
    // SIP registration stays active and incoming calls still arrive.
    app.setQuitOnLastWindowClosed(false);

    // One copy per session: launching Omasip again shows the running one
    // (maybe hidden in the tray) instead of registering the account twice.
    // `omarchy agent look app` runs its own offscreen copy beside it.
    Instance instance;
    if (!qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT") && !instance.claim())
        return 0;

    // Matches the window to omasip.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon. The compiled-in copy covers
    // a run from build/, and needs qt6-svg's icon engine.
    app.setDesktopFileName("omasip");
    app.setWindowIcon(QIcon::fromTheme("omasip", QIcon(":/omasip.svg")));

#ifdef OMASIP_HAS_DBUS
    adoptDesktopFont();
#endif
#ifndef Q_OS_ANDROID
    // Crisp FreeType hinting at 1x instead of Qt Quick's distance-field blur,
    // matching Omajim and Omapass.
    QQuickWindow::setTextRenderType(QQuickWindow::NativeTextRendering);
#endif
#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS) && !defined(Q_OS_ANDROID)
    // Omarchy's Glassy and Transparent windows need a see-through alpha buffer
    // requested up front; surfaces stay opaque until Omarchy enables transparency.
    QQuickWindow::setDefaultAlphaBuffer(true);
#endif

    QQuickStyle::setStyle("Material");

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    Backend backend;
    LinkHints linkHints;
    Updater updater;
    QObject::connect(&updater, &Updater::restartRequested, &app, &QCoreApplication::quit);
    // Quit from the tray menu leaves without asking the window, which would
    // only hide itself again.
    QObject::connect(&backend, &Backend::quitRequested, &app, [] { QCoreApplication::exit(0); });

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    QObject::connect(&translator, &Translator::changed, &backend, &Backend::retranslateTray);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.rootContext()->setContextProperty("linkHints", &linkHints);
    engine.rootContext()->setContextProperty("updater", &updater);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst())) {
        QObject::connect(&backend, &Backend::raiseWindowRequested, window, [window] {
            if (window->visibility() == QWindow::Minimized)
                window->showNormal();
            else
                window->show();
            window->raise();
            window->requestActivate();
        });
        QObject::connect(&instance, &Instance::showRequested, &backend, &Backend::raiseWindowRequested);
    }

    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display: size it to OMARCHY_LOOK_SIZE when given,
    // press the keys in OMARCHY_LOOK_KEYS through the window's Shortcuts,
    // save it once it has settled, and quit.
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
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [&engine, shot] {
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()))
                window->grabWindow().save(shot);
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
