// A camera on the loopback interface that speaks Baichuan's side of things.
#pragma once

#include <atomic>

#include <QHash>
#include <QList>
#include <QMutex>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QThread>

/// Enough of a Reolink camera's port 9000 to log in to, configure, watch and
/// hear alarms from.
///
/// It runs the camera's half of the four-message login, encrypts the way the
/// firmware does, and answers settings messages from a set of documents —
/// captures of real cameras, in the tests. Asked for video, it sends pictures
/// in the camera's own container until the client goes; they are made up,
/// but laid out as an E1 lays them out. A set replaces the document its
/// get answers with, which is what the hardware does, so a write can be read
/// back. Everything the client sends is recorded, decrypted, for the test to
/// look at afterwards.
///
/// Blocking, on a thread of its own, because BaichuanClient is blocking too.
class FakeCamera : public QThread {
public:
    struct Request {
        quint32 msg{0};
        QString extension;
        QString body;
    };

    FakeCamera(QString user, QString password);
    ~FakeCamera() override;

    /// Listening once this returns.
    void begin();
    quint16 port() const { return m_port; }

    // ── how it behaves; set before the client connects ──────────────────────

    /// Grant AES when asked for it. Off, it grants XOR, as an E1 can.
    bool grantAes{true};
    /// Answer a login that asks for XOR. An E1 Pro on 3.1.0.3149 does not, and
    /// leaves the client waiting.
    bool answerXorRequest{true};
    /// Answer a login that asks for AES. Off, it is a camera that knows only
    /// XOR and ignores anything else, which leolink must then ask again.
    bool answerAesRequest{true};
    /// Send an unrelated message (an alarm, as cameras do) ahead of every
    /// reply, which the client must step over.
    bool chatter{false};
    /// What that alarm says, if not an empty list.
    QString chatterAlarm;
    /// Status for these messages instead of an answer, as a camera without the
    /// feature replies 400.
    QHash<quint32, int> statusFor;
    /// Close the connection when this message arrives, once, without answering:
    /// a session the camera dropped.
    std::atomic<int> dropOn{-1};
    /// Refuse the firmware piece with this index, counting from 0, with 400.
    int refusePiece{-1};
    /// Answer the firmware piece with this index with nothing but alarms,
    /// one every tenth of a second, until the client gives up.
    int stallPiece{-1};
    /// Refuse the upload's announcement, the file's name and size, with 400.
    bool refuseAnnouncement{false};
    /// Send half of the login's first reply and nothing more.
    bool truncateNonce{false};
    /// Hang up on everything, at once, as a camera restarting does.
    std::atomic<bool> silent{false};
    /// What a login is answered with, when set: the device info, which is
    /// where `ptzMode` is. Otherwise document 80.
    QString loginReply;
    /// Alarms (message 33) sent, in order, as soon as a client subscribes
    /// with message 31 — the first is the state the camera reports at once.
    QStringList alarmsOnSubscribe;
    /// Close the connection, once, right after those alarms: a camera that
    /// drops its alarm session while motion is on.
    std::atomic<bool> dropAfterAlarms{false};
    /// Written as they are, once, right after the reply to a subscription:
    /// for a message cut off part-way, or one that is not a message at all.
    QByteArray rawAfterSubscribe;
    /// How long a connection may sit with nothing from the client before
    /// it is closed. Lengthened by a test that needs the client to give up
    /// first.
    int idleMs{5000};
    /// Recordings on its card: message 14 opens a search, each 15 gets the next
    /// of these pages of `<FileInfo>`, and then an empty one.
    QStringList filePages;
    /// How message 143, a recording, goes: complete, or cut short after so
    /// many pictures by hanging up (true) or by falling silent (false).
    int cutRecordingAfter{-1};
    bool cutByHangingUp{true};
    bool recordingHasSound{true};
    /// Pictures in a recording, 25 a second.
    int recordingPictures{50};
    /// Where it points, and where its saved positions do.
    std::atomic<int> aim{100};
    QHash<QString, int> savedAims;
    /// Real pictures for one, a key frame and one that builds on it; filler
    /// without them.
    QByteArray keyPicture, nextPicture;

    /// Pictures a second, once video has been asked for.
    int videoFps{25};

    /// What it answers each get with, by message number.
    void setDocument(quint32 msg, const QString &xml);
    QString document(quint32 msg) const;
    /// The captures for one model, one file per message: `<msg>.xml`.
    void loadDocuments(const QString &directory);

    // ── what happened ───────────────────────────────────────────────────────

    QList<Request> requests() const;
    void clearRequests();
    /// The encryption the first login asked for: 0xDC12 for AES.
    quint16 askedFor() const { return m_askedFor; }
    /// Whether the second login arrived under XOR, as the firmware insists.
    bool loginWasXor() const { return m_loginWasXor; }
    int connections() const { return m_connections; }
    /// A firmware upload as it arrived: the announcement's body, the pieces'
    /// raw bytes joined up, and the handle each message of it carried.
    QString uploadAnnouncement() const;
    QByteArray uploaded() const;
    QList<quint16> uploadHandles() const;
    /// The largest single message the client sent, header included.
    int largestMessage() const { return m_largestMessage; }
    /// How many times video was asked for.
    int videoRequests() const { return m_videoRequests; }
    /// Searches of the card opened and not closed again.
    int openSearches() const { return m_openSearches; }

protected:
    void run() override;

private:
    void serve(class QTcpSocket &socket);
    /// Sends pictures until the client goes or says anything.
    void streamVideo(class QTcpSocket &socket);
    /// Goes to, saves or deletes a position, or sets home, as messages 19 and 331 ask.
    void position(const QString &asked);
    /// The media of a recording. False if it was cut short.
    bool sendRecording(class QTcpSocket &socket, quint16 handle);

    QString m_user;
    QString m_password;
    std::atomic<quint16> m_port{0};
    std::atomic<bool> m_stop{false};
    std::atomic<quint16> m_askedFor{0};
    std::atomic<bool> m_loginWasXor{false};
    std::atomic<int> m_connections{0};

    mutable QMutex m_lock;
    QHash<quint32, QString> m_documents;
    QList<Request> m_requests;
    QString m_uploadAnnouncement;
    QByteArray m_uploaded;
    QList<quint16> m_uploadHandles;
    std::atomic<int> m_largestMessage{0};
    std::atomic<int> m_videoRequests{0};
    int m_nextPage{0};
    std::atomic<int> m_openSearches{0};
};
