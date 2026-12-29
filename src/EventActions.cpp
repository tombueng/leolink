#include "EventActions.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProcessEnvironment>
#include <QUrl>

#include "HttpApiLink.h"
#include "Log.h"
#include "MqttPublisher.h"

namespace leolink {

namespace {

/// A webhook server that accepts the connection and never answers held it
/// for good. Qt allows six connections to a host, so after six of those every
/// later webhook to it queued behind them, for ever, and said nothing.
int &webhookTimeoutMs()
{
    static int ms = 10000;
    return ms;
}

const char *shellVariable(QChar placeholder)
{
    switch (placeholder.unicode()) {
    case 'n': return "LEOLINK_CAMERA";
    case 'i': return "LEOLINK_ID";
    case 'h': return "LEOLINK_HOST";
    case 't': return "LEOLINK_TIME";
    case 'e': return "LEOLINK_EVENT";
    case 's': return "LEOLINK_STATE";
    case 'f': return "LEOLINK_RECORDING";
    case 'p': return "LEOLINK_IMAGE";
    case 'o': return "LEOLINK_DETECTED";
    default: return nullptr;
    }
}

} // namespace

EventDispatcher::EventDispatcher(QObject *parent)
    : QObject(parent), m_net(new QNetworkAccessManager(this)),
      m_mqtt(new MqttPublisher(this))
{
    connect(m_mqtt, &MqttPublisher::failed, this, [this](const QString &reason) {
        LEO_WARN(Event, QStringLiteral("MQTT"), reason);
        emit actionFailed(QStringLiteral("MQTT"), reason);
    });
    connect(m_mqtt, &MqttPublisher::published, this, [this](const QString &topic) {
        LEO_INFO(Event, QStringLiteral("MQTT"),
                 QStringLiteral("Published to %1").arg(topic));
        emit actionSucceeded(QStringLiteral("MQTT → %1").arg(topic));
    });
}

QString EventDispatcher::expand(const QString &tmpl, const EventContext &c)
{
    // In one pass. Replacing each placeholder in turn expanded what the
    // earlier ones had put in: a camera called "Hall 100%" followed by a
    // timestamp came out as "Hall 100" and then the time.
    QString out;
    out.reserve(tmpl.size());
    for (int i = 0; i < tmpl.size(); ++i) {
        if (tmpl.at(i) != QLatin1Char('%') || i + 1 == tmpl.size()) {
            out += tmpl.at(i);
            continue;
        }
        switch (tmpl.at(i + 1).unicode()) {
        case 'n': out += c.cameraName; break;
        case 'i': out += c.cameraId; break;
        case 'h': out += c.host; break;
        case 't': out += c.timestamp; break;
        case 'e': out += c.eventType; break;
        case 's': out += c.active ? QStringLiteral("on") : QStringLiteral("off"); break;
        case 'f': out += c.recordingPath; break;
        case 'p': out += c.imagePath; break;
        case 'o': out += c.kinds.join(QLatin1Char(',')); break;
        default:
            out += tmpl.at(i);
            continue;   // not a placeholder: the next character stays as it is
        }
        ++i;
    }
    return out;
}

QString EventDispatcher::shellCommand(const QString &tmpl)
{
    QString out;
    QChar quote;   // ' or " while inside one
    for (int i = 0; i < tmpl.size(); ++i) {
        const QChar ch = tmpl.at(i);
        const bool more = i + 1 < tmpl.size();
        if (ch == QLatin1Char('\\') && quote != QLatin1Char('\'') && more) {
            out += ch;
            out += tmpl.at(++i);
            continue;
        }
        if (ch == QLatin1Char('\'') || ch == QLatin1Char('"')) {
            if (quote.isNull())
                quote = ch;
            else if (quote == ch)
                quote = QChar();
        }
        const char *variable =
            ch == QLatin1Char('%') && more ? shellVariable(tmpl.at(i + 1)) : nullptr;
        if (!variable) {
            out += ch;
            continue;
        }
        ++i;
        const QString reference = QStringLiteral("${%1}").arg(QLatin1String(variable));
        if (quote == QLatin1Char('"'))
            out += reference;
        else if (quote == QLatin1Char('\''))
            out += QStringLiteral("'\"%1\"'").arg(reference);
        else
            out += QStringLiteral("\"%1\"").arg(reference);
    }
    return out;
}

QByteArray EventDispatcher::defaultPayload(const EventContext &c)
{
    QJsonObject o;
    o[QStringLiteral("camera")] = c.cameraName;
    o[QStringLiteral("cameraId")] = c.cameraId;
    o[QStringLiteral("host")] = c.host;
    o[QStringLiteral("event")] = c.eventType;
    o[QStringLiteral("state")] = c.active ? QStringLiteral("on")
                                          : QStringLiteral("off");
    o[QStringLiteral("time")] = c.timestamp;
    if (!c.recordingPath.isEmpty())
        o[QStringLiteral("recording")] = c.recordingPath;
    if (!c.imagePath.isEmpty())
        o[QStringLiteral("image")] = c.imagePath;
    if (!c.kinds.isEmpty())
        o[QStringLiteral("detected")] = QJsonArray::fromStringList(c.kinds);
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

void EventDispatcher::dispatch(const ActionConfig &actions,
                               const EventContext &context)
{
    // One line per event saying what was asked for. "Nothing happened when
    // motion was detected" is the commonest complaint about this kind of
    // program, and half the time the answer is that nothing was configured.
    QStringList planned;
    if (actions.runCommand && !actions.command.isEmpty())
        planned << QStringLiteral("command");
    if (actions.callWebhook && !actions.webhookUrl.isEmpty())
        planned << QStringLiteral("webhook");
    if (actions.publishMqtt && !actions.mqttHost.isEmpty())
        planned << QStringLiteral("mqtt");
    LEO_INFO(Event, context.cameraName,
             QStringLiteral("%1 %2 → %3")
                 .arg(context.eventType,
                      context.active ? QStringLiteral("started")
                                     : QStringLiteral("ended"),
                      planned.isEmpty() ? QStringLiteral("no actions configured")
                                        : planned.join(QStringLiteral(", "))));

    if (actions.runCommand && !actions.command.isEmpty())
        runCommand(actions, context);
    if (actions.callWebhook && !actions.webhookUrl.isEmpty())
        callWebhook(actions, context);
    if (actions.publishMqtt && !actions.mqttHost.isEmpty())
        publishMqtt(actions, context);
}

void EventDispatcher::runCommand(const ActionConfig &actions,
                                 const EventContext &context)
{
    const QString command = expand(actions.command, context);
    QProcess process;
    process.setProgram(QStringLiteral("/bin/sh"));
    process.setArguments({QStringLiteral("-c"), shellCommand(actions.command)});
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    for (const QChar placeholder : QStringLiteral("nihtesfpo"))
        environment.insert(QLatin1String(shellVariable(placeholder)),
                           expand(QStringLiteral("%") + placeholder, context));
    process.setProcessEnvironment(environment);
    // Detached, because a hook that blocks must not stall the video.
    if (!process.startDetached()) {
        LEO_WARN(Event, context.cameraName,
                 QStringLiteral("Command could not be started: %1").arg(command));
        emit actionFailed(tr("Command"), tr("could not be started"));
        return;
    }
    // For reading only: what ran has the values as variables.
    LEO_INFO(Event, context.cameraName,
             QStringLiteral("Ran: %1").arg(command));
    emit actionSucceeded(tr("Command"));
}

void EventDispatcher::setWebhookTimeout(int ms)
{
    webhookTimeoutMs() = ms;
}

void EventDispatcher::callWebhook(const ActionConfig &actions,
                                  const EventContext &context)
{
    const QUrl url(expand(actions.webhookUrl, context));
    if (!url.isValid()) {
        LEO_WARN(Event, context.cameraName,
                 QStringLiteral("Webhook URL is not valid: %1")
                     .arg(actions.webhookUrl));
        emit actionFailed(tr("Webhook"), tr("invalid URL"));
        return;
    }

    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("leolink/" LEOLINK_VERSION));
    request.setTransferTimeout(webhookTimeoutMs());

    const QByteArray body = actions.webhookBody.isEmpty()
                                ? defaultPayload(context)
                                : expand(actions.webhookBody, context).toUtf8();
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      actions.webhookBody.isEmpty()
                          ? QStringLiteral("application/json")
                          : QStringLiteral("text/plain; charset=utf-8"));

