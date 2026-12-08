#include "CameraProbe.h"
#include "TestTime.h"

#include <QDeadlineTimer>
#include <QList>
#include <QRegularExpression>
#include <QStringList>
#include <QTcpSocket>

#include "Baichuan.h"
#include "BaichuanMessages.h"

namespace leolink {

namespace {

/// Long enough for a camera on poor Wi-Fi, which can take a second to answer
/// anything; short enough that one which is off does not hold up the others.
constexpr int kPortTimeoutMs = 2000;

struct Port {
    quint16 number;
    bool open{false};
};

/// Every port tried at once, so the slowest decides the wait rather than the
/// sum of them. A closed port refuses at once; only a filtered one runs out
/// the clock.
void probePorts(const QString &host, QList<Port> &ports)
{
    QList<QTcpSocket *> sockets;
    for (const Port &port : ports) {
        auto *socket = new QTcpSocket;
        socket->connectToHost(host, port.number);
        sockets.append(socket);
    }

    const QDeadlineTimer deadline(TestTime::scaled(kPortTimeoutMs));
    for (int i = 0; i < sockets.size(); ++i) {
        QTcpSocket *socket = sockets[i];
        if (socket->state() != QAbstractSocket::ConnectedState)
            socket->waitForConnected(int(qMax<qint64>(0, deadline.remainingTime())));
        ports[i].open = socket->state() == QAbstractSocket::ConnectedState;
        socket->abort();
        delete socket;
    }
}

/// What the camera said about one service in its port list: switched on,
/// switched off, or not mentioned at all — an E1 lists no RTMP port.
enum class Stated { On, Off, Silent };

Stated stated(const QString &xml, const QString &element)
{
    const QRegularExpression re(
        QStringLiteral("<%1\\b[^>]*>.*?<enable>(\\d)</enable>.*?</%1>").arg(element),
        QRegularExpression::DotMatchesEverythingOption);
    const QRegularExpressionMatch m = re.match(xml);
    if (!m.hasMatch())
        return Stated::Silent;
    return m.captured(1) == QLatin1String("1") ? Stated::On : Stated::Off;
}

} // namespace

Capabilities CameraProbe::run(const CameraConfig &camera, const QString &secret)
{
    // Baichuan where this camera is set to have it, not always on 9000: a
    // camera on another port was otherwise found to have none.
    const quint16 baichuanPort = camera.baichuanPort ? camera.baichuanPort : quint16(9000);
    QList<Port> ports{{80}, {443}, {554}, {1935}, {8000}, {baichuanPort}};
    // A camera set to a Baichuan port that is one of the others' is asked
    // once there, not twice: a duplicate would have the second answer read
    // as 9000, and the service the port really belongs to lost.
    if (baichuanPort != 9000) {
        for (int i = ports.size() - 2; i >= 0; --i)
            if (ports.at(i).number == baichuanPort)
                ports.removeAt(i);
    }
    probePorts(camera.host, ports);
    // A camera on poor Wi-Fi, or half booted after a power cut, can miss the
    // window on one port while answering on others, and what is missed here
    // stays switched off until leolink restarts. So a camera that answered at
    // all gets a second window for the ports it did not answer on. A closed
    // port refuses at once, so this costs time only for a filtered one.
    QList<Port> missed;
    for (const Port &p : std::as_const(ports))
        if (!p.open)
            missed.append(p);
    if (!missed.isEmpty() && missed.size() < ports.size()) {
        probePorts(camera.host, missed);
        for (const Port &m : std::as_const(missed))
            for (Port &p : ports)
                if (p.number == m.number && m.open)
                    p.open = true;
    }
    // Told to interpret() as 9000 whatever it is, since that is what the
    // port means there.
    QList<quint16> open;
    for (const Port &p : ports)
        if (p.open)
            open.append(p.number == baichuanPort ? quint16(9000) : p.number);

    bool login = false;
    QString portList;
    if (open.contains(9000)) {
        BaichuanClient client(camera.host, camera.user, secret, baichuanPort);
        if (client.login()) {
            login = true;
            portList = client.request(baichuan::kGetPorts);
            client.close();
        }
    }
    Capabilities caps = interpret(open, login, portList);
    caps.askedHost = camera.host;
    return caps;
}

Capabilities CameraProbe::interpret(const QList<quint16> &openPorts, bool baichuanLogin,
                                    const QString &portList)
{
    const auto open = [&openPorts](quint16 number) { return openPorts.contains(number); };

    // Nothing answering at all is a camera that is off, rebooting or out of
    // reach, not one with every service disabled. Saying so would switch off
    // everything leolink does with it until the next restart; leaving it
    // unknown keeps the old behaviour, which recovers by itself.
    if (openPorts.isEmpty())
        return {};

    Capabilities caps;
    caps.known = true;
    // A login that failed is not a camera without Baichuan. Taken for one, it
    // stayed one until leolink restarted — fixing the password changed
    // nothing — and a camera reached only that way, an E1, went dark: no
    // settings, no video, no motion. The port answering is what says it is
    // there; the login says only whether it let us in this time.
    caps.baichuan = baichuanLogin || open(9000);
    caps.unconfirmed = open(9000) && !baichuanLogin;

    // Only believed together with the port: see the class comment.
    const auto offered = [&](const QString &element, quint16 number) {
        if (!open(number))
            return false;
        return portList.isEmpty() || stated(portList, element) != Stated::Off;
    };
    caps.http = offered(QStringLiteral("HttpPort"), 80);
    caps.https = offered(QStringLiteral("HttpsPort"), 443);
    caps.rtsp = offered(QStringLiteral("RtspPort"), 554);
    caps.onvif = offered(QStringLiteral("OnvifPort"), 8000);
    // Except ONVIF, where the camera says outright it is on: a port that missed
    // the window is then a slow connection, and switching ONVIF off would end
    // the camera's motion events until leolink restarts. Wrongly believing it
    // costs only a subscription that fails, which is what leolink did for
    // every camera before it asked.
    if (!portList.isEmpty() && stated(portList, QStringLiteral("OnvifPort")) == Stated::On)
        caps.onvif = true;
    // RTMP is reached through the web server rather than directly, so its own
    // port is not what decides. Where the camera says nothing, an open 1935
    // is the only evidence there is.
    const Stated rtmp = portList.isEmpty() ? Stated::Silent
                                           : stated(portList, QStringLiteral("RtmpPort"));
    caps.rtmp = rtmp == Stated::On || (rtmp == Stated::Silent && open(1935));
    return caps;
}

QString CameraProbe::describe(const CameraConfig &camera)
{
    const Capabilities &c = camera.caps;
    if (!c.known)
        return QStringLiteral("Did not answer on any port; assuming everything "
                              "until it does");
    QStringList offers;
    if (c.http)
        offers << QStringLiteral("HTTP");
    if (c.https)
        offers << QStringLiteral("HTTPS");
    if (c.rtmp)
        offers << QStringLiteral("RTMP");
    if (c.rtsp)
        offers << QStringLiteral("RTSP");
    if (c.onvif)
        offers << QStringLiteral("ONVIF");
    if (c.baichuan)
        offers << QStringLiteral("Baichuan");
    QString line = QStringLiteral("Offers %1; video over %2")
                       .arg(offers.isEmpty() ? QStringLiteral("nothing usable")
                                             : offers.join(QStringLiteral(", ")),
                            camera.effectiveTransport());
    if (c.unconfirmed)
        line += QStringLiteral(" (the Baichuan login failed; will ask again)");
    if (camera.transport != QLatin1String("auto"))
        line += QStringLiteral(" (set by hand)");
    return line;
}

} // namespace leolink
