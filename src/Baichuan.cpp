#include "Baichuan.h"
#include "TestTime.h"

#include "Log.h"

#include <cstring>

#include <QCryptographicHash>
#include <QMutex>
#include <QSet>
#include <QMap>
#include <QDataStream>
#include <QDeadlineTimer>
#include <QTimer>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QTcpSocket>

#include "BaichuanMessages.h"
#include "XmlText.h"

namespace leolink {

using namespace baichuan;

namespace {

constexpr quint32 kMagic = 0x0ABCDEF0;

constexpr quint16 kClassLegacy = 0x6514;       // legacy request
constexpr quint16 kClassLegacyReply = 0x6614;  // its reply — also 20 bytes
constexpr quint16 kClassModern = 0x6414;

// What the legacy login asks for, and what the camera's reply says it granted.
// Asking for XOR would be 0xDC01, but an E1 Pro on 3.1.0.3149 leaves that
// unanswered and replies only to a request for AES; an E1 on 3.1.0.1643
// answers either and grants what is asked.
constexpr quint16 kEncAes = 0xDC12;
constexpr quint16 kGrantedAes = 0xDD12;
// Asked for only when a camera leaves the request for AES unanswered.
constexpr quint16 kEncXor = 0xDC01;

// Fixed, and the same for every message: each one starts a fresh keystream.
// The IV, the key derivation in login() and the 0xDC12 request follow
// reolink_aio's Baichuan client (MIT, Copyright (c) 2023 starkillerOG; the
// notice is in LICENSE).
constexpr char kAesIv[] = "0123456789abcdef";


constexpr int kTimeoutMs = 10000;
constexpr quint32 kMaxBodyBytes = 64 * 1024 * 1024;

/// The camera closes a connection that sends it a message of 40,000 bytes or
/// more, so a firmware piece is cut to leave a whole message under this.
constexpr int kMaxMessageBytes = 38000;
/// A piece is written to flash as it arrives, which takes longer than a
/// settings read; and after the last the camera checks the whole image.
constexpr int kUpgradeReplyTimeoutMs = 60000;
/// The whole upload, however much the camera chatters meanwhile. Measured on
/// these cameras: 15 s for an E1 Pro, a minute and a half for an E1.
constexpr int kUpgradeTotalMs = 10 * 60 * 1000;

struct UploadLimits {
    int pieceMs{kUpgradeReplyTimeoutMs};
    int totalMs{kUpgradeTotalMs};
};

/// The cameras, by address and port, that have logged in with AES since
/// leolink started. One of them asking for, or settling for, the XOR login
/// instead is not a camera that cannot do better: it is the downgrade an
/// attacker in the middle would arrange, and is refused.
QMutex &aesLock()
{
    static QMutex lock;
    return lock;
}

QSet<QString> &aesCameras()
{
    static QSet<QString> cameras;
    return cameras;
}

UploadLimits &uploadLimits()
{
    static UploadLimits limits;
    return limits;
}

// ── BcMedia block magics ────────────────────────────────────────────────────
// Four ASCII characters at the start of every block inside a video message,
// written as they appear on the wire. Taken from a capture rather than from a
// specification: the published notes on this container give the magics as
// little-endian integers, which spell them backwards ("c300" for what the
// hardware actually sends as "00dc"), and the first parser written from them
// found nothing at all.
//
// The names are the ones AVI uses, which is presumably where they came from:
// "00dc" is compressed video on stream 0, "01dc" on stream 1, "wb" is audio.
constexpr char kMagicInfoV1[] = "1001";
constexpr char kMagicInfoV2[] = "1002";
constexpr char kMagicIFrame[] = "00dc";
constexpr char kMagicPFrame[] = "01dc";
constexpr char kMagicAac[] = "05wb";
constexpr char kMagicAdpcm[] = "01wb";

/// Bytes of header before the payload, per block type. True of an RLC-410W,
/// and only of it: an E1 Pro puts 152 bytes in front of a key frame and either
/// 120 or 144 in front of a predicted one — varying between frames of the same
/// stream, because the header carries a metadata section whose length changes.
/// So these are the fallback, not the rule: the header states its length, and
/// see the search in feed() for where it does not.
constexpr int kIFrameHeaderLen = 32;
constexpr int kPFrameHeaderLen = 24;

/// How far into a block to look for the start of the picture before giving up
/// and trusting the constants above. Generous: the longest header seen is 152.
constexpr int kMaxVideoHeaderLen = 512;

/// The largest picture worth believing in. A 1440p key frame runs to a few
/// hundred kilobytes and a 4K one to about a megabyte and a half, so this is
/// well over twice anything real. Past it, the number was read out of the
/// wrong place.
constexpr int kMaxFrameBytes = 4 * 1024 * 1024;

/// A size worth doubting, once the stream has shown what its frames are like:
/// more than this many times the largest frame seen so far, and more than the
/// floor below. Doubting costs nothing by itself — a frame is given up only if
/// a whole block header turns up inside the bytes it claims — so the floor is
/// low enough to cover a sub stream's frames of a few kilobytes.
constexpr int kSuspectFrameFactor = 4;
/// Frames in a row whose measured header ended where the next block began,
/// before a measurement is trusted without waiting for the next block to
/// confirm it. More than one, so a single lucky landing does not decide it.
constexpr int kTrustMeasuredAfter = 3;
constexpr int kSuspectFrameFloor = 64 * 1024;
constexpr int kAudioHeaderLen = 8;

/// Field offsets inside a video block header.
constexpr int kVideoCodecOffset = 4;    ///< "H264" / "H265"
constexpr int kVideoSizeOffset = 8;     ///< payload length, u32
/// Microseconds, u32, wrapping every 71 minutes. The word after it carries the
/// high half on an E1 Pro — 118 on a camera up for 141 hours — but what that
/// word means is firmware's business, so only this one is read and the wrap is
/// undone by watching it.
constexpr int kVideoExtraOffset = 12;   ///< how much header follows the first 24 bytes, u32
constexpr int kVideoTimeOffset = 16;
/// A step larger than this is not a gap between two pictures. It is a clock
/// that jumped, or a field that means something else on this firmware.
constexpr qint64 kMaxPlausibleStepUs = 5000000;
/// What to advance by when the timestamps cannot be believed and nothing
/// better is known: 25 frames a second, which is what these cameras send.
constexpr qint64 kDefaultStepUs = 40000;

/// Bytes between blocks that count as alignment or a frame trailer rather than
/// as damage. Measured: four after the first key frame, three after later ones.
constexpr int kMaxTrailerBytes = 8;

/// … and inside an info block.
constexpr int kInfoLengthOffset = 4;    ///< the camera states its own size
constexpr int kInfoWidthOffset = 8;
constexpr int kInfoHeightOffset = 12;
constexpr int kInfoFpsOffset = 17;

quint32 readU32(const QByteArray &data, int offset)
{
    return quint32(quint8(data[offset])) |
           quint32(quint8(data[offset + 1])) << 8 |
           quint32(quint8(data[offset + 2])) << 16 |
           quint32(quint8(data[offset + 3])) << 24;
}

quint16 readU16(const QByteArray &data, int offset)
{
    return quint16(quint8(data[offset])) | quint16(quint8(data[offset + 1])) << 8;
}

/// Whether a whole, believable block header starts at `at`: a picture's magic
/// with its codec named and a size in range, or an info block with a length
/// in range. A magic alone is four bytes and turns up in compressed video by
/// chance; with the fields after it as well, it does not.
bool wellFormedBlockAt(const QByteArray &data, int at)
{
    if (at < 0 || at + 16 > data.size())
        return false;
    const char *p = data.constData() + at;
    if (memcmp(p, "00dc", 4) == 0 || memcmp(p, "01dc", 4) == 0) {
        if (memcmp(p + 4, "H264", 4) != 0 && memcmp(p + 4, "H265", 4) != 0)
            return false;
        const quint32 size = readU32(data, at + 8);
        return size > 0 && size <= quint32(kMaxFrameBytes);
    }
    if (memcmp(p, "1001", 4) == 0 || memcmp(p, "1002", 4) == 0) {
        const quint32 length = readU32(data, at + 4);
        return length >= 24 && length <= 256;
    }
    return false;
}

/// Fixed obfuscation key. Present verbatim in the vendor's own SDK.
constexpr unsigned char kXorKey[8] = {0x1F, 0x2D, 0x3C, 0x4B,
                                      0x5A, 0x69, 0x78, 0xFF};

QByteArray legacyHeader(quint32 msgType, quint32 bodyLen, quint16 enc)
{
    QByteArray out;
    QDataStream s(&out, QIODevice::WriteOnly);
    s.setByteOrder(QDataStream::LittleEndian);
    s << kMagic << msgType << bodyLen
      << quint8(0) << quint8(0) << quint16(0) << enc << kClassLegacy;
    return out;
}

QByteArray modernHeader(quint32 msgType, quint32 bodyLen, quint8 encOffset = 0,
                        quint32 payloadOffset = 0, quint16 handle = 0)
{
    QByteArray out;
    QDataStream s(&out, QIODevice::WriteOnly);
    s.setByteOrder(QDataStream::LittleEndian);
    s << kMagic << msgType << bodyLen
      << encOffset << quint8(0) << handle << quint16(0) << kClassModern
      << payloadOffset;
    return out;
}

} // namespace

// ── helpers ─────────────────────────────────────────────────────────────────

QByteArray BaichuanClient::xorCrypt(const QByteArray &data, quint8 offset)
{
    QByteArray result(data.size(), Qt::Uninitialized);
    for (int i = 0; i < data.size(); ++i) {
        result[i] = static_cast<char>(
            static_cast<unsigned char>(data[i]) ^ kXorKey[(i + offset) % 8] ^ offset);
    }
    return result;
}

QString BaichuanClient::md5Trunc(const QString &text)
{
    return QString::fromLatin1(
               QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Md5)
                   .toHex())
        .toUpper()
        .left(31);
}

