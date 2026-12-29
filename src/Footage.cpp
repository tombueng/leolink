#include "Footage.h"

#include <algorithm>
#include <memory>
#include <utility>

#include <QDir>
#include <QFileInfo>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QCoreApplication>
#include <QTemporaryFile>
#include <QThread>
#include <QTimer>
#include <QUrl>

#include "ClipSaver.h"
#include "HttpApiLink.h"
#include "SegmentBuffer.h"

namespace leolink {

int clipAt(const QList<FootageClip> &clips, const QDateTime &when)
{
    for (int i = 0; i < clips.size(); ++i)
        if (clips.at(i).end > when)
            return i;
    return -1;
}

// ── on this computer ────────────────────────────────────────────────────────

LocalFootage::LocalFootage(QString archiveDir, QString eventDir, QString eventPrefix,
                           QObject *parent)
    : FootageSource(parent), m_archiveDir(std::move(archiveDir)),
      m_eventDir(std::move(eventDir)), m_eventPrefix(std::move(eventPrefix))
{
}

namespace {

/// A recording here, from `start` on. Written to until its end, so that is
/// when it was last written. Empty if there is nothing in it.
FootageClip localClip(const QString &path, const QDateTime &start)
{
    const QFileInfo info(path);
    FootageClip clip;
    if (info.size() > 0 && info.lastModified() > start) {
        clip.start = start;
        clip.end = info.lastModified();
        clip.path = path;
        clip.size = info.size();
    }
    return clip;
}

} // namespace

QList<FootageClip> archivedIn(const QString &directory, const std::atomic_bool *stop)
{
    QList<FootageClip> archive;
    const auto segments = SegmentBuffer::segmentsIn(directory);
    for (const auto &segment : segments) {
        if (stop && *stop)
            break;
        const FootageClip clip = localClip(segment.path, segment.start.toLocalTime());   // named in UTC
        if (clip.isValid())
            archive.append(clip);
    }
    // One that was copied or touched since would reach over those after it.
    for (qsizetype i = 0; i + 1 < archive.size(); ++i)
        archive[i].end = qMin(archive.at(i).end, archive.at(i + 1).start);
    return archive;
}

QList<FootageClip> LocalFootage::scan(const QString &archiveDir, const QString &eventDir,
                                      const QString &eventPrefix, const std::atomic_bool *stop)
{
    const QList<FootageClip> archive = archivedIn(archiveDir, stop);
    QList<FootageClip> all = archive;
    static const QRegularExpression stamp(QStringLiteral("^(\\d{8}-\\d{6})(-\\d+)?$"));
    const QStringList files = QDir(eventDir).entryList({eventPrefix + QStringLiteral("*.mkv")},
                                                       QDir::Files, QDir::Name);
    for (const QString &file : files) {
        const auto match = stamp.match(file.chopped(4).mid(eventPrefix.size()));
        const QDateTime start = QDateTime::fromString(match.captured(1), kRecordingStamp);
        if (!start.isValid() || (stop && *stop))
            continue;
        // The archive's do not overlap, so their ends are in order too.
        const auto in = std::upper_bound(
            archive.cbegin(), archive.cend(), start,
            [](const QDateTime &when, const FootageClip &clip) { return when < clip.end; });
        if (in == archive.cend() || in->start > start)
            if (const FootageClip clip = localClip(QDir(eventDir).filePath(file), start); clip.isValid())
                all.append(clip);
    }
    std::stable_sort(all.begin(), all.end(), [](const FootageClip &a, const FootageClip &b) {
        return a.start < b.start;
    });
    return all;
}

LocalFootage::~LocalFootage()
{
    *m_stop = true;
}

void LocalFootage::scanned(const Scanned &then)
{
    m_waiting.append(then);
    if (m_waiting.size() > 1)
        return;
    const auto found = std::make_shared<QList<FootageClip>>();
    QThread *thread = QThread::create(
        [found, stop = m_stop, archive = m_archiveDir, events = m_eventDir, prefix = m_eventPrefix] {
            *found = scan(archive, events, prefix, stop.get());
        });
    // It must not outlast the application's own data.
    connect(qApp, &QCoreApplication::aboutToQuit, thread, [thread, stop = m_stop] {
        *stop = true;
        thread->wait();
    });
    connect(thread, &QThread::finished, this, [this, found] {
        const QList<Scanned> waiting = std::exchange(m_waiting, {});
        for (const Scanned &answer : waiting)
            answer(*found);
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

void LocalFootage::findDays(const QDate &from, const QDate &to)
{
    m_month = from;
    scanned([this, from, to](const QList<FootageClip> &clips) {
        if (from != m_month)
            return;
        QList<QDate> days;
        for (const FootageClip &clip : clips)
            for (QDate day = qMax(from, clip.start.date()); day <= qMin(to, clip.end.addMSecs(-1).date());
                 day = day.addDays(1))
                if (days.isEmpty() || days.last() < day)
                    days.append(day);
        emit daysFound(days);
    });
}

void LocalFootage::findClips(const QDate &day)
{
    m_day = day;
    scanned([this, day](const QList<FootageClip> &clips) {
        if (day != m_day)
            return;
        const QDateTime from = day.startOfDay();
        const QDateTime to = day.addDays(1).startOfDay();
        QList<FootageClip> found;
        for (const FootageClip &clip : clips)
            if (clip.end > from && clip.start < to)
                found.append(clip);
        emit clipsFound(day, found);
    });
}

void LocalFootage::findDayAfter(const QDate &day)
{
    m_after = day;
    scanned([this, day](const QList<FootageClip> &clips) {
        if (day != m_after)
            return;
        const int next = clipAt(clips, day.addDays(1).startOfDay());
        emit dayAfterFound(next < 0 ? QDate()
                                    : qMax(day.addDays(1), clips.at(next).start.date()));
    });
}

void LocalFootage::open(const FootageClip &clip)
{
    QTimer::singleShot(0, this, [this, clip, mine = ++m_opening] {
        if (mine != m_opening)
            return;
        if (QFileInfo::exists(clip.path))
            emit opened(clip, clip.path);
        else
            emit openFailed(tr("This recording is no longer there."));   // pruned meanwhile
    });
}

// ── on the camera's card ────────────────────────────────────────────────────

CardFootage::CardFootage(const CameraConfig &camera, QObject *parent)
    : FootageSource(parent),
      m_client(new ReolinkClient, [](ReolinkClient *client) { client->deleteLater(); })
{
    m_client->setCamera(camera);
    m_settle.setSingleShot(true);
    connect(&m_settle, &QTimer::timeout, this, &CardFootage::askToOpen);
}

CardFootage::~CardFootage()
{
    cancelOpen();
}

void CardFootage::findDays(const QDate &from, const QDate &to)
{
    m_month = from;
    m_client->findRecordingDays(from, to, m_stream,
                                [self = QPointer(this), this, from, stream = m_stream](
                                    const QList<QDate> &days, const QString &error) {
        if (!self || from != m_month || stream != m_stream)
            return;
        if (error.isEmpty())
            emit daysFound(days);
        else
            emit failed(error);
    });
}

void CardFootage::findDayAfter(const QDate &day)
{
    m_after = day;
    m_client->findRecordingDays(day.addDays(1), QDate::currentDate(), m_stream,
                                [self = QPointer(this), this, day, stream = m_stream](
                                    const QList<QDate> &days, const QString &error) {
        if (!self || day != m_after || stream != m_stream)
            return;
        if (!error.isEmpty())
            emit failed(error);
        else
            emit dayAfterFound(days.isEmpty() ? QDate() : days.first());
    });
}

void CardFootage::findClips(const QDate &day)
{
    m_day = day;
    if (!m_searching)
        search();
}

void CardFootage::search()
{
    m_searching = true;
    m_client->searchRecordings(
        QDateTime(m_day, QTime(0, 0, 0)), QDateTime(m_day, QTime(23, 59, 59)), m_stream,
        [self = QPointer(this), this, day = m_day, stream = m_stream](
            const QList<Recording> &recordings, const QString &error) {
        if (!self)
            return;
        m_searching = false;
        if (day != m_day || stream != m_stream) {
            search();   // another day was asked about since
            return;
        }
        if (!error.isEmpty()) {
            emit failed(error);
            return;
        }
        QList<FootageClip> clips;
        for (const Recording &recording : recordings) {
            FootageClip clip;
            clip.start = recording.start;
            clip.end = recording.end;
            if (!clip.start.isValid() || !clip.end.isValid())
                continue;   // a time that is none
            // The camera says what its clock showed. One recorded while that
            // was set back an hour seems to end before it began.
            if (clip.end <= clip.start)
                clip.end = clip.end.addSecs(3600);
            if (clip.end <= clip.start)
                clip.end = clip.start.addSecs(1);
            clip.recording = recording;
            clip.size = recording.size;
            clips.append(clip);
        }
        std::stable_sort(clips.begin(), clips.end(),
                         [](const FootageClip &a, const FootageClip &b) { return a.start < b.start; });
        emit clipsFound(day, clips);
    });
}

void CardFootage::cancelOpen()
{
    ++m_opening;
    m_settle.stop();
    if (m_indexing) {
        m_indexing->disconnect(this);   // its end is no news any more
        delete m_indexing;              // and its file
    }
    if (m_reply) {
        m_reply->disconnect(this);
        m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }
}

void CardFootage::open(const FootageClip &clip)
{
    // One that is being fetched holds a connection until it has noticed.
    const bool busy = m_asking > 0 || m_reply || m_settle.isActive();
    cancelOpen();
    m_wanted = clip;
    if (busy)
        m_settle.start(250);
    else
        askToOpen();
}

void CardFootage::askToOpen()
{
    ++m_asking;
    const FootageClip clip = m_wanted;
    m_client->findPlaybackUrl(clip.recording, [self = QPointer(this), this, clip, mine = m_opening](
                                                const QUrl &url, const QString &error) {
        if (!self)
            return;
        --m_asking;
        if (mine != m_opening)
            return;   // another one was asked for since
        if (!error.isEmpty())
            emit openFailed(error);
        else if (url.isEmpty())
            fetch(clip);
        else
            emit opened(clip, QString::fromUtf8(url.toEncoded()));
    });
}

void CardFootage::fetch(const FootageClip &clip)
{
    // Such a camera sends a recording from its start to its end and no other
    // way, so there would be no going to a moment in it. They are minutes long.
    ++m_asking;
    m_client->download(clip.recording,
                       [self = QPointer(this), this, clip, mine = m_opening](
                           QNetworkReply *reply, int, const QString &error) {
        if (self)
            --m_asking;
        if (!self || mine != m_opening) {
            if (reply) {
                reply->abort();
                reply->deleteLater();
            }
            return;
        }
        if (!reply) {
            emit openFailed(error);
            return;
        }
        auto *file = new QTemporaryFile(QDir::tempPath() + QStringLiteral("/leolink-play-XXXXXX.mp4"),
                                        reply);
        if (!file->open()) {
            reply->abort();
            reply->deleteLater();
            emit openFailed(tr("Cannot write to %1.").arg(QDir::tempPath()));
            return;
        }
        m_reply = reply;
        HttpApiLink::save(reply, file, this, [this, file, clip](const QString &error) {
            m_reply = nullptr;
            if (!error.isEmpty()) {
                emit openFailed(error);
                return;
            }
            const auto show = [this, file, clip](const QString &) {
                // The one before is still open in the player, which keeps it.
                delete std::exchange(m_fetched, file);
                file->setParent(this);
                emit opened(clip, file->fileName());
            };
            file->close();
            m_indexing = makeSeekable(file->fileName(), this, show);
            if (m_indexing)
                file->setParent(m_indexing);   // gone with it, if it is given up
            else
                show({});
        });
    });
}

} // namespace leolink
