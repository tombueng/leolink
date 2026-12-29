// The buffer behind motion recordings, and the detectors, against real ffmpeg.

#include <QFile>
#include <QFileInfo>
#include <QTimeZone>
#include <QDir>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>

#include "TestTime.h"
#include "AudioDetector.h"
#include "ProcessUtil.h"
#include "Config.h"
#include "MotionDetector.h"
#include "Recorder.h"
#include "SegmentBuffer.h"

using leolink::AudioDetector;
using leolink::CameraConfig;
using leolink::MotionDetector;
using leolink::SegmentBuffer;

namespace {

CameraConfig fileCamera(const QString &path)
{
    CameraConfig c;
    c.id = QStringLiteral("file");
    c.host = QStringLiteral("192.0.2.1");
    c.transport = QStringLiteral("custom");
    c.customUrl = path;
    return c;
}

/// A segment that began at `start`, named as the buffer names them now (in
/// UTC, with a Z) or as it did before (local time), and last written
/// `writtenAgo` seconds ago — by default when the next would have started.
QString segment(const QTemporaryDir &dir, const QDateTime &start, bool utc = true,
                int writtenAgo = -1)
{
    const QString stamp = utc ? start.toUTC().toString(QStringLiteral("yyyyMMdd-HHmmss")) + 'Z'
                              : start.toLocalTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    const QString path = dir.filePath(QStringLiteral("seg-%1.mkv").arg(stamp));
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return {};
    const QDateTime written = writtenAgo >= 0
                                  ? QDateTime::currentDateTime().addSecs(-writtenAgo)
                                  : start.addSecs(6);
    file.setFileTime(written, QFileDevice::FileModificationTime);
    return path;
}

bool ffmpeg(const QStringList &args)
{
    return QProcess::execute(QStringLiteral("ffmpeg"),
                             QStringList{QStringLiteral("-nostdin"), QStringLiteral("-loglevel"),
                                         QStringLiteral("error"), QStringLiteral("-y")} + args) == 0;
}

} // namespace

class TestRecording : public QObject {
    Q_OBJECT

private:
    struct Buffer {
        QTemporaryDir dir;
        SegmentBuffer buffer;
        Buffer()
        {
            SegmentBuffer::Settings settings;
            settings.directory = dir.path();
            settings.retentionSeconds = 60;
            buffer.start(fileCamera(dir.filePath(QStringLiteral("nothing.mkv"))), settings);
        }
    };

private slots:
    void initTestCase()
    {
        // The waits these tests run out are seconds long: a tenth of each.
        leolink::TestTime::setScale(0.1);
    }

    void init()
    {
        if (!SegmentBuffer::available())
            QSKIP("no ffmpeg");
    }

    void withoutAHoldOldSegmentsGo()
    {
        Buffer b;
        const QDateTime now = QDateTime::currentDateTime();
        const QString old = segment(b.dir, now.addSecs(-600));
        const QString older = segment(b.dir, now.addSecs(-300));
        const QString newest = segment(b.dir, now.addSecs(-30));
        b.buffer.prune();
        QVERIFY(!QFile::exists(old));
        QVERIFY(QFile::exists(older));   // runs until the newest, inside the retention
        QVERIFY(QFile::exists(newest));
    }

    /// Named in UTC, so a name says when a segment began whatever the local
    /// clock did since. Before, they were named in local time, and at the
    /// autumn change the hour repeated: a segment written in the second pass
    /// was named as if older than the ones from the first, and pruned as
    /// old, the one being written included.
    void segmentsAreNamedAndReadInUtc()
    {
        Buffer b;
        const QDateTime now = QDateTime::currentDateTimeUtc();
        const QString utcName = segment(b.dir, now.addSecs(-120));
        const QString localName = segment(b.dir, now.addSecs(-60), false);
        QVERIFY(QFileInfo(utcName).completeBaseName().endsWith(QLatin1Char('Z')));
        const auto all = b.buffer.segments();
        QCOMPARE(all.size(), 2);
        // Each read as what it is, and in the order they began.
        QCOMPARE(all.at(0).path, utcName);
        QCOMPARE(all.at(0).start.toSecsSinceEpoch(), now.addSecs(-120).toSecsSinceEpoch());
        QCOMPARE(all.at(1).path, localName);
        QCOMPARE(all.at(1).start.toSecsSinceEpoch(), now.addSecs(-60).toSecsSinceEpoch());
    }

