#include "SingleInstance.h"

#include "Log.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QLocalServer>
#include <QLocalSocket>
#include <QStandardPaths>

namespace leolink {

namespace {
constexpr char kShow[] = "show\n";
}

SingleInstance::SingleInstance(const QString &key, const QString &directory, QObject *parent)
    : QObject(parent)
{
    QString dir = directory;
    if (dir.isEmpty())
        dir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (dir.isEmpty())
        dir = QDir::tempPath();
    m_lockPath = QDir(dir).filePath(key + QStringLiteral(".lock"));
    m_socketPath = QDir(dir).filePath(key + QStringLiteral(".sock"));
}

SingleInstance::~SingleInstance()
{
    if (m_server) {
        m_server->close();
        QLocalServer::removeServer(m_socketPath);
    }
}

QString SingleInstance::keyFor(const QString &configPath)
{
    const QByteArray path = QFileInfo(configPath).absoluteFilePath().toUtf8();
    return QStringLiteral("leolink-")
           + QString::fromLatin1(
               QCryptographicHash::hash(path, QCryptographicHash::Sha256).toHex().left(16));
}

bool SingleInstance::claim()
{
    m_lock = std::make_unique<QLockFile>(m_lockPath);
    // Never stale by age: a running leolink holds it for weeks. A dead one's
    // lock is still taken over, by the process check QLockFile makes.
    m_lock->setStaleLockTime(0);
    if (!m_lock->tryLock(0)) {
        if (m_lock->error() != QLockFile::LockFailedError) {
            // The lock cannot even be written (a read-only runtime directory).
            // Better two copies than none: carry on without the check.
            LEO_WARN(App, QString(),
                     QStringLiteral("Cannot check for another leolink (%1); starting anyway")
                         .arg(m_lockPath));
            m_lock.reset();
            return true;
        }
        QLocalSocket socket;
        socket.connectToServer(m_socketPath);
        if (socket.waitForConnected(2000)) {
            socket.write(kShow);
            socket.waitForBytesWritten(2000);
            socket.disconnectFromServer();
        }
        LEO_INFO(App, QString(),
                 QStringLiteral("leolink is already running; showing its window instead"));
        return false;
    }

    // A socket left by a copy that died would make listen() fail.
    QLocalServer::removeServer(m_socketPath);
    m_server = new QLocalServer(this);
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    if (!m_server->listen(m_socketPath)) {
        LEO_WARN(App, QString(),
                 QStringLiteral("Cannot listen for a second start: %1").arg(m_server->errorString()));
        return true;
    }
    connect(m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *socket = m_server->nextPendingConnection()) {
            connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QLocalSocket::readyRead, this, [this, socket] {
                // Only the one request exists; anything else is ignored.
                while (socket->canReadLine()) {
                    if (socket->readLine() == kShow)
                        emit activationRequested();
                }
            });
        }
    });
    return true;
}

} // namespace leolink
