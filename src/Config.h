// Camera list and application settings, persisted as JSON.
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

#include "EventActions.h"

namespace leolink {

/// What a camera was found to offer when leolink asked it. Learned at run
/// time, never written to the configuration file: a camera's ports can be
/// switched on and off from its own app, and an answer saved last month would
/// be a guess today.
struct Capabilities {
    bool operator==(const Capabilities &) const = default;

    /// False until the camera has been asked. Everything below is then
    /// assumed present, which is how leolink behaved before it asked anything.
    bool known{false};
    bool http{false};
    bool https{false};
    bool rtsp{false};
    /// What HTTP-FLV is served from inside the camera; the web server's /flv
    /// path closes the connection without an answer when RTMP is off.
    bool rtmp{false};
    bool onvif{false};
    bool baichuan{false};
    /// Port 9000 answered but the login there failed: a wrong password, or no
    /// session free at that moment. Baichuan is taken to be there, since the
    /// port is, but the camera's own list of what it has switched on is
    /// missing, so it is asked again at the next chance.
    bool unconfirmed{false};
    /// The address these were asked at. A camera given a new one since has
    /// to be asked again; empty for answers that came from anywhere else.
    QString askedHost;
    /// Transports that were tried this session and never produced a picture,
    /// so "auto" moves on to the next one rather than retrying it forever.
    QStringList failed;
    // Which of these each feature uses is decided in one place: route(), in
    // Protocols.h.
};

/// One configured camera.
struct CameraConfig {
    QString id;                  ///< stable key, generated once
    QString name;
    QString host;
    QString user{QStringLiteral("admin")};
    QString password;
    /// Instead of a stored password, run this and read the secret from stdout
    /// (`pass show reolink/hall`, `secret-tool lookup …`). Empty = use password.
    QString passwordCommand;
    /// Where this camera's password actually lives: "config" in the file
    /// below, "command" from passwordCommand, "keyring" in the desktop's
    /// secret store. The file stays the default: a wall display that comes up
    /// on its own has nobody to unlock a keyring for it.
    QString passwordSource{QStringLiteral("config")};
    /// Counted up whenever the password leolink signs in with is changed, so
    /// that cameras can be told apart where the password itself cannot: one
    /// kept in the system keyring already reads the same before and after.
    int passwordEpoch{0};
    QString uid;                 ///< Baichuan P2P id; empty = LAN only
    /// Which input of the device this camera is. Zero for a camera, which is
    /// what every standalone Reolink is; an NVR answers for all of its
    /// channels on one host, one address and one login, so a camera behind one
    /// is this host plus this number and nothing else. Every request that can
    /// be about a particular input carries it.
    int channel{0};
    QString stream{QStringLiteral("sub")};      ///< "main" or "sub"
    /// "auto", "flv", "rtsp", "baichuan" or "custom". Automatic takes the first
    /// of HTTP-FLV, RTSP and Baichuan that the camera turns out to offer.
    QString transport{QStringLiteral("rtsp")};
    /// Used when transport is "custom": any URL libmpv can open. Lets leolink
    /// show cameras from other makers, an NVR sub-stream, or a local file.
    QString customUrl;
    bool enabled{true};
    bool https{false};
    /// Muted by default — opening a wall of cameras should not fill the room
    /// with audio from every one of them at once.
    bool muted{true};
    int volume{50};

    /// Placement in the grid. row/col of -1 means "place me automatically";
    /// the spans let one camera cover several cells (2x1, 1x2, 2x2 …).
    int row{-1};
    int col{-1};
    int rowSpan{1};
    int colSpan{1};

    /// Follow the global event actions, or use this camera's own set.
    /// All or nothing on purpose: partly inherited settings are hard to reason
    /// about when something does not fire.
    bool useGlobalActions{true};
    ActionConfig actions;

