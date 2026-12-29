// The transport stream that carries Baichuan video to the player.

#include <QElapsedTimer>
#include <QTest>

#include "TsMuxer.h"

using leolink::TsMuxer;

namespace {

/// CRC-32/MPEG-2, written apart from the muxer's own so that one cannot
/// vouch for the other.
quint32 crc32Mpeg2(const QByteArray &data)
{
    quint32 crc = 0xffffffff;
    for (char c : data) {
        for (int bit = 7; bit >= 0; --bit) {
            const bool top = ((crc >> 31) & 1) != ((quint8(c) >> bit) & 1);
            crc <<= 1;
            if (top)
                crc ^= 0x04c11db7;
        }
    }
    return crc;
}

struct Section {
    int pid{-1};
    QByteArray bytes;   ///< table id to CRC, as long as the section says
    int declared{0};    ///< section_length
};

/// The tables in `stream`, each read the way a strict demuxer reads it: as
/// long as its own length field says, and no longer.
QList<Section> sections(const QByteArray &stream)
{
    QList<Section> out;
    for (int at = 0; at + 188 <= stream.size(); at += 188) {
        const QByteArray p = stream.mid(at, 188);
        if (quint8(p.at(0)) != 0x47 || !(quint8(p.at(1)) & 0x40))
            continue;
        const int pid = ((quint8(p.at(1)) & 0x1f) << 8) | quint8(p.at(2));
        if (pid != 0x0000 && pid != 0x1000)
            continue;
        int start = 4;
        if (quint8(p.at(3)) & 0x20)
            start += 1 + quint8(p.at(4));
        start += 1 + quint8(p.at(start));     // pointer field
        Section s;
        s.pid = pid;
        s.declared = ((quint8(p.at(start + 1)) & 0x0f) << 8) | quint8(p.at(start + 2));
        s.bytes = p.mid(start, 3 + s.declared);
        out.append(s);
    }
    return out;
}

struct Stream {
    int type;
    int pid;
};

QList<Stream> streamsIn(const Section &pmt)
{
    const QByteArray &b = pmt.bytes;
    const int programInfo = ((quint8(b.at(10)) & 0x0f) << 8) | quint8(b.at(11));
    QList<Stream> out;
    for (int at = 12 + programInfo; at + 5 <= b.size() - 4;) {
        const int type = quint8(b.at(at));
        const int pid = ((quint8(b.at(at + 1)) & 0x1f) << 8) | quint8(b.at(at + 2));
        const int info = ((quint8(b.at(at + 3)) & 0x0f) << 8) | quint8(b.at(at + 4));
        out.append({type, pid});
        at += 5 + info;
    }
    return out;
}

/// The PCR in a video packet's adaptation field, or base = -1 when there is
/// none: the 33-bit base counts in 90 kHz ticks, the 9-bit extension in 27
/// MHz ones, and six reserved bits between them are all ones. Laid out as
/// ISO/IEC 13818-1 draws it: base[32..25], [24..17], [16..9], [8..1], then
/// base[0], the reserved six and ext[8], then ext[7..0].
struct Pcr {
    qint64 base{-1};
    int ext{0};
    int reserved{0};
};

Pcr pcrIn(const QByteArray &packet)
{
    if (!(quint8(packet.at(3)) & 0x20))
        return {};
    const int length = quint8(packet.at(4));
    if (length < 7 || !(quint8(packet.at(5)) & 0x10))
        return {};
    const QByteArray b = packet.mid(6, 6);
    Pcr out;
    out.base = (qint64(quint8(b.at(0))) << 25) | (qint64(quint8(b.at(1))) << 17) |
               (qint64(quint8(b.at(2))) << 9) | (qint64(quint8(b.at(3))) << 1) |
               (quint8(b.at(4)) >> 7);
    out.reserved = (quint8(b.at(4)) >> 1) & 0x3f;
    out.ext = ((quint8(b.at(4)) & 0x01) << 8) | quint8(b.at(5));
    return out;
}

} // namespace

class TestTsMuxer : public QObject {
    Q_OBJECT

private slots:
    void crcItself()
    {
        QCOMPARE(crc32Mpeg2("123456789"), 0x0376e6e7u);
    }

