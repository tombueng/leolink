#include "ClipSaver.h"

#include <cstdio>
#include <utility>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkReply>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTemporaryFile>

#include "HttpApiLink.h"
#include "Log.h"
#include "ProcessUtil.h"
#include "ReolinkClient.h"

namespace leolink {

QList<FootagePiece> piecesBetween(const QList<FootageClip> &clips, const QDateTime &from,
                                  const QDateTime &to)
{
    QList<FootagePiece> pieces;
    QDateTime begun;     // the last piece's recording
    QDateTime covered;   // and its end
    for (const FootageClip &clip : clips) {
        if (clip.end <= from || clip.start >= to || (covered.isValid() && clip.end <= covered))
            continue;
        if (covered.isValid() && clip.start < covered)
            pieces.last().to = begun.msecsTo(clip.start);
        pieces.append({clip.path, qMax(qint64(0), clip.start.msecsTo(from)), -1});
        begun = clip.start;
        covered = clip.end;
    }
    // Always said for the last: it may be one that is still being written.
    if (!pieces.isEmpty())
        pieces.last().to = begun.msecsTo(to);
    return pieces;
}

QProcess *joinPieces(const QList<FootagePiece> &pieces, const QString &target, QObject *parent,
                     const std::function<void(const QString &)> &done,
                     const std::function<void(qint64)> &progress)
{
    auto *process = new QProcess(parent);
    // ffmpeg reads the list after this has returned.
    auto *list = new QTemporaryFile(QDir::tempPath() + QStringLiteral("/leolink-concat-XXXXXX.txt"),
                                    process);
    bool written = list->open();
    for (const FootagePiece &piece : pieces) {
        QString quoted = piece.path;
        quoted.replace(QLatin1Char('\''), QLatin1String("'\\''"));
        QString entry = QStringLiteral("file '%1'\n").arg(quoted);
        if (piece.from > 0)
            entry += QStringLiteral("inpoint %1\n").arg(double(piece.from) / 1000.0, 0, 'f', 3);
        if (piece.to >= 0)
            entry += QStringLiteral("outpoint %1\n").arg(double(piece.to) / 1000.0, 0, 'f', 3);
        written = written && list->write(entry.toUtf8()) > 0;
    }
    if (!written || !list->flush() || ffmpegPath().isEmpty()) {
        delete process;
        return nullptr;
    }

    dieWithParent(process);
    QObject::connect(process, &QProcess::finished, parent,
                     [process, target, done](int code, QProcess::ExitStatus status) {
        const QString errors = QString::fromUtf8(process->readAllStandardError()).trimmed();
        process->deleteLater();
        // A recording that is gone by the time ffmpeg comes to it ends the
        // file early, and ffmpeg calls that a success.
        const bool cut = errors.contains(QLatin1String("Impossible to open"));
        const bool good = status == QProcess::NormalExit && code == 0 && !cut &&
                          QFileInfo(target).size() > 0;
        done(good ? QString()
                  : errors.isEmpty() ? QStringLiteral("ffmpeg: %1").arg(code)
                                     : errors.section(QLatin1Char('\n'), 0, 2));
    });
    QObject::connect(process, &QProcess::errorOccurred, parent,
                     [process, done](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;   // finished() comes too
        process->deleteLater();
        done(process->errorString());
    });
    if (progress) {
        QObject::connect(process, &QProcess::readyReadStandardOutput, parent, [process, progress] {
            static const QRegularExpression time(QStringLiteral("out_time_us=(\\d+)"));
            const QString said = QString::fromLatin1(process->readAllStandardOutput());
            qint64 ms = -1;
            for (auto it = time.globalMatch(said); it.hasNext();)
                ms = it.next().captured(1).toLongLong() / 1000;
            if (ms >= 0)
                progress(ms);
        });
    }
    QStringList args{QStringLiteral("-nostdin"), QStringLiteral("-loglevel"), QStringLiteral("error")};
    if (progress)
        args << QStringLiteral("-progress") << QStringLiteral("pipe:1");
    args << QStringLiteral("-f") << QStringLiteral("concat") << QStringLiteral("-safe")
         << QStringLiteral("0") << QStringLiteral("-i") << list->fileName()
         << QStringLiteral("-c") << QStringLiteral("copy");
    if (target.endsWith(QLatin1String(".mp4"), Qt::CaseInsensitive))
        args << QStringLiteral("-movflags") << QStringLiteral("+faststart")
             << QStringLiteral("-f") << QStringLiteral("mp4");
    else
        args << QStringLiteral("-f") << QStringLiteral("matroska");
    args << QStringLiteral("-n") << target;
    process->start(ffmpegPath(), args);
    return process;
}

ClipSaver::ClipSaver(QObject *parent) : QObject(parent) {}

ClipSaver::~ClipSaver()
{
    cancel();
}

bool ClipSaver::begin(const Card &card, const QString &target)
{
    if (isBusy())
        return false;
    // Where a link leads, rather than in the link's place.
    const QFileInfo info(target);
    m_target = info.isSymLink() ? info.symLinkTarget() : info.absoluteFilePath();
    m_dir = std::make_unique<QTemporaryDir>(QFileInfo(m_target).absolutePath() +
                                            QStringLiteral("/.leolink-XXXXXX"));
    if (!m_dir->isValid()) {
        finish(tr("Cannot write to %1.").arg(QFileInfo(m_target).absolutePath()));
        return false;
    }
    m_card = card;
    m_fetched = 0;
    m_done = 0;
    m_size = 0;
    m_formats.clear();
    return true;
}

void ClipSaver::download(const Card &card, const FootageClip &clip, const QString &target)
{
    if (!begin(card, target))
        return;
    m_whole = true;
    m_clips = {clip};
    m_size = clip.size;
    fetchNext();
}

void ClipSaver::save(const Card &card, const QList<FootageClip> &clips, const QDateTime &from,
                     const QDateTime &to, const QString &target)
{
    if (!begin(card, target))
        return;
    m_whole = false;
    m_from = from;
    m_to = to;
    m_clips.clear();
    for (const FootageClip &clip : clips) {
        if (clip.end > from && clip.start < to) {
            m_clips << clip;
            m_size += clip.size;
        }
    }
    if (m_clips.isEmpty())
        finish(tr("Nothing was recorded in that time."));
    else if (m_card)
        fetchNext();
    else
        compareFormats();
}

void ClipSaver::fetchNext()
{
    if (m_fetched == m_clips.size()) {
        if (m_whole)
            finish({});
        else
            compareFormats();
        return;
    }
    emit progress(m_done > 0 && m_size > 0 ? int(qMin(qint64(100), m_done * 100 / m_size)) : -1);
    // The client may outlive this job, and this saver: it is the window's too.
    const QPointer<ClipSaver> self(this);
    const QString place = m_dir->filePath(QString::number(m_fetched) + QStringLiteral(".mp4"));
    m_card->download(m_clips.at(m_fetched).recording,
                     [self, place](QNetworkReply *reply, int, const QString &error) {
        // Cancelled since: the folder is gone, and another job has another.
        if (!self || !self->m_dir || !place.startsWith(self->m_dir->path())) {
            if (reply) {
                reply->abort();
                reply->deleteLater();
            }
            return;
        }
        if (!reply) {
            self->finish(error);
            return;
        }
        auto *file = new QFile(place, reply);
        if (!file->open(QIODevice::WriteOnly)) {
            reply->abort();
            reply->deleteLater();
            self->finish(self->tr("Cannot write to %1.").arg(QFileInfo(place).absolutePath()));
            return;
        }
        self->m_reply = reply;
        connect(reply, &QNetworkReply::downloadProgress, self,
                [self = self.data()](qint64 received, qint64 total) {
                    const qint64 all = self->m_clips.size() == 1 && total > 0 ? total : self->m_size;
                    if (all > 0)
                        emit self->progress(int(qMin(qint64(100), (self->m_done + received) * 100 / all)));
                });
        HttpApiLink::save(reply, file, self, [self = self.data(), file](const QString &why) {
            self->m_reply = nullptr;
            file->close();
            if (!why.isEmpty()) {
                self->finish(why);
                return;
            }
            FootageClip &clip = self->m_clips[self->m_fetched++];
            clip.path = file->fileName();
            self->m_done += clip.size;
            self->fetchNext();
        });
    });
}

void ClipSaver::compareFormats(int from)
{
    // Told by ffmpeg about its inputs; that it was given nothing to do with
    // them is the error it ends with. Not all at once: it opens every one.
    constexpr int kAtOnce = 100;
    if (from == 0)
        emit progress(-1);
    const QList<FootagePiece> pieces = piecesBetween(m_clips, m_from, m_to);
    if (from >= pieces.size() || pieces.size() == 1) {
        join();
        return;
    }
    QStringList args{QStringLiteral("-nostdin"), QStringLiteral("-hide_banner")};
    for (const FootagePiece &piece : pieces.mid(from, kAtOnce))
        args << QStringLiteral("-i") << QStringLiteral("file:") + piece.path;
    auto *process = new QProcess(this);
    m_process = process;
    dieWithParent(process);
    connect(process, &QProcess::finished, this, [this, process, from] {
        const QString said = QString::fromUtf8(process->readAllStandardError());
        process->deleteLater();
        static const QRegularExpression video(
            QStringLiteral("Stream #\\d+:\\d+.*: Video: (\\w+).*?, (\\d+x\\d+)"));
        for (auto it = video.globalMatch(said); it.hasNext();) {
            const auto match = it.next();
            const QString format = match.captured(1) + QLatin1Char(' ') + match.captured(2);
            if (!m_formats.contains(format))
                m_formats << format;
        }
        if (m_formats.size() > 1)
            finish(tr("The recordings in it differ in format (%1) and cannot be joined.")
                       .arg(m_formats.join(QStringLiteral(", "))));
        else
            compareFormats(from + kAtOnce);
    });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        process->deleteLater();
        finish(tr("Saving a clip needs ffmpeg, which could not be started."));
    });
    process->start(ffmpegPath(), args);
}

