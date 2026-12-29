#include "MainWindow.h"

#include <cstdio>

#include <QApplication>
#include <QCloseEvent>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QTextStream>
#include <QFileDialog>
#include <QGridLayout>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QCheckBox>
#include <QMessageBox>
#include <QMetaEnum>
#include <QOpenGLContext>
#include <QOpenGLWidget>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <utility>
#include <QScopeGuard>
#include <QGuiApplication>
#include <QShortcut>
#include <QTabWidget>
#include <QThread>
#include <QStandardPaths>
#include <QSplitter>
#include <QStatusBar>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QToolBar>
#include <QUrl>
#include <QWindow>

#include "CameraProbe.h"
#include "CameraSettingsDialog.h"
#include "DetectionKind.h"
#include "DiagnosticsDialog.h"
#include "EventActions.h"
#include "Keyring.h"
#include "Log.h"
#include "EventLog.h"
#include "EventLogDialog.h"
#include "Footage.h"
#include "HandbookWindow.h"
#include "SoundPlayer.h"
#include "AudioDetector.h"
#include "MotionDetector.h"
#include "MotionWatcher.h"
#include "Notifier.h"
#include "PlaybackWindow.h"
#include "Protocols.h"
#include "HttpApiLink.h"
#include "Recorder.h"
#include "SegmentBuffer.h"
#include "ReolinkClient.h"
#include "PreferencesDialog.h"
#include "PtzMenu.h"
#include "SettingsDialog.h"
#include "TalkSession.h"
#include "VideoTile.h"

