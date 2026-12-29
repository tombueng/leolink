#include "BaichuanRecording.h"

#include <atomic>
#include <cstring>

#include <QCoreApplication>
#include <QThread>

#include "Log.h"

namespace leolink {

// ── the file ────────────────────────────────────────────────────────────────

RecordingMuxer::RecordingMuxer()
{
    m_parser.onVideo = [this](const QByteArray &nalUnits, bool keyFrame, qint64 ptsUs) {
        picture(nalUnits, keyFrame, ptsUs);
    };
    m_parser.onAudio = [this](const QByteArray &adts) { sound(adts); };
}

QByteArray RecordingMuxer::feed(const QByteArray &media)
{
    m_parser.feed(media);
    return std::exchange(m_out, {});
}

QByteArray RecordingMuxer::finish()
{
    m_settled = true;
    for (const Held &held : std::exchange(m_held, {}))
        m_out += m_muxer.frame(held.data, held.keyFrame, held.ptsUs);
    return std::exchange(m_out, {});
}

void RecordingMuxer::picture(const QByteArray &nalUnits, bool keyFrame, qint64 ptsUs)
{
    if (m_pictures == 0 && !keyFrame)
        return;   // nothing to build it on
    ++m_pictures;
    m_pictureUs = ptsUs;
    m_muxer.setCodec(m_parser.videoCodec());
    if (m_settled) {
        m_out += m_muxer.frame(nalUnits, keyFrame, ptsUs);
        return;
    }
    // Sound, if there is any, comes right after the first picture.
    m_held.append({nalUnits, keyFrame, ptsUs});
    if (m_held.size() >= 30)
        m_out += finish();
}

void RecordingMuxer::sound(const QByteArray &adts)
{
    static constexpr int kRates[] = {96000, 88200, 64000, 48000, 44100, 32000, 24000,
                                     22050, 16000, 12000, 11025, 8000,  7350};
    if (m_pictures == 0)
        return;
    // How long it lasts: 1024 samples for each frame in it. Each says its own
    // length and rate; the camera gives sound no time of its own.
    qint64 lastsUs = 0;
    qsizetype whole = 0;
    for (qsizetype at = 0; at + 7 <= adts.size();) {
        const auto byte = [&](qsizetype i) { return quint8(adts.at(at + i)); };
        const int rate = (byte(2) >> 2) & 0x0f;
        const int length = ((byte(3) & 0x03) << 11) | (byte(4) << 3) | (byte(5) >> 5);
        if (byte(0) != 0xff || (byte(1) & 0xf0) != 0xf0 || rate >= int(std::size(kRates)) ||
            length < 7 || at + length > adts.size())
            break;
        lastsUs += qint64(1024) * 1000000 / kRates[rate];
        at += length;
        whole = at;
    }
    if (lastsUs == 0)
        return;   // not AAC

    if (!m_settled) {
        m_muxer.setAudio(true);
        m_out += finish();
        m_soundUs = m_pictureUs;
    } else if (!m_muxer.hasAudio()) {
        return;   // the file has said that there is none
    }
    // Counted on, so that it runs without a seam; but a gap in the recording
    // is one in the sound too. Never back: pictures may be far apart, with the
    // sound going on between them.
    if (m_pictureUs - m_soundUs > 500000)
        m_soundUs = m_pictureUs;
    m_out += m_muxer.audio(adts.first(whole), m_soundUs);
    m_soundUs += lastsUs;
}

// ── the connection ──────────────────────────────────────────────────────────

class BaichuanRecording::Worker : public QThread {
    Q_OBJECT

public:
    Worker(CameraConfig camera, QString secret, Recording recording)
        : m_camera(std::move(camera)), m_secret(std::move(secret)),
          m_recording(std::move(recording))
    {
    }

