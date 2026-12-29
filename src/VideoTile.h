// One camera in the grid: video surface, title bar, volume, motion indicator.
#pragma once

#include <QDateTime>
#include <QImage>
#include <QPointer>
#include <QSet>
#include <optional>

#include <QWidget>

#include "Config.h"
#include "ZoomView.h"

class QLabel;
class QRubberBand;
class QSlider;
class QTcpSocket;
class QTimer;
class QToolButton;
class TestZoom;
class TestMainWindow;

namespace leolink {

class BaichuanStream;
class MpvWidget;
class VolumePopout;
class SignalIndicator;
class Spinner;

/// A single video pane backed by libmpv.
///
/// libmpv renders straight into this widget's native window handle. That is
/// why the application forces a platform where `winId()` is a real window —
/// see main.cpp. Each tile owns exactly one mpv instance; mpv itself handles
/// RTSP, hardware decoding and audio, including per-stream volume.
class VideoTile : public QWidget {
    Q_OBJECT

public:
    /// `hwdec` is an mpv value ("auto-safe", "auto-copy", "no");
    /// `lowLatency` trades buffering for immediacy.
    VideoTile(const CameraConfig &config, QString hwdec, bool lowLatency,
              QWidget *parent = nullptr);
    ~VideoTile() override;

    void start();
    void stop();
    void restart();
    /// Whether it is to play and has not begun, never having been on screen.
    bool isWaiting() const { return m_wantPlayback && !m_playbackBegun; }
    /// Tells the tile the camera is restarting its encoder, so the next few
    /// seconds of broken stream are expected rather than a fault.
    void expectDisruption(int seconds = 20);

    const CameraConfig &config() const { return m_config; }
    /// What stands for recordings: a clock, in the themes that have one.
    static QString recordingsIcon();
    void applyConfig(const CameraConfig &config);

    int volume() const { return m_config.volume; }
    bool muted() const { return m_config.muted; }

    /// Paints the motion badge. Driven by MotionWatcher.
    void setMotionActive(bool active);
    /// Tints the picture red briefly so an event is visible at a glance.
    void flashAlert(int milliseconds);
    void setStatusText(const QString &text);
    /// -1 means "not known". A wired camera hides the indicator entirely.
    void setWifiSignal(int strength);
    /// Decides whether arcs or bars are drawn, and whether anything is.
    void setLinkType(const QString &activeLink);

    /// Grabs the current frame via mpv rather than re-requesting a snapshot
    /// over HTTP, so what you save is what you see.
    bool saveScreenshot(const QString &path);
    /// What the tile actually drew, for the self-test.
    QImage grabRendered();
    quint64 renderedFrames() const;

    /// Reflects whether this camera is being recorded. The recording itself
    /// is done by Recorder in a separate process — a tile only draws.
    void setRecording(bool recording);
    bool isRecording() const { return m_recording; }

    /// Shows or hides the talk button. Only cameras that offer a speaker get
    /// one, which is decided by asking rather than by model name.
    void setTalkAvailable(bool available);
    /// Offers the way to this camera's recordings. Hidden until there may be any.
    void setRecordingsAvailable(bool available);
    /// Offers the buttons that turn the camera, and zoom it if it can. Hidden
    /// until the camera has said it has a motor.
    void setPtzAvailable(bool canMove, bool canZoom);
    /// `microphone`: live, so the camera's own sound is silenced meanwhile.
    void setTalking(bool talking, bool microphone = false);
    /// Whether the microphone is live on this tile.
    bool microphoneLive() const { return m_microphoneLive; }

