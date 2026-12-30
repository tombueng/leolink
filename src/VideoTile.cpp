#include "VideoTile.h"

#include "BaichuanStream.h"
#include "PtzPad.h"
#include "Log.h"

#include <cmath>
#include <iterator>

#if defined(__GLIBC__)
#include <malloc.h>
#endif

#include <QFrame>
#include <QRandomGenerator>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QMouseEvent>
#include <QIcon>
#include <QPainter>
#include <QRubberBand>
#include <QSlider>
#include <QAbstractButton>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include "MpvWidget.h"
#include "SignalIndicator.h"
#include "Spinner.h"

namespace leolink {

namespace {

/// Alert red, readable on light and dark alike. This one colour stays fixed on
/// purpose — an alert that changed shade with the theme would be harder to spot.
const QColor kAlertRed{0xc0, 0x39, 0x2b};

/// Width of the frame drawn around the picture during an alert.
constexpr int kAlertBorder = 6;
/// Reconnects without a single picture before the automatic transport moves
/// on: about forty-five seconds, enough for a camera that is merely slow to
/// open a stream, short of leaving a black tile for minutes.
constexpr int kFallbackAttempts = 3;
/// Failed reloads, quick ones, before a tile stops reloading and waits for the
/// camera to answer: with the watchdog's 15 s, about a minute of trying, which
/// covers a camera rebooting or switching day and night mode.
constexpr int kQuickTries = 3;
/// How long a try at the camera's port may take before it counts as no answer.
constexpr int kProbeTimeoutMs = 5000;

/// A drag shorter than this on either side is a click, not a selection.
constexpr int kMinSelection = 12;
/// Zoom per wheel notch.
constexpr double kWheelStep = 1.25;
/// How long the main stream stays after zooming out, so zooming straight back
/// in doesn't reload it.
constexpr int kZoomStreamHoldMs = 10000;

QString motionStyle()
{
    return QStringLiteral("QLabel { background:%1; color:white;"
                          " border-radius:3px; padding:1px 6px;"
                          " font-weight:bold; }")
        .arg(kAlertRed.name());
}

/// Builds one of the small buttons in the control strip.
///
/// What a strip button does, said both ways: as the tooltip, and as the name a
/// screen reader reads. The buttons show an icon (or, without an icon theme,
/// a glyph such as 🔊), so without the name a screen reader had only
/// "button" or an emoji's name to say.
void setTip(QAbstractButton *button, const QString &tip)
{
    button->setToolTip(tip);
    button->setAccessibleName(tip);
}

/// Theme icons rather than text glyphs wherever the desktop provides them:
/// they follow the icon theme, scale properly, and look like the rest of the
/// system. The glyph stays as a fallback for bare setups with no icon theme.
///
/// The size is derived from the font rather than fixed, so the buttons grow
/// with the desktop's font scaling instead of staying at 16 pixels on a 4K
/// screen — which is what made them too small to hit.
QToolButton *stripButton(QWidget *parent, const QString &themeIcon,
                         const QString &glyph, const QString &tip)
{
    auto *button = new QToolButton(parent);
    button->setAutoRaise(true);
    setTip(button, tip);
    button->setFocusPolicy(Qt::NoFocus);

    const int side = qMax(22, parent->fontMetrics().height() + 8);
    button->setIconSize(QSize(side, side));
    button->setMinimumSize(side + 8, side + 6);

    const QIcon icon = QIcon::fromTheme(themeIcon);
    if (!icon.isNull()) {
        button->setIcon(icon);
    } else {
        button->setText(glyph);
        QFont font = button->font();
        font.setPointSizeF(font.pointSizeF() * 1.4);
        button->setFont(font);
    }
    return button;
}

/// Muted variant of the current text colour, so secondary labels recede in
/// whichever theme the desktop is using instead of being hardcoded grey.
QString mutedStyle(const QPalette &palette)
{
    QColor c = palette.color(QPalette::WindowText);
    c.setAlpha(150);
    return QStringLiteral("QLabel { background:transparent; color:rgba(%1,%2,%3,%4);"
                          " padding:1px 6px; }")
        .arg(c.red()).arg(c.green()).arg(c.blue()).arg(c.alpha());
}

} // namespace

VideoTile::VideoTile(const CameraConfig &config, QString hwdec, bool lowLatency,
                     QWidget *parent)
    : QWidget(parent), m_config(config), m_hwdec(std::move(hwdec)),
      m_lowLatency(lowLatency)
{
    buildUi();
}

VideoTile::~VideoTile()
{
    destroyPlayer();
}

void VideoTile::buildUi()
{
    setMinimumSize(240, 160);

    auto *outer = new QVBoxLayout(this);
    // A constant inset around the picture, normally invisible, painted red
    // while an alert is up. The frame therefore sits *outside* mpv's window
    // instead of over it.
    //
    // A translucent wash across the picture was tried first and does not work:
    // mpv renders into its own X window, so a Qt widget on top either covers
    // it completely or disappears behind it, depending on whether it has a
    // native window of its own. There is nothing in between without an ARGB
    // visual and a compositor to match.
    //
    // The inset is permanent rather than added when alerting, because changing
    // it would resize mpv's surface on every event — a visible hiccup in the
    // picture exactly when it matters.
    outer->setContentsMargins(kAlertBorder, kAlertBorder, kAlertBorder, 0);
    outer->setSpacing(0);

    // The tile must claim its whole grid cell; without this the layout hands
    // it only its size hint and the rest of the cell stays empty.
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    // ── video surface ───────────────────────────────────────────────────────
    // A GL widget Qt owns, into which libmpv draws. Not a native window handed
    // to mpv: that arrangement broke every time Qt recreated the window.
    m_surface = new MpvWidget(this);
    m_surface->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    outer->addWidget(m_surface, 1);

    // mpv saying "this stream has ended" is far more reliable than waiting for
    // a timer to notice nothing arrived.
    connect(m_surface, &MpvWidget::endOfFile, this, [this](const QString &reason) {
        if (!m_wantPlayback || reason == QLatin1String("stop") ||
            reason == QLatin1String("quit"))
            return;
        // A Baichuan camera's address exists only while its relay is serving.
        // With the relay down there is nothing to reload: an empty address
        // failed at once and came straight back here, so the tile retried
        // twice a second, a log line each time, for as long as the camera
        // stayed away. The relay's "ready" starts playback once it is back.
        if (playbackUrl().isEmpty()) {
            setStatusText(tr("connecting over Baichuan…"));
            return;
        }
        if (m_offline)
            return;
        // A camera rebuilding its encoder refuses for a while: not counted.
        if (m_settling) {
            m_reloadTimer->start();
            return;
        }
        // Ended without a single new frame: the open failed. An address that
        // refuses fails within milliseconds, so these count as tries too, or
        // a refusing camera was reloaded every second and a half for ever.
        if (m_surface->decodedFrames() == m_framesAtLoad) {
            ++m_reconnectAttempts;
            if (giveUp(QStringLiteral("stream ended (%1) %2 times without a picture")
                           .arg(reason).arg(m_reconnectAttempts)))
                return;
        }
        LEO_WARN(Stream, m_config.label(),
                 QStringLiteral("Stream ended (%1) after %2 decoded frames, "
                                "reloading %3")
                     .arg(reason)
                     .arg(m_surface->decodedFrames())
                     .arg(playbackUrl()));
        setStatusText(tr("stream ended (%1) — reconnecting").arg(reason));
        m_reloadTimer->start();
    });
    m_reloadTimer = new QTimer(this);
    m_reloadTimer->setSingleShot(true);
    m_reloadTimer->setInterval(1500);
    connect(m_reloadTimer, &QTimer::timeout, this, [this] {
        const QString url = playbackUrl();
        if (m_wantPlayback && m_surface && !url.isEmpty() && !m_offline)
            load(url);
    });
    m_probeTimer = new QTimer(this);
    m_probeTimer->setSingleShot(true);
    connect(m_probeTimer, &QTimer::timeout, this, &VideoTile::probe);
    connect(m_surface, &MpvWidget::logMessage, this,
            [this](const QString &text, bool warning) {
        // mpv's own warnings, verbatim. They name the codec, the decoder and
        // the frame that failed, which is most of a diagnosis on its own.
        // What detailed logging adds (every property set, every stage of
        // opening a stream) is mpv thinking aloud, not a warning: filed as
        // one, hundreds of lines a minute buried the real ones.
        if (warning)
            LEO_WARN(Stream, m_config.label(), text);
        else
            LEO_DEBUG(Stream, m_config.label(), text);

        // One case is worth translating from mpv's language into advice,
        // because it is invisible, common, and fixable in ten seconds.
        //
        // Graphics drivers implement *Constrained* Baseline, Main and High. A
        // camera set to plain "Base" emits profile 0x42, which Mesa does not
        // offer, so the frames fail, mpv falls back to software and says
        // nothing further. Everything then works — while decoding 2560x1440 on
        // the processor. The picture is identical; only the fan knows.
        if (!m_warnedAboutProfile &&
            text.contains(QLatin1String("Hardware decoding of this stream is "
                                        "unsupported"))) {
            m_warnedAboutProfile = true;
            LEO_WARN(Stream, m_config.label(),
                     QStringLiteral(
                         "The graphics driver will not decode this stream, so "
                         "it is being decoded on the processor. The usual "
                         "cause is the camera's H.264 profile being set to "
                         "\"Base\": drivers implement Constrained Baseline, "
                         "Main and High, but not plain Baseline. Changing the "
                         "profile to High under camera settings usually "
                         "restores hardware decoding at identical quality."));
        }
        // Anything the decoder complains about counts towards stream health;
        // only complaints, not the "using software decoding" of detailed logs.
        if (warning && (text.contains(QLatin1String("decoding"), Qt::CaseInsensitive) ||
            text.contains(QLatin1String("corrupt"), Qt::CaseInsensitive) ||
            text.contains(QLatin1String("no frame"), Qt::CaseInsensitive) ||
            text.contains(QLatin1String("out of range"), Qt::CaseInsensitive)))
            ++m_errorsThisWindow;
    });

    // Judged over ten seconds rather than instantly: a single damaged frame
    // after a reconnect is normal and not worth alarming anyone about. While
    // the camera is reconfiguring, nothing is counted at all.
    m_healthTimer = new QTimer(this);
    m_healthTimer->setInterval(10000);
    connect(m_healthTimer, &QTimer::timeout, this, [this] {
        const int errors = m_errorsThisWindow;
        m_errorsThisWindow = 0;
        if (!m_health)
            return;
        if (m_settling) {
            m_health->hide();
            return;
        }

        if (errors < 3) {
            m_health->hide();
            return;
        }
        m_health->setText(errors < 25 ? tr("WEAK SIGNAL") : tr("BAD STREAM"));
        m_health->setStyleSheet(
            QStringLiteral("QLabel { background:%1; color:white;"
                           " border-radius:3px; padding:1px 6px;"
                           " font-weight:bold; }")
                .arg(errors < 25 ? QStringLiteral("#d38f28") : kAlertRed.name()));
        m_health->setToolTip(
            tr("%n damaged frame(s) in the last ten seconds.\n\n"
               "Usually a weak Wi-Fi signal, or a bitrate set too low for the "
               "resolution. leolink repairs what it can — this is what it "
               "could not.", nullptr, errors));
        m_health->show();
    });
    m_healthTimer->start();

    // Sits on top of the surface until video actually arrives. Parented to the
    // tile, not the surface: a child of the native mpv window would be painted
    // over by mpv itself.
    m_spinner = new Spinner(this);
    m_spinner->setText(tr("connecting…"));
    m_spinner->raise();

    m_rubberBand = new QRubberBand(QRubberBand::Rectangle, this);
    // Opaque like the PTZ pad: over mpv's picture, translucency shows garbage.
    m_zoomButton = stripButton(this, QStringLiteral("zoom-original"), QStringLiteral("⤢"),
                               tr("Show the whole picture"));
    m_zoomButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_zoomButton->setAutoFillBackground(true);
    m_zoomButton->setBackgroundRole(QPalette::Window);
    m_zoomButton->hide();
    connect(m_zoomButton, &QToolButton::clicked, this, [this] {
        m_zoom.reset();
        applyZoom();
    });
    m_zoomStreamTimer = new QTimer(this);
    m_zoomStreamTimer->setSingleShot(true);
    m_zoomStreamTimer->setInterval(kZoomStreamHoldMs);
    connect(m_zoomStreamTimer, &QTimer::timeout, this, [this] {
        if (!m_zoom.isZoomed())
            setZoomStream(false);
    });

    // libmpv gives no Qt signal for "first frame". Polling the video width a
    // few times a second is far simpler than wiring up its wakeup callback,
    // and the cost is negligible.
    m_firstFrameTimer = new QTimer(this);
    m_firstFrameTimer->setInterval(150);
    connect(m_firstFrameTimer, &QTimer::timeout, this, [this] {
        if (m_surface && m_surface->videoWidth() > 0) {
            m_spinner->hide();
            m_spinner->setText(tr("connecting…"));
            m_firstFrameTimer->stop();
        }
    });

    // The status line is worth more than the word "main stream": it shows what
    // the camera is actually delivering, which is how you notice a camera
    // quietly dropping to half the frame rate it promised.
    m_infoTimer = new QTimer(this);
    m_infoTimer->setInterval(2000);
    connect(m_infoTimer, &QTimer::timeout, this, &VideoTile::refreshStreamInfo);

    // A stream can stop without anything failing loudly: change the camera's
    // resolution and it restarts its encoder, the RTSP session ends, and mpv
    // simply has nothing more to draw. Nothing in the chain asks for it back,
    // so the picture stays dark for ever. This watches the frame counter and
    // reloads when it stops moving.
    m_watchdog = new QTimer(this);
    m_watchdog->setInterval(3000);
    connect(m_watchdog, &QTimer::timeout, this, &VideoTile::checkAlive);

    // ── control strip ───────────────────────────────────────────────────────
    // Everything below follows the desktop palette, so the strip fits a light
    // theme as naturally as a dark one.
    auto *bar = new QFrame(this);
    bar->setFrameShape(QFrame::NoFrame);
    bar->setAutoFillBackground(true);
    bar->setBackgroundRole(QPalette::Window);
    m_strip = bar;

    auto *row = new QHBoxLayout(bar);
    row->setContentsMargins(6, 3, 6, 3);
    row->setSpacing(6);

    m_title = new QLabel(m_config.label(), bar);
    m_title->setStyleSheet(QStringLiteral("QLabel { font-weight:600; }"));
    row->addWidget(m_title);

    m_motion = new QLabel(QString(), bar);
    m_motion->setStyleSheet(mutedStyle(palette()));
    row->addWidget(m_motion);

    m_health = new QLabel(QString(), bar);
    m_health->hide();
    row->addWidget(m_health);

    m_status = new QLabel(tr("connecting…"), bar);
    m_status->setStyleSheet(mutedStyle(palette()));
    // It must be allowed to shrink. Without this the label insists on its full
    // width, the layout gives it to it, and the text runs under the buttons —
    // "sub stre" with the rest behind the speaker icon. setStatusText() elides
    // the text to whatever width it actually ends up with.
    m_status->setMinimumWidth(0);
    m_status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    row->addWidget(m_status, 1);

    m_signal = new SignalIndicator(bar);
    m_signal->hide();   // shown once a camera reports a strength
    row->addWidget(m_signal);

    m_muteButton = stripButton(bar, QStringLiteral("audio-volume-high"),
                               QStringLiteral("🔊"), tr("Mute this camera"));
    m_muteButton->setCheckable(true);
    m_muteButton->setChecked(m_config.muted);
    connect(m_muteButton, &QToolButton::clicked, this, &VideoTile::onMuteToggled);
    row->addWidget(m_muteButton);
    updateMuteButton();

    m_volumeSlider = new QSlider(Qt::Horizontal, bar);
    m_volumeSlider->setRange(0, 100);
    m_volumeSlider->setValue(m_config.volume);
    m_volumeSlider->setFixedWidth(90);
    m_volumeSlider->setToolTip(tr("Volume"));
    connect(m_volumeSlider, &QSlider::valueChanged, this, &VideoTile::onVolumeSlider);
    row->addWidget(m_volumeSlider);

    m_recordButton = stripButton(bar, QStringLiteral("media-record"),
                                 QStringLiteral("⏺"), tr("Record this camera"));
    m_recordButton->setCheckable(true);
    connect(m_recordButton, &QToolButton::clicked, this, [this](bool on) {
        emit recordToggled(m_config.id, on);
    });
    row->addWidget(m_recordButton);

    // Talking back. Hidden until a camera has shown it has a speaker: on the
    // majority of models it does nothing, and a button that never works is
    // worse than one that is not there.
    m_talkButton = stripButton(bar, QStringLiteral("audio-input-microphone"),
                               QStringLiteral("🗣"), tr("Speak through the camera"));
    m_talkButton->setCheckable(true);
    m_talkButton->hide();
    connect(m_talkButton, &QToolButton::clicked, this, [this](bool on) {
        if (!on) {
            emit talkToggled(m_config.id, false, false);
            return;
        }
        m_talkButton->setChecked(false);   // until something is chosen
        offerTalk();
    });
    m_micOn = new QLabel(QStringLiteral("\u25cf ") + tr("MIC ON"), bar);
    m_micOn->setStyleSheet(motionStyle());
    m_micOn->hide();
    row->addWidget(m_micOn);
    row->addWidget(m_talkButton);

    // Turning the camera. Hidden, like talking, until the camera has said it
    // has a motor; checked, it lays the buttons over the picture.
    m_ptzButton = stripButton(bar, QStringLiteral("transform-move"),
                              QStringLiteral("✥"), tr("Turn the camera"));
    m_ptzButton->setCheckable(true);
    m_ptzButton->hide();
    connect(m_ptzButton, &QToolButton::toggled, this, [this](bool on) {
        if (!m_ptzPad)
            return;
        if (!on)
            emit ptzRequested(m_config.id, QStringLiteral("Stop"));
        m_ptzPad->setVisible(on);
        if (on) {
            layoutPtzPad();
            m_ptzPad->raise();
        }
    });
    row->addWidget(m_ptzButton);

    m_ptzPad = new PtzPad(this);
    m_ptzPad->hide();
    connect(m_ptzPad, &PtzPad::moveRequested, this,
            [this](const QString &op) { emit ptzRequested(m_config.id, op); });

    auto *cog = stripButton(bar, QStringLiteral("configure"),
                            QStringLiteral("⚙"), tr("Camera settings"));
    connect(cog, &QToolButton::clicked, this,
            [this] { emit settingsRequested(m_config.id); });
    row->addWidget(cog);

    outer->addWidget(bar, 0);
}

// ── player lifecycle ────────────────────────────────────────────────────────

void VideoTile::createPlayer()
{
    if (!m_surface)
        return;

    auto set = [this](const char *name, const QString &value) {
        m_surface->setOption(QString::fromLatin1(name), value);
    };

    // Surveillance wants "now" rather than "smooth", but not at any price. An
    // earlier version used mpv's own low-latency profile; two of its options
    // cut stream probing so short that recordings came out empty, and two more
    // skipped synchronisation. What is left keeps latency low through a short
    // read-ahead alone.
    if (m_lowLatency) {
        set("cache-pause", QStringLiteral("no"));
        set("video-sync", QStringLiteral("audio"));
        set("interpolation", QStringLiteral("no"));

        // Sound was left at mpv's defaults, which is a fifth of a second of
        // output buffer on top of everything else — and since video-sync is
        // "audio", the picture waits for it. Halving it takes that off both.
        //
        // Not lower: below about 60 ms an output that is even briefly late
        // produces clicks, and a camera microphone is not worth that.
        set("audio-buffer", QStringLiteral("0.1"));
        // Nothing to resample towards a display clock: the audio is the clock.
        set("audio-stream-silence", QStringLiteral("no"));
    }
    set("cache", QStringLiteral("yes"));
    set("demuxer-max-bytes", QStringLiteral("16MiB"));
    // What has been played is kept too, for seeking back — up to 50 MiB by
    // default, per tile. A live picture is never sought back in, so that was
    // memory filling for nothing: a main stream fills it in under a minute,
    // a sub stream within the hour, and then holds it for as long as the
    // window is open.
    set("demuxer-max-back-bytes", QStringLiteral("0"));
    set("demuxer-readahead-secs",
        m_lowLatency ? QStringLiteral("0.3") : QStringLiteral("1.0"));
    set("rtsp-transport", QStringLiteral("tcp"));   // UDP loses packets

    // ── surviving a damaged stream ──────────────────────────────────────────
    // Cameras on marginal Wi-Fi, or squeezed into too low a bitrate, emit
    // H.264 with broken slice headers and missing packets. Left alone the
    // decoder gives up on those frames and the picture fills with green
    // blocks or freezes.
    //
    // enable_er lets the decoder carry on through damaged frames, and ec
    // conceals what is missing by borrowing from neighbours instead of
    // showing raw garbage. Measured against a genuinely broken stream from
    // this camera: 74 visible decode errors in 35 seconds without them,
    // 2 with. That is the difference between unusable and watchable.
    set("vd-lavc-o", QStringLiteral("enable_er=1,ec=favor_inter+deblock"));
    // If hardware decoding keeps failing, fall back to software rather than
    // showing nothing — slower is better than blank.
    //
    // Not 3, which was the first value here and far too eager. An RTSP stream
    // is joined mid-picture: the first packets are predicted frames whose
    // reference has already gone past, and a hardware decoder errors on every
    // one of them. Three was reached before the first key frame arrived, so
    // hardware decoding was abandoned on every single start and the whole
    // stream ran in software — quietly, since the fallback is the decoder
    // working as designed. Twenty is past the opening burst and still well
    // short of what a genuinely broken driver produces.
    set("hwdec-software-fallback", QStringLiteral("20"));
    // Leave out late pictures rather than draw every one. With "no", a tile
    // drawn more slowly than its camera sends falls behind and stays there.
    // "vo" still decodes them all, and only skips drawing the late ones.
    set("framedrop", QStringLiteral("vo"));

    // Named explicitly rather than left to mpv. Measured on this hardware:
    // mpv chose vulkan-copy while rendering through OpenGL, and the picture
    // came out solid green. Keeping decode and rendering on one API fixes it.
    set("hwdec", m_hwdec.isEmpty() ? QStringLiteral("vaapi,nvdec,no") : m_hwdec);

    if (m_config.effectiveTransport() == QLatin1String("baichuan")) {
        // The relay wraps the camera's pictures in MPEG-TS, so the stream says
        // what it is and when each picture is due. Naming the format saves the
        // probe; everything else — the rate, the timing — mpv now reads for
        // itself, which is the point of the container being there at all.
        set("demuxer", QStringLiteral("lavf"));
        set("demuxer-lavf-format", QStringLiteral("mpegts"));
    } else {
        // Options outlive the stream, and the player stays when the transport
        // changes.
        set("demuxer", QString());
        set("demuxer-lavf-format", QString());
    }

    set("keep-open", QStringLiteral("no"));
    set("idle", QStringLiteral("yes"));
    set("osc", QStringLiteral("no"));
    // mpv loads its bundled Lua scripts by default, including the one that
    // hands unknown URLs to youtube-dl. A camera viewer has no use for any of
    // them, and one fewer thing between the network and the decoder is worth
    // having.
    set("load-scripts", QStringLiteral("no"));
    set("input-default-bindings", QStringLiteral("no"));
    set("input-vo-keyboard", QStringLiteral("no"));
    // A camera that drops off the network should come back by itself.
    set("stream-lavf-o", QStringLiteral("reconnect=1,reconnect_streamed=1"));

    if (qEnvironmentVariableIsSet("LEOLINK_MPV_DEBUG")) {
        set("terminal", QStringLiteral("yes"));
        set("msg-level", QStringLiteral("all=v"));
    }

    pushVolume();
}

void VideoTile::destroyPlayer()
{
    if (m_surface)
        m_surface->stop();
}

void VideoTile::start()
{
    if (m_config.host.isEmpty()) {
        setStatusText(tr("no host configured"));
        return;
    }
    m_wantPlayback = true;
    // Deferred until the widget is on screen — see showEvent().
    if (isVisible())
        beginPlayback();
}

void VideoTile::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    // The GL widget can only build its render context once it is on screen;
    // MpvWidget holds the URL until then. Only the first show starts it,
    // though: every show used to load the stream afresh, so leaving one
    // camera's full screen, or restoring the window, reconnected every other
    // camera — a new session each, on cameras that allow a handful.
    if (m_wantPlayback && !m_playbackBegun)
        beginPlayback();
}

