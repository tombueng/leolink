#include "SegmentBuffer.h"

#include <algorithm>
#include <csignal>

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QTimeZone>
#include <QProcessEnvironment>
#include <QTimer>

#include "Config.h"
#include "BaichuanStream.h"
#include "ClipSaver.h"
#include "Log.h"
#include "ProcessUtil.h"

namespace leolink {

namespace {

/// Bounds the disk an event that never ends can use.
constexpr qint64 kMaxHoldSeconds = 3600;
QString kPattern() { return QStringLiteral("seg-*.mkv"); }

} // namespace

SegmentBuffer::SegmentBuffer(QObject *parent) : QObject(parent)
{
    m_prune = new QTimer(this);
    m_prune->setInterval(30000);
    connect(m_prune, &QTimer::timeout, this, &SegmentBuffer::prune);

    m_restart = new QTimer(this);
    m_restart->setSingleShot(true);
    m_restart->setInterval(10000);
    connect(m_restart, &QTimer::timeout, this, [this] {
        if (m_camera)
            startProcess();
    });
}

SegmentBuffer::~SegmentBuffer()
{
    stop();
    delete m_camera;
}

bool SegmentBuffer::available()
{
    return !ffmpegPath().isEmpty();
}

bool SegmentBuffer::isRunning() const
{
    return m_process && m_process->state() != QProcess::NotRunning;
}

bool SegmentBuffer::start(const CameraConfig &camera, const Settings &settings)
{
    // Nothing to do if this is the same camera on the same terms. Settings
    // are re-applied on every change to the configuration, and tearing the
    // buffer down for an unrelated edit would punch a hole in the archive.
    if (isRunning() && m_camera && m_camera->id == camera.id &&
        m_camera->sameStream(camera) &&
        m_settings.directory == settings.directory &&
        m_settings.segmentSeconds == settings.segmentSeconds) {
        m_settings.retentionSeconds = settings.retentionSeconds;
        prune();
        return true;
    }

    stop();
    if (ffmpegPath().isEmpty()) {
        emit failed(tr("ffmpeg is not installed, so continuous recording is "
                       "unavailable."));
        return false;
    }
    if (!camera.hasStream()) {
        emit failed(tr("No stream address for %1.").arg(camera.label()));
        return false;
    }
    if (!QDir().mkpath(settings.directory)) {
        emit failed(tr("Cannot write to %1.").arg(settings.directory));
        return false;
    }

    delete m_camera;
    m_camera = new CameraConfig(camera);
    m_settings = settings;
    m_label = camera.label();

    startProcess();
    m_prune->start();
    prune();
    return isRunning();
}

void SegmentBuffer::startProcess()
{
    if (isRunning() || !m_camera)
        return;

    m_stopping = false;
    m_process = new QProcess(this);
    dieWithParent(m_process);

    // ffmpeg fills the stamp in itself, once per segment, from its own clock:
    // told it is in UTC, it names them in UTC.
    const QString target =
        m_settings.directory + QStringLiteral("/seg-%Y%m%d-%H%M%SZ.mkv");
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("TZ"), QStringLiteral("UTC"));
    m_process->setProcessEnvironment(environment);

    // Asked for again on every start: a Baichuan stream that ended, because
    // the camera went away, is replaced by a new one on another port.
    const QString url = BaichuanStream::openUrl(*m_camera);
    QStringList args{
        QStringLiteral("-nostdin"),
        QStringLiteral("-loglevel"), QStringLiteral("error"),
    };
    const FfmpegInput input = ffmpegInput(url, m_process);
    args += input.args;
    args += QStringList{
        QStringLiteral("-c"), QStringLiteral("copy"),
        QStringLiteral("-f"), QStringLiteral("segment"),
        QStringLiteral("-segment_time"),
        QString::number(m_settings.segmentSeconds),
        QStringLiteral("-segment_format"), QStringLiteral("matroska"),
        // An event is cut out of a segment that is still being written, and
        // what ffmpeg holds back until then is missing at its end: up to five
        // seconds, as it comes.
        QStringLiteral("-segment_format_options"),
        QStringLiteral("cluster_time_limit=1000:flush_packets=1"),
        // Segments are cut on key frames — ffmpeg's default when copying, and
        // what makes this work at all: a segment opening mid-GOP could not be
        // decoded from its start, which is precisely what a pre-recording is
        // made of. So segment_time is a target, not a promise, and the real
        // lengths follow the camera's key frame interval.
        //
        // Each segment starts at zero, which is what the concat demuxer wants
        // when the pieces are joined back together.
        QStringLiteral("-reset_timestamps"), QStringLiteral("1"),
        QStringLiteral("-strftime"), QStringLiteral("1"),
        target,
    };

    connect(m_process, &QProcess::readyReadStandardError, this, [this] {
        if (!m_process)
            return;
        const QString text =
            QString::fromUtf8(m_process->readAllStandardError()).trimmed();
        if (!text.isEmpty())
            LEO_WARN(Record, m_label,
                     QStringLiteral("buffer ffmpeg: %1").arg(text));
    });
    connect(m_process,
            QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this](int code, QProcess::ExitStatus) {
                if (m_process) {
                    m_process->deleteLater();
                    m_process = nullptr;
                }
                if (m_stopping)
                    return;
                // The camera went away, or the stream broke. Say so once and
                // try again on the timer; the archive has a hole either way,
                // and giving up entirely would make it a permanent one.
                LEO_WARN(Record, m_label,
                         QStringLiteral("Continuous recording stopped "
                                        "(ffmpeg exit %1) — trying again")
                             .arg(code));
                m_restart->start();
            });

    LEO_INFO(Record, m_label,
             QStringLiteral("Buffering %1 s segments into %2, keeping %3 s")
                 .arg(m_settings.segmentSeconds)
                 .arg(m_settings.directory)
                 .arg(m_settings.retentionSeconds));
    m_process->start(ffmpegPath(), args);
    if (!m_process->waitForStarted(5000)) {
        LEO_ERROR(Record, m_label,
                  QStringLiteral("buffer ffmpeg did not start"));
        m_process->deleteLater();
        m_process = nullptr;
        m_restart->start();
        return;
    }
    feed(m_process, input);
}

