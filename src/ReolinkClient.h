// Reolink CGI API (port 80/443) — login, device info, snapshots.
#pragma once

#include <functional>

#include <QDateTime>
#include <QMap>
#include <QNetworkRequest>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QString>

#include <memory>
#include <optional>

#include "Config.h"

class QNetworkAccessManager;
class QNetworkReply;

class TestReolinkClient;

namespace leolink {

/// What one device can stand, shared by every client talking to it.
/// Defined in the .cpp — nothing outside needs its shape.
struct HostGate;
/// One request's place in a HostGate. Defined in the .cpp as well.
class WireSlot;
class BaichuanLink;
class CommandLink;
class HttpApiLink;

/// Talks to /cgi-bin/api.cgi.
///
/// The protocol is a JSON array in, JSON array out. A successful entry has
/// `code == 0`; failures carry `error.rspCode`, and two of those matter:
///   -9   the firmware does not know this command
///   -26  the command exists but this hardware cannot do it (no PTZ, no speaker)
/// Both mean "hide the feature", never "retry".
///
/// See docs/protocol.md for the full command surface.
/// One recording held on the camera's SD card.
struct Recording {
    QString name;        ///< the camera's own file name, used to fetch it
    QDateTime start;
    QDateTime end;
    qint64 size{0};
    QString streamType;  ///< "main" or "sub"

    qint64 durationSeconds() const {
        return start.isValid() && end.isValid() ? start.secsTo(end) : 0;
    }
};

/// The positions a camera with a motor has been told to remember.
struct PtzPositions {
    struct Saved {
        int id;
        QString name;
    };
    QList<Saved> saved;
    QList<int> free;        ///< where the next one can go
    bool canRename{false};  ///< a name alone can be changed
    bool canHome{false};    ///< it knows of a home position
    bool hasHome{false};    ///< ... and has been given one
    int homeAfter{0};       ///< goes there by itself after so many seconds; 0 never
};

class ReolinkClient : public QObject {
    Q_OBJECT

    /// Reads the limits below to size itself; holds no logic of its own.
    friend struct HostGate;
    /// Hands a place back to its gate.
    friend class WireSlot;
    /// Checks which commands count as one camera's.
    friend class ::TestReolinkClient;

public:
    explicit ReolinkClient(QObject *parent = nullptr);
    ~ReolinkClient() override;

    void setCamera(const CameraConfig &camera);
    /// Where requests go. Only a test changes this, to send them to a web
    /// server of its own; the client keeps owning the one it made.
    void setNetwork(QNetworkAccessManager *net);
    /// Makes the network manager of every client created from now on, the
    /// ones a dialog makes for itself included. For tests; null restores the
    /// ordinary one.
    static void setNetworkFactory(std::function<QNetworkAccessManager *(QObject *)> factory);
    const CameraConfig &camera() const { return m_camera; }

    /// Which input of the device every request is about. Zero for a camera;
    /// behind an NVR it is the channel that camera hangs off. Callers building
    /// their own `param` object put this in it rather than a literal 0 — a
    /// recorder answers for eight cameras on one address, and asking it about
    /// channel 0 gets you the first one every time.
    int channel() const { return m_camera.channel; }

    /// Logs in and reports what the camera is. Used by the settings dialog's
    /// "Test" button, so it reports failures in human terms.
    void testConnection();

    void fetchDeviceInfo();
    void fetchSnapshot();

    /// Asks a recorder what is plugged into it: one entry per channel with the
    /// name given on the NVR itself, the model of the camera and whether it is
    /// online. Cameras answer -9 to this, which is how a camera is told from a
    /// recorder without trusting any one field of GetDevInfo.
    void fetchChannelStatus();

    /// Reads a configuration section together with the values the camera will
    /// accept. The camera answers action=1 with a `range` document listing
    /// every valid resolution, bitrate, frame rate and profile — which is why
    /// leolink never hardcodes those lists.
    void fetchSection(const QString &command, const QJsonObject &param = {});

    /// Writes a section back. Set* expects the same shape the matching Get*
    /// returned, so the pattern is read, edit, write.
    void applySection(const QString &command, const QJsonObject &param);

    /// Lists what is on the SD card between two times, which may be days
    /// apart. `done` is called once, with all of it; if the camera stops
    /// answering part-way, with what there is and the error.
    ///
    /// Cameras with no card answer -17, which is reported as such rather than
    /// as a mysterious failure — it is the single most common reason this
    /// returns nothing.
    void searchRecordings(const QDateTime &from, const QDateTime &to, const QString &streamType,
                          const std::function<void(const QList<Recording> &found,
                                                   const QString &error)> &done);
    /// Asks which days have any.
    void findRecordingDays(const QDate &from, const QDate &to, const QString &streamType,
                           const std::function<void(const QList<QDate> &days,
                                                    const QString &error)> &done);