QString VideoTile::playbackUrl() const
{
    // Baichuan is spoken by leolink itself and re-served on a loopback port,
    // so the address only exists once that connection is up.
    if (m_config.effectiveTransport() == QLatin1String("baichuan"))
        return m_baichuanUrl;
    return shownConfig().streamUrl();
}

void VideoTile::startBaichuan()
{
    stopBaichuan();
    m_baichuanUrl.clear();

    // Shared with whatever else is reading this camera — a recording, motion
    // detection — so the camera gives up one session for all of them.
    m_baichuan = BaichuanStream::shared(shownConfig());
    if (m_baichuan->announcedFps() > 0)
        m_baichuanFps = m_baichuan->announcedFps();
    connect(m_baichuan, &BaichuanStream::formatKnown, this,
            [this](int, int, int fps) {
                // Kept for the line under the picture. Nothing depends on it
                // any more: the stream carries its own timing, so a camera that
                // announces one rate and sends another is no longer a problem
                // that accumulates — it is not a problem at all.
                if (fps > 0)
                    m_baichuanFps = fps;
            });

    const auto play = [this](const QString &url) {
        if (m_baichuanUrl == url)
            return;
        m_baichuanUrl = url;
        m_relayWaits = 0;
        if (m_spinner)
            m_spinner->setAnimated(true);
        // The relay is back: the "unreachable" card must not cover it.
        if (m_offline) {
            leaveOffline();
            return;
        }
        if (m_wantPlayback && m_surface)
            load(url);
    };
    connect(m_baichuan, &BaichuanStream::ready, this, play);
    // Already serving, for someone else: nothing more will be announced.
    if (m_baichuan->isReady())
        play(m_baichuan->url());
    connect(m_baichuan, &BaichuanStream::failed, this, [this](const QString &why) {
        setStatusText(why);
        // Retried on the usual watchdog schedule rather than immediately: a
        // camera that refused once will refuse again a second later, and a
        // tight loop would hold its session pool open for nothing.
        if (m_wantPlayback)
            QTimer::singleShot(5000, this, [this] {
                if (m_wantPlayback)
                    startBaichuan();
            });
    });
}

