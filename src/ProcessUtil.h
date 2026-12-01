// Shared handling for the ffmpeg helpers leolink starts.
#pragma once

#include <csignal>

#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QString>
#include <QStringList>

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
        const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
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

} // namespace leolink
