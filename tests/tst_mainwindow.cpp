// What the main window does with recordings and clients when settings change.

#include <clocale>

#include <QAbstractButton>
#include <QCheckBox>
#include <QDialog>
#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QGuiApplication>
#include <QGridLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QScopeGuard>
#include <QSet>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolButton>

#include "TestTime.h"
#include "EventLog.h"
#include "Log.h"
#include "MainWindow.h"
#include "MotionDetector.h"
#include "MpvWidget.h"
#include "Recorder.h"
#include "ReolinkClient.h"
#include "SettingsDialog.h"
#include "TalkSession.h"
#include "VideoTile.h"

using leolink::CameraConfig;
using leolink::Config;
using leolink::MainWindow;
using leolink::Recorder;
using leolink::ReolinkClient;

class TestMainWindow : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    /// Accepts and says nothing: ffmpeg stays connected, recording, until stopped.
    QTcpServer m_silent;

    void writeConfig(bool enabled = true, bool recordOnMotion = false,
                     const QString &url = QString())
    {
        QJsonArray cameras;
        for (const QString &id : {QStringLiteral("a"), QStringLiteral("b")}) {
            cameras.append(QJsonObject{
                {QStringLiteral("id"), id},
                {QStringLiteral("name"), id},
                {QStringLiteral("host"), QStringLiteral("127.0.0.1")},
                {QStringLiteral("enabled"), enabled},
                {QStringLiteral("transport"), QStringLiteral("custom")},
                {QStringLiteral("customUrl"),
                 url.isEmpty() ? QStringLiteral("tcp://127.0.0.1:%1").arg(m_silent.serverPort())
                               : url},
                {QStringLiteral("motionSource"), QStringLiteral("off")},
                {QStringLiteral("recordOnMotion"), recordOnMotion},
                {QStringLiteral("recordTrailingSeconds"), 0},
            });
        }
        QFile f(qEnvironmentVariable("LEOLINK_CONFIG"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QJsonDocument(QJsonObject{{QStringLiteral("cameras"), cameras},
                                          {QStringLiteral("recordDir"), m_dir.filePath(QStringLiteral("rec"))}})
                    .toJson());
    }

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QVERIFY(m_dir.isValid());
        qputenv("LEOLINK_CONFIG", m_dir.filePath(QStringLiteral("config.json")).toUtf8());
        QVERIFY(m_silent.listen(QHostAddress::LocalHost));
        std::setlocale(LC_NUMERIC, "C");   // libmpv refuses anything else
    }

    /// Needs a display and GL, so not under ctest: run this binary on xcb or Wayland.
    void togglingTheFrameKeepsThePicture()
    {
        if (QGuiApplication::platformName() == QLatin1String("offscreen"))
            QSKIP("needs a display");
        const QString video = m_dir.filePath(QStringLiteral("video.mkv"));
        if (QProcess::execute(QStringLiteral("ffmpeg"),
                              {QStringLiteral("-nostdin"), QStringLiteral("-loglevel"), QStringLiteral("error"),
                               QStringLiteral("-y"), QStringLiteral("-f"), QStringLiteral("lavfi"),
                               QStringLiteral("-i"), QStringLiteral("testsrc2=size=320x180:rate=25"),
                               QStringLiteral("-t"), QStringLiteral("60"), QStringLiteral("-c:v"),
                               QStringLiteral("libx264"), QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
                               video}) != 0)
            QSKIP("ffmpeg cannot make the test video");
        writeConfig(true, false, video);
        MainWindow window;
        window.show();
        QTRY_VERIFY_WITH_TIMEOUT(window.m_tiles.contains(QStringLiteral("a")), 10000);
        auto *surface = window.m_tiles.value(QStringLiteral("a"))->findChild<leolink::MpvWidget *>();
        QVERIFY(surface);
        QTRY_VERIFY_WITH_TIMEOUT(surface->renderedFrames() > 10, 20000);

        for (const bool frameless : {true, false}) {
            window.m_config.frameless = frameless;
            window.applyChrome();
            QCOMPARE(bool(window.windowFlags() & Qt::FramelessWindowHint), frameless);
            QTest::qWait(1000);
            const quint64 before = surface->renderedFrames();
            QTRY_VERIFY_WITH_TIMEOUT(surface->renderedFrames() > before + 10, 20000);
            // testsrc2's colour bars, not a blank.
            const QImage picture = surface->grabRendered();
            QVERIFY(!picture.isNull());
            QSet<QRgb> colours;
            for (int x = 0; x < picture.width(); x += 8)
                colours.insert(picture.pixel(x, picture.height() / 2));
            QVERIFY2(colours.size() > 3, qPrintable(QString::number(colours.size())));
        }
    }

    void removingACameraStopsItsRecording()
    {
        if (!leolink::MotionDetector::available())
            QSKIP("no ffmpeg");
        writeConfig();
        MainWindow window;
        QTRY_VERIFY_WITH_TIMEOUT(window.m_tiles.contains(QStringLiteral("a")), 10000);

        window.onRecordToggled(QStringLiteral("a"), true);
        QVERIFY(window.isRecording(QStringLiteral("a")));
        QPointer<Recorder> recorder = window.m_recorders.value(QStringLiteral("a"));

        Config next = window.m_config;
        next.cameras.removeFirst();
        window.applyConfig(next);
        QTRY_VERIFY_WITH_TIMEOUT(!window.m_tiles.contains(QStringLiteral("a")), 10000);
        QVERIFY(!window.m_recorders.contains(QStringLiteral("a")));
        QTRY_VERIFY_WITH_TIMEOUT(recorder.isNull(), 10000);
    }

    /// leolink's own password, changed from Camera settings opened in the
    /// Cameras list, is in the camera and the file at once. Cancelling the
    /// list left the window with the old one: everything kept signing in with
    /// it, and the next save of any setting wrote it back over the new one.
    void aChangedLoginIsKeptWhateverTheListDoes()
    {
        writeConfig();
        MainWindow window;
        const QString a = QStringLiteral("a");
        CameraConfig changed = *window.cameraById(a);
        changed.password = QStringLiteral("the new one");
        ++changed.passwordEpoch;
        changed.name = QStringLiteral("an edit the list may yet cancel");

        window.keepCredentials(changed);
        const CameraConfig *now = window.cameraById(a);
        QVERIFY(now);
        QCOMPARE(now->password, QStringLiteral("the new one"));
        QCOMPARE(now->passwordEpoch, changed.passwordEpoch);
        QCOMPARE(now->name, a);   // only the login
        // Saved again for something else: the new password stays.
        window.applyConfig(window.m_config);
        for (const CameraConfig &c : Config::load().cameras)
            if (c.id == a)
                QCOMPARE(c.password, QStringLiteral("the new one"));
    }

    void motionEndingLeavesAManualRecordingRunning()
    {
        if (!leolink::MotionDetector::available())
            QSKIP("no ffmpeg");
        writeConfig(true, true);
        MainWindow window;
        QTRY_VERIFY_WITH_TIMEOUT(window.m_tiles.contains(QStringLiteral("a")), 10000);
        const QString a = QStringLiteral("a");

        window.onRecordToggled(a, true);
        window.raiseEvent(*window.cameraById(a), QStringLiteral("motion"), QString(), false);
        QTest::qWait(300);
        QVERIFY(window.isRecording(a));
        window.onRecordToggled(a, false);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isRecording(a), 12000);

        window.raiseEvent(*window.cameraById(a), QStringLiteral("motion"), QString(), true);
        QVERIFY(window.isRecording(a));
        window.raiseEvent(*window.cameraById(a), QStringLiteral("motion"), QString(), false);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isRecording(a), 12000);
    }

    void actionsAreToldWhichEvent()
    {
        writeConfig();
        MainWindow window;
        const QString log = m_dir.filePath(QStringLiteral("events"));
        window.m_config.actions.runCommand = true;
        window.m_config.actions.command = QStringLiteral("echo %e %s >> '%1'").arg(log);
        const auto logged = [&log] {
            QFile f(log);
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };
        const CameraConfig &camera = *window.cameraById(QStringLiteral("a"));

        window.raiseEvent(camera, QStringLiteral("sound"), QString(), true);
        QTRY_COMPARE_WITH_TIMEOUT(logged(), QByteArray("sound on\n"), 5000);
        window.raiseEvent(camera, QStringLiteral("sound"), QString(), false);
        QTRY_COMPARE_WITH_TIMEOUT(logged(), QByteArray("sound on\nsound off\n"), 5000);
        window.raiseEvent(camera, QStringLiteral("motion"), QString(), true);
        QTRY_COMPARE_WITH_TIMEOUT(logged(), QByteArray("sound on\nsound off\nmotion on\n"), 5000);
    }

    /// The camera's own motion, leolink's local detection and sound overlap.
    /// Each source's "off" used to end everything: sound going quiet cleared
    /// the motion badge, and local detection ending reported motion over and
    /// stopped the recording while the camera still saw motion. Now motion
    /// ends with the last of its sources, sound with sound, and the recording
    /// with the last of all.
    void overlappingSourcesEndTogether()
    {
        if (!leolink::MotionDetector::available())
            QSKIP("no ffmpeg");
        writeConfig(true, true);
        MainWindow window;
        QTRY_VERIFY_WITH_TIMEOUT(window.m_tiles.contains(QStringLiteral("a")), 10000);
        const QString a = QStringLiteral("a");
        const QString log = m_dir.filePath(QStringLiteral("overlap"));
        QFile::remove(log);
        window.m_config.actions.runCommand = true;
        window.m_config.actions.command = QStringLiteral("echo %e %s >> '%1'").arg(log);
        const auto logged = [&log] {
            QFile f(log);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).trimmed()
                                                     .split(QLatin1Char('\n'))
                                               : QStringList();
        };
        const auto settle = [] { QTest::qWait(400); };

        window.onEventSource(a, QStringLiteral("camera"), true);
        window.onEventSource(a, QStringLiteral("local"), true);
        window.onEventSource(a, QStringLiteral("sound"), true);
        QTRY_COMPARE_WITH_TIMEOUT(logged(), (QStringList{QStringLiteral("motion on"),
                                                          QStringLiteral("sound on")}),
                                  5000);
        QVERIFY(window.isRecording(a));

        // The camera stops seeing motion; local detection still does.
        window.onEventSource(a, QStringLiteral("camera"), false);
        settle();
        QCOMPARE(logged().size(), 2);
        QVERIFY(window.isRecording(a));

        // Sound ends: only the sound event does.
        window.onEventSource(a, QStringLiteral("sound"), false);
        QTRY_COMPARE_WITH_TIMEOUT(logged().size(), 3, 5000);
        QCOMPARE(logged().last(), QStringLiteral("sound off"));
        settle();
        QVERIFY(window.isRecording(a));

        // The last source ends motion, and the recording with it.
        window.onEventSource(a, QStringLiteral("local"), false);
        QTRY_COMPARE_WITH_TIMEOUT(logged().size(), 4, 5000);
        QCOMPARE(logged().last(), QStringLiteral("motion off"));
        QTRY_VERIFY_WITH_TIMEOUT(!window.isRecording(a), 12000);
        QVERIFY(!window.m_eventSources.contains(a));
    }

    /// What the camera recognised goes with the motion event it belongs to:
    /// one entry, however late or often it is said, and nothing of it left for
    /// the next. The actions run again for it only when asked to.
    void anEventLearnsWhatItWas()
    {
        writeConfig();
        MainWindow window;
        const QString a = QStringLiteral("a");
        const QString person = QStringLiteral("person"), vehicle = QStringLiteral("vehicle");
        window.m_eventLog->clear();
        const QString log = m_dir.filePath(QStringLiteral("kinds"));
        QFile::remove(log);
        window.m_config.actions.runCommand = true;
        window.m_config.actions.command = QStringLiteral("echo %s [%o] >> '%1'").arg(log);
        const auto logged = [&log] {
            QFile f(log);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).trimmed()
                                                     .split(QLatin1Char('\n'), Qt::SkipEmptyParts)
                                               : QStringList();
        };
        const auto camera = [&](bool on) { window.onEventSource(a, QStringLiteral("camera"), on); };

        // After the motion, twice, and then something more.
        camera(true);
        window.onRecognised(a, {person});
        window.onRecognised(a, {person});
        window.onRecognised(a, {person, vehicle});
        auto entries = window.m_eventLog->read(a);
        QCOMPARE(entries.size(), 1);
        QCOMPARE(entries.first().kinds, (QStringList{person, vehicle}));
        QTRY_COMPARE_WITH_TIMEOUT(logged(), QStringList{QStringLiteral("on []")}, 5000);

        // Detection restarts in the middle: still the one event.
        window.beginRestartHold();
        camera(false);
        window.endRestartHold();
        window.onRecognised(a, {person});
        camera(true);
        QCOMPARE(window.m_eventLog->read(a).size(), 1);
        QCOMPARE(window.m_eventLog->read(a).first().kinds, (QStringList{person, vehicle}));

        camera(false);
        QTRY_COMPARE_WITH_TIMEOUT(logged().size(), 2, 5000);
        QCOMPARE(logged().last(), QStringLiteral("off [person,vehicle]"));

        // The next one knows nothing of it.
        camera(true);
        QCOMPARE(window.m_eventLog->read(a).size(), 2);
        QVERIFY(window.m_eventLog->read(a).first().kinds.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(logged().size(), 3, 5000);
        camera(false);
        QTRY_COMPARE_WITH_TIMEOUT(logged().size(), 4, 5000);

        // Said with the motion: in the entry and the actions from the start.
        window.onRecognised(a, {vehicle});
        camera(true);
        QCOMPARE(window.m_eventLog->read(a).first().kinds, QStringList{vehicle});
        QTRY_COMPARE_WITH_TIMEOUT(logged().size(), 5, 5000);
        QCOMPARE(logged().last(), QStringLiteral("on [vehicle]"));

        // Asked to act again: once more, for something new only.
        window.m_config.actions.againWhenRecognised = true;
        window.onRecognised(a, {vehicle, person});
        window.onRecognised(a, {vehicle, person});
        QTRY_COMPARE_WITH_TIMEOUT(logged().size(), 6, 5000);
        QCOMPARE(logged().last(), QStringLiteral("on [vehicle,person]"));
        QTest::qWait(300);
        QCOMPARE(logged().size(), 6);
        camera(false);
        QVERIFY(window.m_recognisedFirst.isEmpty());
        for (const auto &entry : window.m_eventLog->read(a))
            QVERIFY2(entry.end.isValid(), qPrintable(entry.message));

        // The camera taken out of the settings in the middle of one.
        window.m_config.actions.runCommand = false;
        camera(true);
        window.m_config.cameras.removeFirst();
        camera(false);
        QVERIFY(!window.m_eventLog->open(QStringLiteral("motion"), a));
        QVERIFY(window.m_eventLog->read(a).first().end.isValid());
        window.m_eventLog->clear();
    }

    /// Two cameras with the same name — or "Front Door" and "Front/Door",
    /// which spelled the same once made safe for a path — wrote the same
    /// recording file and pruned one archive folder between them, and ffmpeg
    /// overwrote without asking. Names now carry the camera's id, a second
    /// recording in the same second gets its own number, and an archive
    /// folder from before moves to the new name when it was one camera's.
    void camerasDoNotShareFiles()
    {
        writeConfig();
        MainWindow window;
        CameraConfig &a = window.m_config.cameras[0];
        CameraConfig &b = window.m_config.cameras[1];
        a.name = QStringLiteral("Front Door");
        b.name = QStringLiteral("Front/Door");

        QVERIFY(window.recordingPathFor(a) != window.recordingPathFor(b));
        QVERIFY(window.continuousDirFor(a) != window.continuousDirFor(b));

        // The same camera twice within a second.
        const QString first = window.recordingPathFor(a);
        QFile taken(first);
        QVERIFY(taken.open(QIODevice::WriteOnly));
        taken.close();
        const QString second = window.recordingPathFor(a);
        QVERIFY2(second != first, qPrintable(second));
        QVERIFY(!QFileInfo::exists(second));
        QFile::remove(first);

        // A recording the buffer will cut at the end of an event has its name
        // from the start, and no file yet; a manual one beside it is not
        // given the same name.
        const QString reserved = window.recordingPathFor(a);
        window.m_bufferedPath.insert(a.id, reserved);
        QVERIFY(window.recordingPathFor(a) != reserved);
        window.m_bufferedPath.remove(a.id);

        // An archive folder from before: one camera's is moved over...
        const QString root = window.m_config.effectiveRecordDir() + QStringLiteral("/continuous/");
        b.name = QStringLiteral("Garage");
        QVERIFY(QDir().mkpath(root + QStringLiteral("Garage")));
        window.adoptOldContinuousDir(b);
        QVERIFY(QFileInfo(window.continuousDirFor(b)).isDir());
        QVERIFY(!QFileInfo::exists(root + QStringLiteral("Garage")));

        // ...one that two cameras of the same name shared is not moved. Nothing
        // writes to it any more, so it is pruned here: a segment goes once the
        // longer of the two retentions has passed since it ended, and the
        // folder goes once it is empty.
        b.name = a.name;
        a.continuousRetentionHours = 2;
        b.continuousRetentionHours = 10;
        QVERIFY(QDir().mkpath(root + QStringLiteral("Front_Door")));
        const QDateTime now = QDateTime::currentDateTime();
        const auto segment = [&](const QString &name, qint64 ageHours) {
            const QString path = root + QStringLiteral("Front_Door/") + name;
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly))
                return QString();
            file.setFileTime(now.addSecs(-ageHours * 3600),
                             QFileDevice::FileModificationTime);
            return path;
        };
        const QString expired = segment(QStringLiteral("seg-20260101-000000.mkv"), 11);
        const QString kept = segment(QStringLiteral("seg-20260101-010000.mkv"), 5);
        QVERIFY(!expired.isEmpty() && !kept.isEmpty());
        window.adoptOldContinuousDir(a);
        QVERIFY(QFileInfo(root + QStringLiteral("Front_Door")).isDir());
        QVERIFY(!QFileInfo::exists(window.continuousDirFor(a)));
        QVERIFY(!QFileInfo::exists(expired));
        QVERIFY2(QFileInfo::exists(kept), "pruned by the shorter retention");
        QFile keptFile(kept);
        QVERIFY(keptFile.open(QIODevice::Append));
        keptFile.setFileTime(now.addSecs(-11 * 3600), QFileDevice::FileModificationTime);
        keptFile.close();
        window.adoptOldContinuousDir(b);
        QVERIFY(!QFileInfo::exists(root + QStringLiteral("Front_Door")));

        // A camera named like another's new folder finds that camera's live
        // archive where its own old one would be, and leaves it.
        b.name = QStringLiteral("Front Door");
        a.name = QStringLiteral("Garage");
        const QString live = window.continuousDirFor(a);
        QVERIFY(QDir().mkpath(live));
        b.name = QFileInfo(live).fileName();
        window.adoptOldContinuousDir(b);
        QVERIFY(QFileInfo(live).isDir());
    }

    /// A rebuilt grid — hardware decoding or low latency changed — stops
    /// every recorder. An event carried across the rebuild raised nothing
    /// that would start one again, so the rest of it went unrecorded.
    void aCarriedEventRecordsOnAfterARebuild()
    {
        if (!leolink::MotionDetector::available())
            QSKIP("no ffmpeg");
        writeConfig(true, true);
        MainWindow window;
        QTRY_VERIFY_WITH_TIMEOUT(window.m_tiles.contains(QStringLiteral("a")), 10000);
        const QString a = QStringLiteral("a");

        window.onEventSource(a, QStringLiteral("camera"), true);
        QVERIFY(window.isRecording(a));
        for (int i = 0; i < 2; ++i) {
            window.rebuildGrid();
            QVERIFY(window.isRecording(a));
        }
        window.onEventSource(a, QStringLiteral("camera"), false);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isRecording(a), 12000);

        // One stopped by hand mid-event stays stopped through a rebuild.
        window.onEventSource(a, QStringLiteral("camera"), true);
        QVERIFY(window.isRecording(a));
        window.onRecordToggled(a, false);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isRecording(a), 12000);
        window.rebuildGrid();
        QVERIFY(!window.isRecording(a));
    }

    /// Detection restarting — a setting changed, the grid rebuilt — stops
    /// its sources, and stopping reports "off". Each was taken at its word:
    /// the event ended and then began again, actions, still, sound and all.
    /// By default now what is still going on carries on; what ended in the
    /// meantime ends; and what nobody reports again ends after a while.
    /// Config::reportAgainOnRestart brings the old way back.
    void restartingDetectionIsQuietByDefault()
    {
        writeConfig();
        MainWindow window;
        const QString a = QStringLiteral("a");
        const QString log = m_dir.filePath(QStringLiteral("restart"));
        QFile::remove(log);
        window.m_config.actions.runCommand = true;
        window.m_config.actions.command = QStringLiteral("echo %e %s >> '%1'").arg(log);
        window.m_restartHoldMs = 300;
        const auto logged = [&log] {
            QFile f(log);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).trimmed()
                                                     .split(QLatin1Char('\n'), Qt::SkipEmptyParts)
                                               : QStringList();
        };
        const auto restart = [&window, &a](bool stillOn) {
            window.beginRestartHold();
            window.onEventSource(a, QStringLiteral("camera"), false);   // the old one stopping
            window.endRestartHold();
            window.onEventSource(a, QStringLiteral("camera"), stillOn); // the new one's first word
        };

        // Still going on: one event, no "off", no second "on".
        window.onEventSource(a, QStringLiteral("camera"), true);
        QTRY_COMPARE_WITH_TIMEOUT(logged(), QStringList{QStringLiteral("motion on")}, 5000);
        restart(true);
        QTest::qWait(600);
        QCOMPARE(logged(), QStringList{QStringLiteral("motion on")});

        // Ended meanwhile: it ends, once.
        restart(false);
        QTRY_COMPARE_WITH_TIMEOUT(logged().size(), 2, 5000);
        QCOMPARE(logged().last(), QStringLiteral("motion off"));

        // Nobody reports again: it ends when the hold runs out.
        window.onEventSource(a, QStringLiteral("camera"), true);
        QTRY_COMPARE_WITH_TIMEOUT(logged().size(), 3, 5000);
        window.beginRestartHold();
        window.onEventSource(a, QStringLiteral("camera"), false);
        window.endRestartHold();
        QTest::qWait(100);
        QCOMPARE(logged().size(), 3);
        QTRY_COMPARE_WITH_TIMEOUT(logged().size(), 4, 5000);
        QCOMPARE(logged().last(), QStringLiteral("motion off"));

        // Asked for: ended and reported again, as before.
        window.m_config.reportAgainOnRestart = true;
        window.onEventSource(a, QStringLiteral("camera"), true);
        QTRY_COMPARE_WITH_TIMEOUT(logged().size(), 5, 5000);
        restart(true);
        QTRY_COMPARE_WITH_TIMEOUT(logged().size(), 7, 5000);
        QCOMPARE(logged().mid(5), (QStringList{QStringLiteral("motion off"),
                                               QStringLiteral("motion on")}));
    }

    /// The tray menu is outside every window, so an open dialog does not
    /// stop it. Cameras… opened a second settings dialog over the first, and
    /// Quit tore the cameras down beneath it. Now the open one comes forward.
    void trayEntriesWaitForAnOpenDialog()
    {
        writeConfig();
        MainWindow window;
        bool secondOpened = false;
        bool quitStarted = true;
        // A second Cameras dialog, should one open, is noted and closed, so
        // that a failure here is a failure and not a test that hangs.
        QTimer closer;
        connect(&closer, &QTimer::timeout, &window, [&] {
            if (auto *second = qobject_cast<leolink::SettingsDialog *>(
                    QApplication::activeModalWidget())) {
                secondOpened = true;
                second->reject();
            }
        });
        closer.start(50);
        QTimer::singleShot(200, &window, [&] {
            auto *open = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(open);
            window.openSettings();                 // as the tray's "Cameras…"
            window.quitApplication();              // as the tray's "Quit"
            quitStarted = window.m_reallyQuit;
            open->reject();
        });
        QDialog modal(&window);
        modal.setModal(true);
        modal.exec();
        QVERIFY(!secondOpened);
        QVERIFY(!quitStarted);
    }

    void togglingTheFrameLeavesEverythingRunning()
    {
#if QT_VERSION < QT_VERSION_CHECK(6, 10, 0)
        // Qt 6.4 crashes in rhiFlush() showing a GL widget offscreen. 6.10 doesn't.
        if (QGuiApplication::platformName() == QLatin1String("offscreen"))
            QSKIP("needs a display on this Qt");
#endif
        if (!leolink::MotionDetector::available())
            QSKIP("no ffmpeg");
        writeConfig();
        MainWindow window;
        window.show();
        QTRY_VERIFY_WITH_TIMEOUT(window.m_tiles.contains(QStringLiteral("a")), 10000);
        const QString a = QStringLiteral("a");
        leolink::VideoTile *tile = window.m_tiles.value(a);

        window.onRecordToggled(a, true);
        QVERIFY(window.isRecording(a));
        window.m_config.frameless = true;
        window.applyChrome();
        QVERIFY(window.windowFlags() & Qt::FramelessWindowHint);
        QVERIFY(window.isRecording(a));
        QCOMPARE(window.m_tiles.value(a), tile);
    }

    /// The cameras are asked what they offer on worker threads. A window
    /// closed while a slow one was still being asked had the answer posted to
    /// it after it was gone: under load, a crash in the next test.
    void aWindowClosedMidProbeIsNotAnswered()
    {
        QFile f(qEnvironmentVariable("LEOLINK_CONFIG"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QJsonDocument(QJsonObject{
            {QStringLiteral("cameras"), QJsonArray{QJsonObject{
                 {QStringLiteral("id"), QStringLiteral("slow")},
                 {QStringLiteral("name"), QStringLiteral("slow")},
                 // TEST-NET: nothing answers, so every port waits out its time.
                 {QStringLiteral("host"), QStringLiteral("192.0.2.1")},
                 {QStringLiteral("transport"), QStringLiteral("custom")},
                 {QStringLiteral("customUrl"),
                  QStringLiteral("tcp://127.0.0.1:%1").arg(m_silent.serverPort())},
                 {QStringLiteral("motionSource"), QStringLiteral("off")}}}},
            {QStringLiteral("recordDir"), m_dir.filePath(QStringLiteral("rec"))}}).toJson());
        f.close();

        leolink::Log::start();
        leolink::TestTime::setScale(0.1);   // the probe's port window: a tenth
        QStringList answers;
        auto c = connect(&leolink::Log::instance(), &leolink::Log::lineWritten, this,
                         [&answers](const QString &line) {
                             if (line.contains(QLatin1String("[slow]")) &&
                                 line.contains(QLatin1String("answer")))
                                 answers << line;
                         }, Qt::DirectConnection);
        {
            MainWindow window;
            QTest::qWait(200);
        }
        // Longer than the probe's port window, so it finishes meanwhile.
        QTest::qWait(leolink::TestTime::scaled(4000));
        leolink::TestTime::setScale(1);
        disconnect(c);
        leolink::Log::stop();
        QVERIFY2(answers.isEmpty(), qPrintable(answers.join(QLatin1Char('\n'))));
    }

    void firstCameraStartsTheStatusPoll()
    {
        writeConfig(false);
        MainWindow window;
        QTest::qWait(500);
        QVERIFY(!window.m_statusTimer);
        Config next = window.m_config;
        next.cameras[0].enabled = true;
        window.applyConfig(next);
        QTRY_VERIFY_WITH_TIMEOUT(window.m_statusTimer && window.m_statusTimer->isActive(), 10000);
    }

    void aNewPasswordGetsANewStatusClient()
    {
        writeConfig();
        MainWindow window;
        QTRY_VERIFY_WITH_TIMEOUT(window.m_tiles.contains(QStringLiteral("a")), 10000);
        const QString host = QStringLiteral("127.0.0.1");

        window.m_statusClients.insert(host, new ReolinkClient);
        Config renamed = window.m_config;
        renamed.cameras[0].name = QStringLiteral("renamed");
        window.applyConfig(renamed);
        QTest::qWait(500);
        QVERIFY(window.m_statusClients.contains(host));

        Config changed = window.m_config;
        changed.cameras[0].password = QStringLiteral("new");
        window.applyConfig(changed);
        QTRY_VERIFY_WITH_TIMEOUT(!window.m_statusClients.contains(host), 10000);
    }

    // Closing with "Close to tray" on (the default) used to hide the window
    // and send one desktop notification, easy to miss: leolink then seemed
    // gone while it kept running. Now it says so with the window still up,
    // until "Don't show this again" is ticked; Quit leolink quits.
    static QAbstractButton *button(QMessageBox *box, const QString &text)
    {
        for (QAbstractButton *b : box->buttons()) {
            if (b->text() == text)
                return b;
        }
        return nullptr;
    }

    static void withTray(MainWindow &window)
    {
        // No tray on the offscreen platform, and a QSystemTrayIcon made
        // there anyway crashes on Qt 6.4: closing only asks whether one shows.
        window.m_trayShowingForTests = true;
    }

    void closingSaysLeolinkKeepsRunningUntilDismissed()
    {
        // Disabled cameras get no video widget: Qt 6.4 crashes in rhiFlush()
        // showing a GL widget offscreen, and closing needs none.
        writeConfig(false);
        MainWindow window;
        withTray(window);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        // Keep running, not ticked: hidden, and asked again next time.
        window.close();
        QVERIFY(window.m_trayNotice);
        QVERIFY(window.isVisible());   // asked with the window still up
        window.close();                // a second X while asking: one notice
        QVERIFY(window.m_trayNotice);
        button(window.m_trayNotice, QStringLiteral("Keep running"))->click();
        QTRY_VERIFY(!window.isVisible());
        QVERIFY(!window.m_reallyQuit);
        QVERIFY(!window.m_config.trayNoticeDismissed);

        // Ticked: hidden, remembered, saved.
        window.show();
        window.close();
        QVERIFY(window.m_trayNotice);
        window.m_trayNotice->checkBox()->setChecked(true);
        button(window.m_trayNotice, QStringLiteral("Keep running"))->click();
        QTRY_VERIFY(!window.isVisible());
        QVERIFY(window.m_config.trayNoticeDismissed);
        QVERIFY(Config::load().trayNoticeDismissed);

        // From then on closing just hides.
        window.show();
        window.close();
        QVERIFY(!window.m_trayNotice);
        QTRY_VERIFY(!window.isVisible());
        QVERIFY(!window.m_reallyQuit);
    }

    void closingCanQuitInstead()
    {
        // Disabled cameras get no video widget: Qt 6.4 crashes in rhiFlush()
        // showing a GL widget offscreen, and closing needs none.
        writeConfig(false);
        MainWindow window;
        withTray(window);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.close();
        QVERIFY(window.m_trayNotice);
        window.m_trayNotice->checkBox()->setChecked(true);
        button(window.m_trayNotice, QStringLiteral("Quit leolink"))->click();
        QTRY_VERIFY(window.m_reallyQuit);
        QTRY_VERIFY(!window.isVisible());
        // Quitting is not "I know it keeps running": still asked next time.
        QVERIFY(!Config::load().trayNoticeDismissed);
    }

    /// A stream of the user's own address may not come from a Reolink at all:
    /// its host gets no status login until it has answered like one.
    void aCustomAddressIsNotPolledUntilItAnswers()
    {
        writeConfig();
        MainWindow window;
        QTRY_VERIFY_WITH_TIMEOUT(window.m_tiles.contains(QStringLiteral("a")), 10000);
        const QString host = QStringLiteral("127.0.0.1");
        for (CameraConfig &camera : window.m_config.cameras)
            camera.caps = {};
        window.m_statusClients.insert(host, new ReolinkClient);

        window.pollCameraStatus();
        QVERIFY(!window.m_statusClients.contains(host));
        // Nor is it asked about motors or a loudspeaker.
        window.askAboutPtz();
        QVERIFY(window.m_ptzClients.isEmpty());
        window.askAboutSpeakers();
        QVERIFY(window.m_speakerQueue.isEmpty());

        for (CameraConfig &camera : window.m_config.cameras) {
            camera.caps.known = true;
            camera.caps.http = true;
        }
        window.pollCameraStatus();
        QVERIFY(window.m_statusClients.contains(host));
        window.askAboutPtz();
        QVERIFY(!window.m_ptzClients.isEmpty());
    }

    /// Full screen hides the controls once the pointer has rested a while.
    /// The countdown ran from the last move or press, not a release, so a
    /// PTZ arrow held past it hid everything the moment it was let go; and a
    /// pointer resting on the strip or the pad counted as idle, so a click or
    /// two there took the controls away. Repeated: release, then rest.
    /// One camera double-clicked to fill the screen stays the one showing
    /// when a settings dialog closes. Every OK there applies the settings, and
    /// that laid the whole grid out again: all the cameras came back.
    void closingSettingsKeepsTheExpandedCamera()
    {
#if QT_VERSION < QT_VERSION_CHECK(6, 10, 0)
        // Qt 6.4 crashes in rhiFlush() showing a GL widget offscreen. 6.10 doesn't.
        if (QGuiApplication::platformName() == QLatin1String("offscreen"))
            QSKIP("needs a display on this Qt");
#endif
        writeConfig();
        MainWindow window;
        window.show();
        const QString a = QStringLiteral("a"), b = QStringLiteral("b");
        QTRY_VERIFY_WITH_TIMEOUT(window.m_tiles.contains(a) && window.m_tiles.contains(b), 10000);
        window.toggleFullscreenTile(a);
        QTRY_VERIFY(window.m_fullscreen);
        auto expandedAlone = [&] {
            return window.m_fullscreenId == a && window.m_tiles.value(a)->isVisible() &&
                   !window.m_tiles.value(b)->isVisible() &&
                   window.m_grid->indexOf(window.m_tiles.value(b)) < 0;
        };
        QVERIFY(expandedAlone());

        // OK in a dialog with nothing changed, then with a camera renamed.
        window.applyConfig(window.m_config);
        QVERIFY2(expandedAlone(), "the grid came back after an unchanged save");
        Config renamed = window.m_config;
        renamed.cameras[1].name = QStringLiteral("b renamed");
        window.applyConfig(renamed);
        QVERIFY2(expandedAlone(), "the grid came back after a rename");

        // Decoding changed: every player is made again, the same one fills
        // the screen.
        Config decoding = window.m_config;
        decoding.hwdec = decoding.hwdec == QLatin1String("no") ? QStringLiteral("hw")
                                                               : QStringLiteral("no");
        window.applyConfig(decoding);
        QTRY_VERIFY_WITH_TIMEOUT(window.m_tiles.contains(a) && window.m_tiles.contains(b), 10000);
        QVERIFY2(expandedAlone(), "the grid came back after the players were rebuilt");

        // The camera itself removed: back to the grid of what is left.
        Config without = window.m_config;
        without.cameras.removeFirst();
        window.applyConfig(without);
        QTRY_VERIFY_WITH_TIMEOUT(!window.m_tiles.contains(a), 10000);
        QVERIFY(window.m_fullscreenId.isEmpty());
        QVERIFY(window.m_tiles.value(b)->isVisible());
        QVERIFY(window.m_grid->indexOf(window.m_tiles.value(b)) >= 0);
    }

    /// The clock leads to recordings: there once a camera has any, at once
    /// when the first is made, and still there the next time.
    void theClockIsThereOnceThereAreRecordings()
    {
        const auto restore = qScopeGuard([this] {
            QDir(m_dir.filePath(QStringLiteral("rec"))).removeRecursively();
        });
        QDir(m_dir.filePath(QStringLiteral("rec"))).removeRecursively();

        writeConfig();
        const QString a = QStringLiteral("a"), b = QStringLiteral("b");
        const auto clock = [](const MainWindow &window, const QString &id) {
            return !window.m_tiles.value(id)->m_recordingsButton->isHidden();
        };
        {
            MainWindow window;
            QTRY_VERIFY_WITH_TIMEOUT(window.m_tiles.contains(a) && window.m_tiles.contains(b), 10000);
            QTest::qWait(300);   // the look at the disk
            QVERIFY(!clock(window, a) && !clock(window, b));
            window.onRecordToggled(a, true);
            QTRY_VERIFY(clock(window, a));
            QVERIFY(!clock(window, b));
            // The address is silent, so what would be recorded is put there.
            QFile film(window.activeRecording(a));
            QVERIFY(film.open(QIODevice::WriteOnly) && film.write("film") == 4);
            film.close();
            QTest::qWait(1100);   // it is named to the second, and has to have a length
            QVERIFY(film.open(QIODevice::Append) && film.write("film") == 4);
            film.close();
            window.onRecordToggled(a, false);
            QVERIFY(clock(window, a));
        }
        // Started again: found on the disk. And b is to be recorded from now on.
        MainWindow window;
        QTRY_VERIFY_WITH_TIMEOUT(window.m_tiles.contains(a) && window.m_tiles.contains(b), 10000);
        QTRY_VERIFY(clock(window, a));
        QVERIFY(!clock(window, b));
        // Away, it may have a card; back, it says that it has none.
        for (const QString &id : {a, b}) {
            auto *client = window.ptzClient(*window.cameraById(id));
            emit client->cardKnown(true);
            QVERIFY(clock(window, id));
            emit client->cardKnown(false);
            QCOMPARE(clock(window, id), id == a);   // a's are on this computer
        }
        Config next = window.m_config;
        next.cameras[1].recordOnMotion = true;
        window.applyConfig(next);
        QTRY_VERIFY(clock(window, b));
    }

    /// The cameras at the side, and the one chosen beside them in the window.
    void aListInPlaceOfTheGrid()
    {
#if QT_VERSION < QT_VERSION_CHECK(6, 10, 0)
        // Qt 6.4 crashes in rhiFlush() showing a GL widget offscreen. 6.10 doesn't.
        if (QGuiApplication::platformName() == QLatin1String("offscreen"))
            QSKIP("needs a display on this Qt");
#endif
        writeConfig();
        MainWindow window;
        window.show();
        const QString a = QStringLiteral("a"), b = QStringLiteral("b");
        QTRY_VERIFY_WITH_TIMEOUT(window.m_tiles.contains(a) && window.m_tiles.contains(b), 10000);
        const auto alone = [&](const QString &id) {
            const QString other = id == a ? b : a;
            return window.m_tiles.value(id)->isVisible() && !window.m_tiles.value(other)->isVisible();
        };
        const auto grid = [&] {
            return window.m_tiles.value(a)->isVisible() && window.m_tiles.value(b)->isVisible();
        };
        QListWidget *list = window.m_cameraList;
        QVERIFY(!list->isVisible() && grid());   // off unless asked for

        window.m_cameraListAction->trigger();
        QVERIFY(list->isVisible() && !window.isFullScreen());
        QCOMPARE(list->count(), 2);
        QCOMPARE(list->currentRow(), 0);
        QVERIFY(alone(a));
        list->setCurrentRow(1);
        QVERIFY(alone(b));
        QVERIFY(Config::load().cameraList);

        // Settings applied leave it at that camera.
        window.applyConfig(window.m_config);
        QVERIFY(alone(b));
        QCOMPARE(list->currentRow(), 1);

        // A double click fills the screen with it, and another ends that.
        window.toggleFullscreenTile(b);
        QVERIFY(window.m_fullscreen && alone(b) && !list->isVisible());
        window.toggleFullscreenTile(b);
        QVERIFY(!window.m_fullscreen && alone(b) && list->isVisible());
        // By F11 too, where the grid is a double click away.
        window.m_fullScreenAction->trigger();
        QVERIFY(window.m_fullscreen && alone(b));
        window.toggleFullscreenTile(b);
        QVERIFY(window.m_fullscreen && grid());
        window.leaveFullscreen();
        QVERIFY(alone(b) && list->isVisible());

        // What a camera out of sight has to say, and an event leads to it.
        window.onReachable(a, false);
        QVERIFY(list->item(0)->text().contains(QLatin1String("not reachable")));
        window.onReachable(a, true);
        window.onEventSource(a, QStringLiteral("camera"), true);
        QVERIFY(list->item(0)->text().contains(QLatin1String("motion")));
        window.onEventSource(a, QStringLiteral("camera"), false);
        QVERIFY(!list->item(0)->text().contains(QLatin1String("motion")));
        window.onEventSource(a, QStringLiteral("sound"), true);
        QVERIFY(list->item(0)->text().contains(QLatin1String("sound")));
        window.onEventSource(a, QStringLiteral("sound"), false);
        window.raiseForEvent(a);
        QVERIFY(alone(a));
        QCOMPARE(list->currentRow(), 0);
        // Not away from someone who speaks through this one, nor in full screen.
        window.m_tiles.value(a)->m_microphoneLive = true;
        window.raiseForEvent(b);
        QVERIFY(alone(a));
        window.m_tiles.value(a)->m_microphoneLive = false;
        window.toggleFullscreenTile(a);
        window.raiseForEvent(b);
        QVERIFY(window.m_fullscreen && alone(a));
        window.toggleFullscreenTile(a);
        QVERIFY(alone(a));
        QCOMPARE(list->currentRow(), 0);

        // The one shown is removed.
        Config without = window.m_config;
        without.cameras.removeFirst();
        window.applyConfig(without);
        QTRY_VERIFY_WITH_TIMEOUT(!window.m_tiles.contains(a), 10000);
        QCOMPARE(list->count(), 1);
        QVERIFY(window.m_tiles.value(b)->isVisible());

        // And the last one, by its own switch.
        Config none = window.m_config;
        none.cameras.first().enabled = false;
        window.applyConfig(none);
        QTRY_COMPARE_WITH_TIMEOUT(list->count(), 0, 10000);
        window.applyConfig(without);
        QTRY_VERIFY_WITH_TIMEOUT(window.m_tiles.contains(b), 10000);
        QCOMPARE(list->count(), 1);
        QVERIFY(window.m_tiles.value(b)->isVisible());

        window.m_cameraListAction->trigger();
        QVERIFY(!list->isVisible());
        QVERIFY(window.m_fullscreenId.isEmpty());
    }

    /// With the list from the start: a camera that was never shown plays too.
    /// Stills of its events, and whether it can be reached, depend on it.
    void camerasOutOfSightBeginAsWell()
    {
#if QT_VERSION < QT_VERSION_CHECK(6, 10, 0)
        // Qt 6.4 crashes in rhiFlush() showing a GL widget offscreen. 6.10 doesn't.
        if (QGuiApplication::platformName() == QLatin1String("offscreen"))
            QSKIP("needs a display on this Qt");
#endif
        writeConfig();
        Config config = Config::load();
        config.cameraList = true;
        QVERIFY(config.save());
        MainWindow window;
        window.show();
        const QString b = QStringLiteral("b");
        QTRY_VERIFY_WITH_TIMEOUT(window.m_tiles.contains(b), 10000);
        QVERIFY(!window.m_tiles.value(b)->isVisible());
        QTRY_VERIFY(!window.m_tiles.value(b)->isWaiting());
        QVERIFY(!window.m_tiles.value(b)->isVisible());
        // Hidden at first, as in the tray: once it is shown.
        MainWindow later;
        QTRY_VERIFY_WITH_TIMEOUT(later.m_tiles.contains(b), 10000);
        QVERIFY(later.m_tiles.value(b)->isWaiting());
        later.show();
        QTRY_VERIFY(!later.m_tiles.value(b)->isWaiting());
    }

    /// And it plays on as the clock does: a picture nobody takes held the next
    /// one up for 0.2 s, and the camera was minutes behind when it was chosen.
    /// Another address or transport it begins with where it is, too.
    void camerasOutOfSightKeepUp()
    {
#if QT_VERSION < QT_VERSION_CHECK(6, 10, 0)
        // Qt 6.4 crashes in rhiFlush() showing a GL widget offscreen. 6.10 doesn't.
        if (QGuiApplication::platformName() == QLatin1String("offscreen"))
            QSKIP("needs a display on this Qt");
#endif
        const QString video = m_dir.filePath(QStringLiteral("plain.mkv"));
        if (QProcess::execute(QStringLiteral("ffmpeg"),
                              {QStringLiteral("-nostdin"), QStringLiteral("-loglevel"), QStringLiteral("error"),
                               QStringLiteral("-y"), QStringLiteral("-f"), QStringLiteral("lavfi"),
                               QStringLiteral("-i"), QStringLiteral("testsrc2=size=160x90:rate=15"),
                               QStringLiteral("-t"), QStringLiteral("60"), video}) != 0)
            QSKIP("no ffmpeg");
        writeConfig(true, false, video);
        Config config = Config::load();
        config.cameraList = true;
        QVERIFY(config.save());
        MainWindow window;
        window.show();
        const QString b = QStringLiteral("b");
        QTRY_VERIFY_WITH_TIMEOUT(window.m_tiles.contains(b), 10000);
        auto *tile = window.m_tiles.value(b);
        QTRY_VERIFY_WITH_TIMEOUT(tile->findChild<leolink::MpvWidget *>(), 5000);
        auto *player = tile->findChild<leolink::MpvWidget *>();
        if (!QTest::qWaitFor([&] { return player->canPlay(); }, 5000))
            QSKIP("no OpenGL here");
        double at = 0;
        connect(player, &leolink::MpvWidget::positionChanged, this, [&](double now) { at = now; });
        const auto keepsUp = [&] {
            if (!QTest::qWaitFor([&] { return at > 0; }, 10000))
                return false;
            const double from = at;
            QElapsedTimer clock;
            clock.start();
            QTest::qWait(3000);
            const double played = at - from, passed = double(clock.elapsed()) / 1000;
            if (played < passed * 0.8)
                qWarning("played %.1f s in %.1f s", played, passed);
            return !tile->isVisible() && played >= passed * 0.8;
        };
        QVERIFY(keepsUp());

        CameraConfig other = tile->config();
        other.stream = other.stream == QLatin1String("main") ? QStringLiteral("sub") : QStringLiteral("main");
        other.customUrl = QStringLiteral("file://") + video;
        at = 0;
        tile->applyConfig(other);
        QVERIFY(!tile->isWaiting());
        QVERIFY(keepsUp());
    }

    void fullScreenControlsStayWhileInUse()
    {
#if QT_VERSION < QT_VERSION_CHECK(6, 10, 0)
        // Qt 6.4 crashes in rhiFlush() showing a GL widget offscreen. 6.10 doesn't.
        if (QGuiApplication::platformName() == QLatin1String("offscreen"))
            QSKIP("needs a display on this Qt");
#endif
        writeConfig();
        MainWindow window;
        window.show();
        QTRY_VERIFY_WITH_TIMEOUT(window.m_tiles.contains(QStringLiteral("a")), 10000);
        leolink::VideoTile *tile = window.m_tiles.value(QStringLiteral("a"));
        window.enterFullscreen(QStringLiteral("a"));
        QTRY_VERIFY(window.m_fullscreen);
        QVERIFY(window.m_controlsVisible);
        window.m_idleTimer->setInterval(300);
        window.m_idleTimer->start();

        // A release starts the countdown again, each time.
        for (int i = 0; i < 3; ++i) {
            QTest::qWait(200);
            QTest::mouseRelease(tile, Qt::LeftButton, Qt::NoModifier, QPoint(10, 10));
        }
        QTest::qWait(200);
        QVERIFY2(window.m_controlsVisible, "hidden 200 ms after a release");
        QTRY_VERIFY_WITH_TIMEOUT(!window.m_controlsVisible, 2000);

        // Resting on the strip keeps it, for as long as the pointer is there.
        QTest::mouseMove(tile);
        QTRY_VERIFY(window.m_controlsVisible);
        tile->m_strip->setAttribute(Qt::WA_UnderMouse, true);
        QTest::qWait(1000);
        QVERIFY2(window.m_controlsVisible, "hidden under a resting pointer");
        // Off the controls, they go as before.
        tile->m_strip->setAttribute(Qt::WA_UnderMouse, false);
        QTRY_VERIFY_WITH_TIMEOUT(!window.m_controlsVisible, 2000);
    }

    /// The microphone is never on where its button can't be seen.
    void theMicrophoneGoesWithItsButton()
    {
        // An ffmpeg that takes its time over the question for a microphone.
        QFile script(m_dir.filePath(QStringLiteral("ffmpeg")));
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write("#!/bin/sh\nexec sleep 30\n");
        script.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        script.close();
        const QByteArray path = qgetenv("PATH");
        qputenv("PATH", QFile::encodeName(m_dir.path()) + ':' + path);

        writeConfig();
        MainWindow window;
        QTRY_VERIFY_WITH_TIMEOUT(window.m_tiles.contains(QStringLiteral("a")), 10000);
        const QString a = QStringLiteral("a");
        const auto speak = [&window, &a] {
            window.onTalkToggled(a, true, true);
            window.m_tiles.value(a)->setTalking(true, true);   // as once it is on
            return window.m_talkers.contains(a) && window.m_tiles.value(a)->microphoneLive();
        };

        QVERIFY(speak());
        window.hideToTray();
        QVERIFY(window.m_talkers.isEmpty());
        QVERIFY(!window.m_tiles.value(a)->microphoneLive());

        // Another camera fills the window; the one spoken through does not.
        QVERIFY(speak());
        window.m_fullscreenId = a;
        window.showOnly(a);
        QVERIFY(window.m_talkers.contains(a));
        window.m_fullscreenId = QStringLiteral("b");
        window.showOnly(QStringLiteral("b"));
        QVERIFY(window.m_talkers.isEmpty());
        window.m_fullscreenId.clear();
        window.showOnly(QString());

        // Removed, or pointed at another camera.
        QVERIFY(speak());
        Config next = window.m_config;
        next.cameras[0].host = QStringLiteral("127.0.0.2");
        window.applyConfig(next);
        QVERIFY(window.m_talkers.isEmpty());
        QVERIFY(speak());
        next.cameras.removeFirst();
        window.applyConfig(next);
        QVERIFY(window.m_talkers.isEmpty());

        qputenv("PATH", path);
        QVERIFY(QFile::remove(m_dir.filePath(QStringLiteral("ffmpeg"))));
    }

    /// Muted while the microphone is on, without touching the setting, and
    /// the mute button brings the sound back for someone with headphones.
    void theTileIsSilentWhileTheMicrophoneIsOn()
    {
        CameraConfig camera;
        camera.id = QStringLiteral("m");
        camera.muted = false;
        leolink::VideoTile tile(camera, QStringLiteral("no"), true);
        tile.setTalking(true, true);
        QVERIFY(tile.silenced());
        QVERIFY(tile.m_muteButton->isChecked());
        QVERIFY(!tile.m_micOn->isHidden());   // and it says so
        tile.setTalking(false);
        QVERIFY(tile.m_micOn->isHidden());
        QVERIFY(!tile.silenced());
        QVERIFY(!tile.m_config.muted);

        tile.setTalking(true, true);
        tile.m_muteButton->click();
        QVERIFY(!tile.silenced());
        QVERIFY(tile.microphoneLive());
        tile.setTalking(true, false);   // a sound file doesn't echo
        QVERIFY(tile.m_micOn->isHidden());
        QVERIFY(!tile.silenced());
    }
};

QTEST_MAIN(TestMainWindow)
#include "tst_mainwindow.moc"
