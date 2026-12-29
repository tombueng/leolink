// Digital zoom: the geometry, the stream it plays, and what it draws.

#include <clocale>

#include <QApplication>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QSlider>
#include <QTest>
#include <QTimer>
#include <QToolButton>
#include <QWheelEvent>

#include <mpv/client.h>

#include "Log.h"
#include "MpvWidget.h"
#include "Spinner.h"
#include "VideoTile.h"
#include "ZoomView.h"

using leolink::CameraConfig;
using leolink::VideoTile;
using leolink::ZoomView;

namespace {

constexpr double k169 = 16.0 / 9.0;
const QSizeF kWide(1280, 720);

bool near(QPointF a, QPointF b, double eps = 1e-9)
{
    return qAbs(a.x() - b.x()) < eps && qAbs(a.y() - b.y()) < eps;
}

} // namespace

class TestZoom : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

    /// Red, green, blue and yellow quarters, top left to bottom right.
    QString quarters()
    {
        const QString path = m_dir.filePath(QStringLiteral("quarters.mkv"));
        if (QFile::exists(path))
            return path;
        const QStringList args{
            QStringLiteral("-nostdin"), QStringLiteral("-loglevel"), QStringLiteral("error"),
            QStringLiteral("-y"),
            QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("color=red:s=320x180:r=10"),
            QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("color=lime:s=320x180:r=10"),
            QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("color=blue:s=320x180:r=10"),
            QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("color=yellow:s=320x180:r=10"),
            QStringLiteral("-filter_complex"),
            QStringLiteral("[0][1]hstack[t];[2][3]hstack[b];[t][b]vstack,format=yuv420p"),
            QStringLiteral("-t"), QStringLiteral("120"), QStringLiteral("-c:v"), QStringLiteral("libx264"), path};
        return QProcess::execute(QStringLiteral("ffmpeg"), args) == 0 ? path : QString();
    }

    static CameraConfig camera(const QString &transport)
    {
        CameraConfig c;
        c.id = QStringLiteral("z");
        c.name = QStringLiteral("z");
        c.host = QStringLiteral("192.0.2.1");
        c.user = QStringLiteral("admin");
        c.transport = transport;
        c.stream = QStringLiteral("sub");
        return c;
    }

    /// The colour mpv drew at a point of the surface.
    static QRgb colourAt(const QImage &image, QPointF p)
    {
        const QColor c = image.pixelColor(p.toPoint());
        // Named by the strongest channels, which survives scaling and YUV.
        const bool r = c.red() > 160, g = c.green() > 160, b = c.blue() > 160;
        return qRgb(r ? 255 : 0, g ? 255 : 0, b ? 255 : 0);
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        std::setlocale(LC_NUMERIC, "C");   // libmpv refuses anything else
    }

    void wholePictureToStartWith()
    {
        ZoomView v;
        QVERIFY(!v.isZoomed());
        QCOMPARE(v.mpvZoom(), 0.0);
        QCOMPARE(v.mpvPan(), QPointF(0, 0));
        QCOMPARE(v.frameRect(kWide, k169), QRectF(0, 0, 1280, 720));
    }

    void selectionFillsTheSurface()
    {
        ZoomView v;
        // The second quarter from the left, second from the top.
        v.zoomTo(QRectF(320, 180, 320, 180), kWide, k169);
        QCOMPARE(v.factor(), 4.0);
        QCOMPARE(v.mpvZoom(), 2.0);
        QVERIFY(near(v.center(), QPointF(0.375, 0.375)));
        QVERIFY(near(v.mpvPan(), QPointF(0.125, 0.125)));
        QVERIFY(near(v.toFrame(QPointF(0, 0), kWide, k169), QPointF(0.25, 0.25)));
        QVERIFY(near(v.toFrame(QPointF(1280, 720), kWide, k169), QPointF(0.5, 0.5)));
    }

    void mpvPlacesTheFrameWhereWeThinkItDoes()
    {
        // mpv: left = (widget - frame) / 2 + pan * frame, with frame = fitted * 2^zoom.
        ZoomView v;
        v.zoomTo(QRectF(700, 400, 200, 150), kWide, k169);
        const double frameWidth = 1280 * std::pow(2.0, v.mpvZoom());
        const double frameHeight = 720 * std::pow(2.0, v.mpvZoom());
        const QRectF frame = v.frameRect(kWide, k169);
        QVERIFY(qAbs(frame.left() - ((1280 - frameWidth) / 2 + v.mpvPan().x() * frameWidth)) < 1e-6);
        QVERIFY(qAbs(frame.top() - ((720 - frameHeight) / 2 + v.mpvPan().y() * frameHeight)) < 1e-6);
    }

    void letterboxedSelection()
    {
        // A square surface: the frame sits in a band across the middle.
        const QSizeF square(900, 900);
        ZoomView v;
        const QRectF whole = v.frameRect(square, k169);
        QCOMPARE(whole, QRectF(0, (900 - 506.25) / 2, 900, 506.25));
        const QRectF selection(whole.left() + 300, whole.top() + 200, 300, 100);
        const QPointF target = v.toFrame(selection.center(), square, k169);
        v.zoomTo(selection, square, k169);
        QVERIFY(v.isZoomed());
        QVERIFY(near(v.toFrame(QPointF(450, 450), square, k169), target, 1e-6));
    }

    void wheelKeepsThePointUnderThePointer()
    {
        ZoomView v;
        const QPointF pointer(500, 300);
        const QPointF under = v.toFrame(pointer, kWide, k169);
        v.zoomBy(1.25, pointer, kWide, k169);
        QVERIFY(near(v.toFrame(pointer, kWide, k169), under, 1e-9));
        v.zoomBy(2.0, pointer, kWide, k169);
        QVERIFY(near(v.toFrame(pointer, kWide, k169), under, 1e-9));
        QCOMPARE(v.factor(), 2.5);
    }

    void edgesStayFilled()
    {
        ZoomView v;
        v.zoomBy(4.0, QPointF(0, 0), kWide, k169);
        QCOMPARE(v.frameRect(kWide, k169).topLeft(), QPointF(0, 0));
        v.panBy(QPointF(5000, 5000), kWide, k169);
        QCOMPARE(v.frameRect(kWide, k169).topLeft(), QPointF(0, 0));
        v.panBy(QPointF(-50000, -50000), kWide, k169);
        QCOMPARE(v.frameRect(kWide, k169).bottomRight(), QPointF(1280, 720));
        // Letterboxed: the band stays centred across, and still moves along.
        const QSizeF square(900, 900);
        v.reset();
        v.zoomBy(1.5, QPointF(450, 450), square, k169);
        v.panBy(QPointF(0, 300), square, k169);
        QCOMPARE(v.center().y(), 0.5);
        v.panBy(QPointF(100, 0), square, k169);
        QVERIFY(v.center().x() < 0.5);
    }

    void zoomingOutGoesBackToWhole()
    {
        ZoomView v;
        v.zoomBy(1.5, QPointF(100, 100), kWide, k169);
        QVERIFY(v.isZoomed());
        v.zoomBy(0.5, QPointF(1000, 600), kWide, k169);
        QVERIFY(!v.isZoomed());
        QCOMPARE(v.center(), QPointF(0.5, 0.5));
        v.zoomBy(1000.0, QPointF(640, 360), kWide, k169);
        QCOMPARE(v.factor(), ZoomView::kMaxFactor);
    }

    void reloadKeepsTheZoom()
    {
        // While a stream reloads mpv knows no aspect; a resize then must not unzoom.
        ZoomView v;
        v.zoomTo(QRectF(320, 180, 320, 180), kWide, k169);
        v.clamp(QSizeF(1920, 1080), 0.0);
        QCOMPARE(v.factor(), 4.0);
        QVERIFY(near(v.center(), QPointF(0.375, 0.375)));
    }

    /// With detailed logging on, mpv's informational and verbose messages
    /// reach the log too. They are not warnings and must not be filed or
    /// counted as ones: hundreds a minute buried the real warnings, and the
    /// ones that mention decoding raised a "WEAK SIGNAL" badge.
    void mpvChatterIsNotAWarning()
    {
        QStandardPaths::setTestModeEnabled(true);
        leolink::Log::setDebugEnabled(true);
        leolink::Log::start();
        QStringList lines;
        auto c = connect(&leolink::Log::instance(), &leolink::Log::lineWritten, this,
                         [&lines](const QString &line) { lines << line; },
                         Qt::DirectConnection);
        VideoTile tile(camera(QStringLiteral("rtsp")), QStringLiteral("no"), true);
        for (int i = 0; i < 5; ++i)
            emit tile.m_surface->logMessage(QStringLiteral("[vd] Using software decoding."), false);
        emit tile.m_surface->logMessage(QStringLiteral("[ffmpeg/video] h264: corrupt input"), true);
        disconnect(c);
        leolink::Log::stop();
        leolink::Log::setDebugEnabled(false);

        // Only mpv's lines: the tile logs its own as it starts.
        lines = lines.filter(QRegularExpression(QStringLiteral("\\[(vd|ffmpeg/video)\\]")));
        QCOMPARE(lines.size(), 6);
        for (int i = 0; i < 5; ++i)
            QVERIFY2(lines[i].contains(QLatin1String(" DEBUG ")), qPrintable(lines[i]));
        QVERIFY2(lines[5].contains(QLatin1String(" WARN ")), qPrintable(lines[5]));
        QCOMPARE(tile.m_errorsThisWindow, 1);
    }

    void zoomPlaysTheMainStream()
    {
        VideoTile tile(camera(QStringLiteral("rtsp")), QString(), true);
        QVERIFY(tile.playbackUrl().endsWith(QLatin1String("_sub")));
        tile.m_zoom.zoomBy(2.0, QPointF(10, 10), kWide, k169);
        tile.applyZoom();
        QVERIFY(tile.playbackUrl().endsWith(QLatin1String("_main")));
        QCOMPARE(tile.shownConfig().stream, QStringLiteral("main"));

        // Back a while after zooming out, not at once.
        tile.m_zoomStreamTimer->setInterval(100);
        tile.m_zoom.reset();
        tile.applyZoom();
        QVERIFY(tile.playbackUrl().endsWith(QLatin1String("_main")));
        QTRY_VERIFY(tile.playbackUrl().endsWith(QLatin1String("_sub")));

        // Zooming back in before then keeps it.
        tile.m_zoom.zoomBy(2.0, QPointF(10, 10), kWide, k169);
        tile.applyZoom();
        tile.m_zoom.reset();
        tile.applyZoom();
        tile.m_zoom.zoomBy(2.0, QPointF(10, 10), kWide, k169);
        tile.applyZoom();
        QTest::qWait(300);
        QVERIFY(tile.playbackUrl().endsWith(QLatin1String("_main")));
    }

    // ── the tile's spinner after a settings change ──────────────────────────

    /// A change that makes the camera rebuild its encoder covers the picture
    /// with "camera is reconfiguring…". It was never taken away again: the
    /// settle check saw frames flowing and stopped, but nothing hid the
    /// spinner, which then sat over live video. And one tick of frames — the
    /// old stream's last few, still in the decoder — counted as back.
    void spinnerGoesOnceFramesFlowAgain()
    {
        VideoTile tile(camera(QStringLiteral("rtsp")), QStringLiteral("no"), true);
        tile.createPlayer();
        tile.m_wantPlayback = true;
        tile.expectDisruption(60);   // long enough that only frames can end it
        tile.m_settleTimer->setInterval(50);
        QVERIFY(!tile.m_spinner->isHidden());
        QVERIFY(tile.m_settling);

        // Nothing yet: still settling, still covered.
        QTest::qWait(200);
        QVERIFY(tile.m_settling);
        QVERIFY(!tile.m_spinner->isHidden());

        // One tick's worth of frames: the decoder's leftovers, not the camera.
        tile.m_surface->m_decodedFrames += 3;
        QTest::qWait(80);
        QTest::qWait(150);   // and then nothing more
        QVERIFY(tile.m_settling);
        QVERIFY(!tile.m_spinner->isHidden());

        // Frames on tick after tick: back, and the spinner goes.
        for (int i = 0; i < 6 && tile.m_settling; ++i) {
            tile.m_surface->m_decodedFrames += 3;
            QTest::qWait(60);
        }
        QVERIFY(!tile.m_settling);
        QVERIFY(tile.m_spinner->isHidden());
        // Ended by the frames, with time to spare — not by running out.
        QVERIFY2(tile.m_settleSecondsLeft > 10,
                 qPrintable(QString::number(tile.m_settleSecondsLeft)));
    }

    /// Run out of time without the camera coming back, the spinner goes too:
    /// the watchdog takes over, and its own messages need to be seen.
    void spinnerGoesWhenSettlingRunsOut()
    {
        VideoTile tile(camera(QStringLiteral("rtsp")), QStringLiteral("no"), true);
        tile.createPlayer();
        tile.m_wantPlayback = true;
        tile.expectDisruption(4);
        tile.m_settleTimer->setInterval(30);
        QTRY_VERIFY_WITH_TIMEOUT(!tile.m_settling, 2000);
        QVERIFY(tile.m_spinner->isHidden());
    }

    /// Every show of a tile loaded its stream afresh. Leaving one camera's
    /// full screen shows all the others again, as does restoring the window:
    /// each reconnected, a new session apiece on cameras that allow a few.
    /// The first show starts playback; later ones leave it running, and a
    /// real restart still starts it again.
    void showingATileAgainDoesNotReload()
    {
        VideoTile tile(camera(QStringLiteral("rtsp")), QStringLiteral("no"), true);
        tile.start();
        QVERIFY(!tile.m_playbackBegun);   // not on screen yet
        tile.show();
        QVERIFY(tile.m_playbackBegun);

        // beginPlayback() resets the stall count: a marker for "loaded again".
        tile.m_stalledChecks = 5;
        tile.hide();
        tile.show();
        QCOMPARE(tile.m_stalledChecks, 5);

        tile.restart();
        QCOMPARE(tile.m_stalledChecks, 0);
        tile.stop();
    }

    /// A Baichuan tile's address is the relay's, and exists only while the
    /// relay serves. With the camera away, the end of the stream reloaded the
    /// empty address, which failed at once and ended the stream again: twice
    /// a second, a log line each time, for as long as the camera was gone.
    /// Now the tile waits for the relay to say it is serving again.
    void aTileWithNoRelayWaitsInsteadOfReloading()
    {
        VideoTile tile(camera(QStringLiteral("baichuan")), QStringLiteral("no"), true);
        tile.start();
        QVERIFY(tile.m_baichuanUrl.isEmpty());   // TEST-NET: never serves
        for (int i = 0; i < 3; ++i) {
            emit tile.m_surface->endOfFile(QStringLiteral("error"));
            QCOMPARE(tile.m_statusText, tile.tr("connecting over Baichuan…"));
        }

        // Nor does the stall watchdog reload it, or count the wait towards
        // giving up on Baichuan.
        QSignalSpy gaveUp(&tile, &VideoTile::transportFailed);
        QSignalSpy reachable(&tile, &VideoTile::reachableChanged);
        for (int i = 0; i < 5 * 4; ++i)
            tile.checkAlive();
        QCOMPARE(tile.m_reconnectAttempts, 0);
        QCOMPARE(gaveUp.count(), 0);
        QCOMPARE(tile.m_statusText, tile.tr("connecting over Baichuan…"));
        // Told once that it cannot be reached, and once that it can again.
        QCOMPARE(reachable.count(), 1);
        QCOMPARE(reachable.last().at(1).toBool(), false);
        tile.m_lastFrameCount = 12345;   // as if pictures had come since
        tile.checkAlive();
        QCOMPARE(reachable.count(), 2);
        QCOMPARE(reachable.last().at(1).toBool(), true);
        tile.stop();
    }

    /// A sub stream is decoded on one thread: the default, one per core and
    /// one more, held each picture back a frame per extra thread and kept
    /// pictures of its own in each. A main stream — the zoom's included —
    /// and a custom address still get the threads.
    void subStreamsDecodeOnOneThread()
    {
        // Read back once mpv is initialised, which offscreen it never is by
        // itself: set before then, an option is kept and applies from then.
        const auto threads = [](VideoTile &tile) {
            if (!tile.m_surface->m_initialized) {
                mpv_initialize(tile.m_surface->m_mpv);
                tile.m_surface->m_initialized = true;
            }
            char *value = mpv_get_property_string(tile.m_surface->m_mpv, "vd-lavc-threads");
            const QString out = QString::fromUtf8(value);
            mpv_free(value);
            return out;
        };
        VideoTile tile(camera(QStringLiteral("rtsp")), QStringLiteral("no"), true);
        tile.createPlayer();
        tile.load(tile.playbackUrl());
        QCOMPARE(threads(tile), QStringLiteral("1"));
        tile.m_zoom.zoomBy(2.0, QPointF(10, 10), kWide, k169);
        tile.applyZoom();
        QCOMPARE(tile.shownConfig().stream, QStringLiteral("main"));
        tile.load(tile.playbackUrl());
        QCOMPARE(threads(tile), QStringLiteral("0"));

        CameraConfig own = camera(QStringLiteral("custom"));
        own.customUrl = QStringLiteral("rtsp://192.0.2.1/own");
        VideoTile custom(own, QStringLiteral("no"), true);
        custom.createPlayer();
        custom.load(custom.playbackUrl());
        QCOMPARE(threads(custom), QStringLiteral("0"));
    }

    /// A camera that is away (power, network, a reboot) was reloaded every
    /// 15 s for as long as it stayed away, with a turning ring over it: a
    /// decoder, 25 repaints a second and about 10 MB the C library kept per
    /// failed open, all night for a camera switched off. After a few quick
    /// tries the tile now stops the player, shows a still card and knocks on
    /// the camera's port after 30 s, then 1, 2 and at most 5 minutes.
    void backoffSpreadsOut()
    {
        QCOMPARE(VideoTile::backoffSeconds(0), 30);
        QCOMPARE(VideoTile::backoffSeconds(1), 60);
        QCOMPARE(VideoTile::backoffSeconds(2), 120);
        QCOMPARE(VideoTile::backoffSeconds(3), 300);
        QCOMPARE(VideoTile::backoffSeconds(9), 300);
    }

    void aCameraThatStaysAwayIsLeftAlone()
    {
        VideoTile tile(camera(QStringLiteral("rtsp")), QStringLiteral("no"), true);
        QSignalSpy reachable(&tile, &VideoTile::reachableChanged);
        tile.start();
        tile.m_watchdog->start();
        // Three quick reloads, a stall period (five checks) each.
        for (int i = 0; i < 5 * 3; ++i)
            tile.checkAlive();
        QCOMPARE(tile.m_reconnectAttempts, 3);
        QVERIFY(!tile.m_offline);

        for (int i = 0; i < 5; ++i)
            tile.checkAlive();
        QVERIFY(tile.m_offline);
        QVERIFY(!tile.m_watchdog->isActive());
        QVERIFY(tile.m_probeTimer->isActive());
        // 30 s, give or take a fifth.
        QVERIFY2(tile.m_probeTimer->interval() >= 24000 &&
                     tile.m_probeTimer->interval() <= 36000,
                 qPrintable(QString::number(tile.m_probeTimer->interval())));
        QVERIFY(!tile.m_spinner->isAnimated());
        QCOMPARE(tile.m_spinner->text(), tile.m_statusText);

        // Nothing more is reloaded while it waits.
        for (int i = 0; i < 5 * 4; ++i)
            tile.checkAlive();
        QCOMPARE(tile.m_reconnectAttempts, 4);

        // Said once, whatever the port answers, and again only with pictures.
        QCOMPARE(reachable.count(), 1);
        QCOMPARE(reachable.last().at(1).toBool(), false);
        tile.leaveOffline();
        tile.goOffline(QStringLiteral("still nothing"));
        QCOMPARE(reachable.count(), 1);
        tile.leaveOffline();
        for (int i = 0; i < 2; ++i) {
            ++tile.m_surface->m_decodedFrames;
            tile.checkAlive();
        }
        QCOMPARE(reachable.count(), 2);
        QCOMPARE(reachable.last().at(1).toBool(), true);
        tile.goOffline(QStringLiteral("gone"));
        QCOMPARE(reachable.count(), 3);

        tile.stop();
        QVERIFY(!tile.m_offline);
        QVERIFY(!tile.m_probeTimer->isActive());
        QVERIFY(tile.m_spinner->isAnimated());
    }

    /// An address that refuses fails the open within milliseconds and ends the
    /// stream; each end reloaded after a second and a half, for ever, and ends
    /// faster than that each queued a reload of their own.
    void opensThatFailAtOnceCountAsTries()
    {
        VideoTile tile(camera(QStringLiteral("rtsp")), QStringLiteral("no"), true);
        tile.start();
        for (int i = 0; i < 3; ++i) {
            emit tile.m_surface->endOfFile(QStringLiteral("error"));
            QVERIFY(tile.m_reloadTimer->isActive());
        }
        QVERIFY(!tile.m_offline);
        emit tile.m_surface->endOfFile(QStringLiteral("error"));
        QVERIFY(tile.m_offline);
        QVERIFY(!tile.m_reloadTimer->isActive());
        tile.stop();
    }

    /// Without the camera's capabilities the automatic choice falls back to
    /// RTSP whatever failed, so "trying the next transport" tried RTSP again,
    /// round and round, never stopping.
    void theSameTransportIsGivenUpOnOnce()
    {
        VideoTile tile(camera(QStringLiteral("auto")), QStringLiteral("no"), true);
        QSignalSpy gaveUp(&tile, &VideoTile::transportFailed);
        tile.start();
        for (int i = 0; i < 5 * 3; ++i)
            tile.checkAlive();
        QCOMPARE(gaveUp.count(), 1);
        QVERIFY(!tile.m_offline);
        for (int i = 0; i < 5 * 3; ++i)
            tile.checkAlive();
        QCOMPARE(gaveUp.count(), 1);
        QVERIFY(tile.m_offline);
        tile.stop();
    }

    /// A tile that has had pictures is started again (another stream chosen),
    /// and the new stream shows nothing. The player is kept, so its count
    /// already stood at the old stream's pictures: taken for new ones, they
    /// kept the tile from moving on, and it called the camera away instead.
    void aRestartedTileThatShowsNothingStillFallsBack()
    {
        VideoTile tile(camera(QStringLiteral("auto")), QStringLiteral("no"), true);
        QSignalSpy gaveUp(&tile, &VideoTile::transportFailed);
        tile.start();
        tile.beginPlayback();
        tile.m_surface->m_decodedFrames += 176;
        tile.checkAlive();
        QVERIFY(tile.m_everDecoded);

        tile.restart();
        if (!tile.m_playbackBegun)
            tile.beginPlayback();   // not on screen: start() only asks for it
        for (int i = 0; i < 5 * 3; ++i)
            tile.checkAlive();
        QCOMPARE(gaveUp.count(), 1);
        QVERIFY(!tile.m_offline);
        tile.stop();
    }

    /// Zoomed in, the main stream is taken and shows nothing: back to the sub
    /// stream, still zoomed in, though the sub stream had pictures before.
    void aZoomedTileWhoseMainStreamShowsNothingGoesBack()
    {
        VideoTile tile(camera(QStringLiteral("rtsp")), QStringLiteral("no"), true);
        tile.start();
        tile.beginPlayback();
        tile.m_surface->m_decodedFrames += 69;
        tile.checkAlive();
        tile.m_zoom.zoomBy(2.0, QPointF(10, 10), kWide, k169);
        tile.applyZoom();
        if (!tile.m_playbackBegun)
            tile.beginPlayback();
        QVERIFY(tile.playbackUrl().endsWith(QLatin1String("_main")));
        for (int i = 0; i < 5; ++i)
            tile.checkAlive();
        QVERIFY(tile.m_zoomStreamFailed);
        QVERIFY(tile.playbackUrl().endsWith(QLatin1String("_sub")));
        QVERIFY(!tile.m_offline);
        QVERIFY(tile.m_zoom.isZoomed());
        tile.stop();
    }

    /// A stream that is refused at once never reaches the watchdog's count,
    /// and still has to move on to the next transport.
    void aRefusedStreamStillFallsBack()
    {
        VideoTile tile(camera(QStringLiteral("auto")), QStringLiteral("no"), true);
        QSignalSpy gaveUp(&tile, &VideoTile::transportFailed);
        tile.start();
        for (int i = 0; i < 3; ++i)
            emit tile.m_surface->endOfFile(QStringLiteral("error"));
        QCOMPARE(gaveUp.count(), 1);
        QVERIFY(!tile.m_offline);
        tile.stop();
    }

    /// The port is what is tried: no answer, the next wait is longer; an
    /// answer, the stream is loaded and watched again.
    void theCamerasPortDecidesWhenToLoadAgain()
    {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        const quint16 port = server.serverPort();
        CameraConfig own = camera(QStringLiteral("custom"));
        own.customUrl = QStringLiteral("rtsp://127.0.0.1:%1/own").arg(port);

        VideoTile tile(own, QStringLiteral("no"), true);
        tile.start();
        for (int i = 0; i < 4; ++i)
            emit tile.m_surface->endOfFile(QStringLiteral("error"));
        QVERIFY(tile.m_offline);
        QCOMPARE(tile.m_offlineStep, 1);

        // Refused: still away, and the next wait is the minute.
        server.close();
        tile.m_probeTimer->stop();
        tile.probe();
        QTRY_VERIFY(!tile.m_probe);
        QVERIFY(tile.m_offline);
        QCOMPARE(tile.m_offlineStep, 2);
        QVERIFY(tile.m_probeTimer->interval() >= 48000 &&
                tile.m_probeTimer->interval() <= 72000);

        // Answered: loaded and watched again, ring turning.
        QVERIFY(server.listen(QHostAddress::LocalHost, port));
        tile.m_probeTimer->stop();
        tile.probe();
        QTRY_VERIFY(!tile.m_offline);
        QVERIFY(tile.m_watchdog->isActive());
        QVERIFY(tile.m_spinner->isAnimated());
        // One more failed open and it is away again, with the longer wait.
        emit tile.m_surface->endOfFile(QStringLiteral("error"));
        QVERIFY(tile.m_offline);
        QCOMPARE(tile.m_offlineStep, 3);
        tile.stop();
    }

    /// Zoomed in, and the picture goes (the main stream refused, the camera
    /// away): the wheel did nothing without a picture's shape to work with,
    /// and only the button on the tile went back to the whole picture.
    void theWheelZoomsOutWithNoPicture()
    {
        VideoTile tile(camera(QStringLiteral("rtsp")), QStringLiteral("no"), true);
        tile.resize(kWide.toSize());
        tile.m_lastAspect = 16.0 / 9.0;   // it had a picture once
        tile.m_zoom.zoomBy(4.0, QPointF(10, 10), QSizeF(tile.m_surface->size()), 16.0 / 9.0);
        QVERIFY(tile.m_zoom.isZoomed());
        QCOMPARE(tile.m_surface->videoAspect(), 0.0);   // none now
        const QPointF middle = QRectF(tile.m_surface->geometry()).center();
        for (int i = 0; i < 20 && tile.m_zoom.isZoomed(); ++i) {
            QWheelEvent out(middle, tile.mapToGlobal(middle), QPoint(), QPoint(0, -120), Qt::NoButton,
                            Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(&tile, &out);
        }
        QVERIFY(!tile.m_zoom.isZoomed());
    }

    void zoomKeepsStreamsItCannotSwitch()
    {
        CameraConfig own = camera(QStringLiteral("custom"));
        own.customUrl = QStringLiteral("rtsp://192.0.2.1/own");
        VideoTile custom(own, QString(), true);
        custom.m_zoom.zoomBy(2.0, QPointF(10, 10), kWide, k169);
        custom.applyZoom();
        QCOMPARE(custom.playbackUrl(), own.customUrl);

        CameraConfig main = camera(QStringLiteral("rtsp"));
        main.stream = QStringLiteral("main");
        VideoTile already(main, QString(), true);
        already.m_zoom.zoomBy(2.0, QPointF(10, 10), kWide, k169);
        already.applyZoom();
        QVERIFY(!already.m_zoomStream);

        // A main stream that showed nothing isn't asked for again.
        VideoTile failing(camera(QStringLiteral("rtsp")), QString(), true);
        failing.m_zoomStreamFailed = true;
        failing.m_zoom.zoomBy(2.0, QPointF(10, 10), kWide, k169);
        failing.applyZoom();
        QVERIFY(failing.playbackUrl().endsWith(QLatin1String("_sub")));
    }

    /// In the grid the volume comes out of its button; full screen has it in
    /// the strip.
    void theVolumeSliderIsInTheStripOnlyFullScreen()
    {
        VideoTile tile(camera(QStringLiteral("rtsp")), QString(), true);
        QVERIFY(!tile.m_strip->isAncestorOf(tile.m_volumeSlider));
        tile.setImmersive(true);
        QVERIFY(tile.m_strip->isAncestorOf(tile.m_volumeSlider));
        QVERIFY(!tile.m_volumeSlider->isHidden());
        tile.setImmersive(false);
        QVERIFY(!tile.m_strip->isAncestorOf(tile.m_volumeSlider));
        QVERIFY(tile.isAncestorOf(tile.m_volumeSlider));
    }

    /// Needs a display and GL, so not under ctest: run this binary on xcb or Wayland.
    void dragWheelAndBack()
    {
        if (QGuiApplication::platformName() == QLatin1String("offscreen"))
            QSKIP("needs a display");
        const QString video = quarters();
        if (video.isEmpty())
            QSKIP("ffmpeg cannot make the test video");

        CameraConfig c = camera(QStringLiteral("custom"));
        c.customUrl = video;
        VideoTile tile(c, QStringLiteral("no"), true);
        tile.resize(800, 520);
        tile.show();
        tile.start();
        leolink::MpvWidget *surface = tile.m_surface;
        QTRY_VERIFY_WITH_TIMEOUT(surface->videoAspect() > 0, 15000);
        QTRY_VERIFY_WITH_TIMEOUT(surface->renderedFrames() > 5, 15000);

        const QPoint origin = surface->geometry().topLeft();
        const QSizeF size(surface->size());
        const QRectF frame = tile.m_zoom.frameRect(size, surface->videoAspect());
        const auto at = [&](double fx, double fy) {
            return QPointF(frame.left() + fx * frame.width(), frame.top() + fy * frame.height());
        };
        const auto shown = [&](double fx, double fy) {
            const quint64 drawn = surface->renderedFrames();
            if (!QTest::qWaitFor([&] { return surface->renderedFrames() > drawn + 2; }, 5000))
                return qRgb(1, 1, 1);   // nothing new drawn
            const QImage image = surface->grabRendered();
            const qreal ratio = image.width() / size.width();
            return colourAt(image, at(fx, fy) * ratio);
        };
        const QRgb red = qRgb(255, 0, 0), green = qRgb(0, 255, 0), blue = qRgb(0, 0, 255),
                   yellow = qRgb(255, 255, 0);
        QCOMPARE(shown(0.25, 0.25), red);
        QCOMPARE(shown(0.75, 0.75), yellow);

        // Drag over the top left quarter: it fills the picture.
        QTest::mousePress(&tile, Qt::LeftButton, {}, origin + at(0.02, 0.02).toPoint());
        QTest::mouseMove(&tile, origin + at(0.25, 0.25).toPoint());
        QTest::mouseRelease(&tile, Qt::LeftButton, {}, origin + at(0.48, 0.48).toPoint());
        QVERIFY(tile.m_zoom.isZoomed());
        QVERIFY(tile.m_zoomButton->isVisible());
        for (const QPointF p : {QPointF(0.1, 0.1), QPointF(0.9, 0.1), QPointF(0.1, 0.9), QPointF(0.9, 0.9)})
            QCOMPARE(shown(p.x(), p.y()), red);

        // A reload, as switching streams does, keeps the zoom.
        tile.restart();
        QTRY_VERIFY_WITH_TIMEOUT(surface->videoAspect() > 0, 15000);
        QTest::qWait(500);
        QCOMPARE(shown(0.9, 0.9), red);

        // Dragging a zoomed picture moves it: pulled up and left, the far quarter comes in.
        const QPointF from = origin + at(0.9, 0.9);
        QTest::mousePress(&tile, Qt::LeftButton, {}, from.toPoint());
        QTest::mouseMove(&tile, (from - QPointF(frame.width() * 0.8, frame.height() * 0.8)).toPoint());
        QTest::mouseRelease(&tile, Qt::LeftButton, {},
                            (from - QPointF(frame.width() * 0.8, frame.height() * 0.8)).toPoint());
        QCOMPARE(shown(0.9, 0.9), yellow);

        // Back to the whole picture.
        QTest::mouseClick(tile.m_zoomButton, Qt::LeftButton);
        QVERIFY(!tile.m_zoom.isZoomed());
        QCOMPARE(shown(0.25, 0.25), red);
        QCOMPARE(shown(0.75, 0.25), green);
        QCOMPARE(shown(0.25, 0.75), blue);
        QCOMPARE(shown(0.75, 0.75), yellow);

        // The wheel zooms at the pointer: over the blue quarter, blue stays under it.
        const QPointF over = origin + at(0.3, 0.8);
        for (int i = 0; i < 6; ++i) {
            QWheelEvent wheel(over, tile.mapToGlobal(over), QPoint(), QPoint(0, 120), Qt::NoButton,
                              Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(&tile, &wheel);
        }
        QVERIFY(tile.m_zoom.factor() > 3.0);
        QCOMPARE(shown(0.3, 0.8), blue);
        QCOMPARE(shown(0.05, 0.05), blue);
    }

    /// The strip's buttons and the PTZ pad's arrows show an icon or a glyph
    /// and nothing else: a screen reader announced them as "button", or by an
    /// emoji's name. Each now carries its tooltip as its accessible name, and
    /// keeps it in step.
    void stripButtonsHaveAccessibleNames()
    {
        VideoTile tile(camera(QStringLiteral("rtsp")), QStringLiteral("no"), true);
        const auto buttons = tile.findChildren<QToolButton *>();
        QVERIFY(!buttons.isEmpty());
        for (QToolButton *b : buttons) {
            if (b->toolTip().isEmpty())
                continue;
            QVERIFY2(b->accessibleName() == b->toolTip(), qPrintable(b->toolTip()));
        }
        tile.m_muteButton->click();
        QCOMPARE(tile.m_muteButton->accessibleName(), tile.m_muteButton->toolTip());
        tile.setRecording(true);
        QCOMPARE(tile.m_recordButton->accessibleName(), QStringLiteral("Stop recording"));
    }
};

QTEST_MAIN(TestZoom)
#include "tst_zoom.moc"