    /// A UTC name whose digits fall in the hour this machine's clock skips in
    /// spring — a time that does not exist locally — is still read as the
    /// moment it names. Read as local time first, it was dropped, and the
    /// segment neither pruned nor found for a clip.
    void utcNameInsideTheLocalGapIsRead()
    {
        const QTimeZone here = QTimeZone::systemTimeZone();
        const QDateTime soon = QDateTime::currentDateTimeUtc();
        QTimeZone::OffsetData gap = here.nextTransition(soon.addYears(-1));
        while (gap.atUtc.isValid() && gap.atUtc < soon.addYears(1) &&
               gap.offsetFromUtc <= here.offsetFromUtc(gap.atUtc.addSecs(-1)))
            gap = here.nextTransition(gap.atUtc);   // the spring one: clocks go forward
        if (!gap.atUtc.isValid() || gap.atUtc >= soon.addYears(1))
            QSKIP("this machine's time zone has no clock change");

        // The UTC digits that, read as local wall time, fall in the gap.
        const int skipped = gap.offsetFromUtc - here.offsetFromUtc(gap.atUtc.addSecs(-1));
        const QDateTime wall = gap.atUtc.toTimeZone(here).addSecs(-skipped / 2);
        const QDateTime named(wall.date(), wall.time(), QTimeZone::utc());

        Buffer b;
        const QString path = segment(b.dir, named);
        const auto all = b.buffer.segments();
        QCOMPARE(all.size(), 1);
        QCOMPARE(all.first().path, path);
        QCOMPARE(all.first().start.toSecsSinceEpoch(), named.toSecsSinceEpoch());
    }

    /// A file still being written is never pruned, whatever its name claims:
    /// as the autumn change made a fresh segment's name look an hour old.
    void aSegmentBeingWrittenIsKept()
    {
        Buffer b;
        const QDateTime now = QDateTime::currentDateTime();
        const QString written = segment(b.dir, now.addSecs(-7200), true, 1);   // just written
        const QString old = segment(b.dir, now.addSecs(-3600));
        const QString later = segment(b.dir, now.addSecs(-1800));
        const QString newest = segment(b.dir, now.addSecs(-30));
        b.buffer.prune();
        QVERIFY(QFile::exists(written));
        QVERIFY(!QFile::exists(old));   // expired, and the one after it too
        QVERIFY(QFile::exists(later));  // runs until the newest, inside the retention
        QVERIFY(QFile::exists(newest));
    }

    void anEventInProgressKeepsItsSegments()
    {
        Buffer b;
        const QDateTime now = QDateTime::currentDateTime();
        const QString before = segment(b.dir, now.addSecs(-900));
        const QString first = segment(b.dir, now.addSecs(-600));
        const QString second = segment(b.dir, now.addSecs(-300));
        const QString newest = segment(b.dir, now.addSecs(-30));
        const QDateTime from = now.addSecs(-400);

        b.buffer.holdFrom(from);
        b.buffer.prune();
        QVERIFY(!QFile::exists(before));
        QVERIFY(QFile::exists(first));
        QVERIFY(QFile::exists(second));

        // The cut fails on these empty files; the hold goes either way.
        QSignalSpy failed(&b.buffer, &SegmentBuffer::failed);
        b.buffer.extract(from, now, b.dir.filePath(QStringLiteral("out.mkv")));
        QVERIFY(failed.count() || failed.wait(10000));
        b.buffer.prune();
        QVERIFY(!QFile::exists(first));
        QVERIFY(QFile::exists(newest));
    }

