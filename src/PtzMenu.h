// The camera's saved positions and its home position, as a menu.
#pragma once

#include <functional>

#include <QMenu>
#include <QPointer>

#include "ReolinkClient.h"

namespace leolink {

/// Asks the camera what it has, and is ready() to be shown once that is
/// answered: shown before, it would grow past the end of the screen. How a
/// change on the camera went is told through `say`, which may be after the menu
/// has gone.
class PtzMenu : public QMenu {
    Q_OBJECT

public:
    using Say = std::function<void(const QString &)>;
    /// `client` is the one that turns the camera.
    PtzMenu(ReolinkClient *client, const QString &camera, const Say &say, QWidget *parent = nullptr);

    /// The longest name a camera takes.
    static constexpr int kNameLength = 31;

signals:
    void ready();

private:
    void fill(const PtzPositions &positions);
    void askToSave();
    void askToRename(const PtzPositions::Saved &position);
    void askToDelete(const PtzPositions::Saved &position);
    /// A name from the user, or nothing if they thought better of it.
    QString askName(const QString &title, const QString &name);
    /// Does something with the client, if it is still there: a camera whose
    /// settings change meanwhile gets a new one. Says that it worked, or why
    /// it did not.
    void change(const QString &worked,
                const std::function<void(ReolinkClient &, const ReolinkClient::Told &)> &what);

    QPointer<ReolinkClient> m_client;
    QString m_camera;
    Say m_say;
};

} // namespace leolink
