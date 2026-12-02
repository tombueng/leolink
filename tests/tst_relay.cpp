// The Baichuan stream re-served on the loopback interface, to more than one
// reader at once, against FakeCamera.

#include <QElapsedTimer>
#include <QFile>
#include <QPointer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>

#include "Baichuan.h"
#include "BaichuanStream.h"
#include "Config.h"
#include "FakeCamera.h"

using leolink::BaichuanClient;
using leolink::BaichuanStream;
using leolink::CameraConfig;

namespace {

const QString kUser = QStringLiteral("admin");
const QString kPassword = QStringLiteral("not a real password");

/// A reader of the loopback port, holding on to everything it is sent.
struct Reader {
    QTcpSocket socket;
    QByteArray received;

    void open(const QString &url)
    {
        const QUrl u(url);
        socket.connectToHost(u.host(), quint16(u.port()));
    }
    /// Takes whatever has arrived, for up to `ms`.
    void take(int ms)
    {
        if (socket.waitForReadyRead(ms))
            received += socket.readAll();
    }
    /// Whole transport stream packets, every one on its sync byte.
    bool isTransportStream() const
    {
        if (received.size() < 188)
            return false;
        for (qsizetype at = 0; at + 188 <= received.size(); at += 188) {
            if (received.at(at) != '\x47')
                return false;
        }
        return true;
    }
};

/// One picture as a reader received it: its presentation time in 90 kHz
/// ticks, and whether it opens with the random-access flag a key frame
/// carries.
struct Picture {
    qint64 pts;
    bool key;
};

QList<Picture> picturesIn(const QByteArray &ts)
{
    QList<Picture> out;
    for (qsizetype at = 0; at + 188 <= ts.size(); at += 188) {
        const QByteArray p = ts.mid(at, 188);
        const int pid = ((quint8(p.at(1)) & 0x1f) << 8) | quint8(p.at(2));
        if (pid != 0x0100 || !(quint8(p.at(1)) & 0x40))
            continue;                                   // video, a PES start
        int start = 4;
        bool key = false;
        if (quint8(p.at(3)) & 0x20) {
            const int length = quint8(p.at(4));
            key = length > 0 && (quint8(p.at(5)) & 0x40);
            start += 1 + length;
        }
        const QByteArray pes = p.mid(start);
        if (pes.size() < 14 || !pes.startsWith(QByteArray("\x00\x00\x01", 3)))
            continue;
        const auto b = [&pes](int i) { return qint64(quint8(pes.at(i))); };
        const qint64 pts = ((b(9) >> 1) & 0x07) << 30 | b(10) << 22 |
                           (b(11) >> 1) << 15 | b(12) << 7 | (b(13) >> 1);
        out.append({pts, key});
    }
    return out;
}

} // namespace

class TestRelay : public QObject {
    Q_OBJECT

private:
    std::unique_ptr<FakeCamera> m_camera;

    CameraConfig camera()
    {
        CameraConfig c;
        c.id = QStringLiteral("cam");
        c.name = QStringLiteral("Office");
        c.host = QStringLiteral("127.0.0.1");
        c.user = kUser;
        c.password = kPassword;
        c.baichuanPort = m_camera->port();
        c.transport = QStringLiteral("baichuan");
        c.caps.known = true;
        c.caps.baichuan = true;
        return c;
    }

    /// Reads from both for `ms` in all.
    static void takeBoth(Reader &a, Reader &b, int ms)
    {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < ms) {
            a.take(20);
            b.take(20);
        }
    }