    /// An event's beginning, cut from the buffer: over two segments, and with
    /// the camera away in between nothing from before that.
    void anEventIsCutFromTheBuffer()
    {
        Buffer b;
        const QDateTime now = QDateTime::fromSecsSinceEpoch(QDateTime::currentSecsSinceEpoch());
        const auto film = [&](int ago, int seconds) {
            const QString path = segment(b.dir, now.addSecs(-ago));
            QFile file(path);
            return ffmpeg({QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                           QStringLiteral("testsrc=s=64x48:r=10:d=%1").arg(seconds), QStringLiteral("-c:v"),
                           QStringLiteral("mpeg4"), QStringLiteral("-g"), QStringLiteral("10"), path}) &&
                   file.open(QIODevice::ReadWrite) &&
                   file.setFileTime(now.addSecs(seconds - ago), QFileDevice::FileModificationTime);
        };
        if (!film(300, 6))
            QSKIP("ffmpeg cannot make the test video");
        QVERIFY(film(12, 6) && film(6, 6));
        const auto seconds = [&](int ago) {
            const QString out = b.dir.filePath(QStringLiteral("out%1.mkv").arg(ago));
            QSignalSpy cut(&b.buffer, &SegmentBuffer::extracted);
            b.buffer.extract(now.addSecs(-ago), now, out);
            if (cut.isEmpty() && !cut.wait(10000))
                return -1.0;
            QProcess probe;
            probe.start(QStringLiteral("ffprobe"),
                        {QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-show_entries"),
                         QStringLiteral("format=duration"), QStringLiteral("-of"), QStringLiteral("csv=p=0"), out});
            probe.waitForFinished(10000);
            return probe.readAllStandardOutput().trimmed().toDouble();
        };
        const double two = seconds(9), gap = seconds(100);
        QVERIFY2(qAbs(two - 9) < 1.2, qPrintable(QString::number(two)));
        QVERIFY2(qAbs(gap - 12) < 1.2, qPrintable(QString::number(gap)));
    }

    /// An event is cut out while the buffer goes on: what ffmpeg has been given
    /// must be in the file by then. It kept up to five seconds to itself.
    void aSegmentBeingWrittenIsUpToDate()
    {
        QTemporaryDir dir;
        const QString film = dir.filePath(QStringLiteral("film.ts"));
        if (!ffmpeg({QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                     QStringLiteral("testsrc=s=64x48:r=10:d=9.5"), QStringLiteral("-c:v"),
                     QStringLiteral("mpeg4"), QStringLiteral("-g"), QStringLiteral("10"), film}))
            QSKIP("ffmpeg cannot make the test video");
        QFile file(film);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray media = file.readAll();
        QTcpServer camera;
        QVERIFY(camera.listen(QHostAddress::LocalHost));
        connect(&camera, &QTcpServer::newConnection, this, [&] {
            camera.nextPendingConnection()->write(media);   // and then nothing, without an end
        });
        SegmentBuffer buffer;
        SegmentBuffer::Settings settings;
        settings.directory = dir.filePath(QStringLiteral("buffer"));
        settings.segmentSeconds = 60;   // all in one, as it comes faster than the clock names them
        QVERIFY(buffer.start(fileCamera(QStringLiteral("tcp://127.0.0.1:%1").arg(camera.serverPort())), settings));
        const auto pictures = [&] {
            int n = 0;
            for (const auto &segment : SegmentBuffer::segmentsIn(settings.directory)) {
                QProcess probe;
                probe.start(QStringLiteral("ffprobe"),
                            {QStringLiteral("-v"), QStringLiteral("quiet"), QStringLiteral("-count_packets"),
                             QStringLiteral("-show_entries"), QStringLiteral("stream=nb_read_packets"),
                             QStringLiteral("-of"), QStringLiteral("csv=p=0"), segment.path});
                probe.waitForFinished(10000);
                n += probe.readAllStandardOutput().trimmed().toInt();
            }
            return n;
        };
        QTRY_VERIFY2_WITH_TIMEOUT(pictures() >= 80, qPrintable(QString::number(pictures())), 10000);
        QVERIFY(buffer.isRunning());
        buffer.stop();
    }

