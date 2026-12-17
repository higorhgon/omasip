#include "instance.h"

#ifdef OMASIP_HAS_DBUS
#include <QDBusConnection>
#include <QDBusMessage>

static const char *Service = "com.higorhgon.omasip.Instance";

bool Instance::claim() {
    QDBusConnection bus = QDBusConnection::sessionBus();
    // Without a session bus there's no one to hand over to.
    if (!bus.isConnected())
        return true;
    // The bus frees the name when this copy exits, even if it crashes.
    if (bus.registerService(QString::fromLatin1(Service))) {
        bus.registerObject(QStringLiteral("/Instance"), this, QDBusConnection::ExportScriptableSlots);
        return true;
    }
    QDBusMessage call = QDBusMessage::createMethodCall(QString::fromLatin1(Service), QStringLiteral("/Instance"),
                                                       QString::fromLatin1(Service), QStringLiteral("Show"));
    bus.call(call, QDBus::Block, 2000);
    return false;
}
#elif defined(Q_OS_ANDROID)
// Android keeps one copy of an app by itself.
bool Instance::claim() {
    return true;
}
#else
#include <QLocalServer>
#include <QLocalSocket>

static QString serverName() {
    const QString user = qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER"));
    return QStringLiteral("com.higorhgon.omasip.Instance-") + user;
}

bool Instance::claim() {
    const QString name = serverName();
    QLocalSocket other;
    other.connectToServer(name);
    if (other.waitForConnected(500)) {
        other.write("show\n");
        other.waitForBytesWritten(1000);
        other.disconnectFromServer();
        return false;
    }
    // A copy that crashed can leave its socket file behind on macOS.
    if (other.error() == QLocalSocket::ConnectionRefusedError)
        QLocalServer::removeServer(name);
    auto *server = new QLocalServer(this);
    server->setSocketOptions(QLocalServer::UserAccessOption);
    if (!server->listen(name))
        return true;
    connect(server, &QLocalServer::newConnection, this, [this, server] {
        while (QLocalSocket *socket = server->nextPendingConnection()) {
            connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QLocalSocket::readyRead, this, [this, socket] {
                while (socket->canReadLine())
                    if (socket->readLine().trimmed() == "show")
                        Show();
            });
        }
    });
    return true;
}
#endif