    /// Each table's CRC is over exactly the bytes its length claims, so a CRC
    /// across the whole section, CRC included, comes to zero.
    void tablesAreTheLengthTheySay()
    {
        TsMuxer muxer;
        const QList<Section> found = sections(muxer.tables());
        QCOMPARE(found.size(), 2);
        for (const Section &s : found) {
            QCOMPARE(s.bytes.size(), 3 + s.declared);
            QCOMPARE(crc32Mpeg2(s.bytes), 0u);
        }
        QCOMPARE(found.at(0).declared, 13);   // PAT: one programme
        QCOMPARE(found.at(1).declared, 18);   // PMT: one stream
    }

    /// The PMT said 17 once. Read as written, that was a programme with no
    /// streams in it, and ffmpeg 6.1 reading the relay live never found the
    /// video: every Baichuan camera was a black tile.
    void programmeHasItsStream()
    {
        TsMuxer muxer;
        const QList<Section> found = sections(muxer.tables());
        QCOMPARE(found.at(1).pid, 0x1000);
        const QList<Stream> streams = streamsIn(found.at(1));
        QCOMPARE(streams.size(), 1);
        QCOMPARE(streams.first().type, 0x1b);
        QCOMPARE(streams.first().pid, 0x0100);
    }

    /// With sound: a second stream in the table, and its packets have a length
    /// and a time of their own.
    void soundGoesAlong()
    {
        TsMuxer muxer;
        muxer.setAudio(true);
        const Section pmt = sections(muxer.tables()).at(1);
        QCOMPARE(pmt.declared, 23);
        QCOMPARE(pmt.bytes.size(), 3 + pmt.declared);
        QCOMPARE(crc32Mpeg2(pmt.bytes), 0u);
        const QList<Stream> streams = streamsIn(pmt);
        QCOMPARE(streams.size(), 2);
        QCOMPARE(streams.last().type, 0x0f);
        QCOMPARE(streams.last().pid, 0x0101);

        const QByteArray sound(300, 's');
        const QByteArray out = muxer.audio(sound, 1000000);
        QCOMPARE(out.size(), 2 * 188);
        QCOMPARE(((quint8(out.at(1)) & 0x1f) << 8) | quint8(out.at(2)), 0x0101);
        const int start = out.indexOf(QByteArray("\x00\x00\x01\xc0", 4));
        QVERIFY(start > 0 && start < 188);
        QCOMPARE((quint8(out.at(start + 4)) << 8) | quint8(out.at(start + 5)), 8 + 300);
        QCOMPARE(out.count('s'), 300);
        QCOMPARE(quint8(out.at(3)) & 0x0f, 0);
        QCOMPARE(quint8(out.at(188 + 3)) & 0x0f, 1);   // counted on its own
    }

    void h265IsAnnounced()
    {
        TsMuxer muxer(QStringLiteral("H265"));
        const QList<Stream> streams = streamsIn(sections(muxer.tables()).at(1));
        QCOMPARE(streams.size(), 1);
        QCOMPARE(streams.first().type, 0x24);
    }

    /// The programme clock counts in 90 kHz ticks in its base field, with the
    /// 27 MHz extension for the fraction. The base was given the 27 MHz value
    /// — 300 times too large, in a field 33 bits wide — and the extension
    /// nothing. mpv and ffmpeg ignore a PCR, so it went unnoticed.
    void pcrCountsIn90kHzTicks()
    {
        TsMuxer muxer;
        const QByteArray frame("\x00\x00\x00\x01\x65\x88\x84\x00", 8);
        const QByteArray ts = muxer.frame(frame, true, 1234567);
        // The camera's clock at this picture, in 90 kHz ticks — without the
        // lead the PTS carries, so the picture is due a fifth of a second
        // after it arrives.
        const qint64 expected = qint64(1234567) * 90000 / 1000000;
        bool sawOne = false;
        for (int at = 0; at + 188 <= ts.size(); at += 188) {
            const QByteArray p = ts.mid(at, 188);
            const int pid = ((quint8(p.at(1)) & 0x1f) << 8) | quint8(p.at(2));
            if (pid != 0x0100)
                continue;
            const Pcr pcr = pcrIn(p);
            if (pcr.base < 0)
                continue;
            sawOne = true;
            QCOMPARE(pcr.base, expected);
            QCOMPARE(pcr.ext, 0);
            QCOMPARE(pcr.reserved, 0x3f);
        }
        QVERIFY(sawOne);
    }

