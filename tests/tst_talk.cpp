// Sound sent to a camera's loudspeaker: it must go out as fast as it is spoken.

#include <QElapsedTimer>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

#include "TalkSession.h"

using leolink::TalkSession;

class TestTalk : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    QByteArray m_path;

    /// An ffmpeg that lists `source` as the default input, and records with
    /// the shell commands in `record`.
    void fakeFfmpeg(const QByteArray &source, const QByteArray &record)
    {
        QFile script(m_dir.filePath(QStringLiteral("ffmpeg")));
        QVERIFY(script.open(QIODevice::WriteOnly | QIODevice::Truncate));
        script.write("#!/bin/sh\ncase \"$*\" in *-sources*)\n"
                     "echo 'Auto-detected sources for pulse:'\necho '" + source + "'\nexit;;\nesac\n"
                     "touch '" + QFile::encodeName(recordedMark()) + "'\n" + record + "\n");
        script.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        QFile::remove(recordedMark());
        qputenv("PATH", QFile::encodeName(m_dir.path()) + ':' + m_path);
    }
    QString recordedMark() const { return m_dir.filePath(QStringLiteral("recorded")); }

    /// As if the camera had just answered PLAY to someone with a microphone.
    void startSpeaking(TalkSession &talk, QTcpServer &camera)
    {
        QVERIFY(camera.listen(QHostAddress::LocalHost));
        auto *socket = new QTcpSocket(&talk);
        socket->connectToHost(QHostAddress::LocalHost, camera.serverPort());
        QVERIFY(socket->waitForConnected(5000));
        talk.m_socket = socket;
        talk.m_microphone = true;
        talk.m_state = TalkSession::State::Play;
        talk.handleResponse(QStringLiteral("RTSP/1.0 200 OK\r\nCSeq: 5\r\nSession: 1"), QString());
    }

