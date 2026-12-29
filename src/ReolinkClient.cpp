#include "ReolinkClient.h"
#include "TestTime.h"

#include <algorithm>
#include <memory>
#include <utility>

#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QCoreApplication>
#include <QHash>
#include <QPointer>
#include <QSet>
#include <QThread>
#include <QTimer>
#include <QUrlQuery>

#include "BaichuanApi.h"
#include "BaichuanLink.h"
#include "BaichuanRecording.h"
#include "HttpApiLink.h"
#include "Firmware.h"
#include "Log.h"
#include "Protocols.h"

namespace leolink {

/// The throttle for one address. See ReolinkClient::m_host.
struct HostGate {
    /// Requests on the wire to this device, from every client at once.
    int inFlight{0};
    /// How many of them are allowed at this moment.
    int maxInFlight{1};
    /// The most it may climb back to for now. A refusal lowers it; a long
    /// spell without one raises it again, a step at a time, never past where
    /// this device started.
    int ceiling{ReolinkClient::kMaxInFlight};
    /// What this kind of device is allowed at most: four for a camera, two for
    /// a recorder. Recovery stops here.
    int startCeiling{ReolinkClient::kMaxInFlight};
    /// When it last said "not now", so recovery can wait out a hiccup.
    qint64 lastRefusalAt{0};
    /// Clean answers since the last refusal.
    int goodRun{0};
    /// Minimum gap between requests, non-zero only after the device has balked.
    int paceMs{0};
    qint64 lastSentAt{0};
    /// The device has said "not now"; nothing goes out before this.
    qint64 backOffUntil{0};
    /// Everyone talking to this address, so a slot that comes free is offered
    /// to whoever is waiting rather than only to the client that freed it.
    /// Held weakly: a client that has gone leaves a null behind, not a
    /// dangling pointer.
    QList<QPointer<ReolinkClient>> clients;

    /// A place has come free: offer it to everyone waiting. A copy is walked,
    /// so a client that comes or goes meanwhile cannot upset the loop.
    void offerToAll() const
    {
        const QList<QPointer<ReolinkClient>> waiting = clients;
        for (const QPointer<ReolinkClient> &client : waiting) {
            if (client)
                client->pump();
        }
    }
};

/// One request's place on the wire to a device, held from the moment it is
/// sent until its answer has been dealt with — or until nobody is left to hear
/// the answer.
///
/// The place is the device's, shared by every client on it, and only the
/// answer's handler used to give it back. A client that went with requests
/// still out (a settings dialog closed early, a PTZ client replaced) took
/// those handlers with it, so the places were never returned. A camera starts
/// at one request at a time: one lost place stalled every other client on it —
/// the status poller, PTZ, the next dialog — until the program was restarted.
/// And a client pointed at another camera mid-request gave the place back to
/// the new camera's count instead of the old one's.
///
/// Held by the handler, a place now comes back when the handler runs or when
/// it is thrown away unrun, whichever comes first, and always to the gate it
/// was taken from.
class WireSlot {
public:
    explicit WireSlot(std::shared_ptr<HostGate> gate) : m_gate(std::move(gate))
    {
        ++m_gate->inFlight;
    }

    /// Dropped unrun. That can be inside a destructor or on the Baichuan
    /// worker's thread, so the place is handed back later, on the main thread,
    /// where the gates live.
    ~WireSlot()
    {
        if (!m_gate)
            return;
        QMetaObject::invokeMethod(qApp, [gate = std::move(m_gate)] {
            --gate->inFlight;
            gate->offerToAll();
        }, Qt::QueuedConnection);
    }

    WireSlot(const WireSlot &) = delete;
    WireSlot &operator=(const WireSlot &) = delete;

