// One leolink per configuration: a second start hands over to the first.
#pragma once

#include <QLockFile>
#include <QObject>
#include <QString>

#include <memory>

class QLocalServer;

namespace leolink {

/// Closing the window with "Close to tray" on only hides it, and the dock then
/// shows nothing running. Starting leolink again from the menu used to start a
/// second copy beside the hidden one — two logins at every camera, two sets of
/// recordings and actions for every event. Now the second start finds the
/// first, asks it to show its window, and ends.
///
/// One per configuration file, not per user: LEOLINK_CONFIG is documented as
/// the way to run a second set of cameras, and those still run side by side.
///
/// A lock file says whether an instance is running; QLockFile notices one left
/// by a process that died, so a crash does not lock leolink out. The local
/// socket only carries the request to show the window.
class SingleInstance : public QObject {
    Q_OBJECT
public:
    /// `key` names the instance; see keyFor(). The files go in `directory`,
    /// by default the user's runtime directory.
    explicit SingleInstance(const QString &key, const QString &directory = QString(),
                            QObject *parent = nullptr);
    ~SingleInstance() override;

    /// The key for a configuration file: the same file, the same key.
    static QString keyFor(const QString &configPath);

    /// True if this is now the running instance. False if another one holds
    /// the key: it has been asked to show its window, and this one should end.
    bool claim();

signals:
    /// Another start of leolink asked for the window.
    void activationRequested();

private:
    QString m_lockPath;
    QString m_socketPath;
    std::unique_ptr<QLockFile> m_lock;
    QLocalServer *m_server = nullptr;
};

} // namespace leolink
