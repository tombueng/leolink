// The camera's HTTP API: logging in, asking, and what goes wrong — against a
// web server that answers the way an E1 Zoom did.

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMap>
#include <QNetworkReply>
#include <QSignalSpy>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QTest>
#include <QTimer>

#include "TestTime.h"
#include "FakeWebServer.h"
#include "HttpApiLink.h"
#include "ReolinkClient.h"

using leolink::CameraConfig;
using leolink::Recording;
using leolink::ReolinkClient;

namespace {

const QString kPassword = QStringLiteral("not-a-real-password");

/// The CGI API of one camera: a login with a lease, and every read the
/// fixtures hold.
struct HttpCamera {
    int logins{0};
    int issued{0};
    QString token;
    /// Turned down once with -6, as a lapsed session is.
    bool expireNext{false};
    bool closed{false};   ///< no login is let in any more
    /// Answered 502 this many times, as newer firmware does under load.
    int overloaded{0};
    QStringList asked;
    /// Answers for commands the fixtures do not hold, by command.
    QHash<QString, QJsonObject> values;
    /// Commands turned down, with the code to give.
    QHash<QString, int> refuse;
    /// What is on the card, by day; a search answers as real cameras do, for
    /// the day it starts on and no other.
    QMap<QDate, QJsonArray> card;
    /// Every `Search` as it was asked.
    QList<QJsonObject> searches;
    /// How `Playback` is answered: 404 on a Video Doorbell.
    int playback{200};
    /// Answers with this error as JSON instead, under a 200.
    int refusal{0};
    /// Turns the search for this day down.
    QDate broken;

    static QJsonObject clip(const QString &name, const QDateTime &start, int seconds,
                            const QJsonValue &size)
    {
        const auto fields = [](const QDateTime &t) {
            return QJsonObject{{QStringLiteral("year"), t.date().year()},
                               {QStringLiteral("mon"), t.date().month()},
                               {QStringLiteral("day"), t.date().day()},
                               {QStringLiteral("hour"), t.time().hour()},
                               {QStringLiteral("min"), t.time().minute()},
                               {QStringLiteral("sec"), t.time().second()}};
        };
        return {{QStringLiteral("name"), name}, {QStringLiteral("size"), size},
                {QStringLiteral("type"), QStringLiteral("main")},
                {QStringLiteral("StartTime"), fields(start)},
                {QStringLiteral("EndTime"), fields(start.addSecs(seconds))}};
    }

    QJsonObject search(const QJsonObject &asked)
    {
        searches << asked;
        const auto day = [&asked](const char *which) {
            const QJsonObject t = asked.value(QLatin1String(which)).toObject();
            return QDate(t.value(QStringLiteral("year")).toInt(), t.value(QStringLiteral("mon")).toInt(),
                         t.value(QStringLiteral("day")).toInt());
        };
        QJsonObject result{{QStringLiteral("channel"), 0}};
        if (asked.value(QStringLiteral("onlyStatus")).toInt() == 0) {
            if (card.contains(day("StartTime")))
                result[QStringLiteral("File")] = card.value(day("StartTime"));
        } else {
            QJsonArray status;
            // Whole months, whatever part of them was asked about.
            for (QDate m(day("StartTime").year(), day("StartTime").month(), 1);
                 m <= day("EndTime"); m = m.addMonths(1)) {
                QString table;
                for (int d = 0; d < m.daysInMonth(); ++d)
                    table += card.contains(m.addDays(d)) ? QLatin1Char('1') : QLatin1Char('0');
                if (table.contains(QLatin1Char('1')))
                    status.append(QJsonObject{{QStringLiteral("year"), m.year()},
                                              {QStringLiteral("mon"), m.month()},
                                              {QStringLiteral("table"), table}});
            }
            if (!status.isEmpty())
                result[QStringLiteral("Status")] = status;
        }
        return {{QStringLiteral("SearchResult"), result}};
    }

    /// Commands left unanswered for a minute, as a camera that has gone does.
    QStringList hang;
    /// Commands answered late, by how much.
    QHash<QString, int> slow;

    static QJsonObject failure(const QString &cmd, int rspCode)
    {
        return {{QStringLiteral("cmd"), cmd}, {QStringLiteral("code"), 1},
                {QStringLiteral("error"), QJsonObject{{QStringLiteral("rspCode"), rspCode},
                                                      {QStringLiteral("detail"), QStringLiteral("x")}}}};
    }

