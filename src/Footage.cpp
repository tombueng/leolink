#include "Footage.h"

#include <algorithm>
#include <utility>

#include <QDir>
#include <QFileInfo>
#include <QNetworkReply>
#include <QPointer>
#include <QRegularExpression>
#include <QSet>
#include <QTemporaryFile>
#include <QTimer>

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

QList<FootageClip> LocalFootage::clips() const
{
    QList<FootageClip> archive;
    const auto add = [](QList<FootageClip> &to, const QString &path, const QDateTime &start) {
        // Written to until its end, so that is when it was last written.
        const QFileInfo info(path);
        FootageClip clip;
        clip.start = start;
        clip.end = info.lastModified();
        clip.path = path;
        clip.size = info.size();
        if (clip.size > 0 && clip.end > clip.start)
            to.append(clip);
    };

    const auto segments = SegmentBuffer::segmentsIn(m_archiveDir);
    for (const auto &segment : segments)
        add(archive, segment.path, segment.start);
    // One that was copied or touched since would reach over those after it.
    for (int i = 0; i + 1 < archive.size(); ++i)
        archive[i].end = qMin(archive.at(i).end, archive.at(i + 1).start);

    QList<FootageClip> all = archive;
    static const QRegularExpression stamp(QStringLiteral("^(\\d{8}-\\d{6})(-\\d+)?$"));
    const QFileInfoList files =
        QDir(m_eventDir).entryInfoList({QStringLiteral("*.mkv")}, QDir::Files, QDir::Name);
    for (const QFileInfo &file : files) {
        const QString name = file.completeBaseName();
        if (!name.startsWith(m_eventPrefix))
            continue;
        const auto match = stamp.match(name.mid(m_eventPrefix.size()));
        const QDateTime start = QDateTime::fromString(match.captured(1), kRecordingStamp);
        if (!start.isValid())
            continue;
        const int in = clipAt(archive, start);
        if (in < 0 || archive.at(in).start > start)
            add(all, file.absoluteFilePath(), start);
    }
    std::stable_sort(all.begin(), all.end(), [](const FootageClip &a, const FootageClip &b) {
        return a.start < b.start;
    });
    return all;
}

void LocalFootage::findDays(const QDate &from, const QDate &to)
{
    QSet<QDate> days;
    for (const FootageClip &clip : clips())
        for (QDate day = qMax(from, clip.start.date()); day <= qMin(to, clip.end.date());
             day = day.addDays(1))
            days.insert(day);
    QList<QDate> sorted(days.begin(), days.end());
    std::sort(sorted.begin(), sorted.end());
    QTimer::singleShot(0, this, [this, sorted] { emit daysFound(sorted); });
}

void LocalFootage::findClips(const QDate &day)
{
    QList<FootageClip> found;
    for (const FootageClip &clip : clips())
        if (clip.end > day.startOfDay() && clip.start < day.addDays(1).startOfDay())
            found.append(clip);
    QTimer::singleShot(0, this, [this, day, found] { emit clipsFound(day, found); });
}

void LocalFootage::open(const FootageClip &clip)
{
    QTimer::singleShot(0, this, [this, clip] {
        if (QFileInfo::exists(clip.path))
            emit opened(clip, clip.path);
        else
            emit failed(tr("This recording is no longer there."));   // pruned meanwhile
    });
}

// ── on the camera's card ────────────────────────────────────────────────────

CardFootage::CardFootage(const CameraConfig &camera, QObject *parent)
    : FootageSource(parent), m_client(new ReolinkClient(this))
{
    m_client->setCamera(camera);
    connect(m_client, &ReolinkClient::recordingDaysReady, this, &FootageSource::daysFound);
    connect(m_client, &ReolinkClient::recordingsReady, this,
            [this](const QList<Recording> &recordings) {
        if (searchAgain())
            return;
        QList<FootageClip> clips;
        for (const Recording &recording : recordings) {
            if (recording.end <= recording.start)
                continue;   // or it could never be reached on a timeline
            FootageClip clip;
            clip.start = recording.start;
            clip.end = recording.end;
            clip.recording = recording;
            clip.size = recording.size;
            clips.append(clip);
        }
        std::stable_sort(clips.begin(), clips.end(),
                         [](const FootageClip &a, const FootageClip &b) { return a.start < b.start; });
        emit clipsFound(m_day, clips);
    });
    connect(m_client, &ReolinkClient::playbackUrlReady, this,
            [this](const Recording &recording, const QUrl &url) {
        if (recording.name != m_wanted.recording.name)
            return;   // another one was asked for since
        if (url.isEmpty())
            fetch(m_wanted);
        else
            emit opened(m_wanted, QString::fromUtf8(url.toEncoded()));
    });
    connect(m_client, &ReolinkClient::failed, this, [this](const QString &reason) {
        if (!searchAgain())
            emit failed(reason);
    });
}

void CardFootage::findDays(const QDate &from, const QDate &to)
{
    m_client->findRecordingDays(from, to, m_stream);
}

void CardFootage::findClips(const QDate &day)
{
    m_day = day;
    if (!m_asked.isValid())
        search();
}

void CardFootage::search()
{
    m_asked = m_day;
    m_askedStream = m_stream;
    m_client->searchRecordings(QDateTime(m_day, QTime(0, 0, 0)),
                               QDateTime(m_day, QTime(23, 59, 59)), m_stream);
}

bool CardFootage::searchAgain()
{
    const bool stale = m_asked.isValid() && (m_asked != m_day || m_askedStream != m_stream);
    m_asked = {};
    if (stale)
        search();
    return stale;
}

void CardFootage::open(const FootageClip &clip)
{
    if (QNetworkReply *reply = std::exchange(m_reply, nullptr)) {
        QObject::disconnect(reply, nullptr, this, nullptr);
        reply->abort();
        reply->deleteLater();
    }
    m_wanted = clip;
    m_client->findPlaybackUrl(clip.recording);
}

void CardFootage::fetch(const FootageClip &clip)
{
    // Such a camera sends a recording from its start to its end and no other
    // way, so there would be no going to a moment in it. They are minutes long.
    m_client->download(clip.recording,
                       [this, clip](QNetworkReply *reply, int, const QString &error) {
        if (!clip.sameAs(m_wanted)) {
            if (reply) {
                reply->abort();
                reply->deleteLater();
            }
            return;
        }
        if (!reply) {
            emit failed(error);
            return;
        }
        auto *file = new QTemporaryFile(QDir::tempPath() + QStringLiteral("/leolink-play-XXXXXX.mp4"),
                                        reply);
        if (!file->open()) {
            reply->abort();
            reply->deleteLater();
            emit failed(tr("Cannot write to %1.").arg(QDir::tempPath()));
            return;
        }
        m_reply = reply;
        HttpApiLink::save(reply, file, this, [this, file, clip](const QString &error) {
            m_reply = nullptr;
            if (!error.isEmpty()) {
                emit failed(error);
                return;
            }
            // The one before is still open in the player, which keeps it.
            delete std::exchange(m_fetched, file);
            file->setParent(this);
            emit opened(clip, file->fileName());
        });
    });
}

} // namespace leolink
