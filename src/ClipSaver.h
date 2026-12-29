// Saving a stretch of footage as one file.
#pragma once

#include <functional>
#include <memory>

#include <QDateTime>
#include <QList>
#include <QObject>
#include <QPointer>

#include "Footage.h"

class QNetworkReply;
class QProcess;
class QTemporaryDir;

namespace leolink {

class ReolinkClient;

/// A recording, or a stretch of it, in milliseconds from its beginning.
struct FootagePiece {
    QString path;
    qint64 from{0};
    qint64 to{-1};   ///< -1: to its end
    qsizetype clip{0};   ///< which of the clips it is of
};

/// What of `clips`, which are in order, makes up the time between two moments,
/// each moment once: where one begins before the one before it has ended, that
/// one is left there. Gaps are gaps, and not in it.
QList<FootagePiece> piecesBetween(const QList<FootageClip> &clips, const QDateTime &from,
                                  const QDateTime &to);

/// A recording fetched over Baichuan is an MPEG transport stream, which has no
/// index: whoever starts part-way into it has no picture until the next key
/// frame, or none at all. Repacks such a file as Matroska, under the same name.
/// Null if there is nothing to do or no ffmpeg to do it with; otherwise as
/// joinPieces(), and after an error the file is as it was.
QProcess *makeSeekable(const QString &path, QObject *parent,
                       const std::function<void(const QString &)> &done);

/// Joins pieces into `target`, as an mp4 or as Matroska, without re-encoding, with an ffmpeg that is
/// `parent`'s: it begins at the key frame before the first piece's beginning.
/// `done` is called once, later, with nothing or with what went wrong; what
/// there is of the file by then is left. `progress` gets the milliseconds
/// written. Deleting the process, which is null if there is no ffmpeg or no
/// room for its list, ends it without a word.
QProcess *joinPieces(const QList<FootagePiece> &pieces, const QString &target, bool mp4, QObject *parent,
                     const std::function<void(const QString &error)> &done,
                     const std::function<void(qint64 ms)> &progress = {});

/// Saves recordings, whole or in part, one job at a time.
///
/// It is written beside the chosen name and takes that name only once it is
/// complete: an older file of that name survives a failure, and half a
/// recording never looks like a whole one.
class ClipSaver : public QObject {
    Q_OBJECT

public:
    using Card = std::shared_ptr<ReolinkClient>;

    explicit ClipSaver(QObject *parent = nullptr);
    ~ClipSaver() override;

    /// One recording from a camera's card, as the camera wrote it.
    void download(const Card &card, const FootageClip &clip, const QString &target);

    /// What lies between two moments. From a card the recordings are fetched
    /// first; `card` is null for those on this computer. An ".mp4" is written
    /// as one, and any other name as Matroska, which takes every kind of sound.
    void save(const Card &card, const QList<FootageClip> &clips, const QDateTime &from,
              const QDateTime &to, const QString &target);

    bool isBusy() const { return !m_part.isEmpty(); }
    /// Ends the job, leaves nothing behind, and does not say finished().
    void cancel();

signals:
    /// -1 while it cannot be told.
    void progress(int percent);
    void finished(const QString &target, const QString &error);

private:
    bool begin(const Card &card, const QString &target);
    void fetchNext();
    /// Joined, recordings of different formats make a file that plays as far
    /// as the first of them: looked at before.
    void compareFormats(int from = 0);
    void join();
    void finish(const QString &error);
    void cleanUp();

    Card m_card;
    QString m_target;
    QString m_part;                         ///< being written; there for as long as a job lasts
    int m_job{0};                           ///< which one; a late answer may be to another
    std::unique_ptr<QTemporaryDir> m_dir;   ///< for what is fetched to be cut
    QList<FootageClip> m_clips;             ///< to be fetched
    QList<FootagePiece> m_pieces;           ///< of these; none if the one is wanted whole
    qint64 m_length{0};
    qsizetype m_fetched{0};                 ///< how many of them are here
    qint64 m_done{0};
    qint64 m_size{0};
    QStringList m_formats;
    QPointer<QNetworkReply> m_reply;
    QPointer<QProcess> m_process;
};

} // namespace leolink
