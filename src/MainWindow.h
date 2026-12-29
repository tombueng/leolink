// Main window: camera grid, chrome toggles, tray, event handling.
#pragma once

#include <QDateTime>
#include <QHash>
#include <QSet>
#include <functional>
#include <QMainWindow>
#include <QPointer>
#include <QTimer>

#include "Config.h"

class QAction;
class QGridLayout;
class QLabel;
class QListWidget;
class QMenu;
class QMessageBox;
class QSystemTrayIcon;
class QTimer;

class TestMainWindow;
class TestNotifier;

namespace leolink {

class AudioDetector;
class DiagnosticsDialog;
class HandbookWindow;
class EventDispatcher;
class EventLog;
class MotionDetector;
class Recorder;
class ReolinkClient;
class SegmentBuffer;
class MotionWatcher;
struct EventEntry;
class Notifier;
class PlaybackWindow;
class SoundPlayer;
class TalkSession;
class VideoTile;

class MainWindow : public QMainWindow {
    Q_OBJECT
    friend class ::TestMainWindow;
    friend class ::TestNotifier;

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    /// Shows the window, from the tray or from a second start of leolink: an
    /// open dialog is brought forward instead, so nothing opens under it.
    void bringToFront();

protected:
    void closeEvent(QCloseEvent *event) override;
    /// Catches the minimise so the window can go to the tray instead, and
    /// notices a window manager taking the window out of full screen.
    void changeEvent(QEvent *event) override;
    /// Watches the whole application for signs of life while full screen, so
    /// the controls and the pointer can be taken away once there are none.
    bool eventFilter(QObject *watched, QEvent *event) override;
    /// Logs each creation of the native window and its surface type.
    bool event(QEvent *event) override;

private slots:
    void openSettings();
    void openPreferences();
    void snapshotAll();
    void toggleFullscreenTile(const QString &cameraId);
    void onVolumeChanged(const QString &cameraId, int volume, bool muted);
    /// One source of a camera's events has started or stopped: "camera" (its
    /// own motion alarms), "local" (leolink's motion detection) or "sound".
    /// Combined here, so one source ending does not end what another still
    /// reports — see m_eventSources.
    void onEventSource(const QString &cameraId, const QString &source, bool active);
    /// The camera recognised something. Added to the motion event under way,
    /// or kept for the one about to begin.
    void onRecognised(const QString &cameraId, const QStringList &kinds);
    /// Really stops the application, from wherever Quit was chosen.
    void quitApplication();
    /// Brings a modal dialog that is open to the front, and says whether
    /// there was one: the tray's entries must not open another over it.
    bool raiseOpenDialog();
    /// The handbook shipped with this build, at `page` ("index.md", …).
    void showHandbook(const QString &page);
    void onRecordToggled(const QString &cameraId, bool recording);
    void onTalkToggled(const QString &cameraId, bool talking, bool microphone);
    /// Ends what is being said through a camera, if anything.
    void stopTalking(const QString &cameraId);
    /// Nothing is said through a camera whose button, which shows that the
    /// microphone is on and turns it off, can't be seen.
    void stopMicrophones(const QString &except = {});
    void hideToTray();
    void onPtzRequested(const QString &cameraId, const QString &op);
    void onPtzPositionsRequested(const QString &cameraId, const QPoint &global);
    /// Says something for a moment, where it can be seen.
    void tell(const QString &what);

private:
    /// Asks every camera not yet asked what it offers (CameraProbe), all at
    /// once and off the interface thread, then runs `then`. Runs it at once if
    /// there is nobody to ask.
    void probeCameras(const std::function<void()> &then, bool unknownCustomOnly = false);
    /// A custom address that did not answer at start may be a camera that was off.
    void reprobeCustomCameras();
    /// Copies what is known about each address onto the cameras in `config`,
    /// which is where everything else looks for it.
    void attachCapabilities(Config &config) const;
    /// A tile on the automatic transport got nothing over the one it was
    /// using: mark it failed for that address and give the tile the next.
    void onTransportFailed(const QString &cameraId, const QString &transport);
    /// What each address was found to offer. Keyed by host, like the status
    /// clients: one device, one answer, however many entries point at it.
    QHash<QString, Capabilities> m_caps;