void VideoTile::stopBaichuan()
{
    if (!m_baichuan)
        return;
    // Not stopped: others may be reading it, and it closes by itself once
    // nobody is.
    disconnect(m_baichuan, nullptr, this, nullptr);
    m_baichuan = nullptr;
}

void VideoTile::beginPlayback()
{
    m_playbackBegun = true;
    createPlayer();

    if (m_config.effectiveTransport() == QLatin1String("baichuan")) {
        setStatusText(tr("connecting over Baichuan…"));
        m_spinner->setGeometry(m_surface->geometry());
        m_spinner->show();
        m_spinner->raise();
        m_firstFrameTimer->start();
        m_infoTimer->start();
        m_lastFrameCount = framesSoFar();
        m_stalledChecks = 0;
        m_everDecoded = false;
        m_watchdog->start();
        startBaichuan();
        return;
    }
    // The URL is the single most useful line in the log: it says which
    // transport, which stream and which channel were asked for, and a
    // surprising number of reports come down to the wrong one of the three.
    const QString stream = shownConfig().stream;
    LEO_INFO(Stream, m_config.label(),
             QStringLiteral("Opening %1 (transport=%2, stream=%3, decoder=%4, "
                            "low latency=%5)")
                 .arg(playbackUrl(), m_config.effectiveTransport(), stream,
                      m_hwdec.isEmpty() ? QStringLiteral("vaapi,nvdec,no") : m_hwdec,
                      m_lowLatency ? QStringLiteral("yes") : QStringLiteral("no")));
    load(playbackUrl());
    setStatusText(m_config.transport == QLatin1String("custom")
                      ? tr("custom stream")
                      : (stream == QLatin1String("main")
                             ? tr("main stream")
                             : tr("sub stream")));
    m_infoTimer->start();
    m_lastFrameCount = framesSoFar();
    m_stalledChecks = 0;
    m_everDecoded = false;
    m_watchdog->start();
    m_spinner->setGeometry(m_surface->geometry());
    m_spinner->show();
    m_spinner->raise();
    m_firstFrameTimer->start();
}