// ── BcMedia container ───────────────────────────────────────────────────────

void BcMediaParser::dropFront(int bytes)
{
    m_buffer.remove(0, bytes);
    m_scannedTo = 0;   // a different block is at the front now
}

void BcMediaParser::feed(const QByteArray &data)
{
    m_buffer += data;

    while (m_buffer.size() >= 4) {
        // Blocks are padded with zero bytes to keep them aligned. How much
        // varies — five bytes after one key frame, none after the next — so
        // they are skipped rather than counted.
        int skip = 0;
        while (skip < m_buffer.size() && m_buffer.at(skip) == '\0')
            ++skip;
        if (skip > 0) {
            m_skippedBytes += skip;
            dropFront(skip);
            continue;
        }

        const QByteArray magic = m_buffer.left(4);
        auto short_of = [this](int bytes) { return m_buffer.size() < bytes; };
        // Whether the last frame was released on trust matters only to the
        // block straight after it; a recognised one settles it.
        if (magic == kMagicIFrame || magic == kMagicPFrame || magic == kMagicInfoV1 ||
            magic == kMagicInfoV2 || magic == kMagicAac || magic == kMagicAdpcm)
            m_releasedOnTrust = false;

        if (magic == kMagicInfoV1 || magic == kMagicInfoV2) {
            if (short_of(kInfoFpsOffset + 1))
                return;
            // The block states its own length, so a firmware that adds fields
            // does not shift everything after it.
            const int length = int(readU32(m_buffer, kInfoLengthOffset));
            if (length < 24 || length > 256) {
                if (onUnknown)
                    onUnknown(QStringLiteral("info block claiming %1 bytes")
                                  .arg(length));
                dropFront(4);
                continue;
            }
            if (short_of(length))
                return;
            const int width = int(readU32(m_buffer, kInfoWidthOffset));
            const int height = int(readU32(m_buffer, kInfoHeightOffset));
            const int fps = int(quint8(m_buffer.at(kInfoFpsOffset)));
            if (onFormat && width > 0 && height > 0)
                onFormat(width, height, fps);
            dropFront(length);
            continue;
        }

        const bool iFrame = magic == kMagicIFrame;
        if (iFrame || magic == kMagicPFrame) {
            const int assumed = iFrame ? kIFrameHeaderLen : kPFrameHeaderLen;
            if (short_of(assumed))
                return;
            const int payload = int(readU32(m_buffer, kVideoSizeOffset));
            if (payload <= 0 || payload > kMaxFrameBytes) {
                if (onUnknown)
                    onUnknown(QStringLiteral("%1 claiming a %2 byte frame")
                                  .arg(QString::fromLatin1(magic)).arg(payload));
                dropFront(4);
                continue;
            }

            // Where the header ends is measured, not assumed. It differs by
            // firmware and, on an E1 Pro, between one frame and the next — but
            // what follows it never differs, because H.264 in Annex-B framing
            // always opens on a start code. Taking the header on trust cost a
            // camera every frame it sent: the parser stepped into the middle of
            // the picture, reported an unrecognised block, resynchronised on
            // the next magic, and handed the decoder a frame with the first
            // hundred-odd bytes of header on the front and the same number
            // missing off the end.
            int headerLen = -1;
            const int window = qMin(m_buffer.size(), kMaxVideoHeaderLen);
            const QByteArray head = m_buffer.left(window);
            const bool h265 =
                m_buffer.mid(kVideoCodecOffset, 4) == QByteArrayLiteral("H265");
            const QByteArray startCode("\x00\x00\x00\x01", 4);

            // The header says how long it is, and where a start code is right
            // there, that settles it. Searched for alone, one was found inside
            // the header in one picture of a few hundred: that picture then
            // had a piece of header in front and its end missing.
            const quint32 extra = readU32(m_buffer, kVideoExtraOffset);
            const bool plausible = extra <= quint32(kMaxVideoHeaderLen - kPFrameHeaderLen - 4);
            const int stated = plausible ? kPFrameHeaderLen + int(extra) : 0;
            if (plausible && short_of(stated + 4))
                return;
            const bool settled = plausible && head.mid(stated, 4) == startCode;
            if (settled)
                headerLen = stated;

            for (int at = settled ? -1 : head.indexOf(startCode, kVideoSizeOffset + 4); at >= 0;
                 at = head.indexOf(startCode, at + 1)) {
                if (at + 4 >= head.size())
                    break;
                // Not every start code in a header is one. A timestamp whose
                // lowest byte is 01, sitting behind a field of zeroes, reads as
                // a start code from four bytes away — which is one frame in a
                // hundred, measured. What tells them apart is the byte after:
                // it is a NAL header, and its top bit is a reserved zero.
                const quint8 nal = quint8(head.at(at + 4));
                if (nal & 0x80)
                    continue;
                if (!h265) {
                    // Slice, IDR, SEI, parameter sets, access unit delimiter —
                    // the only things a camera opens a frame with.
                    const int type = nal & 0x1f;
                    if (type != 1 && type != 5 && type != 6 && type != 7 &&
                        type != 8 && type != 9)
                        continue;
                }
                headerLen = at;
                break;
            }

            const int measured = headerLen;
            if (measured < 0 && m_buffer.size() < kMaxVideoHeaderLen)
                return;                  // not enough in hand to say yet

            // A measurement can be wrong too, and a wrong one is worse than a
            // wrong constant: it consumes the wrong number of bytes, so the
            // parser loses the stream rather than merely mangling one picture.
            // Where the two answers disagree, the one that ends where another
            // block begins is right.
            //
            // Ending on nothing recognisable is not proof of error, though: a
            // firmware may put a block here that this parser has never met,
            // which is what the resynchronising further down is for. So this
            // decides between two answers and never throws a picture away.
            auto landsOnABlock = [&](int candidate) {
                int at = candidate + payload;
                int zeros = 0;
                while (at < m_buffer.size() && m_buffer.at(at) == '\0' &&
                       zeros < kMaxTrailerBytes) {
                    ++at;
                    ++zeros;
                }
                if (at + 4 > m_buffer.size())
                    return false;
                const QByteArray next = m_buffer.mid(at, 4);
                return next == kMagicIFrame || next == kMagicPFrame ||
                       next == kMagicInfoV1 || next == kMagicInfoV2 ||
                       next == kMagicAac || next == kMagicAdpcm;
            };

            // A size far beyond anything this stream has sent is doubted, but
            // not on its own: it is given up only once the bytes it claims
            // turn out to hold another block's whole header, where the real
            // frame plainly ended. Believed, it held the picture until
            // megabytes more had arrived — a minute or more on a sub stream —
            // and then handed the decoder all of it as one frame. Looked at
            // before anything below waits for the whole frame, and resumed
            // where the last look stopped rather than started again with
            // every read off the network.
            if (m_largestFrame > 0 &&
                payload > qMax(m_largestFrame * kSuspectFrameFactor, kSuspectFrameFloor)) {
                const int base = measured >= 0 ? qMin(measured, assumed) : assumed;
                // The real end is within about one ordinary frame of the header.
                const int until = qMin(m_buffer.size() - 15,
                                       base + 2 * m_largestFrame + kMaxVideoHeaderLen);
                int found = -1;
                for (int at = qMax(base + 1, m_scannedTo); at < until; ++at) {
                    const char c = m_buffer.at(at);
                    if ((c == '0' || c == '1') && wellFormedBlockAt(m_buffer, at)) {
                        found = at;
                        break;
                    }
                }
                m_scannedTo = qMax(m_scannedTo, until);
                if (found >= 0) {
                    if (onUnknown) {
                        onUnknown(QStringLiteral("%1 claiming %2 bytes, with another "
                                                 "block %3 bytes in")
                                      .arg(QString::fromLatin1(magic))
                                      .arg(payload).arg(found));
                    }
                    // Straight to the block that was found. What lies before it
                    // is a picture whose size cannot be trusted, so no part of
                    // it can be handed on either.
                    m_skippedBytes += found;
                    dropFront(found);
                    continue;
                }
            }

            headerLen = measured >= 0 ? measured : assumed;
            if (!settled && measured >= 0 && measured != assumed) {
                // Judged with everything in hand, or not at all: an answer
                // weighed against half a buffer is worse than no answer.
                const int enough =
                    qMax(measured, assumed) + payload + kMaxTrailerBytes + 4;
                if (m_buffer.size() >= enough) {
                    if (!landsOnABlock(measured) && landsOnABlock(assumed)) {
                        headerLen = assumed;
                        m_measuredRun = 0;         // the measuring is in doubt
                    } else if (landsOnABlock(measured)) {
                        ++m_measuredRun;
                    } else {
                        m_measuredRun = 0;         // neither: nothing confirmed
                    }
                } else if (m_measuredRun < kTrustMeasuredAfter ||
                           short_of(measured + payload)) {
                    // Not yet trusted, or not yet whole: wait. Waiting for the
                    // next block to judge by held every frame of an E1 Pro —
                    // whose headers are never the constant — until the next
                    // one began to arrive, a frame interval late.
                    return;
                }
                // Otherwise trusted: the measurement has ended where the
                // next block began for frames in a row, so this frame goes
                // as soon as its own bytes are in — checked afterwards
                // instead: if what follows it is not a block, the trust goes.
                else {
                    m_releasedOnTrust = true;
                }
            }

            // Waited for, however long: a stream that keeps flowing completes
            // any size up to kMaxFrameBytes, and one that is doubted has been
            // looked at above.
            if (short_of(headerLen + payload))
                return;

            // Counted so a log can say which answer this camera needed. A
            // firmware nobody here owns is then diagnosed from these two
            // numbers and the count of unrecognised blocks, without anybody
            // having to send a packet capture of their living room.
            // "Found" means the picture was located, whether or not that
            // agreed with the constant — on some cameras it does, and counting
            // those as guesses would report a working measurement as a broken
            // one.
            if (measured >= 0 && headerLen == measured)
                ++m_measuredHeaders;
            else
                ++m_assumedHeaders;

            // Followed frame by frame, not taken from the first alone: a
            // camera can switch encoders mid-stream (a profile change), and the
            // relay's tables must say so. Only a name this parser knows is
            // taken, so a damaged header cannot rename the stream.
            {
                const QByteArray named = m_buffer.mid(kVideoCodecOffset, 4);
                if (named == "H264" || named == "H265")
                    m_codec = QString::fromLatin1(named);
                else if (m_codec.isEmpty())
                    m_codec = QString::fromLatin1(named).trimmed();
            }

            // When this picture is to be shown. Counted from the first frame
            // rather than passed on as the camera's own clock: the camera
            // counts from its last boot, and a player handed a timeline that
            // starts at 141 hours has to be told to seek before it will show
            // anything.
            const quint32 raw = readU32(m_buffer, kVideoTimeOffset);
            if (!m_haveTime) {
                m_haveTime = true;
                m_timeUs = 0;
            } else {
                qint64 step = qint64(quint32(raw - m_lastRawTime));
                if (step <= 0 || step > kMaxPlausibleStepUs)
                    step = m_lastStepUs > 0 ? m_lastStepUs : kDefaultStepUs;
                else
                    m_lastStepUs = step;
                m_timeUs += step;
            }
            m_lastRawTime = raw;

            const QByteArray frame = m_buffer.mid(headerLen, payload);
            dropFront(headerLen + payload);
            m_videoBytes += payload;
            m_largestFrame = qMax(m_largestFrame, payload);
            ++m_frames;
            if (onVideo)
                onVideo(frame, iFrame, m_timeUs);
            continue;
        }

        if (magic == kMagicAac || magic == kMagicAdpcm) {
            if (short_of(kAudioHeaderLen))
                return;
            const int payload = int(readU16(m_buffer, 4));
            if (short_of(kAudioHeaderLen + payload))
                return;
            // Live, it is unused: sound comes from RTSP. A recording's is kept.
            const QByteArray sound = magic == kMagicAac && onAudio
                                         ? m_buffer.mid(kAudioHeaderLen, payload)
                                         : QByteArray();
            dropFront(kAudioHeaderLen + payload);
            if (!sound.isEmpty())
                onAudio(sound);
            continue;
        }

        // Straight after a frame released on trust, this means the trust was
        // misplaced: that frame ended in the wrong place. Judged again from
        // the next one, until the measuring has earned it back.
        if (m_releasedOnTrust)
            m_measuredRun = 0;

        // Unrecognised. Look for the next block that is recognised and carry on
        // from there: one strange block should not end a stream that is
        // otherwise perfectly readable, and a firmware that adds a block type
        // should cost a report rather than a picture.
        int next = -1;
        for (const char *known : {kMagicInfoV1, kMagicInfoV2, kMagicIFrame,
                                  kMagicPFrame, kMagicAac, kMagicAdpcm}) {
            const int at = m_buffer.indexOf(known, 1);
            if (at >= 0 && (next < 0 || at < next))
                next = at;
        }
        if (next < 0) {
            // Keep the last three bytes: a magic may be split across reads.
            if (m_buffer.size() > 3)
                dropFront(m_buffer.size() - 3);
            return;
        }

        // A few bytes between blocks are normal: key frames are followed by a
        // short trailer holding the capture time, and its length is not
        // constant — four bytes after the first, three after the ones that
        // follow. Reporting those as damage would fill the log with a fault
        // that is not one, so only a gap too large to be a trailer is worth
        // mentioning.
        if (next <= kMaxTrailerBytes) {
            m_skippedBytes += next;
        } else if (onUnknown) {
            onUnknown(QString::fromLatin1(m_buffer.left(4)));
        }
        dropFront(next);
    }
}