    /// Finds out which cameras have a motor, and which a card, so only those
    /// get the buttons.
    void askAboutPtz();
    /// Offers the way to the recordings of each camera that may have some:
    /// leolink records it, or did, or the camera has a card.
    void offerRecordings();
    void foundRecordings(const QString &cameraId);
    bool mayHaveRecordings(const CameraConfig &camera) const;
    QSet<QString> m_haveRecordings;   ///< cameras found to have some here
    QSet<QString> m_haveCard;         ///< or a card, or that would not tell
    /// The client a camera is turned through, made on first use.
    ReolinkClient *ptzClient(const CameraConfig &camera);
    /// One per camera with a motor, or being asked whether it has one. Kept,
    /// so a press and its release go out on one session, in order.
    QHash<QString, ReolinkClient *> m_ptzClients;
    QPointer<class PtzMenu> m_ptzMenu;

    /// Finds out which cameras have a speaker, so only those get the button.
    void askAboutSpeakers();
    /// Asks the next camera waiting on one device, then the one after it.
    void probeNextSpeaker(const QString &host);
    /// Cameras still to be asked, per device. One is asked at a time.
    QHash<QString, QList<CameraConfig>> m_speakerQueue;
    /// How long the pictures get to themselves before anything else asks the
    /// device for an RTSP session.
    static constexpr int kSpeakerProbeDelayMs = 5000;
    /// A probe that has not answered by now is presumed lost, and the next
    /// camera on that device is asked regardless.
    static constexpr int kSpeakerProbeTimeoutMs = 15000;

private slots:
    void toggleRecordAll();

private:
    void buildMenus();
    void buildTray();
    void rebuildGrid();
    /// Builds one tile, wired up and registered. Shared by the full rebuild and
    /// by the reconciliation, so a camera added later behaves like one that was
    /// there from the start.
    VideoTile *createTile(const CameraConfig &camera);
    /// Brings the grid into line with the configuration without tearing it
    /// down. Streams that have not changed keep running.
    /// Puts a configuration into force: saves it, then brings the grid, the
    /// watchers and the window chrome into line with it.
    bool applyConfig(const Config &next);
    /// Puts a camera's new login in force at once, whatever becomes of the
    /// dialog it was changed from: only its password, source and epoch.
    void keepCredentials(const CameraConfig &changed);
    void reconcileGrid(const Config &previous);
    /// Same for the things that watch for motion and sound.
    void reconcileWatchers(const QHash<QString, CameraConfig> &previous);
    /// Replaces clients whose camera's login changed, asks new cameras what
    /// they have.
    void reconcileClients(const QHash<QString, CameraConfig> &previous);
    void startStatusPolling();
    /// Places every tile per Config::layout(). Separate from rebuildGrid() so
    /// leaving full screen does not restart the streams.
    void applyLayout();
    void teardownGrid();
    void startWatchers();
    /// Asks every camera how strong its Wi-Fi is. Cheap, and the only way to
    /// notice a camera slowly dropping off before it disappears.
    void pollCameraStatus();
    /// Logs every status client out. Called when the window goes away, not on
    /// every grid rebuild — a camera's session pool is small enough that
    /// churning it costs real availability.
    void releaseStatusClients();
    /// LEOLINK_SELFTEST=<dir> writes what each tile actually rendered, plus a
    /// frame count, and exits. There is no other way to check from outside
    /// whether the picture is live and clean — a decoder log says nothing
    /// about what reached the screen.
    void runSelfTest(const QString &directory);
    /// Raises an event of `type`, whatever noticed it.
    void raiseEvent(const CameraConfig &camera, const QString &type,
                    const QString &message, bool active);
    void applyChrome();