    /// Legacy single-command field, kept so older configurations still work.
    /// Migrated into `actions` on load.
    QString motionCommand;
    // ── how motion is noticed ───────────────────────────────────────────────
    /// "camera" trusts the camera's own ONVIF events, "local" analyses the
    /// picture here, "both" accepts either, "off" ignores motion entirely.
    ///
    /// Local analysis exists for cameras that report nothing — older firmware,
    /// other makers, or a model with detection switched off — and costs one
    /// extra sub-stream connection per camera.
    QString motionSource{QStringLiteral("camera")};
    /// 144 characters of '1'/'0' over a 16x9 grid. Empty means watch it all.
    QString motionZones;
    int motionSensitivity{5};    ///< 1 (blunt) … 10 (twitchy)
    int motionMinArea{20};       ///< per mille of the watched area, 20 = 2%

    /// Raise events on sound as well. Needs a camera with a microphone.
    bool audioDetection{false};
    double audioThresholdDb{-35.0};
    int audioHoldSeconds{3};

    /// Record to disk while motion lasts. This is done on the PC from the live
    /// stream, so it works on cameras with no SD card fitted.
    bool recordOnMotion{false};
    /// Keep recording this many seconds after motion stops, so the tail of an
    /// event is not cut off mid-scene.
    int recordTrailingSeconds{15};
    /// Seconds *before* the trigger to include. Anything above zero means the
    /// stream is buffered continuously — the past cannot be recorded after the
    /// fact — so it costs one connection to the camera and a little disk.
    int recordPreSeconds{0};

    /// Record without stopping, keeping a rolling window. Written as segments
    /// rather than one file: a file cannot be trimmed at the front, so "the
    /// last day" in one file would mean rewriting it as every minute expires.
    bool continuousRecording{false};
    int continuousRetentionHours{24};
    /// Length of one archive file. Minutes, because a day of six-second
    /// segments is fourteen thousand files to scroll past.
    int continuousSegmentMinutes{10};

    QString label() const;
    /// The password, from wherever this camera keeps it. Blocks: a command is
    /// run, a keyring is asked, and both are wanted before a stream can start.
    /// Whatever comes back is registered with the log so it cannot appear in a
    /// diagnostics report, however it got here. For the keyring, a password
    /// still in `password` has been typed and not yet moved there, and wins.
    QString secret() const;
    /// rtsp://…  or  http://…/flv?…  depending on effectiveTransport().
    QString streamUrl() const;
    /// Whether there is a stream to open at all: an address, or Baichuan, which
    /// has one only once leolink serves it (BaichuanStream::openUrl()).
    bool hasStream() const;

    /// Run-time only; see Capabilities.
    Capabilities caps;
    /// The Baichuan port. Not in the file: every camera seen uses 9000, and
    /// only a test, pointing leolink at a camera of its own, changes it.
    quint16 baichuanPort{9000};
    /// The transport actually used: `transport`, unless that is "auto", in
    /// which case the first of flv, rtsp and baichuan the camera offers and
    /// that has not already failed. Before the camera has been asked, RTSP.
    QString effectiveTransport() const;
    /// `https`, or true when the camera is known to offer HTTPS and not HTTP —
    /// an E1 Zoom answers port 80 only with a redirect to 443, and following
    /// that redirect without this flag meant verifying a self-signed
    /// certificate and failing every login.
    bool effectiveHttps() const;

    /// Same device, same credentials. The password is resolved only when the
    /// two declare it differently (see samePasswordDeclared()).
    bool sameLogin(const CameraConfig &other) const;
    /// The password is kept in the same place on both sides — the same field,
    /// command or keyring entry — so resolving it would give the same answer.
    bool samePasswordDeclared(const CameraConfig &other) const;
    /// sameLogin(), and the same picture from it. streamUrl() can't tell: it
    /// is empty for Baichuan.
    bool sameStream(const CameraConfig &other) const;
};

/// A camera together with the cell it occupies.
struct Placement {
    QString cameraId;
    int row{0};
    int col{0};
    int rowSpan{1};
    int colSpan{1};
};

class Config {
public:
    QList<CameraConfig> cameras;
    /// Explicit grid size. 0 means "derive from the number of cameras", which
    /// gives the familiar 1x1, 2x1, 2x2, 3x3 progression.
    int gridColumns{0};
    int gridRows{0};
    /// The cameras as a list at the side and the one chosen there beside it,
    /// in place of the grid.
    bool cameraList{false};

    /// Default reactions to an event. A camera either follows these or
    /// replaces them entirely (CameraConfig::useGlobalActions).
    ActionConfig actions;