// ── client ──────────────────────────────────────────────────────────────────

BaichuanClient::BaichuanClient(QString host, QString user, QString password,
                               quint16 port)
    : m_host(std::move(host)), m_user(std::move(user)),
      m_password(std::move(password)), m_port(port)
{
}

BaichuanClient::~BaichuanClient()
{
    close();
}

bool BaichuanClient::waitForConnection()
{
    if (stopping())
        return false;
    if (!m_stop || !m_stopConnecting)
        return m_socket->waitForConnected(TestTime::scaled(kTimeoutMs));

    // Not in slices, as reads are: a waitForConnected() that times out
    // abandons the attempt. Waited for in an event loop of its own instead,
    // which looks at the stop flag every tenth of a second.
    QEventLoop loop;
    QObject::connect(m_socket, &QTcpSocket::connected, &loop, &QEventLoop::quit);
    QObject::connect(m_socket, &QTcpSocket::errorOccurred, &loop, &QEventLoop::quit);
    QElapsedTimer waited;
    waited.start();
    QTimer tick;
    QObject::connect(&tick, &QTimer::timeout, &loop, [&] {
        if (m_stop->load() || waited.elapsed() >= TestTime::scaled(kTimeoutMs))
            loop.quit();
    });
    tick.start(100);
    loop.exec();
    if (m_socket->state() == QAbstractSocket::ConnectedState)
        return true;
    m_socket->abort();
    return false;
}

