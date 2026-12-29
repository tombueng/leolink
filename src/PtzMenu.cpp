#include "PtzMenu.h"

#include <algorithm>
#include <memory>
#include <utility>

#include <QActionGroup>
#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>

namespace leolink {

PtzMenu::PtzMenu(ReolinkClient *client, const QString &camera, const Say &say, QWidget *parent)
    : QMenu(parent), m_client(client), m_camera(camera), m_say(say)
{
    client->fetchPtzPositions([self = QPointer(this)](const PtzPositions &positions,
                                                      const QString &error) {
        if (!self)
            return;
        if (error.isEmpty())
            self->fill(positions);
        else
            self->addAction(error)->setEnabled(false);
        emit self->ready();
    });
}

void PtzMenu::fill(const PtzPositions &positions)
{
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
    save->setEnabled(!positions.free.isEmpty());
    connect(save, &QAction::triggered, this, &PtzMenu::askToSave);
    if (!positions.saved.isEmpty()) {
        QMenu *rename = positions.canRename ? addMenu(tr("Rename")) : nullptr;
        QMenu *remove = addMenu(tr("Delete"));
        for (const PtzPositions::Saved &position : positions.saved) {
            if (rename)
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
        change(tr("%1: this is the home position now.").arg(m_camera),
               [](ReolinkClient &c, const ReolinkClient::Told &done) { c.savePtzHome(done); });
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
            change(tr("%1: saved.").arg(m_camera), [seconds](ReolinkClient &c, const ReolinkClient::Told &done) {
                c.setPtzHomeAfter(seconds, done);
            });
        });
    }
}

void PtzMenu::change(const QString &worked,
                     const std::function<void(ReolinkClient &, const ReolinkClient::Told &)> &what)
{
    // Said once, whatever happens: a client that goes while the camera is
    // still at it drops the question, and this with it.
    struct Outcome {
        Say say;
        QString worked, camera;
        void tell(const QString &error)
        {
            if (const Say once = std::exchange(say, nullptr))
                once(error.isEmpty() ? worked : tr("%1: not done. %2").arg(camera, error));
        }
        ~Outcome() { tell(tr("Its settings have changed meanwhile.")); }
    };
    const auto outcome = std::make_shared<Outcome>();
    outcome->say = m_say;
    outcome->worked = worked;
    outcome->camera = m_camera;
    const auto told = [outcome](const QString &error) { outcome->tell(error); };
    if (m_client)
        what(*m_client, told);
    else
        told(tr("Its settings have changed meanwhile."));
}

QString PtzMenu::askName(const QString &title, const QString &name)
{
    QInputDialog dialog(parentWidget());
    dialog.setWindowTitle(title);
    dialog.setLabelText(tr("Name:"));
    dialog.setTextValue(name);
    if (auto *edit = dialog.findChild<QLineEdit *>())
        edit->setMaxLength(kNameLength);
    if (dialog.exec() != QDialog::Accepted)
        return {};
    return dialog.textValue().simplified();
}

void PtzMenu::askToSave()
{
    const QString name = askName(tr("Save this position"), {});
    if (name.isEmpty())
        return;
    change(tr("%1: position “%2” saved.").arg(m_camera, name),
           [name](ReolinkClient &c, const ReolinkClient::Told &done) { c.savePtzPosition(name, done); });
}

void PtzMenu::askToRename(const PtzPositions::Saved &position)
{
    const QString name = askName(tr("Rename position"), position.name);
    if (name.isEmpty() || name == position.name)
        return;
    change(tr("%1: position “%2” saved.").arg(m_camera, name),
           [name, id = position.id](ReolinkClient &c, const ReolinkClient::Told &done) {
        c.renamePtzPosition(id, name, done);
    });
}

void PtzMenu::askToDelete(const PtzPositions::Saved &position)
{
    if (QMessageBox::question(parentWidget(), tr("Delete position"),
                              tr("Delete the position “%1”?").arg(position.name)) != QMessageBox::Yes)
        return;
    change(tr("%1: position “%2” deleted.").arg(m_camera, position.name),
           [id = position.id](ReolinkClient &c, const ReolinkClient::Told &done) {
        c.deletePtzPosition(id, done);
    });
}

} // namespace leolink
