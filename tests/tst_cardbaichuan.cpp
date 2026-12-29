// Recordings from the card of a camera without a web server: found and
// fetched over Baichuan, the way ReolinkClient and what uses it see it.
#include <algorithm>
#include <memory>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include "BaichuanRecording.h"
#include "ClipSaver.h"
#include "FakeCamera.h"
#include "Footage.h"
#include "ReolinkClient.h"

using namespace leolink;

namespace {

const QString kUser = QStringLiteral("admin");
const QString kPassword = QStringLiteral("made-up");
const QDate kDay(2026, 12, 28);

QDateTime at(int h, int m = 0, int s = 0) { return QDateTime(kDay, QTime(h, m, s)); }

QString time(const char *name, const QDateTime &t)
{
    return QStringLiteral("<%1><year>%2</year><month>%3</month><day>%4</day><hour>%5</hour>"
                          "<minute>%6</minute><second>%7</second></%1>")
        .arg(QLatin1String(name)).arg(t.date().year()).arg(t.date().month()).arg(t.date().day())
        .arg(t.time().hour()).arg(t.time().minute()).arg(t.time().second());
}

QString file(const QString &name, const QDateTime &start, const QDateTime &end,
             const char *stream = "mainStream", quint32 sizeH = 0)
{
    return QStringLiteral("<FileInfo><channelId>0</channelId><name>x</name><Id>/mnt/sda/%1.mp4</Id>"
                          "<streamType>%2</streamType><sizeL>1000</sizeL><sizeH>%3</sizeH>")
               .arg(name, QLatin1String(stream)).arg(sizeH) +
           time("startTime", start) + time("endTime", end) + QStringLiteral("</FileInfo>\n");
}

const QString kTwoDays = QStringLiteral(
    "<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<body><DayRecords version=\"1.1\"><DayRecordList>"
    "<DayRecord><index>0</index><dayTypeList><dayType><index>0</index><type>normal</type></dayType>"
    "<dayType><index>27</index><type>normal</type></dayType><dayType><index>99</index></dayType>"
    "</dayTypeList></DayRecord></DayRecordList></DayRecords></body>\n");

/// What is in a transport stream, by a reader of its own: for each stream the
/// times of its packets, in 90 kHz ticks.
struct Contents {
    QList<qint64> pictures, sounds;
    bool whole{true};
    bool saysSound{false};
};

Contents contents(const QByteArray &ts)
{
    Contents c;
    c.whole = !ts.isEmpty() && ts.size() % 188 == 0;
    for (qsizetype p = 0; p + 188 <= ts.size(); p += 188) {
        const auto byte = [&](qsizetype i) { return qint64(quint8(ts.at(p + i))); };
        c.whole = c.whole && byte(0) == 0x47;
        if (!(byte(1) & 0x40))
            continue;
        const qint64 pid = ((byte(1) & 0x1f) << 8) | byte(2);
        const qsizetype d = 4 + ((byte(3) & 0x20) ? 1 + byte(4) : 0);
        if (pid == 0x1000)
            c.saysSound = byte(d + 1 + 12 + 5) == 0x0f;
        if (pid != 0x100 && pid != 0x101)
            continue;
        const qint64 pts = ((byte(d + 9) & 0x0e) << 29) | (byte(d + 10) << 22) |
                           ((byte(d + 11) & 0xfe) << 14) | (byte(d + 12) << 7) | (byte(d + 13) >> 1);
        (pid == 0x100 ? c.pictures : c.sounds) << pts;
    }
    return c;
}

} // namespace

class TestCardBaichuan : public QObject
{
    Q_OBJECT

    std::unique_ptr<FakeCamera> m_camera;
    CameraConfig m_config;

    Recording recording(const char *stream = "main") const
    {
        Recording r;
        r.name = QStringLiteral("/mnt/sda/one.ts");
        r.start = at(8);
        r.end = at(8, 0, 2);
        r.streamType = QLatin1String(stream);
        return r;
    }

    /// All of a recording, or the error.
    QByteArray fetch(QString *error = nullptr)
    {
        BaichuanRecording reply(m_config, kPassword, recording());
        QSignalSpy finished(&reply, &QNetworkReply::finished);
        if (finished.isEmpty() && !finished.wait(20000))
            return {};
        if (error)
            *error = reply.error() == QNetworkReply::NoError ? QString() : reply.errorString();
        return reply.readAll();
    }