void SegmentBuffer::stop()
{
    m_prune->stop();
    m_restart->stop();
    if (!isRunning())
        return;

    m_stopping = true;
    // SIGINT so the segment being written gets its trailer and stays
    // playable — it is very likely the one an event is about to ask for.
    ::kill(static_cast<pid_t>(m_process->processId()), SIGINT);
    if (!m_process->waitForFinished(8000)) {
        m_process->kill();
        m_process->waitForFinished(2000);
    }
}

QList<SegmentBuffer::Segment> SegmentBuffer::segmentsIn(const QString &directory)
{
    QList<Segment> out;
    if (directory.isEmpty())
        return out;
    QDir dir(directory);
    const QFileInfoList files =
        dir.entryInfoList({kPattern()}, QDir::Files, QDir::Name);
    out.reserve(files.size());
    for (const QFileInfo &info : files) {
        // seg-20260801-214206Z.mkv, or seg-20260801-214206.mkv from before.
        QString stamp = info.completeBaseName().mid(4);
        const bool utc = stamp.endsWith(QLatin1Char('Z'));
        if (utc)
            stamp.chop(1);
        // A UTC name is read as UTC from the start. Read as local time first,
        // a stamp inside the hour the local clock skips in spring is a time
        // that does not exist there: rejected, or moved an hour.
        const QDateTime start =
            utc ? QDateTime(QDate::fromString(stamp.left(8), QStringLiteral("yyyyMMdd")),
                            QTime::fromString(stamp.mid(9), QStringLiteral("HHmmss")),
                            QTimeZone::utc())
                : QDateTime::fromString(stamp, kRecordingStamp);
        if (start.isValid())
            out.append({info.absoluteFilePath(), start});
    }
    // By the moment each began, not by name: the two kinds of name do not
    // sort together.
    std::stable_sort(out.begin(), out.end(),
                     [](const Segment &a, const Segment &b) { return a.start < b.start; });
    return out;
}

void SegmentBuffer::prune()
{
    if (m_settings.retentionSeconds <= 0 || m_settings.directory.isEmpty())
        return;

    const QDateTime now = QDateTime::currentDateTime();
    QDateTime cutoff = now.addSecs(-m_settings.retentionSeconds);
    for (const QDateTime &hold : std::as_const(m_holds))
        cutoff = qMin(cutoff, qMax(hold, now.addSecs(-kMaxHoldSeconds)));
    const QList<Segment> all = segments();
    int removed = 0;
    for (int i = 0; i < all.size(); ++i) {
        // Never the newest: ffmpeg is writing it, and its name says it began
        // long before it will end.
        if (i + 1 >= all.size())
            break;
        // Nor any file still being written, whatever its name says. A name
        // is only a claim about when a segment began; that the file changed
        // a moment ago is a fact about it.
        if (QFileInfo(all.at(i).path).lastModified().secsTo(now)
            < m_settings.segmentSeconds + 60)
            continue;
        // A segment is only past once the one after it has also expired,
        // otherwise the moment the cutoff falls inside a segment its whole
        // span disappears.
        if (all.at(i + 1).start >= cutoff)
            break;
        if (QFile::remove(all.at(i).path))
            ++removed;
    }
    if (removed > 0)
        LEO_DEBUG(Record, m_label,
                  QStringLiteral("Dropped %1 expired segment(s)").arg(removed));
}

void SegmentBuffer::holdFrom(const QDateTime &from)
{
    m_holds.append(from);
}

void SegmentBuffer::extract(const QDateTime &from, const QDateTime &to,
                            const QString &outPath)
{
    QList<FootageClip> clips = archivedIn(m_settings.directory);
    if (!clips.isEmpty())
        clips.last().end = QDateTime::currentDateTime();   // it is being written
    const QList<FootagePiece> pieces = piecesBetween(clips, from, qMax(to, from.addSecs(1)));
    if (pieces.isEmpty()) {
        m_holds.removeOne(from);
        emit failed(clips.isEmpty() ? tr("Nothing had been buffered yet.")
                                  : tr("That moment is no longer in the buffer."));
        return;
    }

    const auto done = [this, from, outPath](const QString &error) {
        m_holds.removeOne(from);
        // Of an event, part is better than nothing.
        const qint64 size = QFileInfo(outPath).size();
        if (size == 0) {
            LEO_ERROR(Record, m_label,
                      QStringLiteral("Could not cut %1 out of the buffer: %2").arg(outPath, error));
            emit failed(tr("The recording could not be cut out of the buffer."));
            return;
        }
        if (!error.isEmpty())
            LEO_WARN(Record, m_label,
                     QStringLiteral("%1 is not complete: %2").arg(outPath, error));
        LEO_INFO(Record, m_label,
                 QStringLiteral("Wrote %1 (%2 KiB) from the buffer").arg(outPath).arg(size / 1024));
        emit extracted(outPath);
    };
    if (!joinPieces(pieces, outPath, false, this, done))
        done(tr("Cannot write to %1.").arg(QDir::tempPath()));
}

} // namespace leolink