namespace leolink {


namespace {

/// How long the grid waits for the cameras to say what they offer: the port
/// window twice over, and a Baichuan login on a slow network.
constexpr int kProbeWaitMs = 6000;

/// Whether leolink may talk to a camera's host as a Reolink device. A stream
/// of the user's own address can come from anything libmpv opens, so it is
/// taken for a Reolink only once its host has answered like one; until then
/// a status login every half minute, an event subscription, or a question
/// about its motors or loudspeaker is only a refusal sent to someone else's
/// device.
bool speaksReolink(const CameraConfig &camera)
{
    return camera.transport != QLatin1String("custom") || camera.caps.known;
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent), m_config(Config::load()),
      m_eventLog(new EventLog(this)),
      m_dispatcher(new EventDispatcher(this)),
      m_sound(new SoundPlayer(this))
{
    // A webhook that cannot be reached must not interrupt anyone watching, so
    // failures land in the event log rather than in a dialog.
    connect(m_dispatcher, &EventDispatcher::actionFailed, this,
            [this](const QString &what, const QString &reason) {
                m_eventLog->note(QStringLiteral("error"), {}, what, reason);
                statusBar()->showMessage(tr("%1 failed: %2").arg(what, reason), 8000);
            });

    // Keep the history from growing without bound on a machine left running.
    m_eventLog->prune(90);
    m_notifier = new Notifier(this);
    connect(m_notifier, &Notifier::clicked, this, &MainWindow::onNotificationClicked);
    m_unreachableTimer.setSingleShot(true);
    connect(&m_unreachableTimer, &QTimer::timeout, this, &MainWindow::notifyUnreachable);
    // An old archive folder that same-named cameras shared has no buffer to
    // prune it; it is looked at again each hour until it is gone.
    auto *oldArchives = new QTimer(this);
    oldArchives->setInterval(std::chrono::hours(1));
    connect(oldArchives, &QTimer::timeout, this, [this] {
        for (const CameraConfig &camera : m_config.active()) {
            if (camera.continuousRecording)
                adoptOldContinuousDir(camera);
        }
    });
    oldArchives->start();
    auto *customProbe = new QTimer(this);
    customProbe->setInterval(std::chrono::minutes(2));
    connect(customProbe, &QTimer::timeout, this, &MainWindow::reprobeCustomCameras);
    customProbe->start();
    LEO_INFO(App, QString(),
             QStringLiteral("%1 camera(s) configured, %2 active, decoder=%3, "
                            "low latency=%4")
                 .arg(m_config.cameras.size())
                 .arg(m_config.active().size())
                 .arg(m_config.mpvHwdecValue())
                 .arg(m_config.lowLatency ? QStringLiteral("yes")
                                          : QStringLiteral("no")));

    // One line per camera at startup. Half of what a report needs is simply
    // "how is it set up", and asking a user to describe that accurately in
    // prose rarely works.
    for (const CameraConfig &camera : m_config.active()) {
        LEO_INFO(App, camera.label(),
                 QStringLiteral("%1, transport=%2, stream=%3, motion=%4%5%6")
                     .arg(Log::maskHost(camera.host), camera.transport,
                          camera.stream, camera.motionSource,
                          camera.audioDetection ? QStringLiteral(", sound")
                                                : QString(),
                          camera.recordOnMotion ? QStringLiteral(", records here")
                                                : QString()));
    }

    setWindowTitle(QStringLiteral("leolink"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/leolink.svg")));
    resize(1100, 700);

    // Makes the window an OpenGL surface from the start. Without it Qt
    // recreates the shown window when the first video tile arrives, which
    // crashed or left it black on some systems (issue #33).
    // Not without OpenGL: the window would stay black even with no camera.
    if (QOpenGLContext().create())
        (new QOpenGLWidget(this))->hide();
    else
        LEO_WARN(Ui, QString(), QStringLiteral("No OpenGL context; video cannot be shown"));

    m_central = new QWidget(this);
    m_grid = new QGridLayout(m_central);
    m_grid->setContentsMargins(4, 4, 4, 4);
    m_grid->setSpacing(4);

    m_cameraList = new QListWidget(this);
    m_cameraList->setAccessibleName(tr("Cameras"));
    m_cameraList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_cameraList->setTextElideMode(Qt::ElideRight);
    m_cameraList->setSpacing(3);
    m_cameraList->setMinimumWidth(fontMetrics().averageCharWidth() * 12);
    m_cameraList->hide();
    connect(m_cameraList, &QListWidget::currentItemChanged, this,
            [this](QListWidgetItem *item) {
                if (item)
                    chooseCamera(item->data(Qt::UserRole).toString());
            });
    auto *split = new QSplitter(this);
    split->addWidget(m_cameraList);
    split->addWidget(m_central);
    split->setStretchFactor(1, 1);
    split->setChildrenCollapsible(false);
    split->setSizes({fontMetrics().averageCharWidth() * 26, width()});
    setCentralWidget(split);

    m_placeholder = new QLabel(
        tr("No cameras configured yet.\n\nUse “Cameras…” to add one."),
        m_central);
    m_placeholder->setAlignment(Qt::AlignCenter);
    m_placeholder->setStyleSheet(QStringLiteral("color:#7f8c8d; font-size:15px;"));

    buildMenus();
    buildContextMenu();
    buildTray();
    applyChrome();
    // Asked before anything opens a connection, so that nothing is opened to a
    // service the camera does not have. All cameras at once: the wait is the
    // slowest camera's, a few hundred milliseconds on a LAN.
    statusBar()->showMessage(tr("Asking the cameras what they offer…"));
    probeCameras([this] {
        statusBar()->clearMessage();
        rebuildGrid();
        startWatchers();
        reconcileBuffers();
    });

    if (!Config::setAsideFile().isEmpty()) {
        QTimer::singleShot(0, this, [this] {
            QMessageBox::warning(
                this, tr("Configuration not readable"),
                tr("%1 could not be read. It was kept as %2, and leolink started "
                   "without it.")
                    .arg(Config::path(), Config::setAsideFile()));
        });
    }

    // LEOLINK_SCREENSHOT=<dir> saves a picture of the window and quits. Grabbed
    // through Qt rather than off the X server: under a software renderer only
    // whichever tile happened to have repainted last comes out, and the rest
    // are black. Asking Qt to draw the window renders every widget on demand,
    // including the video surfaces.
    const QString shotDir = qEnvironmentVariable("LEOLINK_SCREENSHOT");
    if (!shotDir.isEmpty()) {
        const int delay =
            qEnvironmentVariableIntValue("LEOLINK_SCREENSHOT_DELAY") > 0
                ? qEnvironmentVariableIntValue("LEOLINK_SCREENSHOT_DELAY") * 1000
                : 20000;
        const QString which = qEnvironmentVariable("LEOLINK_SCREENSHOT_OF");
        QTimer::singleShot(delay, this, [this, shotDir, which] {
            QDir().mkpath(shotDir);

            // Dialogs are plain widgets and grab cleanly, video surfaces are
            // not — so a dialog can be captured anywhere, including on a
            // virtual display with no graphics card behind it.
            // Every page of a tabbed dialog, one file each. Handy for the
            // handbook, and the only way to see at a glance that a change has
            // not quietly ruined a screen nobody opens often.
            auto shootTabs = [&shotDir](QDialog &dialog, const QString &prefix) {
                dialog.show();
                QApplication::processEvents();
                auto *tabs = dialog.findChild<QTabWidget *>();
                // The camera dialog has a list down the side rather than tabs:
                // one picture per entry that leads somewhere, headings skipped.
                auto *list = dialog.findChild<QListWidget *>();
                if (!tabs && list) {
                    for (int i = 0; i < list->count(); ++i) {
                        if (!list->item(i)->data(Qt::UserRole).isValid())
                            continue;
                        list->setCurrentRow(i);
                        QApplication::processEvents();
                        QThread::msleep(120);
                        QApplication::processEvents();
                        QString name = list->item(i)->text();
                        name.replace(QRegularExpression(QStringLiteral("[^\\w]+")),
                                     QStringLiteral("-"));
                        const QString path = QStringLiteral("%1/%2-%3-%4.png")
                                                 .arg(shotDir, prefix)
                                                 .arg(i + 1, 2, 10, QLatin1Char('0'))
                                                 .arg(name.toLower());
                        dialog.grab().save(path);
                        std::fprintf(stderr, "screenshot: %s\n", qPrintable(path));
                    }
                    return;
                }
                if (!tabs) {
                    dialog.grab().save(shotDir + QStringLiteral("/%1.png").arg(prefix));
                    return;
                }
                for (int i = 0; i < tabs->count(); ++i) {
                    tabs->setCurrentIndex(i);
                    QApplication::processEvents();
                    QThread::msleep(120);
                    QApplication::processEvents();
                    QString name = tabs->tabText(i);
                    name.remove(QLatin1Char('&'));
                    name.replace(QRegularExpression(QStringLiteral("[^\\w]+")),
                                 QStringLiteral("-"));
                    const QString path = QStringLiteral("%1/%2-%3-%4.png")
                                             .arg(shotDir, prefix)
                                             .arg(i + 1, 2, 10, QLatin1Char('0'))
                                             .arg(name.toLower());
                    dialog.grab().save(path);
                    std::fprintf(stderr, "screenshot: %s\n", qPrintable(path));
                }
            };

            if (which == QLatin1String("settings")) {
                SettingsDialog dialog(m_config, this);
                dialog.resize(900, 760);
                shootTabs(dialog, QStringLiteral("settings"));
                QApplication::quit();
                return;
            }
            if (which == QLatin1String("preferences")) {
                PreferencesDialog dialog(m_config, this);
                dialog.resize(900, 760);
                shootTabs(dialog, QStringLiteral("preferences"));
                QApplication::quit();
                return;
            }
            if (which.startsWith(QLatin1String("camera:"))) {
                const QString host = which.mid(7);
                for (const CameraConfig &camera : m_config.active()) {
                    if (camera.host != host)
                        continue;
                    CameraSettingsDialog dialog(camera, this);
                    dialog.resize(760, 720);
                    // Long enough for the camera to have answered every
                    // section; an empty form makes a poor illustration.
                    QTimer::singleShot(40000, this, [&dialog, &shootTabs] {
                        shootTabs(dialog, QStringLiteral("camera"));
                        QApplication::quit();
                    });
                    dialog.exec();
                    return;
                }
                std::fprintf(stderr, "no camera at %s\n", qPrintable(host));
                QApplication::quit();
                return;
            }
            if (which == QLatin1String("diagnostics")) {
                DiagnosticsDialog dialog(this);
                dialog.resize(900, 620);
                dialog.show();
                QApplication::processEvents();
                dialog.grab().save(shotDir + QStringLiteral("/diagnostics.png"));
                std::fprintf(stderr, "screenshot: diagnostics.png\n");
                QApplication::quit();
                return;
            }

            // A repaint first, so every surface has something current in it.
            for (auto *tile : std::as_const(m_tiles))
                tile->update();
            QApplication::processEvents();
            const QPixmap shot = grab();
            const QString path = shotDir + QStringLiteral("/window.png");
            std::fprintf(stderr, "screenshot: %s (%dx%d)\n", qPrintable(path),
                         shot.width(), shot.height());
            shot.save(path);
            QApplication::quit();
        });
    }

    const QString selfTest = qEnvironmentVariable("LEOLINK_SELFTEST");
    if (!selfTest.isEmpty()) {
        // Delay is adjustable so the self-test can be pointed at a specific
        // moment — after a camera has been reconfigured, for instance.
        const int delay =
            qEnvironmentVariableIntValue("LEOLINK_SELFTEST_DELAY") > 0
                ? qEnvironmentVariableIntValue("LEOLINK_SELFTEST_DELAY") * 1000
                : 15000;
        QTimer::singleShot(delay, this, [this, selfTest] { runSelfTest(selfTest); });
    } else if (m_config.cameras.isEmpty()) {
        QTimer::singleShot(0, this, &MainWindow::showFirstRunHint);
    }
}

MainWindow::~MainWindow()
{
    teardownGrid();
    releaseStatusClients();
    qDeleteAll(std::exchange(m_ptzClients, {}));   // while there is a window to tell
}

const CameraConfig *MainWindow::cameraById(const QString &id) const
{
    for (const CameraConfig &c : m_config.cameras)
        if (c.id == id)
            return &c;
    return nullptr;
}

// ── menus and chrome ────────────────────────────────────────────────────────

void MainWindow::buildMenus()
{
    auto *fileMenu = menuBar()->addMenu(tr("&File"));

    auto *camerasAction = fileMenu->addAction(tr("&Cameras…"));
    camerasAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+K")));
    camerasAction->setIcon(QIcon::fromTheme(QStringLiteral("camera-video")));
    connect(camerasAction, &QAction::triggered, this, &MainWindow::openSettings);

    auto *settingsAction = fileMenu->addAction(tr("&Settings…"));
    settingsAction->setShortcut(QKeySequence::Preferences);
    settingsAction->setIcon(QIcon::fromTheme(QStringLiteral("configure")));
    connect(settingsAction, &QAction::triggered,
            this, &MainWindow::openPreferences);

    auto *snapAction = fileMenu->addAction(tr("&Save snapshots…"));
    snapAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+S")));
    snapAction->setIcon(QIcon::fromTheme(QStringLiteral("camera-photo")));
    connect(snapAction, &QAction::triggered, this, &MainWindow::snapshotAll);

    m_recordAllAction = fileMenu->addAction(tr("&Record all cameras"));
    m_recordAllAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+R")));
    m_recordAllAction->setCheckable(true);
    m_recordAllAction->setIcon(QIcon::fromTheme(QStringLiteral("media-record")));
    connect(m_recordAllAction, &QAction::triggered, this,
            &MainWindow::toggleRecordAll);

    auto *eventLogAction = fileMenu->addAction(tr("&Event log…"));
    eventLogAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+L")));
    eventLogAction->setIcon(QIcon::fromTheme(QStringLiteral("view-list-details")));
    connect(eventLogAction, &QAction::triggered, this, &MainWindow::showEventLog);

    auto *playback = fileMenu->addAction(tr("Recor&dings…"));
    playback->setToolTip(tr("Watch what leolink recorded, or what is on a camera's own SD card."));
    playback->setShortcut(QKeySequence(QStringLiteral("Ctrl+P")));
    playback->setIcon(QIcon::fromTheme(VideoTile::recordingsIcon()));
    connect(playback, &QAction::triggered, this, [this] { showRecordings(); });

    auto *openRecordings = fileMenu->addAction(tr("Open &recordings folder"));
    connect(openRecordings, &QAction::triggered, this, [this] {
        const QString dir = m_config.effectiveRecordDir();
        QDir().mkpath(dir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    });

    fileMenu->addSeparator();
    auto *quitAction = fileMenu->addAction(tr("&Quit"));
    quitAction->setShortcut(QKeySequence::Quit);
    connect(quitAction, &QAction::triggered, this, &MainWindow::quitApplication);

    // ── View ────────────────────────────────────────────────────────────────
    auto *viewMenu = menuBar()->addMenu(tr("&View"));

    m_fullScreenAction = viewMenu->addAction(tr("&Full screen"));
    // F11 named outright, because that is the key every browser and player on
    // this desktop uses, and QKeySequence::FullScreen is not F11 on every
    // platform. Whatever the platform does call full screen is added after
    // it — but only if it differs: the same sequence listed twice is an
    // ambiguous shortcut, and Qt answers an ambiguous shortcut by doing
    // nothing at all.
    QList<QKeySequence> fullScreenKeys{QKeySequence(Qt::Key_F11)};
    for (const QKeySequence &key :
         QKeySequence::keyBindings(QKeySequence::FullScreen)) {
        if (!fullScreenKeys.contains(key))
            fullScreenKeys.append(key);
    }
    m_fullScreenAction->setShortcuts(fullScreenKeys);
    m_fullScreenAction->setCheckable(true);
    // Full screen hides the menu bar, and a hidden menu bar takes its own
    // shortcuts with it — so the action belongs to the window as well, the
    // same arrangement Ctrl+M needs and for the same reason.
    m_fullScreenAction->setShortcutContext(Qt::ApplicationShortcut);
    addAction(m_fullScreenAction);
    // triggered(), not toggled(): the checkbox is also set from the other
    // ways in and out, and toggled() would send those straight back round.
    connect(m_fullScreenAction, &QAction::triggered, this, [this](bool on) {
        if (on) {
            m_fullscreenFromTile = false;
            enterFullscreen(m_fullscreenId);
        } else {
            leaveFullscreen();
        }
    });

    // Escape is the way out everybody tries first. It is a shortcut rather
    // than an action so that hiding it from the menus cannot disable it.
    auto *escape = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    escape->setContext(Qt::WindowShortcut);
    connect(escape, &QShortcut::activated, this, &MainWindow::leaveFullscreen);

    viewMenu->addSeparator();

    m_menuBarAction = viewMenu->addAction(tr("Show &menu bar"));
    m_menuBarAction->setCheckable(true);
    m_menuBarAction->setChecked(m_config.showMenuBar);
    // Ctrl+M must stay reachable on the window itself: once the menu bar is
    // hidden its own shortcut would go with it, leaving no way back.
    m_menuBarAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+M")));
    m_menuBarAction->setShortcutContext(Qt::ApplicationShortcut);
    addAction(m_menuBarAction);
    connect(m_menuBarAction, &QAction::toggled, this, [this](bool on) {
        m_config.showMenuBar = on;
        applyChrome();
        m_config.save();
    });

    m_toolBarAction = viewMenu->addAction(tr("Show &toolbar"));
    m_toolBarAction->setCheckable(true);
    m_toolBarAction->setChecked(m_config.showToolBar);
    connect(m_toolBarAction, &QAction::toggled, this, [this](bool on) {
        m_config.showToolBar = on;
        applyChrome();
        m_config.save();
    });

    m_statusBarAction = viewMenu->addAction(tr("Show status &bar"));
    m_statusBarAction->setCheckable(true);
    m_statusBarAction->setChecked(m_config.showStatusBar);
    connect(m_statusBarAction, &QAction::toggled, this, [this](bool on) {
        m_config.showStatusBar = on;
        applyChrome();
        m_config.save();
    });

    m_cameraListAction = viewMenu->addAction(tr("&List the cameras at the side"));
    m_cameraListAction->setCheckable(true);
    m_cameraListAction->setIcon(QIcon::fromTheme(QStringLiteral("view-sidetree"),
                                                 QIcon::fromTheme(QStringLiteral("sidebar-show"))));
    // On the window as well, for when the menu bar is hidden, as Ctrl+M is.
    m_cameraListAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+G")));
    addAction(m_cameraListAction);
    m_cameraListAction->setChecked(m_config.cameraList);
    connect(m_cameraListAction, &QAction::toggled, this, [this](bool on) {
        m_config.cameraList = on;
        showOnly(cameraAlone());
        m_config.save();
    });

    m_framelessAction = viewMenu->addAction(tr("Hide window &decoration"));
    m_framelessAction->setCheckable(true);
    m_framelessAction->setChecked(m_config.frameless);
    m_framelessAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+D")));
    m_framelessAction->setShortcutContext(Qt::ApplicationShortcut);
    addAction(m_framelessAction);
    connect(m_framelessAction, &QAction::toggled, this, [this](bool on) {
        m_config.frameless = on;
        applyChrome();
        m_config.save();
        if (on) {
            statusBar()->showMessage(
                tr("Drag the strip under a camera to move the window. "
                   "Ctrl+Shift+D brings the frame back, Ctrl+M the menu."),
                12000);
        }
    });

    // ── Help ────────────────────────────────────────────────────────────────
    auto *helpMenu = menuBar()->addMenu(tr("&Help"));

    // The handbook ships with the program, so it describes this build and
    // needs no internet: many installations keep the cameras, and the machine
    // watching them, off it.
    auto *handbook = helpMenu->addAction(tr("&Handbook"));
    handbook->setShortcut(QKeySequence::HelpContents);
    handbook->setIcon(QIcon::fromTheme(QStringLiteral("help-contents")));
    connect(handbook, &QAction::triggered, this,
            [this] { showHandbook(QStringLiteral("index.md")); });

    auto *protocolDocs = helpMenu->addAction(tr("&Protocol notes"));
    connect(protocolDocs, &QAction::triggered, this,
            [this] { showHandbook(QStringLiteral("protocol.md")); });

    auto *diagnostics = helpMenu->addAction(tr("&Diagnostics…"));
    diagnostics->setShortcut(QKeySequence(QStringLiteral("Ctrl+D")));
    diagnostics->setIcon(QIcon::fromTheme(QStringLiteral("tools-report-bug")));
    diagnostics->setToolTip(tr("What leolink and the cameras have been doing — "
                               "and a report to attach to a bug report."));
    connect(diagnostics, &QAction::triggered, this, &MainWindow::openDiagnostics);

    auto *reportIssue = helpMenu->addAction(tr("&Report a problem"));
    connect(reportIssue, &QAction::triggered, this, [this] {
        // Nudged towards Diagnostics first: a report with a log attached can be
        // acted on, and one without it usually cannot.
        QMessageBox box(this);
        box.setWindowTitle(tr("Report a problem"));
        box.setIcon(QMessageBox::Information);
        box.setText(tr("<b>Attach a diagnostics report</b>"));
        box.setInformativeText(
            tr("It records what your machine is, what the cameras answered and "
               "where things went wrong — with passwords and addresses already "
               "removed. Without it, most reports cannot be followed up.\n\n"
               "If the problem is one you can trigger, switch on detailed "
               "logging in the diagnostics window first, make it happen again, "
               "then copy the report."));
        QAbstractButton *openDiag =
            box.addButton(tr("Open diagnostics"), QMessageBox::AcceptRole);
        QAbstractButton *straight =
            box.addButton(tr("Go to the issue tracker"), QMessageBox::ActionRole);
        box.addButton(QMessageBox::Cancel);
        box.exec();
        if (box.clickedButton() == openDiag)
            openDiagnostics();
        else if (box.clickedButton() == straight)
            QDesktopServices::openUrl(
                QUrl(QStringLiteral("https://github.com/tombueng/leolink/issues")));
    });

    helpMenu->addSeparator();
    auto *aboutAction = helpMenu->addAction(tr("&About leolink"));
    connect(aboutAction, &QAction::triggered, this, [this] {
        QMessageBox::about(
            this, tr("About leolink"),
            tr("<h3>leolink %1</h3>"
               "<p>A native Linux client for Reolink cameras.</p>"
               "<p>Speaks the camera's own protocols directly, on the local "
               "network: the HTTP API, RTSP, ONVIF, and Reolink's own Baichuan "
               "for cameras without a web server.</p>"
               "<p><a href=\"%2\">Handbook</a> · "
               "<a href=\"https://github.com/tombueng/leolink\">Source</a></p>"
               "<p>Not affiliated with or endorsed by Reolink.</p>")
                .arg(QStringLiteral(LEOLINK_FULL_VERSION),
                     HandbookWindow::webUrl(QStringLiteral("docs/index.md")).toString()));
    });

    auto *toolbar = addToolBar(tr("Main"));
    toolbar->setObjectName(QStringLiteral("mainToolBar"));
    toolbar->setMovable(false);
    // Derived from the font rather than fixed, so the toolbar follows the
    // desktop's scaling instead of staying tiny on a high-resolution screen.
    const int toolbarIcon = qMax(24, fontMetrics().height() + 10);
    toolbar->setIconSize(QSize(toolbarIcon, toolbarIcon));
    toolbar->addAction(camerasAction);
    toolbar->addAction(settingsAction);
    toolbar->addAction(snapAction);
    toolbar->addAction(m_recordAllAction);
    toolbar->addAction(playback);
    toolbar->addAction(m_cameraListAction);

    statusBar()->showMessage(tr("Ready"));
}

void MainWindow::buildContextMenu()
{
    m_contextMenu = new QMenu(this);

    // Re-use the very actions the View menu holds, so their checkboxes and this
    // menu can never disagree about the current state.
    m_contextMenu->addAction(m_menuBarAction);
    m_contextMenu->addAction(m_toolBarAction);
    m_contextMenu->addAction(m_statusBarAction);
    m_contextMenu->addAction(m_cameraListAction);
    m_contextMenu->addAction(m_framelessAction);

    // The way out of full screen, for a pointer that never finds Escape.
    // Hidden while there is nothing to leave.
    m_leaveFullscreenAction = m_contextMenu->addAction(tr("Leave full screen"));
    m_leaveFullscreenAction->setVisible(false);
    connect(m_leaveFullscreenAction, &QAction::triggered,
            this, &MainWindow::leaveFullscreen);

    m_contextMenu->addSeparator();

    auto *settings = m_contextMenu->addAction(tr("Cameras…"));
    connect(settings, &QAction::triggered, this, &MainWindow::openSettings);
    auto *recordings = m_contextMenu->addAction(tr("Recordings…"));
    connect(recordings, &QAction::triggered, this, [this] { showRecordings(m_menuCamera); });
    auto *log = m_contextMenu->addAction(tr("Event log…"));
    connect(log, &QAction::triggered, this, &MainWindow::showEventLog);
    m_contextMenu->addSeparator();
    auto *quit = m_contextMenu->addAction(tr("Quit"));
    connect(quit, &QAction::triggered, this, &MainWindow::quitApplication);

    m_central->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_central, &QWidget::customContextMenuRequested, this,
            [this](const QPoint &pos) {
                m_menuCamera.clear();
                m_contextMenu->popup(m_central->mapToGlobal(pos));
            });
}

void MainWindow::startWindowDrag()
{
    // Ask the compositor to move the window. Works on Wayland, where a client
    // is not allowed to reposition itself, as well as on X11.
    if (QWindow *handle = windowHandle())
        handle->startSystemMove();
}

void MainWindow::applyChrome()
{
    // Full screen outranks the configuration while it lasts. Applying settings
    // from inside it would otherwise put the menu bar back over the picture,
    // and leaving is what is supposed to bring the bars back.
    menuBar()->setVisible(m_config.showMenuBar && !m_fullscreen);
    statusBar()->setVisible(m_config.showStatusBar && !m_fullscreen);
    if (auto *bar = findChild<QToolBar *>(QStringLiteral("mainToolBar")))
        bar->setVisible(m_config.showToolBar && !m_fullscreen);

    const bool wantFrameless = m_config.frameless;
    if (bool(windowFlags() & Qt::FramelessWindowHint) != wantFrameless) {
        const bool wasVisible = isVisible();
        setWindowFlag(Qt::FramelessWindowHint, wantFrameless);
        if (wasVisible)
            show();
    }
}

void MainWindow::buildTray()
{
    if (!m_config.trayEnabled || !QSystemTrayIcon::isSystemTrayAvailable())
        return;

    m_tray = new QSystemTrayIcon(QIcon(QStringLiteral(":/icons/leolink.svg")), this);
    m_tray->setToolTip(QStringLiteral("leolink"));

    auto *menu = new QMenu(this);
    auto *showAction = menu->addAction(tr("Show window"));
    connect(showAction, &QAction::triggered, this, &MainWindow::bringToFront);
    auto *settingsAction = menu->addAction(tr("Cameras…"));
    connect(settingsAction, &QAction::triggered, this, &MainWindow::openSettings);
    menu->addSeparator();
    auto *quitAction = menu->addAction(tr("Quit"));
    connect(quitAction, &QAction::triggered, this, &MainWindow::quitApplication);

    m_tray->setContextMenu(menu);
    connect(m_tray, &QSystemTrayIcon::activated, this,
            [this](QSystemTrayIcon::ActivationReason reason) {
                if (reason != QSystemTrayIcon::Trigger)
                    return;
                if (raiseOpenDialog())
                    return;   // not hidden from under a dialog that is open
                if (isVisible()) {
                    hideToTray();
                } else {
                    bringToFront();
                }
            });
    m_tray->show();
}

void MainWindow::bringToFront()
{
    if (raiseOpenDialog())
        return;
    // Minimised or hidden in the tray alike; full screen stays full screen.
    if (isMinimized() || !isVisible())
        setWindowState((windowState() & ~Qt::WindowMinimized) | Qt::WindowActive);
    show();
    raise();
    activateWindow();
}

// ── grid ────────────────────────────────────────────────────────────────────

void MainWindow::teardownGrid()
{
    // Taken note of, so that an event carried across the rebuild can record on.
    m_cutRecordings = m_motionRecordings;
    for (auto it = m_bufferedStart.cbegin(); it != m_bufferedStart.cend(); ++it)
        m_cutRecordings.insert(it.key());

    // Their stop timers go below.
    const QStringList buffered = m_bufferedStart.keys();
    for (const QString &id : buffered) {
        if (const CameraConfig *camera = cameraById(id))
            finishBufferedRecording(*camera);
    }

    for (auto *watcher : std::as_const(m_watchers)) {
        watcher->stop();
        watcher->deleteLater();
    }
    m_watchers.clear();

    for (auto *detector : std::as_const(m_detectors)) {
        detector->stop();
        detector->deleteLater();
    }
    m_detectors.clear();

    for (auto *listener : std::as_const(m_listeners)) {
        listener->stop();
        listener->deleteLater();
    }
    m_listeners.clear();

    for (auto *timer : std::as_const(m_stopTimers))
        timer->deleteLater();
    m_stopTimers.clear();

    // Status clients deliberately survive this. The grid is rebuilt whenever
    // settings are applied, and throwing them away meant a logout and a fresh
    // login per camera every time — which is precisely when the camera's small
    // pool of sessions was running dry. pollCameraStatus() drops the ones whose
    // camera has actually gone; releaseStatusClients() empties the lot when the
    // window is closing.

    for (auto *recorder : std::as_const(m_recorders)) {
        recorder->stop();
        recorder->deleteLater();
    }
    m_recorders.clear();
    m_motionRecordings.clear();

    const QStringList talking = m_talkers.keys();
    for (const QString &id : talking)
        stopTalking(id);

    for (auto *tile : std::as_const(m_tiles)) {
        tile->stop();
        tile->deleteLater();
    }
    m_tiles.clear();

    m_grid->removeWidget(m_placeholder);
    m_placeholder->hide();
}

VideoTile *MainWindow::createTile(const CameraConfig &camera)
{
    auto *tile = new VideoTile(camera, m_config.mpvHwdecValue(),
                               m_config.lowLatency, m_central);
    connect(tile, &VideoTile::volumeChanged, this, &MainWindow::onVolumeChanged);
    connect(tile, &VideoTile::reachableChanged, this, &MainWindow::onReachable);
    connect(tile, &VideoTile::fullscreenRequested,
            this, &MainWindow::toggleFullscreenTile);
    connect(tile, &VideoTile::settingsRequested, this,
            [this](const QString &cameraId) {
                // The cog on a tile means "this camera", so open the
                // camera's own settings rather than the application's.
                if (const CameraConfig *c = cameraById(cameraId)) {
                    CameraSettingsDialog dialog(*c, this);
                    connect(&dialog, &CameraSettingsDialog::streamReconfigured,
                            this, [this, cameraId] {
                                // Not a reconnect: tell the tile to expect
                                // twenty seconds of nonsense and sit it
                                // out. Restarting into a half-built
                                // encoder is what made a profile change
                                // look like a permanent failure.
                                if (auto *tile = m_tiles.value(cameraId))
                                    tile->expectDisruption(20);
                            });
                    if (dialog.exec() != QDialog::Accepted)
                        return;

                    // The dialog now also holds leolink's own settings for
                    // this camera — where motion is noticed, what happens
                    // then. Those have to come back and be saved, or closing
                    // the window would quietly throw them away.
                    Config next = m_config;
                    for (CameraConfig &camera : next.cameras) {
                        if (camera.id == cameraId) {
                            camera = dialog.cameraConfig();
                            break;
                        }
                    }
                    applyConfig(next);
                }
            });
    connect(tile, &VideoTile::moveWindowRequested,
            this, &MainWindow::startWindowDrag);
    connect(tile, &VideoTile::recordToggled,
            this, &MainWindow::onRecordToggled);
    connect(tile, &VideoTile::recordingsRequested, this,
            [this](const QString &cameraId) { showRecordings(cameraId); });
    connect(tile, &VideoTile::transportFailed,
            this, &MainWindow::onTransportFailed);
    connect(tile, &VideoTile::talkToggled,
            this, &MainWindow::onTalkToggled);
    connect(tile, &VideoTile::ptzRequested,
            this, &MainWindow::onPtzRequested);
    connect(tile, &VideoTile::ptzPositionsRequested,
            this, &MainWindow::onPtzPositionsRequested);
    // The tiles cover the central widget, so they need the escape hatch too.
    tile->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tile, &QWidget::customContextMenuRequested, this,
            [this, tile](const QPoint &pos) {
                m_menuCamera = tile->config().id;
                m_contextMenu->popup(tile->mapToGlobal(pos));
            });
    // A camera switched on while full screen joins it, rather than being the
    // one tile still wearing its grid clothes.
    if (m_fullscreen) {
        tile->setImmersive(true);
        tile->setControlsVisible(m_controlsVisible);
    }
    m_tiles.insert(camera.id, tile);
    return tile;
}

bool MainWindow::isActive(const QString &cameraId) const
{
    const QList<CameraConfig> cameras = m_config.active();
    return std::any_of(cameras.cbegin(), cameras.cend(),
                       [&](const CameraConfig &c) { return c.id == cameraId; });
}

void MainWindow::forgetUnreachable()
{
    const QSet<QString> away = m_unreachable;
    for (const QString &id : away) {
        if (isActive(id))
            continue;
        m_unreachable.remove(id);
        m_unreachableTold.remove(id);
        m_eventLog->finish(QStringLiteral("unreachable"), id);
    }
}

void MainWindow::rebuildGrid()
{
    // The camera shown alone, if one is, is shown so again afterwards.
    const QString expanded = m_fullscreenId;
    beginRestartHold();
    teardownGrid();
    // Released however this ends below.
    const auto released = qScopeGuard([this] { endRestartHold(); });

    const QList<CameraConfig> cameras = m_config.active();
    forgetUnreachable();
    if (cameras.isEmpty()) {
        m_grid->addWidget(m_placeholder, 0, 0);
        m_placeholder->show();
        updateCameraList();
        statusBar()->showMessage(tr("No cameras configured"));
        return;
    }

    for (const CameraConfig &camera : cameras)
        createTile(camera);

    // The grid, or still the one camera.
    showOnly(m_fullscreen ? expanded : cameraAlone());

    for (auto *tile : std::as_const(m_tiles))
        tile->start();
    beginUnseen();

    offerRecordings();
    askAboutSpeakers();
    askAboutPtz();

    startStatusPolling();

    statusBar()->showMessage(tr("%n camera(s) live", nullptr, cameras.size()));
}

void MainWindow::startStatusPolling()
{
    // Every half minute is plenty: signal strength drifts, it does not jump,
    // and each poll is a login plus one request on a small embedded device.
    if (!m_statusTimer) {
        m_statusTimer = new QTimer(this);
        m_statusTimer->setInterval(30000);
        connect(m_statusTimer, &QTimer::timeout, this, &MainWindow::pollCameraStatus);
    }
    m_statusTimer->start();
    QTimer::singleShot(2000, this, &MainWindow::pollCameraStatus);
}

void MainWindow::applyLayout()
{
    // Detach first: QGridLayout keeps the previous cell when a widget is
    // re-added without removal, and spans would then stack on one another.
    for (auto *tile : std::as_const(m_tiles))
        m_grid->removeWidget(tile);

    const auto [cols, rows] = m_config.gridShape();

    // Equal weight in both directions, otherwise a 2x2 tile does not actually
    // get four cells' worth of space.
    for (int c = 0; c < m_grid->columnCount(); ++c)
        m_grid->setColumnStretch(c, 0);
    for (int r = 0; r < m_grid->rowCount(); ++r)
        m_grid->setRowStretch(r, 0);
    for (int c = 0; c < cols; ++c)
        m_grid->setColumnStretch(c, 1);
    for (int r = 0; r < rows; ++r)
        m_grid->setRowStretch(r, 1);

    for (const Placement &p : m_config.layout()) {
        if (auto *tile = m_tiles.value(p.cameraId))
            m_grid->addWidget(tile, p.row, p.col, p.rowSpan, p.colSpan);
    }
}

void MainWindow::startWatchers()
{
    // No global switch any more: a camera that is not to be watched says so
    // itself, with a motion source of "off".
    // Collected first, then subscribed to once each.
    QSet<QString> watchedHosts;

    for (const CameraConfig &camera : m_config.active()) {
        const QString source = camera.motionSource;
        // Without a protocol to carry the camera's own events there is
        // nothing to subscribe to, only a refusal to retry every few seconds.
        const bool useCamera = (source == QLatin1String("camera") ||
                                source == QLatin1String("both")) &&
                               speaksReolink(camera) &&
                               route(Feature::CameraMotion, camera.caps) != Protocol::None;
        const bool useLocal = source == QLatin1String("local") ||
                              source == QLatin1String("both");

        // Watchers are keyed by host, not by camera: a recorder answers for
        // all of its channels through one subscription, and taking one each
        // would mean five long polls carrying five copies of every event.
        // A camera has a host to itself, so nothing changes for one.
        if (useCamera && !m_watchers.contains(camera.host))
            watchedHosts.insert(camera.host);

        if (useLocal && !m_detectors.contains(camera.id) &&
            MotionDetector::available()) {
            auto *detector = new MotionDetector(this);
            const QString id = camera.id;
            connect(detector, &MotionDetector::motionChanged, this, [this, id](bool active) {
                onEventSource(id, QStringLiteral("local"), active);
            });
            connect(detector, &MotionDetector::failed, this,
                    [this](const QString &why) {
                        statusBar()->showMessage(why, 10000);
                    });
            detector->start(camera, camera.motionZones,
                            camera.motionSensitivity, camera.motionMinArea);
            m_detectors.insert(camera.id, detector);
        }

        if (camera.audioDetection && !m_listeners.contains(camera.id) &&
            AudioDetector::available()) {
            auto *listener = new AudioDetector(this);
            const QString id = camera.id;
            connect(listener, &AudioDetector::soundChanged, this, [this, id](bool active) {
                onEventSource(id, QStringLiteral("sound"), active);
            });
            connect(listener, &AudioDetector::failed, this,
                    [this](const QString &why) {
                        statusBar()->showMessage(why, 10000);
                    });
            listener->start(camera, camera.audioThresholdDb,
                            camera.audioHoldSeconds);
            m_listeners.insert(camera.id, listener);
        }
    }

    // One watcher per device, told about every camera on it, so an event can
    // be handed to the channel it names.
    for (const QString &host : std::as_const(watchedHosts)) {
        QList<CameraConfig> onThisHost;
        for (const CameraConfig &camera : m_config.active()) {
            const QString source = camera.motionSource;
            const bool useCamera = (source == QLatin1String("camera") ||
                                    source == QLatin1String("both")) &&
                                   speaksReolink(camera) &&
                                   route(Feature::CameraMotion, camera.caps) != Protocol::None;
            if (useCamera && camera.host == host)
                onThisHost.append(camera);
        }
        if (onThisHost.isEmpty())
            continue;

        auto *watcher = new MotionWatcher(this);
        connect(watcher, &MotionWatcher::motionChanged, this,
                [this](const QString &id, bool active) {
                    onEventSource(id, QStringLiteral("camera"), active);
                });
        connect(watcher, &MotionWatcher::recognised, this, &MainWindow::onRecognised);
        watcher->watch(onThisHost);
        m_watchers.insert(host, watcher);
    }
}

void MainWindow::runSelfTest(const QString &directory)
{
    std::fprintf(stderr, "selftest: writing to %s, %d tile(s)\n",
                 qPrintable(directory), int(m_tiles.size()));
    QDir().mkpath(directory);
    for (auto it = m_tiles.cbegin(); it != m_tiles.cend(); ++it) {
        VideoTile *tile = it.value();
        const QImage first = tile->grabRendered();
        const quint64 before = tile->renderedFrames();

        QString safe = tile->config().label();
        safe.replace(QRegularExpression(QStringLiteral("[^\\w.-]")),
                     QStringLiteral("_"));
        if (!first.isNull())
            first.save(QStringLiteral("%1/%2.png").arg(directory, safe));

        // A second grab a moment later: identical pixels mean a frozen
        // picture, however healthy the logs look.
        QTimer::singleShot(3000, this, [this, directory, safe, before, tile] {
            const QImage second = tile->grabRendered();
            if (!second.isNull())
                second.save(QStringLiteral("%1/%2_later.png").arg(directory, safe));
            const quint64 drawn = tile->renderedFrames() - before;
            std::fprintf(stderr, "selftest: %s drew %llu frames in 3 s\n",
                         qPrintable(safe),
                         static_cast<unsigned long long>(drawn));
            QFile report(directory + QStringLiteral("/report.txt"));
            if (report.open(QIODevice::Append | QIODevice::Text)) {
                QTextStream(&report)
                    << safe << " rendered_frames_in_3s=" << drawn << "\n";
            }
            QApplication::quit();
        });
    }
}

void MainWindow::openDiagnostics()
{
    // Non-modal: the point is to watch the log while provoking the fault, and a
    // modal window would stop the user from touching anything that might cause
    // it.
    if (!m_diagnostics) {
        m_diagnostics = new DiagnosticsDialog(this);
        m_diagnostics->setAttribute(Qt::WA_DeleteOnClose);
        connect(m_diagnostics, &DiagnosticsDialog::debugLoggingChanged, this,
                [this](bool enabled) {
                    m_config.debugLogging = enabled;
                    m_config.save();
                });
        connect(m_diagnostics, &QObject::destroyed, this,
                [this] { m_diagnostics = nullptr; });
    }
    m_diagnostics->show();
    m_diagnostics->raise();
    m_diagnostics->activateWindow();
}

void MainWindow::releaseStatusClients()
{
    for (auto *client : std::as_const(m_statusClients))
        delete client;   // not deleteLater: on the way out there may be no
                         // event loop left to run it, and the destructor is
                         // what sends the logout
    m_statusClients.clear();
}

void MainWindow::pollCameraStatus()
{
    const QList<CameraConfig> active = m_config.active();

    // A host is a device, and one session for it is enough however many
    // entries point at it.
    QHash<QString, QList<QString>> byHost;
    for (const CameraConfig &camera : active)
        byHost[camera.host].append(camera.id);

    // Sessions belonging to hosts that are gone are handed back rather than
    // left to lapse. One that has since turned out to be a recorder is let go
    // below, where that is decided.
    for (const QString &host : m_statusClients.keys()) {
        if (!byHost.contains(host)) {
            delete m_statusClients.take(host);
            LEO_DEBUG(Api, host, QStringLiteral("Status session released"));
        }
    }

    for (auto it = byHost.cbegin(); it != byHost.cend(); ++it) {
        const QString host = it.key();
        const QList<QString> ids = it.value();

        // A recorder is on Ethernet by definition, and asking each of its
        // channels for a Wi-Fi strength is a login, a session and a request
        // each, every thirty seconds, against a box with only a handful of
        // sessions to give. With five channels that was enough to make it
        // refuse requests and drop every stream it was serving.
        //
        // What marks one is a channel other than zero, or the device having
        // said so itself when it was tested. Several entries on one address is
        // not enough on its own: the same camera added twice, once for its main
        // stream and once for its sub stream, is also two entries on one
        // address — and it has a Wi-Fi meter like any other camera.
        // No protocol for the Wi-Fi meter, no status: asking a camera without
        // a web server is a refused login every half minute.
        bool hasMeter = true;
        for (const CameraConfig &camera : active) {
            if (camera.host == host &&
                (!speaksReolink(camera) ||
                 route(Feature::WifiSignal, camera.caps) == Protocol::None))
                hasMeter = false;
        }
        if (!hasMeter) {
            // One that had a session before is let go of, not left open.
            delete m_statusClients.take(host);
            continue;
        }

        bool recorder = ReolinkClient::isRecorder(host);
        for (const CameraConfig &camera : active) {
            if (camera.host == host && camera.channel > 0)
                recorder = true;
        }

        if (recorder) {
            ReolinkClient::noteRecorder(host);
            if (m_statusClients.contains(host)) {
                delete m_statusClients.take(host);
                LEO_DEBUG(Api, host,
                          QStringLiteral("Recorder — status session released"));
            }
            // Wired, and known to be, so the meter is hidden rather than left
            // empty — which would read as a fault.
            for (const QString &id : ids) {
                if (auto *tile = m_tiles.value(id))
                    tile->setLinkType(QStringLiteral("LAN"));
            }
            continue;
        }

        ReolinkClient *client = m_statusClients.value(host);
        if (!client) {
            // Any entry on this address will do to reach it. They are the same
            // device, so what it answers is true of every tile on it — which is
            // why the answers below are handed to all of them, looked up when
            // they arrive rather than captured now, so a camera added to this
            // address in the meantime is not left out.
            CameraConfig config;
            for (const CameraConfig &camera : active) {
                if (camera.host == host) {
                    config = camera;
                    break;
                }
            }
            client = new ReolinkClient(this);
            client->setCamera(config);
            connect(client, &ReolinkClient::wifiSignalReady, this,
                    [this, host](int strength) {
                        for (const CameraConfig &camera : m_config.active()) {
                            if (camera.host != host)
                                continue;
                            if (auto *tile = m_tiles.value(camera.id))
                                tile->setWifiSignal(strength);
                        }
                    });
            // A camera on Ethernet answers with an error; hide the bars rather
            // than showing an empty meter that looks like a fault.
            connect(client, &ReolinkClient::linkTypeReady, this,
                    [this, host](const QString &link) {
                        for (const CameraConfig &camera : m_config.active()) {
                            if (camera.host != host)
                                continue;
                            if (auto *tile = m_tiles.value(camera.id))
                                tile->setLinkType(link);
                        }
                    });
            connect(client, &ReolinkClient::failed, this,
                    [this, host](const QString &) {
                        for (const CameraConfig &camera : m_config.active()) {
                            if (camera.host != host)
                                continue;
                            if (auto *tile = m_tiles.value(camera.id))
                                tile->setWifiSignal(-1);
                        }
                    });
            m_statusClients.insert(host, client);
            // The link type is asked once; it does not change while running.
            client->fetchNetworkInfo();
        }
        client->fetchWifiSignal();
    }
}

// ── full screen ─────────────────────────────────────────────────────────────

void MainWindow::toggleFullscreenTile(const QString &cameraId)
{
    if (!m_tiles.contains(cameraId))
        return;

    if (m_fullscreen && m_fullscreenId == cameraId) {
        // Back out. A double-click brought us here, so a double-click undoes
        // the whole of it; F11 did, so only the single camera is undone and
        // the grid stays full screen.
        if (m_fullscreenFromTile) {
            leaveFullscreen();
        } else {
            showOnly(QString());
            showFullscreenHint(tr("Esc leaves full screen"));
        }
        return;
    }

    if (m_fullscreen) {
        showOnly(cameraId);
        showFullscreenHint(tr("Double-click for the grid · Esc leaves full screen"));
        return;
    }

    m_fullscreenFromTile = true;
    enterFullscreen(cameraId);
}

void MainWindow::enterFullscreen(const QString &cameraId)
{
    if (!cameraId.isEmpty() && !m_tiles.contains(cameraId))
        return;

    if (!m_fullscreen) {
        m_preFullscreenState = windowState() & ~Qt::WindowFullScreen;
        m_fullscreen = true;

        // Hidden directly rather than through applyChrome(): the configuration
        // must come through full screen untouched, so that leaving it puts
        // back exactly the bars the user chose to keep.
        menuBar()->hide();
        statusBar()->hide();
        if (auto *bar = findChild<QToolBar *>(QStringLiteral("mainToolBar")))
            bar->hide();

        // Edge to edge. The gap between tiles stays, or a wall of cameras
        // becomes one picture with no telling where each one ends.
        m_grid->setContentsMargins(0, 0, 0, 0);
        m_grid->setSpacing(2);

        setTilesImmersive(true);
        showFullScreen();
    }

    showOnly(cameraId);
    syncFullscreenState();
    showFullscreenHint(cameraId.isEmpty()
                           ? tr("Esc leaves full screen · double-click a camera "
                                "to fill the screen")
                       : m_fullscreenFromTile && m_config.cameraList
                           ? tr("Esc leaves full screen")   // a double-click does too
                           : tr("Double-click for the grid · Esc leaves full screen"));
}

void MainWindow::leaveFullscreen()
{
    if (!m_fullscreen)
        return;

    m_fullscreen = false;
    m_fullscreenFromTile = false;

    setTilesImmersive(false);
    showOnly(cameraAlone());

    m_grid->setContentsMargins(4, 4, 4, 4);
    m_grid->setSpacing(4);

    if (m_fullscreenHint)
        m_fullscreenHint->hide();

    setWindowState(m_preFullscreenState);
    applyChrome();   // the bars come back as configured, not as they were left
    syncFullscreenState();
    if (m_fullscreenId.isEmpty())
        statusBar()->showMessage(tr("Grid view"), 4000);
}

void MainWindow::showOnly(const QString &cameraId)
{
    m_fullscreenId = m_tiles.contains(cameraId) ? cameraId : QString();
    updateCameraList();

    if (m_fullscreenId.isEmpty()) {
        for (auto *tile : std::as_const(m_tiles))
            tile->show();
        applyLayout();   // restores the cells and the stretch of every row
        return;
    }

    // Out of the layout entirely, not merely hidden: a hidden widget still
    // holds its cell, and the stretch on the rows and columns it left behind
    // would go on claiming their share of the window. The one camera left
    // would then fill its old cell and nothing more.
    for (auto *tile : std::as_const(m_tiles))
        m_grid->removeWidget(tile);
    for (int c = 0; c < m_grid->columnCount(); ++c)
        m_grid->setColumnStretch(c, c == 0 ? 1 : 0);
    for (int r = 0; r < m_grid->rowCount(); ++r)
        m_grid->setRowStretch(r, r == 0 ? 1 : 0);

    stopMicrophones(m_fullscreenId);   // their buttons are hidden
    for (auto it = m_tiles.cbegin(); it != m_tiles.cend(); ++it)
        it.value()->setVisible(it.key() == m_fullscreenId);
    m_grid->addWidget(m_tiles.value(m_fullscreenId), 0, 0);
}

QString MainWindow::cameraAlone() const
{
    if (m_fullscreen)
        return m_fullscreenId;
    if (!m_config.cameraList || m_tiles.contains(m_listedId))
        return m_config.cameraList ? m_listedId : QString();
    for (const CameraConfig &camera : m_config.active())
        if (m_tiles.contains(camera.id))
            return camera.id;
    return {};
}

void MainWindow::chooseCamera(const QString &cameraId)
{
    if (!m_config.cameraList || !m_tiles.contains(cameraId))
        return;
    m_listedId = cameraId;
    if (!m_fullscreen && m_fullscreenId != cameraId)
        showOnly(cameraId);
}

void MainWindow::updateCameraList()
{
    // Not the choice of anyone.
    const QSignalBlocker quiet(m_cameraList);
    int row = 0;
    for (const CameraConfig &camera : m_config.active()) {
        if (!m_tiles.contains(camera.id))
            continue;
        if (row == m_cameraList->count())
            m_cameraList->addItem(QString());
        QListWidgetItem *item = m_cameraList->item(row++);
        QString text = camera.label();
        // One that is not shown has nowhere else to say so.
        if (m_unreachable.contains(camera.id))
            text += QStringLiteral(" · ") + tr("not reachable");
        else if (const auto sources = m_eventSources.value(camera.id); !sources.isEmpty())
            text += QStringLiteral(" · ") +
                    (sources.size() == 1 && sources.contains(QStringLiteral("sound")) ? tr("sound") : tr("motion"));
        item->setText(text);
        item->setToolTip(text);
        item->setData(Qt::UserRole, camera.id);
        if (camera.id == m_fullscreenId)
            m_cameraList->setCurrentItem(item);
    }
    while (m_cameraList->count() > row)
        delete m_cameraList->takeItem(row);
    m_cameraList->setVisible(m_config.cameraList && !m_fullscreen && row > 0);
}

void MainWindow::beginUnseen()
{
    // A picture can only be drawn for once its widget has been on screen.
    if (!m_central->isVisible())
        return;
    for (auto *tile : std::as_const(m_tiles)) {
        if (!tile->isHidden() || !tile->isWaiting())
            continue;
        tile->setGeometry(m_central->rect());
        tile->lower();
        tile->show();
        tile->hide();
    }
}

void MainWindow::setTilesImmersive(bool on)
{
    for (auto *tile : std::as_const(m_tiles))
        tile->setImmersive(on);

    if (on) {
        if (!m_idleTimer) {
            m_idleTimer = new QTimer(this);
            m_idleTimer->setSingleShot(true);
            m_idleTimer->setInterval(3000);
            connect(m_idleTimer, &QTimer::timeout,
                    this, &MainWindow::hideFullscreenControls);
        }
        // On the application, not on the window: the picture is a surface of
        // its own and swallows what happens over it.
        qApp->installEventFilter(this);
        m_controlsVisible = false;   // so the call below actually shows them
        showFullscreenControls();
    } else {
        qApp->removeEventFilter(this);
        if (m_idleTimer)
            m_idleTimer->stop();
        if (m_cursorHidden) {
            QGuiApplication::restoreOverrideCursor();
            m_cursorHidden = false;
        }
        m_controlsVisible = true;
    }
}

void MainWindow::showFullscreenControls()
{
    if (!m_fullscreen)
        return;

    if (!m_controlsVisible) {
        m_controlsVisible = true;
        for (auto *tile : std::as_const(m_tiles))
            tile->setControlsVisible(true);
    }
    if (m_cursorHidden) {
        QGuiApplication::restoreOverrideCursor();
        m_cursorHidden = false;
    }
    m_idleTimer->start();
}

void MainWindow::hideFullscreenControls()
{
    if (!m_fullscreen)
        return;

    // Not while a menu is open over the picture: the pointer is on its way to
    // something, and taking it away mid-journey is unusable.
    if (QApplication::activePopupWidget()) {
        m_idleTimer->start();
        return;
    }
    // Nor while a camera is being turned. The pointer stays still on a held
    // arrow — that is what holding it means — and hiding the pad under it
    // would end the move.
    // Nor while the pointer rests on the controls themselves: it is there to
    // press something, and a click or two on the pad is no reason to take
    // the pad away. Over the picture, the countdown runs from the last
    // thing done, a release included.
    for (auto *tile : std::as_const(m_tiles)) {
        // Nor while the microphone is on: its button says so, and turns it off.
        if (tile->ptzHeld() || tile->pointerOnControls() || tile->microphoneLive()) {
            m_idleTimer->start();
            return;
        }
    }

    if (m_controlsVisible) {
        m_controlsVisible = false;
        for (auto *tile : std::as_const(m_tiles))
            tile->setControlsVisible(false);
    }
    if (m_fullscreenHint)
        m_fullscreenHint->hide();
    if (!m_cursorHidden) {
        QGuiApplication::setOverrideCursor(Qt::BlankCursor);
        m_cursorHidden = true;
    }
}

void MainWindow::syncFullscreenState()
{
    if (m_fullScreenAction) {
        QSignalBlocker block(m_fullScreenAction);
        m_fullScreenAction->setChecked(m_fullscreen);
    }
    if (m_leaveFullscreenAction)
        m_leaveFullscreenAction->setVisible(m_fullscreen);
}

void MainWindow::showFullscreenHint(const QString &text)
{
    if (!m_fullscreen)
        return;

    if (!m_fullscreenHint) {
        m_fullscreenHint = new QLabel(m_central);
        m_fullscreenHint->setAttribute(Qt::WA_TransparentForMouseEvents);
        m_fullscreenHint->setStyleSheet(
            QStringLiteral("QLabel { background:rgba(0,0,0,180); color:white;"
                           " border-radius:6px; padding:6px 14px;"
                           " font-weight:600; }"));
        m_hintTimer = new QTimer(this);
        m_hintTimer->setSingleShot(true);
        m_hintTimer->setInterval(4000);
        connect(m_hintTimer, &QTimer::timeout, this, [this] {
            if (m_fullscreenHint)
                m_fullscreenHint->hide();
        });
    }

    m_fullscreenHint->setText(text);
    m_fullscreenHint->adjustSize();
    m_fullscreenHint->show();
    m_fullscreenHint->raise();
    m_hintTimer->start();

    // Placed once the window has actually taken the screen; asked any earlier
    // it would be centred on the size the window had before.
    QTimer::singleShot(0, this, [this] {
        if (!m_fullscreenHint || !m_fullscreenHint->isVisible())
            return;
        m_fullscreenHint->move((m_central->width() - m_fullscreenHint->width()) / 2,
                               24);
        m_fullscreenHint->raise();
    });
}

// ── events ──────────────────────────────────────────────────────────────────

void MainWindow::dispatchActions(const CameraConfig &camera, const QString &type, bool active,
                                 const QString &recording, const QString &still)
{
    // A camera either follows the house rule or replaces it — see CameraConfig.
    const ActionConfig &actions =
        camera.useGlobalActions ? m_config.actions : camera.actions;
    if (!actions.anyEnabled())
        return;

    EventContext context;
    context.cameraName = camera.label();
    context.cameraId = camera.id;
    context.host = camera.host;
    context.timestamp = QDateTime::currentDateTime().toString(Qt::ISODate);
    context.eventType = type;
    context.active = active;
    context.recordingPath = recording;
    context.imagePath = still;
    if (const EventEntry *event = m_eventLog->open(type, camera.id))
        context.kinds = event->kinds;

    m_dispatcher->dispatch(actions, context);
}

void MainWindow::beginMotionRecording(const CameraConfig &camera)
{
    // With a buffer running, the recording is cut out of it when the event is
    // over. That is the only way the seconds *before* the trigger can be in
    // the file: by then they are already on disk.
    if (SegmentBuffer *buffer = bufferFor(camera.id)) {
        if (m_bufferedStart.contains(camera.id))
            return;   // the same event, still going
        const QDateTime from = QDateTime::currentDateTime().addSecs(
            -qMax(0, camera.recordPreSeconds));
        const QString path = recordingPathFor(camera, from);
        if (path.isEmpty()) {
            statusBar()->showMessage(
                tr("Cannot create %1").arg(m_config.effectiveRecordDir()), 8000);
            return;
        }
        buffer->holdFrom(from);
        m_bufferedStart.insert(camera.id, from);
        m_bufferedPath.insert(camera.id, path);
        if (auto *tile = m_tiles.value(camera.id))
            tile->setRecording(true);
        foundRecordings(camera.id);
        return;
    }

    if (isRecording(camera.id))
        return;

    const QString path = recordingPathFor(camera);
    if (path.isEmpty()) {
        statusBar()->showMessage(
            tr("Cannot create %1").arg(m_config.effectiveRecordDir()), 8000);
        return;
    }
    if (recorderFor(camera)->start(camera, path))
        m_motionRecordings.insert(camera.id);
}

SegmentBuffer *MainWindow::bufferFor(const QString &cameraId) const
{
    return m_buffers.value(cameraId);
}

void MainWindow::reconcileBuffers()
{
    QSet<QString> wanted;
    for (const CameraConfig &camera : m_config.active()) {
        const bool preRoll = camera.recordOnMotion && camera.recordPreSeconds > 0;
        if (!preRoll && !camera.continuousRecording)
            continue;
        if (!camera.hasStream())
            continue;

        SegmentBuffer::Settings settings;
        if (camera.continuousRecording) {
            // The archive doubles as the pre-roll buffer, so one connection
            // serves both. Its files are minutes long because a day of
            // six-second segments is a folder nobody can use.
            adoptOldContinuousDir(camera);
            settings.directory = continuousDirFor(camera);
            settings.segmentSeconds =
                qBound(1, camera.continuousSegmentMinutes, 60) * 60;
            settings.retentionSeconds =
                qint64(qBound(1, camera.continuousRetentionHours, 720)) * 3600;
        } else {
            // Pre-roll only: short segments, kept just long enough to cover
            // the roll plus the time it takes to notice and cut.
            settings.directory = m_config.effectiveRecordDir() +
                                 QStringLiteral("/.buffer/") + camera.id;
            settings.segmentSeconds = 6;
            settings.retentionSeconds = camera.recordPreSeconds + 120;
        }

        SegmentBuffer *buffer = m_buffers.value(camera.id);
        if (!buffer) {
            buffer = new SegmentBuffer(this);
            const QString name = camera.label();
            connect(buffer, &SegmentBuffer::extracted, this,
                    [this](const QString &path) {
                        statusBar()->showMessage(
                            tr("Saved %1").arg(QFileInfo(path).fileName()), 5000);
                    });
            connect(buffer, &SegmentBuffer::failed, this,
                    [this, name](const QString &why) {
                        statusBar()->showMessage(
                            QStringLiteral("%1: %2").arg(name, why), 8000);
                    });
            m_buffers.insert(camera.id, buffer);
        }
        buffer->start(camera, settings);
        wanted.insert(camera.id);
    }

    // Cameras that no longer buffer, or have gone entirely.
    const QStringList running = m_buffers.keys();
    for (const QString &id : running) {
        if (wanted.contains(id))
            continue;
        m_buffers.take(id)->deleteLater();
        m_bufferedStart.remove(id);
        m_bufferedPath.remove(id);
    }
}

void MainWindow::finishBufferedRecording(const CameraConfig &camera)
{
    if (!m_bufferedStart.contains(camera.id))
        return;

    SegmentBuffer *buffer = bufferFor(camera.id);
    const QDateTime from = m_bufferedStart.take(camera.id);
    const QString path = m_bufferedPath.take(camera.id);
    if (auto *tile = m_tiles.value(camera.id))
        tile->setRecording(false);
    if (!buffer || path.isEmpty())
        return;

    buffer->extract(from, QDateTime::currentDateTime(), path);
}

void MainWindow::scheduleRecordingStop(const CameraConfig &camera)
{
    if (!m_bufferedStart.contains(camera.id) &&
        !m_motionRecordings.contains(camera.id))
        return;

    QTimer *timer = m_stopTimers.value(camera.id);
    if (!timer) {
        timer = new QTimer(this);
        timer->setSingleShot(true);
        const QString id = camera.id;
        connect(timer, &QTimer::timeout, this, [this, id] {
            // Two ways a recording ends, depending on where it came from.
            if (m_bufferedStart.contains(id)) {
                if (const CameraConfig *c = cameraById(id))
                    finishBufferedRecording(*c);
                return;
            }
            if (auto *recorder = m_recorders.value(id))
                recorder->stop();   // reports through Recorder::stopped
        });
        m_stopTimers.insert(camera.id, timer);
    }
    timer->start(qMax(0, camera.recordTrailingSeconds) * 1000);
}

Recorder *MainWindow::recorderFor(const CameraConfig &camera)
{
    if (auto *existing = m_recorders.value(camera.id))
        return existing;

    auto *recorder = new Recorder(this);
    const QString id = camera.id;
    const QString name = camera.label();

    connect(recorder, &Recorder::started, this, [this, id](const QString &path) {
        if (auto *tile = m_tiles.value(id))
            tile->setRecording(true);
        foundRecordings(id);
        statusBar()->showMessage(tr("Recording %1").arg(path), 5000);
    });
    connect(recorder, &Recorder::stopped, this,
            [this, id, name](const QString &path) {
                m_motionRecordings.remove(id);
                if (auto *tile = m_tiles.value(id))
                    tile->setRecording(false);
                if (path.isEmpty())
                    return;
                statusBar()->showMessage(tr("Saved %1").arg(path), 6000);
                m_eventLog->note(QStringLiteral("recording"), id, name,
                                 tr("Recording stopped"), path);
            });
    connect(recorder, &Recorder::failed, this, [this, id, name](const QString &why) {
        m_motionRecordings.remove(id);
        if (auto *tile = m_tiles.value(id))
            tile->setRecording(false);
        statusBar()->showMessage(tr("%1: %2").arg(name, why), 10000);
        m_eventLog->note(QStringLiteral("error"), id, name, why);
    });

    m_recorders.insert(camera.id, recorder);
    return recorder;
}

bool MainWindow::isRecording(const QString &cameraId) const
{
    auto *recorder = m_recorders.value(cameraId);
    return recorder && recorder->isRecording();
}

QString MainWindow::activeRecording(const QString &cameraId) const
{
    // A buffered recording has a name before it has a file: it is cut once
    // the event is over, and the log entry is written while it is going on.
    if (m_bufferedPath.contains(cameraId))
        return m_bufferedPath.value(cameraId);
    auto *recorder = m_recorders.value(cameraId);
    return recorder && recorder->isRecording() ? recorder->path() : QString();
}

QString MainWindow::labelForPath(const CameraConfig &camera)
{
    QString safe = camera.label();
    // A camera called "Front / Drive" would otherwise become a directory.
    safe.replace(QRegularExpression(QStringLiteral("[^\\w.-]")),
                 QStringLiteral("_"));
    return safe;
}

QString MainWindow::safeName(const CameraConfig &camera)
{
    QString id = camera.id.left(8);
    id.replace(QRegularExpression(QStringLiteral("[^\\w.-]")), QStringLiteral("_"));
    return labelForPath(camera) + QLatin1Char('-') + id;
}

QString MainWindow::recordingPathFor(const CameraConfig &camera, const QDateTime &from) const
{
    const QString dir = m_config.effectiveRecordDir();
    if (!QDir().mkpath(dir))
        return {};

    // To the second, and one camera can start two recordings in one: a stop
    // and a fresh start, or a manual one beside an event's. The second gets
    // a number rather than the first's file.
    const QString base = QStringLiteral("%1/%2-%3")
                             .arg(dir, safeName(camera),
                                  from.toString(
                                      kRecordingStamp));
    // Taken also when it is only spoken for: a recording made from the
    // buffer has its name from the start of the event, and its file only
    // once the event is over.
    const auto taken = [this](const QString &candidate) {
        if (QFileInfo::exists(candidate))
            return true;
        for (const QString &reserved : std::as_const(m_bufferedPath))
            if (reserved == candidate)
                return true;
        return false;
    };
    QString path = base + QStringLiteral(".mkv");
    for (int n = 2; taken(path); ++n)
        path = QStringLiteral("%1-%2.mkv").arg(base).arg(n);
    return path;
}

void MainWindow::showMoment(const QString &cameraId, const QDateTime &when)
{
    showRecordings(cameraId, when);
}

void MainWindow::showEventLog()
{
    EventLogDialog dialog(m_config, m_eventLog, this);
    connect(&dialog, &EventLogDialog::watchRequested, this, &MainWindow::showMoment,
            Qt::QueuedConnection);
    dialog.exec();
}

void MainWindow::showRecordings(QString cameraId, const QDateTime &when)
{
    QList<FootageCamera> cameras;
    for (const CameraConfig &camera : m_config.active())
        cameras.append({camera, continuousDirFor(camera), m_config.effectiveRecordDir(),
                        safeName(camera) + QLatin1Char('-')});
    if (cameras.isEmpty()) {
        statusBar()->showMessage(tr("No cameras configured"), 5000);
        return;
    }
    const bool open = m_playback;
    if (open) {
        m_playback->setCameras(cameras);
    } else {
        m_playback = new PlaybackWindow(cameras, m_eventLog, m_config.mpvHwdecValue(), this);
        m_playback->setAttribute(Qt::WA_DeleteOnClose);
    }
    // Before it plays: the picture needs a window to be drawn in.
    m_playback->show();
    m_playback->raise();
    m_playback->activateWindow();
    // One that is open already goes on with what it does, unless told where to.
    if (when.isValid()) {
        m_playback->showEvent(cameraId, when);
        return;
    }
    if (cameraId.isEmpty() && !open)
        cameraId = m_tiles.contains(m_fullscreenId) ? m_fullscreenId : cameras.first().camera.id;
    if (!open || (!cameraId.isEmpty() && cameraId != m_playback->cameraId()))
        m_playback->showLatest(cameraId);
}

QString MainWindow::continuousDirFor(const CameraConfig &camera) const
{
    // Its own folder per camera, apart from the event recordings: one is
    // browsed by hand, the other is listed in the event log, and mixing
    // thousands of archive files in with them would bury the events.
    return m_config.effectiveRecordDir() + QStringLiteral("/continuous/") +
           safeName(camera);
}

void MainWindow::adoptOldContinuousDir(const CameraConfig &camera) const
{
    const QString root = m_config.effectiveRecordDir() + QStringLiteral("/continuous/");
    const QString old = root + labelForPath(camera);
    if (!QFileInfo(old).isDir())
        return;
    // A camera named like another's new folder ("Office-cam00001") would
    // find that camera's live archive here.
    for (const CameraConfig &other : m_config.cameras) {
        if (continuousDirFor(other) == old)
            return;
    }
    const auto retentionOf = [](const CameraConfig &c) {
        return qint64(qBound(1, c.continuousRetentionHours, 720)) * 3600;
    };
    bool shared = false;
    qint64 retention = retentionOf(camera);
    for (const CameraConfig &other : m_config.cameras) {
        if (other.id != camera.id && labelForPath(other) == labelForPath(camera)) {
            shared = true;
            retention = qMax(retention, retentionOf(other));
        }
    }

    if (!shared) {
        const QString now = continuousDirFor(camera);
        if (QFileInfo::exists(now))
            return;
        if (QDir().rename(old, now))
            LEO_INFO(Record, camera.label(),
                     QStringLiteral("Archive folder renamed to %1").arg(now));
        return;
    }

    // One that two cameras of the same name wrote into holds both their
    // segments, and nothing here can tell them apart, so it stays where it
    // is. Nothing writes to it any more, though, so nothing else would ever
    // prune it: drop each segment once the longest retention of the cameras
    // that shared it has passed since its last write (when it ended), so
    // neither loses footage sooner than it asked. Once empty, it goes.
    const QDateTime cutoff = QDateTime::currentDateTime().addSecs(-retention);
    QDir dir(old);
    int removed = 0;
    const QFileInfoList files =
        dir.entryInfoList({QStringLiteral("seg-*.mkv")}, QDir::Files);
    for (const QFileInfo &file : files) {
        if (file.lastModified() < cutoff && QFile::remove(file.absoluteFilePath()))
            ++removed;
    }
    if (removed > 0)
        LEO_DEBUG(Record, camera.label(),
                  QStringLiteral("Dropped %1 expired segment(s) from %2").arg(removed).arg(old));
    if (dir.isEmpty() && QDir().rmdir(old))
        LEO_INFO(Record, camera.label(),
                 QStringLiteral("Old shared archive folder %1 emptied and removed").arg(old));
}

void MainWindow::onRecordToggled(const QString &cameraId, bool recording)
{
    const CameraConfig *camera = cameraById(cameraId);
    if (!camera)
        return;

    if (!recording) {
        // A manual stop must not be undone seconds later by the trailing
        // timer of a motion event.
        if (auto *timer = m_stopTimers.value(cameraId))
            timer->stop();
        // Whichever kind is running. A buffered event still has to be cut,
        // or pressing stop would throw the event away rather than end it.
        if (m_bufferedStart.contains(cameraId)) {
            if (const CameraConfig *c = cameraById(cameraId))
                finishBufferedRecording(*c);
        }
        if (auto *recorder = m_recorders.value(cameraId))
            recorder->stop();
        m_recordAllAction->setChecked(false);
        return;
    }

    if (isRecording(cameraId))
        return;

    const QString path = recordingPathFor(*camera);
    if (path.isEmpty()) {
        statusBar()->showMessage(
            tr("Cannot create %1").arg(m_config.effectiveRecordDir()), 8000);
        if (auto *tile = m_tiles.value(cameraId))
            tile->setRecording(false);
        return;
    }
    if (!recorderFor(*camera)->start(*camera, path)) {
        if (auto *tile = m_tiles.value(cameraId))
            tile->setRecording(false);
        return;
    }

    m_eventLog->note(QStringLiteral("recording"), camera->id, camera->label(),
                     tr("Recording started"), path);
}

void MainWindow::toggleRecordAll()
{
    // Mixed state counts as "not recording", so one press starts everything.
    bool anyRecording = false;
    for (auto it = m_tiles.cbegin(); it != m_tiles.cend(); ++it)
        anyRecording = anyRecording || isRecording(it.key());

    const bool start = !anyRecording;
    for (auto it = m_tiles.cbegin(); it != m_tiles.cend(); ++it) {
        if (isRecording(it.key()) != start)
            onRecordToggled(it.key(), start);
    }
    m_recordAllAction->setChecked(start);
    statusBar()->showMessage(start ? tr("Recording all cameras")
                                   : tr("Recording stopped"), 5000);
}

QString MainWindow::captureEventStill(const CameraConfig &camera)
{
    auto *tile = m_tiles.value(camera.id);
    if (!tile)
        return {};

    const QString dir = m_config.effectiveRecordDir() + QStringLiteral("/stills");
    if (!QDir().mkpath(dir))
        return {};

    // A motion and a sound event in the same second each get their own.
    const QString base = QStringLiteral("%1/%2-%3")
                             .arg(dir, safeName(camera),
                                  QDateTime::currentDateTime().toString(
                                      kRecordingStamp));
    QString path = base + QStringLiteral(".jpg");
    for (int n = 2; QFileInfo::exists(path); ++n)
        path = QStringLiteral("%1-%2.jpg").arg(base).arg(n);

    return tile->saveScreenshot(path) ? path : QString();
}

void MainWindow::raiseForEvent(const QString &cameraId)
{
    // The one it is about, not the one looked at last. Full screen stays with
    // its camera, as does someone who speaks through one or turns it.
    if (!m_fullscreen && std::none_of(m_tiles.cbegin(), m_tiles.cend(), [](const VideoTile *tile) {
            return tile->microphoneLive() || tile->ptzHeld();
        }))
        chooseCamera(cameraId);
    if (m_config.raiseMode == QLatin1String("fullscreen")) {
        show();   // it may have been sitting in the tray
        // Through the same door as F11, so the chrome goes and Escape works.
        // Raising a window into a full screen nobody could leave was the one
        // way to end up trapped without a menu bar.
        enterFullscreen(m_fullscreenId);
    } else {
        showNormal();   // restores whatever geometry the window had
    }
    raise();
    activateWindow();
}

void MainWindow::raiseEvent(const CameraConfig &camera, const QString &type,
                            const QString &message, bool active)
{
    if (!active) {
        // Tell the outside world it is over: a webhook or MQTT consumer needs
        // the falling edge to close its own state.
        dispatchActions(camera, type, false, QString(), QString());
        m_eventLog->finish(type, camera.id);
        // Not while another source still reports something: that event is
        // still under way, and its recording with it.
        if (camera.recordOnMotion && m_eventSources.value(camera.id).isEmpty())
            scheduleRecordingStop(camera);
        return;
    }

    // Continuing activity cancels a pending stop, so one event stays one file.
    if (auto *timer = m_stopTimers.value(camera.id))
        timer->stop();

    if (camera.recordOnMotion)
        beginMotionRecording(camera);

    auto *tile = m_tiles.value(camera.id);
    const QString recording = activeRecording(camera.id);

    EventEntry entry;
    entry.time = QDateTime::currentDateTime();
    entry.cameraId = camera.id;
    entry.cameraName = camera.label();
    entry.type = type;
    entry.message = message;
    if (type == QLatin1String("motion"))
        entry.kinds = m_recognisedFirst.take(camera.id);
    entry.videoPath = recording;
    entry.imagePath = captureEventStill(camera);
    m_eventLog->begin(entry);

    if (m_config.flashOnMotion && tile)
        tile->flashAlert(m_config.flashMilliseconds);
    if (m_config.soundOnMotion)
        m_sound->play(m_config.effectiveSoundFile());

    // Actions last, so they can refer to the still and the recording.
    dispatchActions(camera, type, true, recording, entry.imagePath);

    statusBar()->showMessage(tr("%1 at %2").arg(message, camera.label()), 8000);
    notifyEvent(camera, entry);
    if (m_config.raiseOnMotion)
        raiseForEvent(camera.id);
}

namespace {

/// Whether `then` was less than so many seconds ago. Not if the clock has been
/// set back since: that could take hours to come true again.
bool within(int seconds, const QDateTime &then, const QDateTime &now)
{
    return then.isValid() && then <= now && then.secsTo(now) < seconds;
}

} // namespace

void MainWindow::notifyEvent(const CameraConfig &camera, const EventEntry &event)
{
    // Wayland does not say "minimised", only that there is nothing to draw for.
    const bool hidden = !isVisible() || isMinimized() || !windowHandle()->isExposed();
    const bool wanted = m_config.notifyEvents == QLatin1String("hidden")
                            ? hidden
                            : m_config.notifyEvents == QLatin1String("behind") &&
                                  !QApplication::activeWindow();
    if (!wanted)
        return;
    Notified &last = m_notified[camera.id];
    const QDateTime now = QDateTime::currentDateTime();
    const bool recent = within(60, last.at, now);
    if (!recent)
        last.kinds.clear();
    const bool news = std::any_of(event.kinds.cbegin(), event.kinds.cend(), [&](const QString &kind) {
        return !last.kinds.contains(kind);
    });
    if (recent && !news)
        return;
    last.at = now;
    last.event = event.time;
    last.kinds += event.kinds;
    m_notifier->show(QStringLiteral("event/") + camera.id, event.message, camera.label());
}

void MainWindow::onNotificationClicked(const QString &key)
{
    if (raiseOpenDialog())
        return;
    // Minimised, it would keep the recordings out of sight too. In the tray it
    // can stay there.
    if (isVisible())
        bringToFront();
    const QString id = key.section(QLatin1Char('/'), 1);
    if (key.startsWith(QLatin1String("event/")) && isActive(id))
        showMoment(id, m_notified.value(id).event);
    else
        bringToFront();
}

void MainWindow::onReachable(const QString &cameraId, bool reachable)
{
    const QString type = QStringLiteral("unreachable");
    if (reachable) {
        if (!m_unreachable.remove(cameraId))
            return;
        m_eventLog->finish(type, cameraId);
    } else {
        if (m_unreachable.contains(cameraId))
            return;   // the tile is a new one, the trouble is not
        m_unreachable.insert(cameraId);
        const CameraConfig *camera = cameraById(cameraId);
        EventEntry entry;
        entry.cameraId = cameraId;
        entry.cameraName = camera ? camera->label() : cameraId;
        entry.type = type;
        entry.message = tr("The camera cannot be reached");
        m_eventLog->begin(entry);
    }
    updateCameraList();
    // Not put off by each further one: that could be for good.
    if (!m_unreachableTimer.isActive() || m_unreachableTimer.remainingTime() > 10000)
        m_unreachableTimer.start(10000);
}

void MainWindow::notifyUnreachable()
{
    // One that comes and goes is told about now and then, not each time.
    constexpr int kAgain = 600;
    const QDateTime now = QDateTime::currentDateTime();
    QStringList gone, back, held;
    bool news = false;
    for (const CameraConfig &camera : m_config.active()) {
        if (!m_unreachable.contains(camera.id)) {
            if (m_unreachableTold.remove(camera.id))
                back << camera.label();
            continue;
        }
        gone << camera.label();   // the ones told before too: this takes their place
        if (m_unreachableTold.contains(camera.id))
            continue;
        if (within(kAgain, m_lastTold.value(camera.id), now)) {
            held << camera.id;
        } else {
            news = true;
            m_unreachableTold.insert(camera.id);
            m_lastTold.insert(camera.id, now);
        }
    }
    if (news || !back.isEmpty()) {
        for (const QString &id : std::as_const(held))
            m_unreachableTold.insert(id);   // named along with the others
    } else if (!held.isEmpty()) {
        m_unreachableTimer.start(kAgain * 1000);   // should it stay away
    }
    const QString key = QStringLiteral("unreachable");
    // Whoever has leolink in front of them sees it there.
    if (!m_config.notifyUnreachable || QApplication::activeWindow()) {
        m_notifier->withdraw(key);
        return;
    }
    if (!news && back.isEmpty())
        return;
    const QString again = back.join(QStringLiteral(", "));
    if (gone.isEmpty())
        m_notifier->show(key, tr("Can be reached again"), again);
    else
        m_notifier->show(key, tr("Cannot be reached"),
                         gone.join(QStringLiteral(", ")) +
                             (again.isEmpty() ? QString()
                                              : QLatin1Char('\n') + tr("Can be reached again: %1").arg(again)));
}

void MainWindow::beginRestartHold()
{
    m_holding = !m_config.reportAgainOnRestart;
}

void MainWindow::endRestartHold()
{
    // Taken whatever happens below, so a later restart never acts on it.
    const QSet<QString> cut = std::exchange(m_cutRecordings, {});
    if (!m_holding)
        return;
    m_holding = false;
    // A camera no longer shown has nobody left to report for it.
    QSet<QString> live;
    for (const CameraConfig &camera : m_config.active())
        live.insert(camera.id);
    for (const QString &id : m_heldOff.keys()) {
        if (!live.contains(id)) {
            const QSet<QString> sources = m_heldOff.take(id);
            for (const QString &source : sources)
                onEventSource(id, source, false);
        }
    }
    // A rebuilt grid stopped every recorder, and an event carried across it
    // raises nothing that would start one again: it records on in a new file.
    // Only a recording the rebuild cut short — not one stopped by hand.
    for (const QString &id : cut) {
        const CameraConfig *camera = cameraById(id);
        if (camera && camera->recordOnMotion && m_eventSources.contains(id))
            beginMotionRecording(*camera);
    }
    if (m_heldOff.isEmpty())
        return;
    if (!m_holdTimer) {
        m_holdTimer = new QTimer(this);
        m_holdTimer->setSingleShot(true);
        connect(m_holdTimer, &QTimer::timeout, this, &MainWindow::releaseHeld);
    }
    m_holdTimer->start(m_restartHoldMs);
}

void MainWindow::releaseHeld()
{
    const auto held = std::exchange(m_heldOff, {});
    for (auto it = held.cbegin(); it != held.cend(); ++it)
        for (const QString &source : it.value())
            onEventSource(it.key(), source, false);
}

void MainWindow::onEventSource(const QString &cameraId, const QString &source, bool active)
{
    // Restarting: an "off" from a source being stopped is held, not acted on.
    if (m_holding && !active && m_eventSources.value(cameraId).contains(source)) {
        m_heldOff[cameraId].insert(source);
        return;
    }
    // A fresh report settles what was held: "on" carries the event on as it
    // was, "off" ends it below.
    if (auto held = m_heldOff.find(cameraId); held != m_heldOff.end()) {
        held->remove(source);
        if (held->isEmpty())
            m_heldOff.erase(held);
    }
    QSet<QString> &on = m_eventSources[cameraId];
    const auto motion = [&on] {
        return on.contains(QStringLiteral("camera")) || on.contains(QStringLiteral("local"));
    };
    const bool motionBefore = motion();
    const bool soundBefore = on.contains(QStringLiteral("sound"));
    if (active)
        on.insert(source);
    else
        on.remove(source);
    const bool motionNow = motion();
    const bool soundNow = on.contains(QStringLiteral("sound"));
    const bool anything = !on.isEmpty();
    if (!anything)
        m_eventSources.remove(cameraId);   // before raiseEvent() looks

    if (auto *tile = m_tiles.value(cameraId))
        tile->setMotionActive(anything);
    updateCameraList();

    const CameraConfig *camera = cameraById(cameraId);
    if (!camera) {
        // Gone from the settings in the middle of an event: it ends here.
        m_recognisedFirst.remove(cameraId);
        if (!motionNow)
            m_eventLog->finish(QStringLiteral("motion"), cameraId);
        if (!soundNow)
            m_eventLog->finish(QStringLiteral("sound"), cameraId);
        return;
    }

    // With "both" sources, either can start the motion event and it ends
    // with the last of them; a second report of the same state does nothing.
    if (motionNow != motionBefore)
        raiseEvent(*camera, QStringLiteral("motion"),
                   detectionMessage(m_recognisedFirst.value(cameraId)), motionNow);
    if (soundNow != soundBefore)
        raiseEvent(*camera, QStringLiteral("sound"), tr("Sound detected"), soundNow);
}

void MainWindow::onRecognised(const QString &cameraId, const QStringList &kinds)
{
    const QString motion = QStringLiteral("motion");
    if (!m_eventLog->open(motion, cameraId)) {
        // The motion this belongs to is the next thing said.
        m_recognisedFirst.insert(cameraId, kinds);
        return;
    }
    // Nothing new: reported again by a restarted detection, or one kind gone
    // and back.
    if (!m_eventLog->recognise(cameraId, kinds))
        return;

    const CameraConfig *camera = cameraById(cameraId);
    const EventEntry *open = m_eventLog->open(motion, cameraId);
    if (!camera || !open)
        return;
    statusBar()->showMessage(tr("%1 at %2").arg(open->message, camera->label()), 8000);
    notifyEvent(*camera, *open);
    const ActionConfig &actions =
        camera->useGlobalActions ? m_config.actions : camera->actions;
    if (actions.againWhenRecognised)
        dispatchActions(*camera, motion, true, open->videoPath, open->imagePath);
}

// ── actions ─────────────────────────────────────────────────────────────────

bool MainWindow::raiseOpenDialog()
{
    // The tray menu is outside every window, so a modal dialog does not stop
    // it: a second Cameras dialog opened over the first (two copies of the
    // settings, the last one saved winning), and Quit tore the cameras down
    // underneath a dialog still showing one of them. Whatever is open comes
    // forward instead, to be finished first.
    // One still being built counts as open: it is on its way to the front.
    if (m_dialogOpening)
        return true;
    QWidget *open = QApplication::activeModalWidget();
    if (!open)
        return false;
    open->show();
    open->raise();
    open->activateWindow();
    return true;
}

void MainWindow::openSettings()
{
    if (raiseOpenDialog())
        return;
    // Building it asks the keyring whether it is there, which may take up to
    // 20 s on a desktop whose keyring does not answer. Meanwhile a second
    // Cameras… is not opened, and the pointer says that something is under way.
    m_dialogOpening = true;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    SettingsDialog dialog(m_config, this);
    QApplication::restoreOverrideCursor();
    m_dialogOpening = false;
    // Not held for the dialog's Save: Cancel there would leave everything
    // signing in with the old password, and the next save of anything would
    // write it back over the new one in the file.
    connect(&dialog, &SettingsDialog::credentialsChanged,
            this, &MainWindow::keepCredentials);
    if (dialog.exec() != QDialog::Accepted)
        return;
    // Entries go only once the file holds what replaced them: a password
    // brought out of the keyring is in nothing but memory until then.
    if (applyConfig(dialog.result())) {
        for (const QString &key : dialog.keyringToForget())
            Keyring::remove(key);
    }
}

void MainWindow::openPreferences()
{
    if (raiseOpenDialog())
        return;
    PreferencesDialog dialog(m_config, this);
    if (dialog.exec() != QDialog::Accepted)
        return;

    applyConfig(dialog.result());

    // Hiding every way back into the settings would be a trap.
    if (!m_config.showMenuBar && !m_config.showToolBar) {
        QMessageBox::information(
            this, tr("Menu bar hidden"),
            tr("With both the menu bar and the toolbar hidden, press Ctrl+M "
               "to bring the menu back."));
    }
}

/// Takes a configuration from any of the three dialogs and makes it the one in
/// force. Shared on purpose: the camera list, the settings window and a single
/// camera's own dialog all hand back a whole Config, and each of them used to
/// need the same dozen lines to put it into effect.
void MainWindow::keepCredentials(const CameraConfig &changed)
{
    Config next = m_config;
    for (CameraConfig &camera : next.cameras) {
        if (camera.id != changed.id)
            continue;
        // Not onto an entry since pointed at another device or account.
        if (camera.host != changed.host || camera.user != changed.user)
            return;
        camera.password = changed.password;
        camera.passwordSource = changed.passwordSource;
        camera.passwordEpoch = changed.passwordEpoch;
        applyConfig(next);
        return;
    }
}

bool MainWindow::applyConfig(const Config &next)
{
    // Kept so the reconciliation can tell what actually changed.
    const Config previous = m_config;
    QHash<QString, CameraConfig> watched;
    for (const CameraConfig &camera : m_config.active())
        watched.insert(camera.id, camera);

    // What a camera offers was asked with its old address and login. A camera
    // whose login has changed is asked again — with the old password it may
    // well have been let in nowhere, and that answer would otherwise stand
    // until leolink restarts.
    for (const CameraConfig &camera : next.cameras) {
        for (const CameraConfig &was : previous.cameras) {
            if (was.id == camera.id && !was.sameLogin(camera)) {
                m_caps.remove(was.host);
                m_caps.remove(camera.host);
            }
        }
    }

    m_config = next;
    const bool saved = m_config.save();
    if (!saved) {
        QMessageBox::warning(this, tr("Cannot save"),
                             tr("Settings could not be written to %1.")
                                 .arg(Config::path()));
    }
    // What the cameras offer lives here, not in the file the dialog edited,
    // so it is put back on every camera before anything below looks at it.
    attachCapabilities(m_config);
    // Not back to the grid here: the camera filling the screen stays, once
    // the grid is reconciled below. If it is the one just deleted, that brings
    // the others back instead, so none is left hidden for good.

    if (m_menuBarAction)
        m_menuBarAction->setChecked(m_config.showMenuBar);
    if (m_toolBarAction)
        m_toolBarAction->setChecked(m_config.showToolBar);
    if (m_statusBarAction)
        m_statusBarAction->setChecked(m_config.showStatusBar);
    if (m_cameraListAction)
        m_cameraListAction->setChecked(m_config.cameraList);
    if (m_framelessAction)
        m_framelessAction->setChecked(m_config.frameless);

    applyChrome();

    // Not a rebuild. Tearing the grid down and building it again restarted
    // every stream on every visit to this dialog — rename one camera and all of
    // them went black for a few seconds. The tiles already know how to take a
    // new configuration and only restart when the stream itself has changed;
    // they were simply never asked.
    // A camera on an address not asked yet — just added, or moved — is asked
    // first, so its tile opens over what it actually has.
    //
    // That can take seconds. What is being said through a camera that is gone,
    // or is another one now, ends before it.
    const QStringList talking = m_talkers.keys();
    for (const QString &id : talking) {
        bool same = false;
        for (const CameraConfig &camera : m_config.active()) {
            for (const CameraConfig &was : previous.cameras)
                same = same || (camera.id == id && was.id == id && camera.sameLogin(was) &&
                                camera.channel == was.channel);
        }
        if (!same)
            stopTalking(id);
    }
    probeCameras([this, previous, watched] {
        reconcileGrid(previous);
        reconcileWatchers(watched);
        reconcileBuffers();
        reconcileClients(watched);
    });
    return saved;
}

void MainWindow::reprobeCustomCameras()
{
    bool wanted = false;
    for (const CameraConfig &camera : m_config.active())
        wanted = wanted || (camera.transport == QLatin1String("custom") &&
                            !m_caps.value(camera.host).known);
    if (!wanted)
        return;
    probeCameras([this] {
        startWatchers();
        askAboutPtz();
        askAboutSpeakers();
    }, true);
}

void MainWindow::probeCameras(const std::function<void()> &then, bool unknownCustomOnly)
{
    // One camera per address is enough to ask: it is the same device.
    QHash<QString, CameraConfig> toAsk;
    for (const CameraConfig &camera : m_config.active()) {
        const Capabilities &caps = m_caps.value(camera.host);
        // The retry leaves refused logins alone, so as not to repeat them.
        if (unknownCustomOnly &&
            (camera.transport != QLatin1String("custom") || caps.known))
            continue;
        if ((!caps.known || caps.unconfirmed) && !toAsk.contains(camera.host))
            toAsk.insert(camera.host, camera);
    }
    if (toAsk.isEmpty()) {
        attachCapabilities(m_config);
        then();
        return;
    }

    // The grid waits for the answers, but not for long: a device that accepts
    // the connection and then answers slowly, or not at all, would otherwise
    // keep every camera black. One that has not answered by then starts as one
    // not asked yet, which is what leolink did before it asked, and its answer
    // is kept for whatever opens next.
    auto remaining = std::make_shared<int>(int(toAsk.size()));
    auto done = std::make_shared<bool>(false);
    QTimer::singleShot(kProbeWaitMs, this, [this, done, then] {
        if (*done)
            return;
        *done = true;
        LEO_WARN(App, QString(),
                 QStringLiteral("Not every camera said what it offers within %1 s; "
                                "starting without waiting for the rest")
                     .arg(kProbeWaitMs / 1000));
        attachCapabilities(m_config);
        then();
    });
    for (const CameraConfig &camera : std::as_const(toAsk)) {
        // Resolved here, not on the worker: a keyring or a password command
        // wants the interface thread.
        const QString secret = camera.secret();
        // The worker only asks; the answer is collected here, through its
        // finished signal. Posting it back from the worker to `this` would
        // reach a window already destroyed if it closed while a slow camera
        // was still being asked, and crash.
        auto answer = std::make_shared<Capabilities>();
        QThread *worker = QThread::create([camera, secret, answer] {
            *answer = CameraProbe::run(camera, secret);
        });
        connect(worker, &QThread::finished, this,
                [this, camera, answer, remaining, done, then] {
            const Capabilities caps = *answer;
            m_caps.insert(camera.host, caps);
            CameraConfig described = camera;
            described.caps = caps;
            LEO_INFO(App, camera.label(), CameraProbe::describe(described));
            if (*done) {
                attachCapabilities(m_config);
                return;
            }
            if (--*remaining == 0) {
                *done = true;
                attachCapabilities(m_config);
                then();
            }
        });
        connect(worker, &QThread::finished, worker, &QObject::deleteLater);
        worker->start();
    }
}

void MainWindow::attachCapabilities(Config &config) const
{
    for (CameraConfig &camera : config.cameras) {
        const Capabilities caps = m_caps.value(camera.host);
        // What has failed is kept per camera, not per address: two entries on
        // one device can be on different streams, and one of them not playing
        // over a transport says nothing about the other.
        const QStringList failed = camera.caps.failed;
        camera.caps = caps;
        camera.caps.failed = failed;
    }
}

void MainWindow::onTransportFailed(const QString &cameraId, const QString &transport)
{
    for (CameraConfig &camera : m_config.cameras) {
        if (camera.id != cameraId)
            continue;
        if (!camera.caps.failed.contains(transport))
            camera.caps.failed.append(transport);
        const QString next = camera.effectiveTransport();
        LEO_WARN(App, camera.label(),
                 QStringLiteral("Giving up on %1 for this session; trying %2")
                     .arg(transport, next));
        if (VideoTile *tile = m_tiles.value(cameraId))
            tile->applyConfig(camera);
        return;
    }
}

ReolinkClient *MainWindow::ptzClient(const CameraConfig &camera)
{
    ReolinkClient *client = m_ptzClients.value(camera.id);
    if (!client) {
        client = new ReolinkClient(this);
        m_ptzClients.insert(camera.id, client);
        const QString id = camera.id;
        connect(client, &ReolinkClient::cardKnown, this, [this, id](bool fitted) {
            if (fitted)
                m_haveCard.insert(id);
            else
                m_haveCard.remove(id);   // one that was away before has answered
            const CameraConfig *camera = cameraById(id);
            if (auto *tile = m_tiles.value(id); tile && camera)
                tile->setRecordingsAvailable(mayHaveRecordings(*camera));
        });
        connect(client, &ReolinkClient::ptzKnown, this,
                [this, id](bool canMove, bool canZoom) {
                    if (auto *tile = m_tiles.value(id))
                        tile->setPtzAvailable(canMove, canZoom);
                    // A camera with nothing to turn needs no session kept
                    // open for it.
                    if (!canMove) {
                        if (ReolinkClient *c = m_ptzClients.take(id))
                            c->deleteLater();
                    }
                });
        connect(client, &ReolinkClient::ptzFailed, this,
                [this](const QString &why) {
                    tell(tr("The camera would not move: %1").arg(why));
                });
        // Once, here. setCamera() logs out and drops the Baichuan session, so
        // calling it on every press and release put a whole login between
        // letting go and "Stop" — and on a camera short of sessions, lost the
        // Stop, and the camera turned to its end stop. reconcileClients()
        // replaces this one if the camera's login changes.
        client->setCamera(camera);
    }
    return client;
}

void MainWindow::foundRecordings(const QString &cameraId)
{
    m_haveRecordings.insert(cameraId);
    if (auto *tile = m_tiles.value(cameraId))
        tile->setRecordingsAvailable(true);
}

namespace {

/// One of a recorder's channels: the device that answers is the recorder.
bool behindRecorder(const CameraConfig &camera)
{
    return camera.channel != 0 || ReolinkClient::isRecorder(camera.host);
}

} // namespace

bool MainWindow::mayHaveRecordings(const CameraConfig &camera) const
{
    // A recorder's channels are not asked: recording is what it is for.
    return m_haveRecordings.contains(camera.id) || m_haveCard.contains(camera.id) ||
           camera.recordOnMotion || camera.continuousRecording ||
           (speaksReolink(camera) && behindRecorder(camera));
}

void MainWindow::offerRecordings()
{
    for (const CameraConfig &camera : m_config.active()) {
        const bool offered = mayHaveRecordings(camera);
        if (auto *tile = m_tiles.value(camera.id))
            tile->setRecordingsAvailable(offered);
        // A card is no answer to that: it may turn out not to be there.
        if (offered && !m_haveCard.contains(camera.id))
            continue;
        // Made by hand, or before recording was switched off.
        auto *here = new LocalFootage(continuousDirFor(camera), m_config.effectiveRecordDir(),
                                      safeName(camera) + QLatin1Char('-'), this);
        connect(here, &FootageSource::daysFound, this,
                [this, here, id = camera.id](const QList<QDate> &days) {
                    here->deleteLater();
                    if (!days.isEmpty())
                        foundRecordings(id);
                });
        here->findDays(QDate(2000, 1, 1), QDate::currentDate());
    }
}

void MainWindow::askAboutPtz()
{
    // Asked once per grid, of every camera: over HTTP where it has a web
    // server, and over Baichuan, from what its login says, where it has not.
    // A recorder's channels are left alone — the motors there belong to the
    // cameras behind it, and are driven through the recorder by its own app.
    // A client whose camera is as it was stays: it may be at something.
    QHash<QString, ReolinkClient *> old = std::exchange(m_ptzClients, {});
    for (const CameraConfig &camera : m_config.active()) {
        if (behindRecorder(camera))
            continue;
        if (!speaksReolink(camera) || route(Feature::Ptz, camera.caps) == Protocol::None)
            continue;
        if (ReolinkClient *had = old.value(camera.id);
            had && had->camera().sameLogin(camera) && had->camera().caps == camera.caps)
            m_ptzClients.insert(camera.id, old.take(camera.id));
        ptzClient(camera)->fetchAbilities();
    }
    for (ReolinkClient *client : std::as_const(old))
        client->deleteLater();
}

void MainWindow::onPtzRequested(const QString &cameraId, const QString &op)
{
    if (const CameraConfig *camera = cameraById(cameraId))
        ptzClient(*camera)->ptz(op);
}

void MainWindow::onPtzPositionsRequested(const QString &cameraId, const QPoint &global)
{
    const CameraConfig *camera = cameraById(cameraId);
    if (!camera)
        return;
    // One at a time; the last one stays until then, since what was picked in it
    // may still have a question to ask.
    delete m_ptzMenu;
    m_ptzMenu = new PtzMenu(ptzClient(*camera), camera->label(),
                            [self = QPointer(this)](const QString &what) {
        if (self)
            self->tell(what);
    }, this);
    connect(m_ptzMenu, &PtzMenu::ready, m_ptzMenu, [menu = m_ptzMenu.data(), global] {
        // Not over something else by now. With an arrow held down it would
        // keep the release from the arrow, and the camera going.
        if (QGuiApplication::mouseButtons() == Qt::NoButton && !QApplication::activeModalWidget() &&
            !QApplication::activePopupWidget())
            menu->popup(global);
    });
}

void MainWindow::tell(const QString &what)
{
    if (m_fullscreen)
        showFullscreenHint(what);   // no status bar there
    else
        statusBar()->showMessage(what, 8000);
}

void MainWindow::askAboutSpeakers()
{
    // Each camera is asked once, and only RTSP can answer: the CGI interface
    // has no question for "have you a loudspeaker", and a model name is a
    // guess. The probe sends nothing — it asks, reads the answer and hangs up.
    //
    // Asking is not free, though. The question goes over RTSP, on the same port
    // and out of the same budget as the pictures, and a recorder has few
    // sessions to give. Asking five cameras at once, at the moment five tiles
    // were also opening streams, put ten sessions on one NVR: it served them one
    // at a time, nine seconds apart, and the video behind them got nothing at
    // all for the best part of a minute before mpv gave up and reconnected.
    // Measured — first frame came up nine seconds after the last probe finished.
    //
    // So one at a time per device, and after the pictures. Nothing is lost by
    // waiting: the answer only decides whether a button is offered, and nobody
    // presses it in the first few seconds.
    m_speakerQueue.clear();
    for (const CameraConfig &camera : m_config.active()) {
        // A camera with no protocol for it cannot answer — and would be asked
        // again every time the grid is built.
        if (speaksReolink(camera) && route(Feature::Talk, camera.caps) != Protocol::None)
            m_speakerQueue[camera.host].append(camera);
    }

    for (const QString &host : m_speakerQueue.keys()) {
        QTimer::singleShot(kSpeakerProbeDelayMs, this, [this, host] {
            probeNextSpeaker(host);
        });
    }
}

void MainWindow::probeNextSpeaker(const QString &host)
{
    if (!m_speakerQueue.contains(host))
        return;
    if (m_speakerQueue[host].isEmpty()) {
        m_speakerQueue.remove(host);
        return;
    }

    const CameraConfig camera = m_speakerQueue[host].takeFirst();
    const QString id = camera.id;
    auto *probe = new TalkSession(this);

    // Whatever the answer, and whether or not it ever comes, the next camera on
    // this device is asked. A probe that hangs must not silently take the rest
    // of the recorder's cameras down with it, so the timer is the backstop.
    auto next = std::make_shared<bool>(false);
    const auto goOn = [this, host, probe, next] {
        if (*next)
            return;
        *next = true;
        probe->deleteLater();
        probeNextSpeaker(host);
    };

    connect(probe, &TalkSession::available, this,
            [this, id, goOn](bool yes) {
                if (auto *tile = m_tiles.value(id))
                    tile->setTalkAvailable(yes);
                goOn();
            });
    QTimer::singleShot(kSpeakerProbeTimeoutMs, this, goOn);

    probe->probe(camera);
}

void MainWindow::stopTalking(const QString &cameraId)
{
    TalkSession *session = m_talkers.take(cameraId);
    if (!session)
        return;
    const bool microphone = session->usesMicrophone();
    session->stop();
    session->deleteLater();
    if (auto *tile = m_tiles.value(cameraId))
        tile->setTalking(false);
    if (microphone)
        statusBar()->clearMessage();
}

void MainWindow::stopMicrophones(const QString &except)
{
    const QStringList talking = m_talkers.keys();
    for (const QString &id : talking) {
        if (id != except && m_talkers.value(id)->usesMicrophone())
            stopTalking(id);
    }
}

void MainWindow::hideToTray()
{
    stopMicrophones();
    hide();
}

void MainWindow::onTalkToggled(const QString &cameraId, bool talking, bool microphone)
{
    stopTalking(cameraId);
    VideoTile *tile = m_tiles.value(cameraId);
    const CameraConfig *camera = cameraById(cameraId);
    if (!tile || !camera)
        return;
    if (!talking) {
        tile->setTalking(false);
        return;
    }

    // A copy: the list may be replaced while the file is being chosen.
    const CameraConfig target = *camera;
    QString source = QStringLiteral("mic");
    if (!microphone) {
        source = QFileDialog::getOpenFileName(
            this, tr("Play through %1").arg(target.label()), QDir::homePath(),
            tr("Sound files (*.wav *.mp3 *.ogg *.opus *.flac *.m4a);;All files (*)"));
        tile = m_tiles.value(cameraId);
        if (!tile)
            return;
        if (source.isEmpty()) {
            tile->setTalking(false);
            return;
        }
    }

    auto *session = new TalkSession(this);
    m_talkers.insert(cameraId, session);

    const auto over = [this, cameraId, session] {
        if (m_talkers.value(cameraId) == session) {
            m_talkers.remove(cameraId);
            if (auto *t = m_tiles.value(cameraId))
                t->setTalking(false);
        }
        session->deleteLater();
    };
    connect(session, &TalkSession::ready, this, [this, cameraId, microphone, target] {
        if (auto *t = m_tiles.value(cameraId))
            t->setTalking(true, microphone);
        if (microphone)   // there for as long as the microphone is on
            statusBar()->showMessage(
                tr("Microphone on: speaking through %1").arg(target.label()));
        else
            statusBar()->showMessage(tr("Speaking through the camera…"), 5000);
    });
    connect(session, &TalkSession::finished, this, [this, over] {
        over();
        statusBar()->showMessage(tr("Finished."), 4000);
    });
    connect(session, &TalkSession::failed, this, [this, over](const QString &why) {
        over();
        statusBar()->showMessage(why, 8000);
    });

    session->start(target, source);
}

void MainWindow::reconcileGrid(const Config &previous)
{
    // Decoding is settled when a player is created, so a change there is the
    // one case that genuinely needs new players.
    if (previous.hwdec != m_config.hwdec ||
        previous.lowLatency != m_config.lowLatency) {
        LEO_INFO(Ui, QString(),
                 QStringLiteral("Decoding settings changed — rebuilding the "
                                "players"));
        rebuildGrid();
        return;
    }

    const QList<CameraConfig> cameras = m_config.active();
    QSet<QString> live;
    for (const CameraConfig &camera : cameras)
        live.insert(camera.id);

    forgetUnreachable();

    // Gone, or switched off.
    for (const QString &id : m_tiles.keys()) {
        if (live.contains(id))
            continue;
        if (VideoTile *tile = m_tiles.take(id)) {
            tile->stop();
            tile->deleteLater();
        }
        if (Recorder *recorder = m_recorders.take(id)) {
            recorder->stop();
            recorder->deleteLater();
        }
        if (QTimer *timer = m_stopTimers.take(id))
            timer->deleteLater();
    }

    if (cameras.isEmpty()) {
        m_fullscreenId.clear();
        updateCameraList();
        m_grid->addWidget(m_placeholder, 0, 0);
        m_placeholder->show();
        statusBar()->showMessage(tr("No cameras configured"));
        return;
    }
    m_grid->removeWidget(m_placeholder);
    m_placeholder->hide();

    int kept = 0;
    for (const CameraConfig &camera : cameras) {
        if (VideoTile *tile = m_tiles.value(camera.id)) {
            // Restarts only if the address, transport or stream changed.
            tile->applyConfig(camera);
            ++kept;
        } else {
            createTile(camera)->start();
        }
    }

    // Not the whole grid if one camera fills the screen: closing any settings
    // dialog comes through here, and used to bring every camera back. Should
    // that camera have gone, the grid it came from is shown.
    showOnly(cameraAlone());
    beginUnseen();
    LEO_DEBUG(Ui, QString(),
              QStringLiteral("Settings applied: %1 tile(s) kept running, %2 in "
                             "total").arg(kept).arg(cameras.size()));
}

void MainWindow::reconcileWatchers(const QHash<QString, CameraConfig> &previous)
{
    // Motion and sound detection open streams of their own, so restarting them
    // for nothing costs a reconnect just as a tile does. Only the cameras whose
    // detection settings actually moved are touched.
    auto detectionDiffers = [](const CameraConfig &a, const CameraConfig &b) {
        return a.motionSource != b.motionSource ||
               a.motionZones != b.motionZones ||
               a.motionSensitivity != b.motionSensitivity ||
               a.motionMinArea != b.motionMinArea ||
               a.audioDetection != b.audioDetection ||
               a.audioThresholdDb != b.audioThresholdDb ||
               a.audioHoldSeconds != b.audioHoldSeconds ||
               !a.sameStream(b);
    };

    QSet<QString> live;
    for (const CameraConfig &camera : m_config.active())
        live.insert(camera.id);

    beginRestartHold();
    for (const QString &id : previous.keys()) {
        const bool gone = !live.contains(id);
        bool changed = gone;
        if (!gone) {
            for (const CameraConfig &camera : m_config.active()) {
                if (camera.id == id) {
                    changed = detectionDiffers(previous.value(id), camera);
                    break;
                }
            }
        }
        if (!changed)
            continue;
        // Keyed by host now: dropping it takes every camera on that device
        // with it, and startWatchers() rebuilds the one subscription with
        // whatever the list holds afterwards. Both the host it was on and the
        // host it is on now, so a camera moved between devices is neither
        // watched by the one it left nor missing from the one it joined.
        QSet<QString> hosts{previous.value(id).host};
        for (const CameraConfig &camera : m_config.active()) {
            if (camera.id == id)
                hosts.insert(camera.host);
        }
        for (const QString &host : std::as_const(hosts)) {
            if (auto *watcher = m_watchers.take(host)) {
                watcher->stop();
                watcher->deleteLater();
            }
        }
        if (auto *detector = m_detectors.take(id)) {
            detector->stop();
            detector->deleteLater();
        }
        if (auto *listener = m_listeners.take(id)) {
            listener->stop();
            listener->deleteLater();
        }
    }

    // startWatchers() creates only what is missing, so the untouched ones stay
    // exactly as they were.
    startWatchers();
    endRestartHold();
}

void MainWindow::reconcileClients(const QHash<QString, CameraConfig> &previous)
{
    bool askAgain = false;
    QSet<QString> live;
    for (const CameraConfig &camera : m_config.active()) {
        live.insert(camera.id);
        const auto was = previous.constFind(camera.id);
        if (was != previous.constEnd() && was->sameLogin(camera))
            continue;
        askAgain = true;
        m_haveRecordings.remove(camera.id);   // of the camera that was there
        m_haveCard.remove(camera.id);
        if (was != previous.constEnd())
            delete m_statusClients.take(was->host);
        delete m_statusClients.take(camera.host);
    }
    for (const QString &id : m_ptzClients.keys()) {
        if (!live.contains(id))
            m_ptzClients.take(id)->deleteLater();
    }
    offerRecordings();
    if (askAgain) {
        askAboutSpeakers();
        askAboutPtz();
    }
    if (!live.isEmpty() && (!m_statusTimer || !m_statusTimer->isActive()))
        startStatusPolling();
}

void MainWindow::snapshotAll()
{
    if (m_tiles.isEmpty()) {
        statusBar()->showMessage(tr("Nothing to capture"));
        return;
    }

    const QString dir = QFileDialog::getExistingDirectory(
        this, tr("Save snapshots to"),
        QStandardPaths::writableLocation(QStandardPaths::PicturesLocation));
    if (dir.isEmpty())
        return;

    const QString stamp =
        QDateTime::currentDateTime().toString(kRecordingStamp);

    int saved = 0;
    for (auto it = m_tiles.cbegin(); it != m_tiles.cend(); ++it) {
        const QString path = QStringLiteral("%1/%2-%3.jpg")
                                 .arg(dir, safeName(it.value()->config()), stamp);
        if (it.value()->saveScreenshot(path))
            ++saved;
    }
    statusBar()->showMessage(tr("Saved %n snapshot(s)", nullptr, saved), 5000);
}

void MainWindow::onVolumeChanged(const QString &cameraId, int volume, bool muted)
{
    for (CameraConfig &c : m_config.cameras) {
        if (c.id == cameraId) {
            c.volume = volume;
            c.muted = muted;
            break;
        }
    }
    m_config.save();
}

void MainWindow::showFirstRunHint()
{
    QMessageBox box(this);
    box.setWindowTitle(tr("Welcome to leolink"));
    box.setIcon(QMessageBox::Information);
    box.setText(tr("<b>No cameras are configured yet.</b>"));
    box.setInformativeText(
        tr("Add a camera with its address, user name and password. "
           "leolink talks to the camera directly on your network — "
           "no cloud account is involved.<p>"
           "The handbook covers what each option does."));
    QAbstractButton *add = box.addButton(tr("Add camera…"), QMessageBox::AcceptRole);
    QAbstractButton *help = box.addButton(tr("Open handbook"), QMessageBox::HelpRole);
    box.addButton(QMessageBox::Close);
    box.exec();

    if (box.clickedButton() == add)
        openSettings();
    else if (box.clickedButton() == help)
        showHandbook(QStringLiteral("index.md"));
}

void MainWindow::showHandbook(const QString &page)
{
    if (!m_handbook)
        m_handbook = new HandbookWindow(this);
    m_handbook->open(page);
}

void MainWindow::quitApplication()
{
    if (raiseOpenDialog())
        return;   // finished or closed first; then Quit does what it says

    // close() alone was not enough. Qt quits when the *last visible window*
    // closes, and by the time someone picks Quit from the tray the window is
    // usually already hidden — so there was no window left to close and
    // nothing told the application to stop. It kept running with only the tray
    // icon to show for it.
    m_reallyQuit = true;

    // Take the tray icon down first, or it lingers in the panel until the
    // process actually exits.
    if (m_tray)
        m_tray->hide();

    // aboutToQuit comes too late for the logouts below; they must be waited for.
    HttpApiLink::setQuitting(true);

    teardownGrid();          // stops recordings properly
    releaseStatusClients();  // and hands every session back to the cameras
    close();
    QApplication::quit();
}

void MainWindow::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::WindowStateChange) {
        if (isMinimized() && m_config.minimizeToTray && m_tray &&
            m_tray->isVisible()) {
            // Defer: hiding from inside the state-change handler confuses some
            // window managers, which then leave a ghost entry in the task bar.
            QTimer::singleShot(0, this, &QWidget::hide);
        } else if (m_fullscreen && !isFullScreen() && !isMinimized()) {
            // The window manager has its own full-screen key, and it does not
            // tell anyone. Without this the window would come back with no
            // menu bar, no status bar and no way to find either.
            QTimer::singleShot(0, this, &MainWindow::leaveFullscreen);
        }
    }
    QMainWindow::changeEvent(event);
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (m_fullscreen) {
        switch (event->type()) {
        case QEvent::MouseMove:
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease:
        case QEvent::MouseButtonDblClick:
        case QEvent::Wheel:
        case QEvent::KeyPress:
            showFullscreenControls();
            break;
        default:
            break;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

bool MainWindow::event(QEvent *event)
{
    if (event->type() == QEvent::WinIdChange && internalWinId()) {
        const QWindow *handle = windowHandle();
        const char *surface =
            handle ? QMetaEnum::fromType<QSurface::SurfaceType>().valueToKey(
                         handle->surfaceType())
                   : nullptr;
        LEO_INFO(Ui, QString(),
                 QStringLiteral("Main window %1, %2")
                     .arg(m_nativeWindows++ ? QStringLiteral("recreated")
                                            : QStringLiteral("created"),
                          QString::fromLatin1(surface ? surface : "no surface")));
    }
    // Once it is there: a window on its way has nothing to draw with yet.
    if (event->type() == QEvent::Show)
        QTimer::singleShot(0, this, &MainWindow::beginUnseen);
    return QMainWindow::event(event);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    const bool trayShowing = m_trayShowingForTests || (m_tray && m_tray->isVisible());
    if (!m_reallyQuit && trayShowing && m_config.closeToTray) {
        event->ignore();
        if (m_trayNotice)
            return;   // already asking
        if (m_config.trayNoticeDismissed) {
            hideToTray();
            return;
        }
        // Asked with the window still showing. It used to hide first and then
        // send a desktop notification, once per run: easy to miss, and then
        // the window, the dock's running mark and leolink all seemed gone —
        // while it went on logging in to every camera, and starting it again
        // started a second copy. Closing is the default, so say what it does
        // until someone says they know.
        auto *box = new QMessageBox(this);
        m_trayNotice = box;
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->setIcon(QMessageBox::Information);
        box->setWindowTitle(tr("leolink is still running"));
        box->setText(tr("Closing the window keeps leolink running in the tray, so "
                        "cameras go on recording and events still reach you."));
        box->setInformativeText(tr("Its icon in the top bar or system tray brings the "
                                   "window back; Quit there ends leolink. To quit "
                                   "whenever the window closes, turn off “Closing the "
                                   "window hides it instead of quitting” in Settings."));
        auto *keep = box->addButton(tr("Keep running"), QMessageBox::AcceptRole);
        box->addButton(tr("Quit leolink"), QMessageBox::DestructiveRole);
        box->setDefaultButton(keep);
        box->setEscapeButton(keep);
        auto *dontAsk = new QCheckBox(tr("Don't show this again"), box);
        box->setCheckBox(dontAsk);
        connect(box, &QMessageBox::finished, this, [this, box, keep, dontAsk] {
            m_trayNotice = nullptr;   // deleted later; not "still asking"
            const bool quit = box->clickedButton() && box->clickedButton() != keep;
            if (dontAsk->isChecked() && !quit) {
                m_config.trayNoticeDismissed = true;
                m_config.save();
            }
            if (quit)
                quitApplication();
            else
                hideToTray();
        });
        box->open();
        return;
    }
    teardownGrid();
    event->accept();
}

} // namespace leolink
