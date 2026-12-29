#include "MotionWatcher.h"

#include <algorithm>
#include <utility>

#include "BaichuanEvents.h"
#include "DetectionKind.h"
#include "Log.h"
#include "OnvifEvents.h"
#include "Protocols.h"
#include "ReolinkClient.h"

namespace leolink {

MotionWatcher::MotionWatcher(QObject *parent) : QObject(parent) {}

MotionWatcher::~MotionWatcher()
{
    stop();
}

void MotionWatcher::watch(const QList<CameraConfig> &cameras)
{
    if (cameras.isEmpty())
        return;
    stop();

    // The first one supplies the address and the login. They are all on the
    // same device, so any of them would do.
    m_camera = cameras.first();
    m_cameras = cameras;
    m_activeById.clear();
    m_happening.clear();
    m_saidKinds.clear();

    switch (route(Feature::CameraMotion, m_camera.caps)) {
    case Protocol::Onvif: {
        auto *onvif = new OnvifEvents(m_camera, this);
        if (m_net)
            onvif->setNetwork(m_net);
        m_source = onvif;
        break;
    }
    case Protocol::Baichuan:
        m_source = new BaichuanEvents(m_camera, this);
        break;
    default:
        return;
    }
    connect(m_source, &EventSource::happened, this, &MotionWatcher::heard);
    connect(m_source, &EventSource::lost, this, &MotionWatcher::lost);
    m_source->start();
}

void MotionWatcher::stop()
{
    if (!m_source)
        return;
    // Whatever was happening is over as far as anyone listening can tell:
    // nothing will be heard from here to end it. Left on, it held a recording
    // open, a badge lit and actions running for a camera no longer watched —
    // or, watched again, stuck on if the new subscription found it had ended.
    for (const CameraConfig &camera : std::as_const(m_cameras)) {
        const QSet<QString> happening = m_happening.value(camera.id);
        for (const QString &what : happening)
            setHappening(camera, what, false);
    }
    m_source->stop();
    m_source->disconnect(this);
    m_source->deleteLater();
    m_source = nullptr;
}

bool MotionWatcher::concerns(const EventReport &report, const CameraConfig &camera) const
{
    // A camera with nothing else on its address is never asked: it has only one
    // answer, and firmware that names no source at all would otherwise go
    // unheard — which is how this behaved before recorders existed, and there
    // is no reason to make it stricter.
    //
    // One channel of a recorder looks like exactly that case from here and is
    // not it. A recorder sends every channel's events down the one
    // subscription, so taking them all for the single camera configured on it
    // reports the neighbours' motion as that camera's: an alert, a recording
    // and a webhook, all about a doorway nobody is watching. Worse than
    // silence, so a recorder is always routed by channel.
    const bool recorder = m_cameras.size() > 1 ||
                          m_cameras.first().channel > 0 ||
                          ReolinkClient::isRecorder(m_camera.host);
    if (!recorder)
        return true;
    if (report.channel < 0) {
        Log::write(Log::Level::Debug, m_source->category(), m_camera.label(),
                   QStringLiteral("Event names no channel, ignored on a recorder "
                                  "watching %1 camera(s): %2")
                       .arg(m_cameras.size()).arg(report.what));
        return false;
    }
    return camera.channel == report.channel;
}

void MotionWatcher::heard(const QList<EventReport> &reports)
{
    for (const CameraConfig &camera : std::as_const(m_cameras)) {
        QList<EventReport> mine;
        for (const EventReport &report : reports) {
            if (concerns(report, camera))
                mine << report;
        }
        for (qsizetype i = 0; i < mine.size() && m_source; ++i) {
            // What the message goes on to name, up to the first thing it says
            // is over: known now, so the event can begin with it.
            QStringList coming;
            for (qsizetype j = i; j < mine.size() && mine.at(j).on; ++j)
                coming << detectionKind(mine.at(j).what);
            setHappening(camera, mine.at(i).what, mine.at(i).on, coming);
        }
    }
}

void MotionWatcher::lost(const QString &reason)
{
    // Motion that was on when the connection went cannot be heard ending, and
    // left on it would hold a recording open until the camera came back.
    for (const CameraConfig &camera : std::as_const(m_cameras)) {
        const QSet<QString> happening = m_happening.value(camera.id);
        for (const QString &what : happening)
            setHappening(camera, what, false);
    }
    emit error(m_camera.id, reason);
}

void MotionWatcher::setHappening(const CameraConfig &camera, const QString &what, bool on,
                                 const QStringList &coming)
{
    QSet<QString> &happening = m_happening[camera.id];
    if (on)
        happening.insert(what);
    else
        happening.remove(what);
    const bool active = !happening.isEmpty();
    QStringList kinds;
    for (const QString &kind : detectionKinds()) {
        if (coming.contains(kind) ||
            std::any_of(happening.cbegin(), happening.cend(),
                        [&kind](const QString &w) { return detectionKind(w) == kind; }))
            kinds << kind;
    }
    const QStringList said = std::exchange(m_saidKinds[camera.id], kinds);
    if (std::any_of(kinds.cbegin(), kinds.cend(),
                    [&said](const QString &kind) { return !said.contains(kind); })) {
        Log::write(Log::Level::Info, m_source->category(), camera.label(),
                   QStringLiteral("Camera recognises: %1").arg(kinds.join(QStringLiteral(", "))));
        emit recognised(camera.id, kinds);
    }
    // The first report of a subscription goes out whatever it says: a
    // watcher started afresh is how leolink learns that motion carried over
    // from the last one has ended, which an unchanged "off" never said.
    if (!m_activeById.contains(camera.id) || m_activeById.value(camera.id) != active) {
        m_activeById.insert(camera.id, active);
        Log::write(Log::Level::Info, m_source->category(), camera.label(),
                   active ? QStringLiteral("Camera reports motion")
                          : QStringLiteral("Camera reports motion ended"));
        emit motionChanged(camera.id, active);
    }

    // Kept for isActive(): any watched camera seeing something.
    m_active = std::any_of(m_activeById.cbegin(), m_activeById.cend(),
                           [](bool on) { return on; });
}

} // namespace leolink