    /// Finds the address a player can take a recording from. A Video Doorbell
    /// has none, only download(), and `url` is empty; an E1 Zoom serves this
    /// one in parts, as a player that jumps about asks for them, and refuses
    /// that for a download. The address holds the session's token: keep it off
    /// command lines and the screen.
    void findPlaybackUrl(const Recording &recording,
                         const std::function<void(const QUrl &url, const QString &error)> &done);
    /// Called once the camera has answered: with the reply, now the caller's,
    /// none of it read yet; or with null, the HTTP status if there was one, and
    /// what went wrong in words.
    using OpenedRecording =
        std::function<void(QNetworkReply *reply, int status, const QString &error)>;
    /// Fetches a recording as a file.
    void download(const Recording &recording, const OpenedRecording &done);

    /// Restarts the camera. It drops off the network for a minute or so and
    /// comes back by itself; there is no confirmation beyond the command being
    /// accepted, because the camera stops answering immediately afterwards.
    void reboot();

    /// Whether the camera can be turned, and zoomed, from here: ptzKnown().
    /// Asked of GetAbility rather than guessed from GetPtzPreset, which a
    /// doorbell answers with four presets it cannot go to.
    /// And whether there is a card in it: cardKnown(), which comes first.
    void fetchAbilities();
    /// Moves the camera: `op` is the HTTP API's word for it — "Left",
    /// "RightUp", "ZoomInc", and "Stop" to end any of them, since a movement
    /// otherwise goes on until the motor's end. `speed` 0 leaves the camera's
    /// own. ptzFailed() if it was turned down.
    void ptz(const QString &op, int speed = 0);
    /// Sends the camera to one of its saved positions.
    void ptzToPreset(int id);
    /// ... or to its home position.
    void ptzGoHome();

    using Told = std::function<void(const QString &error)>;
    void fetchPtzPositions(
        const std::function<void(const PtzPositions &, const QString &error)> &done);
    /// Keeps where the camera points now, in a place that is free.
    void savePtzPosition(const QString &name, const Told &done);
    /// Only where PtzPositions::canRename.
    void renamePtzPosition(int id, const QString &name, const Told &done);
    void deletePtzPosition(int id, const Told &done);
    /// Makes where the camera points now its home position.
    void savePtzHome(const Told &done);
    /// Has it go home by itself so long after it was turned; 0 for never.
    void setPtzHomeAfter(int seconds, const Told &done);

    /// Wi-Fi strength, 0…4. Cameras on Ethernet answer with an error, which is
    /// reported as such rather than as a strength of zero.
    void fetchWifiSignal();
    /// Link type, addresses, SSID — everything the network tab shows.
    void fetchNetworkInfo();

    /// Asks the camera which networks it can see. The camera does the scanning
    /// — this computer's own Wi-Fi is irrelevant, and often a different room.
    void scanWifi();
    /// Joins a network. The camera tests the credentials before committing, so
    /// a wrong password fails here rather than taking the camera off the air.
    void applyWifi(const QString &ssid, const QString &password);

    /// Makes the camera try its own e-mail or FTP settings and report back.
    /// Testing from here would prove nothing — the camera is the one that has
    /// to reach the server, and it may sit on a different network.
    void testEmail();
    void testFtp();

    /// CPU and memory load inside the camera. A device running hot drops
    /// frames and stops answering, and nothing else reveals that.
    void fetchPerformance();

    void checkFirmware();
    void upgradeFirmware();
    /// Sends a firmware package the user picked, over Baichuan, which every
    /// camera with port 9000 takes whether or not it has a web server. Checked
    /// by the caller first: see firmware::refusal(). Progress arrives as
    /// firmwareProgress(), the end as firmwareInfo() or readoutFailed().
    void installFirmwareFile(const QString &fileName, const QByteArray &pak);

    /// After an install: asks the camera which build it runs, a while after
    /// each answer, until it reports `wantedBuild` (0 for any build other than
    /// `previousBuild`), comes back on `previousBuild` having gone away, or
    /// ten minutes pass. firmwareWaiting() after every question, then
    /// firmwareInstalled() or readoutFailed("firmware", …).
    void awaitFirmware(int wantedBuild, int previousBuild);
    /// How often to ask and for how long in all. For tests.
    void setFirmwareWatchTiming(int intervalMs, int limitMs);

