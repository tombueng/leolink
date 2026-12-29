#include "PtzMenu.h"

#include <QActionGroup>
#include <QInputDialog>
#include <QMessageBox>

namespace leolink {

PtzMenu::PtzMenu(ReolinkClient *client, const QString &camera, QWidget *parent)
    : QMenu(parent), m_client(client), m_camera(camera)
{
    addAction(tr("Asking the camera…"))->setEnabled(false);
    client->fetchPtzPositions([self = QPointer(this)](const PtzPositions &positions,
                                                      const QString &error) {
        if (!self)
            return;
        self->clear();
        if (error.isEmpty())
            self->fill(positions);
        else
            self->addAction(error)->setEnabled(false);
    });
}

void PtzMenu::fill(const PtzPositions &positions)
{
    m_positions = positions;
    // A name is the user's: an "&" in it is no shortcut.
    const auto label = [](QString name) { return name.replace(QLatin1Char('&'), QLatin1String("&&")); };

    for (const PtzPositions::Saved &position : positions.saved) {
        connect(addAction(label(position.name)), &QAction::triggered, this, [this, id = position.id] {
            if (m_client)
                m_client->ptzToPreset(id);
        });
    }
    if (positions.saved.isEmpty())
        addAction(tr("No saved positions"))->setEnabled(false);
    addSeparator();

    QAction *save = addAction(tr("Save this position…"));
    save->setEnabled(positions.free >= 0);
    connect(save, &QAction::triggered, this, &PtzMenu::askToSave);
    if (!positions.saved.isEmpty()) {
        QMenu *rename = addMenu(tr("Rename"));
        QMenu *remove = addMenu(tr("Delete"));
        for (const PtzPositions::Saved &position : positions.saved) {
            connect(rename->addAction(label(position.name)), &QAction::triggered, this,
                    [this, position] { askToRename(position); });
            connect(remove->addAction(label(position.name)), &QAction::triggered, this,
                    [this, position] { askToDelete(position); });
        }
    }
    if (!positions.canHome)
        return;

    addSeparator();
    QAction *go = addAction(tr("Go to the home position"));
    go->setEnabled(positions.hasHome);
    connect(go, &QAction::triggered, this, [this] {
        if (m_client)
            m_client->ptzGoHome();
    });
    connect(addAction(tr("Make this the home position")), &QAction::triggered, this, [this] {
        if (m_client)
            m_client->savePtzHome(report(tr("%1: this is the home position now.").arg(m_camera)));
    });
    QMenu *back = addMenu(tr("Go home by itself"));
    back->setEnabled(positions.hasHome);
    auto *one = new QActionGroup(back);
    QList<int> after{0, 10, 30, 60, 120, 300};
    if (!after.contains(positions.homeAfter))   // set in Reolink's own app
        after.insert(std::upper_bound(after.begin(), after.end(), positions.homeAfter), positions.homeAfter);
    for (const int seconds : std::as_const(after)) {
        QAction *choice = back->addAction(
            seconds == 0        ? tr("Never")
            : seconds % 60 == 0 ? tr("After %1 min").arg(seconds / 60)
                                : tr("After %1 s").arg(seconds));
        choice->setCheckable(true);
        choice->setChecked(seconds == positions.homeAfter);
        one->addAction(choice);
        connect(choice, &QAction::triggered, this, [this, seconds] {
            if (m_client)
                m_client->setPtzHomeAfter(seconds, report(tr("%1: saved.").arg(m_camera)));
        });
    }
}

std::function<void(const QString &)> PtzMenu::report(const QString &worked)
{
    return [self = QPointer(this), worked, camera = m_camera](const QString &error) {
        if (self)
            emit self->said(error.isEmpty() ? worked : tr("%1: not done. %2").arg(camera, error));
    };
}

QString PtzMenu::askName(const QString &title, const QString &name)
{
    QInputDialog dialog(parentWidget());
    dialog.setWindowTitle(title);
    dialog.setLabelText(tr("Name:"));
    dialog.setTextValue(name);
    if (dialog.exec() != QDialog::Accepted)
        return {};
    return dialog.textValue().simplified().left(kNameLength);
}

void PtzMenu::askToSave()
{
    const QString name = askName(tr("Save this position"), {});
    if (!name.isEmpty() && m_client)
        m_client->savePtzPosition(m_positions.free, name,
                                  report(tr("%1: position “%2” saved.").arg(m_camera, name)));
}

void PtzMenu::askToRename(const PtzPositions::Saved &position)
{
    const QString name = askName(tr("Rename position"), position.name);
    if (!name.isEmpty() && name != position.name && m_client)
        m_client->renamePtzPosition(position.id, name,
                                    report(tr("%1: position “%2” saved.").arg(m_camera, name)));
}

void PtzMenu::askToDelete(const PtzPositions::Saved &position)
{
    if (QMessageBox::question(parentWidget(), tr("Delete position"),
                              tr("Delete the position “%1”?").arg(position.name)) == QMessageBox::Yes &&
        m_client)
        m_client->deletePtzPosition(position.id,
                                    report(tr("%1: position “%2” deleted.").arg(m_camera, position.name)));
}

} // namespace leolink