bool BaichuanClient::waitForData(int timeoutMs)
{
    // Every read of a reply comes through here: its wait is scaled once.
    if (timeoutMs > 0)
        timeoutMs = TestTime::scaled(timeoutMs);
    if (!m_stop)
        return m_socket->waitForReadyRead(timeoutMs);

    constexpr int kSliceMs = 100;
    const QDeadlineTimer deadline(timeoutMs < 0 ? QDeadlineTimer::Forever
                                                : QDeadlineTimer(timeoutMs));
    while (!m_stop->load()) {
        const qint64 left = deadline.remainingTime();
        if (m_socket->waitForReadyRead(left < 0 ? kSliceMs : int(qMin<qint64>(kSliceMs, left))))
            return true;
        // A timed-out slice leaves the socket as it was; anything else is
        // the connection failing, and final.
        if (m_socket->error() != QAbstractSocket::SocketTimeoutError || deadline.hasExpired())
            return false;
    }
    return false;
}

bool BaichuanClient::readMessage(BcHeader &header, QByteArray &body,
                                 int timeoutMs)
{
    if (!m_socket)
        return false;

    while (m_socket->bytesAvailable() < 20) {
        if (!waitForData(timeoutMs)) {
            // A camera that hung up is not a slow one: a firmware upload cut
            // off part-way was reported as a time-out after a quarter second.
            const bool hungUp = m_socket->error() == QAbstractSocket::RemoteHostClosedError ||
                                m_socket->state() != QAbstractSocket::ConnectedState;
            m_error = hungUp ? QStringLiteral("the camera closed the connection")
                             : QStringLiteral("timed out waiting for a reply");
            return false;
        }
    }

    // From here on the message's bytes are being taken off the connection.
    // Failing part-way leaves the next read inside it — everything after is
    // garbage until something closes the connection — so a failure closes it
    // now, and whoever holds this sees it lost and connects afresh.
    const auto outOfStep = [this](const QString &why) {
        m_error = why;
        m_socket->abort();
        return false;
    };

    QByteArray head = m_socket->read(20);
    QDataStream s(head);
    s.setByteOrder(QDataStream::LittleEndian);

    quint32 magic = 0;
    s >> magic >> header.msgType >> header.bodyLen >> header.encOffset
      >> header.streamId >> header.handle >> header.field16 >> header.msgClass;

    if (magic != kMagic) {
        return outOfStep(QStringLiteral("not a Baichuan frame (magic 0x%1)")
                             .arg(magic, 8, 16, QLatin1Char('0')));
    }

    // Header length follows the message class. 0x6614 is the reply to a legacy
    // request and arrives with a 20-byte header — the published dissector
    // groups it with the 24-byte classes, but the hardware disagrees. Read four
    // bytes too many here and the body is short, decryption yields noise.
    header.headerLen =
        (header.msgClass == kClassLegacy || header.msgClass == kClassLegacyReply)
            ? 20
            : 24;

    if (header.headerLen == 24) {
        while (m_socket->bytesAvailable() < 4) {
            if (!waitForData(timeoutMs))
                return outOfStep(QStringLiteral("truncated header"));
        }
        const QByteArray tail = m_socket->read(4);
        header.payloadOffset = readU32(tail, 0);
    }

    if (header.bodyLen > kMaxBodyBytes)
        return outOfStep(QStringLiteral("message body of %1 bytes").arg(header.bodyLen));

    body.clear();
    const int length = int(header.bodyLen);
    while (body.size() < length) {
        if (m_socket->bytesAvailable() == 0 && !waitForData(timeoutMs))
            return outOfStep(QStringLiteral("truncated body"));
        body += m_socket->read(length - body.size());
    }
    return true;
}