    FakeWebServer::Response answer(const FakeWebServer::Request &request)
    {
        FakeWebServer::Response response;
        if (request.path != QLatin1String("/cgi-bin/api.cgi")) {
            response.status = 404;
            return response;
        }
        if (overloaded > 0) {
            --overloaded;
            response.status = 502;
            return response;
        }
        if (request.method == "GET") {
            asked << request.query.queryItemValue(QStringLiteral("cmd"));
            if (token.isEmpty() ||
                request.query.queryItemValue(QStringLiteral("token")) != token) {
                response.status = 401;
                return response;
            }
            response.status = playback;
            response.contentType = refusal ? "application/json" : "video/mp4";
            response.body = refusal ? QJsonDocument(QJsonArray{failure(asked.last(), refusal)}).toJson()
                                    : QByteArray(200000, 'v');
            // The rest never comes: whoever wants all of it waits in vain.
            if (playback == 200 && !refusal)
                response.stallAfterBytes = 1000;
            return response;
        }
        const QJsonObject entry = QJsonDocument::fromJson(request.body).array().first().toObject();
        const QString cmd = entry.value(QStringLiteral("cmd")).toString();
        asked << cmd;
        QJsonObject reply;
        if (cmd == QLatin1String("Login")) {
            ++logins;
            const QJsonObject user = entry.value(QStringLiteral("param")).toObject()
                                         .value(QStringLiteral("User")).toObject();
            if (closed || user.value(QStringLiteral("password")).toString() != kPassword) {
                reply = failure(cmd, -7);
            } else {
                token = QStringLiteral("token%1").arg(++issued);
                reply = {{QStringLiteral("cmd"), cmd}, {QStringLiteral("code"), 0},
                         {QStringLiteral("value"),
                          QJsonObject{{QStringLiteral("Token"),
                                       QJsonObject{{QStringLiteral("name"), token},
                                                   {QStringLiteral("leaseTime"), 3600}}}}}};
            }
        } else if (cmd == QLatin1String("Logout")) {
            reply = {{QStringLiteral("cmd"), cmd}, {QStringLiteral("code"), 0}};
        } else if (token.isEmpty() ||
                   request.query.queryItemValue(QStringLiteral("token")) != token) {
            reply = failure(cmd, -6);
        } else if (expireNext) {
            expireNext = false;
            token.clear();
            reply = failure(cmd, -6);
        } else if (refuse.contains(cmd)) {
            reply = failure(cmd, refuse.value(cmd));
        } else if (cmd == QLatin1String("Search") && broken.isValid() &&
                   entry.value(QStringLiteral("param")).toObject().value(QStringLiteral("Search"))
                           .toObject().value(QStringLiteral("StartTime")).toObject()
                           .value(QStringLiteral("day")).toInt() == broken.day()) {
            reply = failure(cmd, -31);
        } else if (cmd == QLatin1String("Search")) {
            reply = {{QStringLiteral("cmd"), cmd}, {QStringLiteral("code"), 0},
                     {QStringLiteral("value"),
                      search(entry.value(QStringLiteral("param")).toObject()
                                 .value(QStringLiteral("Search")).toObject())}};
        } else if (values.contains(cmd)) {
            reply = {{QStringLiteral("cmd"), cmd}, {QStringLiteral("code"), 0},
                     {QStringLiteral("value"), values.value(cmd)}};
        } else {
            QFile f(QStringLiteral(LEOLINK_FIXTURES "/e1zoom/http/") + cmd + QStringLiteral(".json"));
            reply = f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object()
                                                : failure(cmd, -9);
        }
        response.body = QJsonDocument(QJsonArray{reply}).toJson(QJsonDocument::Compact);
        if (hang.contains(cmd))
            response.delayMs = 60000;
        else
            response.delayMs = slow.value(cmd, 0);
        return response;
    }
};

} // namespace

class TestReolinkClient : public QObject {
    Q_OBJECT

private:
    HttpCamera m_camera;
    std::unique_ptr<FakeWebServer> m_server;
    std::unique_ptr<ReolinkClient> m_client;
    RedirectingNetwork *m_net{nullptr};

    CameraConfig config(const QString &password = kPassword) const
    {
        CameraConfig c;
        c.id = QStringLiteral("test");
        c.host = QStringLiteral("192.0.2.10");
        c.password = password;
        return c;
    }

    void connectTo(const CameraConfig &camera)
    {
        m_client = std::make_unique<ReolinkClient>();
        m_net = new RedirectingNetwork(m_server->port(), m_client.get());
        m_client->setNetwork(m_net);
        m_client->setCamera(camera);
    }

private slots:
    void initTestCase()
    {
        // The waits these tests run out are seconds long: a tenth of each.
        leolink::TestTime::setScale(0.1);
    }

    void init()
    {
        m_camera = HttpCamera{};
        m_server = std::make_unique<FakeWebServer>(
            [this](const FakeWebServer::Request &r) { return m_camera.answer(r); });
    }

    void cleanup()
    {
        m_client.reset();
        m_server.reset();
        leolink::HttpApiLink::setRequestTimeout(60000);
        leolink::HttpApiLink::setQuitting(false);
    }

    /// The camera lost power with the request under way: no answer, ever.
    void unansweredRequestGivesUp()
    {
        leolink::HttpApiLink::setRequestTimeout(300);
        m_server = std::make_unique<FakeWebServer>([](const FakeWebServer::Request &) {
            FakeWebServer::Response r;
            r.delayMs = 60000;
            return r;
        });
        connectTo(config());
        QSignalSpy failed(m_client.get(), &ReolinkClient::testFailed);
        m_client->testConnection();
        QVERIFY(failed.wait(10000));
    }

    void downloadAcceptsTheCamerasCertificate()
    {
        CameraConfig camera = config();
        camera.https = true;
        connectTo(camera);
        leolink::Recording recording;
        recording.name = QStringLiteral("a.mp4");
        QNetworkRequest request;
        m_client->download(recording, [&request](QNetworkReply *reply, int, const QString &) {
            if (reply) {
                request = reply->request();
                reply->abort();
                reply->deleteLater();
            }
        });
        QTRY_VERIFY_WITH_TIMEOUT(request.url().isValid(), 5000);
        QCOMPARE(m_net->intended().last().scheme(), QStringLiteral("https"));
        QCOMPARE(request.sslConfiguration().peerVerifyMode(), QSslSocket::VerifyNone);
    }

    /// The Test button in the camera list.
    void testIdentifiesTheCamera()
    {
        connectTo(config());
        QSignalSpy ok(m_client.get(), &ReolinkClient::testSucceeded);
        QSignalSpy identified(m_client.get(), &ReolinkClient::deviceIdentified);
        m_client->testConnection();
        QVERIFY(ok.wait(5000));
        QCOMPARE(identified.first().first().toJsonObject().value(QStringLiteral("model")).toString(),
                 QStringLiteral("E1 Zoom"));
        const QString summary = ok.first().first().toString();
        QVERIFY2(summary.contains(QLatin1String("E1 Zoom")) &&
                     summary.contains(QLatin1String("v3.1.0.4417")),
                 qPrintable(summary));
        QCOMPARE(m_camera.asked, (QStringList{QStringLiteral("Login"), QStringLiteral("GetDevInfo")}));
    }

