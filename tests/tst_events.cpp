// What happens when a camera sees something: the event log, and the actions —
// a command, a webhook, an MQTT message.

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QHash>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>

#include "DetectionKind.h"
#include "EventActions.h"
#include "EventLog.h"
#include "FakeWebServer.h"
#include "MqttPublisher.h"

using leolink::ActionConfig;
using leolink::EventContext;
using leolink::EventDispatcher;
using leolink::EventEntry;
using leolink::EventLog;
using leolink::MqttPublisher;

namespace {

EventContext context()
{
    EventContext c;
    c.cameraName = QStringLiteral("Hall");
    c.cameraId = QStringLiteral("ab12cd34");
    c.host = QStringLiteral("192.0.2.10");
    c.timestamp = QStringLiteral("2026-10-24T12:00:00");
    c.eventType = QStringLiteral("motion");
    c.active = true;
    c.recordingPath = QStringLiteral("/videos/hall.mkv");
    c.imagePath = QStringLiteral("/videos/hall.jpg");
    return c;
}

/// The smallest broker that will take one message: CONNECT, CONNACK, PUBLISH.
struct Broker {
    QTcpServer server;
    QByteArray received;
    quint8 answer{0};   ///< CONNACK return code

    Broker()
    {
        server.listen(QHostAddress::LocalHost, 0);
        QObject::connect(&server, &QTcpServer::newConnection, &server, [this] {
            QTcpSocket *s = server.nextPendingConnection();
            QObject::connect(s, &QTcpSocket::readyRead, s, [this, s] {
                const QByteArray in = s->readAll();
                if (received.isEmpty() && !in.isEmpty() && quint8(in.at(0)) == 0x10) {
                    const char connack[] = {0x20, 0x02, 0x00, char(answer)};
                    s->write(connack, 4);
                }
                received += in;
            });
        });
    }
};

/// A broker that behaves as a real one does where it matters here: it
/// answers every connection, a moment later as over a network, and closes the
/// older of two connections that give the same client id.
struct KickingBroker {
    QTcpServer server;
    QStringList clientIds;
    /// Payloads, as they arrived, from any connection.
    QStringList payloads;
    QHash<QString, QPointer<QTcpSocket>> live;
    QStringList watchFor;

    KickingBroker()
    {
        server.listen(QHostAddress::LocalHost, 0);
        QObject::connect(&server, &QTcpServer::newConnection, &server, [this] {
            QTcpSocket *s = server.nextPendingConnection();
            auto *buffer = new QByteArray;
            auto *seen = new QSet<QString>;
            QObject::connect(s, &QObject::destroyed, [buffer, seen] {
                delete buffer;
                delete seen;
            });
            QObject::connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
            QObject::connect(s, &QTcpSocket::readyRead, s, [this, s, buffer, seen] {
                const bool first = buffer->isEmpty();
                *buffer += s->readAll();
                if (first && quint8(buffer->at(0)) == 0x10) {
                    // Fixed header, a one-byte length (short packets), the
                    // protocol name, level, flags and keep-alive: ten bytes.
                    const int at = 2 + 10;
                    const int length = (quint8(buffer->at(at)) << 8) | quint8(buffer->at(at + 1));
                    const QString id = QString::fromUtf8(buffer->mid(at + 2, length));
                    clientIds << id;
                    if (QTcpSocket *older = live.value(id))
                        older->abort();   // as mosquitto does: the newer wins
                    live.insert(id, s);
                    QPointer<QTcpSocket> guard(s);
                    QTimer::singleShot(100, s, [guard] {
                        if (guard) {
                            const char connack[] = {0x20, 0x02, 0x00, 0x00};
                            guard->write(connack, 4);
                        }
                    });
                }
                for (const QString &p : std::as_const(watchFor)) {
                    if (!seen->contains(p) && buffer->contains(p.toUtf8())) {
                        seen->insert(p);
                        payloads << p;
                    }
                }
            });
        });
    }
};

/// "MQTT" string, as the protocol writes them: two bytes of length first.
QByteArray mqttString(const QByteArray &s)
{
    return QByteArray(1, char(s.size() >> 8)) + char(s.size() & 0xff) + s;
}

} // namespace

