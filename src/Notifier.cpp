#include "Notifier.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QVariantMap>

namespace leolink {

namespace {
const QString kService = QStringLiteral("org.freedesktop.Notifications");
const QString kPath = QStringLiteral("/org/freedesktop/Notifications");
} // namespace

Notifier::Notifier(QObject *parent) : QObject(parent)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    bus.connect(kService, kPath, kService, QStringLiteral("ActionInvoked"), this,
                SLOT(onAction(uint,QString)));
    bus.connect(kService, kPath, kService, QStringLiteral("ActivationToken"), this,
                SLOT(onToken(uint,QString)));
    bus.connect(kService, kPath, kService, QStringLiteral("NotificationClosed"), this,
                SLOT(onClosed(uint,uint)));
}

void Notifier::show(const QString &key, const QString &title, const QString &body)
{
    if (m_ids.contains(key) && m_ids.value(key) == 0)
        m_waiting.insert(key, {title, body});
    else
        send(key, {title, body});
}

void Notifier::send(const QString &key, const Message &message)
{
    QDBusMessage call = QDBusMessage::createMethodCall(kService, kPath, kService,
                                                       QStringLiteral("Notify"));
    // The body may be read as markup.
    call << QCoreApplication::applicationName() << m_ids.value(key, 0u)
         << QStringLiteral(LEOLINK_APP_ID) << message.title << message.body.toHtmlEscaped()
         << QStringList{QStringLiteral("default"), tr("Open")}
         << QVariantMap{{QStringLiteral("desktop-entry"), QStringLiteral(LEOLINK_APP_ID)}} << -1;
    m_ids.insert(key, 0);
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, key, watcher] {
        watcher->deleteLater();
        const QDBusPendingReply<uint> reply = *watcher;
        if (reply.isError())
            m_ids.remove(key);
        else
            m_ids.insert(key, reply.value());
        if (m_waiting.contains(key))
            send(key, m_waiting.take(key));
    });
}

void Notifier::onAction(uint id, const QString &)
{
    // Every application's come by here.
    if (const QString key = m_ids.key(id); id != 0 && !key.isEmpty())
        emit clicked(key);
}

void Notifier::onToken(uint id, const QString &token)
{
    // What lets a window come forward on Wayland; Qt takes it from here.
    if (id != 0 && !m_ids.key(id).isEmpty())
        qputenv("XDG_ACTIVATION_TOKEN", token.toUtf8());
}

void Notifier::onClosed(uint id, uint)
{
    if (const QString key = m_ids.key(id); id != 0 && !key.isEmpty())
        m_ids.remove(key);
}

} // namespace leolink