    /// Erases the SD card. Irreversible.
    void formatStorage();

    /// Asks the camera which of a list of commands its firmware knows.
    ///
    /// Reolink firmware varies enormously between models and versions, and the
    /// only honest way to find out what a device supports is to ask it. This
    /// turns that into something a user can run and paste into a bug report —
    /// which is how support for hardware nobody here owns gets written.
    void probeCommands(const QStringList &commands);

    void fetchUsers();
    void addUser(const QString &name, const QString &password,
                 const QString &level);
    void deleteUser(const QString &name);
    void changePassword(const QString &name, const QString &password);

    bool hasSession() const;

    /// The camera's own code for the failure just reported. -9 and -26 mean
    /// "this model has not got that", which is not an error worth showing
    /// anyone; everything else is.
    int lastErrorCode() const { return m_lastErrorCode; }
    static bool meansUnsupported(int rspCode)
    {
        return rspCode == -9 || rspCode == -26;
    }

    static QString describeError(int rspCode);

    /// Says that this address is a recorder, from something other than a
    /// camera's own channel number.
    ///
    /// A client behind an NVR usually knows — its channel is not zero. The one
    /// case it cannot tell is channel 0, which looks exactly like a standalone
    /// camera; the main window can tell, because it can see the other cameras
    /// on the same address, and this is how it says so.
    static void noteRecorder(const QString &host);
    /// Whether this address has been found to be one, by any of the ways there
    /// are of finding out. False means "not known to be", not "is not".
    static bool isRecorder(const QString &host);

signals:
    void testSucceeded(const QString &summary);
    void testFailed(const QString &reason);
    void deviceInfoReady(const QJsonObject &info);
    /// What testConnection() found, beyond the sentence it puts on screen.
    /// Emitted before testSucceeded so a caller can act on it there and then.
    void deviceIdentified(const QJsonObject &devInfo);
    /// One object per channel of a recorder: channel, name, typeInfo, online.
    void channelStatusReady(const QJsonArray &channels);
    /// `value` is what is set now, `ranges` what may be set.
    void sectionReady(const QString &command, const QJsonObject &value,
                      const QJsonObject &ranges);
    void sectionApplied(const QString &command);
    /// A write from applySection() was turned down or did not arrive: which
    /// one, the camera's code (0 when it was never answered), and why. Its
    /// own signal rather than failed(), so whoever is counting writes is not
    /// thrown by a read failing meanwhile.
    void sectionApplyFailed(const QString &command, int rspCode, const QString &reason);
    /// A read from fetchSection() was turned down: which one, and the camera's
    /// code. -9 means this firmware has no such command. Emitted before failed().
    void sectionFailed(const QString &command, int rspCode);
    void rebootAccepted();
    void wifiSignalReady(int strength);
    /// Whether the camera has a card, or a recorder a disk. Also said when it
    /// would not tell: then there may be one.
    void cardKnown(bool fitted);
    void ptzKnown(bool canMove, bool canZoom);
    void ptzFailed(const QString &reason);
    /// "Wifi", "LAN", "3G"/"4G" — whatever the camera calls its active link.
    void linkTypeReady(const QString &activeLink);
    /// Merged from GetLocalLink, GetWifi and GetNetPort.
    void networkInfoReady(const QJsonObject &info);
    /// Each entry has ssid, signal and encryption.
    void wifiNetworksReady(const QJsonArray &networks);
    void wifiApplied();
    void testSucceededWith(const QString &what);
    void performanceReady(const QJsonObject &info);
    /// A read-out that has its own place on screen could not be fetched.
    /// `what` names the panel — "performance", "users", "firmware" — so the
    /// reason lands where the user is looking rather than in a status line
    /// they have already looked away from. Without this a panel that failed
    /// simply sat at "Reading…" for ever, which reads as the program having
    /// hung.
    void readoutFailed(const QString &what, const QString &reason);
    void firmwareInfo(const QString &text, bool updateAvailable);
    void firmwareProgress(qint64 sent, qint64 total);
    /// The camera has the update and is installing it. Followed by nothing on
    /// its own: awaitFirmware() is what watches it come back.
    void firmwareSent();
    /// `seconds` since the watch began; whether the camera answered this time.
    void firmwareWaiting(int seconds, bool answering);
    void firmwareInstalled(const QString &firmVer);
    /// command → what the camera said: empty for "supported", otherwise the
    /// reason it gave.
    void commandsProbed(const QMap<QString, QString> &results);
    void usersReady(const QJsonArray &users);
    void usersChanged();
    /// The camera has taken a new password for `name`; usersChanged() follows.
    void passwordChanged(const QString &name);
    void storageFormatted();
    void snapshotReady(const QByteArray &jpeg);
    void failed(const QString &reason);

private:
    void askPtzAbility();
    struct CardSearch;
    /// Asks for the next day of a search, or reports what it found.
    void searchNextDay(const std::shared_ptr<CardSearch> &search);
    /// Asks for a recording under `Playback` or `Download`, on a new session if
    /// the old one has run out. \a again is set on that second try.
    void openRecording(const QString &command, const Recording &recording,
                       const OpenedRecording &done, bool again = false);
    /// The address of a recording under `Playback` or `Download`.
    QUrl recordingUrl(const QString &command, const Recording &recording) const;
    void post(const QString &command, const QJsonObject &param,
              const std::function<void(const QJsonObject &value)> &onOk,
              const std::function<void(const QString &error)> &onErr,
              int action = 0, int retriesLeft = kRetries,
              const std::function<bool()> &stillWanted = {});
    /// As post(), but hands the whole reply entry over rather than only its
    /// `value` — needed wherever the `range` document matters. Everything
    /// shares this one path so that logging, the retry when a session expires
    /// and the recorded error code apply everywhere.
    void postRaw(const QString &command, const QJsonObject &param,
                 const std::function<void(const QJsonObject &entry)> &onOk,
                 const std::function<void(const QString &error)> &onErr,
                 int action = 0, int retriesLeft = kRetries,
                 const std::function<bool()> &stillWanted = {});
    /// A command that moves the camera; ptzFailed() if it was turned down.
    void move(const QString &command, const QJsonObject &param);
    /// A command that changes something, and how that went. `stillWanted` as
    /// for post(), and asked before the first time too.
    void change(const QString &command, const QJsonObject &param, const Told &done,
                const std::function<bool()> &stillWanted = {});
    void setPtzPreset(QJsonObject preset, const Told &done, const std::function<bool()> &stillWanted = {});
    /// For what is about where the camera points now: false, and `done` told,
    /// once it has been moved.
    std::function<bool()> notMoved(const Told &done) const;
    /// Places used by this client. The camera's own list lags behind a save.
    QSet<int> m_ptzUsed;
    QString ptzKey() const;
    /// Counts a new PTZ command for this camera, and answers, later, whether
    /// it is still the latest one.
    std::function<bool()> newPtzCommand() const;
    /// Actually puts a request on the wire, in the place pump() took for it.
    /// Only pump() calls this.
    void sendNow(const QString &command, const QJsonObject &param,
                 const std::function<void(const QJsonObject &entry)> &onOk,
                 const std::function<void(const QString &error)> &onErr,
                 int action, int retriesLeft, std::shared_ptr<WireSlot> slot,
                 const std::function<bool()> &stillWanted);
    /// A slot has come free on the device: offer it to this client's own queue
    /// first, then to every other client sharing the address.
    void pumpHost();
    /// The gate for an address, created on first use and shared from then on.
    static std::shared_ptr<HostGate> gateFor(const QString &host);
    void login(const std::function<void()> &then,
               const std::function<void(const QString &)> &onErr);

