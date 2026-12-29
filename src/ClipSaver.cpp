#include "ClipSaver.h"

#include <cstdio>
#include <utility>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkReply>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QUuid>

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
    for (qsizetype i = 0; i < clips.size(); ++i) {
        const FootageClip &clip = clips.at(i);
        if (clip.end <= from || clip.start >= to || (covered.isValid() && clip.end <= covered))
            continue;
        if (covered.isValid() && clip.start < covered) {
            pieces.last().to = begun.msecsTo(clip.start);
            if (pieces.last().to <= pieces.last().from)
                pieces.removeLast();   // all that was wanted of it is in this one
        }
        pieces.append({clip.path, qMax(qint64(0), clip.start.msecsTo(from)), -1, i});
        begun = clip.start;
        covered = clip.end;
    }
    // Always said for the last: it may be one that is still being written.
    if (!pieces.isEmpty())
        pieces.last().to = begun.msecsTo(to);
    return pieces;
}

QProcess *joinPieces(const QList<FootagePiece> &pieces, const QString &target, bool mp4, QObject *parent,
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
    if (mp4)
        args << QStringLiteral("-movflags") << QStringLiteral("+faststart")
             << QStringLiteral("-f") << QStringLiteral("mp4");
    else
        args << QStringLiteral("-f") << QStringLiteral("matroska");
    args << QStringLiteral("-n") << target;
    process->start(ffmpegPath(), args);
    return process;
}

QProcess *makeSeekable(const QString &path, QObject *parent,
                       const std::function<void(const QString &)> &done)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return nullptr;
    const QByteArray start = file.read(189);
    if (start.size() < 189 || start.at(0) != 0x47 || start.at(188) != 0x47)
        return nullptr;
    const QString whole = path + QStringLiteral(".mkv");
    QProcess *process = joinPieces({{path, 0, -1}}, whole, false, parent,
                                   [path, whole, done](const QString &error) {
        if (error.isEmpty() && std::rename(QFile::encodeName(whole).constData(),
                                           QFile::encodeName(path).constData()) != 0)
            done(QCoreApplication::translate("leolink::ClipSaver", "Cannot write to %1.").arg(path));
        else
            done(error);
    });
    // What is left of it when it is given up, or failed.
    if (process)
        QObject::connect(process, &QObject::destroyed, [whole] { QFile::remove(whole); });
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
    QFileInfo info(target);
    for (int i = 0; i < 10 && info.isSymLink(); ++i)
        info.setFile(info.symLinkTarget());
    m_target = info.absoluteFilePath();
    ++m_job;
    m_part = info.absolutePath() + QStringLiteral("/.leolink-") +
             QUuid::createUuid().toString(QUuid::Id128);
    QFile part(m_part);
    if (!part.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        finish(tr("Cannot write to %1.").arg(info.absolutePath()));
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
    m_clips = {clip};
    m_size = clip.size;
    fetchNext();
}

void ClipSaver::save(const Card &card, const QList<FootageClip> &clips, const QDateTime &from,
                     const QDateTime &to, const QString &target)
{
    if (!begin(card, target))
        return;
    if (ffmpegPath().isEmpty()) {
        finish(tr("Saving a clip needs ffmpeg, which could not be started."));
        return;
    }
    QList<FootageClip> all = clips;
    // The last may have grown since the list was made.
    if (!card && !all.isEmpty())
        all.last().end = qMax(all.last().end, QFileInfo(all.last().path).lastModified());
    m_pieces = piecesBetween(all, from, to);
    m_length = qMax(qint64(1), from.msecsTo(to));
    for (const FootagePiece &piece : std::as_const(m_pieces)) {
        m_clips << all.at(piece.clip);
        m_size += m_clips.last().size;
    }
    if (m_pieces.isEmpty()) {
        finish(tr("Nothing was recorded in that time."));
    } else if (!card) {
        compareFormats();
    } else {
        const QString cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
        QDir().mkpath(cache);
        // Left behind by a leolink that was killed: whole recordings. Not one
        // that another leolink may be filling now.
        const QFileInfoList left = QDir(cache).entryInfoList(
            {QStringLiteral("clip-*")}, QDir::Dirs | QDir::NoSymLinks | QDir::NoDotAndDotDot);
        for (const QFileInfo &old : left)
            if (old.lastModified() < QDateTime::currentDateTime().addDays(-1))
                QDir(old.filePath()).removeRecursively();
        m_dir = std::make_unique<QTemporaryDir>(cache + QStringLiteral("/clip-XXXXXX"));
        if (m_dir->isValid())
            fetchNext();
        else
            finish(tr("Cannot write to %1.").arg(cache));
    }
}

