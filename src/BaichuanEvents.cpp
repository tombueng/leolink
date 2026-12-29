#include "BaichuanEvents.h"

#include "BaichuanApi.h"

namespace leolink {

BaichuanEvents::BaichuanEvents(const CameraConfig &camera, QObject *parent)
    : EventSource(parent), m_camera(camera)
{
}

BaichuanEvents::~BaichuanEvents()
{
    stop();
}

void BaichuanEvents::start()
{
    if (m_api)
        return;
    m_api = BaichuanApi::forCamera(m_camera, m_camera.secret());
    m_watch = m_api->watchAlarms(
        this,
        [this](int channel, bool active, const QString &what) {
            heard(channel, active, what);
        },
        [this](const QString &why) {
            // The next session starts with the whole state again.
            m_on.clear();
            emit lost(tr("Lost the camera's alarms: %1").arg(why));
        });
}

void BaichuanEvents::stop()
{
    if (!m_api)
        return;
    m_api->unwatchAlarms(m_watch);
    m_api.reset();
    m_on.clear();
}

void BaichuanEvents::heard(int channel, bool active, const QString &what)
{
    LEO_DEBUG(Baichuan, m_camera.label(),
              QStringLiteral("Alarm on channel %1: %2")
                  .arg(channel)
                  .arg(what.isEmpty() ? QStringLiteral("none") : what));

    static const QString motion = QStringLiteral("MD");
    const QStringList now = active ? what.split(QLatin1Char(',')) : QStringList();
    const QStringList before = m_on.value(channel);
    m_on.insert(channel, now);

    // What began goes first, so that "MD" giving way to "people" is one event
    // going on and not one ending and another starting. Plain motion is always
    // reported: with nothing before and nothing now, that "off" is the
    // camera's first word on how things stand.
    QList<EventReport> began, ended;
    for (const QString &kind : now) {
        if (kind != motion && !before.contains(kind))
            began.append({channel, kind, true});
    }
    for (const QString &kind : before) {
        if (kind != motion && !now.contains(kind))
            ended.append({channel, kind, false});
    }
    const bool moving = now.contains(motion);
    (moving ? began : ended).append({channel, motion, moving});
    emit happened(began + ended);
}

} // namespace leolink
