// Shared handling for the ffmpeg helpers leolink starts.
#pragma once

#include <csignal>

#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QString>
#include <QStringList>
#include <QUrl>

#include "OldFfmpegRelay.h"

#ifdef Q_OS_LINUX
#include <sys/prctl.h>
#endif

namespace leolink {

/// Ties a child process's life to this one.
///
/// leolink runs ffmpeg for recording and for both detectors. Qt does not kill
/// child processes when the parent goes away, so a crash — or a plain `kill` —
/// used to leave them running. Each orphan keeps holding an RTSP session, and
/// these cameras allow only a handful: after a few restarts the picture starts
/// stalling and breaking into green blocks, with nothing in the application to
/// suggest why.
///
/// PR_SET_PDEATHSIG has the kernel send SIGKILL to the child the moment the
/// parent dies, whatever the parent died of. Linux only; elsewhere the ordinary
/// destructors remain the only cleanup, which is correct for a clean exit.
inline void dieWithParent(QProcess *process)
{
#ifdef Q_OS_LINUX
    process->setChildProcessModifier([] {
        ::prctl(PR_SET_PDEATHSIG, SIGKILL);
        // Between fork and prctl the parent may already have gone; that window
        // would leave exactly the orphan this is meant to prevent.
        if (::getppid() == 1)
            ::raise(SIGKILL);
    });
#else
    Q_UNUSED(process)
#endif
}

/// The ffmpeg on the path, or nothing.
inline QString ffmpegPath()
{
    static const QString path = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    return path;
}

/// `-rtsp_transport tcp`, but only where it means anything.
///
/// UDP loses packets, and a recording with holes is worse than a slightly
/// later one, so RTSP is always asked to run over TCP. The option belongs to
/// ffmpeg's RTSP demuxer alone, though: handed a camera on HTTP-FLV, a custom
/// URL or a local file, ffmpeg answers "Option rtsp_transport not found" and
/// exits before reading a single frame. Passing it unconditionally is why
/// recording and both detectors did nothing at all on those cameras.
inline QStringList rtspTransportArgs(const QString &url)
{
    if (!url.startsWith(QLatin1String("rtsp"), Qt::CaseInsensitive))
        return {};
    return {QStringLiteral("-rtsp_transport"), QStringLiteral("tcp")};
}

/// The major version of the ffmpeg on the path, asked once; 0 when it could
/// not be told. A build from git ("N-…") is taken for a recent one.
inline int ffmpegMajorVersion()
{
    static const int major = [] {
        const QString ffmpeg = ffmpegPath();
        if (ffmpeg.isEmpty())
            return 0;
        QProcess process;
        process.start(ffmpeg, {QStringLiteral("-hide_banner"), QStringLiteral("-version")});
        if (!process.waitForFinished(3000)) {
            process.kill();
            process.waitForFinished(1000);
            return 0;
        }
        const QString first = QString::fromUtf8(process.readAllStandardOutput()).section('\n', 0, 0);
        static const QRegularExpression version(QStringLiteral("version n?(\\d+)\\.|version N-"));
        const QRegularExpressionMatch m = version.match(first);
        if (!m.hasMatch())
            return 0;
        return m.captured(1).isEmpty() ? 99 : m.captured(1).toInt();
    }();
    return major;
}

/// How long ffmpeg may wait on a camera for anything at all, in seconds.
inline int &ioTimeoutSeconds()
{
    static int seconds = 15;
    return seconds;
}

/// A time limit on every network read ffmpeg makes from the camera.
///
/// ffmpeg has none by default. A camera that loses power or Wi-Fi leaves the
/// connection half open, with nothing to close it, and ffmpeg then waits in
/// its read for ever: a continuous archive that has silently stopped, and
/// detection that has gone dead, while leolink still shows them running. With
/// a limit ffmpeg ends, and the restart that follows its end takes over.
///
/// RTSP takes the limit as -timeout from ffmpeg 5 on; in 4.x that option
/// meant something else entirely — wait for a camera to connect *to us* — and
/// the limit was -stimeout. Over HTTP-FLV it is -rw_timeout. All in
/// microseconds. A version that could not be told gets no RTSP limit rather
/// than a wrong one. The loopback relay of a Baichuan stream gets none: it has
/// its own read timeout on the camera, and may rightly be silent for minutes
/// while it waits out a login back-off.
inline QStringList ioTimeoutArgs(const QString &url, int ffmpegMajor)
{
    const QString micro = QString::number(qint64(ioTimeoutSeconds()) * 1000000);
    if (url.startsWith(QLatin1String("rtsp"), Qt::CaseInsensitive)) {
        if (ffmpegMajor >= 5)
            return {QStringLiteral("-timeout"), micro};
        if (ffmpegMajor == 4)
            return {QStringLiteral("-stimeout"), micro};
        return {};
    }
    if (url.startsWith(QLatin1String("http"), Qt::CaseInsensitive) ||
        url.startsWith(QLatin1String("tcp:"), Qt::CaseInsensitive)) {
        // The Baichuan relay is a local port, not a camera. It is silent
        // while it waits out a login back-off of up to five minutes, and it
        // reports an ending itself; a read limit here would restart every
        // recorder and detector against it for as long as that lasted.
        if (url.startsWith(QLatin1String("tcp://127.0.0.1:"), Qt::CaseInsensitive))
            return {};
        return {QStringLiteral("-rw_timeout"), micro};
    }
    return {};
}

inline QStringList ioTimeoutArgs(const QString &url)
{
    return ioTimeoutArgs(url, ffmpegMajorVersion());
}

/// UDP, RTP and SRT without a login or passphrase hold nothing to hide. They
/// go to ffmpeg as they are: through its list it would not correct a jump of
/// their clock.
inline bool openDatagram(const QString &url)
{
    static const QRegularExpression datagram(
        QStringLiteral("^(udp|rtp|srt)://"), QRegularExpression::CaseInsensitiveOption);
    return datagram.match(url).hasMatch() && QUrl(url).userInfo().remove(u':').isEmpty() &&
           !url.contains(QLatin1String("pass"), Qt::CaseInsensitive) &&
           !url.contains(QLatin1String("streamid="), Qt::CaseInsensitive);
}

/// Whether an address may stand on a command line, where any user of the
/// computer can read it: leolink's own loopback relay, local files, and
/// openDatagram().
/// Anything on a network may carry a password or a token, in forms of its
/// maker's choosing, so none is guessed at.
inline bool mayBeSeen(const QString &url)
{
    return url.startsWith(QLatin1String("tcp://127.0.0.1:")) ||
           url.startsWith(QLatin1String("file:"), Qt::CaseInsensitive) ||
           !url.contains(QLatin1String("://")) || openDatagram(url);
}

/// How to hand ffmpeg a camera's address.
struct FfmpegInput {
    QStringList args;      ///< up to and including -i
    QByteArray script;     ///< for ffmpeg's stdin, holding the address
};

/// A camera's address goes to ffmpeg's stdin, as a one-line list for its
/// concat demuxer. From ffmpeg 5 on the list carries the input options too.
/// Before that it cannot, and the camera is reached through an OldFfmpegRelay,
/// which lives and ends with `owner` and sees to both.
inline FfmpegInput ffmpegInput(const QString &url, int ffmpegMajor, QObject *owner)
{
    const QStringList options =
        rtspTransportArgs(url) + ioTimeoutArgs(url, ffmpegMajor);
    FfmpegInput input;
    if (mayBeSeen(url)) {
        input.args = options + QStringList{QStringLiteral("-i"), url};
        return input;
    }

    QString address = url;
    address.remove(QLatin1Char('\r')).remove(QLatin1Char('\n'));
    const bool carries = ffmpegMajor >= 5;
    const QUrl camera(address);
    if (!carries && OldFfmpegRelay::carries(camera))
        address = (new OldFfmpegRelay(camera, ioTimeoutSeconds() * 1000, owner))->url();
    address.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    QString script = QStringLiteral("ffconcat version 1.0\nfile '%1'\n").arg(address);
    if (carries) {
        for (int i = 0; i + 1 < options.size(); i += 2)
            script += QStringLiteral("option %1 %2\n").arg(options.at(i).mid(1),
                                                          options.at(i + 1));
    }
    input.script = script.toUtf8();
    // No "file": nothing a camera sends may make ffmpeg read this disk.
    input.args = {QStringLiteral("-protocol_whitelist"),
                  QStringLiteral("pipe,fd,crypto,tcp,tls,udp,rtp,rtsp,rtsps,http,"
                                 "https,httpproxy,rtmp,rtmps,rtmpt,rtmpts,rtmpe,rtmpte,"
                                 "srt,srtp,rist,sctp,udplite,unix,ftp,sftp,mmsh,mmst,"
                                 "smb,gopher,gophers,amqp,zmq"),
                  QStringLiteral("-f"), QStringLiteral("concat"),
                  QStringLiteral("-safe"), QStringLiteral("0"),
                  QStringLiteral("-i"), QStringLiteral("pipe:0")};
    return input;
}

inline FfmpegInput ffmpegInput(const QString &url, QObject *owner)
{
    return ffmpegInput(url, ffmpegMajorVersion(), owner);
}

/// Hands a started ffmpeg its address.
inline void feed(QProcess *process, const FfmpegInput &input)
{
    if (input.script.isEmpty())
        return;
    process->write(input.script);
    process->closeWriteChannel();
}

} // namespace leolink
