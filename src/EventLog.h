// Persistent record of what the cameras saw.
#pragma once

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

namespace leolink {

/// One thing that happened, with whatever media was captured alongside it.
struct EventEntry {
    QDateTime time;
    QDateTime end;         ///< when it was over; invalid for a moment, while it goes on,
                           ///< and for good if leolink was cut off during it
    QString cameraId;
    QString cameraName;
    QString type;          ///< "motion", "recording", "error" …
    QString message;
    QString videoPath;     ///< recording started for this event, if any
    QString imagePath;     ///< still captured at the moment of the event
    /// Names the event, so that it can be written again with more known.
    /// Empty in entries from before 28Dec2026.
    QString id;
    QStringList kinds;     ///< what the camera recognised, see detectionKinds()

    /// Whether it is one of a sort, see eventSorts(). Everything is of no sort.
    bool is(const QString &sort) const
    {
        return sort.isEmpty() || type == sort || kinds.contains(sort);
    }
    /// What to call it: what was recognised, or else its type.
    QStringList sorts() const { return kinds.isEmpty() ? QStringList{type} : kinds; }
};

/// The one place leolink's events go through: whoever sees something says so
/// here, and whoever shows or follows events reads or listens here.
///
/// Append-only, stored as JSON Lines.
///
/// One JSON object per line rather than one big array: appending never has to
/// rewrite the file, and a truncated final line costs one event instead of the
/// whole history. For the same reason an event is not changed in place: more
/// becoming known, it is appended again under the same id, and the last line
/// with an id is the one that counts.
///
/// Lives in ~/.local/share/leolink/events.jsonl.
class EventLog : public QObject {
    Q_OBJECT

public:
    explicit EventLog(QObject *parent = nullptr);
    ~EventLog() override;

    static QString path();

    void append(const EventEntry &entry);
    /// Writes an event again, with more known about it. It keeps its place.
    void update(const EventEntry &entry);

    /// Something that happened at one moment: a recording started, a webhook
    /// that failed. `cameraId` may be empty.
    void note(const QString &type, const QString &cameraId, const QString &cameraName,
              const QString &message, const QString &videoPath = {});

    /// Something that lasts. One event of a type can be under way per camera:
    /// it is in the log from begin() on, learns what the camera recognises,
    /// and gets its end. One still open when the log goes away ends there.
    void begin(EventEntry entry);
    /// Adds to the motion under way; true if there is one and any of `kinds`
    /// is new to it. Its message is brought up to date too.
    bool recognise(const QString &cameraId, const QStringList &kinds);
    void finish(const QString &type, const QString &cameraId);
    /// The event under way, or null.
    const EventEntry *open(const QString &type, const QString &cameraId) const;

    /// Newest first. `cameraId` empty means every camera.
    QList<EventEntry> read(const QString &cameraId = QString(),
                           int limit = 2000) const;

    /// Drops entries older than `days`. Returns how many were removed.
    int prune(int days);

    /// Forgets everything. An event under way is not over: it is written anew
    /// when there is more to say about it, at the latest when it ends.
    void clear();

private:
    static bool write(const EventEntry &entry);
    static QString key(const QString &type, const QString &cameraId);

    QHash<QString, EventEntry> m_open;

signals:
    void appended(const EventEntry &entry);
    void updated(const EventEntry &entry);
};

} // namespace leolink