    QNetworkReply *reply = nullptr;
    const QString method = actions.webhookMethod.toUpper();
    if (method == QLatin1String("GET"))
        reply = m_net->get(request);
    else if (method == QLatin1String("PUT"))
        reply = m_net->put(request, body);
    else
        reply = m_net->post(request, body);

    const QString camera = context.cameraName;
    LEO_DEBUG(Event, camera,
              QStringLiteral("%1 %2, %3 bytes").arg(method, url.toString())
                  .arg(body.size()));

    connect(reply, &QNetworkReply::finished, this, [this, reply, url, camera] {
        reply->deleteLater();
        const int status =
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError) {
            LEO_WARN(Event, camera,
                     QStringLiteral("Webhook to %1 failed (HTTP %2): %3")
                         .arg(url.host()).arg(status).arg(HttpApiLink::errorText(reply)));
            emit actionFailed(tr("Webhook"), HttpApiLink::errorText(reply));
            return;
        }
        LEO_INFO(Event, camera,
                 QStringLiteral("Webhook to %1 answered HTTP %2")
                     .arg(url.host()).arg(status));
        emit actionSucceeded(tr("Webhook → %1").arg(url.host()));
    });
}

void EventDispatcher::publishMqtt(const ActionConfig &actions,
                                  const EventContext &context)
{
    MqttPublisher::Settings settings;
    settings.host = actions.mqttHost;
    settings.port = quint16(actions.mqttPort);
    settings.topic = expand(actions.mqttTopic, context);
    settings.username = actions.mqttUser;
    settings.password = actions.mqttPassword;
    settings.retain = actions.mqttRetain;
    settings.subject = context.eventType;
    settings.clientId =
        QStringLiteral("leolink-%1").arg(context.cameraId.left(8));

    const QByteArray payload = actions.mqttPayload.isEmpty()
                                   ? defaultPayload(context)
                                   : expand(actions.mqttPayload, context).toUtf8();
    LEO_DEBUG(Event, context.cameraName,
              QStringLiteral("MQTT %1:%2 topic %3, %4 bytes")
                  .arg(settings.host).arg(settings.port).arg(settings.topic)
                  .arg(payload.size()));
    m_mqtt->publish(settings, payload);
}

} // namespace leolink
