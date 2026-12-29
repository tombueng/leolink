#include "HttpApiLink.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QFileDevice>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QSslConfiguration>
#include <QTimer>
#include <QUrlQuery>

#include "Log.h"

namespace leolink {

namespace {

/// How long to wait for a camera to acknowledge a logout. Long enough for a
/// device on the same network, short enough that one which has vanished does
/// not hold up closing the window.
constexpr int kLogoutWaitMs = 700;

/// Set once the application has been asked to quit: from then on there may
/// be no event loop left to carry a request out, so a logout is waited for.
bool &quitting()
{
    static bool flag = false;
    return flag;
}

int &requestTimeoutMs()
{
    static int timeout = 60000;
    return timeout;
}

std::function<QNetworkAccessManager *(QObject *)> &networkFactory()
{
    static std::function<QNetworkAccessManager *(QObject *)> factory;
    return factory;
}

QNetworkAccessManager *makeNetwork(QObject *owner)
{
    return networkFactory() ? networkFactory()(owner) : new QNetworkAccessManager(owner);
}

QByteArray body(const QString &command, const QJsonObject &param, int action)
{
    QJsonObject entry;
    entry[QStringLiteral("cmd")] = command;
    entry[QStringLiteral("action")] = action;
    entry[QStringLiteral("param")] = param;
    return QJsonDocument(QJsonArray{entry}).toJson(QJsonDocument::Compact);
}

} // namespace

HttpApiLink::HttpApiLink(QObject *owner) : m_net(makeNetwork(owner))
{
    static const bool hooked = [] {
        if (QCoreApplication *app = QCoreApplication::instance())
            QObject::connect(app, &QCoreApplication::aboutToQuit, [] { quitting() = true; });
        return true;
    }();
    Q_UNUSED(hooked);
}

void HttpApiLink::setQuitting(bool quitting)
{
    leolink::quitting() = quitting;
}

void HttpApiLink::setNetworkFactory(std::function<QNetworkAccessManager *(QObject *)> factory)
{
    networkFactory() = std::move(factory);
}

void HttpApiLink::setToken(const QString &token)
{
    m_token = token;
    Log::addSecret(token);
}

void HttpApiLink::setRequestTimeout(int ms)
{
    requestTimeoutMs() = ms;
}

int HttpApiLink::requestTimeout()
{
    return requestTimeoutMs();
}

QNetworkAccessManager *HttpApiLink::createNetwork(QObject *owner)
{
    return makeNetwork(owner);
}

void HttpApiLink::secure(QNetworkRequest &request) const
{
    if (!m_camera.effectiveHttps())
        return;
    // Cameras ship a self-signed certificate; refusing it would make HTTPS
    // unusable on every device out there.
    QSslConfiguration ssl = QSslConfiguration::defaultConfiguration();
    ssl.setPeerVerifyMode(QSslSocket::VerifyNone);
    request.setSslConfiguration(ssl);
}

QUrl HttpApiLink::apiUrl(const QString &command, bool withToken) const
{
    QUrl url;
    url.setScheme(m_camera.effectiveHttps() ? QStringLiteral("https") : QStringLiteral("http"));
    url.setHost(m_camera.host);
    url.setPath(QStringLiteral("/cgi-bin/api.cgi"));

    QUrlQuery q;
    q.addQueryItem(QStringLiteral("cmd"), command);
    if (withToken && !m_token.isEmpty())
        q.addQueryItem(QStringLiteral("token"), m_token);
    url.setQuery(q);
    return url;
}

QNetworkReply *HttpApiLink::get(const QUrl &url)
{
    QNetworkRequest request(url);
    secure(request);
    request.setTransferTimeout(requestTimeoutMs());
    return m_net->get(request);
}

QString HttpApiLink::errorText(const QNetworkReply *reply)
{
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status < 400)
        return reply->errorString();
    return QStringLiteral("HTTP %1 %2")
        .arg(status)
        .arg(reply->attribute(QNetworkRequest::HttpReasonPhraseAttribute).toString())
        .trimmed();
}

void HttpApiLink::save(QNetworkReply *reply, QFileDevice *file, QObject *context,
                       const std::function<void(const QString &error)> &done)
{
    QObject::connect(reply, &QNetworkReply::readyRead, context, [reply, file] {
        if (file->write(reply->readAll()) < 0)
            reply->abort();
    });
    QObject::connect(reply, &QNetworkReply::finished, context, [reply, file, done] {
        reply->deleteLater();
        if (reply->isReadable())
            file->write(reply->readAll());
        if (!file->flush() || file->error() != QFileDevice::NoError)
            done(file->errorString());
        else
            done(reply->error() == QNetworkReply::NoError ? QString() : errorText(reply));
    });
}