private slots:
    void init() { m_path = qgetenv("PATH"); }
    void cleanup() { qputenv("PATH", m_path); }

    /// The window's thread is often held up: mpv keeps it until each picture
    /// is due, so with a tile at 15 pictures a second the 20 ms timer fires
    /// every 67 ms or so. One packet a tick then made 3 s of sound take 10.
    void soundKeepsItsPaceWhenTheThreadIsBusy()
    {
        QTcpServer camera;
        QVERIFY(camera.listen(QHostAddress::LocalHost));
        TalkSession talk;
        auto *socket = new QTcpSocket(&talk);
        socket->connectToHost(QHostAddress::LocalHost, camera.serverPort());
        QVERIFY(socket->waitForConnected(5000));
        QVERIFY(camera.waitForNewConnection(5000));
        QTcpSocket *heard = camera.nextPendingConnection();

        // As if the camera had just answered PLAY, with 3 s of sound ready.
        talk.m_socket = socket;
        talk.m_track = QStringLiteral("track3");
        talk.m_session = QStringLiteral("1");
        talk.m_audio = QByteArray(3 * 8000, char(0xff));
        talk.m_encoderDone = true;
        talk.m_state = TalkSession::State::Play;
        QSignalSpy finished(&talk, &TalkSession::finished);
        talk.handleResponse(QStringLiteral("RTSP/1.0 200 OK\r\nCSeq: 5\r\nSession: 1"), QString());

        QElapsedTimer clock;
        clock.start();
        QByteArray received;
        while (finished.isEmpty() && clock.elapsed() < 6000) {
            QThread::msleep(66);   // a picture being drawn
            QCoreApplication::processEvents();
            received += heard->readAll();
        }
        const qint64 took = clock.elapsed();
        QCOMPARE(finished.count(), 1);
        QVERIFY2(took > 2700 && took < 3700, qPrintable(QStringLiteral("3 s of sound in %1 ms").arg(took)));
        QTRY_VERIFY(received.size() + heard->bytesAvailable() >= 150 * (4 + 12 + 160));
    }

    /// Pressed while it speaks, it stops there: paced by the clock now, the
    /// sound must not run on to its end.
    void stopEndsTheSoundAtOnce()
    {
        QTcpServer camera;
        QVERIFY(camera.listen(QHostAddress::LocalHost));
        TalkSession talk;
        auto *socket = new QTcpSocket(&talk);
        socket->connectToHost(QHostAddress::LocalHost, camera.serverPort());
        QVERIFY(socket->waitForConnected(5000));
        QVERIFY(camera.waitForNewConnection(5000));
        QTcpSocket *heard = camera.nextPendingConnection();
        talk.m_socket = socket;
        talk.m_track = QStringLiteral("track3");
        talk.m_session = QStringLiteral("1");
        talk.m_audio = QByteArray(30 * 8000, char(0xff));
        talk.m_encoderDone = true;
        talk.m_state = TalkSession::State::Play;
        talk.handleResponse(QStringLiteral("RTSP/1.0 200 OK\r\nCSeq: 5\r\nSession: 1"), QString());

        QElapsedTimer clock;
        clock.start();
        QByteArray received;
        while (clock.elapsed() < 1000) {
            QThread::msleep(20);
            QCoreApplication::processEvents();
            received += heard->readAll();
        }
        talk.stop();
        clock.restart();
        while (clock.elapsed() < 1000) {
            QThread::msleep(20);
            QCoreApplication::processEvents();
            received += heard->readAll();
        }
        // Count the sound: interleaved packets of 160 bytes, until the TEARDOWN.
        qsizetype packets = 0;
        for (qsizetype at = 0; at + 4 <= received.size() && received[at] == '$';) {
            const int length = (uchar(received[at + 2]) << 8) | uchar(received[at + 3]);
            at += 4 + length;
            ++packets;
        }
        QVERIFY2(packets > 30 && packets < 70, qPrintable(QStringLiteral("%1 packets, %2 s of sound")
                                                              .arg(packets).arg(packets * 0.02)));
        QVERIFY(received.contains("TEARDOWN"));
    }

    /// With no microphone the default input is a monitor of what this machine
    /// plays. That is not sent: the camera isn't even asked.
    void aMonitorIsNotAMicrophone()
    {
        fakeFfmpeg("* auto_null.monitor [Monitor of Dummy Output] (none)", "exit 1");
        TalkSession talk;
        QSignalSpy failed(&talk, &TalkSession::failed);
        talk.start(leolink::CameraConfig(), QStringLiteral("mic"));
        QTRY_COMPARE(failed.count(), 1);
        QVERIFY(!talk.isRunning());
        QVERIFY(!talk.m_socket);
        QVERIFY(!QFile::exists(recordedMark()));
    }

    /// With one, the camera is asked, and nothing is recorded before it listens.
    void recordingWaitsForTheCamera()
    {
        fakeFfmpeg("  out.monitor [Monitor of Speakers] (none)\n* alsa_input.usb [Headset] (none)",
                   "exec cat /dev/zero");
        TalkSession talk;
        leolink::CameraConfig camera;
        camera.host = QStringLiteral("127.0.0.1");
        QSignalSpy failed(&talk, &TalkSession::failed);
        talk.start(camera, QStringLiteral("mic"));
        QCOMPARE(talk.m_state, TalkSession::State::Microphone);
        // Asked: it has no RTSP port here, or one that never answers.
        QTRY_VERIFY(failed.count() == 1 || talk.m_state == TalkSession::State::Options);
        QVERIFY(!QFile::exists(recordedMark()));
        talk.stop();

        TalkSession speaking;
        QSignalSpy ready(&speaking, &TalkSession::ready);
        QTcpServer server;
        startSpeaking(speaking, server);
        QCOMPARE(ready.count(), 0);   // not before there is sound
        QTRY_COMPARE(ready.count(), 1);
        QVERIFY(QFile::exists(recordedMark()));
    }

    /// Sound that piles up while the thread is held is delay for the rest of
    /// the talk, so the oldest is dropped.
    void speechDoesNotFallBehind()
    {
        fakeFfmpeg("* alsa_input.usb [Headset] (none)", "head -c 80000 /dev/zero; exec sleep 30");
        TalkSession talk;
        QTcpServer camera;
        startSpeaking(talk, camera);
        QTRY_VERIFY(talk.m_packetsSent > 0);
        QTest::qWait(300);
        QVERIFY2(talk.m_audio.size() <= 8000 * 3 / 10,
                 qPrintable(QStringLiteral("%1 s waiting").arg(talk.m_audio.size() / 8000.0)));
    }

    /// Unplugged, or refused: said so, not "Finished.".
    void aMicrophoneThatStopsIsAFailure()
    {
        fakeFfmpeg("* alsa_input.usb [Headset] (none)", "head -c 1600 /dev/zero; exit 1");
        TalkSession talk;
        QSignalSpy failed(&talk, &TalkSession::failed);
        QSignalSpy finished(&talk, &TalkSession::finished);
        QTcpServer camera;
        startSpeaking(talk, camera);
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(finished.count(), 0);
        QVERIFY(!talk.isRunning());
    }
};

QTEST_MAIN(TestTalk)
#include "tst_talk.moc"