QString BaichuanClient::bodyText(const BcHeader &header, const QByteArray &body) const
{
    if (body.isEmpty())
        return {};
    if (m_aesOnly) {
        // Once logged in with AES, every body the cameras send is AES. One in
        // plain text or XOR inside such a session is not the camera — six of
        // them checked never send one — but something in between writing to
        // the connection, and is not taken.
        const QByteArray plain =
            m_aes->decrypt(body, QByteArray::fromRawData(kAesIv, 16));
        if (plain.startsWith("<?xml") || plain.contains("<body"))
            return QString::fromUtf8(plain);
        // Said, so that firmware which does send one is found from the log
        // rather than by a setting that silently never reads.
        LEO_DEBUG(Baichuan, m_host,
                  QStringLiteral("Not AES inside an AES session, so not taken "
                                 "(message %1, %2 bytes)")
                      .arg(header.msgType).arg(body.size()));
        return {};
    }
    if (body.startsWith("<?xml"))
        return QString::fromUtf8(body);
    if (m_aes) {
        const QByteArray plain =
            m_aes->decrypt(body, QByteArray::fromRawData(kAesIv, 16));
        if (plain.startsWith("<?xml") || plain.contains("<body"))
            return QString::fromUtf8(plain);
    }
    const QByteArray plain = xorCrypt(body, header.encOffset);
    if (plain.startsWith("<?xml") || plain.contains("<body"))
        return QString::fromUtf8(plain);
    return {};
}

QByteArray BaichuanClient::encryptXml(const QString &xml, quint8 xorOffset) const
{
    if (m_aes)
        return m_aes->encrypt(xml.toUtf8(), QByteArray::fromRawData(kAesIv, 16));
    return xorCrypt(xml.toUtf8(), xorOffset);
}