    /// The answer is in: the place is free now. Returns the gate it came from,
    /// so the caller can offer it on; null if it was already given back.
    std::shared_ptr<HostGate> release()
    {
        std::shared_ptr<HostGate> gate = std::exchange(m_gate, nullptr);
        if (gate)
            --gate->inFlight;
        return gate;
    }

private:
    std::shared_ptr<HostGate> m_gate;
};

namespace {

/// The three tables below are main-thread only, and unguarded because of it:
/// every ReolinkClient is built with a widget for a parent and lives where the
/// widgets do. A client on a worker thread would corrupt them quietly, so the
/// functions that touch them assert it in a debug build rather than leaving the
/// rule to be rediscovered.
///
/// Gates live exactly as long as the clients using them. Weakly held, so an
/// address nobody talks to any more leaves nothing behind but an empty slot.
QHash<QString, std::weak_ptr<HostGate>> &hostGates()
{
    static QHash<QString, std::weak_ptr<HostGate>> gates;
    return gates;
}

/// Addresses known to be recorders, remembered for the life of the process.
/// Separate from the gates because it outlives them: a recorder whose last
/// client has closed is still a recorder when the next one opens.
QSet<QString> &knownRecorders()
{
    static QSet<QString> hosts;
    return hosts;
}

/// What each address turned out to be able to take. Kept apart from the gate
/// for the same reason: the last client on a recorder is usually a settings
/// dialog, and the lesson must outlive the window that learned it.
QHash<QString, int> &learnedCeilings()
{
    static QHash<QString, int> ceilings;
    return ceilings;
}

/// How long to leave a camera alone after it has refused a request outright.
constexpr int kBackOffMs = 3000;
} // namespace

void ReolinkClient::setNetworkFactory(std::function<QNetworkAccessManager *(QObject *)> factory)
{
    HttpApiLink::setNetworkFactory(std::move(factory));
}

ReolinkClient::ReolinkClient(QObject *parent)
    : QObject(parent), m_http(std::make_unique<HttpApiLink>(this))
{
}

ReolinkClient::~ReolinkClient()
{
    // Nothing more is sent, and nothing heard is handed on. On the way out of
    // the program the logout below waits for its answer with the event loop
    // running, and answers to earlier requests can land meanwhile. Their callers are usually the dialog that
    // owns this client, which by now has destroyed its own fields: a dialog's
    // children go after its members. Handing one an answer then was a crash.
    m_going = true;
    m_queue.clear();
    blockSignals(true);
    m_http->releaseSession();
    if (m_host)
        m_host->clients.removeAll(this);
}

void ReolinkClient::setNetwork(QNetworkAccessManager *net)
{
    m_http->setNetwork(net);
}

bool ReolinkClient::hasSession() const
{
    return !m_http->token().isEmpty();
}

CommandLink *ReolinkClient::linkFor(const QString &command)
{
    switch (route(featureOf(command), m_camera.caps)) {
    case Protocol::HttpApi: return m_http.get();
    case Protocol::Baichuan: return &baichuanLink();
    default: return nullptr;
    }
}

QString ReolinkClient::secret()
{
    // Not an empty one: a keyring may be unlocked by the next time.
    if (!m_secret || m_secret->isEmpty())
        m_secret = m_camera.secret();
    return *m_secret;
}

BaichuanLink &ReolinkClient::baichuanLink()
{
    if (!m_baichuan)
        m_baichuan = std::make_unique<BaichuanLink>(m_camera, secret());
    return *m_baichuan;
}

std::shared_ptr<HostGate> ReolinkClient::gateFor(const QString &host)
{
    Q_ASSERT_X(QThread::currentThread() == qApp->thread(), "ReolinkClient",
               "the per-device tables are main-thread only");
    auto &gates = hostGates();
    if (auto existing = gates.value(host).lock())
        return existing;

    auto gate = std::make_shared<HostGate>();
    const int start = knownRecorders().contains(host) ? kMaxInFlightRecorder
                                                      : kMaxInFlight;
    gate->startCeiling = start;
    gate->ceiling = qMin(start, learnedCeilings().value(host, start));
    gates.insert(host, gate);

    // Addresses that have gone quiet are dropped here rather than on a timer;
    // the list is a handful of entries and this runs once per client.
    for (auto it = gates.begin(); it != gates.end();) {
        if (it.value().expired())
            it = gates.erase(it);
        else
            ++it;
    }

    return gate;
}

void ReolinkClient::noteRecorder(const QString &host)
{
    Q_ASSERT_X(QThread::currentThread() == qApp->thread(), "ReolinkClient",
               "the per-device tables are main-thread only");
    if (host.isEmpty() || knownRecorders().contains(host))
        return;
    knownRecorders().insert(host);

    // Anyone already talking to it is brought down to the recorder's ceiling
    // now, rather than at whatever point it next refuses something.
    if (auto gate = hostGates().value(host).lock()) {
        gate->startCeiling = qMin(gate->startCeiling, kMaxInFlightRecorder);
        gate->ceiling = qMin(gate->ceiling, gate->startCeiling);
        gate->maxInFlight = qMin(gate->maxInFlight, gate->ceiling);
    }
    LEO_DEBUG(Api, host,
              QStringLiteral("Recorder — at most %1 requests at a time")
                  .arg(kMaxInFlightRecorder));
}

bool ReolinkClient::isRecorder(const QString &host)
{
    Q_ASSERT_X(QThread::currentThread() == qApp->thread(), "ReolinkClient",
               "the per-device tables are main-thread only");
    return !host.isEmpty() && knownRecorders().contains(host);
}

void ReolinkClient::setCamera(const CameraConfig &camera)
{
    // Hand back whatever we hold, whether or not the host changed. The earlier
    // version only did so on a change of host, and the token was then cleared
    // regardless — so pointing a client at the same camera again, which the
    // "Test" button does on every press, silently abandoned a live session.
    m_http->releaseSession();
    m_camera = camera;
    m_secret.reset();
    m_ptzUsed.clear();
    m_http->setCamera(camera);
    m_baichuan.reset();

    // A camera on a channel other than zero is behind a recorder and says so
    // by existing. Channel 0 cannot be told apart from a standalone camera
    // from here, which is what noteRecorder() is for.
    if (camera.channel > 0)
        noteRecorder(camera.host);

    if (m_host)
        m_host->clients.removeAll(this);
    m_host = camera.host.isEmpty() ? nullptr : gateFor(camera.host);
    if (m_host)
        m_host->clients.append(this);

    // The log must never carry these, wherever they end up being printed.
    Log::addSecret(camera.password);
    if (!camera.uid.isEmpty())
        Log::addSecret(camera.uid);
    Log::addHost(camera.host);
}

QString ReolinkClient::describeError(int rspCode)
{
    switch (rspCode) {
    case -3:   return tr("File format not recognised.");
    case -4:   return tr("Invalid input.");
    case -5:   return tr("The camera has no free sessions. It allows only a "
                         "handful at once, shared with the phone app and its "
                         "web page. Close those, or wait a minute for the old "
                         "ones to lapse.");
    case -6:   return tr("Session expired.");
    case -7:   return tr("Wrong user name or password.");
    case -8:   return tr("Timed out.");
    case -9:   return tr("This firmware does not support that command.");
    case -12:  return tr("Could not read the configuration.");
    case -13:  return tr("Could not verify the configuration.");
    case -17:  return tr("Part of the camera did not answer. Depending on what "
                         "was asked, that means no SD card is fitted, or the "
                         "camera has no way out to the internet.");
    case -26:  return tr("Not permitted — this model lacks the hardware.");
    case -27:  return tr("Account invalid, log in again.");
    case -28:  return tr("User name already taken.");
    case -29:  return tr("Maximum number of users reached.");
    case -31:  return tr("Camera busy, try again shortly.");
    case -32:  return tr("IP address conflict.");
    case -100: return tr("Configuration test failed.");
    case -200: return tr("FTP login failed.");
    case -201: return tr("FTP could not create the directory.");
    case -202: return tr("FTP upload failed.");
    case -203: return tr("FTP could not reach the server.");
    default:   return tr("Camera reported error %1.").arg(rspCode);
    }
}

void ReolinkClient::post(const QString &command, const QJsonObject &param,
                         const std::function<void(const QJsonObject &)> &onOk,
                         const std::function<void(const QString &)> &onErr,
                         int action, int retriesLeft,
                         const std::function<bool()> &stillWanted)
{
    // Most callers want the value and nothing else.
    postRaw(command, param,
            [onOk](const QJsonObject &entry) {
                onOk(entry.value(QStringLiteral("value")).toObject());
            },
            onErr, action, retriesLeft, stillWanted);
}

void ReolinkClient::postRaw(const QString &command, const QJsonObject &param,
                            const std::function<void(const QJsonObject &)> &onOk,
                            const std::function<void(const QString &)> &onErr,
                            int action, int retriesLeft,
                            const std::function<bool()> &stillWanted)
{
    m_queue.append([this, command, param, onOk, onErr, action, retriesLeft,
                    stillWanted](std::shared_ptr<WireSlot> slot) {
        sendNow(command, param, onOk, onErr, action, retriesLeft, std::move(slot),
                stillWanted);
    });
    pump();
}

void ReolinkClient::pump()
{
    if (m_queue.isEmpty() || !m_host || m_going)
        return;

    // A device that has just said "not now" gets a moment's peace — from
    // everyone, not only from whoever it said it to.
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (m_host->backOffUntil > now) {
        if (!m_backOffPending) {
            m_backOffPending = true;
            QTimer::singleShot(int(m_host->backOffUntil - now), this, [this] {
                m_backOffPending = false;
                pump();
            });
        }
        return;
    }

    // Pacing, once the device has shown it needs it.
    if (m_host->paceMs > 0 && m_host->inFlight > 0) {
        const qint64 due = m_host->lastSentAt + m_host->paceMs;
        if (due > now) {
            if (!m_backOffPending) {
                m_backOffPending = true;
                QTimer::singleShot(int(due - now), this, [this] {
                    m_backOffPending = false;
                    pump();
                });
            }
            return;
        }
    }

    while (m_host->inFlight < m_host->maxInFlight && !m_queue.isEmpty()) {
        const auto next = m_queue.takeFirst();
        auto slot = std::make_shared<WireSlot>(m_host);
        m_host->lastSentAt = QDateTime::currentMSecsSinceEpoch();
        next(std::move(slot));
        if (m_host->paceMs > 0)
            break;   // one at a time while the device is being careful
    }
}

void ReolinkClient::pumpHost()
{
    pump();
    if (!m_host)
        return;
    // Fair enough for the numbers involved: a handful of clients, each with a
    // queue that empties in a second. Whoever is asked first gets the slot.
    for (const QPointer<ReolinkClient> &other : std::as_const(m_host->clients)) {
        if (other && other != this)
            other->pump();
    }
}

void ReolinkClient::noteRefusal()
{
    if (!m_host)
        return;
    m_host->goodRun = 0;
    m_host->lastRefusalAt = QDateTime::currentMSecsSinceEpoch();

    // What it was managing when it gave up is one more than it can take, and
    // that is worth keeping. Otherwise the recovery below walks it straight
    // back to the number that has just failed, and the next dialog on this
    // device learns the same lesson from the same handful of 502s.
    if (m_host->maxInFlight > 1) {
        m_host->ceiling = qMax(1, m_host->maxInFlight - 1);
        learnedCeilings().insert(m_camera.host, m_host->ceiling);
        LEO_INFO(Api, m_camera.label(),
                 QStringLiteral("Refused at %1 requests at a time — this "
                                "device is held to %2 from now on")
                     .arg(m_host->maxInFlight).arg(m_host->ceiling));
    }

    if (m_host->maxInFlight > 1 || m_host->paceMs == 0) {
        m_host->maxInFlight = 1;
        m_host->paceMs = kPaceMs;
        LEO_INFO(Api, m_camera.label(),
                 QStringLiteral("The camera is refusing requests — slowing to "
                                "one at a time, %1 ms apart").arg(m_host->paceMs));
    }
}

void ReolinkClient::noteSuccess()
{
    if (!m_host)
        return;

    // A device that has gone a long while without refusing anything is offered
    // a little more again, one step at a time and never past what its kind
    // started with. The lesson a refusal teaches is worth keeping — but not
    // for ever: a camera held to one request at a time because of a single 502
    // an hour ago is being punished for someone else's traffic.
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (m_host->ceiling < m_host->startCeiling && m_host->paceMs == 0 &&
        m_host->maxInFlight >= m_host->ceiling &&
        now - m_host->lastRefusalAt > kCeilingRecoveryMs) {
        ++m_host->ceiling;
        learnedCeilings().insert(m_camera.host, m_host->ceiling);
        LEO_DEBUG(Api, m_camera.label(),
                  QStringLiteral("Quiet for a while — allowed up to %1 again")
                      .arg(m_host->ceiling));
    }

    if (m_host->maxInFlight >= m_host->ceiling && m_host->paceMs == 0)
        return;
    if (++m_host->goodRun < kSuccessesToRelax)
        return;
    m_host->goodRun = 0;
    m_host->paceMs = 0;
    m_host->maxInFlight = qMin(m_host->ceiling, m_host->maxInFlight + 1);
    LEO_DEBUG(Api, m_camera.label(),
              QStringLiteral("Answering happily again — up to %1 at a time")
                  .arg(m_host->maxInFlight));
}

void ReolinkClient::sendNow(const QString &command, const QJsonObject &param,
                            const std::function<void(const QJsonObject &)> &onOk,
                            const std::function<void(const QString &)> &onErr,
                            int action, int retriesLeft, std::shared_ptr<WireSlot> slot,
                            const std::function<bool()> &stillWanted)
{
    const qint64 startedAt = QDateTime::currentMSecsSinceEpoch();
    // A retry goes to the back of the queue. For most requests that is only
    // later; for one that something newer has replaced since — a PTZ move
    // behind the Stop that followed it — it is wrong, so it is dropped.
    const auto superseded = [this, command, stillWanted] {
        if (!stillWanted || stillWanted())
            return false;
        LEO_DEBUG(Api, m_camera.label(),
                  QStringLiteral("%1 not asked again: something newer has been sent since")
                      .arg(command));
        return true;
    };
    const auto handle = [this, startedAt, command, param, onOk, onErr, action,
                         retriesLeft, slot, stillWanted, superseded](bool overHttp, const QString &over,
                                            const LinkReply &reply) {
        const qint64 elapsed = QDateTime::currentMSecsSinceEpoch() - startedAt;

        // The slot is freed however this ends, and the next request started —
        // after the handler has run, so a retry keeps its place in the queue.
        // The slot belongs to the device it was taken from, which is not this
        // client's any more if it has been pointed elsewhere since, so it is
        // offered to every client there as well as to this one's own.
        struct Pumper {
            ReolinkClient *self;
            std::shared_ptr<HostGate> from;
            ~Pumper()
            {
                self->pumpHost();
                if (from && from != self->m_host)
                    from->offerToAll();
            }
        } pumper{this, slot->release()};

        // Heard while this client is being destroyed: see the destructor.
        if (m_going)
            return;

        switch (reply.kind) {
        case LinkReply::Kind::Ok:
            noteSuccess();
            LEO_DEBUG(Api, m_camera.label(),
                      QStringLiteral("← %1 ok over %2 after %3 ms")
                          .arg(command, over).arg(elapsed));
            onOk(reply.entry);
            return;

        case LinkReply::Kind::Busy:
            // Newer firmware answers 502 or 503 whenever it is unhappy. A
            // Duo 2 was reduced to answering 502 to everything, including
            // Login, by a burst of read-only queries.
            //
            // Treated as "come back later": the queue is held off for a moment
            // so a dialog full of requests does not keep hammering a camera
            // that has already said it has had enough.
            m_lastErrorCode = kCameraOverloaded;
            if (m_host)
                m_host->backOffUntil = QDateTime::currentMSecsSinceEpoch() + TestTime::scaled(kBackOffMs);
            noteRefusal();
            LEO_WARN(Api, m_camera.label(),
                     QStringLiteral("← %1 HTTP %2 after %3 ms — the camera "
                                    "is refusing requests; holding off %4 ms")
                         .arg(command).arg(reply.status).arg(elapsed).arg(kBackOffMs));

            // Asked again, after the pause. "Not now" is not "no", and a single
            // early refusal was otherwise enough to leave the whole dialog
            // empty: the requests behind it went through perfectly well, but
            // the one that was turned away never came back.
            if (retriesLeft > 0 && superseded())
                return;
            if (retriesLeft > 0) {
                LEO_DEBUG(Api, m_camera.label(),
                          QStringLiteral("Will ask for %1 again once the camera has "
                                         "caught its breath (%2 attempt(s) left)")
                              .arg(command).arg(retriesLeft));
                postRaw(command, param, onOk, onErr, action, retriesLeft - 1, stillWanted);
                return;
            }
            onErr(tr("The camera is not answering requests just now. It does "
                     "this when it has had too many at once; it recovers on "
                     "its own after a moment."));
            return;

        case LinkReply::Kind::Expired:
            // A client kept around for days — the status poller, for one —
            // outlives its session's lease. Before this, that turned into a
            // permanent failure: every later request reused the dead token
            // and the camera looked unreachable. One silent retry with a fresh
            // session is what the user would do by hand.
            if (retriesLeft > 0 && superseded())
                return;
            if (retriesLeft > 0) {
                LEO_INFO(Api, m_camera.label(),
                         QStringLiteral("Session refused during %1, logging in "
                                        "again").arg(command));
                login([this, command, param, onOk, onErr, action, retriesLeft, stillWanted] {
                          postRaw(command, param, onOk, onErr, action, retriesLeft - 1,
                                  stillWanted);
                      },
                      onErr);
                return;
            }
            [[fallthrough]];
        case LinkReply::Kind::Refused:
            // Recorded so the caller can tell "this camera has no such
            // feature" from "something went wrong". Single-threaded and set
            // immediately before the callback runs, which is the only reason a
            // shared field is acceptable here.
            m_lastErrorCode = reply.rspCode;
            LEO_WARN(Api, m_camera.label(),
                     QStringLiteral("← %1 failed over %2 after %3 ms: rspCode=%4 %5")
                         .arg(command, over).arg(elapsed).arg(reply.rspCode)
                         .arg(reply.detail));
            // Over HTTP the camera's code says it all; Baichuan's own
            // failures carry their reason as text.
            onErr(overHttp ? describeError(reply.rspCode) : reply.detail);
            return;

        case LinkReply::Kind::Missing:
            m_lastErrorCode = reply.rspCode;
            LEO_DEBUG(Api, m_camera.label(),
                      QStringLiteral("← %1 not available over %2").arg(command, over));
            // Not "this firmware cannot": the firmware may well, through the
            // web server this camera lacks.
            onErr(tr("Not available without the camera's web server."));
            return;

        case LinkReply::Kind::Garbled:
            LEO_WARN(Api, m_camera.label(),
                     QStringLiteral("← %1 unexpected reply: %2").arg(command, reply.detail));
            onErr(tr("Unexpected reply from %1.").arg(m_camera.host));
            return;

        case LinkReply::Kind::Unreachable:
            // Not the camera's answer, so no code of the camera's. A -9 left
            // over from an earlier request would pass this off as "no such
            // command".
            m_lastErrorCode = 0;
            LEO_WARN(Api, m_camera.label(),
                     QStringLiteral("← %1 network error after %2 ms: %3")
                         .arg(command).arg(elapsed).arg(reply.detail));
            onErr(tr("Cannot reach %1: %2").arg(m_camera.host, reply.detail));
            return;
        }
    };

    CommandLink *via = linkFor(command);
    if (!via) {
        // No protocol on this camera carries it: answered here, as a link
        // without the command would — and later, as a link would. Answered
        // at once it ran inside pump(), which then started again inside
        // itself for every such command queued behind it, and the caller
        // heard back before its own request had returned.
        QMetaObject::invokeMethod(this, [handle] {
            LinkReply none;
            none.kind = LinkReply::Kind::Missing;
            none.rspCode = -9;
            handle(false, QStringLiteral("any protocol"), none);
        }, Qt::QueuedConnection);
        return;
    }
    // What the answer needs to know of the link is taken now: setCamera() may
    // replace the link before the answer comes.
    const bool overHttp = via == m_http.get();
    const QString over = via->name();
    if (!overHttp)
        LEO_DEBUG(Api, m_camera.label(),
                  QStringLiteral("→ %1 action=%2 over %3").arg(command).arg(action).arg(over));
    via->send(command, param, action, this, [handle, overHttp, over](const LinkReply &reply) {
        handle(overHttp, over, reply);
    });
}

void ReolinkClient::login(const std::function<void()> &then,
                          const std::function<void(const QString &)> &onErr)
{
    // A link without sessions, Baichuan, logs in on a connection of its own;
    // a camera with no link at all has nothing to log in to.
    CommandLink *via = linkFor(QStringLiteral("Login"));
    if (!via || !via->needsLogin() || !m_http->token().isEmpty()) {
        then();
        return;
    }

    // Everything that needs a session queues behind one login.
    //
    // Without this the settings dialog alone opened around twenty. It asks for
    // every section at once, each asks for a session, and at that moment none
    // exists yet — so every one of them started its own Login. The camera
    // handed out twenty sessions, this object kept the last token and forgot
    // the other nineteen, and there was nothing left to log them out with. A
    // few of those and the camera answers -5 to everything, for an hour,
    // including to other programs. It looks exactly like a broken camera.
    //
    // The queue also means a burst of requests costs one round trip instead of
    // twenty, which is the difference between a dialog that opens and one that
    // stutters.
    m_waiting.append({then, onErr});
    if (m_loggingIn)
        return;
    m_loggingIn = true;

    QJsonObject user;
    user[QStringLiteral("userName")] = m_camera.user;
    user[QStringLiteral("password")] = m_camera.secret();
    QJsonObject param;
    param[QStringLiteral("User")] = user;

    post(QStringLiteral("Login"), param,
         [this](const QJsonObject &value) {
             m_loggingIn = false;
             const QJsonObject token =
                 value.value(QStringLiteral("Token")).toObject();
             const QString name = token.value(QStringLiteral("name")).toString();

             // Taken before running any of them: a waiter may well ask for
             // something else that needs a session, and appending to a list
             // being iterated is a bug waiting for a slow camera.
             const QList<PendingLogin> waiting = std::move(m_waiting);
             m_waiting.clear();

             if (name.isEmpty()) {
                 LEO_ERROR(Api, m_camera.label(),
                           QStringLiteral("Login succeeded but returned no token"));
                 for (const PendingLogin &entry : waiting)
                     entry.onError(tr("Login returned no token."));
                 return;
             }

             // The token itself is a working key to the camera for as long as
             // it lasts, so the link keeps it out of the log.
             m_http->setToken(name);
             LEO_DEBUG(Api, m_camera.label(),
                       QStringLiteral("token is %1 chars").arg(name.size()));
             LEO_DEBUG(Api, m_camera.label(),
                       QStringLiteral("Logged in as %1, lease %2 s, %3 request(s) "
                                      "were waiting")
                           .arg(m_camera.user)
                           .arg(token.value(QStringLiteral("leaseTime")).toInt())
                           .arg(waiting.size()));
             for (const PendingLogin &entry : waiting)
                 entry.then();
         },
         [this](const QString &error) {
             m_loggingIn = false;
             const QList<PendingLogin> waiting = std::move(m_waiting);
             m_waiting.clear();
             LEO_WARN(Api, m_camera.label(),
                      QStringLiteral("Login failed: %1 (%2 request(s) waiting)")
                          .arg(error).arg(waiting.size()));
             for (const PendingLogin &entry : waiting)
                 entry.onError(error);
         });
}

void ReolinkClient::testConnection()
{
    login([this] {
        post(QStringLiteral("GetDevInfo"), {},
             [this](const QJsonObject &value) {
                 const QJsonObject info =
                     value.value(QStringLiteral("DevInfo")).toObject();
                 emit deviceIdentified(info);
                 emit testSucceeded(
                     tr("%1 — firmware %2, %3 channel(s)")
                         .arg(info.value(QStringLiteral("model")).toString(),
                              info.value(QStringLiteral("firmVer")).toString())
                         .arg(info.value(QStringLiteral("channelNum")).toInt(1)));
             },
             [this](const QString &e) { emit testFailed(e); });
    },
    [this](const QString &e) { emit testFailed(e); });
}

void ReolinkClient::fetchDeviceInfo()
{
    login([this] {
        post(QStringLiteral("GetDevInfo"), {},
             [this](const QJsonObject &value) {
                 emit deviceInfoReady(
                     value.value(QStringLiteral("DevInfo")).toObject());
             },
             [this](const QString &e) { emit failed(e); });
    },
    [this](const QString &e) { emit failed(e); });
}

void ReolinkClient::fetchChannelStatus()
{
    login([this] {
        post(QStringLiteral("GetChannelstatus"), {},
             [this](const QJsonObject &value) {
                 // Firmware disagrees about the case of the key, and about
                 // whether the count is worth sending at all.
                 QJsonArray status =
                     value.value(QStringLiteral("status")).toArray();
                 if (status.isEmpty())
                     status = value.value(QStringLiteral("Status")).toArray();
                 emit channelStatusReady(status);
             },
             [this](const QString &e) {
                 emit readoutFailed(QStringLiteral("channels"), e);
             });
    },
    [this](const QString &e) {
        emit readoutFailed(QStringLiteral("channels"), e);
    });
}

void ReolinkClient::fetchSection(const QString &command, const QJsonObject &param)
{
    // action=1 returns the current value *and* the permitted ranges in one
    // round trip, so the dialog can be built from a single request.
    //
    // This used to build and send its own request instead of going through
    // postRaw(). It therefore had none of the logging, none of the retry when a
    // session expires, and did not record the camera's error code — which is
    // why a firmware answering "I do not know that command" turned up as a red
    // error at the foot of the dialog with nothing in the log to explain it.
    // Through login() like everything else. Sending the request straight to
    // postRaw() looks tidier and is wrong: with no session yet the camera
    // answers "please login first" to every section at once, and the dialog
    // comes up empty.
    login([this, command, param] {
        postRaw(command, param,
                [this, command](const QJsonObject &entry) {
                    // Older firmware calls it "initial" rather than "range".
                    QJsonObject ranges =
                        entry.value(QStringLiteral("range")).toObject();
                    if (ranges.isEmpty())
                        ranges = entry.value(QStringLiteral("initial")).toObject();
                    emit sectionReady(command,
                                      entry.value(QStringLiteral("value")).toObject(),
                                      ranges);
                },
                [this, command](const QString &e) {
                    emit sectionFailed(command, m_lastErrorCode);
                    emit failed(e);
                },
                1);
    },
    [this, command](const QString &e) {
        emit sectionFailed(command, m_lastErrorCode);
        emit failed(e);
    });
}

void ReolinkClient::applySection(const QString &command, const QJsonObject &param)
{
    login([this, command, param] {
        post(command, param,
             [this, command](const QJsonObject &) { emit sectionApplied(command); },
             [this, command](const QString &e) {
                 emit sectionApplyFailed(command, m_lastErrorCode, e);
             });
    },
    [this, command](const QString &e) { emit sectionApplyFailed(command, m_lastErrorCode, e); });
}

namespace {

/// The camera splits time into fields rather than sending a timestamp.
QJsonObject toCameraTime(const QDateTime &when)
{
    QJsonObject o;
    o[QStringLiteral("year")] = when.date().year();
    o[QStringLiteral("mon")] = when.date().month();
    o[QStringLiteral("day")] = when.date().day();
    o[QStringLiteral("hour")] = when.time().hour();
    o[QStringLiteral("min")] = when.time().minute();
    o[QStringLiteral("sec")] = when.time().second();
    return o;
}

QDateTime fromCameraTime(const QJsonObject &o)
{
    if (o.isEmpty())
        return {};
    return QDateTime(QDate(o.value(QStringLiteral("year")).toInt(),
                           o.value(QStringLiteral("mon")).toInt(),
                           o.value(QStringLiteral("day")).toInt()),
                     QTime(o.value(QStringLiteral("hour")).toInt(),
                           o.value(QStringLiteral("min")).toInt(),
                           o.value(QStringLiteral("sec")).toInt()));
}

} // namespace

/// A search still going on, one request per day.
struct ReolinkClient::CardSearch {
    QDateTime from;
    QDateTime to;
    QString streamType;
    std::function<void(const QList<Recording> &, const QString &)> done;
    QList<QDate> days;         ///< still to be asked
    QList<Recording> found;
    QSet<QString> names;       ///< a clip over midnight is in both days' answers
};

namespace {

/// What `Search` wants to be asked. `onlyDays` asks which days have anything
/// rather than for the files.
QJsonObject searchParam(int channel, const QString &streamType, const QDateTime &from,
                        const QDateTime &to, bool onlyDays)
{
    return {{QStringLiteral("Search"),
             QJsonObject{{QStringLiteral("channel"), channel},
                         {QStringLiteral("streamType"), streamType},
                         {QStringLiteral("onlyStatus"), onlyDays ? 1 : 0},
                         {QStringLiteral("StartTime"), toCameraTime(from)},
                         {QStringLiteral("EndTime"), toCameraTime(to)}}}};
}

/// The marked days from `from` to `to`. A camera sends one line per month, a
/// character for each day of it, "1" where something was recorded.
QList<QDate> markedDays(const QJsonObject &result, const QDate &from, const QDate &to)
{
    QList<QDate> days;
    for (const QJsonValue &v : result.value(QStringLiteral("Status")).toArray()) {
        const QJsonObject month = v.toObject();
        const QString table = month.value(QStringLiteral("table")).toString();
        for (int i = 0; i < qMin(table.size(), 31); ++i) {
            const QDate day(month.value(QStringLiteral("year")).toInt(),
                            month.value(QStringLiteral("mon")).toInt(), i + 1);
            if (table.at(i) == QLatin1Char('1') && day.isValid() && day >= from && day <= to
                && !days.contains(day))
                days.append(day);
        }
    }
    std::sort(days.begin(), days.end());
    return days;
}

} // namespace

void ReolinkClient::searchRecordings(
    const QDateTime &from, const QDateTime &to, const QString &streamType,
    const std::function<void(const QList<Recording> &, const QString &)> &done)
{
    auto search = std::make_shared<CardSearch>();
    search->from = from;
    search->to = to;
    search->streamType = streamType;
    search->done = done;

    login([this, search] {
        if (search->from.date() == search->to.date()) {
            search->days = {search->from.date()};
            searchNextDay(search);
            return;
        }
        // A camera answers a search over several days with the first of them
        // and says nothing of the rest. So it is asked which days have
        // anything, and then for each of those.
        post(QStringLiteral("Search"),
             searchParam(m_camera.channel, search->streamType, search->from, search->to, true),
             [this, search](const QJsonObject &value) {
                 search->days = markedDays(value.value(QStringLiteral("SearchResult")).toObject(),
                                           search->from.date(), search->to.date());
                 // Marked or not: a clip begun the evening before may run into it.
                 if (!search->days.contains(search->from.date()))
                     search->days.prepend(search->from.date());
                 searchNextDay(search);
             },
             [search](const QString &e) { search->done({}, e); });
    },
    [search](const QString &e) { search->done({}, e); });
}

void ReolinkClient::findRecordingDays(
    const QDate &from, const QDate &to, const QString &streamType,
    const std::function<void(const QList<QDate> &, const QString &)> &done)
{
    const auto fail = [done](const QString &e) { done({}, e); };
    login([this, from, to, streamType, done, fail] {
        post(QStringLiteral("Search"),
             searchParam(m_camera.channel, streamType, QDateTime(from, QTime(0, 0, 0)),
                         QDateTime(to, QTime(23, 59, 59)), true),
             [from, to, done](const QJsonObject &value) {
                 done(markedDays(value.value(QStringLiteral("SearchResult")).toObject(), from, to),
                      {});
             },
             fail);
    },
    fail);
}

void ReolinkClient::searchNextDay(const std::shared_ptr<CardSearch> &search)
{
    if (search->days.isEmpty()) {
        search->done(search->found, {});
        return;
    }
    const QDate day = search->days.takeFirst();
    post(QStringLiteral("Search"),
         searchParam(m_camera.channel, search->streamType,
                     qMax(search->from, QDateTime(day, QTime(0, 0, 0))),
                     qMin(search->to, QDateTime(day, QTime(23, 59, 59))), false),
         [this, search](const QJsonObject &value) {
             const QJsonArray files = value.value(QStringLiteral("SearchResult")).toObject()
                                          .value(QStringLiteral("File")).toArray();
             for (const QJsonValue &v : files) {
                 const QJsonObject o = v.toObject();
                 Recording recording;
                 recording.name = o.value(QStringLiteral("name")).toString();
                 // Sent as text by every camera seen so far; documented as a number.
                 recording.size = o.value(QStringLiteral("size")).toVariant().toLongLong();
                 recording.start = fromCameraTime(o.value(QStringLiteral("StartTime")).toObject());
                 recording.end = fromCameraTime(o.value(QStringLiteral("EndTime")).toObject());
                 recording.streamType = o.value(QStringLiteral("type")).toString();
                 if (recording.name.isEmpty() || search->names.contains(recording.name))
                     continue;
                 search->names.insert(recording.name);
                 search->found.append(recording);
             }
             searchNextDay(search);
         },
         // What the days before it gave is still worth having.
         [search](const QString &e) { search->done(search->found, e); });
}

QUrl ReolinkClient::recordingUrl(const QString &command, const Recording &recording) const
{
    // The slashes in the name stay as they are: the Video Doorbell hangs up
    // on a name with %2F in it.
    QUrl url = m_http->apiUrl(command);
    QUrlQuery q(url.query());
    q.addQueryItem(QStringLiteral("source"), recording.name);
    q.addQueryItem(QStringLiteral("output"), recording.name);
    url.setQuery(q);
    return url;
}

void ReolinkClient::openRecording(const QString &command, const Recording &recording,
                                  const OpenedRecording &done, bool again)
{
    login([this, command, recording, done, again] {
        QNetworkReply *reply = m_http->get(recordingUrl(command, recording));
        const QString token = m_http->token();
        const auto status = [reply] {
            return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        };
        // A refusal can come as a page or as JSON, under a 200 too. That one is
        // read to its end below; anything else is the recording, and goes to
        // the caller before any of it has been read.
        connect(reply, &QNetworkReply::metaDataChanged, this, [this, reply, status, done] {
            const QString type = reply->header(QNetworkRequest::ContentTypeHeader).toString();
            if (status() < 200 || status() > 299 || type.contains(QLatin1String("json"))
                || type.startsWith(QLatin1String("text/")))
                return;
            QObject::disconnect(reply, nullptr, this, nullptr);
            done(reply, status(), {});
        });
        connect(reply, &QNetworkReply::finished, this,
                [this, reply, status, token, command, recording, done, again] {
            reply->deleteLater();
            const int code = QJsonDocument::fromJson(reply->read(4096)).array().first().toObject()
                                 .value(QStringLiteral("error")).toObject()
                                 .value(QStringLiteral("rspCode")).toInt();
            if (!again && (status() == 401 || code == -6 || code == -27)) {
                // The session has run out. Someone else here may have a new
                // one already.
                if (m_http->token() == token)
                    m_http->forgetToken();
                openRecording(command, recording, done, true);
                return;
            }
            done(nullptr, status(),
                 code != 0 ? describeError(code) : HttpApiLink::errorText(reply));
        });
    },
    [done](const QString &e) { done(nullptr, 0, e); });
}

void ReolinkClient::findPlaybackUrl(
    const Recording &recording, const std::function<void(const QUrl &, const QString &)> &done)
{
    if (route(Feature::CardRecordings, m_camera.caps) == Protocol::Baichuan) {
        done({}, {});
        return;
    }
    openRecording(QStringLiteral("Playback"), recording,
                  [this, recording, done](QNetworkReply *reply, int status, const QString &error) {
        if (reply) {
            // Only that it answers matters; the recording is for the player.
            reply->abort();
            reply->deleteLater();
            done(recordingUrl(QStringLiteral("Playback"), recording), {});
        } else {
            done({}, status == 404 ? QString() : error);
        }
    });
}

void ReolinkClient::download(const Recording &recording, const OpenedRecording &done)
{
    if (route(Feature::CardRecordings, m_camera.caps) == Protocol::Baichuan) {
        done(new BaichuanRecording(m_camera, secret(), recording), 200, {});
        return;
    }
    openRecording(QStringLiteral("Download"), recording, done);
}

void ReolinkClient::reboot()
{
    login([this] {
        post(QStringLiteral("Reboot"), {},
             [this](const QJsonObject &) {
                 // The session dies with the camera; drop the token so the
                 // next request logs in again rather than failing on -6.
                 m_http->forgetToken();
                 emit rebootAccepted();
             },
             [this](const QString &e) { emit failed(e); });
    },
    [this](const QString &e) { emit failed(e); });
}

void ReolinkClient::fetchWifiSignal()
{
    login([this] {
        post(QStringLiteral("GetWifiSignal"), {},
             [this](const QJsonObject &value) {
                 emit wifiSignalReady(
                     value.value(QStringLiteral("wifiSignal")).toInt(-1));
             },
             [this](const QString &e) { emit failed(e); });
    },
    [this](const QString &e) { emit failed(e); });
}

void ReolinkClient::fetchAbilities()
{
    // One after the other: whoever is told that nothing turns may let go of
    // this client. And one login, as a refused one is not to be repeated.
    login([this] {
        post(QStringLiteral("GetHddInfo"), {},
             [this](const QJsonObject &value) {
                 const QJsonArray disks = value.value(QStringLiteral("HddInfo")).toArray();
                 emit cardKnown(std::any_of(disks.cbegin(), disks.cend(), [](const QJsonValue &disk) {
                     return disk.toObject().value(QStringLiteral("mount")).toInt(1) != 0;
                 }));
                 askPtzAbility();
             },
             [this](const QString &) {
                 emit cardKnown(true);
                 // Without a session it was the login that failed, on a lease
                 // that had run out. It is not to be tried again.
                 if (linkFor(QStringLiteral("GetHddInfo")) == m_http.get() && !hasSession())
                     emit ptzKnown(false, false);
                 else
                     askPtzAbility();
             });
    },
    [this](const QString &) {
        emit cardKnown(true);
        emit ptzKnown(false, false);
    });
}

void ReolinkClient::askPtzAbility()
{
    QJsonObject user{{QStringLiteral("userName"), m_camera.user}};
    post(QStringLiteral("GetAbility"), {{QStringLiteral("User"), user}},
         [this](const QJsonObject &value) {
             const QJsonArray channels = value.value(QStringLiteral("Ability"))
                                             .toObject()
                                             .value(QStringLiteral("abilityChn"))
                                             .toArray();
             const QJsonObject chn = channels.at(channel()).toObject();
             const auto ver = [&chn](const char *key) {
                 return chn.value(QLatin1String(key)).toObject()
                     .value(QStringLiteral("ver")).toInt();
             };
             // ptzType 1, 2 and 5 are the kinds with a zoom lens; an E1
             // Zoom says 5, and supportZoom 1 besides.
             const int type = ver("ptzType");
             emit ptzKnown(ver("ptzCtrl") > 0,
                           ver("supportZoom") > 0 || type == 1 || type == 2 ||
                               type == 5);
         },
         [this](const QString &) {
             // A firmware without GetAbility has no motor this knows how
             // to drive; nothing to show, and nothing worth saying.
             emit ptzKnown(false, false);
         });
}

namespace {

/// PTZ commands issued per camera, counted. A move is only worth sending
/// again while it is still the latest thing asked of that camera.
QHash<QString, quint64> &ptzIssued()
{
    static QHash<QString, quint64> counts;
    return counts;
}

} // namespace

QString ReolinkClient::ptzKey() const
{
    // By camera: two cameras behind one address on different ports, both on
    // channel 0, are not one camera. Host and channel only for a camera
    // that has no id, which a configured one always has.
    return !m_camera.id.isEmpty() ? m_camera.id
                                  : QStringLiteral("%1|%2").arg(m_camera.host).arg(channel());
}

std::function<bool()> ReolinkClient::newPtzCommand() const
{
    const QString key = ptzKey();
    const quint64 mine = ++ptzIssued()[key];
    return [key, mine] { return ptzIssued().value(key) == mine; };
}

void ReolinkClient::move(const QString &command, const QJsonObject &param)
{
    // A move the camera turned away for now is asked again from the back of
    // the queue — behind the Stop that has followed it by then. Sent after
    // its Stop, it set the camera going with nothing left to stop it. So a
    // PTZ command is asked again only while nothing newer has been.
    const auto stillWanted = newPtzCommand();
    login([this, command, param, stillWanted] {
        post(command, param, [](const QJsonObject &) {},
             [this](const QString &e) { emit ptzFailed(e); }, 0, kRetries, stillWanted);
    },
    [this](const QString &e) { emit ptzFailed(e); });
}

void ReolinkClient::ptz(const QString &op, int speed)
{
    QJsonObject param{{QStringLiteral("channel"), channel()},
                      {QStringLiteral("op"), op}};
    if (speed > 0)
        param[QStringLiteral("speed")] = speed;
    move(QStringLiteral("PtzCtrl"), param);
}

void ReolinkClient::ptzToPreset(int id)
{
    move(QStringLiteral("PtzCtrl"), {{QStringLiteral("channel"), channel()},
                                     {QStringLiteral("op"), QStringLiteral("ToPos")},
                                     {QStringLiteral("id"), id}});
}

void ReolinkClient::ptzGoHome()
{
    move(QStringLiteral("SetPtzGuard"),
         {{QStringLiteral("PtzGuard"),
           QJsonObject{{QStringLiteral("channel"), channel()},
                       {QStringLiteral("cmdStr"), QStringLiteral("toPos")}}}});
}

void ReolinkClient::fetchPtzPositions(
    const std::function<void(const PtzPositions &, const QString &)> &done)
{
    const auto fail = [done](const QString &e) { done({}, e); };
    login([this, done, fail] {
        const QJsonObject param{{QStringLiteral("channel"), channel()}};
        post(QStringLiteral("GetPtzPreset"), param, [this, param, done](const QJsonObject &value) {
            PtzPositions found;
            found.canRename = route(Feature::Ptz, m_camera.caps) != Protocol::Baichuan;
            for (const QJsonValue v : value.value(QStringLiteral("PtzPreset")).toArray()) {
                const QJsonObject one = v.toObject();
                const int id = one.value(QStringLiteral("id")).toInt();
                const QString name = one.value(QStringLiteral("name")).toString();
                if (one.value(QStringLiteral("enable")).toInt() == 1)
                    found.saved.append({id, name.isEmpty() ? QString::number(id) : name});
                else
                    found.free.append(id);
            }
            // The camera has caught up with these; should they go again, it
            // is by someone else's hand.
            for (const PtzPositions::Saved &one : std::as_const(found.saved))
                m_ptzUsed.remove(one.id);
            // Not every camera has a home position; without one, the rest
            // stands.
            post(QStringLiteral("GetPtzGuard"), param, [found, done](const QJsonObject &value) {
                const QJsonObject home = value.value(QStringLiteral("PtzGuard")).toObject();
                PtzPositions all = found;
                all.canHome = !home.isEmpty();
                all.hasHome = home.value(QStringLiteral("bexistPos")).toInt() == 1;
                if (home.value(QStringLiteral("benable")).toInt() == 1)
                    all.homeAfter = home.value(QStringLiteral("timeout")).toInt();
                done(all, {});
            },
            [found, done](const QString &) { done(found, {}); });
        },
        fail);
    },
    fail);
}

std::function<bool()> ReolinkClient::notMoved(const Told &done) const
{
    const QString key = ptzKey();
    return [key, moves = ptzIssued().value(key), done] {
        if (ptzIssued().value(key) == moves)
            return true;
        done(tr("The camera was turned before it could be done."));
        return false;
    };
}

void ReolinkClient::change(const QString &command, const QJsonObject &param, const Told &done,
                           const std::function<bool()> &stillWanted)
{
    login([this, command, param, done, stillWanted] {
        if (stillWanted && !stillWanted())
            return;
        post(command, param, [done](const QJsonObject &) { done({}); }, done, 0, kRetries, stillWanted);
    },
    done);
}

void ReolinkClient::setPtzPreset(QJsonObject preset, const Told &done, const std::function<bool()> &stillWanted)
{
    preset[QStringLiteral("channel")] = channel();
    change(QStringLiteral("SetPtzPreset"), {{QStringLiteral("PtzPreset"), preset}}, done, stillWanted);
}

void ReolinkClient::savePtzPosition(const QString &name, const Told &done)
{
    auto place = std::make_shared<int>(-1);
    const Told told = [this, place, done](const QString &e) {
        if (!e.isEmpty())
            m_ptzUsed.remove(*place);
        done(e);
    };
    // Where it points now, not where it points once a place is found.
    fetchPtzPositions([this, name, place, told, stillWanted = notMoved(told)](const PtzPositions &now,
                                                                             const QString &error) {
        if (!error.isEmpty()) {
            told(error);
            return;
        }
        const auto free = std::find_if(now.free.cbegin(), now.free.cend(),
                                       [this](int id) { return !m_ptzUsed.contains(id); });
        if (free == now.free.cend()) {
            told(tr("It has no room for another position."));
            return;
        }
        *place = *free;
        m_ptzUsed.insert(*place);
        setPtzPreset({{QStringLiteral("enable"), 1}, {QStringLiteral("id"), *place},
                      {QStringLiteral("name"), name}}, told, stillWanted);
    });
}

void ReolinkClient::renamePtzPosition(int id, const QString &name, const Told &done)
{
    // Without "enable" it is the name alone, by Reolink's API guide. With it,
    // the position would become where the camera points now.
    setPtzPreset({{QStringLiteral("id"), id}, {QStringLiteral("name"), name}}, done);
}

void ReolinkClient::deletePtzPosition(int id, const Told &done)
{
    m_ptzUsed.remove(id);
    setPtzPreset({{QStringLiteral("enable"), 0}, {QStringLiteral("id"), id}}, done);
}

void ReolinkClient::savePtzHome(const Told &done)
{
    change(QStringLiteral("SetPtzGuard"),
           {{QStringLiteral("PtzGuard"),
             QJsonObject{{QStringLiteral("channel"), channel()},
                         {QStringLiteral("cmdStr"), QStringLiteral("setPos")},
                         {QStringLiteral("bSaveCurrentPos"), 1}}}},
           done, notMoved(done));
}

void ReolinkClient::setPtzHomeAfter(int seconds, const Told &done)
{
    QJsonObject home{{QStringLiteral("channel"), channel()},
                     {QStringLiteral("cmdStr"), QStringLiteral("setPos")},
                     {QStringLiteral("bSaveCurrentPos"), 0},
                     {QStringLiteral("benable"), seconds > 0 ? 1 : 0}};
    if (seconds > 0)
        home[QStringLiteral("timeout")] = seconds;
    change(QStringLiteral("SetPtzGuard"), {{QStringLiteral("PtzGuard"), home}}, done);
}

void ReolinkClient::fetchNetworkInfo()
{
    login([this] {
        // Three separate commands, collected into one object so the dialog has
        // a single thing to render. A shared pointer because each reply lands
        // in its own callback and whichever arrives last emits.
        auto merged = std::make_shared<QJsonObject>();
        auto outstanding = std::make_shared<int>(3);

        auto done = [this, merged, outstanding] {
            if (--*outstanding == 0)
                emit networkInfoReady(*merged);
        };

        post(QStringLiteral("GetLocalLink"), {},
             [this, merged, done](const QJsonObject &value) {
                 const QJsonObject link =
                     value.value(QStringLiteral("LocalLink")).toObject();
                 (*merged)[QStringLiteral("LocalLink")] = link;
                 emit linkTypeReady(
                     link.value(QStringLiteral("activeLink")).toString());
                 done();
             },
             [done](const QString &) { done(); });

        post(QStringLiteral("GetWifi"), {},
             [merged, done](const QJsonObject &value) {
                 (*merged)[QStringLiteral("Wifi")] =
                     value.value(QStringLiteral("Wifi"));
                 done();
             },
             // Ethernet-only cameras have no Wi-Fi section; not an error.
             [done](const QString &) { done(); });

        post(QStringLiteral("GetNetPort"), {},
             [merged, done](const QJsonObject &value) {
                 (*merged)[QStringLiteral("NetPort")] =
                     value.value(QStringLiteral("NetPort"));
                 done();
             },
             [done](const QString &) { done(); });
    },
    [this](const QString &e) { emit failed(e); });
}

void ReolinkClient::scanWifi()
{
    login([this] {
        post(QStringLiteral("ScanWifi"), {},
             [this](const QJsonObject &value) {
                 emit wifiNetworksReady(
                     value.value(QStringLiteral("Wifi")).toArray());
             },
             [this](const QString &e) { emit failed(e); });
    },
    [this](const QString &e) { emit failed(e); });
}

void ReolinkClient::applyWifi(const QString &ssid, const QString &password)
{
    login([this, ssid, password] {
        QJsonObject wifi;
        wifi[QStringLiteral("ssid")] = ssid;
        wifi[QStringLiteral("password")] = password;
        QJsonObject param;
        param[QStringLiteral("Wifi")] = wifi;

        // TestWifi first: it makes the camera try the credentials and report
        // back while still reachable on its current connection. Writing them
        // blind is how a camera ends up on no network at all.
        post(QStringLiteral("TestWifi"), param,
             [this, param](const QJsonObject &) {
                 post(QStringLiteral("SetWifi"), param,
                      [this](const QJsonObject &) { emit wifiApplied(); },
                      [this](const QString &e) { emit failed(e); });
             },
             [this](const QString &e) {
                 emit failed(tr("The camera could not join that network: %1").arg(e));
             });
    },
    [this](const QString &e) { emit failed(e); });
}

void ReolinkClient::testEmail()
{
    login([this] {
        post(QStringLiteral("TestEmail"), {},
             [this](const QJsonObject &) { emit testSucceededWith(tr("E-mail")); },
             [this](const QString &e) { emit failed(e); });
    },
    [this](const QString &e) { emit failed(e); });
}

void ReolinkClient::testFtp()
{
    login([this] {
        post(QStringLiteral("TestFtp"), {},
             [this](const QJsonObject &) { emit testSucceededWith(tr("FTP")); },
             [this](const QString &e) { emit failed(e); });
    },
    [this](const QString &e) { emit failed(e); });
}

void ReolinkClient::fetchPerformance()
{
    auto fail = [this](const QString &e) {
        emit readoutFailed(QStringLiteral("performance"), e);
    };
    login([this, fail] {
        post(QStringLiteral("GetPerformance"), {},
             [this](const QJsonObject &value) {
                 emit performanceReady(
                     value.value(QStringLiteral("Performance")).toObject());
             },
             fail);
    },
    fail);
}

void ReolinkClient::checkFirmware()
{
    // A camera behind a network with no route out cannot reach Reolink, and
    // says so with -17. Reported here rather than through failed(), so the
    // answer appears where the question was asked.
    auto fail = [this](const QString &e) {
        emit readoutFailed(QStringLiteral("firmware"), e);
    };
    login([this, fail] {
        post(QStringLiteral("CheckFirmware"), {},
             [this](const QJsonObject &value) {
                 const QString newer =
                     value.value(QStringLiteral("newFirmware")).toVariant().toString();
                 // The camera answers 0 for "nothing newer", otherwise a
                 // version. Anything that is not a plain 0 counts as an offer.
                 const bool available = !newer.isEmpty() &&
                                        newer != QLatin1String("0");
                 emit firmwareInfo(available
                                       ? tr("Update available: %1").arg(newer)
                                       : tr("The firmware is up to date."),
                                   available);
             },
             fail);
    },
    fail);
}

void ReolinkClient::upgradeFirmware()
{
    login([this] {
        post(QStringLiteral("UpgradeOnline"), {},
             [this](const QJsonObject &) {
                 // The camera reboots into the new firmware on its own; the
                 // session dies with it.
                 m_http->forgetToken();
                 emit firmwareInfo(
                     tr("Upgrading. The camera will restart on its own and be "
                        "unreachable for several minutes. Do not cut its power."),
                     false);
                 emit firmwareSent();
             },
             [this](const QString &e) { emit failed(e); });
    },
    [this](const QString &e) { emit failed(e); });
}

void ReolinkClient::installFirmwareFile(const QString &fileName, const QByteArray &pak)
{
    if (route(Feature::FirmwareFile, m_camera.caps) == Protocol::None) {
        emit readoutFailed(QStringLiteral("firmware"),
                           tr("Installing from a file needs the camera's port 9000, "
                              "which it does not offer."));
        return;
    }
    baichuanLink().session().uploadFirmware(
        fileName, pak, this,
        [this](qint64 sent, qint64 total) { emit firmwareProgress(sent, total); },
        [this](const QString &error) {
            if (!error.isEmpty()) {
                m_lastErrorCode = 0;
                emit readoutFailed(QStringLiteral("firmware"), error);
                return;
            }
            // The camera restarts into the new firmware; an HTTP session, if
            // there was one, dies with it.
            m_http->forgetToken();
            emit firmwareInfo(
                tr("Sent. The camera is installing it and will restart on its own, "
                   "unreachable for several minutes. Do not cut its power."),
                false);
            emit firmwareSent();
        });
}

void ReolinkClient::setFirmwareWatchTiming(int intervalMs, int limitMs)
{
    m_firmwareInterval = intervalMs;
    m_firmwareLimit = limitMs;
}

void ReolinkClient::awaitFirmware(int wantedBuild, int previousBuild)
{
    m_firmwareWatch = {true, wantedBuild, previousBuild, false, 0,
                       QDateTime::currentMSecsSinceEpoch()};
    // Not at once: a camera still writing the image answers on the old build,
    // and that says nothing yet.
    QTimer::singleShot(m_firmwareInterval, this, &ReolinkClient::pollFirmware);
}

void ReolinkClient::pollFirmware()
{
    if (!m_firmwareWatch.active)
        return;
    // The session is kept between polls. Throwing it away on every poll, as
    // this once did, opened a new one each time without closing the last, and
    // a camera still on the old build ran out of sessions within minutes and
    // answered -5 to everyone. One from before a restart is answered with -6
    // or -27, which clears it, and the next poll logs in afresh.
    auto gone = [this](const QString &) { firmwareAnswered(QString()); };
    login([this, gone] {
        post(QStringLiteral("GetDevInfo"), {},
             [this](const QJsonObject &value) {
                 firmwareAnswered(value.value(QStringLiteral("DevInfo")).toObject()
                                      .value(QStringLiteral("firmVer")).toString());
             },
             gone);
    },
    gone);
}

void ReolinkClient::firmwareAnswered(const QString &firmVer)
{
    FirmwareWatch &w = m_firmwareWatch;
    if (!w.active)
        return;
    const int seconds =
        int((QDateTime::currentMSecsSinceEpoch() - w.startedAt) / 1000);
    const int build = firmware::buildOf(firmVer);
    const auto finish = [this, &w](const QString &reason) {
        w.active = false;
        m_lastErrorCode = 0;
        emit readoutFailed(QStringLiteral("firmware"), reason);
    };

    // Gone only after three polls missed in a row, some 45 s: a restart to
    // install firmware keeps a camera away for minutes. On one miss, a camera
    // still installing that then answered on its old build was taken for one
    // that had restarted without the update, and the install was offered
    // again in the middle of it.
    if (!firmVer.isEmpty())
        w.misses = 0;
    if (firmVer.isEmpty()) {
        if (++w.misses >= 3)
            w.wentAway = true;
    } else if (w.wanted ? build == w.wanted : build > 0 && build != w.previous) {
        w.active = false;
        LEO_INFO(Api, m_camera.label(),
                 QStringLiteral("Back on firmware %1 after %2 s").arg(firmVer).arg(seconds));
        emit firmwareInstalled(firmVer);
        return;
    } else if (w.wentAway && build == w.previous) {
        LEO_WARN(Api, m_camera.label(),
                 QStringLiteral("Restarted on the old firmware %1").arg(firmVer));
        finish(tr("The camera restarted on %1, the build it had before, so the "
                  "update was not installed.").arg(firmVer));
        return;
    }
    if (seconds * 1000 >= m_firmwareLimit) {
        finish(firmVer.isEmpty()
                   ? tr("The camera has not answered for %n minute(s). It may still "
                        "be installing; leave its power on and look again later.",
                        nullptr, m_firmwareLimit / 60000)
                   : tr("The camera still reports %1 after %n minute(s).",
                        nullptr, m_firmwareLimit / 60000).arg(firmVer));
        return;
    }
    emit firmwareWaiting(seconds, !firmVer.isEmpty());
    QTimer::singleShot(m_firmwareInterval, this, &ReolinkClient::pollFirmware);
}

void ReolinkClient::formatStorage()
{
    login([this] {
        QJsonObject param;
        param[QStringLiteral("HddInfo")] = QJsonObject{{QStringLiteral("id"), 0}};
        post(QStringLiteral("Format"), param,
             [this](const QJsonObject &) { emit storageFormatted(); },
             [this](const QString &e) { emit failed(e); });
    },
    [this](const QString &e) { emit failed(e); });
}

void ReolinkClient::probeCommands(const QStringList &commands)
{
    login([this, commands] {
        auto results = std::make_shared<QMap<QString, QString>>();
        auto outstanding = std::make_shared<int>(int(commands.size()));

        for (const QString &command : commands) {
            QJsonObject param;
            param[QStringLiteral("channel")] = m_camera.channel;
            // action=1 asks for the range document as well, which is what
            // reveals whether a command is genuinely implemented rather than
            // merely accepted.
            post(command, param,
                 [results, outstanding, command, this](const QJsonObject &) {
                     results->insert(command, QString());
                     if (--*outstanding == 0)
                         emit commandsProbed(*results);
                 },
                 [results, outstanding, command, this](const QString &error) {
                     results->insert(command, error);
                     if (--*outstanding == 0)
                         emit commandsProbed(*results);
                 },
                 1);
        }
    },
    [this](const QString &e) { emit failed(e); });
}

void ReolinkClient::fetchUsers()
{
    auto fail = [this](const QString &e) {
        emit readoutFailed(QStringLiteral("users"), e);
    };
    login([this, fail] {
        post(QStringLiteral("GetUser"), {},
             [this](const QJsonObject &value) {
                 emit usersReady(value.value(QStringLiteral("User")).toArray());
             },
             fail);
    },
    fail);
}

void ReolinkClient::addUser(const QString &name, const QString &password,
                            const QString &level)
{
    login([this, name, password, level] {
        QJsonObject user;
        user[QStringLiteral("userName")] = name;
        user[QStringLiteral("password")] = password;
        user[QStringLiteral("level")] = level;
        QJsonObject param;
        param[QStringLiteral("User")] = user;
        post(QStringLiteral("AddUser"), param,
             [this](const QJsonObject &) { emit usersChanged(); },
             [this](const QString &e) { emit failed(e); });
    },
    [this](const QString &e) { emit failed(e); });
}

void ReolinkClient::deleteUser(const QString &name)
{
    login([this, name] {
        QJsonObject param;
        param[QStringLiteral("User")] =
            QJsonObject{{QStringLiteral("userName"), name}};
        post(QStringLiteral("DelUser"), param,
             [this](const QJsonObject &) { emit usersChanged(); },
             [this](const QString &e) { emit failed(e); });
    },
    [this](const QString &e) { emit failed(e); });
}

void ReolinkClient::changePassword(const QString &name, const QString &password)
{
    login([this, name, password] {
        QJsonObject user;
        user[QStringLiteral("userName")] = name;
        user[QStringLiteral("password")] = password;
        QJsonObject param;
        param[QStringLiteral("User")] = user;
        post(QStringLiteral("ModifyUser"), param,
             [this, name](const QJsonObject &) {
                 emit passwordChanged(name);
                 emit usersChanged();
             },
             [this](const QString &e) { emit failed(e); });
    },
    [this](const QString &e) { emit failed(e); });
}

void ReolinkClient::fetchSnapshot()
{
    if (route(Feature::Snapshot, m_camera.caps) == Protocol::None) {
        emit failed(tr("Snapshots from %1 need its web server, which it does "
                       "not have.").arg(m_camera.label()));
        return;
    }
    login([this] {
        QUrl url = m_http->apiUrl(QStringLiteral("Snap"));
        QUrlQuery q(url.query());
        q.addQueryItem(QStringLiteral("channel"),
                       QString::number(m_camera.channel));
        q.addQueryItem(QStringLiteral("rs"), QStringLiteral("leolink"));
        url.setQuery(q);

        QNetworkReply *reply = m_http->get(url);
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            reply->deleteLater();
            const QByteArray data = reply->readAll();
            // A JSON error body comes back with HTTP 200, so sniff the JPEG
            // start-of-image marker rather than trusting the status code.
            if (reply->error() != QNetworkReply::NoError ||
                !data.startsWith("\xFF\xD8")) {
                emit failed(tr("Snapshot failed."));
                return;
            }
            emit snapshotReady(data);
        });
    },
    [this](const QString &e) { emit failed(e); });
}

} // namespace leolink