    /// Full-screen presentation: the control strip leaves the layout and
    /// floats over the foot of the picture instead of sitting under it.
    ///
    /// It has to leave the layout, because in full screen the strip comes and
    /// goes with the pointer. Were it still laid out, every appearance would
    /// resize mpv's surface and the picture would jump by the height of the
    /// strip — the same reason the alert frame is a permanent inset rather
    /// than something added when an alert arrives.
    void setImmersive(bool on);
    /// Shows or hides the floating strip. Does nothing outside full screen,
    /// where the strip belongs to the layout and is always there.
    void setControlsVisible(bool visible);
    /// Whether a PTZ button is held down on this tile right now.
    bool ptzHeld() const;
    /// Whether the pointer is on the floating strip or the PTZ pad: someone
    /// about to press something there, however still the pointer is.
    bool pointerOnControls() const;
    bool isImmersive() const { return m_immersive; }

signals:
    void settingsRequested(const QString &cameraId);
    void volumeChanged(const QString &cameraId, int volume, bool muted);
    void fullscreenRequested(const QString &cameraId);
    /// Emitted when the user drags the tile's control strip. With the window
    /// decoration hidden there is nothing else left to grab, so the strip
    /// doubles as a title bar.
    void moveWindowRequested();
    /// The user pressed record on this tile.
    void recordToggled(const QString &cameraId, bool recording);
    void recordingsRequested(const QString &cameraId);
    /// The user pressed the talk button, and chose what to send if it starts.
    void talkToggled(const QString &cameraId, bool talking, bool microphone);
    /// A PTZ button pressed or let go; see PtzPad::moveRequested.
    void ptzRequested(const QString &cameraId, const QString &op);
    void ptzPositionsRequested(const QString &cameraId, const QPoint &global);
    /// A camera on the automatic transport has not shown one picture over
    /// `transport` in several attempts. Whoever owns the camera's capabilities
    /// marks it failed and hands the tile a configuration that picks the next.
    void transportFailed(const QString &cameraId, const QString &transport);
    /// Pictures have begun to arrive, or several attempts in a row have
    /// brought none. Said once each, not at every further attempt.
    void reachableChanged(const QString &cameraId, bool reachable);

protected:
    /// What to hand the player: the camera's own address, or the loopback port
    /// Baichuan video is re-served on.
    QString playbackUrl() const;
    /// Loads `url`, the stream shownConfig() names, with a decoder set up for
    /// it. Every load goes through here.
    void load(const QString &url);
    void startBaichuan();
    void stopBaichuan();

    void mouseDoubleClickEvent(QMouseEvent *event) override;
    /// Keeps the connecting overlay on top of the video surface.
    void resizeEvent(QResizeEvent *event) override;
    /// On the picture: drag a rectangle to zoom to it, or drag a zoomed
    /// picture around. The wheel zooms at the pointer.
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    /// libmpv is handed this widget's native window id. That id is only usable
    /// once the widget has actually been realised, so playback starts here
    /// rather than in the constructor.
    void showEvent(QShowEvent *event) override;

private slots:
    void onVolumeSlider(int value);
    void onMuteToggled();

private:
    friend class ::TestZoom;
    friend class ::TestMainWindow;

    void buildUi();
    void createPlayer();
    void destroyPlayer();
    void pushVolume();
    /// Swaps the speaker icon and its tooltip to match the mute state.
    void updateMuteButton();


    void beginPlayback();
    /// Puts the floating strip across the foot of the picture. Only used while
    /// immersive; in the grid the layout does this.
    void layoutStrip();
    /// Puts the PTZ buttons in the picture's lower right corner, clear of the
    /// strip when that is laid over the picture too.
    void layoutPtzPad();
    void refreshStreamInfo();
    /// Re-elides the status line to the room the layout has left it.
    void updateStatusLabel();
    /// Settling after a change is over, whichever way: the timer stops
    /// and its spinner goes.
    void endSettling();
    void checkAlive();
    /// The shape of the picture, or of the last one when there is none.
    double knownAspect();
    /// The player's count of decoded pictures, from which a new stream's are counted.
    quint64 framesSoFar() const;

    /// A camera that has failed a few quick reloads is probably away (power,
    /// network, a reboot), and reloading every 15 s for as long as it stays
    /// away costs a decoder, a repaint 25 times a second and memory the C
    /// library keeps after each failed open. Instead the player is stopped,
    /// the tile shows a still card saying since when and when next, and the
    /// camera's port is tried with a plain TCP connect, after 30 s, then 1, 2
    /// and at most 5 minutes, each with some jitter so a houseful of cameras
    /// that went down together do not all knock at once. The stream is loaded
    /// again only once the port answers; its first frame resets all of this.
    void goOffline(const QString &why);
    /// After another try without a picture: falls back to another stream or
    /// transport, or goes offline. False to simply try again.
    bool giveUp(const QString &why);
    void dropZoomStream();
    void probe();
    void leaveOffline();
    void showOfflineCard();
    /// The wait before try `step` (0 = first) after going offline, without
    /// the jitter: 30, 60, 120, then 300 s.
    static int backoffSeconds(int step);

    /// What is played: the camera's configuration, with the main stream while
    /// zoomed in.
    CameraConfig shownConfig() const;
    bool canZoomToMain() const;
    /// Hands the zoom to mpv and picks the stream for it.
    void applyZoom();
    void pushZoom();
    void setZoomStream(bool on);
    void layoutZoomButton();

    CameraConfig m_config;

    ZoomView m_zoom;
    enum class Drag { None, Select, Pan };
    Drag m_drag{Drag::None};
    QPoint m_dragFrom;
    QRubberBand *m_rubberBand{nullptr};
    QToolButton *m_zoomButton{nullptr};
    /// Playing the main stream for the zoom.
    bool m_zoomStream{false};
    /// The main stream showed nothing; zoom stays on the configured stream.
    bool m_zoomStreamFailed{false};
    /// Back to the configured stream a while after zooming out.
    QTimer *m_zoomStreamTimer{nullptr};