void ClipSaver::fetchNext()
{
    if (m_fetched == m_clips.size()) {
        if (m_pieces.isEmpty())
            finish({});
        else
            compareFormats();
        return;
    }
    emit progress(m_done > 0 && m_size > 0 ? int(qMin(qint64(100), m_done * 100 / m_size)) : -1);
    const QString place = m_pieces.isEmpty()
                              ? m_part
                              : m_dir->filePath(QString::number(m_fetched) + QStringLiteral(".mp4"));
    // The client may outlive this job, and this saver: it is the window's too.
    m_card->download(m_clips.at(m_fetched).recording,
                     [self = QPointer(this), this, job = m_job, place](
                         QNetworkReply *reply, int, const QString &error) {
        if (!self || job != m_job || !isBusy()) {
            if (reply) {
                reply->abort();
                reply->deleteLater();
            }
            return;
        }
        if (!reply) {
            finish(error);
            return;
        }
        auto *file = new QFile(place, reply);
        if (!file->open(QIODevice::WriteOnly)) {
            reply->abort();
            reply->deleteLater();
            finish(tr("Cannot write to %1.").arg(QFileInfo(place).absolutePath()));
            return;
        }
        m_reply = reply;
        connect(reply, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64 total) {
            const qint64 all = m_clips.size() == 1 && total > 0 ? total : m_size;
            if (all > 0)
                emit progress(int(qMin(qint64(100), (m_done + received) * 100 / all)));
        });
        HttpApiLink::save(reply, file, this, [this, file](const QString &why) {
            m_reply = nullptr;
            file->close();
            if (!why.isEmpty()) {
                finish(why);
                return;
            }
            m_done += m_clips.at(m_fetched).size;
            const auto next = [this](const QString &error) {
                if (error.isEmpty()) {
                    ++m_fetched;
                    fetchNext();
                } else {
                    finish(error);
                }
            };
            m_process = nullptr;
            if (!m_pieces.isEmpty()) {
                m_pieces[m_fetched].path = file->fileName();
                m_process = makeSeekable(file->fileName(), this, next);
            }
            if (!m_process)
                next({});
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
    if (from >= m_pieces.size() || m_pieces.size() == 1) {
        join();
        return;
    }
    QStringList args{QStringLiteral("-nostdin"), QStringLiteral("-hide_banner")};
    for (const FootagePiece &piece : m_pieces.mid(from, kAtOnce))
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
    QFile::remove(m_part);   // it is ffmpeg's to make
    m_process = joinPieces(
        m_pieces, m_part, m_target.endsWith(QLatin1String(".mp4"), Qt::CaseInsensitive), this,
        [this](const QString &error) { finish(error); },
        [this](qint64 ms) { emit progress(int(qMin(qint64(100), ms * 100 / m_length))); });
    if (!m_process)
        finish(tr("Cannot write to %1.").arg(QDir::tempPath()));
}

void ClipSaver::finish(const QString &error)
{
    QString why = error;
    // In one step, over an older one.
    if (why.isEmpty() && std::rename(QFile::encodeName(m_part).constData(),
                                     QFile::encodeName(m_target).constData()) != 0)
        why = tr("Cannot write to %1.").arg(m_target);
    cleanUp();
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
    cleanUp();
}

void ClipSaver::cleanUp()
{
    if (!m_part.isEmpty())
        QFile::remove(m_part);
    m_part.clear();
    m_card.reset();
    m_clips.clear();
    m_pieces.clear();
    m_dir.reset();
}

} // namespace leolink
