#include "AudioDetector.h"
#include "TestTime.h"

#include "Log.h"

#include <cmath>

#include <QProcess>
#include <QTimer>
#include <QStandardPaths>

#include "ProcessUtil.h"

#include "Config.h"

namespace leolink {

namespace {

constexpr int kSampleRate = 8000;
constexpr int kWindowMs = 250;
/// 16-bit mono, so two bytes a sample.
constexpr int kWindowBytes = kSampleRate * kWindowMs / 1000 * 2;
constexpr double kSilenceDb = -100.0;
/// Loud windows in a row before it counts as sound: half a second. One
/// window alone — a door, a cough, a click in the stream — set off a whole
/// event before, recording, actions and all; motion detection has always
/// asked for more than one frame.
constexpr int kLoudWindowsToStart = 2;
/// Quiet windows after a start before the detector says there is no sound.
constexpr int kQuietWindowsToReport = 4;

constexpr int kRestartMs = 10000;

QString ffmpegPath()
{
    static const QString path =
        QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    return path;
}

} // namespace

AudioDetector::AudioDetector(QObject *parent) : QObject(parent)
{
    m_restart = new QTimer(this);
    m_restart->setSingleShot(true);
    m_restart->setInterval(TestTime::scaled(kRestartMs));
    connect(m_restart, &QTimer::timeout, this, [this] {
        const auto startAgain = m_startAgain;   // start() replaces m_startAgain
        m_restarting = true;
        startAgain();
        m_restarting = false;
    });
}

AudioDetector::~AudioDetector()
{
    stop();
}

bool AudioDetector::available()
{
    return !ffmpegPath().isEmpty();
}

bool AudioDetector::isRunning() const
{
    return m_process && m_process->state() != QProcess::NotRunning;
}

void AudioDetector::start(const CameraConfig &camera, double thresholdDb,
                          int holdSeconds)
{
    stop();
    m_startAgain = [this, camera, thresholdDb, holdSeconds] {
        start(camera, thresholdDb, holdSeconds);
    };

    const QString ffmpeg = ffmpegPath();
    if (ffmpeg.isEmpty()) {
        emit failed(tr("ffmpeg is not installed, so sound detection is "
                       "unavailable."));
        return;
    }

    m_thresholdDb = qBound(-90.0, thresholdDb, 0.0);
    m_holdWindows = qMax(1, holdSeconds * 1000 / kWindowMs);
    m_quietWindows = 0;
    m_loudWindows = 0;
    m_active = false;
    m_reported = false;
    m_quietSinceStart = 0;
    m_levelDb = kSilenceDb;
    m_buffer.clear();

    CameraConfig analysis = camera;
    if (analysis.transport != QLatin1String("custom"))
        analysis.stream = QStringLiteral("sub");
    const QString url = analysis.streamUrl();
    if (url.isEmpty()) {
        if (m_restarting)
            m_restart->start();
        else
            emit failed(tr("No stream address for %1.").arg(camera.label()));
        return;
    }

    m_stopping = false;
    m_label = camera.label();
    m_process = new QProcess(this);
    dieWithParent(m_process);
    QStringList args{
        QStringLiteral("-nostdin"),
        QStringLiteral("-loglevel"), QStringLiteral("error"),
    };
    const FfmpegInput input = ffmpegInput(url, m_process);
    args += input.args;
    args += QStringList{
        QStringLiteral("-vn"),
        QStringLiteral("-ac"), QStringLiteral("1"),
        QStringLiteral("-ar"), QString::number(kSampleRate),
        QStringLiteral("-f"), QStringLiteral("s16le"),
        QStringLiteral("-"),
    };

    connect(m_process, &QProcess::readyReadStandardOutput,
            this, &AudioDetector::consume);
    connect(m_process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            this, [this, process = m_process](int code, QProcess::ExitStatus) {
                onExited(process, code);
            });
    connect(m_process, &QProcess::errorOccurred, this, [this] {
        if (m_stopping)
            return;   // we killed it; that is not a fault
        const QString reason = m_process ? m_process->errorString() : QString();
        LEO_WARN(Motion, m_label, QStringLiteral("ffmpeg failed: %1").arg(reason));
        emit failed(tr("Sound detection stopped: %1").arg(reason));
    });

    m_process->start(ffmpeg, args);
    if (!m_process->waitForStarted(5000)) {
        emit failed(tr("Could not start ffmpeg for sound detection."));
        m_process->deleteLater();
        m_process = nullptr;
        if (m_restarting)
            m_restart->start();
        return;
    }
    feed(m_process, input);
}

void AudioDetector::onExited(QProcess *process, int exitCode)
{
    if (m_stopping || process != m_process)
        return;
    LEO_WARN(Motion, m_label,
             QStringLiteral("ffmpeg exited (%1), trying again").arg(exitCode));
    process->deleteLater();
    m_process = nullptr;
    // A loud moment before the stream broke and one after it are not two in
    // a row.
    m_loudWindows = 0;
    m_buffer.clear();
    if (m_active) {
        m_active = false;
        emit soundChanged(false);
    }
    m_restart->start();
}

void AudioDetector::stop()
{
    m_stopping = true;
    m_restart->stop();
    if (!m_process)
        return;
    m_process->kill();
    m_process->waitForFinished(2000);
    m_process->deleteLater();
    m_process = nullptr;

    if (m_active) {
        m_active = false;
        emit soundChanged(false);
    }
}

void AudioDetector::consume()
{
    if (!m_process)
        return;

    m_buffer += m_process->readAllStandardOutput();
    while (m_buffer.size() >= kWindowBytes) {
        analyse(m_buffer.left(kWindowBytes));
        m_buffer.remove(0, kWindowBytes);
    }
    if (m_buffer.size() > kWindowBytes * 8)
        m_buffer.clear();   // never let a backlog build up
}

void AudioDetector::analyse(const QByteArray &window)
{
    const auto *samples = reinterpret_cast<const qint16 *>(window.constData());
    const int count = window.size() / 2;
    if (count == 0)
        return;

    // Root mean square, then to dBFS against a full-scale 16-bit sample.
    // RMS rather than peak: a single sharp click should not read the same as a
    // sustained noise.
    double sum = 0.0;
    for (int i = 0; i < count; ++i) {
        const double s = samples[i] / 32768.0;
        sum += s * s;
    }
    const double rms = std::sqrt(sum / count);
    m_levelDb = rms > 0.0 ? 20.0 * std::log10(rms) : kSilenceDb;
    emit levelChanged(m_levelDb);

    if (m_levelDb >= m_thresholdDb) {
        m_quietWindows = 0;
        m_quietSinceStart = 0;
        if (!m_active && ++m_loudWindows >= kLoudWindowsToStart) {
            m_active = true;
            m_reported = true;
            emit soundChanged(true);
        }
    } else if (!m_active) {
        m_loudWindows = 0;   // in a row, or not at all
        // A second of quiet after starting: say so, once.
        if (!m_reported && ++m_quietSinceStart >= kQuietWindowsToReport) {
            m_reported = true;
            emit soundChanged(false);
        }
    } else if (++m_quietWindows >= m_holdWindows) {
        m_active = false;
        m_loudWindows = 0;
        emit soundChanged(false);
    }
}

} // namespace leolink