    bool m_wantPlayback{false};
    /// Playback has been started since the last stop(): a later show of the
    /// tile leaves it running rather than loading the stream again.
    bool m_playbackBegun{false};
    QString m_hwdec;
    bool m_lowLatency{true};
    bool m_recording{false};

    MpvWidget *m_surface{nullptr};   ///< libmpv renders into Qt's GL context
    Spinner *m_spinner{nullptr};   ///< covers the surface until the first frame
    QTimer *m_firstFrameTimer{nullptr};
    /// Refreshes the line under the picture: resolution, rate, bitrate, codec.
    QTimer *m_infoTimer{nullptr};
    /// Notices a stream that has stopped arriving and fetches it again.
    QTimer *m_watchdog{nullptr};
    quint64 m_lastFrameCount{0};
    int m_stalledChecks{0};
    int m_reconnectAttempts{0};
    /// Decoded frames when the last load began: a stream that ends with no
    /// new ones is a failed open, not a stream that ran and stopped.
    quint64 m_framesAtLoad{0};
    /// The reload after a stream ends. One timer, not a single shot per end:
    /// ends that came faster than the delay each queued a reload of their
    /// own, and the reloads multiplied against an address that refused.
    QTimer *m_reloadTimer{nullptr};
    /// Waits for the next try while the camera is away; see goOffline().
    QTimer *m_probeTimer{nullptr};
    QTcpSocket *m_probe{nullptr};
    bool m_offline{false};
    void setReachable(bool reachable);
    std::optional<bool> m_reachable;   ///< as said by reachableChanged(), if ever
    int m_offlineStep{0};
    QDateTime m_offlineSince;
    QDateTime m_nextTry;
    /// Transports the automatic choice has already given up on for this tile.
    /// Without a camera's capabilities the choice falls back to RTSP whatever
    /// failed, so "the next transport" could be the same one, round and round.
    QSet<QString> m_gaveUpOn;
    /// Watchdog periods spent waiting for a Baichuan relay that isn't serving.
    int m_relayWaits{0};
    /// Whether this stream has shown anything since it was opened. A transport
    /// that never has is a candidate for giving up on; one that worked and then
    /// stalled is a camera having a bad minute.
    bool m_everDecoded{false};
    /// The picture's shape when there last was one (0: never).
    double m_lastAspect{0};
    /// While set, the stream is expected to be broken and the watchdog holds
    /// off: the camera has just been reconfigured and is rebuilding it.
    QTimer *m_settleTimer{nullptr};
    bool m_settling{false};
    int m_settleSecondsLeft{0};
    quint64 m_settleBaseline{0};
    /// Checks in a row on which frames have flowed since the change.
    int m_settleProgress{0};
    /// While true the inset around the picture is painted in the alert colour.
    bool m_alerting{false};
    QTimer *m_flashTimer{nullptr};
    QLabel *m_title{nullptr};
    /// The row of controls under the picture. Held on to because full screen
    /// takes it out of the layout and floats it over the video.
    QWidget *m_strip{nullptr};
    bool m_immersive{false};
    QLabel *m_status{nullptr};
    /// The full text, before eliding — kept so a resize can redo it.
    QString m_statusText;
    QLabel *m_motion{nullptr};
    /// Shown when the stream is arriving damaged, so a poor link is visible
    /// rather than being mistaken for a broken application.
    QLabel *m_health{nullptr};
    QTimer *m_healthTimer{nullptr};
    int m_errorsThisWindow{0};
    /// Said once per tile, not once per frame.
    bool m_warnedAboutProfile{false};
    SignalIndicator *m_signal{nullptr};
    QSlider *m_volumeSlider{nullptr};
    QToolButton *m_muteButton{nullptr};
    VolumePopout *m_volumePopout{nullptr};   ///< has the slider, but for full screen
    QToolButton *m_recordButton{nullptr};
    QToolButton *m_talkButton{nullptr};
    QToolButton *m_recordingsButton{nullptr};
    QLabel *m_micOn{nullptr};   ///< beside it, while the microphone is live
    void offerTalk();
    bool silenced() const { return m_config.muted || m_hushed; }
    bool m_microphoneLive{false};
    bool m_hushed{false};   ///< silent while the microphone is live
    QToolButton *m_ptzButton{nullptr};
    class PtzPad *m_ptzPad{nullptr};

    /// Only used when the transport is Baichuan: the protocol is spoken here
    /// and re-served to the player on a loopback port.
    /// Shared, and owned by the application rather than by this tile.
    QPointer<BaichuanStream> m_baichuan;
    QString m_baichuanUrl;
    /// Frame rate the camera announced, for the line under the picture. The
    /// stream itself carries a timestamp per frame, so nothing depends on this.
    int m_baichuanFps{0};
};

} // namespace leolink