    /// Where motion recordings go. Empty means ~/Videos/leolink.
    QString recordDir;
    QString effectiveRecordDir() const;

    // ── window chrome ───────────────────────────────────────────────────────
    bool showMenuBar{true};
    bool showToolBar{true};
    bool showStatusBar{true};
    /// Drop the window decoration entirely — useful on a wall display.
    bool frameless{false};
    /// Keep running in the notification area instead of quitting on close.
    bool trayEnabled{true};
    bool closeToTray{true};
    bool minimizeToTray{false};
    /// "Don't show this again" was ticked on the notice that closing the
    /// window leaves leolink running in the tray.
    bool trayNoticeDismissed{false};

    // ── behaviour on motion ─────────────────────────────────────────────────
    /// Bring the window back when a camera reports motion.
    bool raiseOnMotion{false};
    /// When detection restarts — a setting changed, the grid rebuilt — end
    /// what was going on and report it afresh ("motion off", then a new
    /// event with its still, sound and actions). Off by default: an event
    /// still going on simply carries on.
    bool reportAgainOnRestart{false};
    /// "restore" puts the window back the size it had; "fullscreen" takes over
    /// the screen.
    QString raiseMode{QStringLiteral("restore")};

    /// UI language: "system", "en" or "de".
    QString language{QStringLiteral("system")};

    // ── decoding ────────────────────────────────────────────────────────────
    /// How video is decoded. Values: "hw", "auto", "copy", "off".
    ///
    /// The default names the backends explicitly instead of letting mpv pick,
    /// and that is not a preference — it is measured. On this hardware mpv's
    /// own choice was vulkan-copy while the renderer ran on OpenGL, and the
    /// picture came out solid green. Screenshotting mpv's rendered window and
    /// counting pixels where green dominates gave:
    ///
    ///     auto-copy    1.0000   unusable
    ///     vaapi-copy   0.9778   unusable
    ///     vaapi        0.0054   clean
    ///     software     0.0000   clean
    ///     vaapi,nvdec,no  0.0000   clean
    ///
    /// So the copy paths are the broken ones here, not the zero-copy path.
    /// Naming a priority list keeps decode and rendering on the same API.
    QString hwdec{QStringLiteral("hw")};
    /// Trade a little latency for a buffer. Off is fine for sub streams; a
    /// high-bitrate main stream needs somewhere to absorb network jitter.
    bool lowLatency{true};
    QString mpvHwdecValue() const;

    // ── diagnostics ─────────────────────────────────────────────────────────
    /// Record every request, decoder decision and reconnect. Off by default:
    /// it is verbose enough to matter on a machine left running for weeks, and
    /// the everyday log — errors, warnings, a thin line of activity — is
    /// written either way so an unexpected failure is never unrecorded.
    bool debugLogging{false};

    // ── alerting ────────────────────────────────────────────────────────────
    /// Tint the tile red briefly so a glance at the wall is enough.
    bool flashOnMotion{true};
    int flashMilliseconds{1500};
    bool soundOnMotion{false};
    /// When an event also is a notification: "never", "hidden" for while the
    /// window is hidden or minimised, or "behind" for whenever nobody has
    /// leolink in front of them.
    QString notifyEvents{QStringLiteral("hidden")};
    /// A camera that cannot be reached, and its coming back.
    bool notifyUnreachable{true};
    /// Sound file to play. Empty falls back to a freedesktop theme sound.
    QString soundFile;
    QString effectiveSoundFile() const;

    static QString path();
    /// An unreadable file is renamed, not overwritten by the next save.
    static Config load();
    /// Where load() put an unreadable file this run; empty if it didn't.
    static QString setAsideFile();
    bool save() const;

    QList<CameraConfig> active() const;

    /// Grid size actually used: the configured one, widened if a camera's
    /// placement would otherwise fall outside it.
    QPair<int, int> gridShape() const;

    /// Resolves every active camera to a concrete cell. Cameras with an
    /// explicit row/col keep it; the rest fill the first free cells in reading
    /// order. Overlaps are avoided, so a stale placement cannot hide a camera.
    QList<Placement> layout() const;

    static QString newId();
};

} // namespace leolink
