// Recorded footage of one camera, wherever it is kept.
#pragma once

#include <QDate>
#include <QDateTime>
#include <QList>
#include <QObject>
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

/// Finds footage, day by day, and says where a player gets it from.
///
/// All of it answers later, through the signals, since a camera has to be
/// asked. One question at a time: a new one takes the place of the last.
class FootageSource : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    /// Which days from `from` to `to` have any.
    virtual void findDays(const QDate &from, const QDate &to) = 0;
    /// What there is of one day, clips over midnight included.
    virtual void findClips(const QDate &day) = 0;
    /// Makes a clip ready to be played.
    virtual void open(const FootageClip &clip) = 0;

signals:
    void daysFound(const QList<QDate> &days);
    void clipsFound(const QDate &day, const QList<leolink::FootageClip> &clips);
    /// `address` is a file, or a URL that may hold a session's token.
    void opened(const leolink::FootageClip &clip, const QString &address);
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

    void findDays(const QDate &from, const QDate &to) override;
    void findClips(const QDate &day) override;
    void open(const FootageClip &clip) override;

    /// Everything there is, in order.
    QList<FootageClip> clips() const;

private:
    QString m_archiveDir;
    QString m_eventDir;
    QString m_eventPrefix;
};

/// What the camera has on its card.
class CardFootage : public FootageSource {
    Q_OBJECT

public:
    explicit CardFootage(const CameraConfig &camera, QObject *parent = nullptr);

    void findDays(const QDate &from, const QDate &to) override;
    void findClips(const QDate &day) override;
    void open(const FootageClip &clip) override;

    /// "main" or "sub". For the questions after this one.
    void setStream(const QString &stream) { m_stream = stream; }
    ReolinkClient *client() const { return m_client; }

private:
    void search();
    /// An answer to a question that has changed since is not passed on: asks
    /// the new one instead, and says so.
    bool searchAgain();
    /// Fetches a clip whole, from a camera that does not serve parts.
    void fetch(const FootageClip &clip);

    ReolinkClient *m_client;
    QString m_stream{QStringLiteral("main")};
    QDate m_day;                         ///< wanted
    QDate m_asked;                       ///< being asked about; the camera is asked one at a time
    QString m_askedStream;
    FootageClip m_wanted;                ///< to be opened, not yet
    QNetworkReply *m_reply{nullptr};     ///< fetching m_wanted
    QTemporaryFile *m_fetched{nullptr};  ///< the last clip fetched
};

} // namespace leolink
