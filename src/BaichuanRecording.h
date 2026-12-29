// A recording from the camera's card, fetched over Baichuan.
#pragma once

#include <QByteArray>
#include <QList>
#include <QNetworkReply>
#include <QPointer>

#include "Baichuan.h"
#include "Config.h"
#include "ReolinkClient.h"
#include "TsMuxer.h"

namespace leolink {

/// Turns what the camera sends of a recording, its own container, into an MPEG
/// transport stream with picture and sound: a file any player opens.
class RecordingMuxer {
public:
    RecordingMuxer();

    /// Takes what arrived and gives back what is finished of the file.
    QByteArray feed(const QByteArray &media);
    /// What was still held back.
    QByteArray finish();
    /// How many pictures there were.
    int pictures() const { return m_pictures; }

private:
    void picture(const QByteArray &nalUnits, bool keyFrame, qint64 ptsUs);
    void sound(const QByteArray &adts);

    struct Held {
        QByteArray data;
        bool keyFrame;
        qint64 ptsUs;
    };

    BcMediaParser m_parser;
    TsMuxer m_muxer;
    QByteArray m_out;
    /// The first pictures, until it is known whether there is sound: the
    /// file's first table has to say so.
    QList<Held> m_held;
    bool m_settled{false};
    int m_pictures{0};
    qint64 m_pictureUs{0};   ///< the last picture's time
    qint64 m_soundUs{0};     ///< when the next sound is due
};

/// Fetches one recording, by its beginning and end.
///
/// It is a QNetworkReply so that whoever fetches from a card need not care
/// which way: it is saved, followed and aborted like a download over HTTP. On
/// a connection of its own, on a thread of its own, both gone as soon as it is
/// over: the camera's few sessions are needed for other things, and the shared
/// one (BaichuanApi) would hear no alarms meanwhile.
class BaichuanRecording : public QNetworkReply {
    Q_OBJECT

public:
    /// `secret` is the camera's password, already resolved.
    BaichuanRecording(const CameraConfig &camera, const QString &secret,
                      const Recording &recording, QObject *parent = nullptr);
    ~BaichuanRecording() override;

    void abort() override;
    qint64 bytesAvailable() const override;
    bool isSequential() const override { return true; }

protected:
    qint64 readData(char *data, qint64 size) override;

private:
    class Worker;
    void end(NetworkError error, const QString &why);
    /// Tells the thread to stop, and does not listen to it any more.
    void letGo();

    QPointer<Worker> m_worker;
    QByteArray m_buffer;
};

} // namespace leolink