    std::atomic_bool stop{false};

signals:
    /// `media` is what of the recording has arrived, in the camera's bytes.
    void arrived(const QByteArray &file, qint64 media, qint64 size);
    void over(const QString &error);

protected:
    void run() override
    {
        const QString error = fetch();
        if (!stop)
            emit over(error);
    }

private:
    QString fetch()
    {
        BaichuanClient client(m_camera.host, m_camera.user, m_secret, quint16(m_camera.baichuanPort));
        client.setStopFlag(&stop, BaichuanClient::StopScope::ReadsAndConnecting);
        if (!client.login())
            return client.lastError();
        qint64 size = 0;
        if (!client.requestRecording(m_camera.channel, m_recording.streamType != QLatin1String("sub"),
                                     m_recording.start, m_recording.end, &size))
            return client.lastError();

        RecordingMuxer muxer;
        qint64 media = 0;
        QByteArray file;
        while (!stop && !client.mediaEnded()) {
            QByteArray chunk;
            if (!client.readMediaChunk(chunk))
                return client.lastError().isEmpty() ? tr("The camera stopped sending.")
                                                    : client.lastError();
            media += chunk.size();
            file += muxer.feed(chunk);
            // Not each few hundred bytes for themselves.
            if (file.size() > 256 * 1024)
                emit arrived(std::exchange(file, {}), media, size);
        }
        file += muxer.finish();
        if (muxer.pictures() == 0)
            return tr("The camera sent nothing of this recording.");
        emit arrived(file, media, size);
        return {};
    }

    CameraConfig m_camera;
    QString m_secret;
    Recording m_recording;
};

BaichuanRecording::BaichuanRecording(const CameraConfig &camera, const QString &secret,
                                     const Recording &recording, QObject *parent)
    : QNetworkReply(parent), m_worker(new Worker(camera, secret, recording))
{
    open(QIODevice::ReadOnly | QIODevice::Unbuffered);
    connect(m_worker, &Worker::arrived, this,
            [this](const QByteArray &file, qint64 media, qint64 size) {
        m_buffer += file;
        emit downloadProgress(size > 0 ? qMin(media, size) : media, size > 0 ? size : -1);
        if (m_worker)   // not aborted by whoever heard that
            emit readyRead();
    });
    connect(m_worker, &Worker::over, this, [this, label = camera.label()](const QString &error) {
        if (!error.isEmpty())
            LEO_WARN(Baichuan, label, QStringLiteral("Recording not fetched: %1").arg(error));
        end(error.isEmpty() ? NoError : UnknownNetworkError, error);
    });
    connect(m_worker, &QThread::finished, m_worker, &QObject::deleteLater);
    // It must not outlast the application's own data.
    connect(qApp, &QCoreApplication::aboutToQuit, m_worker, [worker = m_worker] {
        worker->stop = true;
        worker->wait();
    });
    m_worker->start();
}

BaichuanRecording::~BaichuanRecording()
{
    letGo();
}

void BaichuanRecording::letGo()
{
    if (!m_worker)
        return;
    m_worker->disconnect(this);
    m_worker->stop = true;
    m_worker = nullptr;
}

void BaichuanRecording::abort()
{
    if (m_worker)
        end(OperationCanceledError, tr("Cancelled."));
}

void BaichuanRecording::end(NetworkError error, const QString &why)
{
    letGo();
    if (error != NoError)
        setError(error, why);
    setFinished(true);
    if (error != NoError)
        emit errorOccurred(error);
    emit finished();
}

qint64 BaichuanRecording::bytesAvailable() const
{
    return m_buffer.size() + QNetworkReply::bytesAvailable();
}

qint64 BaichuanRecording::readData(char *data, qint64 size)
{
    if (m_buffer.isEmpty())
        return isFinished() ? -1 : 0;
    const qint64 n = qMin(size, qint64(m_buffer.size()));
    std::memcpy(data, m_buffer.constData(), size_t(n));
    m_buffer.remove(0, n);
    return n;
}

} // namespace leolink

#include "BaichuanRecording.moc"