void VideoTile::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    updateStatusLabel();
    if (m_spinner && m_spinner->isVisible())
        m_spinner->setGeometry(m_surface->geometry());
    layoutStrip();
    if (m_zoom.isZoomed()) {
        m_zoom.clamp(QSizeF(m_surface->size()), knownAspect());
        pushZoom();
    }
}

void VideoTile::setImmersive(bool on)
{
    if (m_immersive == on || !m_strip)
        return;
    m_immersive = on;

    auto *outer = qobject_cast<QVBoxLayout *>(layout());
    if (!outer)
        return;

    if (on) {
        // Out of the layout, but still a child of the tile: a child of the
        // video surface would be painted over by mpv, which is why the
        // connecting spinner is parented here too.
        outer->removeWidget(m_strip);
        m_strip->hide();
        layoutStrip();
    } else {
        outer->addWidget(m_strip, 0);
        m_strip->show();
    }

    // Without tracking, a pointer moved across the picture with no button held
    // produces no events at all, and the controls would never come back.
    setMouseTracking(on);
    const QList<QWidget *> children = findChildren<QWidget *>();
    for (QWidget *child : children)
        child->setMouseTracking(on);
}

bool VideoTile::ptzHeld() const
{
    return m_ptzPad && m_ptzPad->isHeld();
}

bool VideoTile::pointerOnControls() const
{
    // underMouse() holds for a widget whose child is under the pointer too,
    // so a button on the strip counts as the strip.
    return (m_strip && m_strip->isVisible() && m_strip->underMouse())
        || (m_ptzPad && m_ptzPad->isVisible() && m_ptzPad->underMouse());
}

void VideoTile::setControlsVisible(bool visible)
{
    if (!m_immersive || !m_strip)
        return;
    if (visible) {
        layoutStrip();
        m_strip->show();
        m_strip->raise();
    } else {
        m_strip->hide();
    }
    // The buttons over the picture go and come back with the strip.
    if (m_ptzPad && m_ptzButton) {
        m_ptzPad->setVisible(visible && m_ptzButton->isChecked());
        layoutPtzPad();
    }
}

