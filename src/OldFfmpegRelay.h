// Gives an ffmpeg before 5 what its address list cannot ask for.
#pragma once

#include <QString>
#include <QThread>
#include <QUrl>

class QSemaphore;

namespace leolink {

/// A loopback door to one camera address, for ffmpeg before 5.
///
/// Such an ffmpeg takes no options in the list it reads an address from (see
/// ffmpegInput()), so it would fetch RTSP over UDP and wait for ever on a
/// camera that went quiet. This refuses its UDP request the way a server
/// does, so that it asks again for TCP, and it closes the connection once the
/// camera has been silent too long, which ffmpeg takes as the end of the
/// stream and finishes its file. It holds no password: whoever else connects
/// must log in to the camera themselves.
class OldFfmpegRelay : public QThread {
    Q_OBJECT

public:
    OldFfmpegRelay(const QUrl &camera, int quietMs, QObject *parent);
    ~OldFfmpegRelay() override;

    /// Whether an address of this kind goes over one TCP connection per
    /// request, which is what can be passed on.
    static bool carries(const QUrl &camera);
    /// The camera's address with the loopback door in place of the camera.
    QString url() const;

protected:
    void run() override;

private:
    const QUrl m_camera;
    const int m_quietMs;
    quint16 m_port{0};
    QSemaphore *m_listening;
};

} // namespace leolink
