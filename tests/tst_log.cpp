// The log, and the report made from it, which people are asked to send in:
// nothing in either may let somebody into their cameras.

#include <QStandardPaths>
#include <QTest>

#include "Config.h"
#include "Log.h"

using leolink::CameraConfig;
using leolink::Log;

class TestLog : public QObject {
    Q_OBJECT

private:
    QString last() const { return Log::instance().recent().value(Log::instance().recent().size() - 1); }

    QString logged(const QString &text)
    {
        LEO_INFO(App, QStringLiteral("test"), text);
        return last();
    }

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        Log::start();
    }

    void cleanupTestCase() { Log::stop(); }

    void storedPasswordIsHidden()
    {
        Log::addSecret(QStringLiteral("correct horse"));
        const QString line = logged(QStringLiteral("trying correct horse on 192.0.2.10"));
        QVERIFY2(!line.contains(QLatin1String("correct horse")), qPrintable(line));
        QVERIFY(line.contains(QStringLiteral("«hidden»")));
    }

    /// Shorter would hide ordinary words: "admin", "on", "the".
    void tooShortToBeASecret()
    {
        Log::addSecret(QStringLiteral("abc"));
        QVERIFY(logged(QStringLiteral("abc def")).contains(QLatin1String("abc")));
    }

    void sessionTokenIsHidden()
    {
        const QString line = logged(QStringLiteral(
            "GET http://192.0.2.10/cgi-bin/api.cgi?cmd=GetEnc&token=a1b2c3d4e5f6 done"));
        QVERIFY2(!line.contains(QLatin1String("a1b2c3d4e5f6")), qPrintable(line));
        QVERIFY(line.contains(QStringLiteral("token=«token»")));
    }

    void passwordInARequestIsHidden_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("secret");
        QTest::addRow("json") << "{\"User\":{\"userName\":\"admin\",\"password\":\"hunter22\"}}" << "hunter22";
        QTest::addRow("json, spaced") << "{\"password\" : \"hunter22\"}" << "hunter22";
        // A Wi-Fi key or a new user's password, as the debug log shows the
        // request. The unquoted rule stopped at the first space.
        QTest::addRow("json with spaces") << "{\"Wifi\":{\"ssid\":\"x\",\"password\":\"two words, a comma\"}}"
                                          << "words, a comma";
        QTest::addRow("json with a quote") << "{\"password\":\"say \\\"hi\\\" now\"}" << "now";
        QTest::addRow("query") << "login?user=admin&password=hunter22&x=1" << "hunter22";
        QTest::addRow("pwd") << "pwd=hunter22" << "hunter22";
        QTest::addRow("rtsp") << "rtsp://admin:hunter22@192.0.2.10:554/h264Preview_01_sub" << "hunter22";
        QTest::addRow("flv") << "http://192.0.2.10/flv?port=1935&user=admin&password=hunter22" << "hunter22";
    }

    void passwordInARequestIsHidden()
    {
        QFETCH(QString, text);
        QFETCH(QString, secret);
        const QString line = logged(text);
        QVERIFY2(!line.contains(secret), qPrintable(line));
    }

    void reportCarriesNoSecret()
    {
        Log::addSecret(QStringLiteral("battery staple"));
        logged(QStringLiteral("battery staple and token=zzzzzzzz"));
        const QString report = Log::report();
        QVERIFY(!report.contains(QLatin1String("battery staple")));
        QVERIFY(!report.contains(QLatin1String("zzzzzzzz")));
    }

    void addresses_data()
    {
        QTest::addColumn<QString>("host");
        QTest::addColumn<bool>("kept");
        QTest::addRow("home network") << "192.168.1.10" << true;
        QTest::addRow("10/8") << "10.1.2.3" << true;
        QTest::addRow("172.16/12") << "172.20.0.5" << true;
        QTest::addRow("loopback") << "127.0.0.1" << true;
        QTest::addRow("mdns") << "camera.local" << true;
        QTest::addRow("public") << "203.0.113.7" << false;
        QTest::addRow("dns name") << "cam.example.com" << false;
        QTest::addRow("home.arpa") << "camera.home.arpa" << true;
        QTest::addRow("ipv4 link-local") << "169.254.10.20" << true;
        QTest::addRow("ipv6 link-local") << "fe80::1" << true;
        QTest::addRow("ipv6 unique-local") << "fd12:3456:789a::10" << true;
        QTest::addRow("ipv6 loopback") << "::1" << true;
        QTest::addRow("ipv4 in ipv6, inside") << "::ffff:192.168.1.10" << true;
        QTest::addRow("ipv4 in ipv6, outside") << "::ffff:203.0.113.7" << false;
        QTest::addRow("ipv6 public") << "2001:db8::7" << false;
        QTest::addRow("bracketed") << "[2001:db8::7]" << false;
        QTest::addRow("bare name") << "camera" << false;
    }

    /// The handbook: "public addresses are removed before anything reaches
    /// the file". Every way an address gets into a line, and things that
    /// only look like one.
    void outsideAddressesNeverReachTheLog_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("gone");
        QTest::addRow("ipv4") << "Connecting to 203.0.113.9:9000" << "203.0.113.9";
        QTest::addRow("ipv4 in a url") << "Opening rtsp://admin:x@203.0.113.9:554/h264Preview_01_sub" << "203.0.113.9";
        QTest::addRow("ipv4 at the end") << "no answer from 198.51.100.4." << "198.51.100.4";
        QTest::addRow("ipv6") << "Connecting to 2001:db8::9 port 9000" << "2001:db8::9";
        QTest::addRow("ipv6 in a url") << "Opening http://[2001:db8::9]:80/flv?port=1935" << "2001:db8::9";
        QTest::addRow("ipv4 in ipv6") << "from ::ffff:203.0.113.9 now" << "203.0.113";
        QTest::addRow("name in a url") << "POST https://hooks.example.net/alarm failed" << "hooks.example.net";
        QTest::addRow("that name later, alone") << "hooks.example.net: host not found" << "hooks.example.net";
        QTest::addRow("registered name, alone") << "Could not reach cam9.example.org (timed out)" << "cam9.example.org";
        QTest::addRow("registered name, other case") << "Could not reach CAM9.Example.ORG" << "CAM9.Example.ORG";
    }

    void outsideAddressesNeverReachTheLog()
    {
        // Registered as leolink does: by asking for the camera's password.
        CameraConfig camera;
        camera.host = QStringLiteral("cam9.example.org");
        camera.password = QStringLiteral("made-up-Pw7");
        camera.secret();
        QFETCH(QString, text);
        QFETCH(QString, gone);
        const QString line = logged(text);
        QVERIFY2(!line.contains(gone, Qt::CaseInsensitive), qPrintable(line));
        QVERIFY2(line.contains(QStringLiteral("«remote host»")), qPrintable(line));
    }

    void insideAddressesAndLookalikesStay_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addRow("private ipv4") << "Connecting to 192.168.1.77:9000";
        QTest::addRow("private in a url") << "Opening rtsp://192.168.1.77:554/h264Preview_01_main";
        QTest::addRow("unique-local ipv6") << "Connecting to fd00::77 port 9000";
        QTest::addRow("home.arpa url") << "GET https://camera.home.arpa/cgi-bin/api.cgi";
        QTest::addRow("local name") << "Opening rtsp://garage.local:554/x";
        QTest::addRow("multicast") << "Probe sent to 239.255.255.250:3702";
        QTest::addRow("any") << "c=IN IP4 0.0.0.0";
        QTest::addRow("version") << "leolink 0.4.0+mybuild, Qt 6.10.1";
        QTest::addRow("firmware") << "firmware v3.0.0.2356_23062000, build 2.0.0.1"; // 2.0.0.1 is an address: see below
        QTest::addRow("time") << "at 16:08:25.963, 00:01:02";
        QTest::addRow("mac") << "MAC ec:71:db:12:34:56";
        QTest::addRow("hex") << "ab:cd sequence 1:2";
    }

    void insideAddressesAndLookalikesStay()
    {
        QFETCH(QString, text);
        const QString line = logged(text);
        if (text.contains(QLatin1String("build 2.0.0.1"))) {
            // A four-part version that is a valid public address is hidden:
            // better a version lost than an address kept.
            QVERIFY2(line.contains(QLatin1String("v3.0.0.2356_23062000")), qPrintable(line));
            return;
        }
        QVERIFY2(line.endsWith(text), qPrintable(line));
    }

    void reportCarriesNoOutsideAddress()
    {
        logged(QStringLiteral("connecting to 203.0.113.55 and [2001:db8::55]"));
        const QString report = Log::report();
        QVERIFY(!report.contains(QLatin1String("203.0.113.55")));
        QVERIFY(!report.contains(QLatin1String("2001:db8::55")));
    }

    /// A public address says where somebody lives; a private one says nothing.
    void addresses()
    {
        QFETCH(QString, host);
        QFETCH(bool, kept);
        QCOMPARE(Log::maskHost(host) == host, kept);
    }
};

QTEST_GUILESS_MAIN(TestLog)
#include "tst_log.moc"
