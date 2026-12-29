// Recorded footage of one camera, wherever it is kept.
#pragma once

#include <atomic>
#include <functional>
#include <memory>

#include <QDate>
#include <QDateTime>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QTimer>
#include <QString>

#include "ReolinkClient.h"

class QTemporaryFile;

namespace leolink {

/// One stretch of footage that plays from its start to its end.
struct FootageClip {
    QDateTime start;
    QDateTime end;
    QString path;          ///< the file, for one on this computer
    Recording recording;   ///< what the camera calls it, for one on its card
    qint64 size{0};

    bool isValid() const { return start.isValid(); }
    /// Whether it is the same one, though it may have grown since.
    bool sameAs(const FootageClip &other) const
    {
        return path == other.path && recording.name == other.recording.name;
    }
};

/// Where `when` is in a day's clips, which are in order: the one it falls in,
/// or the next one after it, or -1 when there is nothing more.
int clipAt(const QList<FootageClip> &clips, const QDateTime &when);

/// The recordings of a round-the-clock archive, or of what is kept for the
/// seconds before an event, in order. They do not overlap. `stop` ends the
/// search early.
QList<FootageClip> archivedIn(const QString &directory, const std::atomic_bool *stop = nullptr);

/// Finds footage, day by day, and says where a player gets it from.
///
/// All of it answers later, through the signals, since a camera has to be
/// asked. A question asked again takes the place of the one before, whose
/// answer then never comes.
class FootageSource : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    /// Which days from `from` to `to` have any.
    virtual void findDays(const QDate &from, const QDate &to) = 0;
    /// What there is of one day, clips over midnight included.
    virtual void findClips(const QDate &day) = 0;
    /// The first day after `day` that has any.
    virtual void findDayAfter(const QDate &day) = 0;
    /// Makes a clip ready to be played.
    virtual void open(const FootageClip &clip) = 0;
    /// Whatever open() was last asked for is not wanted any more.
    virtual void cancelOpen() = 0;

signals:
    void daysFound(const QList<QDate> &days);
    void clipsFound(const QDate &day, const QList<leolink::FootageClip> &clips);
    /// Not valid if there is none up to today.
    void dayAfterFound(const QDate &day);
    /// `address` is a file, or a URL that may hold a session's token.
    void opened(const leolink::FootageClip &clip, const QString &address);
    void openFailed(const QString &reason);
    /// One of the other questions failed.
    void failed(const QString &reason);
};

/// What leolink recorded on this computer: the round-the-clock archive, and
/// the recordings of single events where the archive has nothing.
class LocalFootage : public FootageSource {
    Q_OBJECT

public:
    /// `eventPrefix` is what the camera's event recordings start with, before
    /// the time.
    LocalFootage(QString archiveDir, QString eventDir, QString eventPrefix,
                 QObject *parent = nullptr);
    ~LocalFootage() override;

    void findDays(const QDate &from, const QDate &to) override;
    void findClips(const QDate &day) override;
    void findDayAfter(const QDate &day) override;
    void open(const FootageClip &clip) override;
    void cancelOpen() override { ++m_opening; }

    /// Everything there is, in order.
    static QList<FootageClip> scan(const QString &archiveDir, const QString &eventDir,
                                   const QString &eventPrefix,
                                   const std::atomic_bool *stop = nullptr);

private:
    using Scanned = std::function<void(const QList<FootageClip> &)>;
    /// Looks at the folders in a thread of its own: an archive can be tens of
    /// thousands of files, on a disk that has to spin up first. Questions
    /// asked meanwhile share the answer.
    void scanned(const Scanned &then);

    QList<Scanned> m_waiting;
    /// Tells the thread that nobody waits for it any more.
    std::shared_ptr<std::atomic_bool> m_stop{std::make_shared<std::atomic_bool>(false)};
    int m_opening{0};
    QDate m_day;     ///< the latest of each question
    QDate m_month;
    QDate m_after;
    QString m_archiveDir;
    QString m_eventDir;
    QString m_eventPrefix;
};

/// What the camera has on its card.
class CardFootage : public FootageSource {
    Q_OBJECT

public:
    explicit CardFootage(const CameraConfig &camera, QObject *parent = nullptr);
    ~CardFootage() override;

    void findDays(const QDate &from, const QDate &to) override;
    void findClips(const QDate &day) override;
    void findDayAfter(const QDate &day) override;
    void open(const FootageClip &clip) override;
    void cancelOpen() override;

    /// "main" or "sub". For the questions after this one.
    void setStream(const QString &stream) { m_stream = stream; }
    /// Shared with whoever still fetches something through it when this goes;
    /// so nothing it calls back may count on this being there.
    std::shared_ptr<ReolinkClient> client() const { return m_client; }

private:
    void search();
    /// Fetches a clip whole, from a camera that does not serve parts.
    void fetch(const FootageClip &clip);

    std::shared_ptr<ReolinkClient> m_client;
    QString m_stream{QStringLiteral("main")};
    QDate m_day;                         ///< wanted
    bool m_searching{false};             ///< one search at a time, however fast the days go by
    QDate m_month;                       ///< the latest findDays() and findDayAfter()
    QDate m_after;
    void askToOpen();

    int m_opening{0};                    ///< counts what open() was asked for
    FootageClip m_wanted;                ///< the last of these
    /// A request cannot be taken back, so while one is under way the next
    /// waits until the choice has settled: a key may be held down.
    QTimer m_settle;
    int m_asking{0};
    QPointer<QNetworkReply> m_reply;     ///< fetching the last of these
    QPointer<QProcess> m_indexing;       ///< ... and making it one to move about in
    QTemporaryFile *m_fetched{nullptr};  ///< the last clip fetched
};

} // namespace leolink
