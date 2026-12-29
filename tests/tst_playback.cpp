// Recorded footage: finding it here and on a camera's card, a day as a
// timeline, and the window that plays it. No picture is drawn in these tests;
// what the player would say is said for it.

#include <QApplication>
#include <QCalendarWidget>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QProcess>
#include <QPushButton>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTextCharFormat>
#include <QTimeZone>
#include <QToolButton>
#include <QWheelEvent>

#include "ClipSaver.h"
#include "EventLog.h"
#include "FakeWebServer.h"
#include "Footage.h"
#include "HttpApiLink.h"
#include "MpvWidget.h"
#include "NoPainting.h"
#include "PlaybackWindow.h"
#include "ReolinkClient.h"
#include "Timeline.h"

using namespace leolink;

namespace {

const QString kPassword = QStringLiteral("not-a-real-password");

QDateTime at(const QDate &day, int h, int m = 0, int s = 0)
{
    return QDateTime(day, QTime(h, m, s));
}

/// A recording that ran from `start` to `end`.
bool touch(const QString &path, const QDateTime &end, const QByteArray &data = "x")
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.flush() &&
           file.setFileTime(end, QFileDevice::FileModificationTime);
}

QString segmentName(const QDateTime &start)
{
    return QStringLiteral("seg-%1Z.mkv").arg(start.toUTC().toString(QStringLiteral("yyyyMMdd-HHmmss")));
}

QStringList names(const QList<FootageClip> &clips)
{
    QStringList out;
    for (const FootageClip &clip : clips)
        out << (clip.path.isEmpty() ? clip.recording.name : QFileInfo(clip.path).fileName());
    return out;
}

CameraConfig camera()
{
    CameraConfig c;
    c.id = QStringLiteral("cam00001");
    c.name = QStringLiteral("Porch");
    c.host = QStringLiteral("192.0.2.10");
    c.password = kPassword;
    return c;
}

/// A camera with recordings on its card, by day of December 2026.
struct Card {
    QMap<int, QStringList> days;
    QDate month{2026, 12, 1};
    bool parts{true};           ///< has Playback, as an E1 Zoom; a Doorbell has not
    int status{200};
    int expired{0};             ///< this many fetches find the session gone
    int stallAfter{-1};
    int delayMs{0};
    int searchDelayMs{0};
    int searchError{0};         ///< as `rspCode`: -17 without a card
    QByteArray body{"the recording"};
    QByteArray type{"video/mp4"};
    QStringList asked;
    QStringList fetched;

    FakeWebServer::Response answer(const FakeWebServer::Request &request)
    {
        FakeWebServer::Response r;
        const QString cmd = request.query.queryItemValue(QStringLiteral("cmd"));
        if (request.method == "GET") {
            asked << cmd;
            fetched << request.query.queryItemValue(QStringLiteral("source"));
            r.status = expired-- > 0 ? 401
                       : !parts && cmd == QLatin1String("Playback") ? 404 : status;
            r.contentType = type;
            r.body = body;
            r.stallAfterBytes = stallAfter;
            r.delayMs = delayMs;
            return r;
        }
        const QJsonObject entry = QJsonDocument::fromJson(request.body).array().first().toObject();
        QJsonObject value;
        if (cmd == QLatin1String("Login")) {
            asked << cmd;
            value = {{QStringLiteral("Token"), QJsonObject{{QStringLiteral("name"), QStringLiteral("t0k3n")}}}};
        } else if (cmd == QLatin1String("Search")) {
            const QJsonObject search = entry.value(QStringLiteral("param")).toObject()
                                           .value(QStringLiteral("Search")).toObject();
            const int day = search.value(QStringLiteral("StartTime")).toObject()
                                .value(QStringLiteral("day")).toInt();
            const bool status = search.value(QStringLiteral("onlyStatus")).toInt() == 1;
            asked << (status ? QStringLiteral("days") : QStringLiteral("day %1 %2").arg(day)
                          .arg(search.value(QStringLiteral("streamType")).toString()));
            QJsonObject result;
            if (status) {
                QString table;
                for (int d = 1; d <= 31; ++d)
                    table += days.contains(d) ? QLatin1Char('1') : QLatin1Char('0');
                result[QStringLiteral("Status")] = QJsonArray{QJsonObject{
                    {QStringLiteral("year"), month.year()}, {QStringLiteral("mon"), month.month()},
                    {QStringLiteral("table"), table}}};
            } else {
                QJsonArray files;
                int hour = 8;
                for (const QString &name : days.value(day)) {
                    const auto time = [&](int second) {
                        return QJsonObject{{QStringLiteral("year"), month.year()}, {QStringLiteral("mon"), month.month()},
                                           {QStringLiteral("day"), day}, {QStringLiteral("hour"), hour},
                                           {QStringLiteral("min"), 0}, {QStringLiteral("sec"), second}};
                    };
                    files.append(QJsonObject{{QStringLiteral("name"), name},
                                             {QStringLiteral("size"), QStringLiteral("2097152")},
                                             {QStringLiteral("StartTime"), time(0)},
                                             {QStringLiteral("EndTime"), time(30)}});
                    ++hour;
                }
                result[QStringLiteral("File")] = files;
                r.delayMs = searchDelayMs;
            }
            value = {{QStringLiteral("SearchResult"), result}};
            if (searchError) {
                r.body = QJsonDocument(QJsonArray{QJsonObject{
                    {QStringLiteral("cmd"), cmd}, {QStringLiteral("code"), 1},
                    {QStringLiteral("error"), QJsonObject{{QStringLiteral("rspCode"), searchError},
                                                          {QStringLiteral("detail"), QStringLiteral("no card")}}}}}).toJson();
                return r;
            }
        }
        r.body = QJsonDocument(QJsonArray{QJsonObject{{QStringLiteral("cmd"), cmd},
                                                      {QStringLiteral("code"), 0},
                                                      {QStringLiteral("value"), value}}}).toJson();
        return r;
    }
};

/// The window with what is needed to drive it.
struct Driven {
    explicit Driven(const FootageCamera &camera, const QDateTime &when = {})
        : window({camera}, &log, {})
    {
        window.show();
        window.showCamera(camera.camera.id, when);
    }

    template <typename T>
    T *named(const QString &name)
    {
        for (T *w : window.findChildren<T *>())
            if (w->accessibleName() == name)
                return w;
        return nullptr;
    }
    QPushButton *push(const QString &text)
    {
        for (QPushButton *b : window.findChildren<QPushButton *>())
            if (b->text() == text)
                return b;
        return nullptr;
    }
    bool says(const QString &what)
    {
        for (QLabel *l : window.findChildren<QLabel *>())
            if (l->text().contains(what))
                return !l->text().contains(QLatin1String("t0k3n"));
        return false;
    }
    bool playing() { return named<QToolButton>(QStringLiteral("Pause")) != nullptr; }
    void loaded(double position = 0.0)
    {
        QTest::qWait(20);   // until the player was given it
        emit player->fileLoaded();
        emit player->positionChanged(position);
    }

    EventLog log;
    PlaybackWindow window;
    MpvWidget *player{window.findChild<MpvWidget *>()};
    Timeline *timeline{window.findChild<Timeline *>()};
    QTableWidget *table{window.findChild<QTableWidget *>()};
    QCalendarWidget *calendar{window.findChild<QCalendarWidget *>()};
};

} // namespace

class TestPlayback : public QObject {
    Q_OBJECT

private:
    Card m_card;
    std::unique_ptr<FakeWebServer> m_server;
    std::unique_ptr<QTemporaryDir> m_dir;
    const QDate m_day{2026, 12, 14};

    FootageCamera local() const
    {
        return {camera(), m_dir->filePath(QStringLiteral("archive")), m_dir->path(),
                QStringLiteral("Porch-cam00001-")};
    }
    QString archive(const QDateTime &start, const QDateTime &end) const
    {
        const QString path = m_dir->filePath(QStringLiteral("archive/") + segmentName(start));
        return touch(path, end) ? path : QString();
    }
    QString event(const QDateTime &start, const QDateTime &end,
                  const QString &prefix = QStringLiteral("Porch-cam00001-"),
                  const QString &suffix = {}) const
    {
        const QString path = m_dir->filePath(
            prefix + start.toString(QStringLiteral("yyyyMMdd-HHmmss")) + suffix + QStringLiteral(".mkv"));
        return touch(path, end) ? path : QString();
    }

private slots:
    void initTestCase()
    {
        leaveWindowsUnpainted();
        QStandardPaths::setTestModeEnabled(true);
        // Where the clocks change, and not where the machine happens to be.
        qputenv("TZ", "Europe/Berlin");
        tzset();
        QCOMPARE(at({2026, 12, 14}, 0).offsetFromUtc(), 3600);
    }