    /// The link a command takes, from the routing table by the feature it
    /// belongs to: the camera's web server, or Baichuan where it has none.
    /// Null when nothing on this camera carries it. A camera nobody has asked
    /// yet keeps the web server.
    CommandLink *linkFor(const QString &command);
    BaichuanLink &baichuanLink();
    std::unique_ptr<HttpApiLink> m_http;
    /// Made on first use: most cameras never need it.
    std::unique_ptr<BaichuanLink> m_baichuan;
    /// The password, asked for once: that may run a command, or a keyring.
    QString secret();
    std::optional<QString> m_secret;

    CameraConfig m_camera;
    int m_lastErrorCode{0};

    void pollFirmware();
    void firmwareAnswered(const QString &firmVer);
    struct FirmwareWatch {
        bool active{false};
        int wanted{0};
        int previous{0};
        bool wentAway{false};
        /// Polls missed in a row. One is not a restart: a camera busy writing
        /// its flash, or on poor Wi-Fi, can miss one and still be installing.
        int misses{0};
        qint64 startedAt{0};
    } m_firmwareWatch;
    int m_firmwareInterval{15000};
    int m_firmwareLimit{600000};
    /// Not one of the camera's own codes: our own marker for an HTTP-level
    /// refusal, so callers can tell it from a firmware that lacks a command.
    static constexpr int kCameraOverloaded = -1000;
    /// A wake-up is already booked, so pump() does not book a second.
    bool m_backOffPending{false};