void VideoTile::layoutStrip()
{
    layoutPtzPad();
    if (!m_immersive || !m_strip || !m_surface)
        return;
    const QRect video = m_surface->geometry();
    const int height = m_strip->sizeHint().height();
    m_strip->setGeometry(video.left(), video.bottom() + 1 - height,
                         video.width(), height);
}

void VideoTile::layoutPtzPad()
{
    if (!m_ptzPad || !m_surface || !m_ptzPad->isVisible())
        return;
    const QRect video = m_surface->geometry();
    const QSize size = m_ptzPad->sizeHint();
    int bottom = video.bottom() - 6;
    if (m_immersive && m_strip && m_strip->isVisible())
        bottom -= m_strip->sizeHint().height();
    m_ptzPad->setGeometry(video.right() - 6 - size.width() + 1,
                          bottom - size.height() + 1, size.width(), size.height());
    m_ptzPad->raise();
}

void VideoTile::stop()
{
    // A tile is stopped before it is deleted, and a deleted pad gets no hide
    // event: an arrow held through a grid rebuild ran the camera on to the
    // end of its travel.
    if (m_ptzPad)
        m_ptzPad->release();
    m_wantPlayback = false;
    m_playbackBegun = false;
    stopBaichuan();
    if (m_watchdog)
        m_watchdog->stop();
    if (m_infoTimer)
        m_infoTimer->stop();
    if (m_reloadTimer)
        m_reloadTimer->stop();
    if (m_probeTimer)
        m_probeTimer->stop();
    if (m_probe) {
        m_probe->abort();
        m_probe->deleteLater();
        m_probe = nullptr;
    }
    m_offline = false;
    m_offlineStep = 0;
    m_offlineSince = QDateTime();
    m_relayWaits = 0;
    if (m_spinner)
        m_spinner->setAnimated(true);
    if (m_surface)
        m_surface->stop();
}

quint64 VideoTile::framesSoFar() const
{
    // The player outlives a stream: restart() and the zoom's switch to the
    // main stream keep it, and its count goes on. Counted from zero, the last
    // stream's pictures were taken for the new one's, and a stream that showed
    // nothing never fell back to the next transport or the sub stream.
    return m_surface ? m_surface->decodedFrames() : 0;
}

void VideoTile::restart()
{
    stop();
    destroyPlayer();
    start();
}

// ── configuration ───────────────────────────────────────────────────────────

void VideoTile::applyConfig(const CameraConfig &config)
{
    const bool streamChanged = !config.sameStream(m_config);
    m_config = config;
    if (streamChanged) {
        m_zoomStreamFailed = false;
        if (!canZoomToMain())
            m_zoomStream = false;
    }

    m_title->setText(m_config.label());
    m_volumeSlider->setValue(m_config.volume);
    m_muteButton->setChecked(silenced());
    updateMuteButton();
    if (streamChanged)
        restart();
    else
        pushVolume();
}

void VideoTile::pushVolume()
{
    if (!m_surface)
        return;
    m_surface->setPropertyDouble(QStringLiteral("volume"), m_config.volume);
    m_surface->setPropertyFlag(QStringLiteral("mute"), silenced());
}

void VideoTile::onVolumeSlider(int value)
{
    m_config.volume = value;
    // Nudging the slider up is an unambiguous "let me hear it".
    if (value > 0 && silenced()) {
        m_config.muted = false;
        m_hushed = false;
        m_muteButton->setChecked(false);
        updateMuteButton();
    }
    pushVolume();
    emit volumeChanged(m_config.id, m_config.volume, m_config.muted);
}

void VideoTile::updateMuteButton()
{
    if (!m_muteButton)
        return;
    const QString name = silenced() ? QStringLiteral("audio-volume-muted")
                                        : QStringLiteral("audio-volume-high");
    const QIcon icon = QIcon::fromTheme(name);
    if (!icon.isNull())
        m_muteButton->setIcon(icon);
    else
        m_muteButton->setText(silenced() ? QStringLiteral("🔇")
                                             : QStringLiteral("🔊"));
    setTip(m_muteButton, silenced() ? tr("Unmute this camera")
                                        : tr("Mute this camera"));
}

void VideoTile::onMuteToggled()
{
    m_config.muted = m_muteButton->isChecked();
    m_hushed = false;
    updateMuteButton();
    pushVolume();
    emit volumeChanged(m_config.id, m_config.volume, m_config.muted);
}

// ── presentation ────────────────────────────────────────────────────────────

void VideoTile::setMotionActive(bool active)
{
    if (!m_motion)
        return;
    m_motion->setText(active ? tr("MOTION") : QString());
    m_motion->setStyleSheet(active ? motionStyle() : mutedStyle(palette()));
}

void VideoTile::flashAlert(int milliseconds)
{
    if (milliseconds <= 0)
        return;

    if (!m_flashTimer) {
        m_flashTimer = new QTimer(this);
        m_flashTimer->setSingleShot(true);
        connect(m_flashTimer, &QTimer::timeout, this, [this] {
            m_alerting = false;
            update();
        });
    }

    m_alerting = true;
    update();
    m_flashTimer->start(milliseconds);   // restarts while activity continues
}

void VideoTile::paintEvent(QPaintEvent *event)
{
    QWidget::paintEvent(event);
    if (!m_alerting)
        return;

    // Only the inset is painted; the picture itself is never touched.
    QPainter painter(this);
    painter.setPen(Qt::NoPen);
    painter.setBrush(kAlertRed);
    const QRect inner = m_surface->geometry();
    painter.drawRect(QRect(0, 0, width(), inner.top()));                    // top
    painter.drawRect(QRect(0, inner.bottom() + 1, width(),
                           height() - inner.bottom() - 1));                 // bottom
    painter.drawRect(QRect(0, 0, inner.left(), height()));                  // left
    painter.drawRect(QRect(inner.right() + 1, 0,
                           width() - inner.right() - 1, height()));         // right
}

void VideoTile::setWifiSignal(int strength)
{
    if (m_signal)
        m_signal->setStrength(strength);
}

void VideoTile::setLinkType(const QString &activeLink)
{
    if (!m_signal)
        return;

    // Reolink spells the wired case several ways depending on model and
    // firmware, so anything that is not clearly wireless counts as wired.
    SignalIndicator::Link link = SignalIndicator::Link::Wired;
    const QString value = activeLink.toLower();
    if (value.contains(QLatin1String("wifi")) ||
        value.contains(QLatin1String("wlan")))
        link = SignalIndicator::Link::WiFi;
    else if (value.contains(QLatin1String("3g")) ||
             value.contains(QLatin1String("4g")) ||
             value.contains(QLatin1String("5g")) ||
             value.contains(QLatin1String("lte")) ||
             value.contains(QLatin1String("cellular")))
        link = SignalIndicator::Link::Cellular;

    m_signal->setLink(link);
    m_signal->setVisible(link != SignalIndicator::Link::Wired);
}

void VideoTile::setStatusText(const QString &text)
{
    m_statusText = text;
    updateStatusLabel();
}

void VideoTile::updateStatusLabel()
{
    if (!m_status)
        return;
    // Elided to whatever room is left, so a narrow tile shows "main stream ·
    // 2560x1440 · …" rather than running the text under the buttons and
    // cutting it off mid-letter.
    const int room = m_status->width();
    const QString elided =
        m_status->fontMetrics().elidedText(m_statusText, Qt::ElideRight, room);
    // A single letter followed by an ellipsis reads as a fault rather than as
    // shortening. Below that, nothing at all is tidier — the whole text is in
    // the tooltip either way.
    m_status->setText(elided.size() >= 8 ? elided : QString());
    m_status->setToolTip(m_statusText);
}