    void init()
    {
        m_card = {};
        EventLog().clear();
        m_server = std::make_unique<FakeWebServer>(
            [this](const FakeWebServer::Request &r) { return m_card.answer(r); });
        ReolinkClient::setNetworkFactory([this](QObject *owner) {
            return new RedirectingNetwork(m_server->port(), owner);
        });
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid() && QDir(m_dir->path()).mkdir(QStringLiteral("archive")));
    }

    void cleanup()
    {
        HttpApiLink::setRequestTimeout(60000);
        ReolinkClient::setNetworkFactory(nullptr);
    }

    // ── what is on this computer ────────────────────────────────────────────

    /// Clips end when they were last written, or where the next one starts;
    /// recordings of events count only where the archive has nothing.
    void findsWhatIsHere()
    {
        const QDate d = m_day;
        QVERIFY(!archive(at(d.addDays(-1), 23, 55), at(d, 0, 5)).isEmpty());   // over midnight
        QVERIFY(!archive(at(d, 0, 5), at(d, 0, 15)).isEmpty());
        QVERIFY(!archive(at(d, 10), at(d.addDays(3), 9)).isEmpty());           // copied since
        QVERIFY(!archive(at(d, 10, 10), at(d, 10, 20)).isEmpty());
        QVERIFY(touch(m_dir->filePath(QStringLiteral("archive/") + segmentName(at(d, 11))), at(d, 12), {}));   // empty
        QVERIFY(!event(at(d, 10, 12), at(d, 10, 14)).isEmpty());               // in the archive too
        QVERIFY(!event(at(d, 15), at(d, 15, 1)).isEmpty());
        QVERIFY(!event(at(d, 15, 0, 30), at(d, 15, 2), QStringLiteral("Porch-cam00001-"), QStringLiteral("-2")).isEmpty());
        QVERIFY(!event(at(d, 16), at(d, 16, 1), QStringLiteral("Yard-cam00002-")).isEmpty());
        QVERIFY(!event(at(d.addDays(2), 9), at(d.addDays(2), 9, 1)).isEmpty());

        const FootageCamera here = local();
        LocalFootage footage(here.archiveDir, here.eventDir, here.eventPrefix);
        QSignalSpy days(&footage, &FootageSource::daysFound);
        QSignalSpy clips(&footage, &FootageSource::clipsFound);
        footage.findDays(d, d.addDays(17));
        footage.findClips(d);
        QCOMPARE(clips.size(), 0);   // never from inside the question
        QVERIFY(clips.wait(5000));
        QCOMPARE(days.first().first().value<QList<QDate>>(), (QList<QDate>{d, d.addDays(2)}));
        const auto found = clips.first().at(1).value<QList<FootageClip>>();
        QCOMPARE(names(found),
                 (QStringList{segmentName(at(d.addDays(-1), 23, 55)), segmentName(at(d, 0, 5)),
                              segmentName(at(d, 10)), segmentName(at(d, 10, 10)),
                              QStringLiteral("Porch-cam00001-20261214-150000.mkv"),
                              QStringLiteral("Porch-cam00001-20261214-150030-2.mkv")}));
        QCOMPARE(found.at(2).end, at(d, 10, 10));
        QCOMPARE(found.at(3).end, at(d, 10, 20));

        QCOMPARE(clipAt(found, at(d, 0, 2)), 0);
        QCOMPARE(clipAt(found, at(d, 0, 5)), 1);    // the end of one is the start of the next
        QCOMPARE(clipAt(found, at(d, 5)), 2);       // a gap: what comes after it
        QCOMPARE(clipAt(found, at(d, 20)), -1);

        // Pruned between the list and the click.
        QSignalSpy opened(&footage, &FootageSource::opened);
        QSignalSpy failed(&footage, &FootageSource::openFailed);
        QVERIFY(QFile::remove(found.at(1).path));
        footage.open(found.at(1));
        QVERIFY(failed.wait(5000));
        footage.open(found.at(2));
        QVERIFY(opened.wait(5000));
        QCOMPARE(opened.first().at(1).toString(), found.at(2).path);

        // The next day with something: the one over midnight counts, once.
        QSignalSpy next(&footage, &FootageSource::dayAfterFound);
        const auto after = [&](const QDate &day) {
            next.clear();
            footage.findDayAfter(day);
            return next.wait(5000) ? next.first().first().toDate() : QDate(1, 1, 1);
        };
        QCOMPARE(after(d.addDays(-9)), d.addDays(-1));
        QCOMPARE(after(d.addDays(-1)), d);
        QCOMPARE(after(d), d.addDays(2));
        QCOMPARE(after(d.addDays(2)), QDate());
    }

    // ── a clip of it ────────────────────────────────────────────────────────

    /// Which parts of which recordings, each moment once.
    void clipPieces()
    {
        const auto clip = [&](const char *name, int h, int m, int s, int seconds) {
            FootageClip c;
            c.path = QString::fromLatin1(name);
            c.start = at(m_day, h, m, s);
            c.end = c.start.addSecs(seconds);
            return c;
        };
        const auto told = [](const QList<FootagePiece> &pieces) {
            QStringList out;
            for (const FootagePiece &p : pieces)
                out << QStringLiteral("%1 %2 %3").arg(p.path).arg(p.from / 1000).arg(p.to < 0 ? -1 : p.to / 1000);
            return out.join(QStringLiteral(", "));
        };
        const QList<FootageClip> day{clip("a", 8, 0, 0, 600), clip("b", 8, 10, 0, 600),
                                     clip("within b", 8, 12, 0, 60), clip("over b", 8, 19, 50, 60),
                                     clip("c", 9, 0, 0, 600)};
        const auto cut = [&](const QDateTime &from, const QDateTime &to) {
            return told(piecesBetween(day, from, to));
        };
        QCOMPARE(cut(at(m_day, 8, 1), at(m_day, 8, 2)), QStringLiteral("a 60 120"));
        QCOMPARE(cut(at(m_day, 8, 5), at(m_day, 9, 1)),
                 QStringLiteral("a 300 -1, b 0 590, over b 0 -1, c 0 60"));
        QCOMPARE(cut(at(m_day, 7), at(m_day, 8, 0, 5)), QStringLiteral("a 0 5"));
        QCOMPARE(cut(at(m_day, 8, 10), at(m_day, 8, 11)), QStringLiteral("b 0 60"));
        QCOMPARE(cut(at(m_day, 9, 9), at(m_day, 9, 30)), QStringLiteral("c 540 1800"));   // may still grow
        QCOMPARE(cut(at(m_day, 8, 30), at(m_day, 8, 40)), QString());
        // From where two overlap on: the later one has all of it.
        QCOMPARE(cut(at(m_day, 8, 19, 55), at(m_day, 8, 20, 20)), QStringLiteral("over b 5 30"));
        QCOMPARE(piecesBetween(day, at(m_day, 8, 19, 55), at(m_day, 8, 20, 20)).first().clip, 3);
    }

    /// Real films: over a gap, into an .mp4, with one missing, with one of
    /// another format, cancelled; and what was there before stays until then.
    void savesAClip()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("ffmpeg")).isEmpty() ||
            QStandardPaths::findExecutable(QStringLiteral("ffprobe")).isEmpty())
            QSKIP("no ffmpeg");
        const auto film = [&](const QDateTime &start, const QString &size, const QString &codec) {
            const QString path = m_dir->filePath(QStringLiteral("archive/") + segmentName(start));
            QProcess ffmpeg;
            ffmpeg.start(QStringLiteral("ffmpeg"),
                         {QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-f"),
                          QStringLiteral("lavfi"), QStringLiteral("-i"),
                          QStringLiteral("testsrc=s=%1:r=10:d=20").arg(size), QStringLiteral("-f"), QStringLiteral("lavfi"),
                          QStringLiteral("-i"), QStringLiteral("sine=r=16000:d=20"), QStringLiteral("-c:v"), codec,
                          QStringLiteral("-g"), QStringLiteral("10"), QStringLiteral("-c:a"), QStringLiteral("aac"), path});
            QFile file(path);
            return ffmpeg.waitForFinished(30000) && ffmpeg.exitCode() == 0 && file.open(QIODevice::ReadWrite) &&
                   file.setFileTime(start.addSecs(20), QFileDevice::FileModificationTime);
        };
        const auto probe = [](const QString &path, const QString &what) {
            QProcess ffprobe;
            ffprobe.start(QStringLiteral("ffprobe"), {QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-show_entries"),
                                                      what, QStringLiteral("-of"), QStringLiteral("csv=p=0"), path});
            ffprobe.waitForFinished(10000);
            return QString::fromLatin1(ffprobe.readAllStandardOutput()).trimmed();
        };
        const auto lasts = [&](const QString &path) {
            return probe(path, QStringLiteral("format=duration")).toDouble();
        };
        const QString small = QStringLiteral("64x48"), mpeg4 = QStringLiteral("mpeg4");
        QVERIFY(film(at(m_day, 8), small, mpeg4));
        QVERIFY(film(at(m_day, 8, 0, 20), small, mpeg4));
        QVERIFY(film(at(m_day, 9), small, mpeg4));
        QVERIFY(film(at(m_day, 10), QStringLiteral("96x64"), mpeg4));

        Driven w(local(), at(m_day, 8, 0, 15));
        QTRY_COMPARE_WITH_TIMEOUT(w.table->rowCount(), 4, 5000);
        auto *begins = w.push(QStringLiteral("Clip begins here"));
        auto *ends = w.push(QStringLiteral("Clip ends here"));
        auto *save = w.push(QStringLiteral("Save clip…"));
        auto *cancel = w.push(QStringLiteral("Cancel"));
        QVERIFY(begins && ends && save && cancel);
        const auto mark = [&](const QDateTime &from, const QDateTime &to) {
            emit w.timeline->picked(from);
            begins->click();
            emit w.timeline->picked(to);
            ends->click();
        };
        QTemporaryDir dir;
        const QString target = dir.filePath(QStringLiteral("it's a clip.mkv"));
        const auto alone = [&] {
            return QDir(dir.path()).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).size() == 1;
        };
        const auto saved = [&](const QString &to) {
            w.window.saveClipTo(to);
            if (!cancel->isVisible())
                return false;
            return QTest::qWaitFor([&] { return !cancel->isVisible(); }, 20000) && w.says(QStringLiteral("Saved to"));
        };
        QVERIFY(touch(target, at(m_day, 1), "older"));

        QVERIFY(!save->isEnabled());
        mark(at(m_day, 8, 0, 15), at(m_day, 9, 0, 10));
        QVERIFY(save->isEnabled());
        QVERIFY(w.says(QStringLiteral("08:00:15 – 09:00:10")));
        QVERIFY(saved(target));
        QVERIFY(alone());
        QVERIFY2(qAbs(lasts(target) - 35) < 1.5, qPrintable(QString::number(lasts(target))));   // 5 + 20 + 10
        QCOMPARE(probe(target, QStringLiteral("stream=codec_name")).simplified(), QStringLiteral("mpeg4 aac"));

        const QString mp4 = dir.filePath(QStringLiteral("clip.MP4"));
        mark(at(m_day, 8, 0, 5), at(m_day, 8, 0, 8));
        QVERIFY(saved(mp4));
        QVERIFY(probe(mp4, QStringLiteral("format=format_name")).contains(QLatin1String("mp4")));
        QVERIFY(qAbs(lasts(mp4) - 3) < 1.2);
        QVERIFY(QFile::remove(mp4));

        // Failures leave the older one, and say why.
        QVERIFY(touch(target, at(m_day, 1), "older"));
        const auto kept = [&] {
            QFile f(target);
            return f.open(QIODevice::ReadOnly) && f.readAll() == "older" && alone();
        };
        mark(at(m_day, 9, 0, 10), at(m_day, 10, 0, 10));
        QVERIFY(!saved(target));
        QVERIFY(w.says(QStringLiteral("differ in format (mpeg4 64x48, mpeg4 96x64)")));
        QVERIFY(kept());
        mark(at(m_day, 8, 0, 5), at(m_day, 9, 0, 10));
        QVERIFY(QFile::remove(m_dir->filePath(QStringLiteral("archive/") + segmentName(at(m_day, 8, 0, 20)))));
        QVERIFY(!saved(target));
        QVERIFY(w.says(QStringLiteral("Not saved: ")));
        QVERIFY(kept());
        mark(at(m_day, 8, 0, 5), at(m_day, 8, 0, 8));
        w.window.saveClipTo(QStringLiteral("/proc/none/clip.mkv"));
        QVERIFY(w.says(QStringLiteral("Cannot write to")));
        w.window.saveClipTo(target);
        cancel->click();
        QVERIFY(w.says(QStringLiteral("Cancelled.")) && !cancel->isVisible() && save->isEnabled());
        QTest::qWait(200);
        QVERIFY(kept());

        // Cancelled with ffmpeg at work.
        w.window.saveClipTo(target);
        QTRY_VERIFY_WITH_TIMEOUT(w.window.findChild<ClipSaver *>()->findChild<QProcess *>(), 5000);
        cancel->click();
        QVERIFY(w.says(QStringLiteral("Cancelled.")) && !w.window.findChild<ClipSaver *>()->findChild<QProcess *>());
        QVERIFY(kept());

        // Playing goes on while the file dialog is open; what is saved is what
        // was marked before.
        const auto saving = w.window.savingClip();
        mark(at(m_day, 9, 0, 1), at(m_day, 9, 0, 19));
        const QString chosen = dir.filePath(QStringLiteral("chosen.mkv"));
        saving(chosen);
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(chosen), 20000);
        QVERIFY(qAbs(lasts(chosen) - 3) < 1.2);
        QVERIFY(QFile::remove(chosen));

        // Through a link to a link, neither of which it takes the place of.
        const QString first = dir.filePath(QStringLiteral("link")), second = dir.filePath(QStringLiteral("link2"));
        QVERIFY(QFile::link(second, first) && QFile::link(target, second));
        QVERIFY(saved(first));
        QVERIFY(QFileInfo(first).isSymLink() && QFileInfo(second).isSymLink());
        QVERIFY(lasts(target) > 10);
        QVERIFY(QFile::remove(first) && QFile::remove(second) && alone());

        // One that has grown since the list was made.
        const QString last = m_dir->filePath(QStringLiteral("archive/") + segmentName(at(m_day, 10)));
        QList<FootageClip> before;
        for (const FootageClip &c : w.window.m_clips)
            before << c;
        before.last().end = at(m_day, 10, 0, 5);
        ClipSaver saver;
        QSignalSpy finished(&saver, &ClipSaver::finished);
        saver.save({}, before, at(m_day, 10, 0, 10), at(m_day, 10, 0, 14), chosen);
        QVERIFY(finished.count() || finished.wait(20000));
        QCOMPARE(finished.first().at(1).toString(), QString());
        QVERIFY(QFile::remove(chosen) && QFile::exists(last));

        // An end before the beginning is a new beginning to set.
        emit w.timeline->picked(at(m_day, 8, 0, 1));
        ends->click();
        QVERIFY(!save->isEnabled());

        // From a card: fetched, and cut then.
        QFile source(m_dir->filePath(QStringLiteral("archive/") + segmentName(at(m_day, 8))));
        QVERIFY(source.open(QIODevice::ReadOnly));
        m_card.body = source.readAll();
        m_card.days = {{14, {QStringLiteral("a.mp4"), QStringLiteral("b.mp4")}}};   // 8:00 and 9:00
        w.window.findChildren<QComboBox *>().at(2)->setCurrentIndex(1);
        QTRY_COMPARE_WITH_TIMEOUT(w.table->rowCount(), 2, 5000);
        QVERIFY(!save->isEnabled());
        mark(at(m_day, 8, 0, 12), at(m_day, 9, 0, 4));
        QVERIFY(saved(target));
        QVERIFY2(qAbs(lasts(target) - 12) < 1.5, qPrintable(QString::number(lasts(target))));   // 8 + 4
        QVERIFY(alone());
    }

    // ── the timeline ────────────────────────────────────────────────────────

    /// The day the clocks change has 23 or 25 hours, and the hour that comes
    /// twice is two places.
    void timelineOnTheDaysTheClocksChange()
    {
        Timeline line;
        line.setDay({2026, 3, 29});
        QCOMPARE(line.maximum(), 23 * 3600 - 1);
        QCOMPARE(line.timeAt(line.secondsAt(at({2026, 3, 29}, 12))), at({2026, 3, 29}, 12));
        QCOMPARE(line.secondsAt(at({2026, 3, 29}, 12)), 11 * 3600);

        line.setDay({2026, 10, 25});
        QCOMPARE(line.maximum(), 25 * 3600 - 1);
        const QDateTime first(QDate(2026, 10, 25), QTime(0, 30), QTimeZone::utc());
        QCOMPARE(first.toLocalTime().time(), QTime(2, 30));
        QCOMPARE(first.addSecs(3600).toLocalTime().time(), QTime(2, 30));
        QCOMPARE(line.secondsAt(first.addSecs(3600)) - line.secondsAt(first), 3600);

        line.setDay(m_day);
        QCOMPARE(line.maximum(), 86399);
        QCOMPARE(line.secondsAt(at(m_day.addDays(-1), 23)), 0);
        QCOMPARE(line.secondsAt(at(m_day.addDays(1), 1)), 86399);
    }

    /// A drag is one choice, made where it ends; the keys choose at once; and
    /// following the player is no choice at all, nor does it take the handle
    /// out of someone's hand.
    void timelinePicks()
    {
        Timeline line;
        line.resize(812, 60);
        line.setDay(m_day);
        line.show();
        QSignalSpy picked(&line, &Timeline::picked);
        line.setTime(at(m_day, 6));
        QCOMPARE(line.time(), at(m_day, 6));
        QCOMPARE(picked.size(), 0);

        QTest::mousePress(&line, Qt::LeftButton, {}, {100, 10});
        line.setTime(at(m_day, 7));
        QTest::mouseMove(&line, {406, 10});
        QCOMPARE(picked.size(), 0);
        QTest::mouseRelease(&line, Qt::LeftButton, {}, {406, 10});
        QCOMPARE(picked.size(), 1);
        QVERIFY(qAbs(picked.first().first().toDateTime().secsTo(at(m_day, 12))) < 200);

        line.setTime(at(m_day, 6));
        QTest::keyClick(&line, Qt::Key_Right);
        QCOMPARE(picked.size(), 2);
        QCOMPARE(picked.last().first().toDateTime(), at(m_day, 6, 0, 10));
        QTest::keyClick(&line, Qt::Key_PageUp);
        QCOMPARE(picked.last().first().toDateTime(), at(m_day, 6, 10, 10));
        QTest::keyClick(&line, Qt::Key_Home);
        QCOMPARE(picked.last().first().toDateTime(), at(m_day, 0));

        // A screen reader sets the value itself.
        line.setValue(3600);
        QCOMPARE(picked.last().first().toDateTime(), at(m_day, 1));
        const auto choices = picked.size();
        line.setDay(m_day.addDays(1));
        QCOMPARE(picked.size(), choices);
    }

    /// A row for each sort the day has; pointing at a mark is choosing the
    /// moment it began, and elsewhere the moment pointed at.
    void timelineMarks()
    {
        Timeline line;
        line.setDay(m_day);
        const int bare = line.sizeHint().height();
        const auto mark = [&](const char *sort, const QDateTime &from, int seconds) {
            return TimelineMark{from, from.addSecs(seconds), QString::fromLatin1(sort)};
        };
        line.setMarks({mark("vehicle", at(m_day, 12), 3600), mark("person", at(m_day, 12, 10), 2),
                       mark("person", at(m_day.addDays(-1), 23, 59), 120), mark("from later", at(m_day, 3), 60)});
        const int row = line.fontMetrics().height();
        QCOMPARE(line.sizeHint().height(), bare + 2 * row);
        line.resize(900, line.sizeHint().height());
        line.show();
        const QImage picture = line.grab().toImage();
        const auto columns = [&](int y, const QColor &colour) {
            QList<int> out;
            for (int x = 0; x < picture.width(); ++x)
                if (picture.pixelColor(x, y) == colour)
                    out << x;
            return out;
        };
        // Always in the same order, person above vehicle, whichever came first.
        const QList<int> people = columns(2 + row / 2, QColor(0xd5, 0x5e, 0x00));
        const QList<int> cars = columns(2 + row + row / 2, QColor(0x00, 0x72, 0xb2));
        QCOMPARE(people.size(), 8);   // two of the least width, the first cut at midnight
        QVERIFY(cars.size() > 25 && cars.size() < 45);
        QVERIFY(people.at(0) < 100 && people.at(4) > cars.first() && people.at(7) < cars.last());

        QSignalSpy picked(&line, &Timeline::picked);
        const auto click = [&](int x, int y) {
            QTest::mouseClick(&line, Qt::LeftButton, {}, {x, y});
            return picked.last().first().toDateTime();
        };
        QCOMPARE(click(people.at(5), 2 + row / 2), at(m_day, 12, 10));
        QCOMPARE(click(cars.at(20), 2 + row + row / 2), at(m_day, 12));
        QCOMPARE(click(people.at(1), 2 + row / 2), at(m_day, 0));   // begun the day before
        // A hand is not that steady: a pixel to the side is minutes.
        QTest::mousePress(&line, Qt::LeftButton, {}, {people.at(5), 2 + row / 2});
        QTest::mouseMove(&line, {people.at(5) + 2, 2 + row / 2});
        QTest::mouseRelease(&line, Qt::LeftButton, {}, {people.at(5) + 2, 2 + row / 2});
        QCOMPARE(picked.last().first().toDateTime(), at(m_day, 12, 10));
        QVERIFY(click(cars.at(20), 2 * row + 15) > at(m_day, 12, 20));

        line.setMarks({});
        QCOMPARE(line.sizeHint().height(), bare);
    }

    // ── the window ──────────────────────────────────────────────────────────

    /// From one recording to the next, over a gap, and on to the next day.
    void playsOnToTheNext()
    {
        const QDate d = m_day;
        QVERIFY(!archive(at(d, 8), at(d, 8, 10)).isEmpty());
        QVERIFY(!archive(at(d, 9), at(d, 9, 10)).isEmpty());
        QVERIFY(!archive(at(d, 23, 55), at(d.addDays(1), 0, 5)).isEmpty());
        QVERIFY(!archive(at(d.addDays(1), 7), at(d.addDays(1), 7, 10)).isEmpty());
        Driven w(local(), at(d, 8, 2));
        QTRY_COMPARE_WITH_TIMEOUT(w.table->rowCount(), 3, 5000);
        QCOMPARE(w.timeline->time(), at(d, 8, 2));
        QTRY_VERIFY(w.playing());
        QVERIFY(w.calendar->dateTextFormat(d).fontUnderline());
        QVERIFY(w.calendar->dateTextFormat(d.addDays(1)).fontUnderline());
        QVERIFY(!w.calendar->dateTextFormat(d.addDays(2)).fontUnderline());

        // The player speaks of the file before until this one is open.
        emit w.player->positionChanged(500);
        QCOMPARE(w.timeline->time(), at(d, 8, 2));
        w.loaded(125);
        QCOMPARE(w.timeline->time(), at(d, 8, 2, 5));

        // Ahead over the gap, back over it into the end of the one before.
        auto *forward = w.named<QToolButton>(QStringLiteral("Forward 10 seconds"));
        auto *back = w.named<QToolButton>(QStringLiteral("Back 10 seconds"));
        emit w.player->positionChanged(595);
        forward->click();
        QCOMPARE(w.timeline->time(), at(d, 9));
        w.loaded(2);
        back->click();
        QCOMPARE(w.timeline->time(), at(d, 8, 9, 50));
        w.loaded(599);

        emit w.player->endOfFile(QStringLiteral("eof"));
        QCOMPARE(w.table->currentRow(), 1);
        QCOMPARE(w.timeline->time(), at(d, 9));
        w.loaded();
        w.named<QToolButton>(QStringLiteral("Next recording"))->click();
        QCOMPARE(w.table->currentRow(), 2);
        w.loaded(240);
        w.named<QToolButton>(QStringLiteral("Previous recording"))->click();
        QCOMPARE(w.timeline->time(), at(d, 23, 55));   // its own beginning first
        w.loaded();

        // Over midnight in one file: the next day goes on where it ended.
        emit w.player->endOfFile(QStringLiteral("eof"));
        QTRY_COMPARE_WITH_TIMEOUT(w.table->rowCount(), 2, 5000);
        QCOMPARE(w.calendar->selectedDate(), d.addDays(1));
        QCOMPARE(w.timeline->time(), at(d.addDays(1), 7));
        w.loaded();
        // The end of the one over midnight, seen on this day, is played here.
        emit w.table->cellActivated(0, 0);
        QCOMPARE(w.calendar->selectedDate(), d.addDays(1));
        QCOMPARE(w.timeline->time(), at(d.addDays(1), 0));
        w.loaded(300);
        emit w.table->cellActivated(1, 0);
        w.loaded();

        emit w.player->endOfFile(QStringLiteral("eof"));
        QTRY_VERIFY_WITH_TIMEOUT(w.says(QStringLiteral("Nothing was recorded after that.")), 5000);
        QVERIFY(!w.playing());
        QVERIFY(!forward->isEnabled());
    }

    /// Pause holds, a choice of another moment plays, and what cannot be
    /// played is said instead of tried for ever.
    void pausesAndGivesUp()
    {
        QVERIFY(!archive(at(m_day, 8), at(m_day, 8, 10)).isEmpty());
        Driven w(local(), at(m_day, 12));
        QTRY_VERIFY_WITH_TIMEOUT(w.says(QStringLiteral("Nothing was recorded after that.")), 5000);
        QVERIFY(!w.playing());

        auto *play = w.named<QToolButton>(QStringLiteral("Play"));
        w.timeline->setTime(at(m_day, 8, 1));
        play->click();
        QVERIFY(w.playing());
        w.loaded(60);
        play->click();
        QVERIFY(!w.playing());
        emit w.timeline->picked(at(m_day, 8, 5));
        QVERIFY(w.playing());

        emit w.player->endOfFile(QStringLiteral("error: unrecognized file format"));
        QVERIFY(w.says(QStringLiteral("cannot be played")));
        QVERIFY(!w.playing());

        // A day with nothing.
        w.calendar->setSelectedDate(m_day.addDays(1));
        QTRY_VERIFY_WITH_TIMEOUT(w.says(QStringLiteral("Nothing was recorded on this day.")), 5000);
        QVERIFY(!w.timeline->isEnabled() && !play->isEnabled());
        QCOMPARE(w.table->rowCount(), 0);
    }

    /// What the player says is late, and may be about the one before: that one
    /// opening is not this one playing, nor its failure this one's.
    void lateWordOfTheOneBefore()
    {
        QVERIFY(!archive(at(m_day, 8), at(m_day, 8, 10)).isEmpty());
        QVERIFY(!archive(at(m_day, 9), at(m_day, 9, 10)).isEmpty());
        Driven w(local(), at(m_day, 8));
        QTRY_VERIFY_WITH_TIMEOUT(w.playing(), 5000);
        QTest::qWait(50);   // the first was handed to the player
        emit w.table->cellActivated(1, 0);
        emit w.player->fileLoaded();   // which has it open just now
        emit w.player->positionChanged(300);
        emit w.player->endOfFile(QStringLiteral("error: loading failed"));
        QVERIFY(w.playing());
        QVERIFY(w.says(QStringLiteral("Loading")));
        QCOMPARE(w.timeline->time(), at(m_day, 9));
        QTest::qWait(50);
        // The player itself knows of one that was asked for since.
        emit w.player->endOfFile(QStringLiteral("error: loading failed"), true);
        QVERIFY(w.playing());
        w.loaded(300);
        QCOMPARE(w.timeline->time(), at(m_day, 9, 5));
    }

    /// Two that overlap, an event's and one made by hand: each plays from its
    /// own beginning, and one after the other.
    void playsOverlappingOnes()
    {
        QVERIFY(!event(at(m_day, 15), at(m_day, 15, 1)).isEmpty());
        QVERIFY(!event(at(m_day, 15, 0, 30), at(m_day, 15, 2)).isEmpty());
        Driven w(local(), at(m_day, 15));
        QTRY_VERIFY_WITH_TIMEOUT(w.playing(), 5000);
        w.loaded(59);
        emit w.player->endOfFile(QStringLiteral("eof"));
        QCOMPARE(w.table->currentRow(), 1);
        QVERIFY(w.says(QStringLiteral("Loading")));   // opened, not looked for in the one that ended
        QCOMPARE(w.timeline->time(), at(m_day, 15, 0, 30));
        w.loaded(1);
        w.named<QToolButton>(QStringLiteral("Previous recording"))->click();
        QCOMPARE(w.timeline->time(), at(m_day, 15));
        w.loaded(1);
        w.named<QToolButton>(QStringLiteral("Next recording"))->click();
        QCOMPARE(w.timeline->time(), at(m_day, 15, 0, 30));
        w.loaded(2);
        w.named<QToolButton>(QStringLiteral("Back 10 seconds"))->click();
        QCOMPARE(w.timeline->time(), at(m_day, 15, 0, 22));   // back, not to the end of the one before
    }

    /// The day after is found whichever month the calendar shows, and past the
    /// end of the month.
    void goesOnWhateverTheCalendarShows()
    {
        const QDate d(2026, 11, 28);
        QVERIFY(!archive(at(d, 8), at(d, 8, 10)).isEmpty());
        QVERIFY(!archive(at({2026, 12, 2}, 9), at({2026, 12, 2}, 9, 10)).isEmpty());
        for (const int month : {11, 9}) {
            Driven w(local(), at(d, 8));
            QTRY_VERIFY_WITH_TIMEOUT(w.playing(), 5000);
            w.loaded(599);
            w.calendar->setCurrentPage(2026, month);
            emit w.player->endOfFile(QStringLiteral("eof"));
            QTRY_COMPARE_WITH_TIMEOUT(w.timeline->time(), at({2026, 12, 2}, 9), 5000);
            QTRY_VERIFY(w.playing());
            QCOMPARE(w.calendar->monthShown(), 12);
            QTRY_VERIFY(w.calendar->dateTextFormat({2026, 12, 2}).fontUnderline());
        }
    }

    /// A day that has only the end of what played already is no end.
    void goesOnPastADayWithNothingNew()
    {
        const QDate d = m_day;
        QVERIFY(!archive(at(d, 23, 55), at(d.addDays(1), 0, 5)).isEmpty());
        QVERIFY(!archive(at(d.addDays(3), 7), at(d.addDays(3), 7, 10)).isEmpty());
        Driven w(local(), at(d, 23, 55));
        QTRY_VERIFY_WITH_TIMEOUT(w.playing(), 5000);
        w.loaded(599);
        emit w.player->endOfFile(QStringLiteral("eof"));
        QTRY_COMPARE_WITH_TIMEOUT(w.timeline->time(), at(d.addDays(3), 7), 5000);
        QTRY_VERIFY(w.playing());

        // One that ends with the day does not mark the next.
        QVERIFY(!archive(at(d.addDays(5), 23, 50), at(d.addDays(6), 0)).isEmpty());
        const FootageCamera here = local();
        LocalFootage footage(here.archiveDir, here.eventDir, here.eventPrefix);
        QSignalSpy days(&footage, &FootageSource::daysFound);
        footage.findDays(d.addDays(4), d.addDays(9));
        QVERIFY(days.wait(5000));
        QCOMPARE(days.first().first().value<QList<QDate>>(), QList<QDate>{d.addDays(5)});
    }

    /// What has been recorded since today's list was made can be gone to, by
    /// the timeline, by Play on a day that had nothing, and by its events.
    void todayIsLookedAtAgain()
    {
        const QDateTime now = QDateTime::fromSecsSinceEpoch(QDateTime::currentSecsSinceEpoch());
        const QDateTime start = now.addSecs(-120);
        if (start.date() != now.addSecs(60).date())
            QSKIP("too close to midnight");
        Driven w(local());
        QTRY_VERIFY_WITH_TIMEOUT(w.says(QStringLiteral("Nothing was recorded on this day.")), 5000);
        auto *play = w.named<QToolButton>(QStringLiteral("Play"));
        QVERIFY(play->isEnabled());
        QVERIFY(!archive(start, now.addSecs(-90)).isEmpty());
        play->click();
        QTRY_COMPARE_WITH_TIMEOUT(w.table->rowCount(), 1, 5000);
        QTRY_VERIFY(w.playing());
        w.loaded(1);

        QVERIFY(!archive(now.addSecs(-80), now.addSecs(-50)).isEmpty());
        emit w.timeline->picked(now.addSecs(-70));
        QTRY_COMPARE_WITH_TIMEOUT(w.table->rowCount(), 2, 5000);
        QCOMPARE(w.timeline->time(), now.addSecs(-70));
        w.loaded(10);

        QVERIFY(!archive(now.addSecs(-40), now.addSecs(-10)).isEmpty());
        EventEntry seen;
        seen.time = now.addSecs(-30);
        seen.cameraId = QStringLiteral("cam00001");
        seen.type = QStringLiteral("motion");
        w.log.begin(seen);
        auto *next = w.named<QToolButton>(QStringLiteral("Next event"));
        QVERIFY(next->isEnabled());
        next->click();
        QTRY_COMPARE_WITH_TIMEOUT(w.timeline->time(), now.addSecs(-33), 5000);
        w.loaded(7);
        w.named<QToolButton>(QStringLiteral("Forward 10 seconds"))->click();   // no further than there is
        QCOMPARE(w.timeline->time(), now.addSecs(-23));
        w.log.clear();
    }

    /// Today goes on being recorded while one watches.
    void todayGrows()
    {
        const QDateTime now = QDateTime::fromSecsSinceEpoch(QDateTime::currentSecsSinceEpoch());
        const QDateTime start = now.addSecs(-120);
        if (start.date() != now.addSecs(60).date())
            QSKIP("too close to midnight");
        const QString first = archive(start, now.addSecs(-60));
        Driven w(local(), start);
        QTRY_VERIFY_WITH_TIMEOUT(w.playing(), 5000);
        QTest::qWait(50);
        // Written on since the list was made: past the end it had then.
        QVERIFY(touch(first, now.addSecs(-20)));
        w.loaded(90);
        w.named<QToolButton>(QStringLiteral("Back 10 seconds"))->click();
        QCOMPARE(start.secsTo(w.timeline->time()), 80);
        w.loaded(100);
        QVERIFY(!archive(now.addSecs(-20), now).isEmpty());
        emit w.player->endOfFile(QStringLiteral("eof"));
        QTRY_COMPARE_WITH_TIMEOUT(w.table->rowCount(), 2, 5000);
        QCOMPARE(w.table->currentRow(), 1);
        QVERIFY(w.playing());
        w.loaded(20);
        emit w.player->endOfFile(QStringLiteral("eof"));
        QTRY_VERIFY_WITH_TIMEOUT(w.says(QStringLiteral("Nothing was recorded after that.")), 5000);
        QVERIFY(!w.playing());
    }

    /// What the log says of the day: in the list, by name while it plays, and
    /// from one to the next, as far as there is footage and the filter lets it.
    void eventsOfTheDay()
    {
        const QDate d = m_day;
        QVERIFY(!archive(at(d.addDays(-1), 23, 50), at(d, 0, 5)).isEmpty());
        QVERIFY(!archive(at(d, 8), at(d, 8, 30)).isEmpty());
        QVERIFY(!archive(at(d, 9), at(d, 9, 30)).isEmpty());
        EventLog log;
        const auto add = [&](const QDateTime &from, int seconds, const QStringList &kinds,
                             const QString &type = QStringLiteral("motion"),
                             const QString &id = QStringLiteral("cam00001")) {
            EventEntry e;
            e.time = from;
            e.end = seconds > 0 ? from.addSecs(seconds) : QDateTime();
            e.cameraId = id;
            e.type = type;
            e.kinds = kinds;
            log.append(e);
        };
        const QString person = QStringLiteral("person"), vehicle = QStringLiteral("vehicle");
        add(at(d.addDays(-1), 23, 59, 50), 30, {person});          // over midnight
        add(at(d, 8, 10), 20, {});
        add(at(d, 8, 20), 0, {person, vehicle});                   // cut off: no end
        add(at(d, 8, 45), 10, {person});                           // no footage of it
        add(at(d, 8, 59, 55), 60, {vehicle});                      // footage from its middle on
        add(at(d, 9, 20), 10, {}, QStringLiteral("sound"));
        add(at(d, 9, 25), 0, {}, QStringLiteral("recording"));     // leolink's own doing
        add(at(d, 9, 26), 10, {person}, QStringLiteral("motion"), QStringLiteral("other"));
        add(at(d.addDays(1), 0), 10, {person});

        Driven w(local(), at(d, 0));
        QTRY_COMPARE_WITH_TIMEOUT(w.table->rowCount(), 3, 5000);
        const auto listed = [&] {
            QStringList out;
            for (int row = 0; row < w.table->rowCount(); ++row)
                out << w.table->item(row, 3)->text();
            return out;
        };
        QCOMPARE(listed(), (QStringList{QStringLiteral("Person"), QStringLiteral("Motion, Person, Vehicle"),
                                        QStringLiteral("Vehicle, Sound")}));
        auto *next = w.named<QToolButton>(QStringLiteral("Next event"));
        auto *previous = w.named<QToolButton>(QStringLiteral("Previous event"));
        const auto goTo = [&](QToolButton *button) {
            button->click();
            return w.timeline->time();
        };
        w.loaded(605);                                             // 00:00:05
        QVERIFY(w.says(QStringLiteral("Person")));
        QCOMPARE(goTo(next), at(d, 8, 9, 57));
        w.loaded(601);
        QVERIFY(w.says(QStringLiteral("Motion")) && !w.says(QStringLiteral("Person")));
        QCOMPARE(goTo(next), at(d, 8, 19, 57));
        w.loaded(1202);
        QVERIFY(w.says(QStringLiteral("Person, Vehicle")));
        QCOMPARE(goTo(next), at(d, 9));                            // not the one without footage
        w.loaded();
        QVERIFY(w.says(QStringLiteral("Vehicle")));
        QCOMPARE(goTo(next), at(d, 9, 19, 57));
        w.loaded(1197);
        QCOMPARE(goTo(next), at(d, 9, 19, 57));
        QVERIFY(w.says(QStringLiteral("No later event on this day.")));
        QCOMPARE(goTo(previous), at(d, 9));
        w.loaded(2);
        QCOMPARE(goTo(previous), at(d, 8, 19, 57));
        w.loaded(1197);
        QCOMPARE(goTo(previous), at(d, 8, 9, 57));
        w.loaded(597);
        QCOMPARE(goTo(previous), at(d, 0));
        w.loaded(600);
        QCOMPARE(goTo(previous), at(d, 0));
        QVERIFY(w.says(QStringLiteral("No earlier event on this day.")));

        auto *filter = w.window.findChildren<QComboBox *>().at(4);
        filter->setCurrentIndex(filter->findText(QStringLiteral("Vehicle")));
        QCOMPARE(listed(), (QStringList{{}, QStringLiteral("Person, Vehicle"), QStringLiteral("Vehicle")}));
        QCOMPARE(goTo(next), at(d, 8, 19, 57));
        filter->setCurrentIndex(filter->findText(QStringLiteral("Package")));
        QVERIFY(!next->isEnabled() && !previous->isEnabled());
        filter->setCurrentIndex(0);

        // One that comes, and is then recognised, while one looks.
        EventEntry late;
        late.time = at(d, 9, 28);
        late.cameraId = QStringLiteral("cam00001");
        late.type = QStringLiteral("motion");
        w.log.begin(late);
        QCOMPARE(listed().last(), QStringLiteral("Vehicle, Sound, Motion"));
        w.log.recognise(late.cameraId, {QStringLiteral("animal")});
        QCOMPARE(listed().last(), QStringLiteral("Vehicle, Sound, Animal"));
        w.log.clear();
    }

    /// The timeline ends with the day, one that runs over midnight does not;
    /// and a step back with the keys goes over a gap.
    /// An event's recording, wherever it is, and nothing else in its place.
    void playsAnEventOrSaysNo()
    {
        QVERIFY(!archive(at(m_day, 9), at(m_day, 9, 10)).isEmpty());
        QVERIFY(!archive(at(m_day, 15), at(m_day, 15, 10)).isEmpty());
        Driven w(local());
        const QString id = local().camera.id;

        w.window.showEvent(id, at(m_day, 9, 5));
        QTRY_VERIFY(w.playing());
        QCOMPARE(w.timeline->time(), at(m_day, 9, 4, 57));
        // Begun just after it.
        w.window.showEvent(id, at(m_day, 14, 59, 55));
        QTRY_VERIFY(w.playing());
        QCOMPARE(w.timeline->time(), at(m_day, 15));

        // Hours before the next: not here, then not on the card either.
        w.window.showEvent(id, at(m_day, 12));
        QTRY_VERIFY(w.says(QStringLiteral("There is no recording of that moment.")));
        QVERIFY(!w.playing());
        m_card.searchError = -17;
        w.window.showEvent(id, at(m_day, 12));
        QTRY_VERIFY(w.says(QStringLiteral("cannot be read")));
        QVERIFY(!w.playing());
        // And the next one starts here again.
        w.window.showEvent(id, at(m_day, 9, 5));
        QTRY_VERIFY(w.playing());

        // Just after midnight, not on the day before.
        QVERIFY(!archive(at(m_day, 0), at(m_day, 0, 10)).isEmpty());
        w.window.showEvent(id, at(m_day, 0, 0, 1));
        QTRY_VERIFY(w.playing());
        QCOMPARE(w.timeline->time(), at(m_day, 0));
    }

    void skipsPastMidnightAndOverGaps()
    {
        QVERIFY(!archive(at(m_day, 8), at(m_day, 8, 10)).isEmpty());
        QVERIFY(!archive(at(m_day, 23, 55), at(m_day.addDays(1), 0, 5)).isEmpty());
        Driven w(local(), at(m_day, 23, 55));
        QTRY_VERIFY_WITH_TIMEOUT(w.playing(), 5000);
        w.loaded(540);   // 00:04
        w.named<QToolButton>(QStringLiteral("Forward 10 seconds"))->click();
        emit w.player->positionChanged(551);
        QVERIFY(w.says(QStringLiteral("00:04:11")));   // local time, though the file is named in UTC
        QCOMPARE(w.table->item(1, 0)->text(), QStringLiteral("23:55:00"));
        w.named<QToolButton>(QStringLiteral("Back 10 seconds"))->click();
        QCOMPARE(w.calendar->selectedDate(), m_day);
        QCOMPARE(w.table->currentRow(), 1);
        emit w.table->cellActivated(1, 0);
        QCOMPARE(w.timeline->time(), at(m_day, 23, 55));
        QTest::keyClick(w.timeline, Qt::Key_Left);
        QCOMPARE(w.table->currentRow(), 0);
        QCOMPARE(w.timeline->time(), at(m_day, 8, 9, 50));
        emit w.table->cellActivated(1, 0);
        const QPointF middle = w.timeline->rect().center();
        QWheelEvent back(middle, w.timeline->mapToGlobal(middle), {}, {0, -120}, Qt::NoButton, {}, Qt::NoScrollPhase, false);
        QApplication::sendEvent(w.timeline, &back);
        QCOMPARE(w.table->currentRow(), 0);
        QVERIFY(w.timeline->accessibleDescription().contains(QLatin1String(":")));
    }

    /// Opened, it is at the latest recording, with its picture and at rest: from
    /// this computer, or else from the card. What one does meanwhile counts.
    void showsTheLatest()
    {
        const QDate today = QDate::currentDate(), day = today.addDays(-3);
        QVERIFY(!archive(at(day.addDays(-1), 20), at(day.addDays(-1), 20, 10)).isEmpty());
        QVERIFY(!archive(at(day, 9), at(day, 9, 10)).isEmpty());
        QVERIFY(!archive(at(day, 15), at(day, 15, 10)).isEmpty());
        FootageCamera here = local();
        Driven w(here);
        auto *place = w.window.findChildren<QComboBox *>().at(2);
        w.window.showLatest(here.camera.id);
        QTRY_COMPARE(w.timeline->time(), at(day, 15));
        QCOMPARE(w.calendar->selectedDate(), day);
        w.loaded();
        QVERIFY(!w.playing());
        w.named<QToolButton>(QStringLiteral("Play"))->click();
        QVERIFY(w.playing());
        QCOMPARE(place->currentIndex(), 0);

        // Another day chosen before it was found.
        w.window.showLatest(here.camera.id);
        w.calendar->setSelectedDate(day.addDays(-1));
        QTRY_VERIFY(w.says(QStringLiteral("found")));
        QTest::qWait(300);
        QCOMPARE(w.calendar->selectedDate(), day.addDays(-1));
        QVERIFY(!w.playing());

        // Nor when the calendar was turned to another month by hand.
        w.window.showLatest(here.camera.id);
        const QDate chosen = w.calendar->selectedDate();
        w.calendar->showPreviousMonth();
        w.calendar->showPreviousMonth();
        QTest::qWait(600);
        QCOMPARE(w.calendar->selectedDate(), chosen);
        QCOMPARE(w.calendar->monthShown(), QDate(chosen.year(), chosen.month(), 1).addMonths(-2).month());

        // Nothing here, but on the card, of today; Play pressed too early.
        here.archiveDir = m_dir->filePath(QStringLiteral("none"));
        here.eventPrefix = QStringLiteral("none-");
        m_card.month = QDate(today.year(), today.month(), 1);
        m_card.days = {{today.day(), {QStringLiteral("a.mp4"), QStringLiteral("b.mp4")}}};
        Driven c(here);
        place = c.window.findChildren<QComboBox *>().at(2);
        c.window.showLatest(here.camera.id);
        QTRY_COMPARE_WITH_TIMEOUT(c.timeline->time(), at(today, 9), 10000);
        QCOMPARE(place->currentIndex(), 1);
        QVERIFY(!c.playing());
        m_card.searchDelayMs = 300;
        c.window.showLatest(here.camera.id);
        QTRY_COMPARE_WITH_TIMEOUT(place->currentIndex(), 1, 5000);
        c.named<QToolButton>(QStringLiteral("Play"))->click();
        QTRY_VERIFY_WITH_TIMEOUT(c.playing(), 10000);
        QCOMPARE(c.timeline->time(), at(today, 9));

        // Nowhere, and a card that cannot be read.
        m_card.searchDelayMs = 0;
        m_card.days.clear();
        c.window.showLatest(here.camera.id);
        QTRY_VERIFY_WITH_TIMEOUT(c.says(QStringLiteral("this month or last")), 10000);
        QTest::qWait(300);
        QVERIFY(c.says(QStringLiteral("this month or last")));
        m_card.searchError = -17;
        c.window.showLatest(here.camera.id);
        QTRY_VERIFY_WITH_TIMEOUT(c.says(QStringLiteral("cannot be read")), 10000);
        QVERIFY(!c.playing());
    }

    /// Going over the cameras with the arrow keys logs into none of them; and
    /// a list that has changed keeps the choice.
    void choosingIsNotAsking()
    {
        m_card.days = {{14, {QStringLiteral("a.mp4")}}};
        QList<FootageCamera> cameras;
        for (int i = 0; i < 4; ++i) {
            cameras << local();
            cameras.last().camera.id = QString::number(i);
            cameras.last().camera.name = QStringLiteral("Camera %1").arg(i);
        }
        EventLog log;
        PlaybackWindow window(cameras, &log, {});
        window.show();
        window.showCamera(QStringLiteral("0"), at(m_day, 23));
        const auto choices = window.findChildren<QComboBox *>();
        choices.at(2)->setCurrentIndex(1);
        for (int i = 1; i < 4; ++i)
            choices.at(1)->setCurrentIndex(i);
        auto *table = window.findChild<QTableWidget *>();
        QTRY_COMPARE_WITH_TIMEOUT(table->rowCount(), 1, 5000);
        QCOMPARE(m_card.asked.count(QStringLiteral("Login")), 1);
        // The other stream is the same camera and the same session.
        choices.at(3)->setCurrentIndex(1);
        QTRY_VERIFY_WITH_TIMEOUT(m_card.asked.contains(QStringLiteral("day 14 sub")), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(table->rowCount(), 1, 5000);
        QCOMPARE(m_card.asked.count(QStringLiteral("Login")), 1);

        cameras.removeFirst();
        window.setCameras(cameras);
        QCOMPARE(choices.at(1)->currentText(), QStringLiteral("Camera 3"));
        QCOMPARE(table->rowCount(), 1);
        cameras.removeLast();
        window.setCameras(cameras);
        QCOMPARE(choices.at(1)->currentText(), QStringLiteral("Camera 1"));
        QCOMPARE(table->rowCount(), 0);
        // The same camera, at another address: looked for there.
        QTRY_COMPARE_WITH_TIMEOUT(table->rowCount(), 1, 5000);
        cameras.first().camera.host = QStringLiteral("192.0.2.99");
        window.setCameras(cameras);
        QCOMPARE(table->rowCount(), 0);
    }

    /// Enter in the list plays, and does not press the only push button too.
    void enterOnlyPlays()
    {
        m_card.days = {{14, {QStringLiteral("a.mp4"), QStringLiteral("b.mp4")}}};
        Driven w(local(), at(m_day, 23));
        w.window.findChildren<QComboBox *>().at(2)->setCurrentIndex(1);
        QTRY_COMPARE_WITH_TIMEOUT(w.table->rowCount(), 2, 5000);
        auto *download = w.push(QStringLiteral("Download…"));
        QVERIFY(download->isEnabled());
        disconnect(download, &QPushButton::clicked, nullptr, nullptr);   // no dialog, if it should fail
        QSignalSpy pressed(download, &QPushButton::clicked);
        w.table->setFocus();
        w.table->setCurrentCell(1, 0);
        QTest::keyClick(w.table, Qt::Key_Return);
        QVERIFY(w.playing());
        QCOMPARE(w.timeline->time(), at(m_day, 9));
        QCOMPARE(pressed.size(), 0);
    }

    /// Everything can be reached and used without a mouse, the calendar too.
    void keyboardGoesAllTheWayRound()
    {
        QVERIFY(!archive(at(m_day, 8), at(m_day, 8, 10)).isEmpty());
        Driven w(local(), at(m_day, 0));
        QTRY_COMPARE_WITH_TIMEOUT(w.table->rowCount(), 1, 5000);
        QVERIFY(QTest::qWaitForWindowActive(&w.window));
        w.window.findChildren<QComboBox *>().at(1)->setFocus();
        QStringList met;
        bool changed = false;
        for (int i = 0; i < 25; ++i) {
            QWidget *now = QApplication::focusWidget();
            QVERIFY(now);
            met << QString::fromLatin1(now->metaObject()->className());
            if (w.calendar->isAncestorOf(now) && !changed) {
                QTest::keyClick(now, Qt::Key_Left);
                changed = w.calendar->selectedDate() == m_day.addDays(-1);
                QTRY_COMPARE_WITH_TIMEOUT(w.table->rowCount(), 0, 5000);
            }
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
        }
        const QByteArray order = met.join(QLatin1Char(' ')).toLatin1();
        QVERIFY2(changed, order);
        QVERIFY2(met.count(QStringLiteral("QTableWidget")) > 0, order);
        QVERIFY2(met.lastIndexOf(QStringLiteral("QTableWidget")) > met.indexOf(QStringLiteral("QTableWidget")), order);
    }

    // ── the card ────────────────────────────────────────────────────────────

    /// An E1 Zoom's recordings play from the camera, a Doorbell's are fetched
    /// first; and an answer that is late is not taken for the newer question's.
    void cardPlaysOrFetches()
    {
        m_card.days = {{14, {QStringLiteral("a.mp4"), QStringLiteral("b.mp4")}}, {15, {QStringLiteral("c.mp4")}}};
        CardFootage footage(camera());
        QSignalSpy days(&footage, &FootageSource::daysFound);
        QSignalSpy clips(&footage, &FootageSource::clipsFound);
        QSignalSpy opened(&footage, &FootageSource::opened);
        QSignalSpy failed(&footage, &FootageSource::openFailed);
        footage.findDays({2026, 12, 1}, {2026, 12, 31});
        QVERIFY(days.wait(5000));
        QCOMPARE(days.first().first().value<QList<QDate>>(), (QList<QDate>{m_day, m_day.addDays(1)}));

        m_card.asked.clear();
        m_card.searchDelayMs = 200;
        for (int d = -5; d <= 1; ++d)
            footage.findClips(m_day.addDays(d));
        footage.findClips(m_day);
        QVERIFY(clips.wait(5000));
        QCOMPARE(clips.size(), 1);
        QCOMPARE(clips.first().first().toDate(), m_day);
        const auto found = clips.first().at(1).value<QList<FootageClip>>();
        QCOMPARE(names(found), (QStringList{QStringLiteral("a.mp4"), QStringLiteral("b.mp4")}));
        QCOMPARE(found.first().size, 2097152);
        QCOMPARE(m_card.asked, (QStringList{QStringLiteral("day 9 main"), QStringLiteral("day 14 main")}));

        footage.open(found.first());
        footage.open(found.last());
        QVERIFY(opened.wait(5000));
        QTest::qWait(300);
        QCOMPARE(opened.size(), 1);
        QVERIFY(opened.first().at(1).toString().contains(QLatin1String("source=b.mp4")));

        // A key held down: the camera is asked about the first and the last.
        opened.clear();
        m_card.fetched.clear();
        m_card.delayMs = 100;
        for (int i = 0; i < 20; ++i)
            footage.open(found.at(i % 2));
        QVERIFY(opened.wait(5000));
        QCOMPARE(m_card.fetched, (QStringList{QStringLiteral("a.mp4"), QStringLiteral("b.mp4")}));
        m_card.delayMs = 0;

        m_card.parts = false;
        opened.clear();
        footage.open(found.first());
        QVERIFY(opened.wait(5000));
        const QString path = opened.first().at(1).toString();
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), m_card.body);

        // Fetching one, and wanting another half-way.
        m_card.stallAfter = 4;
        opened.clear();
        footage.open(found.first());
        QTRY_VERIFY_WITH_TIMEOUT(m_card.asked.last() == QLatin1String("Download"), 5000);
        QTest::qWait(100);
        m_card.stallAfter = -1;
        footage.open(found.last());
        QVERIFY(opened.wait(5000));
        QCOMPARE(names({opened.first().first().value<FootageClip>()}), QStringList{QStringLiteral("b.mp4")});
        QVERIFY(!QFile::exists(path));   // one at a time is kept

        m_card.status = 503;
        footage.open(found.first());
        QVERIFY(failed.wait(5000));
        QVERIFY(failed.first().first().toString().contains(QLatin1String("503")));
    }

    /// A download lands whole under the chosen name, or leaves nothing behind
    /// — and never costs a file that was there before. What a refusal says
    /// holds no token.
    void cardDownload()
    {
        m_card.days = {{14, {QStringLiteral("a.mp4"), QStringLiteral("b.mp4")}}};
        FootageCamera from = local();
        Driven w(from, at(m_day, 0));
        auto *place = w.window.findChildren<QComboBox *>().at(2);
        QPushButton *download = w.push(QStringLiteral("Download…"));
        QVERIFY(!download->isVisible());
        place->setCurrentIndex(1);
        QTRY_COMPARE_WITH_TIMEOUT(w.table->rowCount(), 2, 5000);
        QVERIFY(download->isVisible() && download->isEnabled());
        QVERIFY(!w.playing());
        QVERIFY(w.table->item(0, 2)->text().contains(QLatin1Char('2')));   // its size

        QTemporaryDir dir;
        const QString target = dir.filePath(QStringLiteral("kept.mp4"));
        const auto read = [](const QString &path) {
            QFile f(path);
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };
        QVERIFY(touch(target, at(m_day, 1), "older"));
        // Something of the person's own that only shares the name's start.
        QVERIFY(touch(target + QStringLiteral(".part"), at(m_day, 1), "theirs"));
        const auto untouched = [&] {
            return read(target) == "older" && read(target + QStringLiteral(".part")) == "theirs" &&
                   QDir(dir.path()).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).size() == 2;
        };
        m_card.status = 503;
        w.window.downloadTo(target);
        QVERIFY(!download->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(w.says(QStringLiteral("Not saved: HTTP 503")), 10000);
        QVERIFY(download->isEnabled());
        QVERIFY(untouched());

        // Refused under a 200: not a recording to be saved.
        m_card.status = 200;
        m_card.type = "application/json";
        m_card.body = R"([{"cmd":"Download","code":1,"error":{"rspCode":-17}}])";
        w.window.downloadTo(target);
        QTRY_VERIFY_WITH_TIMEOUT(
            w.says(QStringLiteral("Not saved: ") + ReolinkClient::describeError(-17)), 10000);
        QVERIFY(untouched());

        // Goes quiet: part-way, and before it began.
        m_card.type = "video/mp4";
        m_card.body = QByteArray(200000, 'v');
        HttpApiLink::setRequestTimeout(300);
        m_card.stallAfter = 50000;
        w.window.downloadTo(target);
        QTRY_VERIFY_WITH_TIMEOUT(w.says(QStringLiteral("Not saved: ")) && download->isEnabled(), 10000);
        QVERIFY(untouched());
        m_card.stallAfter = -1;
        m_card.delayMs = 5000;
        w.window.downloadTo(target);
        QVERIFY(!download->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(download->isEnabled(), 10000);
        QVERIFY(untouched());
        m_card.delayMs = 0;
        HttpApiLink::setRequestTimeout(60000);

        // A session that has run out costs a login, not the download.
        m_card.expired = 1;
        w.window.downloadTo(target);
        QTRY_VERIFY_WITH_TIMEOUT(w.says(QStringLiteral("Saved to")), 10000);
        QCOMPARE(read(target), m_card.body);
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files).size(), 2);

        // Another camera, day and place chosen meanwhile, by File, Recordings
        // too: the download is not theirs to end.
        m_card.delayMs = 500;
        QVERIFY(QFile::remove(target));
        w.window.downloadTo(target);
        place->setCurrentIndex(0);
        w.window.showCamera(from.camera.id);
        place->setCurrentIndex(1);
        w.window.showCamera(from.camera.id);
        QVERIFY(!QFile::exists(target));
        QTest::qWait(50);
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(target), 10000);
        QCOMPARE(read(target), m_card.body);
        QVERIFY(w.says(QStringLiteral("Saved to")));
        m_card.delayMs = 0;

        // Closed part-way.
        QVERIFY(touch(target, at(m_day, 1), "older"));
        m_card.stallAfter = 50000;
        w.window.downloadTo(target);
        QTest::qWait(200);
        w.window.reject();
        QVERIFY(untouched());
    }
};

QTEST_MAIN(TestPlayback)
#include "tst_playback.moc"