    void anEventThatNeverEndsIsBounded()
    {
        Buffer b;
        const QDateTime now = QDateTime::currentDateTime();
        const QString old = segment(b.dir, now.addSecs(-3 * 3600));
        const QString next = segment(b.dir, now.addSecs(-2 * 3600));
        const QString newest = segment(b.dir, now.addSecs(-30));
        b.buffer.holdFrom(now.addSecs(-4 * 3600));
        b.buffer.prune();
        QVERIFY(!QFile::exists(old));
        QVERIFY(QFile::exists(newest));
        Q_UNUSED(next);
    }

    /// ffmpeg ends with the file, as it does when a camera goes away.
    void motionDetectorClearsAndTriesAgain()
    {
        QTemporaryDir dir;
        const QString video = dir.filePath(QStringLiteral("video.mkv"));
        if (!ffmpeg({QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                     QStringLiteral("testsrc2=size=160x90:rate=5"), QStringLiteral("-t"),
                     QStringLiteral("2"), QStringLiteral("-c:v"), QStringLiteral("ffv1"), video}))
            QSKIP("ffmpeg cannot make the test video");

        MotionDetector detector;
        QSignalSpy motion(&detector, &MotionDetector::motionChanged);
        detector.start(fileCamera(video), QString(), 10, 1);
        QTRY_VERIFY_WITH_TIMEOUT(motion.size() >= 2, 10000);
        QCOMPARE(motion.at(0).first().toBool(), true);
        QCOMPARE(motion.at(1).first().toBool(), false);
        QVERIFY(!detector.isActive());
        QTRY_VERIFY_WITH_TIMEOUT(motion.size() >= 3, 20000);
        QCOMPARE(motion.at(2).first().toBool(), true);
    }

    void audioDetectorClearsAndTriesAgain()
    {
        QTemporaryDir dir;
        const QString audio = dir.filePath(QStringLiteral("audio.wav"));
        if (!ffmpeg({QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                     QStringLiteral("sine=frequency=440:duration=2"), audio}))
            QSKIP("ffmpeg cannot make the test audio");

        AudioDetector detector;
        QSignalSpy sound(&detector, &AudioDetector::soundChanged);
        detector.start(fileCamera(audio), -60.0, 60);
        QTRY_VERIFY_WITH_TIMEOUT(sound.size() >= 2, 10000);
        QCOMPARE(sound.at(0).first().toBool(), true);
        QCOMPARE(sound.at(1).first().toBool(), false);
        QTRY_VERIFY_WITH_TIMEOUT(sound.size() >= 3, 20000);
        QCOMPARE(sound.at(2).first().toBool(), true);
    }

    /// One loud moment — a click, a door — is not a sound event: it set one
    /// off before, recording and actions included. It takes two loud windows
    /// in a row, as motion takes more than one frame.
    void oneLoudWindowIsNotSound()
    {
        QTemporaryDir dir;
        const QString audio = dir.filePath(QStringLiteral("click.wav"));
        // 200 ms of tone, then silence: inside the first 250 ms window.
        if (!ffmpeg({QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                     QStringLiteral("aevalsrc=if(lt(t\\,0.2)\\,sin(2*PI*440*t)\\,0):s=8000:d=3"),
                     audio}))
            QSKIP("ffmpeg cannot make the test audio");

        AudioDetector detector;
        QSignalSpy sound(&detector, &AudioDetector::soundChanged);
        QSignalSpy levels(&detector, &AudioDetector::levelChanged);
        detector.start(fileCamera(audio), -60.0, 1);
        // The whole file is read: twelve windows, one of them loud.
        QTRY_VERIFY_WITH_TIMEOUT(levels.size() >= 10, 10000);
        bool heardIt = false;
        for (const QList<QVariant> &l : levels)
            heardIt |= l.first().toDouble() >= -60.0;
        QVERIFY(heardIt);   // the click was there to be heard
        for (const QList<QVariant> &s : sound)
            QVERIFY(!s.first().toBool());   // only the first word: quiet
        detector.stop();
    }