private slots:
    void init()
    {
        // Each case's fake is a new camera, whatever port it was given.
        BaichuanClient::forgetAesCameras();
        m_camera = std::make_unique<FakeCamera>(kUser, kPassword);
        m_camera->begin();
    }

    void cleanup()
    {
        BaichuanStream::shutdownAll();
        BaichuanStream::setLoginBackOff(5000, 300000, 30000);
        m_camera.reset();
    }

    /// Shut down while the camera has not answered the login, which leaves the
    /// thread in a socket read for 10 s. Shutting down waited 3 s and then
    /// ended the thread outright, wherever it was — holding the log's lock, or
    /// the allocator's. It stops at once now, on its own, and asks the camera
    /// nothing more: an AES login cut short is not one to try again as XOR.
    void stopsWhileLoggingIn()
    {
        m_camera->answerAesRequest = false;
        m_camera->answerXorRequest = false;
        for (int round = 1; round <= 2; ++round) {
            const int before = m_camera->connections();
            BaichuanStream *stream = BaichuanStream::shared(camera());
            QTRY_COMPARE_WITH_TIMEOUT(m_camera->connections(), before + 1, 5000);
            QElapsedTimer stopping;
            stopping.start();
            BaichuanStream::shutdownAll();
            QVERIFY2(stopping.elapsed() < 1000,
                     qPrintable(QStringLiteral("round %1 took %2 ms")
                                    .arg(round).arg(stopping.elapsed())));
            QVERIFY(!stream->isRunning());
            QTest::qWait(300);
            QCOMPARE(m_camera->connections(), before + 1);
        }
    }

    /// A wrong password, and every reader of the camera — tile, recording,
    /// motion and sound detection — asking for the stream again as soon as one
    /// ends, every few seconds each. Each new stream logged in: a dozen failed
    /// logins a minute, for ever. The pause after a failure is the camera's
    /// now, whoever asks, and doubles; a corrected password goes in at once.
    void failedLoginsBackOff()
    {
        BaichuanStream::setLoginBackOff(200, 1600, 1600);
        CameraConfig wrong = camera();
        wrong.password = QStringLiteral("wrong");

        // A second stream of the same camera — the main one a recording
        // takes, beside the sub one the tile shows. The camera's login limit
        // is one for both; the pause is too, not one per stream.
        CameraConfig main = wrong;
        main.stream = QStringLiteral("main");

        QElapsedTimer asking;
        asking.start();
        while (asking.elapsed() < 3000) {
            BaichuanStream::shared(wrong);
            BaichuanStream::shared(main);
            QTest::qWait(20);
        }
        // 0, 0.2, 0.6, 1.4 and 3.0 s: five at most, where there were dozens.
        QVERIFY2(m_camera->connections() <= 6,
                 qPrintable(QStringLiteral("%1 connections").arg(m_camera->connections())));
        QVERIFY(m_camera->connections() >= 2);

        // The right password is not held back by the wrong one's failures.
        QElapsedTimer corrected;
        corrected.start();
        BaichuanStream *stream = BaichuanStream::shared(camera());
        // The stream can be deleted once it ends, so it is read through a
        // guard rather than a raw pointer that may dangle mid-wait.
        QPointer<BaichuanStream> guard(stream);
        QTRY_VERIFY_WITH_TIMEOUT(!guard || guard->isReady() || corrected.elapsed() > 1500, 3000);
        QVERIFY2(guard && guard->isReady(),
                 qPrintable(QStringLiteral("not ready after %1 ms").arg(corrected.elapsed())));
    }

    /// A password kept outside leolink — a command's answer, a keyring entry —
    /// can change with nothing in the camera's settings changing. The secret
    /// was resolved once and kept, so after a rotation the old one was tried,
    /// and refused, until leolink restarted. A refused login now has it asked
    /// for again.
    void aChangedCommandPasswordIsAskedForAgain()
    {
        BaichuanStream::setLoginBackOff(200, 400, 400);
        QTemporaryDir dir;
        const QString file = dir.filePath(QStringLiteral("password"));
        const auto keep = [&file](const QString &password) {
            QFile f(file);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(password.toUtf8());
        };
        keep(QStringLiteral("the old one"));

        CameraConfig c = camera();
        c.id = QStringLiteral("rotated1");
        c.password.clear();
        c.passwordSource = QStringLiteral("command");
        c.passwordCommand = QStringLiteral("cat '%1'").arg(file);

        QPointer<BaichuanStream> first(BaichuanStream::shared(c));
        QTRY_VERIFY_WITH_TIMEOUT(!first || first->isEnding(), 5000);   // refused
        keep(kPassword);

        QElapsedTimer t;
        t.start();
        QPointer<BaichuanStream> stream;
        while (t.elapsed() < 4000 && !(stream && stream->isReady())) {
            stream = BaichuanStream::shared(c);
            QTest::qWait(50);
        }
        QVERIFY2(stream && stream->isReady(), "still signing in with the old password");
    }

    /// One stream per camera, whoever asks, and its address known at once.
    void sharedByEveryone()
    {
        const CameraConfig c = camera();
        BaichuanStream *first = BaichuanStream::shared(c);
        QCOMPARE(BaichuanStream::shared(c), first);
        QVERIFY(first->url().startsWith(QLatin1String("tcp://127.0.0.1:")));
        QCOMPARE(BaichuanStream::openUrl(c), first->url());

        // Another stream type is another stream.
        CameraConfig main = c;
        main.stream = QStringLiteral("main");
        QVERIFY(BaichuanStream::shared(main) != first);
    }

    /// Two readers that arrive together — a recording and motion detection
    /// started at once — are both served, from one camera connection. The
    /// second used to wait in the server's queue for ever.
    void twoReadersAtOnce()
    {
        const QString url = BaichuanStream::openUrl(camera());
        Reader a, b;
        a.open(url);
        b.open(url);
        takeBoth(a, b, 1500);

        QVERIFY2(a.isTransportStream(), qPrintable(QString::number(a.received.size())));
        QVERIFY2(b.isTransportStream(), qPrintable(QString::number(b.received.size())));
        QVERIFY(a.received.size() > 4 * 188);
        QVERIFY(b.received.size() > 4 * 188);
        QCOMPARE(m_camera->videoRequests(), 1);
    }

    /// One reader going leaves the other served.
    void oneLeavesTheOtherStays()
    {
        const QString url = BaichuanStream::openUrl(camera());
        Reader a, b;
        a.open(url);
        b.open(url);
        takeBoth(a, b, 800);
        a.socket.abort();

        const qsizetype before = b.received.size();
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 800)
            b.take(20);
        QVERIFY(b.received.size() > before + 188);
        QCOMPARE(m_camera->videoRequests(), 1);
    }

    /// A reader arriving once the stream is running starts on the last key
    /// frame rather than waiting for the next one.
    void lateReaderStartsAtOnce()
    {
        BaichuanStream *stream = BaichuanStream::shared(camera());
        Reader early;
        early.open(stream->url());
        QTRY_VERIFY(stream->isReady());
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 600)
            early.take(20);

        Reader late;
        late.open(stream->url());
        late.take(300);
        QVERIFY(late.isTransportStream());
        // Tables, then the stored key frame: more than a packet's worth.
        QVERIFY(late.received.size() > 2 * 188);
    }

    /// A reader that joins in the middle of a group of pictures was handed
    /// the stored key frame and then the rest of the group's predicted
    /// frames, which refer to pictures it never had: a smeared picture until
    /// the next key frame, and a timeline that started as old as the stored
    /// frame and stayed that far behind. It now gets the stored key frame as
    /// a still, then the next key frame, due one picture later.
    void lateReaderJoinsCleanly()
    {
        BaichuanStream *stream = BaichuanStream::shared(camera());
        Reader early;
        early.open(stream->url());
        QTRY_VERIFY(stream->isReady());
        QElapsedTimer t;
        t.start();
        // Into the stream. A group is ten pictures, so a reader joining at
        // an arbitrary moment lands mid-way through one nine times in ten.
        while (t.elapsed() < 1150)
            early.take(20);

        Reader late;
        late.open(stream->url());
        QElapsedTimer reading;
        reading.start();
        while (reading.elapsed() < 1500)
            late.take(20);

        const QList<Picture> got = picturesIn(late.received);
        QVERIFY2(got.size() >= 3, qPrintable(QString::number(got.size())));
        QVERIFY(got.at(0).key);                 // the stored key frame, at once
        // Then either the next key frame, or — when nothing had followed the
        // stored one yet — the predicted frame straight after it, which can
        // be decoded. Never one from further on in the group, which refers to
        // pictures this reader never had. Either way it is due one picture
        // after the first, not a group's worth later.
        const qint64 interval = 90000 / 25;
        const qint64 gap = got.at(1).pts - got.at(0).pts;
        QVERIFY2(got.at(1).key || gap <= interval + interval / 2,
                 qPrintable(QStringLiteral("a predicted frame %1 ticks after the key frame")
                                .arg(gap)));
        QVERIFY2(gap <= 2 * interval, qPrintable(QStringLiteral("%1 ticks apart").arg(gap)));
    }

    /// A stream whose camera has gone is not handed out again.
    void endedStreamIsReplaced()
    {
        const CameraConfig c = camera();
        BaichuanStream *stream = BaichuanStream::shared(c);
        // Once it has ended it deletes itself, so it is watched through this.
        const QPointer<BaichuanStream> alive = stream;
        const auto ended = [&alive] {
            BaichuanStream *s = alive.data();
            return s == nullptr || s->isEnding();
        };
        Reader r;
        r.open(stream->url());
        QTRY_VERIFY(stream->isReady());
        m_camera->silent = true;
        QTRY_VERIFY_WITH_TIMEOUT(ended(), 15000);
        QVERIFY(BaichuanStream::shared(c) != alive.data());
    }
};

QTEST_MAIN(TestRelay)
#include "tst_relay.moc"