void HttpApiLink::send(const QString &command, const QJsonObject &param, int action,
                       QObject *context, Done done)
{
    QNetworkRequest req(apiUrl(command));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    secure(req);
    // A camera that loses power mid-request never answers, and its slot in the
    // host's queue would stay taken.
    req.setTransferTimeout(requestTimeoutMs());

    const QByteArray payload = body(command, param, action);
    LEO_DEBUG(Api, m_camera.label(),
              QStringLiteral("→ %1 action=%2 session=%3 %4")
                  .arg(command).arg(action)
                  .arg(m_token.isEmpty()
                           ? QStringLiteral("none")
                           : QStringLiteral("%1 chars").arg(m_token.size()))
                  .arg(param.isEmpty() ? QString()
                                       : QString::fromUtf8(payload)));

    const QString tokenUsed = m_token;
    QNetworkReply *reply = m_net->post(req, payload);
    QObject::connect(reply, &QNetworkReply::finished, context,
                     [this, reply, tokenUsed, done] {
        reply->deleteLater();
        LinkReply r;
        r.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

        if (reply->error() != QNetworkReply::NoError) {
            // 502 and 503 are answers, not network faults. Newer Reolink
            // firmware returns them instead of a JSON error whenever it is
            // unhappy — too many sessions, a parameter it did not expect, a
            // request while it is busy.
            r.kind = r.status == 502 || r.status == 503 ? LinkReply::Kind::Busy
                                                         : LinkReply::Kind::Unreachable;
            r.detail = errorText(reply);
            done(r);
            return;
        }

        const QByteArray raw = reply->readAll();
        const QJsonDocument doc = QJsonDocument::fromJson(raw);
        if (!doc.isArray() || doc.array().isEmpty()) {
            r.kind = LinkReply::Kind::Garbled;
            r.detail = QString::fromUtf8(raw.left(400));
            done(r);
            return;
        }

        r.entry = doc.array().first().toObject();
        if (r.entry.value(QStringLiteral("code")).toInt(-1) == 0) {
            r.kind = LinkReply::Kind::Ok;
            r.detail = QString::number(raw.size());
            done(r);
            return;
        }

        const QJsonObject err = r.entry.value(QStringLiteral("error")).toObject();
        r.rspCode = err.value(QStringLiteral("rspCode")).toInt();
        r.detail = err.value(QStringLiteral("detail")).toString();
        // A token has a lease, and a client kept around for days — the status
        // poller, for one — will outlive it. The session is forgotten only if
        // nobody has already replaced it: twenty requests failing on one
        // expired session must not each throw away the new one.
        if (!tokenUsed.isEmpty() && (r.rspCode == -6 || r.rspCode == -27)) {
            r.kind = LinkReply::Kind::Expired;
            if (m_token == tokenUsed)
                m_token.clear();
        } else {
            r.kind = LinkReply::Kind::Refused;
        }
        done(r);
    });
}

void HttpApiLink::releaseSession()
{
    if (m_token.isEmpty())
        return;

    // Sessions are a scarce resource on these cameras — six or eight for the
    // whole device, shared with the phone app and the web interface — and they
    // are only freed by logging out or by waiting for the lease to lapse.
    // Without this, every settings dialog and every snapshot left one behind
    // until the camera answered -5 "max session" and appeared to be broken.
    //
    // Sent detached: this runs from the destructor, so nothing owned by the
    // client may outlive the call. Nobody waits for the answer; there is
    // nothing useful to do with it.
    const QUrl url = apiUrl(QStringLiteral("Logout"));
    m_token.clear();

    auto *net = new QNetworkAccessManager;
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    secure(request);
    QNetworkReply *reply = net->post(request, body(QStringLiteral("Logout"), {}, 0));
    const QString label = m_camera.label();

    // While leolink runs, the event loop carries the request out, and nothing
    // waits for it. Waiting here ran an event loop inside whichever destructor
    // let the session go — a dialog's, with its own fields already destroyed —
    // and everything else queued by then was handed to it: answers, timers,
    // a network scan ending.
    if (!quitting()) {
        QObject::connect(reply, &QNetworkReply::finished, net, [reply, net, label] {
            LEO_DEBUG(Api, label,
                      reply->error() == QNetworkReply::NoError
                          ? QStringLiteral("Logout acknowledged, session released")
                          : QStringLiteral("Logout not acknowledged: %1")
                                .arg(reply->errorString()));
            reply->deleteLater();
            net->deleteLater();
        });
        QTimer::singleShot(kLogoutWaitMs * 10, net, [net] { net->deleteLater(); });
        return;
    }

    // On the way out, waited for, briefly: the last destructors run as the
    // application is shutting down, when there is no longer an event loop to
    // carry the request out of the process. The session would then be held for
    // its full hour — the very thing this exists to prevent.
    //
    // User input is excluded so a half-destroyed dialog cannot be clicked, and
    // the wait is capped: a camera that has gone off the network must not stop
    // the program from closing.
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QTimer::singleShot(kLogoutWaitMs, &loop, &QEventLoop::quit);
    loop.exec(QEventLoop::ExcludeUserInputEvents);

    const bool acknowledged = reply->isFinished();
    reply->deleteLater();
    net->deleteLater();

    LEO_DEBUG(Api, label,
              acknowledged ? QStringLiteral("Logout acknowledged, session released")
                           : QStringLiteral("Logout sent, no answer within %1 ms")
                                 .arg(kLogoutWaitMs));
}

} // namespace leolink