    void wrongPasswordSaysSo()
    {
        connectTo(config(QStringLiteral("wrong")));
        QSignalSpy failed(m_client.get(), &ReolinkClient::testFailed);
        m_client->testConnection();
        QVERIFY(failed.wait(5000));
        QCOMPARE(failed.first().first().toString(), ReolinkClient::describeError(-7));
    }

    void nobodyThere()
    {
        const quint16 port = m_server->port();
        m_server.reset();
        m_client = std::make_unique<ReolinkClient>();
        m_client->setNetwork(new RedirectingNetwork(port, m_client.get()));
        m_client->setCamera(config());
        QSignalSpy failed(m_client.get(), &ReolinkClient::testFailed);
        m_client->testConnection();
        QVERIFY(failed.wait(5000));
        QVERIFY(failed.first().first().toString().contains(QLatin1String("192.0.2.10")));
    }

    /// The camera dialog asks for every section at once. Each wanted a session,
    /// none existed yet, and every one of them logged in: twenty sessions, of
    /// which the camera allows a handful. One login, and the rest wait for it.
    void oneLoginForEverything()
    {
        connectTo(config());
        QSignalSpy ready(m_client.get(), &ReolinkClient::sectionReady);
        const QStringList sections{
            QStringLiteral("GetEnc"),   QStringLiteral("GetImage"),   QStringLiteral("GetIsp"),
            QStringLiteral("GetOsd"),   QStringLiteral("GetMask"),    QStringLiteral("GetMdAlarm"),
            QStringLiteral("GetRecV20"), QStringLiteral("GetEmailV20"), QStringLiteral("GetFtpV20"),
            QStringLiteral("GetNetPort"), QStringLiteral("GetTime"),  QStringLiteral("GetIrLights"),
        };
        for (const QString &s : sections)
            m_client->fetchSection(s, {{QStringLiteral("channel"), 0}});
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), sections.size(), 10000);
        QCOMPARE(m_camera.logins, 1);

        // And the ranges come with each, which the dialog's forms are built from.
        for (const QList<QVariant> &signal : ready)
            if (signal.at(0).toString() == QLatin1String("GetEnc"))
                QVERIFY(!signal.at(2).toJsonObject().isEmpty());
    }

    /// Another client on the same camera, as the main window's status poller
    /// is to a settings dialog.
    std::unique_ptr<ReolinkClient> neighbour()
    {
        auto other = std::make_unique<ReolinkClient>();
        other->setNetwork(new RedirectingNetwork(m_server->port(), other.get()));
        other->setCamera(config());
        return other;
    }

    /// A settings dialog closed while its requests were still out. Their places
    /// on the wire belong to the camera, shared with every other client on it,
    /// and only the answers gave them back — answers nobody was left to hear.
    /// The camera starts at one request at a time, so a single lost place
    /// stalled the status poller, PTZ and the next dialog until a restart.
    /// Repeated, because each round would lose one more.
    void placeComesBackWhenTheClientGoes()
    {
        m_camera.hang << QStringLiteral("GetEnc");
        const auto other = neighbour();
        for (int round = 1; round <= 3; ++round) {
            connectTo(config());
            m_client->fetchSection(QStringLiteral("GetEnc"));
            QTRY_COMPARE_WITH_TIMEOUT(m_camera.asked.count(QStringLiteral("GetEnc")), round, 5000);
            m_client.reset();

            QSignalSpy ready(other.get(), &ReolinkClient::sectionReady);
            other->fetchSection(QStringLiteral("GetImage"));
            QVERIFY2(ready.wait(5000), qPrintable(QStringLiteral("round %1").arg(round)));
        }
    }

    /// A client that goes while leolink runs sends its logout and leaves it to
    /// the event loop. It used to wait for the answer with an event loop of
    /// its own, inside its owner's destructor, and whatever else was due by
    /// then — another object's answer, a timer, a scan ending — ran there,
    /// against a dialog part way through being destroyed.
    void goingRunsNothingElse()
    {
        connectTo(config());
        QSignalSpy ready(m_client.get(), &ReolinkClient::sectionReady);
        m_client->fetchSection(QStringLiteral("GetEnc"));
        QVERIFY(ready.wait(5000));   // logged in, so there is a session to hand back

        bool ran = false;
        QTimer::singleShot(0, [&ran] { ran = true; });
        m_client.reset();
        QVERIFY(!ran);
        QTRY_VERIFY(ran);
    }

    /// On the way out of the program there may be no event loop left to carry
    /// a logout, so then it is waited for, and the event loop runs meanwhile.
    /// An answer that landed then was handed to its caller: a settings dialog
    /// whose members were already destroyed, since the dialog's children go
    /// after the dialog's own fields. Nothing is handed on, or sent, once the
    /// client has started to go.
    void nothingHeardWhileGoing()
    {
        leolink::HttpApiLink::setQuitting(true);
        connectTo(config());
        QSignalSpy ready(m_client.get(), &ReolinkClient::sectionReady);
        m_client->fetchSection(QStringLiteral("GetEnc"));
        QVERIFY(ready.wait(5000));

        m_camera.slow.insert(QStringLiteral("GetImage"), 150);
        QObject listener;
        int heard = 0;
        connect(m_client.get(), &ReolinkClient::sectionReady, &listener, [&heard] { ++heard; });
        connect(m_client.get(), &ReolinkClient::failed, &listener, [&heard] { ++heard; });
        m_client->fetchSection(QStringLiteral("GetImage"));
        m_client->fetchSection(QStringLiteral("GetIsp"));
        QTRY_VERIFY_WITH_TIMEOUT(m_camera.asked.contains(QStringLiteral("GetImage")), 5000);
        const int askedBefore = m_camera.asked.size();
        m_client.reset();

        QCOMPARE(heard, 0);
        // GetIsp was waiting its turn behind GetImage, and is never sent.
        QVERIFY(!m_camera.asked.mid(askedBefore).contains(QStringLiteral("GetIsp")));
    }

    /// The same request out when its client is pointed at another camera, as
    /// Test does. Its place went back to the new camera's count, not to the one
    /// it was taken from: one camera stalled for good, the other a place over.
    void placeGoesBackWhereItCameFrom()
    {
        leolink::HttpApiLink::setRequestTimeout(1000);
        m_camera.hang << QStringLiteral("GetEnc");
        const auto other = neighbour();
        connectTo(config());
        m_client->fetchSection(QStringLiteral("GetEnc"));
        QTRY_COMPARE_WITH_TIMEOUT(m_camera.asked.count(QStringLiteral("GetEnc")), 1, 5000);

        CameraConfig elsewhere = config();
        elsewhere.host = QStringLiteral("192.0.2.11");
        m_client->setCamera(elsewhere);

        // Once the abandoned request has timed out, the first camera is free
        // again, for this round and the next.
        for (int round = 1; round <= 2; ++round) {
            QSignalSpy ready(other.get(), &ReolinkClient::sectionReady);
            other->fetchSection(QStringLiteral("GetImage"));
            QVERIFY2(ready.wait(5000), qPrintable(QStringLiteral("round %1").arg(round)));
        }
        QSignalSpy moved(m_client.get(), &ReolinkClient::sectionReady);
        m_client->fetchSection(QStringLiteral("GetImage"));
        QVERIFY(moved.wait(5000));
    }

    /// A session lapses while the client lives on. Before, every request after
    /// that failed for good; now the client logs in once more and carries on.
    void lapsedSessionIsRenewed()
    {
        connectTo(config());
        QSignalSpy ready(m_client.get(), &ReolinkClient::sectionReady);
        QSignalSpy failed(m_client.get(), &ReolinkClient::failed);
        m_client->fetchSection(QStringLiteral("GetEnc"));
        QVERIFY(ready.wait(5000));
        m_camera.expireNext = true;
        m_client->fetchSection(QStringLiteral("GetImage"));
        QVERIFY(ready.wait(5000));
        QCOMPARE(m_camera.logins, 2);
        QCOMPARE(failed.size(), 0);
    }

    /// 502 is "not now", and asked again once after a pause.
    void overloadedCameraIsAskedAgain()
    {
        connectTo(config());
        m_camera.overloaded = 1;
        QSignalSpy ok(m_client.get(), &ReolinkClient::testSucceeded);
        m_client->testConnection();
        QVERIFY(ok.wait(10000));
    }

    /// A move turned away with 502 is asked again from the back of the queue.
    /// The Stop that followed it went first, the move after it, and the
    /// camera turned until it reached the end of its travel. A move is now
    /// asked again only while nothing newer has been asked of the camera.
    void retriedMoveDoesNotOutliveItsStop()
    {
        connectTo(config());
        QSignalSpy ok(m_client.get(), &ReolinkClient::testSucceeded);
        m_client->testConnection();
        QVERIFY(ok.wait(10000));

        const auto ops = [this] {
            QStringList out;
            for (const FakeWebServer::Request &r : m_server->requests()) {
                const QJsonObject entry =
                    QJsonDocument::fromJson(r.body).array().first().toObject();
                if (entry.value(QStringLiteral("cmd")).toString() == QLatin1String("PtzCtrl"))
                    out << entry.value(QStringLiteral("param")).toObject()
                               .value(QStringLiteral("op")).toString();
            }
            return out;
        };

        m_camera.overloaded = 1;
        m_client->ptz(QStringLiteral("Left"));
        m_client->ptz(QStringLiteral("Stop"));
        QTRY_VERIFY_WITH_TIMEOUT(ops().contains(QStringLiteral("Stop")), 10000);
        QTest::qWait(leolink::TestTime::scaled(3000));   // longer than the pause before a retry
        QVERIFY2(ops().last() == QLatin1String("Stop"), qPrintable(ops().join(QLatin1Char(' '))));

        // A move that is still the latest is asked again, as before.
        m_camera.overloaded = 1;
        m_client->ptz(QStringLiteral("Right"));
        QTRY_COMPARE_WITH_TIMEOUT(ops().count(QStringLiteral("Right")), 2, 10000);
    }

    /// Two cameras behind one address — port-forwarded, each on channel 0 —
    /// are two cameras: a command to one does not count as newer than a
    /// move waiting to be asked again on the other.
    void ptzCommandsAreCountedPerCamera()
    {
        CameraConfig first = config();
        first.id = QStringLiteral("cam-a");
        CameraConfig second = config();
        second.id = QStringLiteral("cam-b");
        ReolinkClient a, b;
        a.setCamera(first);
        b.setCamera(second);
        const auto aStill = a.newPtzCommand();
        b.newPtzCommand();
        QVERIFY(aStill());
        a.newPtzCommand();
        QVERIFY(!aStill());
    }

    void unsupportedSectionIsTold()
    {
        connectTo(config());
        QSignalSpy failed(m_client.get(), &ReolinkClient::failed);
        m_client->fetchSection(QStringLiteral("GetBuzzerAlarmV20"));
        QVERIFY(failed.wait(5000));
        QCOMPARE(m_client->lastErrorCode(), -9);
        QVERIFY(ReolinkClient::meansUnsupported(-9));
    }

    void writeIsSent()
    {
        connectTo(config());
        QSignalSpy applied(m_client.get(), &ReolinkClient::sectionApplied);
        m_client->applySection(QStringLiteral("SetOsd"),
                               {{QStringLiteral("Osd"), QJsonObject{{QStringLiteral("watermark"), 1}}}});
        // The fixtures hold no answer to a set, so the camera says -9; what
        // matters here is what was sent, and that it went with the session.
        QTRY_VERIFY_WITH_TIMEOUT(m_camera.asked.contains(QStringLiteral("SetOsd")), 5000);
        const FakeWebServer::Request set = m_server->requests().last();
        QCOMPARE(set.query.queryItemValue(QStringLiteral("token")), m_camera.token);
        const QJsonObject entry = QJsonDocument::fromJson(set.body).array().first().toObject();
        QCOMPARE(entry.value(QStringLiteral("param")).toObject().value(QStringLiteral("Osd"))
                     .toObject().value(QStringLiteral("watermark")).toInt(), 1);
    }

    /// An E1 Zoom answers port 80 only with a redirect.
    void httpsWhereThatIsAllThereIs()
    {
        CameraConfig camera = config();
        camera.caps.known = true;
        camera.caps.https = true;
        connectTo(camera);
        QSignalSpy ok(m_client.get(), &ReolinkClient::testSucceeded);
        m_client->testConnection();
        QVERIFY(ok.wait(5000));
        QCOMPARE(m_net->intended().first().scheme(), QStringLiteral("https"));
    }

    /// A camera found to have no web server is never asked to log in to one:
    /// an E1 Pro was, every thirty seconds, for as long as the window was open.
    void noWebServerNoHttp()
    {
        CameraConfig camera = config();
        camera.host = QStringLiteral("127.0.0.1");   // nothing on 9000 here
        camera.caps.known = true;
        camera.caps.rtsp = true;
        camera.caps.baichuan = true;
        connectTo(camera);
        QSignalSpy failed(m_client.get(), &ReolinkClient::failed);
        m_client->fetchSection(QStringLiteral("GetEnc"));
        QVERIFY(failed.wait(15000));
        QVERIFY2(failed.first().first().toString().contains(QLatin1String("Baichuan")),
                 qPrintable(failed.first().first().toString()));
        QVERIFY(m_server->requests().isEmpty());
    }

    /// Which cameras get the turning buttons, from what GetAbility says of
    /// the channel. An E1 Zoom gives its kind as ptzType 5 and supportZoom 0.
    void ptzAbility_data()
    {
        QTest::addColumn<int>("ptzCtrl");
        QTest::addColumn<int>("ptzType");
        QTest::addColumn<int>("supportZoom");
        QTest::addColumn<bool>("canMove");
        QTest::addColumn<bool>("canZoom");
        QTest::newRow("E1 Zoom") << 1 << 5 << 0 << true << true;
        QTest::newRow("says zoom") << 1 << 0 << 1 << true << true;
        QTest::newRow("pan and tilt") << 1 << 0 << 0 << true << false;
        QTest::newRow("fixed") << 0 << 0 << 0 << false << false;
    }

    void ptzAbility()
    {
        QFETCH(int, ptzCtrl);
        QFETCH(int, ptzType);
        QFETCH(int, supportZoom);
        QFETCH(bool, canMove);
        QFETCH(bool, canZoom);
        const auto ver = [](int v) { return QJsonObject{{QStringLiteral("ver"), v}}; };
        m_camera.values.insert(
            QStringLiteral("GetAbility"),
            {{QStringLiteral("Ability"),
              QJsonObject{{QStringLiteral("abilityChn"),
                           QJsonArray{QJsonObject{{QStringLiteral("ptzCtrl"), ver(ptzCtrl)},
                                                  {QStringLiteral("ptzType"), ver(ptzType)},
                                                  {QStringLiteral("supportZoom"),
                                                   ver(supportZoom)}}}}}}});
        connectTo(config());
        QSignalSpy known(m_client.get(), &ReolinkClient::ptzKnown);
        m_client->fetchAbilities();
        QVERIFY(known.wait(5000));
        QCOMPARE(known.first().at(0).toBool(), canMove);
        QCOMPARE(known.first().at(1).toBool(), canZoom);
    }

    /// Whether there is a card in the camera. One that does not say may have one.
    void cardFitted_data()
    {
        QTest::addColumn<QString>("disks");
        QTest::addColumn<bool>("fitted");
        QTest::newRow("a card") << QStringLiteral(R"([{"capacity":59335,"format":1,"mount":1,"size":1}])") << true;
        QTest::newRow("an empty slot") << QStringLiteral("[]") << false;
        QTest::newRow("a slot that is listed, empty") << QStringLiteral(R"([{"capacity":0,"mount":0}])") << false;
        QTest::newRow("not told") << QString() << true;
    }
    void cardFitted()
    {
        QFETCH(QString, disks);
        QFETCH(bool, fitted);
        m_camera.values.remove(QStringLiteral("GetHddInfo"));
        if (!disks.isEmpty())
            m_camera.values.insert(QStringLiteral("GetHddInfo"),
                                   {{QStringLiteral("HddInfo"), QJsonDocument::fromJson(disks.toUtf8()).array()}});
        connectTo(config());
        QSignalSpy card(m_client.get(), &ReolinkClient::cardKnown);
        QSignalSpy ptz(m_client.get(), &ReolinkClient::ptzKnown);
        QSignalSpy failed(m_client.get(), &ReolinkClient::failed);
        m_client->fetchAbilities();
        QVERIFY(ptz.wait(5000));
        QCOMPARE(card.count(), 1);
        QCOMPARE(card.first().at(0).toBool(), fitted);
        QCOMPARE(failed.count(), 0);
    }

    /// The lease has run out and the password is another one by now: refused
    /// once, and not tried again for the next question.
    void aRefusedLoginIsNotRepeated()
    {
        connectTo(config());
        QSignalSpy ptz(m_client.get(), &ReolinkClient::ptzKnown);
        m_client->fetchAbilities();
        QVERIFY(ptz.wait(5000));
        const int before = m_camera.logins;
        m_camera.expireNext = true;
        m_camera.closed = true;
        m_client->fetchAbilities();
        QVERIFY(ptz.wait(5000));
        QTest::qWait(300);
        QCOMPARE(m_camera.logins, before + 1);
        QCOMPARE(ptz.count(), 2);
    }

    /// Firmware without GetAbility gets no buttons, and no complaint.
    void ptzAbilityUnknown()
    {
        connectTo(config());
        QSignalSpy known(m_client.get(), &ReolinkClient::ptzKnown);
        QSignalSpy failed(m_client.get(), &ReolinkClient::failed);
        m_client->fetchAbilities();
        QVERIFY(known.wait(5000));
        QCOMPARE(known.first().at(0).toBool(), false);
        QCOMPARE(known.first().at(1).toBool(), false);
        QCOMPARE(failed.count(), 0);
    }

    /// Saved positions and the home position over the HTTP API: what an E1
    /// Zoom lists, and what each change sends it.
    void ptzPositions()
    {
        const auto place = [](int id, int enable, const char *name) {
            return QJsonObject{{QStringLiteral("channel"), 0}, {QStringLiteral("enable"), enable},
                               {QStringLiteral("id"), id}, {QStringLiteral("name"), QLatin1String(name)}};
        };
        m_camera.values.insert(QStringLiteral("GetPtzPreset"),
                               {{QStringLiteral("PtzPreset"),
                                 QJsonArray{place(0, 1, "Gate"), place(1, 0, "pos2"), place(2, 1, ""), place(3, 0, "")}}});
        m_camera.values.insert(QStringLiteral("GetPtzGuard"),
                               {{QStringLiteral("PtzGuard"),
                                 QJsonObject{{QStringLiteral("benable"), 1}, {QStringLiteral("bexistPos"), 1},
                                             {QStringLiteral("timeout"), 45}}}});
        m_camera.values.insert(QStringLiteral("SetPtzPreset"), {});
        m_camera.values.insert(QStringLiteral("SetPtzGuard"), {});
        connectTo(config());

        leolink::PtzPositions got;
        QString error = QStringLiteral("nothing yet");
        const auto keep = [&](const leolink::PtzPositions &p, const QString &e) { got = p; error = e; };
        m_client->fetchPtzPositions(keep);
        QTRY_COMPARE(error, QString());
        QCOMPARE(got.saved.size(), 2);
        QCOMPARE(got.saved.at(0).id, 0);
        QCOMPARE(got.saved.at(0).name, QStringLiteral("Gate"));
        QCOMPARE(got.saved.at(1).name, QStringLiteral("2"));   // unnamed: its number
        QCOMPARE(got.free, (QList<int>{1, 3}));
        QVERIFY(got.canRename);
        QVERIFY(got.canHome && got.hasHome);
        QCOMPARE(got.homeAfter, 45);

        QStringList told;
        const auto tell = [&told](const QString &e) { told << e; };
        m_client->savePtzPosition(QStringLiteral("Yard"), tell);
        QTRY_COMPARE(told.size(), 1);
        // The list still says that 1 is free; a real one lags like that.
        m_client->savePtzPosition(QStringLiteral("Shed"), tell);
        QTRY_COMPARE(told.size(), 2);
        m_client->savePtzPosition(QStringLiteral("One too many"), tell);
        QTRY_COMPARE(told.size(), 3);
        QVERIFY(!told.takeLast().isEmpty());
        m_client->renamePtzPosition(2, QStringLiteral("Barn"), tell);
        m_client->deletePtzPosition(0, tell);
        m_client->savePtzHome(tell);
        m_client->setPtzHomeAfter(0, tell);
        m_client->setPtzHomeAfter(120, tell);
        QTRY_COMPARE(told.size(), 7);
        QCOMPARE(told.join(QString()), QString());

        QList<QJsonObject> sent;
        for (const FakeWebServer::Request &r : m_server->requests()) {
            const QJsonObject entry = QJsonDocument::fromJson(r.body).array().first().toObject();
            const QJsonObject param = entry.value(QStringLiteral("param")).toObject();
            for (const char *section : {"PtzPreset", "PtzGuard"})
                if (entry.value(QStringLiteral("cmd")).toString().startsWith(QLatin1String("SetPtz")) &&
                    param.contains(QLatin1String(section)))
                    sent << param.value(QLatin1String(section)).toObject();
        }
        QCOMPARE(sent.size(), 7);
        QCOMPARE(sent.takeFirst(), place(1, 1, "Yard"));
        QCOMPARE(sent.takeFirst(), place(3, 1, "Shed"));
        // A name alone: with "enable" it would become where the camera points.
        QCOMPARE(sent.first().value(QStringLiteral("name")).toString(), QStringLiteral("Barn"));
        QVERIFY(!sent.first().contains(QStringLiteral("enable")));
        QCOMPARE(sent.at(1).value(QStringLiteral("enable")).toInt(), 0);
        QCOMPARE(sent.at(1).value(QStringLiteral("id")).toInt(-1), 0);
        QCOMPARE(sent.at(2).value(QStringLiteral("bSaveCurrentPos")).toInt(), 1);
        QCOMPARE(sent.at(3).value(QStringLiteral("benable")).toInt(-1), 0);
        QVERIFY(!sent.at(3).contains(QStringLiteral("timeout")));
        QCOMPARE(sent.at(4).value(QStringLiteral("benable")).toInt(), 1);
        QCOMPARE(sent.at(4).value(QStringLiteral("timeout")).toInt(), 120);

        // No home position on this one: the saved ones are still offered.
        m_camera.refuse.insert(QStringLiteral("GetPtzGuard"), -9);
        error = QStringLiteral("nothing yet");
        m_client->fetchPtzPositions(keep);
        QTRY_COMPARE(error, QString());
        QCOMPARE(got.saved.size(), 2);
        QVERIFY(!got.canHome);

        m_camera.refuse.insert(QStringLiteral("SetPtzPreset"), -26);
        told.clear();
        m_client->deletePtzPosition(2, tell);
        QTRY_COMPARE(told.size(), 1);
        QVERIFY(!told.first().isEmpty());
    }

    /// Turned away for now, and the camera moved before it is asked again: it
    /// would keep another place than the one that was meant.
    void aPlaceIsNotSavedAfterAMove()
    {
        m_camera.values.insert(QStringLiteral("SetPtzGuard"), {});
        m_camera.values.insert(QStringLiteral("PtzCtrl"), {});
        connectTo(config());
        QStringList told;
        m_client->ptz(QStringLiteral("Stop"));
        QTRY_VERIFY(m_camera.asked.contains(QStringLiteral("PtzCtrl")));
        QTest::qWait(100);
        m_camera.asked.clear();
        m_camera.overloaded = 1;
        m_client->savePtzHome([&told](const QString &e) { told << e; });
        m_client->ptz(QStringLiteral("Left"));   // before the refusal is back
        QTRY_COMPARE_WITH_TIMEOUT(told.size(), 1, 15000);
        QVERIFY(!told.first().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(m_camera.asked.contains(QStringLiteral("PtzCtrl")), 15000);
        QVERIFY(!m_camera.asked.contains(QStringLiteral("SetPtzGuard")));

        // Moved while a free place was still being looked for.
        m_camera.values.insert(QStringLiteral("SetPtzPreset"), {});
        told.clear();
        m_client->savePtzPosition(QStringLiteral("Gate"), [&told](const QString &e) { told << e; });
        m_client->ptz(QStringLiteral("Left"));
        QTRY_COMPARE_WITH_TIMEOUT(told.size(), 1, 15000);
        QVERIFY(!told.first().isEmpty());
        QVERIFY(!m_camera.asked.contains(QStringLiteral("SetPtzPreset")));
    }

    /// A move, its stop and a preset, as PtzCtrl on the camera's channel.
    void ptzMoves()
    {
        m_camera.values.insert(QStringLiteral("PtzCtrl"), {});
        connectTo(config());
        m_client->ptz(QStringLiteral("Left"));
        m_client->ptz(QStringLiteral("Stop"));
        m_client->ptzToPreset(3);

        const auto sent = [this] {
            QList<QJsonObject> params;
            for (const FakeWebServer::Request &r : m_server->requests()) {
                const QJsonObject entry =
                    QJsonDocument::fromJson(r.body).array().first().toObject();
                if (entry.value(QStringLiteral("cmd")).toString() == QLatin1String("PtzCtrl"))
                    params << entry.value(QStringLiteral("param")).toObject();
            }
            return params;
        };
        QTRY_COMPARE(sent().size(), 3);
        const QList<QJsonObject> params = sent();
        QCOMPARE(params.at(0).value(QStringLiteral("op")).toString(), QStringLiteral("Left"));
        QCOMPARE(params.at(0).value(QStringLiteral("channel")).toInt(), 0);
        QVERIFY(!params.at(0).contains(QStringLiteral("speed")));
        QCOMPARE(params.at(1).value(QStringLiteral("op")).toString(), QStringLiteral("Stop"));
        QCOMPARE(params.at(2).value(QStringLiteral("op")).toString(), QStringLiteral("ToPos"));
        QCOMPARE(params.at(2).value(QStringLiteral("id")).toInt(), 3);
    }

    /// A camera that turns a move down says so, through ptzFailed().
    void ptzRefused()
    {
        m_camera.refuse.insert(QStringLiteral("PtzCtrl"), -9);
        connectTo(config());
        QSignalSpy failed(m_client.get(), &ReolinkClient::ptzFailed);
        m_client->ptz(QStringLiteral("Up"));
        QVERIFY(failed.wait(5000));
        QVERIFY(!failed.first().first().toString().isEmpty());
    }

    /// What no protocol on the camera carries — the SD card, on one with
    /// RTSP alone — is turned down without asking anyone, and like any other
    /// answer: after the request has returned, not inside it.
    void nothingCarriesItIsTold()
    {
        CameraConfig camera = config();
        camera.host = QStringLiteral("127.0.0.1");
        camera.caps.known = true;
        camera.caps.rtsp = true;
        connectTo(camera);
        QStringList failed;
        m_client->searchRecordings(QDateTime::currentDateTime().addDays(-1),
                                   QDateTime::currentDateTime(), QStringLiteral("main"),
                                   [&](const QList<Recording> &, const QString &e) { failed << e; });
        QCOMPARE(failed.size(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 5000);
        QVERIFY2(failed.first().contains(QLatin1String("web server")),
                 qPrintable(failed.first()));
        QCOMPARE(m_client->lastErrorCode(), -9);
        QVERIFY(m_server->requests().isEmpty());
    }

    /// A camera answers a search over several days with the first of them, and
    /// leolink showed that as all there was. It also sends a file's size as
    /// text, which was read as nothing.
    void searchOverSeveralDays()
    {
        const auto at = [](int month, int day, int h, int m, int s = 0) {
            return QDateTime(QDate(2026, month, day), QTime(h, m, s));
        };
        const auto midnight =
            HttpCamera::clip(QStringLiteral("/mnt/sda/c.mp4"), at(11, 30, 23, 59, 50), 30,
                             QStringLiteral("3000000000"));
        m_camera.card = {
            {QDate(2026, 11, 27), {HttpCamera::clip(QStringLiteral("before.mp4"), at(11, 27, 8, 0), 9, 1)}},
            {QDate(2026, 11, 28), {HttpCamera::clip(QStringLiteral("a.mp4"), at(11, 28, 9, 0), 75, QStringLiteral("35094503")),
                                   HttpCamera::clip(QStringLiteral("b.mp4"), at(11, 28, 10, 0), 20, 1234)}},
            {QDate(2026, 11, 30), {midnight}},
            {QDate(2026, 12, 1), {midnight,   // still going on when the day began
                                  HttpCamera::clip(QStringLiteral("d.mp4"), at(12, 1, 7, 0), 20, QStringLiteral("x"))}},
            {QDate(2026, 12, 2), {HttpCamera::clip(QStringLiteral("after.mp4"), at(12, 2, 8, 0), 9, 1)}}};
        connectTo(config());
        QList<QList<Recording>> ready;
        QString error;
        const auto search = [&](const QDateTime &from, const QDateTime &to) {
            ready.clear();
            m_client->searchRecordings(from, to, QStringLiteral("main"),
                                       [&](const QList<Recording> &found, const QString &e) {
                                           ready << found;
                                           error = e;
                                       });
        };
        search(at(11, 28, 9, 30), at(12, 1, 12, 0));
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 10000);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        const auto found = ready.first();
        QStringList names;
        for (const Recording &r : found)
            names << r.name;
        QCOMPARE(names, (QStringList{QStringLiteral("a.mp4"), QStringLiteral("b.mp4"),
                                     QStringLiteral("/mnt/sda/c.mp4"), QStringLiteral("d.mp4")}));
        QCOMPARE(found.at(0).size, 35094503);
        QCOMPARE(found.at(0).durationSeconds(), 75);
        QCOMPARE(found.at(1).size, 1234);
        QCOMPARE(found.at(2).size, 3000000000LL);
        QCOMPARE(found.at(2).durationSeconds(), 30);
        QCOMPARE(found.at(3).size, 0);

        // The days, then one request for each that has something, and none of
        // them past the times that were asked for.
        QCOMPARE(m_camera.searches.size(), 4);
        QCOMPARE(m_camera.searches.at(0).value(QStringLiteral("onlyStatus")).toInt(), 1);
        const auto hour = [this](int i, const char *which) {
            return m_camera.searches.at(i).value(QLatin1String(which)).toObject()
                .value(QStringLiteral("hour")).toInt();
        };
        QCOMPARE(hour(1, "StartTime"), 9);
        QCOMPARE(hour(1, "EndTime"), 23);
        QCOMPARE(hour(3, "StartTime"), 0);
        QCOMPARE(hour(3, "EndTime"), 12);

        // The first day is asked about whether it is marked or not: something
        // begun the evening before may run into it.
        m_camera.searches.clear();
        search(at(11, 29, 0, 0), at(12, 1, 23, 59, 59));
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 10000);
        QCOMPARE(m_camera.searches.size(), 4);

        // The camera fails on the way: what it gave until then, and the error.
        m_camera.broken = QDate(2026, 11, 30);
        search(at(11, 28, 0, 0), at(12, 1, 23, 59, 59));
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 10000);
        QVERIFY(!error.isEmpty());
        QCOMPARE(ready.first().size(), 2);
        m_camera.broken = {};

        // One day is one request.
        m_camera.searches.clear();
        search(at(12, 2, 0, 0), at(12, 2, 23, 59, 59));
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 10000);
        QCOMPARE(ready.first().size(), 1);
        QCOMPARE(m_camera.searches.size(), 1);

        // Nothing anywhere: said once, and not an error.
        m_camera.card.clear();
        search(at(11, 1, 0, 0), at(12, 2, 23, 59, 59));
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 10000);
        QVERIFY(ready.first().isEmpty());

        // No card.
        m_camera.refuse[QStringLiteral("Search")] = -17;
        search(at(11, 1, 0, 0), at(12, 2, 23, 59, 59));
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 10000);
        QCOMPARE(m_client->lastErrorCode(), -17);
        QVERIFY(!error.isEmpty() && ready.first().isEmpty());
    }

    /// A player gets `Playback` where the camera has it, and is told where it
    /// has not, with the name's slashes as they are; a refusal is told
    /// without the address, which holds the session's token.
    void findsWhereARecordingPlays()
    {
        connectTo(config());
        Recording recording;
        recording.name = QStringLiteral("/mnt/sda/Mp4Record/2026-12-01/a b.mp4");
        QList<QUrl> found;
        QStringList failed;
        const auto ask = [&](int status) {
            m_camera.playback = status;
            found.clear();
            failed.clear();
            m_client->findPlaybackUrl(recording, [&](const QUrl &url, const QString &error) {
                if (error.isEmpty())
                    found << url;
                else
                    failed << error;
            });
            return QTest::qWaitFor([&] { return found.size() + failed.size() == 1; }, 10000);
        };
        const auto address = [&found] { return found.first().toEncoded(); };

        QVERIFY(ask(200));
        QCOMPARE(found.size(), 1);
        QVERIFY(address().contains("cmd=Playback"));
        QVERIFY(address().contains("source=/mnt/sda/Mp4Record/2026-12-01/a%20b.mp4&"));
        QVERIFY(address().contains("token=token"));

        QVERIFY(ask(404));
        QCOMPARE(found.size(), 1);
        QVERIFY(address().isEmpty());   // only to be downloaded

        // The session has run out: another one, without a word.
        m_camera.token = QStringLiteral("newer");
        const int logins = m_camera.logins;
        QVERIFY(ask(200));
        QCOMPARE(found.size(), 1);
        QCOMPARE(m_camera.logins, logins + 1);
        QVERIFY(address().contains(("token=" + m_camera.token).toLatin1()));

        // A refusal dressed as an answer.
        m_camera.refusal = -17;
        QVERIFY(ask(200));
        QCOMPARE(failed.size(), 1);
        QCOMPARE(failed.first(), ReolinkClient::describeError(-17));
        m_camera.refusal = 0;

        QVERIFY(ask(503));
        QCOMPARE(failed.size(), 1);
        const QString said = failed.first();
        QVERIFY2(said.contains(QLatin1String("503")) && !said.contains(QLatin1String("token")),
                 qPrintable(said));
    }

    void errorsAreExplained()
    {
        for (int code : {-5, -6, -7, -9, -17, -31})
            QVERIFY(!ReolinkClient::describeError(code).contains(QStringLiteral("error %1").arg(code)));
        QVERIFY(ReolinkClient::describeError(-12345).contains(QLatin1String("-12345")));
    }
};

QTEST_GUILESS_MAIN(TestReolinkClient)
#include "tst_reolinkclient.moc"