void VideoTile::expectDisruption(int seconds)
{
    if (!m_settleTimer) {
        m_settleTimer = new QTimer(this);
        m_settleTimer->setInterval(1000);
        connect(m_settleTimer, &QTimer::timeout, this, [this] {
            if (!m_surface || !m_wantPlayback) {
                endSettling();
                return;
            }

            // Back as soon as frames actually flow again. A camera usually
            // rebuilds its encoder in three or four seconds; waiting out a
            // fixed twenty for the rare slow case just makes every change look
            // like a failure. Flowing means on two checks in a row: a decoder
            // still has a few of the old stream's frames to put out just after
            // the change, and one tick of those is not the camera being back.
            const quint64 decoded = m_surface->decodedFrames();
            if (decoded > m_settleBaseline) {
                m_settleBaseline = decoded;
                if (++m_settleProgress >= 2) {
                    endSettling();
                    m_stalledChecks = 0;
                    m_errorsThisWindow = 0;
                    return;
                }
            } else {
                m_settleProgress = 0;
            }

            setStatusText(tr("camera is reconfiguring… %1 s")
                              .arg(m_settleSecondsLeft));

            // Ask again every few seconds rather than once at the end: the
            // stream comes back when the camera is ready, not on our schedule.
            // But not while frames are flowing again: reloaded then, the
            // stream that has just recovered starts over, and a recovery that
            // takes a couple of seconds could keep meeting the next reload.
            if (m_settleSecondsLeft % 4 == 0 && m_settleProgress == 0)
                load(playbackUrl());

            if (--m_settleSecondsLeft <= 0) {
                endSettling();
                m_stalledChecks = 0;   // let the watchdog take over again
            }
        });
    }

    m_settling = true;
    m_errorsThisWindow = 0;
    m_settleSecondsLeft = qMax(4, seconds);
    m_settleBaseline = m_surface ? m_surface->decodedFrames() : 0;
    m_settleProgress = 0;
    setStatusText(tr("camera is reconfiguring… %1 s").arg(m_settleSecondsLeft));
    m_spinner->setGeometry(m_surface->geometry());
    m_spinner->setText(tr("camera is reconfiguring…"));
    m_spinner->show();
    m_spinner->raise();
    m_settleTimer->start();
}

void VideoTile::endSettling()
{
    if (m_settleTimer)
        m_settleTimer->stop();
    m_settling = false;
    m_settleProgress = 0;
    // The spinner shown for the change goes with it. Nothing else took it
    // away: the first-frame watcher only runs from a fresh start, and the
    // picture never lost its width, so "reconfiguring…" stayed over live
    // video until the tile was next restarted.
    if (m_spinner) {
        m_spinner->hide();
        m_spinner->setText(tr("connecting…"));
    }
}

void VideoTile::checkAlive()
{
    if (!m_surface || !m_wantPlayback || m_offline)
        return;

    // Changing resolution, frame rate or profile makes the camera tear its
    // encoder down and build a new one. For a good twenty seconds it emits
    // half-formed frames or nothing at all. Reconnecting into that only
    // restarts the same mess — and reconnecting repeatedly, as this used to,
    // could keep a camera unusable long after it had actually recovered.
    if (m_settling)
        return;

    // Decoded frames, not painted ones. Qt repaints on resize and exposure
    // even when nothing new has arrived, so counting paints reported a frozen
    // stream as healthy — which is exactly how a dead picture went unnoticed.
    const quint64 frames = m_surface->decodedFrames();
    if (frames != m_lastFrameCount) {
        m_lastFrameCount = frames;
        m_stalledChecks = 0;
        m_reconnectAttempts = 0;
        m_everDecoded = true;
        m_offlineStep = 0;
        m_offlineSince = QDateTime();
        m_gaveUpOn.clear();
        return;
    }

    // Five quiet checks — fifteen seconds. A camera switching between day and
    // night mode, or re-keying its encoder, can go quiet for several seconds
    // without anything being wrong, and reconnecting through that makes the
    // picture worse rather than better.
    if (++m_stalledChecks < 5)
        return;
    m_stalledChecks = 0;

    // A Baichuan camera's address exists only while its relay is serving.
    // With the camera away there is nothing to reload: loading the empty
    // address failed at once, logged a reconnect every 15 s for as long as
    // the camera stayed away, and counted towards giving up on Baichuan for
    // the session. The relay's "ready" starts playback once it is back.
    if (playbackUrl().isEmpty()) {
        setStatusText(tr("connecting over Baichuan…"));
        // Its relay retries the camera on its own, backing off; the tile only
        // stops turning its ring once that has gone on a while.
        if (++m_relayWaits >= kQuickTries)
            m_spinner->setAnimated(false);
        return;
    }

    // Not the transport's fault: the main stream may be more than this machine
    // or link manages.
    if (m_zoomStream && !m_everDecoded) {
        dropZoomStream();
        return;
    }

    ++m_reconnectAttempts;
    if (giveUp(QStringLiteral("no new frames after %1 reloads")
                   .arg(m_reconnectAttempts - 1)))
        return;

    // Logged at warning level with everything needed to tell the two causes
    // apart: a camera that stopped sending, and a decoder that stopped
    // accepting what it sends.
    const MpvWidget::StreamInfo info = m_surface->streamInfo();
    LEO_WARN(Stream, m_config.label(),
             QStringLiteral("No new frames for 15 s — reconnect attempt %1. "
                            "Last state: %2x%3 %4 %5 fps, %6 kbit/s, core-idle=%7")
                 .arg(m_reconnectAttempts)
                 .arg(info.width).arg(info.height)
                 .arg(info.codec.isEmpty() ? QStringLiteral("?") : info.codec)
                 .arg(info.fps, 0, 'f', 1)
                 .arg(info.bitrateKbps, 0, 'f', 0)
                 .arg(m_surface->isIdle() ? QStringLiteral("yes")
                                          : QStringLiteral("no")));
    setStatusText(tr("stream lost — reconnecting (%1)").arg(m_reconnectAttempts));
    m_spinner->setGeometry(m_surface->geometry());
    m_spinner->show();
    m_spinner->raise();
    m_firstFrameTimer->start();

    // A plain loadfile is enough; the render context stays valid, which is the
    // whole point of not handing mpv a window of its own.
    load(playbackUrl());
}

void VideoTile::refreshStreamInfo()
{
    if (!m_surface)
        return;
    const MpvWidget::StreamInfo info = m_surface->streamInfo();
    if (info.width <= 0)
        return;   // nothing playing yet; leave the "connecting" text alone

    // The aspect can change with the stream.
    if (m_zoom.isZoomed()) {
        m_zoom.clamp(QSizeF(m_surface->size()), knownAspect());
        pushZoom();
    }

    // The stream name stays first: it is the one thing that says *which*
    // stream this is, and the numbers underneath mean little without it. A
    // camera reached by a URL of one's own has no main or sub stream to speak
    // of, and calling it one is simply wrong.
    QStringList parts;
    if (m_config.transport == QLatin1String("custom"))
        parts << tr("custom stream");
    else
        parts << (shownConfig().stream == QLatin1String("main") ? tr("main stream")
                                                                : tr("sub stream"));
    parts << QStringLiteral("%1×%2").arg(info.width).arg(info.height);
    if (info.fps > 0.0)
        parts << tr("%1 fps").arg(info.fps, 0, 'f', info.fps < 10 ? 1 : 0);
    if (info.bitrateKbps > 0.0) {
        parts << (info.bitrateKbps >= 1000
                      ? tr("%1 Mbit/s").arg(info.bitrateKbps / 1000.0, 0, 'f', 1)
                      : tr("%1 kbit/s").arg(info.bitrateKbps, 0, 'f', 0));
    }
    if (!info.codec.isEmpty())
        parts << info.codec.toUpper();

    setStatusText(parts.join(QStringLiteral(" · ")));
}

QImage VideoTile::grabRendered()
{
    return m_surface ? m_surface->grabRendered() : QImage();
}