void BaichuanClient::forgetAesCameras()
{
    const QMutexLocker lock(&aesLock());
    aesCameras().clear();
}

bool BaichuanClient::login()
{
    m_refused = false;
    const QString self = QStringLiteral("%1:%2").arg(m_host).arg(m_port);
    const auto usedAes = [&self] {
        const QMutexLocker lock(&aesLock());
        return aesCameras().contains(self);
    };
    // AES first: an E1 Pro answers nothing else, and firmware that grants XOR
    // instead says so in its reply. leolink asked for XOR until the E1 Pro
    // came along, so a camera that knows only that, and ignores a request for
    // AES outright, would now fail where it used to work. One that says
    // nothing at all is therefore asked again, for XOR, on a new connection.
    switch (loginAsking(kEncAes)) {
    case Attempt::Done:
        if (m_aes) {
            const QMutexLocker lock(&aesLock());
            aesCameras().insert(self);
        }
        return true;
    case Attempt::Failed:
        return false;
    case Attempt::Unanswered:
        break;
    }
    // Unanswered because it was stopped is not the camera ignoring AES, and
    // nothing more is sent once stopped.
    if (stopping())
        return false;
    if (usedAes()) {
        m_error = QStringLiteral("%1; not asking for the XOR login instead: this camera "
                                 "has used AES before").arg(m_error);
        return false;
    }
    const QString unanswered = m_error;
    if (loginAsking(kEncXor) == Attempt::Done)
        return true;
    m_error = QStringLiteral("%1; asked for XOR instead: %2").arg(unanswered, m_error);
    return false;
}

BaichuanClient::Attempt BaichuanClient::loginAsking(quint16 encryption)
{
    // A previous attempt's connection, or a previous session's, goes first.
    delete m_socket;
    m_socket = new QTcpSocket;
    m_socket->connectToHost(m_host, m_port);
    if (!waitForConnection()) {
        m_error = QStringLiteral("cannot connect to %1:%2 — %3")
                      .arg(m_host).arg(m_port).arg(m_socket->errorString());
        return Attempt::Failed;
    }

    // 1. Legacy login, asking for an encryption. Firmware that grants another
    //    says so in the reply, and the rest of the session follows suit.
    m_aes.reset();
    m_aesOnly = false;
    QByteArray body;
    body += md5Trunc(m_user).toLatin1().leftJustified(32, '\0');
    body += md5Trunc(m_password).toLatin1().leftJustified(32, '\0');
    m_socket->write(legacyHeader(kLogin, body.size(), encryption) + body);
    m_socket->flush();

    // 2. Nonce.
    BcHeader header;
    QByteArray reply;
    if (!readMessage(header, reply))
        return Attempt::Unanswered;

    const QString nonce = xml::text(bodyText(header, reply), QStringLiteral("nonce"));
    if (nonce.isEmpty()) {
        m_error = QStringLiteral("no nonce in the reply (class 0x%1)")
                      .arg(header.msgClass, 4, 16, QLatin1Char('0'));
        return Attempt::Failed;
    }

    const bool aesGranted = header.field16 == kGrantedAes;
    if (encryption == kEncAes && !aesGranted) {
        const QMutexLocker lock(&aesLock());
        if (aesCameras().contains(QStringLiteral("%1:%2").arg(m_host).arg(m_port))) {
            m_error = QStringLiteral("asked for AES and granted only XOR, by a camera that "
                                     "has used AES before: refused");
            return Attempt::Failed;
        }
    }

    // 3. Modern login. Binding the credentials to the nonce is what stops a
    //    captured login from being replayed. XOR'd even when AES was granted:
    //    the camera refuses this one with status 400 if it arrives encrypted.
    const QString xml =
        QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<body>\n"
                       "<LoginUser version=\"1.1\">\n"
                       "<userName>%1</userName>\n"
                       "<password>%2</password>\n"
                       "<userVer>1</userVer>\n</LoginUser>\n"
                       "<LoginNet version=\"1.1\">\n<type>LAN</type>\n"
                       "<udpPort>0</udpPort>\n</LoginNet>\n</body>\n")
            .arg(md5Trunc(m_user + nonce), md5Trunc(m_password + nonce));

    const QByteArray encrypted = xorCrypt(xml.toUtf8(), 0);
    m_socket->write(modernHeader(kLogin, encrypted.size()) + encrypted);
    m_socket->flush();

    // AES starts with what follows the reply — the reply itself still comes
    // XOR'd, on every camera checked. The key is the first sixteen characters
    // of the upper-case MD5 of "<nonce>-<password>", used as text.
    if (aesGranted) {
        const QByteArray keyPhrase = (nonce + QLatin1Char('-') + m_password).toUtf8();
        m_aes.emplace(QCryptographicHash::hash(keyPhrase, QCryptographicHash::Md5)
                          .toHex()
                          .toUpper()
                          .left(16));
    }

    // 4. Device info.
    if (!readMessage(header, reply))
        return Attempt::Failed;
    if (header.isModern() && header.status() != 200) {
        m_error = QStringLiteral("login rejected, status %1").arg(header.status());
        m_refused = true;
        return Attempt::Failed;
    }
    m_deviceInfo = bodyText(header, reply);
    m_aesOnly = m_aes.has_value();
    return Attempt::Done;
}

bool BaichuanClient::requestVideo(int channel, bool mainStream)
{
    if (!m_socket || m_socket->state() != QAbstractSocket::ConnectedState) {
        m_error = QStringLiteral("not connected");
        return false;
    }

    // The handle ties the reply stream to this request. Anything unique will
    // do; the camera echoes it back in the header of every media message.
    const quint32 handle = 0;
    const QString xml =
        QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<body>\n"
                       "<Preview version=\"1.1\">\n"
                       "<channelId>%1</channelId>\n"
                       "<handle>%2</handle>\n"
                       "<streamType>%3</streamType>\n"
                       "</Preview>\n</body>\n")
            .arg(channel)
            .arg(handle)
            .arg(mainStream ? QStringLiteral("mainStream")
                            : QStringLiteral("subStream"));

    // Under AES the request must be encrypted too: sent XOR'd it is refused
    // with status 400 and no video follows.
    const QByteArray encrypted = encryptXml(xml);
    m_socket->write(modernHeader(kVideo, encrypted.size()) + encrypted);
    m_socket->flush();

    // Not waitForBytesWritten(): flush() usually gets everything out, and the
    // call then returns false because there is nothing left to wait for. Taking
    // that as failure reported a working request as broken.
    while (m_socket->bytesToWrite() > 0) {
        if (!m_socket->waitForBytesWritten(TestTime::scaled(kTimeoutMs))) {
            m_error = QStringLiteral("could not send the video request: %1")
                          .arg(m_socket->errorString());
            return false;
        }
    }
    return m_socket->state() == QAbstractSocket::ConnectedState;
}

