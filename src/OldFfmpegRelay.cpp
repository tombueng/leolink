#include "OldFfmpegRelay.h"

#include <memory>

#include <QHostAddress>
#include <QRegularExpression>
#include <QSemaphore>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

namespace leolink {

namespace {

quint16 defaultPort(const QString &scheme)
{
    if (scheme == QLatin1String("rtsp"))
        return 554;
    if (scheme == QLatin1String("rtsps"))
        return 322;
    if (scheme == QLatin1String("http"))
        return 80;
    if (scheme == QLatin1String("https"))
        return 443;
    return 0;
}

/// One request from ffmpeg, or one of its interleaved packets, taken off the
/// front of `buffer`; empty while it is not all there.
QByteArray takeMessage(QByteArray &buffer)
{
    qsizetype size = 0;
    if (buffer.startsWith('$')) {
        if (buffer.size() < 4)
            return {};
        size = 4 + (quint8(buffer.at(2)) << 8 | quint8(buffer.at(3)));
    } else {
        const qsizetype end = buffer.indexOf("\r\n\r\n");
        if (end < 0)
            return {};
        static const QRegularExpression length(
            QStringLiteral("\\r\\nContent-Length:\\s*(\\d{1,6})"),
            QRegularExpression::CaseInsensitiveOption);
        size = end + 4 +
               length.match(QString::fromLatin1(buffer.left(end))).captured(1).toInt();
    }
    if (buffer.size() < size)
        return {};
    const QByteArray message = buffer.left(size);
    buffer.remove(0, size);
    return message;
}

/// The refusal for a SETUP that asks for anything but TCP, else empty.
QByteArray refusal(const QByteArray &request)
{
    if (!request.startsWith("SETUP "))
        return {};
    const QString text = QString::fromLatin1(request);
    static const QRegularExpression transport(
        QStringLiteral("\\r\\nTransport:([^\\r]*)"), QRegularExpression::CaseInsensitiveOption);
    if (transport.match(text).captured(1).contains(QLatin1String("/TCP")))
        return {};
    static const QRegularExpression cseq(
        QStringLiteral("\\r\\nCSeq:\\s*(\\d+)"), QRegularExpression::CaseInsensitiveOption);
    return "RTSP/1.0 461 Unsupported Transport\r\nCSeq: " +
           cseq.match(text).captured(1).toLatin1() + "\r\n\r\n";
}

} // namespace

bool OldFfmpegRelay::carries(const QUrl &camera)
{
    const QString scheme = camera.scheme().toLower();
    if (camera.host().isEmpty())
        return false;
    if (scheme == QLatin1String("tcp"))
        return camera.port() > 0;
    // Under TLS a server with a name is asked for by that name, which ffmpeg
    // would not know through this door. Cameras go by their address.
    if (scheme == QLatin1String("https") || scheme == QLatin1String("rtsps"))
        return !QHostAddress(camera.host()).isNull();
    return defaultPort(scheme) != 0;
}

OldFfmpegRelay::OldFfmpegRelay(const QUrl &camera, int quietMs, QObject *parent)
    : QThread(parent), m_camera(camera), m_quietMs(quietMs), m_listening(new QSemaphore)
{
    start();
    m_listening->tryAcquire(1, 5000);
}

OldFfmpegRelay::~OldFfmpegRelay()
{
    quit();
    wait();
    delete m_listening;
}

QString OldFfmpegRelay::url() const
{
    QUrl local = m_camera;
    local.setHost(QStringLiteral("127.0.0.1"));
    local.setPort(m_port);
    return local.toString(QUrl::FullyEncoded);
}

void OldFfmpegRelay::run()
{
    // Its own thread and loop: recordings are stopped with the interface
    // thread waiting for ffmpeg, which must still get its answers then.
    QTcpServer server;
    if (server.listen(QHostAddress::LocalHost))
        m_port = server.serverPort();
    m_listening->release();

    const QString scheme = m_camera.scheme().toLower();
    const quint16 target = quint16(m_camera.port(defaultPort(scheme)));
    // Only plain RTSP is read; the others pass as they are.
    const bool rtsp = scheme == QLatin1String("rtsp");
    // A web server may tell its sites apart by this.
    const QByteArray asked = "\r\nHost: 127.0.0.1:" + QByteArray::number(m_port) + "\r\n";
    const QByteArray meant =
        "\r\nHost: " + m_camera.host(QUrl::FullyEncoded).toLatin1() +
        (m_camera.port() < 0 ? QByteArray() : ':' + QByteArray::number(m_camera.port())) +
        "\r\n";

    connect(&server, &QTcpServer::newConnection, &server, [&] {
        while (QTcpSocket *client = server.nextPendingConnection()) {
            auto *camera = new QTcpSocket(client);
            auto *quiet = new QTimer(client);
            quiet->setSingleShot(true);
            quiet->setInterval(m_quietMs);
            const auto hangUp = [client] { client->disconnectFromHost(); };
            connect(quiet, &QTimer::timeout, client, hangUp);
            auto pending = std::make_shared<QByteArray>();
            connect(client, &QTcpSocket::readyRead, camera, [=] {
                *pending += client->readAll();
                if (!rtsp) {
                    pending->replace(asked, meant);
                    camera->write(*pending);
                    pending->clear();
                    return;
                }
                for (QByteArray m = takeMessage(*pending); !m.isEmpty();
                     m = takeMessage(*pending)) {
                    const QByteArray no = refusal(m);
                    if (no.isEmpty())
                        camera->write(m);
                    else
                        client->write(no);
                }
                if (pending->size() > 1 << 20)
                    client->abort();   // not RTSP
            });
            connect(camera, &QTcpSocket::readyRead, client, [client, camera, quiet] {
                quiet->start();
                client->write(camera->readAll());
            });
            connect(camera, &QTcpSocket::disconnected, client, hangUp);
            connect(camera, &QTcpSocket::errorOccurred, client, hangUp);
            connect(client, &QTcpSocket::disconnected, client, &QObject::deleteLater);
            camera->connectToHost(m_camera.host(), target);
            quiet->start();
        }
    });
    exec();
}

} // namespace leolink
