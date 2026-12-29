// The Baichuan login and message exchange, against a camera on loopback.

#include <QDataStream>
#include <QElapsedTimer>
#include <QTest>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

#include "TestTime.h"
#include "Baichuan.h"
#include "FakeCamera.h"

using leolink::BaichuanClient;

namespace {

const QString kUser = QStringLiteral("admin");
const QString kPassword = QStringLiteral("not-a-real-password");

const QString kDeviceInfo = QStringLiteral(
    "<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<body>\n<DeviceInfo version=\"1.1\">\n"
    "<type>E1 Pro</type>\n<diskNum>1</diskNum>\n</DeviceInfo>\n</body>\n");

const QString kExtension = QStringLiteral(
    "<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<Extension version=\"1.1\">\n"
    "<channelId>0</channelId>\n</Extension>\n");

QString document(const QString &element)
{
    return QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<body>\n<%1 version=\"1.1\">\n"
                          "<enable>1</enable>\n</%1>\n</body>\n").arg(element);
}

/// One picture as a camera sends it: a 24-byte header with `claimed` as its
/// size, then `actual` bytes of H.264 — a start code, a NAL header, filler
/// holding no start code and no block magic — padded to eight.
QByteArray frameBlock(bool key, int claimed, int actual, quint32 timeUs,
                      int headerLen = 0, const QByteArray &codec = "H264")
{
    const auto u32 = [](QByteArray &b, quint32 v) {
        for (int i = 0; i < 4; ++i)
            b.append(char((v >> (8 * i)) & 0xff));
    };
    QByteArray b(key ? "00dc" : "01dc", 4);
    b += codec;
    u32(b, quint32(claimed));
    u32(b, 0);
    u32(b, timeUs);
    u32(b, 0);
    // The header's length is the camera's business: 24 or 32 bytes on an
    // RLC-410W, 120 to 152 on an E1 Pro, which carries metadata in it.
    const int length = headerLen > 0 ? headerLen : (key ? 32 : 24);
    b.append(QByteArray(length - b.size(), '\0'));
    QByteArray nal("\x00\x00\x00\x01", 4);
    if (codec == "H265")
        nal.append(key ? '\x26' : '\x02');
    else
        nal.append(key ? '\x65' : '\x41');
    nal.append(QByteArray(actual - nal.size(), '\xcc'));
    b += nal;
    b.append(QByteArray((8 - b.size() % 8) % 8, '\0'));
    return b;
}

/// Feeds `data` in pieces the size a network read hands over.
void feedInPieces(leolink::BcMediaParser &parser, const QByteArray &data)
{
    for (int at = 0; at < data.size(); at += 1400)
        parser.feed(data.mid(at, 1400));
}

} // namespace