    /// A detector started on quiet says so, once. Restarting detection
    /// holds the "on" the last run gave; this is what settles it, rather
    /// than the hold running out half a minute later.
    void aQuietStartSaysSoOnce()
    {
        QTemporaryDir dir;
        const QString audio = dir.filePath(QStringLiteral("quiet.wav"));
        const QString video = dir.filePath(QStringLiteral("still.mkv"));
        if (!ffmpeg({QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                     QStringLiteral("anullsrc=r=8000:cl=mono"), QStringLiteral("-t"),
                     QStringLiteral("3"), audio}) ||
            !ffmpeg({QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                     QStringLiteral("color=c=gray:size=160x90:rate=5"), QStringLiteral("-t"),
                     QStringLiteral("4"), QStringLiteral("-c:v"), QStringLiteral("ffv1"), video}))
            QSKIP("ffmpeg cannot make the test files");

        AudioDetector listener;
        QSignalSpy sound(&listener, &AudioDetector::soundChanged);
        QSignalSpy windows(&listener, &AudioDetector::levelChanged);
        listener.start(fileCamera(audio), -60.0, 60);
        QTRY_VERIFY_WITH_TIMEOUT(windows.size() >= 10, 10000);
        QCOMPARE(sound.size(), 1);
        QCOMPARE(sound.at(0).first().toBool(), false);
        listener.stop();

        MotionDetector detector;
        QSignalSpy motion(&detector, &MotionDetector::motionChanged);
        QSignalSpy frames(&detector, &MotionDetector::levelChanged);
        detector.start(fileCamera(video), QString(), 10, 1);
        // A custom address may be a main stream, so ffmpeg keeps its choice
        // of threads. Read before anything runs: a short file is done, and
        // its process gone, within the wait below.
        const auto *process = detector.findChild<QProcess *>();
        QVERIFY(process);
        QVERIFY(!process->arguments().contains(QStringLiteral("-threads")));

        QTRY_VERIFY_WITH_TIMEOUT(frames.size() >= 15, 10000);
        QCOMPARE(motion.size(), 1);
        QCOMPARE(motion.at(0).first().toBool(), false);
        detector.stop();
    }

    /// The sub stream is decoded on one thread: a thread per core held
    /// pictures of its own, 10 MB more per watched camera, for a picture one
    /// thread decodes with ease. Asked of the decoder, so ahead of -i. The
    /// camera is on a documentation address: only the arguments are read.
    void motionDetectionDecodesTheSubStreamOnOneThread()
    {
        CameraConfig camera;
        camera.id = QStringLiteral("rtsp");
        camera.host = QStringLiteral("192.0.2.1");
        camera.transport = QStringLiteral("rtsp");
        MotionDetector detector;
        detector.start(camera, QString(), 10, 1);
        const auto *process = detector.findChild<QProcess *>();
        QVERIFY(process);
        const QStringList args = process->arguments();
        const int threads = args.indexOf(QStringLiteral("-threads"));
        QVERIFY(threads >= 0);
        QCOMPARE(args.value(threads + 1), QStringLiteral("1"));
        QVERIFY(threads < args.indexOf(QStringLiteral("-i")));
        detector.stop();
    }