    /// Full screen: the window over the whole screen with every bar gone, and
    /// controls that withdraw when the pointer stops moving. An empty
    /// `cameraId` shows the grid, a camera's id shows that one camera alone.
    ///
    /// The window itself is reused rather than a second one being opened: a
    /// tile handed to another window is realised again, and mpv's surface
    /// would go with it — every stream would restart on the way in and on the
    /// way out.
    void enterFullscreen(const QString &cameraId = QString());
    void leaveFullscreen();
    /// Shows one camera alone, or all of them when `cameraId` is empty.
    void showOnly(const QString &cameraId);
    /// The camera to show alone as things are: the one filling the screen, or
    /// the one chosen in the list. Empty for the grid.
    QString cameraAlone() const;
    /// Chooses a camera in the list. Nothing changes without the list.
    void chooseCamera(const QString &cameraId);
    void updateCameraList();
    /// Has cameras that are not shown begin all the same: their stills and
    /// whether they can be reached come from their pictures.
    void beginUnseen();
    /// Hands the tiles their full-screen presentation, and starts (or stops)
    /// watching for an idle pointer.
    void setTilesImmersive(bool on);
    void showFullscreenControls();
    void hideFullscreenControls();
    /// Keeps the View menu's checkbox and the context menu honest, however
    /// full screen was entered or left.
    void syncFullscreenState();
    /// Says how to get out again. With every bar hidden, nothing else does.
    void showFullscreenHint(const QString &text);

    void showFirstRunHint();
    /// The log window. A frozen picture leaves nothing behind by itself; this
    /// is what makes a bug report from a stranger's machine possible.
    void openDiagnostics();
    /// Right-click menu on the camera area. This is the escape hatch: with the
    /// menu bar, toolbar and window decoration all hidden there would otherwise
    /// be no way back except editing the configuration file by hand.
    void buildContextMenu();
    void startWindowDrag();

    /// Fires the camera's event actions — command, webhook, MQTT.
    void dispatchActions(const CameraConfig &camera, const QString &type, bool active,
                         const QString &recording, const QString &still);
    void beginMotionRecording(const CameraConfig &camera);
    /// Starts, restarts or stops each camera's buffer to match the
    /// configuration. Cheap to call: a buffer whose terms have not changed is
    /// left running, so an unrelated edit does not punch a hole in an archive.
    void reconcileBuffers();
    /// The buffer for `camera`, or nullptr when it neither pre-records nor
    /// archives — in which case events are recorded live, as before.
    SegmentBuffer *bufferFor(const QString &cameraId) const;
    /// Cuts a finished event out of the buffer.
    void finishBufferedRecording(const CameraConfig &camera);
    /// Returns the recorder for a camera, creating it on first use.
    Recorder *recorderFor(const CameraConfig &camera);
    bool isRecording(const QString &cameraId) const;
    QString activeRecording(const QString &cameraId) const;
    void scheduleRecordingStop(const CameraConfig &camera);
    /// Restores the window per Config::raiseMode.
    void raiseForEvent(const QString &cameraId);
    /// Builds a recording path for a camera, <recordDir>/<name>-<stamp>.mkv,
    /// that no file has yet.
    /// A free name for a recording that begins at `from`.
    QString recordingPathFor(const CameraConfig &camera,
                             const QDateTime &from = QDateTime::currentDateTime()) const;
    /// Opens the window that plays recordings, at a camera and a moment if
    /// given; the one that is open already, if there is one.
    /// A camera's latest, or what there is of the event at `when`. Without a
    /// camera, of the one that fills the window, or the first.
    void showRecordings(QString cameraId = {}, const QDateTime &when = {});
    /// The same for an event, from a little before it.
    void showMoment(const QString &cameraId, const QDateTime &when);
    /// Nobody waits any more for a camera that was switched off or removed.
    void forgetUnreachable();
    bool isActive(const QString &cameraId) const;
    void showEventLog();
    void notifyEvent(const CameraConfig &camera, const EventEntry &event);
    void onNotificationClicked(const QString &key);
    void onReachable(const QString &cameraId, bool reachable);
    /// Says which cameras went and came back, all in one: when the network
    /// goes, all of them do.
    void notifyUnreachable();
    QPointer<PlaybackWindow> m_playback;
    /// Where a camera's round-the-clock archive lives:
    /// <recordDir>/continuous/<name>/
    QString continuousDirFor(const CameraConfig &camera) const;
    /// Moves a camera's archive from the folder it had before names carried
    /// the camera's id, when that folder was its alone, so its segments are
    /// still found and pruned. One that cameras of the same name shared stays,
    /// and is pruned here by the longest of their retentions until empty.
    void adoptOldContinuousDir(const CameraConfig &camera) const;
    /// The camera's name with anything a path would choke on replaced, and
    /// its id after it: two cameras can share a name, or two names one
    /// spelling once "/" and " " are both "_", and their files must not.
    static QString safeName(const CameraConfig &camera);
    /// The name alone, as files were named before.
    static QString labelForPath(const CameraConfig &camera);
    /// Saves a still for the event log; returns the path, or empty on failure.
    QString captureEventStill(const CameraConfig &camera);