class TestEvents : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    /// The hour that comes twice in autumn is two hours, and lines written
    /// before that was told apart still read as local time.
    void theLogTellsTheRepeatedHourApart()
    {
        const QByteArray zone = qgetenv("TZ");
        qputenv("TZ", "Europe/Berlin");
        tzset();
        EventLog log;
        log.clear();
        EventEntry e;
        e.type = QStringLiteral("motion");
        e.cameraId = QStringLiteral("c1");
        const QDateTime first = QDateTime(QDate(2026, 10, 25), QTime(0, 30), QTimeZone::utc()).toLocalTime();
        for (const QDateTime &when : {first, first.addSecs(3600)}) {
            e.time = when;
            e.end = when.addSecs(5);
            log.append(e);
        }
        QFile file(EventLog::path());
        QVERIFY(file.open(QIODevice::Append));
        file.write("{\"time\":\"2026-12-01T08:00:00\",\"cameraId\":\"c1\",\"type\":\"motion\"}\n"
                   "{\"time\":\"2026-12-01T09:00:00\",\"cameraId\":\"c2\",\"type\":\"motion\"}\n");
        file.close();
        const QList<EventEntry> read = log.read(QStringLiteral("c1"));
        QCOMPARE(read.size(), 3);
        QCOMPARE(read.at(2).time, first);
        QCOMPARE(read.at(1).time, first.addSecs(3600));
        QCOMPARE(read.at(1).end, first.addSecs(3605));
        QCOMPARE(read.at(0).time, QDateTime(QDate(2026, 12, 1), QTime(8, 0)));
        log.clear();
        zone.isEmpty() ? qunsetenv("TZ") : qputenv("TZ", zone);
        tzset();
    }
    /// A test that shortens the webhook timeout must not leave it short for
    /// the ones after it, whether it passed or failed.
    void cleanup() { EventDispatcher::setWebhookTimeout(10000); }

    // ── placeholders ────────────────────────────────────────────────────────

    void placeholders()
    {
        QCOMPARE(EventDispatcher::expand(QStringLiteral("%n %i %h %t %e %s %f %p"), context()),
                 QStringLiteral("Hall ab12cd34 192.0.2.10 2026-10-24T12:00:00 motion on "
                                "/videos/hall.mkv /videos/hall.jpg"));
        EventContext ended = context();
        ended.active = false;
        QCOMPARE(EventDispatcher::expand(QStringLiteral("%s"), ended), QStringLiteral("off"));
    }

    /// What one placeholder puts in is not read again for others: a camera
    /// called "Gate %h" came out as "Gate 192.0.2.10".
    void placeholdersExpandOnce()
    {
        EventContext c = context();
        c.cameraName = QStringLiteral("Gate %h");
        QCOMPARE(EventDispatcher::expand(QStringLiteral("[%n]"), c), QStringLiteral("[Gate %h]"));
        c.cameraName = QStringLiteral("Garage 100%");
        QCOMPARE(EventDispatcher::expand(QStringLiteral("%n%t"), c),
                 QStringLiteral("Garage 100%2026-10-24T12:00:00"));
        c.recordingPath = QStringLiteral("/videos/%s%e.mkv");
        QCOMPARE(EventDispatcher::expand(QStringLiteral("%f"), c), QStringLiteral("/videos/%s%e.mkv"));
    }

    void otherPercentSignsStay()
    {
        QCOMPARE(EventDispatcher::expand(QStringLiteral("50% %x %% %"), context()),
                 QStringLiteral("50% %x %% %"));
    }

    void defaultPayload()
    {
        const QJsonObject o = QJsonDocument::fromJson(EventDispatcher::defaultPayload(context())).object();
        QCOMPARE(o.value(QStringLiteral("camera")).toString(), QStringLiteral("Hall"));
        QCOMPARE(o.value(QStringLiteral("event")).toString(), QStringLiteral("motion"));
        QCOMPARE(o.value(QStringLiteral("state")).toString(), QStringLiteral("on"));
        QCOMPARE(o.value(QStringLiteral("recording")).toString(), QStringLiteral("/videos/hall.mkv"));
    }

    // ── actions ─────────────────────────────────────────────────────────────

    void webhookPostsTheEvent()
    {
        FakeWebServer server([](const FakeWebServer::Request &) { return FakeWebServer::Response{}; });
        ActionConfig actions;
        actions.callWebhook = true;
        actions.webhookUrl = QStringLiteral("http://127.0.0.1:%1/hook?camera=%n").arg(server.port());
        EventDispatcher dispatcher;
        QSignalSpy ok(&dispatcher, &EventDispatcher::actionSucceeded);
        dispatcher.dispatch(actions, context());
        QVERIFY(ok.wait(5000));

        QCOMPARE(server.requests().size(), 1);
        const FakeWebServer::Request r = server.requests().first();
        QCOMPARE(r.method, QByteArray("POST"));
        QCOMPARE(r.query.queryItemValue(QStringLiteral("camera")), QStringLiteral("Hall"));
        QCOMPARE(r.headers.value("content-type"), QByteArray("application/json"));
        QCOMPARE(QJsonDocument::fromJson(r.body).object().value(QStringLiteral("cameraId")).toString(),
                 QStringLiteral("ab12cd34"));
    }

    void webhookWithABodyOfItsOwn()
    {
        FakeWebServer server([](const FakeWebServer::Request &) { return FakeWebServer::Response{}; });
        ActionConfig actions;
        actions.callWebhook = true;
        actions.webhookMethod = QStringLiteral("put");
        actions.webhookUrl = QStringLiteral("http://127.0.0.1:%1/hook").arg(server.port());
        actions.webhookBody = QStringLiteral("%n is %s");
        EventDispatcher dispatcher;
        QSignalSpy ok(&dispatcher, &EventDispatcher::actionSucceeded);
        dispatcher.dispatch(actions, context());
        QVERIFY(ok.wait(5000));
        QCOMPARE(server.requests().first().method, QByteArray("PUT"));
        QCOMPARE(server.requests().first().body, QByteArray("Hall is on"));
    }

    void webhookThatFailsSaysSo()
    {
        FakeWebServer server([](const FakeWebServer::Request &) {
            FakeWebServer::Response r;
            r.status = 500;
            return r;
        });
        ActionConfig actions;
        actions.callWebhook = true;
        actions.webhookUrl = QStringLiteral("http://127.0.0.1:%1/hook").arg(server.port());
        EventDispatcher dispatcher;
        QSignalSpy failed(&dispatcher, &EventDispatcher::actionFailed);
        dispatcher.dispatch(actions, context());
        QVERIFY(failed.wait(5000));
        // Not the address: for many services it is the key.
        const QString said = failed.first().last().toString();
        QVERIFY2(said.contains(QLatin1String("500")) && !said.contains(QLatin1String("hook")),
                 qPrintable(said));
    }

    /// A server that takes the connection and never answers. With no timeout
    /// the webhook waited for ever and said nothing, and after six of them
    /// every later one to that server queued behind, for good.
    void webhookThatNeverAnswersFails()
    {
        EventDispatcher::setWebhookTimeout(300);
        FakeWebServer server([](const FakeWebServer::Request &) {
            FakeWebServer::Response r;
            r.delayMs = 60000;
            return r;
        });
        ActionConfig actions;
        actions.callWebhook = true;
        actions.webhookUrl = QStringLiteral("http://127.0.0.1:%1/hook").arg(server.port());
        EventDispatcher dispatcher;
        QSignalSpy failed(&dispatcher, &EventDispatcher::actionFailed);
        // More than the six connections Qt allows to one server.
        for (int i = 0; i < 8; ++i)
            dispatcher.dispatch(actions, context());
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 8, 5000);
        EventDispatcher::setWebhookTimeout(10000);
    }

    void commandRuns()
    {
        QTemporaryDir dir;
        const QString out = dir.filePath(QStringLiteral("ran"));
        ActionConfig actions;
        actions.runCommand = true;
        actions.command = QStringLiteral("echo '%n %s' > '") + out + QStringLiteral("'");
        EventDispatcher dispatcher;
        dispatcher.dispatch(actions, context());
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(out) && QFileInfo(out).size() > 0, 5000);
        QFile f(out);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll().trimmed(), QByteArray("Hall on"));
    }

    void valuesCannotRunAsCode_data()
    {
        QTest::addColumn<QString>("command");
        QTest::addColumn<QString>("prefix");
        QTest::newRow("bare") << QStringLiteral("echo %n") << QString();
        QTest::newRow("double quotes") << QStringLiteral("echo \"at %n\"") << QStringLiteral("at ");
        QTest::newRow("single quotes") << QStringLiteral("echo 'at %n'") << QStringLiteral("at ");
    }

    void valuesCannotRunAsCode()
    {
        QFETCH(QString, command);
        QFETCH(QString, prefix);
        QTemporaryDir dir;
        const QString out = dir.filePath(QStringLiteral("ran"));
        const QString marker = dir.filePath(QStringLiteral("marker"));
        EventContext c = context();
        c.cameraName = QStringLiteral("x$(touch ") + marker + QStringLiteral(");\"'`touch ") +
                       marker + QStringLiteral("`");

        ActionConfig actions;
        actions.runCommand = true;
        actions.command = command + QStringLiteral(" > '") + out + QStringLiteral("'");
        EventDispatcher dispatcher;
        dispatcher.dispatch(actions, c);
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(out).size() > 0, 5000);
        QFile f(out);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(f.readAll().trimmed()), prefix + c.cameraName);
        QVERIFY(!QFile::exists(marker));
    }

    void nothingConfiguredDoesNothing()
    {
        EventDispatcher dispatcher;
        QSignalSpy ok(&dispatcher, &EventDispatcher::actionSucceeded);
        QSignalSpy failed(&dispatcher, &EventDispatcher::actionFailed);
        ActionConfig actions;
        actions.callWebhook = true;   // switched on, but with nowhere to go
        dispatcher.dispatch(actions, context());
        QTest::qWait(200);
        QCOMPARE(ok.size() + failed.size(), 0);
    }

    void mqttPublishes()
    {
        Broker broker;
        MqttPublisher mqtt;
        QSignalSpy published(&mqtt, &MqttPublisher::published);
        MqttPublisher::Settings s;
        s.host = QStringLiteral("127.0.0.1");
        s.port = broker.server.serverPort();
        s.topic = QStringLiteral("home/hall/motion");
        s.username = QStringLiteral("leolink");
        s.password = QStringLiteral("broker-secret");
        s.retain = true;
        mqtt.publish(s, QByteArray("{\"state\":\"on\"}"));
        QVERIFY(published.wait(5000));
        QTRY_VERIFY(broker.received.contains(QByteArray("{\"state\":\"on\"}")));

        const QByteArray &in = broker.received;
        QCOMPARE(quint8(in.at(0)), quint8(0x10));                   // CONNECT
        QVERIFY(in.contains(mqttString("MQTT") + char(0x04)));      // 3.1.1
        QVERIFY(in.contains(mqttString("leolink")));
        QVERIFY(in.contains(mqttString("broker-secret")));
        const int publish = in.indexOf(mqttString("home/hall/motion")) - 2;
        QVERIFY(publish > 0);
        QCOMPARE(quint8(in.at(publish)), quint8(0x31));              // PUBLISH, retained
    }

    /// Motion on and off close together, for one camera. Both connected with
    /// the camera's client id at once; the broker closed the first, and the
    /// "on" was lost — or the "off" overtook it, and a consumer was left on.
    /// One camera's messages now go one after the other, each connection
    /// under an id of its own.
    void mqttOnThenOffBothArriveInOrder()
    {
        KickingBroker broker;
        broker.watchFor = {QStringLiteral("state-on"), QStringLiteral("state-off")};
        MqttPublisher mqtt;
        QSignalSpy published(&mqtt, &MqttPublisher::published);
        QSignalSpy failed(&mqtt, &MqttPublisher::failed);
        MqttPublisher::Settings s;
        s.host = QStringLiteral("127.0.0.1");
        s.port = broker.server.serverPort();
        s.topic = QStringLiteral("home/hall/motion");
        s.clientId = QStringLiteral("leolink-e1zoom01");
        mqtt.publish(s, "state-on");
        mqtt.publish(s, "state-off");

        QTRY_COMPARE_WITH_TIMEOUT(published.size(), 2, 5000);
        QCOMPARE(failed.size(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(broker.payloads,
                                  (QStringList{QStringLiteral("state-on"),
                                               QStringLiteral("state-off")}),
                                  5000);
        QCOMPARE(broker.clientIds.size(), 2);
        QVERIFY(broker.clientIds.at(0) != broker.clientIds.at(1));
        for (const QString &id : std::as_const(broker.clientIds)) {
            QVERIFY2(id.startsWith(QLatin1String("leolink-e1zoom01-")), qPrintable(id));
            QVERIFY2(id.size() <= 23, qPrintable(id));
        }
    }

    /// A broker that takes the connection and never answers holds each
    /// message for the timeout. A camera's messages wait their turn, but not
    /// without end: past a handful the oldest waiting are let go, and said so.
    void mqttQueueIsBounded()
    {
        QTcpServer silent;
        QVERIFY(silent.listen(QHostAddress::LocalHost, 0));
        MqttPublisher mqtt;
        QSignalSpy failed(&mqtt, &MqttPublisher::failed);
        MqttPublisher::Settings s;
        s.host = QStringLiteral("127.0.0.1");
        s.port = silent.serverPort();
        s.topic = QStringLiteral("home/hall/motion");
        s.clientId = QStringLiteral("leolink-cam");
        for (int i = 0; i < 12; ++i)
            mqtt.publish(s, QByteArray::number(i));
        // One under way, eight waiting, three let go at once.
        QCOMPARE(failed.size(), 3);
        QVERIFY(failed.first().first().toString().contains(QLatin1String("dropped")));
    }

    /// What a full queue lets go is a message a newer one has made out of
    /// date. The oldest went whatever it was: a burst of sound could push
    /// out the last "motion off", and motion then read as on for good.
    void mqttQueueKeepsEachLastState()
    {
        QTcpServer silent;
        QVERIFY(silent.listen(QHostAddress::LocalHost, 0));
        MqttPublisher mqtt;
        MqttPublisher::Settings s;
        s.host = QStringLiteral("127.0.0.1");
        s.port = silent.serverPort();
        s.topic = QStringLiteral("home/hall");
        s.clientId = QStringLiteral("leolink-cam");
        s.subject = QStringLiteral("motion");
        mqtt.publish(s, "motion on");    // under way
        mqtt.publish(s, "motion off");
        s.subject = QStringLiteral("sound");
        for (int i = 0; i < 10; ++i)
            mqtt.publish(s, i % 2 ? "sound off" : "sound on");
        const QList<QByteArray> waiting = mqtt.waiting(QStringLiteral("leolink-cam"));
        QCOMPARE(waiting.size(), 9);
        QCOMPARE(waiting.first(), QByteArray("motion on"));
        QVERIFY(waiting.contains("motion off"));
        QCOMPARE(waiting.last(), QByteArray("sound off"));
    }

    void mqttRefusalSaysWhy()
    {
        Broker broker;
        broker.answer = 4;
        MqttPublisher mqtt;
        QSignalSpy failed(&mqtt, &MqttPublisher::failed);
        MqttPublisher::Settings s;
        s.host = QStringLiteral("127.0.0.1");
        s.port = broker.server.serverPort();
        s.topic = QStringLiteral("t");
        mqtt.publish(s, "x");
        QVERIFY(failed.wait(5000));
        QVERIFY(failed.first().first().toString().contains(QLatin1String("user name or password")));
    }

    void mqttLengths()
    {
        QCOMPARE(MqttPublisher::encodeLength(0), QByteArray(1, '\x00'));
        QCOMPARE(MqttPublisher::encodeLength(127), QByteArray(1, '\x7f'));
        QCOMPARE(MqttPublisher::encodeLength(128), QByteArray("\x80\x01", 2));
        QCOMPARE(MqttPublisher::encodeLength(16383), QByteArray("\xff\x7f", 2));
        QCOMPARE(MqttPublisher::encodeLength(16384), QByteArray("\x80\x80\x01", 3));
    }

    // ── the event log ───────────────────────────────────────────────────────

    void eventLogKeepsAndPrunes()
    {
        EventLog log;
        log.clear();
        EventEntry old;
        old.time = QDateTime::currentDateTime().addDays(-100);
        old.cameraId = QStringLiteral("a");
        old.type = QStringLiteral("motion");
        log.append(old);
        for (int i = 0; i < 3; ++i) {
            EventEntry e;
            e.time = QDateTime::currentDateTime().addSecs(i);
            e.cameraId = i == 1 ? QStringLiteral("b") : QStringLiteral("a");
            e.cameraName = QStringLiteral("Camera %1").arg(i);
            e.message = QStringLiteral("number %1").arg(i);
            log.append(e);
        }
        QCOMPARE(log.read().size(), 4);
        QCOMPARE(log.read().first().message, QStringLiteral("number 2"));   // newest first
        QCOMPARE(log.read(QStringLiteral("b")).size(), 1);
        QCOMPARE(log.read(QString(), 2).size(), 2);

        QCOMPARE(log.prune(90), 1);
        QCOMPARE(log.read().size(), 3);
        QCOMPARE(log.prune(90), 0);
        log.clear();
        QVERIFY(log.read().isEmpty());
    }

    /// The camera says what moved after the event is in the log: written again
    /// under its id, it is one event still, in its place, with more known.
    void eventLogBringsAnEventUpToDate()
    {
        EventLog log;
        log.clear();
        EventEntry first;
        first.time = QDateTime::currentDateTime().addDays(-100);
        first.cameraId = QStringLiteral("a");
        first.id = QStringLiteral("one");
        first.message = QStringLiteral("motion");
        log.append(first);
        EventEntry second = first;
        second.time = QDateTime::currentDateTime();
        second.id = QStringLiteral("two");
        log.append(second);
        // Two from before events had ids are two events.
        EventEntry old = second;
        old.id.clear();
        log.append(old);
        log.append(old);

        QSignalSpy appended(&log, &EventLog::appended);
        QSignalSpy updated(&log, &EventLog::updated);
        first.kinds = {QStringLiteral("person"), QStringLiteral("animal")};
        log.update(first);
        QCOMPARE(appended.count(), 0);
        QCOMPARE(updated.count(), 1);

        const QList<EventEntry> entries = log.read(QStringLiteral("a"));
        QCOMPARE(entries.size(), 4);
        QCOMPARE(entries.at(3).id, QStringLiteral("one"));
        QCOMPARE(entries.at(3).kinds, first.kinds);
        QVERIFY(entries.at(2).kinds.isEmpty());

        // Both of its lines are as old as the event, and go together.
        QCOMPARE(log.prune(90), 2);
        QCOMPARE(log.read().size(), 3);
        log.clear();
    }

    /// An event that lasts: in the log from the start, one per camera and
    /// type at a time, closed with its end — by the log itself at the latest.
    void eventsHaveABeginningAndAnEnd()
    {
        const QString motion = QStringLiteral("motion"), sound = QStringLiteral("sound");
        const QString a = QStringLiteral("a"), b = QStringLiteral("b");
        const QStringList person{QStringLiteral("person")};
        {
            EventLog log;
            log.clear();
            QVERIFY(!log.recognise(a, person));   // nothing under way
            log.finish(motion, a);
            QVERIFY(log.read().isEmpty());

            EventEntry e;
            e.cameraId = a;
            e.type = motion;
            e.message = QStringLiteral("Motion detected");
            log.begin(e);
            e.type = sound;
            log.begin(e);
            e.type = motion;
            e.cameraId = b;
            log.begin(e);
            QCOMPARE(log.read().size(), 3);
            QVERIFY(!log.read(a).last().end.isValid());

            QVERIFY(log.recognise(a, person));
            QVERIFY(!log.recognise(a, person));
            QCOMPARE(log.open(motion, a)->kinds, person);
            QVERIFY(log.open(motion, b)->kinds.isEmpty());
            QVERIFY(log.open(sound, a)->kinds.isEmpty());

            log.finish(motion, a);
            QVERIFY(!log.open(motion, a));
            QVERIFY(log.open(sound, a));
            const EventEntry done = log.read(a).last();
            QVERIFY(done.end.isValid());
            QCOMPARE(done.kinds, person);
            QCOMPARE(done.message, QStringLiteral("Detected: Person"));
            log.note(QStringLiteral("error"), {}, QStringLiteral("MQTT"), QStringLiteral("refused"));
        }
        EventLog log;
        const QList<EventEntry> entries = log.read();
        QCOMPARE(entries.size(), 4);
        QVERIFY(!entries.first().end.isValid());   // the note, a moment
        for (int i = 1; i < 4; ++i)
            QVERIFY(entries.at(i).end.isValid());
        log.clear();
    }

    /// Cleared in the middle of an event: gone, and when the event ends it is
    /// there, whole, once.
    void clearingLeavesTheEventUnderWay()
    {
        EventLog log;
        log.clear();
        EventEntry e;
        e.cameraId = QStringLiteral("a");
        e.type = QStringLiteral("motion");
        log.begin(e);
        log.clear();
        QVERIFY(log.read().isEmpty());
        log.recognise(e.cameraId, {QStringLiteral("person")});
        log.finish(e.type, e.cameraId);
        QCOMPARE(log.read().size(), 1);
        QVERIFY(log.read().first().time.isValid() && log.read().first().end.isValid());
        log.clear();
    }

    void kindsReachTheActions()
    {
        EventContext c = context();
        QCOMPARE(EventDispatcher::expand(QStringLiteral("[%o]"), c), QStringLiteral("[]"));
        QVERIFY(!EventDispatcher::defaultPayload(c).contains("detected"));
        c.kinds = {QStringLiteral("person"), QStringLiteral("vehicle")};
        QCOMPARE(EventDispatcher::expand(QStringLiteral("[%o]"), c), QStringLiteral("[person,vehicle]"));
        QCOMPARE(EventDispatcher::shellCommand(QStringLiteral("x %o")), QStringLiteral("x \"${LEOLINK_DETECTED}\""));
        const QJsonObject o = QJsonDocument::fromJson(EventDispatcher::defaultPayload(c)).object();
        QCOMPARE(o.value(QStringLiteral("detected")).toArray().size(), 2);
        QCOMPARE(o.value(QStringLiteral("event")).toString(), QStringLiteral("motion"));
    }

    void kindsAreKnownByEveryName_data()
    {
        QTest::addColumn<QString>("reported");
        QTest::addColumn<QString>("kind");
        const auto row = [](const char *reported, const char *kind) {
            QTest::newRow(reported) << QString::fromLatin1(reported) << QString::fromLatin1(kind);
        };
        row("MD", "");
        row("people", "person");
        row("dog_cat", "animal");
        row("vehicle", "vehicle");
        row("something new", "");
        row("tns1:RuleEngine/CellMotionDetector/Motion/IsMotion", "");
        row("tns1:RuleEngine/MyRuleDetector/PeopleDetect/State", "person");
        row("tns1:RuleEngine/MyRuleDetector/DogCatDetect/State", "animal");
        row("tns1:RuleEngine/MyRuleDetector/VehicleDetect/State", "vehicle");
        row("tns1:RuleEngine/MyRuleDetector/FaceDetect/State", "face");
        row("tns1:RuleEngine/MyRuleDetector/Visitor/State", "visitor");
    }
    void kindsAreKnownByEveryName()
    {
        QFETCH(QString, reported);
        QFETCH(QString, kind);
        QCOMPARE(leolink::detectionKind(reported), kind);
        QVERIFY(kind.isEmpty() || leolink::detectionKinds().contains(kind));
    }

    /// A line cut short by a crash costs that line, not the log.
    void eventLogSurvivesAHalfLine()
    {
        EventLog log;
        log.clear();
        EventEntry e;
        e.time = QDateTime::currentDateTime();
        e.message = QStringLiteral("whole");
        log.append(e);
        QFile f(EventLog::path());
        QVERIFY(f.open(QIODevice::Append));
        f.write("{\"time\":\"2026-");
        f.close();
        QCOMPARE(log.read().size(), 1);
        // Nor the event after it.
        log.append(e);
        QCOMPARE(log.read().size(), 2);
        log.clear();
    }
};

QTEST_GUILESS_MAIN(TestEvents)
#include "tst_events.moc"