class TestBaichuanClient : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // The waits these tests run out are seconds long: a tenth of each.
        leolink::TestTime::setScale(0.1);
    }

    void init()
    {
        BaichuanClient::forgetAesCameras();
        m_camera = std::make_unique<FakeCamera>(kUser, kPassword);
        m_camera->setDocument(80, kDeviceInfo);
    }

    void cleanup() { m_camera.reset(); }

    /// An E1 Pro on 3.1.0.3149 never answers a login that asks for XOR, so
    /// the first message has to ask for AES. Asking for XOR left every one of
    /// them timing out at login.
    void asksForAesFirst()
    {
        m_camera->answerXorRequest = false;
        m_camera->begin();
        BaichuanClient client(QStringLiteral("127.0.0.1"), kUser, kPassword, m_camera->port());
        QVERIFY2(client.login(), qPrintable(client.lastError()));
        QCOMPARE(m_camera->askedFor(), quint16(0xDC12));
        QVERIFY(client.usesAes());
    }

    /// Granted AES or not, the credentials go under XOR: the firmware refuses
    /// them with 400 if they arrive encrypted.
    void credentialsTravelUnderXor()
    {
        m_camera->begin();
        BaichuanClient client(QStringLiteral("127.0.0.1"), kUser, kPassword, m_camera->port());
        QVERIFY2(client.login(), qPrintable(client.lastError()));
        QVERIFY(m_camera->loginWasXor());
    }

    void deviceInfoArrivesUnderAes()
    {
        m_camera->begin();
        BaichuanClient client(QStringLiteral("127.0.0.1"), kUser, kPassword, m_camera->port());
        QVERIFY(client.login());
        QCOMPARE(client.field(QStringLiteral("type")), QStringLiteral("E1 Pro"));
        QCOMPARE(client.field(QStringLiteral("diskNum")), QStringLiteral("1"));
    }

    /// A camera that knows only XOR and ignores a request for AES is asked
    /// again, for XOR, on a new connection: leolink asked for XOR until the
    /// E1 Pro, and such a camera must not stop working because of it.
    void asksForXorWhenAesGoesUnanswered()
    {
        m_camera->answerAesRequest = false;
        m_camera->grantAes = false;
        m_camera->begin();
        BaichuanClient client(QStringLiteral("127.0.0.1"), kUser, kPassword, m_camera->port());
        QVERIFY2(client.login(), qPrintable(client.lastError()));
        QCOMPARE(m_camera->askedFor(), quint16(0xDC01));
        QVERIFY(!client.usesAes());
    }

    void cutOffReplyIsAnError()
    {
        m_camera->truncateNonce = true;
        m_camera->begin();
        BaichuanClient client(QStringLiteral("127.0.0.1"), kUser, kPassword, m_camera->port());
        QVERIFY(!client.login());
        QVERIFY2(client.lastError().contains(QLatin1String("truncated body")),
                 qPrintable(client.lastError()));
    }

    /// The camera hangs up instead of answering: that is what happens when a
    /// firmware upload is cut off. Said as "timed out waiting for a reply",
    /// after a quarter of a second, it sent people looking for a slow camera.
    void aHangUpIsNotATimeout()
    {
        const int server = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in at{};
        at.sin_family = AF_INET;
        at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        QVERIFY(::bind(server, reinterpret_cast<sockaddr *>(&at), sizeof at) == 0);
        socklen_t size = sizeof at;
        ::getsockname(server, reinterpret_cast<sockaddr *>(&at), &size);
        QVERIFY(::listen(server, 1) == 0);
        std::thread camera([server] {
            const int c = ::accept(server, nullptr, nullptr);
            char buffer[256];
            (void)::recv(c, buffer, sizeof buffer, 0);   // the first request, and then nothing
            ::close(c);
        });
        BaichuanClient client(QStringLiteral("127.0.0.1"), kUser, kPassword, ntohs(at.sin_port));
        QVERIFY(!client.login());
        camera.join();
        ::close(server);
        // The first answer is what this is about; leolink then asks once more
        // for the older encryption, and nobody is there to answer that.
        QVERIFY2(client.lastError().startsWith(QLatin1String("the camera closed the connection")),
                 qPrintable(client.lastError()));
    }

    /// An older camera may grant XOR when asked for AES; the session follows.
    void followsAnXorGrant()
    {
        m_camera->grantAes = false;
        m_camera->setDocument(37, document(QStringLiteral("HttpPort")));
        m_camera->begin();
        BaichuanClient client(QStringLiteral("127.0.0.1"), kUser, kPassword, m_camera->port());
        QVERIFY(client.login());
        QVERIFY(!client.usesAes());
        int status = 0;
        QCOMPARE(client.request(37, QString(), kExtension, &status), document(QStringLiteral("HttpPort")));
        QCOMPARE(status, 200);
    }

    void wrongPasswordIsRefused()
    {
        m_camera->begin();
        BaichuanClient client(QStringLiteral("127.0.0.1"), kUser, QStringLiteral("wrong"),
                              m_camera->port());
        QVERIFY(!client.login());
        QVERIFY2(client.lastError().contains(QLatin1String("401")), qPrintable(client.lastError()));
    }

    void nobodyListening()
    {
        m_camera->begin();
        const quint16 port = m_camera->port();
        m_camera.reset();
        BaichuanClient client(QStringLiteral("127.0.0.1"), kUser, kPassword, port);
        QVERIFY(!client.login());
        QVERIFY(client.lastError().contains(QLatin1String("cannot connect")));
    }

    /// Extension and body are encrypted each from the start of the keystream,
    /// and the header's payload offset says where one ends. Encrypted as one
    /// run, the camera reads the body as noise.
    void extensionAndBodyAreSealedApart()
    {
        m_camera->begin();
        BaichuanClient client(QStringLiteral("127.0.0.1"), kUser, kPassword, m_camera->port());
        QVERIFY(client.login());
        const QString body = document(QStringLiteral("Compression"));
        int status = 0;
        client.request(57, body, kExtension, &status);
        QCOMPARE(status, 200);
        const QList<FakeCamera::Request> sent = m_camera->requests();
        QCOMPARE(sent.size(), 1);
        QCOMPARE(sent.first().msg, 57u);
        QCOMPARE(sent.first().extension, kExtension);
        QCOMPARE(sent.first().body, body);
        // The camera keeps what it was sent.
        QCOMPARE(m_camera->document(56), body);
    }

    /// Cameras send alarms on the same connection whenever they like. A reply
    /// is the one with this request's message number and handle.
    void stepsOverUnrelatedMessages()
    {
        m_camera->chatter = true;
        m_camera->setDocument(26, document(QStringLiteral("VideoInput")));
        m_camera->setDocument(44, document(QStringLiteral("OsdDatetime")));
        m_camera->begin();
        BaichuanClient client(QStringLiteral("127.0.0.1"), kUser, kPassword, m_camera->port());
        QVERIFY(client.login());
        QCOMPARE(client.request(26, QString(), kExtension), document(QStringLiteral("VideoInput")));
        QCOMPARE(client.request(44, QString(), kExtension), document(QStringLiteral("OsdDatetime")));
    }

    void reportsTheCamerasStatus()
    {
        m_camera->statusFor.insert(52, 400);
        m_camera->begin();
        BaichuanClient client(QStringLiteral("127.0.0.1"), kUser, kPassword, m_camera->port());
        QVERIFY(client.login());
        int status = 0;
        QVERIFY(client.request(52, QString(), kExtension, &status).isEmpty());
        QCOMPARE(status, 400);
        QVERIFY(client.lastError().contains(QLatin1String("400")));
    }

    /// -1, not a camera's code, when the connection goes mid-request.
    void lostConnectionIsNotAStatus()
    {
        m_camera->dropOn = 56;
        m_camera->begin();
        BaichuanClient client(QStringLiteral("127.0.0.1"), kUser, kPassword, m_camera->port());
        QVERIFY(client.login());
        int status = 0;
        QVERIFY(client.request(56, QString(), kExtension, &status).isEmpty());
        QCOMPARE(status, -1);
    }

    /// The layouts a camera's blocks come in: the header the parser assumes,
    /// and one longer than it, as an E1 Pro sends.
    static void layouts()
    {
        QTest::addColumn<int>("keyHeader");
        QTest::addColumn<int>("header");
        QTest::addColumn<QByteArray>("codec");
        QTest::addColumn<int>("claimed");
        QTest::newRow("RLC-410W, H.264, 3 MB") << 32 << 24 << QByteArray("H264") << 3000000;
        QTest::newRow("E1 Pro, H.264, 3 MB") << 152 << 120 << QByteArray("H264") << 3000000;
        QTest::newRow("E1 Pro, H.265, 3 MB") << 152 << 144 << QByteArray("H265") << 3000000;
        QTest::newRow("E1 Pro, H.264, 200 kB") << 152 << 120 << QByteArray("H264") << 200000;
    }

    /// A picture whose size field is wrong — damaged, or read from the wrong
    /// place after a resync — and far larger than anything the stream has
    /// sent. It was believed up to 4 MiB: the picture stopped until that much
    /// more had arrived, a minute or more on a sub stream, and the decoder was
    /// then handed all of it as one frame.
    void lyingFrameSizeIsGivenUp_data() { layouts(); }
    void lyingFrameSizeIsGivenUp()
    {
        QFETCH(int, keyHeader);
        QFETCH(int, header);
        QFETCH(QByteArray, codec);
        QFETCH(int, claimed);
        leolink::BcMediaParser parser;
        int frames = 0;
        QStringList unknown;
        parser.onVideo = [&](const QByteArray &, bool, qint64) { ++frames; };
        parser.onUnknown = [&](const QString &what) { unknown << what; };

        quint32 t = 0;
        const auto next = [&](bool key, int claim) {
            t += 40000;
            return frameBlock(key, claim, 2000, t, key ? keyHeader : header, codec);
        };
        QByteArray before, after;
        for (int i = 0; i < 20; ++i)
            before += next(i == 0, 2000);
        feedInPieces(parser, before);
        // The last may wait for the start of the next block, as it does on an
        // E1 Pro's longer headers.
        QVERIFY2(frames >= 19, qPrintable(QString::number(frames)));

        after += next(false, claimed);
        for (int i = 0; i < 20; ++i)
            after += next(i == 0, 2000);
        // A few kilobytes past the twenty, nowhere near what was claimed.
        after += next(false, 2000) + next(false, 2000);
        feedInPieces(parser, after);

        // The twenty after it arrive, with the bad one given up and reported.
        QVERIFY2(frames >= 40, qPrintable(QString::number(frames)));
        QCOMPARE(unknown.size(), 1);
        QVERIFY2(unknown.first().contains(QString::number(claimed)), qPrintable(unknown.first()));
    }

    /// An E1 Pro's headers are never the length the parser assumes, so
    /// every frame was judged by where the next block began — and held until
    /// that block arrived, one frame interval late, all the time. Once the
    /// measured header has been confirmed for a few frames in a row, a frame
    /// goes as soon as its own bytes are in.
    void e1ProFramesAreNotHeldForTheNext()
    {
        leolink::BcMediaParser parser;
        int frames = 0;
        QList<int> lengths;
        parser.onVideo = [&](const QByteArray &nal, bool, qint64) {
            ++frames;
            lengths << int(nal.size());
        };
        quint32 t = 0;
        QList<int> behind;
        for (int i = 0; i < 20; ++i) {
            t += 40000;
            parser.feed(frameBlock(i == 0, 2000, 2000, t, i == 0 ? 152 : 120));
            behind << (i + 1) - frames;
        }
        // Each one whole, not merely counted: the right bytes, header off.
        QCOMPARE(lengths.count(2000), lengths.size());
        // A frame or so behind while the measurement earns trust, then none.
        QVERIFY2(behind.mid(5).count(0) == behind.size() - 5,
                 qPrintable(QStringLiteral("behind after each block: %1")
                                .arg([&] {
                                    QStringList out;
                                    for (int b : behind)
                                        out << QString::number(b);
                                    return out.join(QLatin1Char(' '));
                                }())));
    }

    /// The header says how long it is: 24 bytes and so many more. Something in
    /// it that looks like the start of a picture then misleads nobody, and
    /// nothing is held back from the first one on. Seen in one picture of a
    /// few hundred from an E1 Pro: garbage in front, the end missing.
    void theHeaderSaysHowLongItIs()
    {
        leolink::BcMediaParser parser;
        QList<QByteArray> pictures;
        parser.onVideo = [&](const QByteArray &nal, bool, qint64) { pictures << nal; };
        quint32 t = 0;
        for (int i = 0; i < 12; ++i) {
            const int header = i == 0 ? 152 : i % 2 ? 120 : 144;
            QByteArray block = frameBlock(i == 0, 2000, 2000, t += 40000, header);
            block[12] = char(header - 24);
            block.replace(header - 9, 5, i == 0 ? QByteArray("\x00\x00\x00\x01\x67", 5)
                                                : QByteArray("\x00\x00\x00\x01\x41", 5));
            const QByteArray whole = block.mid(header, 2000);
            // In two parts, the first ending inside the header.
            parser.feed(block.left(header - 2));
            parser.feed(block.mid(header - 2));
            QCOMPARE(pictures.size(), i + 1);
            QCOMPARE(pictures.last(), whole);
        }
    }

    /// Trust in the measured header is not for ever. A frame whose header
    /// holds something that looks like the start of the picture is cut in
    /// the wrong place; what follows it is then no block, and from there each
    /// frame is judged by the next again until the measuring has earned
    /// trust back. The frames after it still come out whole.
    void misplacedTrustIsWithdrawn()
    {
        leolink::BcMediaParser parser;
        int frames = 0;
        QList<int> lengths;
        parser.onVideo = [&](const QByteArray &nal, bool, qint64) {
            ++frames;
            lengths << int(nal.size());
        };
        quint32 t = 0;
        int fed = 0;
        for (int i = 0; i < 10; ++i, ++fed)
            parser.feed(frameBlock(i == 0, 2000, 2000, t += 40000, i == 0 ? 152 : 120));
        QCOMPARE(frames, fed);   // trusted by now: nothing held

        // A start code and a slice header planted in the header's metadata,
        // forty bytes in: measured there, the frame is cut too early.
        QByteArray bad = frameBlock(false, 2000, 2000, t += 40000, 120);
        bad.replace(40, 5, QByteArray("\x00\x00\x00\x01\x41", 5));
        parser.feed(bad);
        ++fed;

        QList<int> behind;
        const int before = lengths.size();
        for (int i = 0; i < 10; ++i, ++fed) {
            parser.feed(frameBlock(false, 2000, 2000, t += 40000, 120));
            behind << fed + 1 - frames;
        }
        // Held again for a while — judged by the next block — then caught up.
        QVERIFY2(behind.contains(1) && behind.last() == 0,
                 qPrintable(QStringLiteral("behind: %1").arg([&] {
                     QStringList out;
                     for (int b : behind)
                         out << QString::number(b);
                     return out.join(QLatin1Char(' '));
                 }())));
        // And every frame after the bad one whole.
        QCOMPARE(lengths.mid(before + 1).count(2000), lengths.mid(before + 1).size());
    }

    /// The parser's own header constant is still right where it is right:
    /// frames are not held on a camera whose headers it assumes correctly.
    void assumedHeadersAreNotHeld()
    {
        leolink::BcMediaParser parser;
        int frames = 0;
        parser.onVideo = [&](const QByteArray &, bool, qint64) { ++frames; };
        quint32 t = 0;
        for (int i = 0; i < 10; ++i) {
            t += 40000;
            parser.feed(frameBlock(i == 0, 2000, 2000, t));
            QCOMPARE(frames, i + 1);
        }
    }

    /// A camera that switches encoders mid-stream — a profile change from
    /// H.264 to H.265 — says so in every frame's header. The parser took the
    /// codec from the first frame only, so the relay kept announcing the old
    /// one and never changed the programme map.
    void codecChangeIsFollowed()
    {
        leolink::BcMediaParser parser;
        quint32 t = 0;
        parser.feed(frameBlock(true, 2000, 2000, t += 40000));
        parser.feed(frameBlock(false, 2000, 2000, t += 40000));
        QCOMPARE(parser.videoCodec(), QStringLiteral("H264"));
        parser.feed(frameBlock(true, 2000, 2000, t += 40000, 0, "H265"));
        parser.feed(frameBlock(false, 2000, 2000, t += 40000, 0, "H265"));
        QCOMPARE(parser.videoCodec(), QStringLiteral("H265"));
    }

    /// A large frame that is real — a key frame after a scene change, many
    /// times the size of the ones before — is still waited for and delivered
    /// whole: being large is not by itself a reason to give one up.
    void largeRealFrameIsKept_data() { layouts(); }
    void largeRealFrameIsKept()
    {
        QFETCH(int, keyHeader);
        QFETCH(int, header);
        QFETCH(QByteArray, codec);
        leolink::BcMediaParser parser;
        QList<int> sizes;
        int unknown = 0;
        parser.onVideo = [&](const QByteArray &nal, bool, qint64) { sizes << int(nal.size()); };
        parser.onUnknown = [&](const QString &) { ++unknown; };

        quint32 t = 0;
        QByteArray all;
        for (int i = 0; i < 20; ++i)
            all += frameBlock(i == 0, 2000, 2000, t += 40000, i == 0 ? keyHeader : header, codec);
        t += 40000;
        all += frameBlock(true, 900000, 900000, t, keyHeader, codec);
        all += frameBlock(false, 2000, 2000, t + 40000, header, codec);
        all += frameBlock(false, 2000, 2000, t + 80000, header, codec);
        feedInPieces(parser, all);

        QVERIFY2(sizes.size() >= 22, qPrintable(QString::number(sizes.size())));
        QCOMPARE(sizes.at(20), 900000);
        QCOMPARE(unknown, 0);
    }

    /// A message that stops part-way, or a header that is not one, leaves
    /// the connection out of step: the next read starts inside it. The alarm
    /// session read on regardless, getting nothing but garbage, until 75 s of
    /// silence had it reconnect. Such a connection is now closed at once, so
    /// whoever holds it sees it lost and connects afresh.
    void brokenMessageClosesTheConnection_data()
    {
        QTest::addColumn<QByteArray>("raw");
        QTest::addColumn<QString>("error");
        // A whole 20-byte header, of the class that has no offset field,
        // promising 200 bytes of alarm; then 50 of them.
        QByteArray cut;
        QDataStream out(&cut, QIODevice::WriteOnly);
        out.setByteOrder(QDataStream::LittleEndian);
        out << quint32(0x0abcdef0) << quint32(33) << quint32(200)
            << quint8(0) << quint8(0) << quint16(0) << quint16(200) << quint16(0x6614);
        cut.append(QByteArray(50, 'x'));
        QTest::newRow("cut off") << cut << QStringLiteral("truncated body");
        QTest::newRow("not a message") << QByteArray(24, 'x')
                                       << QStringLiteral("not a Baichuan frame");
    }

    void brokenMessageClosesTheConnection()
    {
        QFETCH(QByteArray, raw);
        QFETCH(QString, error);
        m_camera->rawAfterSubscribe = raw;
        // Longer than the client waits for the rest of a message, so it is
        // the client that notices, not the camera hanging up on it.
        m_camera->idleMs = 30000;
        m_camera->begin();
        BaichuanClient client(QStringLiteral("127.0.0.1"), kUser, kPassword, m_camera->port());
        QVERIFY(client.login());
        QVERIFY(client.subscribeAlarms());

        leolink::BcHeader header;
        QString text;
        QElapsedTimer waited;
        waited.start();
        // The subscription's own reply first, then the broken one.
        while (client.lastError().isEmpty() && waited.elapsed() < 15000) {
            client.pollText(header, text);
            QTest::qWait(20);
        }
        QVERIFY2(client.lastError().contains(error), qPrintable(client.lastError()));
        QVERIFY(!client.isConnected());
    }

    /// A camera that has logged in with AES is not let down to the XOR login
    /// afterwards: not when it ignores the request for AES, and not when it
    /// grants XOR instead. Either is what something in the middle would
    /// arrange to read the session. Before, both were taken in their stride.
    void aesCameraIsNotDowngraded()
    {
        m_camera->begin();
        {
            BaichuanClient first(QStringLiteral("127.0.0.1"), kUser, kPassword, m_camera->port());
            QVERIFY(first.login());
            QVERIFY(first.usesAes());
        }

        m_camera->grantAes = false;               // grants XOR when asked for AES
        BaichuanClient granted(QStringLiteral("127.0.0.1"), kUser, kPassword, m_camera->port());
        QVERIFY(!granted.login());
        QVERIFY2(granted.lastError().contains(QLatin1String("refused")),
                 qPrintable(granted.lastError()));

        m_camera->grantAes = true;
        m_camera->answerAesRequest = false;       // ignores a request for AES
        const int before = m_camera->connections();
        BaichuanClient ignored(QStringLiteral("127.0.0.1"), kUser, kPassword, m_camera->port());
        QVERIFY(!ignored.login());
        QVERIFY2(ignored.lastError().contains(QLatin1String("not asking for the XOR")),
                 qPrintable(ignored.lastError()));
        // The fake camera counts a connection when its own thread gets to it.
        QTRY_COMPARE(m_camera->connections(), before + 1);
        QTest::qWait(200);
        QCOMPARE(m_camera->connections(), before + 1);   // no second, XOR, attempt
    }

    /// A camera never seen with AES still gets the XOR login it asks for.
    void xorCameraStillLogsIn()
    {
        m_camera->grantAes = false;
        m_camera->begin();
        BaichuanClient client(QStringLiteral("127.0.0.1"), kUser, kPassword, m_camera->port());
        QVERIFY2(client.login(), qPrintable(client.lastError()));
        QVERIFY(!client.usesAes());
    }

    /// Inside an AES session, a body in XOR is not the camera's: six cameras
    /// checked send every body after the login in AES. It is not taken.
    void xorBodyInsideAnAesSessionIsIgnored()
    {
        m_camera->alarmsOnSubscribe = {QStringLiteral(
            "<?xml version=\"1.0\" ?>\n<body>\n<AlarmEventList><alarm>from-the-camera</alarm>"
            "</AlarmEventList>\n</body>\n")};
        const QByteArray planted = BaichuanClient::xorCrypt(
            "<?xml version=\"1.0\" ?>\n<body>\n<AlarmEventList><alarm>planted</alarm>"
            "</AlarmEventList>\n</body>\n",
            0);
        QByteArray raw;
        QDataStream out(&raw, QIODevice::WriteOnly);
        out.setByteOrder(QDataStream::LittleEndian);
        out << quint32(0x0abcdef0) << quint32(33) << quint32(planted.size())
            << quint8(0) << quint8(0) << quint16(0) << quint16(200) << quint16(0x0000)
            << quint32(0);
        raw += planted;
        m_camera->rawAfterSubscribe = raw;
        m_camera->begin();

        BaichuanClient client(QStringLiteral("127.0.0.1"), kUser, kPassword, m_camera->port());
        QVERIFY(client.login());
        QVERIFY(client.usesAes());
        QVERIFY(client.subscribeAlarms());
        QStringList texts;
        leolink::BcHeader header;
        QString text;
        QElapsedTimer waited;
        waited.start();
        while (waited.elapsed() < 1500) {
            if (client.pollText(header, text) && header.msgType == 33)
                texts << text;
            QTest::qWait(20);
        }
        QVERIFY2(texts.join(QString()).contains(QLatin1String("from-the-camera")),
                 qPrintable(texts.join(QLatin1Char('|'))));
        QVERIFY2(!texts.join(QString()).contains(QLatin1String("planted")),
                 "an XOR body was taken inside an AES session");
    }

private:
    std::unique_ptr<FakeCamera> m_camera;
};

QTEST_GUILESS_MAIN(TestBaichuanClient)
#include "tst_baichuanclient.moc"