    const CameraConfig *cameraById(const QString &id) const;

    Config m_config;
    QWidget *m_central{nullptr};
    QGridLayout *m_grid{nullptr};
    QLabel *m_placeholder{nullptr};

    QHash<QString, VideoTile *> m_tiles;
    /// ONVIF, camera-side. Keyed by **host**, not by camera id: one
    /// subscription serves every channel of a recorder.
    QHash<QString, MotionWatcher *> m_watchers;
    QHash<QString, MotionDetector *> m_detectors;    ///< picture analysed here
    QHash<QString, AudioDetector *> m_listeners;
    /// Per camera: stops the recording once motion has stayed clear long enough.
    QHash<QString, QTimer *> m_stopTimers;
    /// Per camera, which of its event sources report something right now.
    /// The tile's badge is lit while any does; "motion" runs while the camera
    /// or local detection reports it, "sound" while sound does; and a motion
    /// recording is stopped only when none is left. Before, each source's
    /// "off" ended everything: sound going quiet cleared the motion badge,
    /// and local detection ending stopped a recording the camera still held.
    QHash<QString, QSet<QString>> m_eventSources;
    /// Per camera, what was recognised just before the motion it belongs to
    /// was reported. The event under way itself is the log's to keep.
    QHash<QString, QStringList> m_recognisedFirst;
    /// While detection restarts, the "off" its sources report on stopping is
    /// held here, per camera, rather than ending the event — unless
    /// Config::reportAgainOnRestart. The fresh sources settle it: still going
    /// on, it carries on; ended, it ends. Whatever nobody reports again within
    /// m_restartHoldMs ends then, so nothing stays on for good.
    QHash<QString, QSet<QString>> m_heldOff;
    /// Cameras whose motion recording the last grid teardown cut short. Only
    /// these are started again: one stopped by hand stays stopped.
    QSet<QString> m_cutRecordings;
    bool m_holding{false};
    QTimer *m_holdTimer{nullptr};
    /// How long that is: half a minute. A member so a test can shorten it.
    int m_restartHoldMs{30000};
    /// Detection is about to restart: hold the "off"s its stopping reports.
    void beginRestartHold();
    /// It has restarted: wait for fresh reports, end the rest after a while.
    void endRestartHold();
    /// Ends whatever is still held.
    void releaseHeld();
    /// One ffmpeg process per camera being recorded, keyed by camera id.
    QHash<QString, Recorder *> m_recorders;
    /// Recorders started by motion. Motion ending doesn't stop the others.
    QSet<QString> m_motionRecordings;
    /// One per camera that pre-records, archives round the clock, or both.
    QHash<QString, SegmentBuffer *> m_buffers;
    /// Where a buffered event began, from the moment motion was reported
    /// minus the pre-roll. The file is cut once the event is over.
    QHash<QString, QDateTime> m_bufferedStart;
    /// Where that cut will be written, decided at the start so the event log
    /// can name the file before it exists.
    QHash<QString, QString> m_bufferedPath;
    /// One client per camera, kept alive to poll the Wi-Fi strength.
    /// Keyed by **host**. One session per device, and none at all for a
    /// recorder, whose channels have no Wi-Fi to report.
    QHash<QString, ReolinkClient *> m_statusClients;
    /// One per camera currently being spoken through.
    QHash<QString, TalkSession *> m_talkers;
    QTimer *m_statusTimer{nullptr};