    /// Requests that arrived while a login was still in flight. A camera hands
    /// out a session per Login, so exactly one may ever be outstanding.
    struct PendingLogin {
        std::function<void()> then;
        std::function<void(const QString &)> onError;
    };
    QList<PendingLogin> m_waiting;
    bool m_loggingIn{false};
    /// Set as the destructor starts: from then on nothing is sent and no
    /// answer reaches its caller.
    bool m_going{false};

    /// Requests waiting for a slot on the device.
    ///
    /// The settings dialog asks for twenty-odd sections at once. On its own
    /// the camera copes with that; with a second leolink also talking to it,
    /// it starts answering "please login first" to a valid token and the whole
    /// dialog comes up empty. Measured, all four combinations:
    ///
    ///     second instance   unthrottled   throttled
    ///     running           storms of -6  none
    ///     not running       none          none
    ///
    /// So the second instance is what breaks it and this is what survives it.
    /// Trickling a few at a time costs nothing noticeable — the dialog fills in
    /// a fraction of a second either way — and being gentle with a small
    /// embedded device is not a bad default in any case.
    ///
    /// The queue is this client's, because the callbacks in it are; how many of
    /// them may be on the wire is the device's business and lives in the gate.
    QList<std::function<void(std::shared_ptr<WireSlot>)>> m_queue;

    /// The limit is a property of the device, not of this object.
    ///
    /// Every client pointed at one address shares this: how many requests are
    /// out, how many are allowed, and how long the device is being left alone.
    /// One camera used to be one client and the distinction did not arise. A
    /// recorder is eight cameras on one address, and eight clients each politely
    /// keeping to four requests is thirty-two — which is how a settings dialog
    /// on one channel came to be answered with 502s while its neighbours were
    /// merely polling.
    std::shared_ptr<HostGate> m_host;

    /// How many at once, adjusted to what the device can stand.
    ///
    /// Devices differ enormously. An RLC-410W on 2023 firmware answers four at
    /// a time without complaint; a Duo 2 on 2024 firmware returns HTTP 502 to
    /// almost everything when the settings dialog asks for thirty sections,
    /// even at four. Fixing a number that suits both means picking the slowest,
    /// which would make every other camera crawl.
    ///
    /// So it adapts, and it starts careful: one request at a time until the
    /// device has shown it can take more, opening up after a few clean answers
    /// and dropping straight back to one the moment it balks. Starting at four
    /// cost the Duo 2 its first thirteen requests every time — there is no way
    /// to know in advance which sort of device is on the other end, so the
    /// polite assumption is the right one.
    ///
    /// What it may climb back to is remembered per address, and a refusal
    /// lowers it for good. Without that the recovery undid the lesson: a
    /// device that had just proved it could not take four was walked back up to
    /// four after three clean answers, so every settings dialog rediscovered
    /// the same limit the same way, with the same handful of 502s.
    static constexpr int kMaxInFlight = 4;
    /// Where a recorder starts instead. It is not one camera's worth of load —
    /// every channel's traffic lands on the same processor and the same session
    /// table — and it is the one kind of device that can be recognised before
    /// asking it anything.
    static constexpr int kMaxInFlightRecorder = 2;
    /// How many times a request is worth repeating when the camera says "not
    /// now" or the session has lapsed. One was not enough: a Duo 2 refused the
    /// same two sections on the first attempt and on the retry, and the
    /// settings page for them came up empty.
    static constexpr int kRetries = 3;
    static constexpr int kSuccessesToRelax = 3;
    /// How long a device must go without refusing anything before it is
    /// offered a little more again. A refusal lowers the ceiling for good
    /// otherwise, and a single 502 — a neighbour hammering the same camera, a
    /// firmware hiccup — would then hold it to one request at a time until
    /// leolink is restarted. Long enough that a settings dialog, which asks
    /// its thirty questions in a second, cannot walk the ceiling back up
    /// inside its own lifetime and rediscover the limit.
    static constexpr qint64 kCeilingRecoveryMs = 5 * 60 * 1000;
    /// The gap a device is held to once it has balked.
    static constexpr int kPaceMs = 250;
    void pump();
    void noteRefusal();
    void noteSuccess();
};

} // namespace leolink
