// Minimal MQTT 3.1.1 publisher — connect, publish, disconnect.
#pragma once

#include <functional>

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>

namespace leolink {

/// Publishes a single retained-or-not message at QoS 0 and closes again.
///
/// Deliberately not a full MQTT client. leolink only ever needs to fire one
/// short message when something happens, and a fire-and-forget publisher fits
/// that in about a hundred lines. Pulling in a client library for this would
/// add a dependency to every package and every app-store submission for no
/// benefit.
///
/// QoS 0 means the broker is not asked to acknowledge. For an alert that is
/// the right trade: a late or duplicated notification is worse than a lost one,
/// and the event log is the authoritative record either way.
///
/// TLS is not implemented. Use it on a trusted network, or point it at a local
/// broker that bridges onward.
class MqttPublisher : public QObject {
    Q_OBJECT

public:
    explicit MqttPublisher(QObject *parent = nullptr);

    struct Settings {
        QString host;
        quint16 port{1883};
        QString topic;
        QString username;
        QString password;
        QString clientId;
        bool retain{false};
        /// What the message gives the state of — "motion", "sound". A newer
        /// message for the same topic and the same thing makes an older one
        /// waiting out of date, and that is what a full queue lets go first.
        QString subject;
    };

    /// Connects, publishes, disconnects. Reports through published()/failed().
    ///
    /// Messages with the same client id — one camera's — go one after the
    /// other, in the order given, so an "off" never overtakes its "on". Each
    /// connection adds a random suffix to the id: a broker closes the older
    /// of two connections that share one, which dropped the first message
    /// whenever two were sent close together.
    void publish(const Settings &settings, const QByteArray &payload);

    /// MQTT's variable-length integer and its length-prefixed string.
    static QByteArray encodeLength(int length);
    /// For tests: the payloads waiting under a client id, the one under way
    /// first.
    QList<QByteArray> waiting(const QString &clientId) const;
    static QByteArray encodeString(const QString &text);

signals:
    void published(const QString &topic);
    void failed(const QString &reason);

private:
    struct Message {
        Settings settings;
        QByteArray payload;
    };
    /// Sends the first message waiting under `key`, if none is under way.
    void sendNext(const QString &key);
    /// One exchange with the broker, which calls `done` once when it is over,
    /// however it ends.
    void exchange(const Settings &settings, const QByteArray &payload,
                  const std::function<void()> &done);

    /// Waiting, per client id; the first of each is the one under way.
    QHash<QString, QList<Message>> m_queues;
};

} // namespace leolink