    void listenNow()
    {
        m_camera->begin();
        m_config.baichuanPort = m_camera->port();
    }

private slots:
    void init()
    {
        m_camera = std::make_unique<FakeCamera>(kUser, kPassword);
        // One connection at a time: the one for settings is to make room for
        // the one that fetches.
        m_camera->idleMs = 300;
        m_config = {};
        m_config.id = QStringLiteral("cam00001");
        m_config.name = QStringLiteral("Porch");
        m_config.host = QStringLiteral("127.0.0.1");
        m_config.user = kUser;
        m_config.password = kPassword;
        m_config.caps.known = true;
        m_config.caps.baichuan = true;
    }

    // ── finding ─────────────────────────────────────────────────────────────

    void findsADaysRecordings()
    {
        m_camera->filePages = {
            file(QStringLiteral("a"), at(8), at(8, 1)) + file(QStringLiteral("a-sub"), at(8), at(8, 1), "subStream") +
                file(QStringLiteral("b"), at(9), at(9, 1), "mainStream", 1),
            file(QStringLiteral("broken"), at(9, 59), at(9, 59)) + file(QStringLiteral("c"), at(10), at(10, 1))};
        m_camera->setDocument(142, kTwoDays);
        listenNow();
        ReolinkClient client;
        client.setCamera(m_config);
        QList<Recording> found;
        QString problem;
        bool answered = false;
        // Until the next day: the camera would find nothing at all.
        client.searchRecordings(at(0), at(0).addDays(1).addSecs(3600), QStringLiteral("main"),
                                [&](const QList<Recording> &list, const QString &error) {
            found = list;
            problem = error;
            answered = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(answered, 10000);
        QCOMPARE(problem, QString());
        QCOMPARE(found.size(), 3);
        QCOMPARE(found.at(0).name, QStringLiteral("/mnt/sda/a.ts"));
        QCOMPARE(found.at(0).start, at(8));
        QCOMPARE(found.at(0).end, at(8, 1));
        QCOMPARE(found.at(0).streamType, QStringLiteral("main"));
        QCOMPARE(found.at(1).size, (qint64(1) << 32) + 1000);
        QCOMPARE(found.at(2).name, QStringLiteral("/mnt/sda/c.ts"));

        QCOMPARE(m_camera->openSearches(), 0);   // it has only a few to give
        const auto asked = m_camera->requests();
        const auto open = std::find_if(asked.cbegin(), asked.cend(), [](const auto &r) { return r.msg == 14; });
        QVERIFY(open != asked.cend());
        QVERIFY(open->body.contains(QStringLiteral("<streamType>mainStream</streamType>")));
        const QString end = open->body.mid(open->body.indexOf(QStringLiteral("<endTime>")));
        QVERIFY(end.contains(QStringLiteral("<day>28</day>")) && end.contains(QStringLiteral("<hour>23</hour>")) &&
                end.contains(QStringLiteral("<second>59</second>")));
    }

    void findsTheDays()
    {
        // Counted from 0: the 1st and the 28th. And one there cannot be.
        m_camera->setDocument(142, kTwoDays);
        listenNow();
        ReolinkClient client;
        client.setCamera(m_config);
        QList<QDate> days;
        bool answered = false;
        client.findRecordingDays({2026, 11, 20}, {2026, 12, 31}, QStringLiteral("main"),
                                 [&](const QList<QDate> &list, const QString &) {
            days = list;
            answered = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(answered, 10000);
        QCOMPARE(days, (QList<QDate>{{2026, 11, 28}, {2026, 12, 1}, {2026, 12, 28}}));
        int questions = 0;
        for (const auto &r : m_camera->requests())
            questions += r.msg == 142;
        QCOMPARE(questions, 2);   // a month each
    }

    void withoutACardItSaysSo()
    {
        m_camera->statusFor = {{14, 400}, {142, 400}};
        listenNow();
        ReolinkClient client;
        client.setCamera(m_config);
        QString problem;
        client.searchRecordings(at(0), at(23), QStringLiteral("main"),
                                [&](const QList<Recording> &, const QString &error) { problem = error; });
        QTRY_VERIFY_WITH_TIMEOUT(problem.contains(QStringLiteral("SD card")), 10000);
    }

    // ── fetching ────────────────────────────────────────────────────────────

    void fetchesWithSound()
    {
        listenNow();
        QString error;
        const Contents c = contents(fetch(&error));
        QCOMPARE(error, QString());
        QVERIFY(c.whole);
        QVERIFY(c.saysSound);
        QCOMPARE(c.pictures.size(), 50);
        QCOMPARE(c.pictures.last() - c.pictures.first(), 49 * 3600);
        QCOMPARE(c.sounds.size(), 31);
        QCOMPARE(c.sounds.first(), c.pictures.first());
        for (qsizetype i = 1; i < c.sounds.size(); ++i)
            QCOMPARE(c.sounds.at(i) - c.sounds.at(i - 1), 5760);   // 64 ms, no seams

        const auto asked = m_camera->requests().last();
        QCOMPARE(asked.msg, 143u);
        QVERIFY(asked.body.contains(QStringLiteral("<streamType>mainStream</streamType>")));
        QVERIFY(asked.body.contains(QStringLiteral("<hour>8</hour>")));
    }

    void fetchesWithoutSound()
    {
        m_camera->recordingHasSound = false;
        listenNow();
        const Contents c = contents(fetch());
        QVERIFY(c.whole && !c.saysSound);
        QCOMPARE(c.pictures.size(), 50);
        QCOMPARE(c.sounds.size(), 0);
    }

    /// Shorter than the wait for sound.
    void fetchesAVeryShortOne()
    {
        m_camera->recordingHasSound = false;
        m_camera->recordingPictures = 3;
        listenNow();
        QCOMPARE(contents(fetch()).pictures.size(), 3);
    }

    /// Part of a recording is an error, never a recording.
    void oneCutShortIsAnError()
    {
        m_camera->cutRecordingAfter = 20;
        listenNow();
        QString error;
        fetch(&error);
        QVERIFY(!error.isEmpty());
    }

    void anEmptyOneIsAnError()
    {
        m_camera->recordingPictures = 0;
        listenNow();
        QString error;
        fetch(&error);
        QVERIFY(!error.isEmpty());
    }

    void refusedIsAnError()
    {
        m_camera->statusFor = {{143, 400}};
        listenNow();
        QString error;
        fetch(&error);
        QVERIFY(!error.isEmpty());
    }

    /// Cancelled, and gone, while the camera is silent: at once, and with the
    /// connection closed soon after.
    void canBeGivenUp()
    {
        m_camera->cutRecordingAfter = 20;
        m_camera->cutByHangingUp = false;
        listenNow();
        auto *reply = new BaichuanRecording(m_config, kPassword, recording());
        QSignalSpy progress(reply, &QNetworkReply::downloadProgress);
        QSignalSpy finished(reply, &QNetworkReply::finished);
        QTRY_VERIFY_WITH_TIMEOUT(m_camera->requests().size() > 0 &&
                                 m_camera->requests().last().msg == 143, 5000);
        QElapsedTimer clock;
        clock.start();
        reply->abort();
        QCOMPARE(finished.count(), 1);
        QCOMPARE(reply->error(), QNetworkReply::OperationCanceledError);
        reply->abort();
        QCOMPARE(finished.count(), 1);
        delete reply;
        QVERIFY(clock.elapsed() < 500);
        // The camera, which serves one at a time, is free for the next.
        m_camera->cutRecordingAfter = -1;
        QCOMPARE(contents(fetch()).pictures.size(), 50);
        QVERIFY(clock.elapsed() < 5000);
    }

    // ── as the recordings window has it ─────────────────────────────────────

    void playsAndSavesLikeAnyOther()
    {
        m_camera->filePages = {file(QStringLiteral("a"), at(8), at(8, 0, 2))};
        listenNow();
        CardFootage card(m_config);
        QSignalSpy clips(&card, &FootageSource::clipsFound);
        card.findClips(kDay);
        QVERIFY(clips.wait(10000));
        const auto found = clips.first().at(1).value<QList<FootageClip>>();
        QCOMPARE(found.size(), 1);

        QSignalSpy opened(&card, &FootageSource::opened);
        card.open(found.first());
        QVERIFY(opened.wait(10000));
        QFile played(opened.first().at(1).toString());
        QVERIFY(played.open(QIODevice::ReadOnly));
        QCOMPARE(contents(played.readAll()).pictures.size(), 50);

        QTemporaryDir dir;
        const QString target = dir.filePath(QStringLiteral("a.ts"));
        ClipSaver saver;
        QSignalSpy saved(&saver, &ClipSaver::finished);
        saver.download(card.client(), found.first(), target);
        QVERIFY(saved.wait(10000));
        QCOMPARE(saved.first().at(1).toString(), QString());
        QFile file(target);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(contents(file.readAll()).pictures.size(), 50);
    }
};

QTEST_MAIN(TestCardBaichuan)
#include "tst_cardbaichuan.moc"
