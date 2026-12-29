// Motion events over Baichuan (port 9000).
#pragma once

#include <memory>

#include <QHash>
#include <QStringList>

#include "Config.h"
#include "EventSource.h"

namespace leolink {

class BaichuanApi;

/// The camera's alarms, heard on the Baichuan session BaichuanApi keeps for
/// the camera, for one with no ONVIF to report through — an E1 with its web
/// server and RTSP off. See BaichuanApi::watchAlarms().
///
/// Every alarm carries the whole state of its channel. Told apart here into
/// what began and what ended, one per kind seen, as ONVIF reports them.
class BaichuanEvents : public EventSource {
    Q_OBJECT

public:
    explicit BaichuanEvents(const CameraConfig &camera, QObject *parent = nullptr);
    ~BaichuanEvents() override;

    void start() override;
    void stop() override;
    Log::Category category() const override { return Log::Category::Baichuan; }

private:
    void heard(int channel, bool active, const QString &what);

    CameraConfig m_camera;
    /// What each channel's last alarm listed.
    QHash<int, QStringList> m_on;
    std::shared_ptr<BaichuanApi> m_api;
    int m_watch{0};
};

} // namespace leolink
