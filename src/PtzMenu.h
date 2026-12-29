// The camera's saved positions and its home position, as a menu.
#pragma once

#include <QMenu>
#include <QPointer>

#include "ReolinkClient.h"

namespace leolink {

/// Asks the camera what it has when it opens, and is filled in once that is
/// answered. Whatever changes something on the camera reports how that went
/// through said(); a menu is gone by then.
class PtzMenu : public QMenu {
    Q_OBJECT

public:
    /// `client` is the one that turns the camera.
    PtzMenu(ReolinkClient *client, const QString &camera, QWidget *parent = nullptr);

    /// The longest name a camera takes.
    static constexpr int kNameLength = 31;

signals:
    void said(const QString &message);

private:
    void fill(const PtzPositions &positions);
    void askToSave();
    void askToRename(const PtzPositions::Saved &position);
    void askToDelete(const PtzPositions::Saved &position);
    /// A name from the user, or nothing if they thought better of it.
    QString askName(const QString &title, const QString &name);
    /// Says that it worked, or why it did not.
    std::function<void(const QString &error)> report(const QString &worked);

    QPointer<ReolinkClient> m_client;
    QString m_camera;
    PtzPositions m_positions;
};

} // namespace leolink