quint64 VideoTile::renderedFrames() const
{
    return m_surface ? m_surface->renderedFrames() : 0;
}

bool VideoTile::saveScreenshot(const QString &path)
{
    return m_surface && m_surface->command(
        {QStringLiteral("screenshot-to-file"), path, QStringLiteral("video")});
}

void VideoTile::setTalkAvailable(bool available)
{
    if (m_talkButton)
        m_talkButton->setVisible(available);
}

void VideoTile::setPtzAvailable(bool canMove, bool canZoom)
{
    if (!m_ptzButton || !m_ptzPad)
        return;
    m_ptzPad->setZoomAvailable(canZoom);
    m_ptzButton->setVisible(canMove);
    if (!canMove)
        m_ptzButton->setChecked(false);
    layoutPtzPad();
}

void VideoTile::offerTalk()
{
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    for (const bool microphone : {true, false}) {
        menu->addAction(microphone ? tr("Microphone") : tr("Sound file…"), this,
                        [this, microphone] {
                            m_talkButton->setChecked(true);
                            emit talkToggled(m_config.id, true, microphone);
                        });
    }
    // Above it: the strip is at the foot of the tile, often of the screen.
    menu->popup(m_talkButton->mapToGlobal(QPoint(0, -menu->sizeHint().height())));
}

void VideoTile::setTalking(bool talking, bool microphone)
{
    if (!m_talkButton)
        return;
    const QSignalBlocker block(m_talkButton);
    m_talkButton->setChecked(talking);
    setTip(m_talkButton, talking ? tr("Stop speaking")
                                 : tr("Speak through the camera"));

    // The camera hears its own speaker: out of this machine's speakers and
    // into the microphone again, that howls. With headphones it doesn't, and
    // the mute button brings the sound back.
    m_microphoneLive = talking && microphone;
    m_hushed = m_microphoneLive;
    m_micOn->setVisible(m_microphoneLive);
    m_talkButton->setStyleSheet(
        m_microphoneLive ? QStringLiteral("QToolButton { background:%1; color:white; border-radius:3px; }")
                               .arg(kAlertRed.name())
                         : QString());
    m_muteButton->setChecked(silenced());
    updateMuteButton();
    pushVolume();
}

void VideoTile::setRecording(bool recording)
{
    m_recording = recording;
    m_title->setText(recording ? QStringLiteral("\u25cf %1").arg(m_config.label())
                               : m_config.label());
    m_title->setStyleSheet(
        recording
            ? QStringLiteral("QLabel { color:%1; font-weight:600; }").arg(kAlertRed.name())
            : QStringLiteral("QLabel { font-weight:600; }"));

    if (m_recordButton) {
        QSignalBlocker block(m_recordButton);   // do not re-emit into MainWindow
        m_recordButton->setChecked(recording);
        const QIcon icon = QIcon::fromTheme(recording
                                                ? QStringLiteral("media-playback-stop")
                                                : QStringLiteral("media-record"));
        if (!icon.isNull())
            m_recordButton->setIcon(icon);
        setTip(m_recordButton, recording ? tr("Stop recording")
                                         : tr("Record this camera"));
    }
}

