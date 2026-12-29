// The desktop's notifications, and which of them was clicked.
#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>

namespace leolink {

/// Shows notifications through org.freedesktop.Notifications.
///
/// Not through the tray icon: that needs one, cannot say which message was
/// clicked, and shows a new one each time. Here a message has a key, and the
/// next with the same key takes its place on the screen: a busy street is one
/// notification that is up to date, not fifty.
///
/// Without a notification service nothing happens.
class Notifier : public QObject {
    Q_OBJECT

public:
    explicit Notifier(QObject *parent = nullptr);

    void show(const QString &key, const QString &title, const QString &body);
    /// Takes back what it says, if it is still there.
    void withdraw(const QString &key);

signals:
    void clicked(const QString &key);

private slots:
    void onAction(uint id, const QString &action);
    void onToken(uint id, const QString &token);
    void onClosed(uint id, uint reason);

private:
    struct Message {
        QString title;
        QString body;
    };
    void send(const QString &key, const Message &message);

    QHash<QString, uint> m_ids;
    QSet<QString> m_asked;               ///< the service has not answered yet
    QHash<QString, Message> m_waiting;   ///< came in the meantime; only the last counts
};

} // namespace leolink