    EventLog *m_eventLog{nullptr};
    /// Kept alive between openings so the filter survives; deleted on close.
    DiagnosticsDialog *m_diagnostics{nullptr};
    /// Made on first use and kept, so its history survives being closed.
    HandbookWindow *m_handbook{nullptr};
    EventDispatcher *m_dispatcher{nullptr};
    SoundPlayer *m_sound{nullptr};
    QSystemTrayIcon *m_tray{nullptr};
    Notifier *m_notifier{nullptr};
    /// The last notification about a camera's events.
    struct Notified {
        QDateTime at;
        QDateTime event;
        QStringList kinds;
    };
    QHash<QString, Notified> m_notified;
    QSet<QString> m_unreachable;
    QSet<QString> m_unreachableTold;       ///< whose return is to be told too
    QHash<QString, QDateTime> m_lastTold;  ///< when a camera's going was
    QTimer m_unreachableTimer;
    QAction *m_menuBarAction{nullptr};
    QAction *m_toolBarAction{nullptr};
    QAction *m_statusBarAction{nullptr};
    QAction *m_framelessAction{nullptr};
    QAction *m_recordAllAction{nullptr};
    QAction *m_fullScreenAction{nullptr};
    /// The same way out, in the right-click menu. Only shown in full screen.
    QAction *m_leaveFullscreenAction{nullptr};
    QMenu *m_contextMenu{nullptr};
    QString m_menuCamera;   ///< the one it was opened on, if any
    int m_nativeWindows{0};

    /// Camera shown alone; empty while showing the grid.
    QString m_fullscreenId;
    /// With Config::cameraList: the cameras at the side, and the one chosen.
    QListWidget *m_cameraList{nullptr};
    QAction *m_cameraListAction{nullptr};
    QString m_listedId;
    bool m_fullscreen{false};
    /// Set when full screen was entered by double-clicking a tile. Leaving
    /// that camera then leaves full screen as well — whereas a double-click
    /// inside a full screen entered with F11 only goes back to the grid.
    bool m_fullscreenFromTile{false};
    /// What the window looked like before, so leaving restores a maximised
    /// window as maximised rather than as an ordinary one.
    Qt::WindowStates m_preFullscreenState{Qt::WindowNoState};
    /// Takes the controls and the pointer away once nothing has moved.
    QTimer *m_idleTimer{nullptr};
    bool m_controlsVisible{true};
    bool m_cursorHidden{false};
    /// Short-lived "Esc leaves full screen", floating over the picture.
    QLabel *m_fullscreenHint{nullptr};
    QTimer *m_hintTimer{nullptr};
    /// Set while quitting so closeEvent does not hide to tray instead.
    bool m_reallyQuit{false};
    /// A dialog is being built and is not on screen yet. Cameras… asks the
    /// keyring first, which can take its time with the event loop running.
    bool m_dialogOpening{false};
    /// The notice that closing leaves leolink running, while it is open.
    QPointer<QMessageBox> m_trayNotice;
    /// Tests stand in for a tray icon with this: a real one on a platform
    /// without a tray falls back to an X11 one that crashes offscreen (Qt 6.4).
    bool m_trayShowingForTests{false};
};

} // namespace leolink