QString baichuan::timeXml(const QString &name, const QDateTime &when)
{
    const QDate d = when.date();
    const QTime t = when.time();
    return QStringLiteral("<%1>\n<year>%2</year>\n<month>%3</month>\n<day>%4</day>\n"
                          "<hour>%5</hour>\n<minute>%6</minute>\n<second>%7</second>\n</%1>\n")
        .arg(name).arg(d.year()).arg(d.month()).arg(d.day())
        .arg(t.hour()).arg(t.minute()).arg(t.second());
}

bool BaichuanClient::requestRecording(int channel, bool mainStream, const QDateTime &from,
                                      const QDateTime &to, qint64 *size)
{
    // By time rather than by name, following reolink_aio (MIT, see LICENSE):
    // the camera answers with the size, then sends the same container as live
    // video, and a last empty message with status 300.
    int status = -1;
    const QString reply = request(
        kRecording,
        QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<body>\n"
                       "<FileInfoList version=\"1.1\">\n<FileInfo>\n"
                       "<logicChnBitmap>255</logicChnBitmap>\n<channelId>%1</channelId>\n"
                       "<supportSub>%2</supportSub>\n<streamType>%3</streamType>\n")
                .arg(channel).arg(mainStream ? 0 : 1)
                .arg(mainStream ? QStringLiteral("mainStream") : QStringLiteral("subStream")) +
            baichuan::timeXml(QStringLiteral("startTime"), from) +
            baichuan::timeXml(QStringLiteral("endTime"), to) +
            QStringLiteral("</FileInfo>\n</FileInfoList>\n</body>\n"),
        {}, &status);
    if (status != 200)
        return false;
    if (size)
        *size = (xml::text(reply, QStringLiteral("sizeH")).toLongLong() << 32) +
                xml::text(reply, QStringLiteral("sizeL")).toLongLong();
    m_mediaType = kRecording;
    m_mediaEnded = false;
    return true;
}

bool BaichuanClient::readMediaChunk(QByteArray &media, int timeoutMs)
{
    BcHeader header;
    QByteArray body;
    if (!m_socket)
        return false;

    // Media messages arrive continuously once video has been requested, so a
    // timeout here means the camera has stopped sending rather than that it is
    // still thinking about the request.
    if (!readMessage(header, body, timeoutMs))
        return false;

    if (onMessage)
        onMessage(header);

    if (header.msgType != m_mediaType)
        return true;   // status replies and keep-alives share the connection
    if (m_mediaType == kRecording && header.status() != 200) {
        m_mediaEnded = header.status() == 300;
        if (!m_mediaEnded)
            m_error = QStringLiteral("the recording ended with status %1").arg(header.status());
        return m_mediaEnded;
    }

    // The first `payloadOffset` bytes are an XML preamble, not media. The
    // camera puts one in front of the very first video message, and under AES
    // in front of most of the others too; feeding it to the container parser
    // produced an unrecognised block before every stream started.
    QString preamble;
    if (header.payloadOffset > 0 &&
        header.payloadOffset < quint32(body.size())) {
        preamble = bodyText(header, body.left(int(header.payloadOffset)));
        body = body.mid(int(header.payloadOffset));
    }

    // Media bodies are not obfuscated under XOR: it applies to the XML control
    // messages only. Under AES the camera encrypts the start of some messages
    // and says how much in the preamble, <encryptLen>; the rest of that
    // message, and every message without a preamble, is plain. On an E1 Pro
    // that is the first 1024 bytes of a key frame, the whole of a short
    // predicted frame or audio block, and nothing of the stream info.
    if (m_aes && !preamble.isEmpty()) {
        const int encrypted =
            xml::text(preamble, QStringLiteral("encryptLen")).toInt();
        if (encrypted > 0 && encrypted <= body.size()) {
            body.replace(0, encrypted,
                         m_aes->decrypt(body.left(encrypted),
                                        QByteArray::fromRawData(kAesIv, 16)));
        }
    }

    media += body;
    return true;
}

QString BaichuanClient::request(quint32 msgType, const QString &body,
                                const QString &extension, int *status)
{
    if (status)
        *status = -1;
    if (!m_socket || m_socket->state() != QAbstractSocket::ConnectedState) {
        m_error = QStringLiteral("not connected");
        return {};
    }

    // A handle of our own, so the answer can be told from anything else the
    // camera chooses to send on the same connection meanwhile.
    const quint16 handle = send(msgType, body, extension);

    for (;;) {
        BcHeader header;
        QByteArray reply;
        if (!readMessage(header, reply))
            return {};
        if (header.msgType != msgType || header.handle != handle) {
            if (onPush) {
                if (header.payloadOffset > 0 && header.payloadOffset <= quint32(reply.size()))
                    reply = reply.mid(int(header.payloadOffset));
                onPush(header, bodyText(header, reply));
            }
            continue;
        }
        if (status)
            *status = header.status();
        if (header.status() != 200) {
            m_error = QStringLiteral("message %1 answered with status %2")
                          .arg(msgType).arg(header.status());
            return {};
        }
        if (header.payloadOffset > 0 && header.payloadOffset <= quint32(reply.size()))
            reply = reply.mid(int(header.payloadOffset));
        return bodyText(header, reply);
    }
}