    /// A recorder is never started onto a file already there. ffmpeg would
    /// refuse to write it, but the recording's end is judged by the file
    /// existing, so the other file was reported as this recording.
    void recorderWillNotTakeAnExistingFile()
    {
        QTemporaryDir dir;
        const QString existing = dir.filePath(QStringLiteral("taken.mkv"));
        QFile f(existing);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("someone else's");
        f.close();

        leolink::Recorder recorder;
        QSignalSpy failed(&recorder, &leolink::Recorder::failed);
        QVERIFY(!recorder.start(fileCamera(dir.filePath(QStringLiteral("in.mkv"))), existing));
        QCOMPARE(failed.size(), 1);
        QVERIFY(!recorder.isRecording());
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), QByteArray("someone else's"));
    }

    /// The time limit on ffmpeg's reads, by protocol and ffmpeg version. In
    /// ffmpeg 4.x RTSP's -timeout meant waiting for a camera to connect to
    /// us, which would have stopped every RTSP camera dead.
    void readTimeLimitFitsTheVersion()
    {
        using leolink::ioTimeoutArgs;
        const QString rtsp = QStringLiteral("rtsp://192.0.2.1:554/h264Preview_01_sub");
        QCOMPARE(ioTimeoutArgs(rtsp, 6).value(0), QStringLiteral("-timeout"));
        QCOMPARE(ioTimeoutArgs(rtsp, 4).value(0), QStringLiteral("-stimeout"));
        QVERIFY(ioTimeoutArgs(rtsp, 0).isEmpty());
        QCOMPARE(ioTimeoutArgs(QStringLiteral("http://192.0.2.1/flv?port=1935"), 6).value(0),
                 QStringLiteral("-rw_timeout"));
        // A camera reached over a plain TCP URL keeps the limit…
        QCOMPARE(ioTimeoutArgs(QStringLiteral("tcp://192.0.2.1:1234"), 4).value(0),
                 QStringLiteral("-rw_timeout"));
        // …but the Baichuan relay on the loopback interface does not: it may
        // stay silent while it waits out a login back-off, and never hangs.
        QVERIFY(ioTimeoutArgs(QStringLiteral("tcp://127.0.0.1:41234"), 4).isEmpty());
        QVERIFY(ioTimeoutArgs(QStringLiteral("/tmp/a.mkv"), 6).isEmpty());
        QCOMPARE(ioTimeoutArgs(rtsp, 6).value(1), QStringLiteral("15000000"));
    }

    /// Any user of the computer can read a process's command line, so no
    /// camera address goes on one: ffmpeg reads it from its stdin.
    void addressesGoToStdin_data()
    {
        QTest::addColumn<QString>("url");
        QTest::newRow("rtsp") << "rtsp://admin:s3cret@192.0.2.1:554/h264Preview_01_sub";
        QTest::newRow("flv") << "http://192.0.2.1/flv?user=admin&password=s3cret";
        QTest::newRow("in the path") << "rtsp://192.0.2.1/user=admin_password=s3cret_channel=1";
        QTest::newRow("unnamed") << "rtmp://192.0.2.1/live/s3cret";
    }

    void addressesGoToStdin()
    {
        QFETCH(QString, url);
        for (int version : {0, 4, 5, 8}) {
            QObject owner;
            const leolink::FfmpegInput input = leolink::ffmpegInput(url, version, &owner);
            QVERIFY(!input.args.join(QLatin1Char(' ')).contains(QLatin1String("s3cret")));
            QVERIFY(input.script.contains("s3cret"));
            // Before ffmpeg 5 the list takes no options: it would refuse them.
            QCOMPARE(input.script.contains("\noption "),
                     version >= 5 && !url.startsWith(QLatin1String("rtmp")));
            // Before ffmpeg 5, the camera is reached through the relay.
            QCOMPARE(input.script.contains("@127.0.0.1:") ||
                         input.script.contains("//127.0.0.1:"),
                     version < 5 && !url.startsWith(QLatin1String("rtmp")));
        }
    }

    void whatMayBeOnTheCommandLine()
    {
        using leolink::mayBeSeen;
        QVERIFY(mayBeSeen(QStringLiteral("udp://@239.0.0.1:1234")));
        QVERIFY(mayBeSeen(QStringLiteral("srt://192.0.2.1:9000?latency=200")));
        QVERIFY(!mayBeSeen(QStringLiteral("srt://192.0.2.1:9000?passphrase=s3cret")));
        QVERIFY(!mayBeSeen(QStringLiteral("rtp://admin:s3cret@192.0.2.1:5004")));
        // An old ffmpeg goes past the relay only where a TLS server has a name.
        using Relay = leolink::OldFfmpegRelay;
        QVERIFY(Relay::carries(QUrl(QStringLiteral("https://192.0.2.1/flv"))));
        QVERIFY(!Relay::carries(QUrl(QStringLiteral("https://cam.example/flv"))));
        QVERIFY(Relay::carries(QUrl(QStringLiteral("tcp://cam.example:1234"))));

        for (const char *url : {"tcp://127.0.0.1:4000", "/tmp/a.mkv", "file:///tmp/a.mkv"}) {
            const leolink::FfmpegInput input =
                leolink::ffmpegInput(QLatin1String(url), 6, this);
            QVERIFY(input.script.isEmpty());
            QCOMPARE(input.args.last(), QLatin1String(url));
        }
        // A quote in an address must not end the line early.
        QVERIFY(leolink::ffmpegInput(QStringLiteral("http://h/a'b"), 6, this)
                    .script.contains("file 'http://h/a'\\''b'\n"));
    }

    /// The real thing: ffmpeg reaches the camera with the password, and its
    /// command line, as /proc shows it to everybody, does not hold it.
    void theRunningFfmpegShowsNoPassword()
    {
#ifndef Q_OS_LINUX
        QSKIP("reads /proc");
#endif
        QTcpServer camera;
        QVERIFY(camera.listen(QHostAddress::LocalHost));
        QByteArray request;
        connect(&camera, &QTcpServer::newConnection, this, [&] {
            QTcpSocket *s = camera.nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, this, [&request, s] { request += s->readAll(); });
        });
        AudioDetector detector;
        detector.start(fileCamera(QStringLiteral("http://127.0.0.1:%1/flv?password=s3cret")
                                      .arg(camera.serverPort())),
                       -60.0, 60);
        QTRY_VERIFY_WITH_TIMEOUT(request.contains("password=s3cret"), 5000);

        int children = 0;
        const QStringList pids = QDir(QStringLiteral("/proc")).entryList(QDir::Dirs);
        for (const QString &pid : pids) {
            QFile stat(QStringLiteral("/proc/%1/stat").arg(pid));
            if (!stat.open(QIODevice::ReadOnly))
                continue;
            const QByteArray line = stat.readAll();
            const QList<QByteArray> fields = line.mid(line.lastIndexOf(')') + 2).split(' ');
            if (fields.value(1).toLongLong() != QCoreApplication::applicationPid())
                continue;
            QFile cmdline(QStringLiteral("/proc/%1/cmdline").arg(pid));
            QVERIFY(cmdline.open(QIODevice::ReadOnly));
            const QByteArray args = cmdline.readAll();
            QVERIFY2(!args.contains("s3cret"), args.constData());
            ++children;
        }
        QVERIFY(children > 0);
        detector.stop();
    }

    /// An old ffmpeg asks for UDP first; told no, it asks again for TCP.
    void theRelayLetsOnlyTcpThrough()
    {
        QTcpServer camera;
        QVERIFY(camera.listen(QHostAddress::LocalHost));
        QByteArray heard;
        connect(&camera, &QTcpServer::newConnection, this, [&] {
            QTcpSocket *s = camera.nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, this, [&heard, s] {
                heard += s->readAll();
                s->write("RTSP/1.0 200 OK\r\n\r\n");
            });
        });
        leolink::OldFfmpegRelay relay(
            QUrl(QStringLiteral("rtsp://127.0.0.1:%1/t").arg(camera.serverPort())), 5000, nullptr);
        QTcpSocket ffmpeg;
        QByteArray told;
        connect(&ffmpeg, &QTcpSocket::readyRead, this, [&] { told += ffmpeg.readAll(); });
        ffmpeg.connectToHost(QHostAddress::LocalHost, quint16(QUrl(relay.url()).port()));
        ffmpeg.write("SETUP rtsp://x/t RTSP/1.0\r\nCSeq: 3\r\n"
                     "Transport: RTP/AVP/UDP;unicast\r\n\r\n");
        QTRY_VERIFY_WITH_TIMEOUT(told.startsWith("RTSP/1.0 461 "), 5000);
        QVERIFY(told.contains("CSeq: 3"));
        QVERIFY(heard.isEmpty());
        const QByteArray tcp = "SETUP rtsp://x/t RTSP/1.0\r\nCSeq: 4\r\n"
                               "Transport: RTP/AVP/TCP;interleaved=0-1\r\n\r\n";
        ffmpeg.write(tcp);
        QTRY_COMPARE_WITH_TIMEOUT(heard, tcp, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(told.contains("200 OK"), 5000);
    }

    /// An old ffmpeg has no time limit of its own: the relay hangs up on a
    /// camera that goes quiet, and ffmpeg ends as with any stream that stops.
    void theRelayHangsUpOnASilentCamera()
    {
        QTcpServer camera;
        QVERIFY(camera.listen(QHostAddress::LocalHost));
        QByteArray heard;
        connect(&camera, &QTcpServer::newConnection, this, [&] {
            QTcpSocket *s = camera.nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, this, [&heard, s] { heard += s->readAll(); });
        });
        leolink::OldFfmpegRelay relay(
            QUrl(QStringLiteral("http://localhost:%1/flv").arg(camera.serverPort())), 500,
            nullptr);
        const quint16 door = quint16(QUrl(relay.url()).port());
        QTcpSocket ffmpeg;
        ffmpeg.connectToHost(QHostAddress::LocalHost, door);
        ffmpeg.write("GET /flv HTTP/1.1\r\nHost: 127.0.0.1:" + QByteArray::number(door) +
                     "\r\n\r\n");
        // The web server hears its own name, not the relay's address.
        QTRY_VERIFY_WITH_TIMEOUT(
            heard.contains("Host: localhost:" + QByteArray::number(camera.serverPort())), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(ffmpeg.state() == QAbstractSocket::UnconnectedState, 5000);
    }

    /// A camera that went off the network mid-stream: the connection stays
    /// open with nothing on it. ffmpeg waited in its read for ever, and sound
    /// detection was dead while leolink showed it running. It ends now, and
    /// the usual restart takes over.
    void stalledCameraEndsTheReader()
    {
        QTcpServer camera;
        QVERIFY(camera.listen(QHostAddress::LocalHost));
        QList<QTcpSocket *> held;
        connect(&camera, &QTcpServer::newConnection, this, [&] {
            while (QTcpSocket *s = camera.nextPendingConnection())
                held << s;   // accepted, and never answered
        });
        leolink::ioTimeoutSeconds() = 1;
        AudioDetector detector;
        detector.start(fileCamera(QStringLiteral("http://127.0.0.1:%1/flv").arg(camera.serverPort())),
                       -60.0, 60);
        QTRY_VERIFY_WITH_TIMEOUT(!held.isEmpty(), 5000);
        QVERIFY(detector.isRunning());
        QTRY_VERIFY_WITH_TIMEOUT(!detector.isRunning(), 6000);
        leolink::ioTimeoutSeconds() = 15;
        detector.stop();
    }
};

QTEST_GUILESS_MAIN(TestRecording)
#include "tst_recording.moc"
