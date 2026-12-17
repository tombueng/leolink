#include "MqttPublisher.h"

#include "Log.h"

#include <memory>

#include <QRandomGenerator>
#include <QTcpSocket>
#include <QTimer>

namespace leolink {

namespace {
constexpr int kTimeoutMs = 8000;
/// Messages one camera may have waiting behind the one being sent. A broker
/// that never answers takes kTimeoutMs over each, and a camera that keeps
/// seeing motion would otherwise queue them without end, to arrive minutes
/// late. Past this one goes: the oldest that a newer message of the same
/// topic and subject has made out of date, or failing that the oldest. A
/// consumer needs each thing's newest state — and the last "motion off" is
/// not out of date because sound has since begun.
constexpr int kMaxWaiting = 8;
constexpr quint8 kConnect = 0x10;
constexpr quint8 kConnAck = 0x20;
constexpr quint8 kPublish = 0x30;
constexpr quint8 kDisconnect = 0xE0;
} // namespace

MqttPublisher::MqttPublisher(QObject *parent) : QObject(parent) {}

QByteArray MqttPublisher::encodeLength(int length)
{
    // MQTT's variable-length integer: seven bits per byte, top bit is
    // "another byte follows".
    QByteArray out;
    do {
        quint8 byte = length % 128;
        length /= 128;
        if (length > 0)
            byte |= 0x80;
        out.append(static_cast<char>(byte));
    } while (length > 0);
    return out;
}

QByteArray MqttPublisher::encodeString(const QString &text)
{
    const QByteArray utf8 = text.toUtf8();
    QByteArray out;
    out.append(static_cast<char>((utf8.size() >> 8) & 0xFF));
    out.append(static_cast<char>(utf8.size() & 0xFF));
    out.append(utf8);
    return out;
}

void MqttPublisher::publish(const Settings &settings, const QByteArray &payload)
{
    if (settings.host.isEmpty() || settings.topic.isEmpty()) {
        emit failed(tr("MQTT broker or topic not set."));
        return;
    }
    const QString key = settings.clientId.isEmpty() ? QStringLiteral("leolink")
                                                     : settings.clientId;
    QList<Message> &queue = m_queues[key];
    queue.append({settings, payload});
    if (queue.size() == 1) {
        sendNext(key);
        return;
    }
    // The first is under way; only those behind it can be let go.
    while (queue.size() > 1 + kMaxWaiting) {
        const auto outOfDate = [&queue](int i) {
            for (int j = i + 1; j < queue.size(); ++j)
                if (queue.at(j).settings.topic == queue.at(i).settings.topic &&
                    queue.at(j).settings.subject == queue.at(i).settings.subject)
                    return true;
            return false;
        };
        int drop = 1;
        for (int i = 1; i < queue.size(); ++i) {
            if (outOfDate(i)) {
                drop = i;
                break;
            }
        }
        const QString topic = queue.at(drop).settings.topic;
        queue.removeAt(drop);
        emit failed(tr("MQTT broker is not keeping up; an older message for %1 was dropped.")
                        .arg(topic));
    }
}

QList<QByteArray> MqttPublisher::waiting(const QString &clientId) const
{
    QList<QByteArray> payloads;
    for (const Message &m : m_queues.value(clientId))
        payloads.append(m.payload);
    return payloads;
}

void MqttPublisher::sendNext(const QString &key)
{
    const auto it = m_queues.constFind(key);
    if (it == m_queues.constEnd() || it->isEmpty())
        return;
    Settings settings = it->first().settings;
    // Unique per connection: MQTT 3.1.1 allows brokers to refuse ids over 23
    // characters, so the camera's part is shortened to leave room for six
    // random hex digits.
    const QString suffix =
        QStringLiteral("-%1").arg(QRandomGenerator::global()->bounded(1 << 24), 6, 16,
                                  QLatin1Char('0'));
    settings.clientId = key.left(23 - suffix.size()) + suffix;
    exchange(settings, it->first().payload, [this, key] {
        auto queue = m_queues.find(key);
        if (queue == m_queues.end())
            return;
        queue->removeFirst();
        if (queue->isEmpty())
            m_queues.erase(queue);
        else
            sendNext(key);
    });
}

void MqttPublisher::exchange(const Settings &settings, const QByteArray &payload,
                             const std::function<void()> &done)
{
    // Whichever way the exchange ends — answered, refused, timed out, or the
    // connection failing, which can also follow a clean end — the next
    // message goes once, and only once.
    auto finished = std::make_shared<bool>(false);
    const auto finish = [finished, done] {
        if (*finished)
            return false;
        *finished = true;
        done();
        return true;
    };

    auto *socket = new QTcpSocket(this);

    // One timer guards the whole exchange. Without it a broker that accepts
    // the TCP connection and then says nothing would leak a socket per event.
    auto *guard = new QTimer(socket);
    guard->setSingleShot(true);
    guard->setInterval(kTimeoutMs);
    connect(guard, &QTimer::timeout, this, [this, socket, finish] {
        if (finish())
            emit failed(tr("MQTT broker did not respond."));
        socket->abort();
        socket->deleteLater();
    });

    connect(socket, &QTcpSocket::errorOccurred, this,
            [this, socket, finish](QAbstractSocket::SocketError) {
                if (finish())
                    emit failed(tr("MQTT: %1").arg(socket->errorString()));
                socket->deleteLater();
            });

    connect(socket, &QTcpSocket::connected, this, [socket, settings] {
        // ── CONNECT ─────────────────────────────────────────────────────────
        QByteArray variable;
        variable += encodeString(QStringLiteral("MQTT"));   // protocol name
        variable += char(0x04);                             // level 4 = 3.1.1

        quint8 flags = 0x02;                                // clean session
        if (!settings.username.isEmpty())
            flags |= 0x80;
        if (!settings.password.isEmpty())
            flags |= 0x40;
        variable += static_cast<char>(flags);
        variable += char(0x00);
        variable += char(0x3C);                             // keep-alive 60 s

        QByteArray body;
        body += encodeString(settings.clientId.isEmpty()
                                 ? QStringLiteral("leolink")
                                 : settings.clientId);
        if (!settings.username.isEmpty())
            body += encodeString(settings.username);
        if (!settings.password.isEmpty())
            body += encodeString(settings.password);

        QByteArray packet;
        packet += static_cast<char>(kConnect);
        packet += encodeLength(variable.size() + body.size());
        packet += variable;
        packet += body;
        socket->write(packet);
    });

    connect(socket, &QTcpSocket::readyRead, this,
            [this, socket, settings, payload, guard, finish] {
                const QByteArray reply = socket->readAll();
                if (reply.size() < 4 ||
                    quint8(reply[0]) != kConnAck) {
                    guard->stop();
                    if (finish())
                        emit failed(tr("MQTT: unexpected reply from the broker."));
                    socket->disconnectFromHost();
                    socket->deleteLater();
                    return;
                }
                const quint8 returnCode = quint8(reply[3]);
                if (returnCode != 0) {
                    static const char *reasons[] = {
                        "", "unacceptable protocol version", "client id rejected",
                        "server unavailable", "bad user name or password",
                        "not authorised"};
                    const QString why =
                        returnCode < 6 ? QString::fromLatin1(reasons[returnCode])
                                       : QStringLiteral("code %1").arg(returnCode);
                    guard->stop();
                    if (finish())
                        emit failed(tr("MQTT refused the connection: %1").arg(why));
                    socket->disconnectFromHost();
                    socket->deleteLater();
                    return;
                }

                // ── PUBLISH (QoS 0, so no packet id and no ack) ─────────────
                QByteArray variable = encodeString(settings.topic);
                QByteArray packet;
                packet += static_cast<char>(kPublish |
                                            (settings.retain ? 0x01 : 0x00));
                packet += encodeLength(variable.size() + payload.size());
                packet += variable;
                packet += payload;
                socket->write(packet);

                const char disconnectPacket[] = {char(kDisconnect), 0x00};
                socket->write(disconnectPacket, 2);
                socket->flush();

                guard->stop();
                if (finish())
                    emit published(settings.topic);
                socket->disconnectFromHost();
                socket->deleteLater();
            });

    guard->start();
    Log::addHost(settings.host);   // a broker on the internet stays out of the log
    socket->connectToHost(settings.host, settings.port);
}

} // namespace leolink
