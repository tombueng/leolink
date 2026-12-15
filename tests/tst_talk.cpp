// Sound sent to a camera's loudspeaker: it must go out as fast as it is spoken.

#include <QElapsedTimer>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QThread>

#include "TalkSession.h"

using leolink::TalkSession;

class TestTalk : public QObject {
    Q_OBJECT

private slots:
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
};

QTEST_MAIN(TestTalk)
#include "tst_talk.moc"