    /// A demuxer caches the programme map by its version. A camera that
    /// switches encoders mid-stream — a profile change — now says so: the
    /// version counts up, and the stream type goes with it. Before, every
    /// table said version 0, so the change was read as the old codec.
    void aCodecChangeBumpsThePmtVersion()
    {
        const auto pmtVersion = [](TsMuxer &muxer) {
            const QList<Section> found = sections(muxer.tables());
            return (quint8(found.at(1).bytes.at(5)) >> 1) & 0x1f;
        };
        const auto patVersion = [](TsMuxer &muxer) {
            const QList<Section> found = sections(muxer.tables());
            return (quint8(found.at(0).bytes.at(5)) >> 1) & 0x1f;
        };

        TsMuxer muxer;                          // H.264, nothing has changed
        QCOMPARE(pmtVersion(muxer), 0);
        muxer.setCodec(QStringLiteral("H265")); // H.265 after H.264
        QCOMPARE(pmtVersion(muxer), 1);
        QCOMPARE(streamsIn(sections(muxer.tables()).at(1)).first().type, 0x24);
        muxer.setCodec(QStringLiteral("H265")); // the same again: nothing
        QCOMPARE(pmtVersion(muxer), 1);
        muxer.setCodec(QStringLiteral("H264")); // and back
        QCOMPARE(pmtVersion(muxer), 2);
        // The programme itself never changes, so its table stays at version 0.
        QCOMPARE(patVersion(muxer), 0);
    }

    /// Every key frame carries the tables, so a player can join at any of them.
    void keyFramesCarryTheTables()
    {
        TsMuxer muxer;
        const QByteArray frame("\x00\x00\x00\x01\x65\x88\x84\x00", 8);
        QCOMPARE(sections(muxer.frame(frame, true, 0)).size(), 2);
        QCOMPARE(sections(muxer.frame(frame, false, 40000)).size(), 0);
        const QByteArray big = muxer.frame(QByteArray(5000, '\x11'), false, 80000);
        QCOMPARE(big.size() % 188, 0);
    }

    /// A large frame comes out whole, in order, in 188-byte packets whose
    /// continuity counter steps by one — whatever the packets were cut from.
    void aLargeFrameComesOutWhole()
    {
        QByteArray frame(700 * 1024, Qt::Uninitialized);
        for (int i = 0; i < frame.size(); ++i)
            frame[i] = char((i * 131 + (i >> 9)) & 0xff);
        frame.replace(0, 5, QByteArray("\x00\x00\x00\x01\x65", 5));

        TsMuxer muxer;
        const QByteArray ts = muxer.frame(frame, true, 40000);
        QCOMPARE(ts.size() % 188, 0);

        QByteArray pes;
        int counter = -1;
        for (int at = 0; at < ts.size(); at += 188) {
            const QByteArray p = ts.mid(at, 188);
            QCOMPARE(quint8(p.at(0)), quint8(0x47));
            const int pid = ((quint8(p.at(1)) & 0x1f) << 8) | quint8(p.at(2));
            if (pid != 0x0100)
                continue;
            const int cc = quint8(p.at(3)) & 0x0f;
            if (counter >= 0)
                QCOMPARE(cc, (counter + 1) & 0x0f);
            counter = cc;
            int start = 4;
            if (quint8(p.at(3)) & 0x20)
                start += 1 + quint8(p.at(4));
            pes += p.mid(start);
        }
        // The PES header: start code, stream, length, flags, and a PTS.
        QVERIFY(pes.startsWith(QByteArray("\x00\x00\x01\xe0", 4)));
        QCOMPARE(pes.mid(14), frame);
    }

    /// Cutting a frame into packets copied what was left of it for every
    /// packet, so the work grew with the square of the frame: a 2 MB key
    /// frame took 0.4 s, and held the relay's thread that long, for each
    /// reader. Five of them now take about 15 ms, against 2 s the old way;
    /// the bound leaves room for a slow machine either side.
    void muxingTakesTimeInProportionToTheFrame()
    {
        const QByteArray frame(2 * 1024 * 1024, '\x22');
        TsMuxer muxer;
        QElapsedTimer timer;
        timer.start();
        qsizetype total = 0;
        for (int i = 0; i < 5; ++i)
            total += muxer.frame(frame, true, i * 40000).size();
        QVERIFY(total > 5 * frame.size());
        QVERIFY2(timer.elapsed() < 250,
                 qPrintable(QStringLiteral("%1 ms").arg(timer.elapsed())));
    }
};

QTEST_GUILESS_MAIN(TestTsMuxer)
#include "tst_tsmuxer.moc"