void VideoTile::mousePressEvent(QMouseEvent *event)
{
    // Only the strip below the video: dragging on the picture itself would
    // fight with the double-click that toggles full screen. In full screen
    // there is nothing to drag — and the strip is over the picture, so the
    // test below would hand the whole tile to the window manager.
    if (!m_immersive && event->button() == Qt::LeftButton &&
        event->position().y() > m_surface->geometry().bottom()) {
        emit moveWindowRequested();
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton && m_surface->videoAspect() > 0 &&
        m_surface->geometry().contains(event->position().toPoint())) {
        m_drag = m_zoom.isZoomed() ? Drag::Pan : Drag::Select;
        m_dragFrom = event->position().toPoint();
        if (m_drag == Drag::Pan)
            m_surface->setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void VideoTile::mouseMoveEvent(QMouseEvent *event)
{
    const QPoint at = event->position().toPoint();
    if (m_drag == Drag::Select) {
        const QRect band = QRect(m_dragFrom, at).normalized() & m_surface->geometry();
        if (band.width() >= kMinSelection || band.height() >= kMinSelection) {
            m_rubberBand->setGeometry(band);
            m_rubberBand->show();
            m_rubberBand->raise();
        }
        event->accept();
        return;
    }
    if (m_drag == Drag::Pan) {
        m_zoom.panBy(at - m_dragFrom, QSizeF(m_surface->size()), knownAspect());
        m_dragFrom = at;
        pushZoom();
        event->accept();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void VideoTile::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_drag == Drag::None || event->button() != Qt::LeftButton) {
        QWidget::mouseReleaseEvent(event);
        return;
    }
    if (m_drag == Drag::Select) {
        m_rubberBand->hide();
        const QRect band =
            QRect(m_dragFrom, event->position().toPoint()).normalized() & m_surface->geometry();
        if (band.width() >= kMinSelection && band.height() >= kMinSelection) {
            m_zoom.zoomTo(QRectF(band.translated(-m_surface->geometry().topLeft())),
                          QSizeF(m_surface->size()), knownAspect());
            applyZoom();
        }
    } else {
        m_surface->setCursor(Qt::OpenHandCursor);
    }
    m_drag = Drag::None;
    event->accept();
}

void VideoTile::wheelEvent(QWheelEvent *event)
{
    const QPointF at = event->position() - QPointF(m_surface->geometry().topLeft());
    // The shape of the last picture when there is none: zoomed in on a main
    // stream that never came, the wheel must still go out again.
    const double aspect = knownAspect();
    const int delta = event->angleDelta().y();
    if (aspect <= 0 || delta == 0 || !QRectF(m_surface->rect()).contains(at)) {
        QWidget::wheelEvent(event);
        return;
    }
    m_zoom.zoomBy(std::pow(kWheelStep, delta / 120.0), at, QSizeF(m_surface->size()), aspect);
    applyZoom();
    event->accept();
}

double VideoTile::knownAspect()
{
    const double now = m_surface->videoAspect();
    if (now > 0)
        m_lastAspect = now;
    return m_lastAspect;
}

void VideoTile::load(const QString &url)
{
    // A sub stream is decoded on one thread. Left to choose, the decoder
    // took one per core and one more, and decoding pictures side by side
    // holds each one back a frame for every thread past the first: on four
    // cores, four frames, about a quarter of a second at 15 fps, on a stream
    // one thread decodes with room to spare. Each thread also keeps pictures
    // of its own — measured, 11 MB per tile. A main stream, and anything a
    // custom address points at, still gets the threads: a 5-megapixel H.265
    // picture decoded in software may need them. Hardware decoding uses
    // none either way. A property, not an option: set at run time, it takes
    // effect when the stream loaded next opens its decoder.
    const CameraConfig shown = shownConfig();
    const bool small = shown.stream == QLatin1String("sub") &&
                       shown.effectiveTransport() != QLatin1String("custom");
    m_surface->setProperty(QStringLiteral("vd-lavc-threads"),
                           small ? QStringLiteral("1") : QStringLiteral("0"));
    m_framesAtLoad = m_surface->decodedFrames();
    m_surface->play(url);
}

// ── digital zoom ────────────────────────────────────────────────────────────

CameraConfig VideoTile::shownConfig() const
{
    CameraConfig shown = m_config;
    if (m_zoomStream)
        shown.stream = QStringLiteral("main");
    return shown;
}

bool VideoTile::canZoomToMain() const
{
    return m_config.stream != QLatin1String("main") &&
           m_config.effectiveTransport() != QLatin1String("custom") && !m_zoomStreamFailed;
}

void VideoTile::applyZoom()
{
    pushZoom();
    if (m_zoom.isZoomed()) {
        m_zoomStreamTimer->stop();
        if (canZoomToMain())
            setZoomStream(true);
    } else if (m_zoomStream) {
        m_zoomStreamTimer->start();
    }
}

void VideoTile::pushZoom()
{
    const QPointF pan = m_zoom.mpvPan();
    m_surface->setPropertyDouble(QStringLiteral("video-zoom"), m_zoom.mpvZoom());
    m_surface->setPropertyDouble(QStringLiteral("video-pan-x"), pan.x());
    m_surface->setPropertyDouble(QStringLiteral("video-pan-y"), pan.y());

    if (m_zoom.isZoomed()) {
        const QString factor = QStringLiteral("%1×").arg(m_zoom.factor(), 0, 'f', 1);
        m_zoomButton->setText(m_zoomButton->icon().isNull() ? QStringLiteral("⤢ ") + factor
                                                            : factor);
        m_zoomButton->adjustSize();
        m_zoomButton->show();
        layoutZoomButton();
        if (m_drag != Drag::Pan)
            m_surface->setCursor(Qt::OpenHandCursor);
    } else {
        m_zoomButton->hide();
        m_surface->unsetCursor();
    }
}

void VideoTile::setZoomStream(bool on)
{
    if (m_zoomStream == on)
        return;
    m_zoomStream = on;
    LEO_INFO(Stream, m_config.label(),
             on ? QStringLiteral("Zoomed in: switching to the main stream")
                : QStringLiteral("Zoomed out: back to the %1 stream").arg(m_config.stream));
    if (m_wantPlayback)
        restart();
}

void VideoTile::layoutZoomButton()
{
    if (!m_zoomButton->isVisible())
        return;
    const QRect video = m_surface->geometry();
    m_zoomButton->move(video.right() - 6 - m_zoomButton->width() + 1, video.top() + 6);
    m_zoomButton->raise();
}

void VideoTile::mouseDoubleClickEvent(QMouseEvent *event)
{
    emit fullscreenRequested(m_config.id);
    event->accept();
}

// ── a camera that is away ───────────────────────────────────────────────────

int VideoTile::backoffSeconds(int step)
{
    static constexpr int kSteps[] = {30, 60, 120, 300};
    return kSteps[qBound(0, step, int(std::size(kSteps)) - 1)];
}

void VideoTile::dropZoomStream()
{
    LEO_WARN(Stream, m_config.label(),
             QStringLiteral("The main stream showed nothing; zooming on the %1 stream")
                 .arg(m_config.stream));
    m_zoomStreamFailed = true;
    setZoomStream(false);
}

bool VideoTile::giveUp(const QString &why)
{
    if (m_zoomStream && !m_everDecoded && m_reconnectAttempts >= kFallbackAttempts) {
        dropZoomStream();
        return true;
    }
    if (m_config.transport == QLatin1String("auto") && !m_everDecoded &&
        m_reconnectAttempts >= kFallbackAttempts) {
        const QString transport = m_config.effectiveTransport();
        if (m_gaveUpOn.contains(transport)) {
            goOffline(QStringLiteral("no picture over %1 again").arg(transport));
            return true;
        }
        m_gaveUpOn.insert(transport);
        LEO_WARN(Stream, m_config.label(),
                 QStringLiteral("No picture over %1 in %2 attempts — trying the "
                                "next transport")
                     .arg(transport)
                     .arg(m_reconnectAttempts));
        m_reconnectAttempts = 0;
        emit transportFailed(m_config.id, transport);
        return true;
    }
    if (m_reconnectAttempts > kQuickTries) {
        goOffline(why);
        return true;
    }
    return false;
}

void VideoTile::goOffline(const QString &why)
{
    if (!m_wantPlayback || !m_surface)
        return;
    const QDateTime now = QDateTime::currentDateTime();
    if (!m_offline) {
        // Nothing loaded, no decoder held, nothing redrawn.
        m_offline = true;
        m_watchdog->stop();
        m_reloadTimer->stop();
        m_firstFrameTimer->stop();
        m_surface->stop();
        if (!m_offlineSince.isValid())
            m_offlineSince = now;
    }
    // Up to a fifth either way, so cameras that went down together spread out.
    const int base = backoffSeconds(m_offlineStep);
    const int jitter = int(QRandomGenerator::global()->bounded(base * 2 / 5 + 1)) - base / 5;
    const int wait = base + jitter;
    ++m_offlineStep;
    m_nextTry = now.addSecs(wait);
    m_probeTimer->start(wait * 1000);
    LEO_WARN(Stream, m_config.label(),
             QStringLiteral("Away (%1); trying it again in %2 s").arg(why).arg(wait));
    showOfflineCard();
#if defined(__GLIBC__)
    // Each failed open leaves memory freed on a worker thread, which glibc
    // keeps in that thread's arena rather than handing back: measured, about
    // 10 MB per failed reload of an unreachable camera. Hand it back.
    malloc_trim(0);
#endif
}

void VideoTile::showOfflineCard()
{
    const QLocale locale;
    const QString since = locale.toString(m_offlineSince.time(), QLocale::ShortFormat);
    const QString next = locale.toString(m_nextTry.time(), QLocale::ShortFormat);
    const QString text = tr("unreachable since %1 · next try %2").arg(since, next);
    setStatusText(text);
    m_spinner->setAnimated(false);
    m_spinner->setText(text);
    m_spinner->setGeometry(m_surface->geometry());
    m_spinner->show();
    m_spinner->raise();
}

void VideoTile::probe()
{
    if (!m_offline || !m_wantPlayback || m_probe)
        return;
    const QUrl url(playbackUrl());
    int port = url.port();
    if (port < 0) {
        const QString scheme = url.scheme().toLower();
        port = scheme == QLatin1String("rtsp")    ? 554
             : scheme == QLatin1String("rtsps")   ? 322
             : scheme == QLatin1String("https")   ? 443
             : scheme == QLatin1String("rtmp")    ? 1935
                                                  : 80;
    }
    const QString scheme = url.scheme().toLower();
    if (url.host().isEmpty() || scheme == QLatin1String("udp") ||
        scheme == QLatin1String("rtp") || scheme == QLatin1String("srt")) {
        // Nothing to knock on: load it and let the watchdog judge.
        leaveOffline();
        return;
    }

    m_probe = new QTcpSocket(this);
    auto *socket = m_probe;
    auto *deadline = new QTimer(socket);
    deadline->setSingleShot(true);
    const auto finish = [this, socket, port](bool answered) {
        if (m_probe != socket)
            return;   // stopped meanwhile
        m_probe = nullptr;
        socket->abort();
        socket->deleteLater();
        if (answered)
            leaveOffline();
        else
            goOffline(QStringLiteral("no answer on port %1").arg(port));
    };
    connect(socket, &QTcpSocket::connected, this, [finish] { finish(true); });
    connect(socket, &QTcpSocket::errorOccurred, this, [finish] { finish(false); });
    connect(deadline, &QTimer::timeout, this, [finish] { finish(false); });
    deadline->start(kProbeTimeoutMs);
    socket->connectToHost(url.host(), quint16(port));
}

void VideoTile::leaveOffline()
{
    if (!m_offline)
        return;
    m_offline = false;
    LEO_INFO(Stream, m_config.label(),
             QStringLiteral("Answering again; loading %1").arg(playbackUrl()));
    // One more failed load and it is away again, with the next longer wait:
    // the port answering says the camera is up, not that it serves video yet.
    m_reconnectAttempts = kQuickTries;
    m_stalledChecks = 0;
    m_lastFrameCount = m_surface->decodedFrames();
    m_spinner->setAnimated(true);
    m_spinner->setText(tr("connecting…"));
    setStatusText(tr("connecting…"));
    m_watchdog->start();
    m_firstFrameTimer->start();
    load(playbackUrl());
}

} // namespace leolink