void ClipSaver::join()
{
    const bool mp4 = m_target.endsWith(QLatin1String(".mp4"), Qt::CaseInsensitive);
    const QString place = m_dir->filePath(mp4 ? QStringLiteral("clip.mp4") : QStringLiteral("clip.mkv"));
    const QList<FootagePiece> pieces = piecesBetween(m_clips, m_from, m_to);
    const qint64 length = qMax(qint64(1), m_from.msecsTo(m_to));
    m_process = joinPieces(
        pieces, place, this,
        [this, place](const QString &error) {
            if (error.isEmpty()) {
                m_clips = {FootageClip()};
                m_clips.first().path = place;
            }
            finish(error);
        },
        [this, length](qint64 ms) { emit progress(int(qMin(qint64(100), ms * 100 / length))); });
    if (!m_process)
        finish(tr("Saving a clip needs ffmpeg, which could not be started."));
}

void ClipSaver::finish(const QString &error)
{
    QString why = error;
    // In one step, over an older one.
    if (why.isEmpty() && std::rename(QFile::encodeName(m_clips.first().path).constData(),
                                     QFile::encodeName(m_target).constData()) != 0)
        why = tr("Cannot write to %1.").arg(m_target);
    m_dir.reset();
    m_card.reset();
    m_clips.clear();
    if (!why.isEmpty())
        LEO_WARN(Record, QString(), QStringLiteral("Could not save %1: %2").arg(m_target, why));
    emit finished(m_target, why);
}

void ClipSaver::cancel()
{
    if (m_reply) {
        m_reply->disconnect(this);
        m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }
    if (m_process) {
        m_process->disconnect(this);
        delete m_process;   // killed, and waited for
    }
    m_card.reset();
    m_clips.clear();
    m_dir.reset();
}

} // namespace leolink