quint16 BaichuanClient::send(quint32 msgType, const QString &body,
                             const QString &extension, quint8 channelByte)
{
    if (!m_socket)
        return 0;
    // Extension and body are encrypted separately, each from the start of the
    // keystream, and the header says where one ends: that is the payload
    // offset, here the length of the encrypted extension.
    const QByteArray ext =
        extension.isEmpty() ? QByteArray() : encryptXml(extension, channelByte);
    const QByteArray payload =
        body.isEmpty() ? QByteArray() : encryptXml(body, channelByte);
    const quint16 handle = ++m_handle;
    m_socket->write(modernHeader(msgType, ext.size() + payload.size(),
                                 channelByte, quint32(ext.size()), handle) +
                    ext + payload);
    m_socket->flush();
    return handle;
}

bool BaichuanClient::readText(BcHeader &header, QString &text, int timeoutMs)
{
    text.clear();
    QByteArray body;
    if (!readMessage(header, body, timeoutMs))
        return false;
    if (header.payloadOffset > 0 && header.payloadOffset <= quint32(body.size()))
        body = body.mid(int(header.payloadOffset));
    text = bodyText(header, body);
    return true;
}

bool BaichuanClient::pollText(BcHeader &header, QString &text)
{
    if (!m_socket)
        return false;
    // Only a whole header is a message under way. Once one is, the rest of it
    // is waited for: giving up half-way through a body would leave the next
    // read in the middle of it.
    if (m_socket->bytesAvailable() < 20)
        m_socket->waitForReadyRead(0);
    if (m_socket->bytesAvailable() < 20)
        return false;
    return readText(header, text, kTimeoutMs);
}

bool BaichuanClient::isConnected() const
{
    return m_socket && m_socket->state() == QAbstractSocket::ConnectedState;
}

bool BaichuanClient::subscribeAlarms()
{
    if (!isConnected()) {
        m_error = QStringLiteral("not connected");
        return false;
    }
    // No body, and no answer waited for here: the answer and the first alarm
    // arrive together, and whoever reads this connection takes both.
    send(kAlarmSubscribe, {}, {}, kPushChannel);
    return true;
}

void BaichuanClient::setUploadLimits(int pieceMs, int totalMs)
{
    uploadLimits() = {pieceMs, totalMs};
}

bool BaichuanClient::uploadFirmware(const QString &fileName, const QByteArray &pak,
                                    const std::function<void(qint64, qint64)> &progress)
{
    if (!m_socket || m_socket->state() != QAbstractSocket::ConnectedState) {
        m_error = QStringLiteral("not connected");
        return false;
    }

    // One handle for the whole file: that is how the camera knows the pieces
    // belong to the announcement.
    const quint16 handle = ++m_handle;
    const UploadLimits limits = uploadLimits();
    const QDeadlineTimer whole(limits.totalMs);
    const auto answered = [&](const char *what) {
        // Counted from when the piece went out, not from the last message:
        // a camera that sends an alarm every few seconds and never answers
        // used to keep this waiting for ever.
        const QDeadlineTimer piece(limits.pieceMs);
        for (;;) {
            const qint64 left = qMin(piece.remainingTime(), whole.remainingTime());
            if (left <= 0) {
                m_error = QStringLiteral("no answer to the %1 in time")
                              .arg(QLatin1String(what));
                return false;
            }
            BcHeader header;
            QByteArray reply;
            if (!readMessage(header, reply, int(left))) {
                // Said as what it is, when it was one of these limits that ran
                // out rather than the connection that failed. The read was
                // given exactly what was left of them, and a read that merely
                // timed out leaves the connection open; asking the clocks
                // instead could land a hair before they agree it has expired.
                if (isConnected())
                    m_error = QStringLiteral("no answer to the %1 in time")
                                  .arg(QLatin1String(what));
                return false;
            }
            if (header.msgType != kUpgradeFile || header.handle != handle) {
                // An alarm while the file goes over is still an alarm. It was
                // dropped here, so motion during an upload went unheard.
                if (onPush) {
                    if (header.payloadOffset > 0 && header.payloadOffset <= quint32(reply.size()))
                        reply = reply.mid(int(header.payloadOffset));
                    onPush(header, bodyText(header, reply));
                }
                continue;
            }
            if (header.status() != 200) {
                m_error = QStringLiteral("the camera refused the %1 with status %2")
                              .arg(QLatin1String(what)).arg(header.status());
                return false;
            }
            return true;
        }
    };

    const QByteArray info = encryptXml(
        QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<body>\n"
                       "<ConfigFileInfo version=\"1.1\">\n"
                       "<fileName>%1</fileName>\n<fileSize>%2</fileSize>\n"
                       "<updateParameter>0</updateParameter>\n"
                       "<channelBits>0</channelBits>\n"
                       "</ConfigFileInfo>\n</body>\n")
            .arg(fileName.toHtmlEscaped())
            .arg(pak.size()));
    m_socket->write(modernHeader(kUpgradeFile, info.size(), 0, 0, handle) + info);
    m_socket->flush();
    if (!answered("file announcement"))
        return false;

    const QByteArray ext = encryptXml(
        QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n"
                       "<Extension version=\"1.1\">\n<binaryData>1</binaryData>\n"
                       "</Extension>\n"));
    const qsizetype pieceBytes = kMaxMessageBytes - 24 - ext.size();
    for (qsizetype sent = 0; sent < pak.size();) {
        const QByteArray piece = pak.mid(sent, pieceBytes);
        m_socket->write(modernHeader(kUpgradeFile, quint32(ext.size() + piece.size()), 0,
                                     quint32(ext.size()), handle) +
                        ext + piece);
        m_socket->flush();
        if (!answered("firmware"))
            return false;
        sent += piece.size();
        if (progress)
            progress(sent, pak.size());
    }
    return true;
}

void BaichuanClient::close()
{
    if (!m_socket)
        return;
    if (m_socket->state() == QAbstractSocket::ConnectedState) {
        m_socket->write(modernHeader(kLogout, 0));
        m_socket->flush();
        m_socket->waitForBytesWritten(1000);
    }
    m_socket->disconnectFromHost();
    delete m_socket;
    m_socket = nullptr;
}

QString BaichuanClient::field(const QString &name) const
{
    return xml::text(m_deviceInfo, name);
}

} // namespace leolink
