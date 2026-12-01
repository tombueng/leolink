// Motion events over ONVIF PullPoint, against an event service on the loopback
// interface.

#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include "FakeWebServer.h"
#include "OnvifEvents.h"

using leolink::CameraConfig;
using leolink::OnvifEvents;

class TestOnvif : public QObject {
    Q_OBJECT

private:
    static CameraConfig camera()
    {
        CameraConfig c;
        c.id = QStringLiteral("cam");
        c.host = QStringLiteral("192.0.2.10");
        c.password = QStringLiteral("not-a-real-password");
        return c;
    }

private slots:
    void cleanup() { OnvifEvents::setTimings(15000, 30000); }

    /// A camera that lost power or Wi-Fi with the subscription request under
    /// way: nothing closes the connection, and nothing answers. With no
    /// timeout the request waited for ever — no failure, no retry, and the
    /// camera's motion events gone for the rest of the session.
    void subscribeThatHangsIsLostAndRetried()
    {
        OnvifEvents::setTimings(300, 200);
        FakeWebServer server([](const FakeWebServer::Request &) {
            FakeWebServer::Response r;
            r.delayMs = 60000;
            return r;
        });
        OnvifEvents events(camera());
        events.setNetwork(new RedirectingNetwork(server.port(), &events));
        QSignalSpy lost(&events, &OnvifEvents::lost);
        events.start();
        QVERIFY(lost.wait(3000));

        // And asked again, as it was asked the first time: a camera that did
        // not answer has not refused the lifetime asked for.
        QTRY_VERIFY_WITH_TIMEOUT(server.requests().size() >= 2, 3000);
        for (const FakeWebServer::Request &r : server.requests())
            QVERIFY(r.body.contains("InitialTerminationTime"));
        events.stop();
    }

    /// A password kept behind a command is read once when the subscription is
    /// made, not on every envelope. Pulls go out every few seconds, and the
    /// command runs synchronously on the UI thread.
    void secretIsReadOncePerSubscription()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString counter = dir.filePath(QStringLiteral("count"));

        CameraConfig c = camera();
        c.passwordSource = QStringLiteral("command");
        c.passwordCommand =
            QStringLiteral("echo x >> %1; printf secret").arg(counter);

        FakeWebServer server([](const FakeWebServer::Request &request) {
            FakeWebServer::Response r;
            r.contentType = "application/soap+xml";
            if (request.body.contains("CreatePullPointSubscription")) {
                r.body = QByteArrayLiteral(
                    "<s:Envelope><s:Body><CreatePullPointSubscriptionResponse>"
                    "<SubscriptionReference><Address>http://127.0.0.1:9"
                    "/onvif/event_service</Address></SubscriptionReference>"
                    "<CurrentTime>2026-01-01T00:00:00Z</CurrentTime>"
                    "<TerminationTime>2026-01-01T01:00:00Z</TerminationTime>"
                    "</CreatePullPointSubscriptionResponse></s:Body></s:Envelope>");
            } else {
                r.body = QByteArrayLiteral(
                    "<s:Envelope><s:Body><PullMessagesResponse/></s:Body>"
                    "</s:Envelope>");
            }
            return r;
        });

        OnvifEvents events(c);
        events.setNetwork(new RedirectingNetwork(server.port(), &events));
        events.start();

        // Let the long-poll loop turn over several times.
        QTRY_VERIFY_WITH_TIMEOUT(server.requests().size() >= 6, 10000);
        events.stop();

        QFile f(counter);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(int(f.readAll().count('\n')), 1);
    }
};

QTEST_GUILESS_MAIN(TestOnvif)
#include "tst_onvif.moc"
