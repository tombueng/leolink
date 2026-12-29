// One protocol's report of what a camera sees.
#pragma once

#include <QList>
#include <QObject>
#include <QString>

#include "Log.h"

namespace leolink {

/// Something the camera reports started or ended.
struct EventReport {
    int channel{-1};   ///< the input it names, or -1 when it names none
    /// Tells apart the things a camera reports separately — plain motion, a
    /// person, a vehicle — so one ending does not end the others.
    QString what;
    bool on{false};
};

/// A device's own motion events, from whichever protocol carries them.
///
/// Each source speaks its protocol and reports what it heard in the same
/// terms; MotionWatcher decides which camera an event is about and whether
/// that camera is seeing motion. Which source a camera gets is the routing
/// table's decision (Feature::CameraMotion in Protocols.h).
class EventSource : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    virtual void start() = 0;
    virtual void stop() = 0;

    /// For the log: where these events came from.
    virtual Log::Category category() const = 0;

signals:
    /// What one message from the camera says, in its order: kept together, so
    /// that motion and the person who caused it are heard of as one.
    void happened(const QList<leolink::EventReport> &reports);
    /// The connection went, so nothing it said is happening can be heard to
    /// end. The source comes back by itself; `reason` is for the user.
    void lost(const QString &reason);
};

} // namespace leolink
