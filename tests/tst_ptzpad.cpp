// What is laid over a tile's picture: the buttons to turn the camera, and
// the volume.

#include <memory>

#include <QInputDialog>
#include <QMessageBox>
#include <QSignalSpy>
#include <QSlider>
#include <QTimer>
#include <QTest>
#include <QToolButton>

#include "FakeCamera.h"
#include "PtzMenu.h"
#include "PtzPad.h"
#include "ReolinkClient.h"
#include "VolumePopout.h"

using leolink::PtzMenu;
using leolink::PtzPad;
using leolink::PtzPositions;
using leolink::ReolinkClient;

namespace {

QToolButton *button(PtzPad &pad, const QString &tip)
{
    for (QToolButton *b : pad.findChildren<QToolButton *>()) {
        if (b->toolTip() == tip)
            return b;
    }
    return nullptr;
}

/// What a menu offers, a submenu's entries behind its name; "-" if it cannot
/// be chosen, "*" if it is ticked.
QStringList entries(const QMenu &menu)
{
    QStringList out;
    for (const QAction *a : menu.actions()) {
        if (a->isSeparator())
            continue;
        const QString mark = !a->isEnabled() ? QStringLiteral("-") : a->isChecked() ? QStringLiteral("*") : QString();
        if (a->menu())
            for (const QString &inner : entries(*a->menu()))
                out << mark + a->text() + QLatin1Char('/') + inner;
        else
            out << mark + a->text();
    }
    return out;
}

QAction *entry(const QMenu &menu, const QString &path)
{
    for (QAction *a : menu.actions())
        if (a->text() == path.section(QLatin1Char('/'), 0, 0))
            return a->menu() ? entry(*a->menu(), path.section(QLatin1Char('/'), 1)) : a;
    return nullptr;
}

} // namespace

class TestPtzPad : public QObject {
    Q_OBJECT

private slots:
    /// Held, not clicked: the camera turns from the press until the release,
    /// so each says what it is — the direction, then Stop.
    void heldThenLetGo()
    {
        PtzPad pad;
        pad.show();
        QSignalSpy moves(&pad, &PtzPad::moveRequested);

        QToolButton *left = button(pad, QStringLiteral("Left"));
        QVERIFY(left);
        QTest::mousePress(left, Qt::LeftButton);
        QCOMPARE(moves.count(), 1);
        QCOMPARE(moves.last().first().toString(), QStringLiteral("Left"));
        QTest::mouseRelease(left, Qt::LeftButton);
        QCOMPARE(moves.count(), 2);
        QCOMPARE(moves.last().first().toString(), QStringLiteral("Stop"));

        QToolButton *diagonal = button(pad, QStringLiteral("Down and right"));
        QVERIFY(diagonal);
        QTest::mousePress(diagonal, Qt::LeftButton);
        QCOMPARE(moves.last().first().toString(), QStringLiteral("RightDown"));
        QTest::mouseRelease(diagonal, Qt::LeftButton);
        QCOMPARE(moves.last().first().toString(), QStringLiteral("Stop"));
    }

    /// The star in the middle is for a menu, and moves nothing.
    void theStarAsksForPositions()
    {
        PtzPad pad;
        pad.show();
        QSignalSpy moves(&pad, &PtzPad::moveRequested);
        QSignalSpy asked(&pad, &PtzPad::positionsRequested);
        QToolButton *star = button(pad, QStringLiteral("Saved positions"));
        QVERIFY(star);
        QTest::mouseClick(star, Qt::LeftButton);
        QCOMPARE(asked.count(), 1);
        QCOMPARE(moves.count(), 0);
        QVERIFY(!pad.isHeld());
    }

    /// From nothing saved to a few positions, all through the menu, on a
    /// camera that remembers. Over Baichuan; the HTTP API's side of it is
    /// tst_reolinkclient's.
    void savedPositions()
    {
        FakeCamera camera(QStringLiteral("admin"), QStringLiteral("made-up"));
        camera.loadDocuments(QStringLiteral(LEOLINK_FIXTURES "/e1pro"));
        camera.setDocument(332, QStringLiteral(
            "<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<body>\n<PtzGuard version=\"1.1\">\n<channelId>0</channelId>\n"
            "<timeout>60</timeout>\n<benable>0</benable>\n<bvalid>0</bvalid>\n</PtzGuard>\n</body>\n"));
        camera.begin();
        leolink::CameraConfig config;
        config.id = QStringLiteral("a");
        config.name = QStringLiteral("Porch");
        config.host = QStringLiteral("127.0.0.1");
        config.user = QStringLiteral("admin");
        config.password = QStringLiteral("made-up");
        config.baichuanPort = camera.port();
        config.caps.known = true;
        config.caps.baichuan = true;
        ReolinkClient client;
        client.setCamera(config);
        QSignalSpy failed(&client, &ReolinkClient::ptzFailed);

        /// Chooses one entry of a menu asked for anew; what was said of it.
        const auto choose = [&](const QString &path, const QString &typed = {}) {
            QStringList said;
            PtzMenu menu(&client, QStringLiteral("Porch"), [&said](const QString &what) { said << what; });
            if (!QTest::qWaitFor([&] { return entry(menu, path) != nullptr; }, 10000))
                return QStringLiteral("not there: ") + entries(menu).join(QStringLiteral(", "));
            QTimer::singleShot(100, &menu, [typed] {
                if (auto *name = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) {
                    name->setTextValue(typed);
                    name->accept();
                } else if (auto *sure = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                    sure->button(QMessageBox::Yes)->click();
                }
            });
            entry(menu, path)->trigger();
            (void)QTest::qWaitFor([&] { return !said.isEmpty(); }, 4000);
            return said.value(0);
        };
        const auto offered = [&] {
            PtzMenu menu(&client, QStringLiteral("Porch"), [](const QString &) {});
            QSignalSpy ready(&menu, &PtzMenu::ready);
            if (!ready.wait(10000) || menu.actions().isEmpty())
                return QStringList{};
            return entries(menu);
        };

        QStringList now = offered();
        QCOMPARE(now.mid(0, 4), (QStringList{QStringLiteral("-No saved positions"), QStringLiteral("Save this position…"),
                                             QStringLiteral("-Go to the home position"),
                                             QStringLiteral("Make this the home position")}));
        QVERIFY(now.contains(QStringLiteral("-Go home by itself/*Never")));

        QCOMPARE(choose(QStringLiteral("Save this position…"), QStringLiteral("  Gate & <drive> ")),
                 QStringLiteral("Porch: position “Gate & <drive>” saved."));
        QCOMPARE(choose(QStringLiteral("Save this position…"), QStringLiteral("Yard")),
                 QStringLiteral("Porch: position “Yard” saved."));
        QCOMPARE(choose(QStringLiteral("Save this position…"), QStringLiteral(" ")), QString());
        now = offered();
        QCOMPARE(now.mid(0, 3), (QStringList{QStringLiteral("Gate && <drive>"), QStringLiteral("Yard"),
                                             QStringLiteral("Save this position…")}));

        camera.clearRequests();
        choose(QStringLiteral("Yard"));
        QVERIFY(std::any_of(camera.requests().cbegin(), camera.requests().cend(), [](const FakeCamera::Request &r) {
            return r.msg == 19 && r.body.contains(QStringLiteral("<command>toPos</command>")) &&
                   r.body.contains(QStringLiteral("<id>2</id>"));
        }));

        // Not over Baichuan: it would become where the camera points now.
        QVERIFY(!offered().join(QLatin1Char('|')).contains(QStringLiteral("Rename")));
        QCOMPARE(choose(QStringLiteral("Delete/Gate && <drive>")),
                 QStringLiteral("Porch: position “Gate & <drive>” deleted."));
        now = offered();
        QCOMPARE(now.first(), QStringLiteral("Yard"));
        QVERIFY(!now.contains(QStringLiteral("Gate && <drive>")));
        // The place that became free is the next one's.
        choose(QStringLiteral("Save this position…"), QStringLiteral("Gate"));
        QVERIFY(camera.document(190).contains(QStringLiteral("<id>1</id>\n<name>Gate</name>")));

        choose(QStringLiteral("Make this the home position"));
        QVERIFY(offered().contains(QStringLiteral("Go to the home position")));
        choose(QStringLiteral("Go home by itself/After 2 min"));
        now = offered();
        QVERIFY(now.contains(QStringLiteral("Go home by itself/*After 2 min")));
        choose(QStringLiteral("Go home by itself/Never"));
        now = offered();
        QVERIFY(now.contains(QStringLiteral("Go home by itself/*Never")));
        QVERIFY(now.contains(QStringLiteral("Go to the home position")));   // still has one
        QCOMPARE(failed.count(), 0);

        // Turned down: said, with the camera's name.
        camera.statusFor.insert(19, 400);
        QCOMPARE(choose(QStringLiteral("Delete/Yard")),
                 QStringLiteral("Porch: not done. The camera refused the change (message 19)."));
    }

    /// Gone with the camera's client, or before it is answered.
    void aMenuMayGoAtAnyTime()
    {
        auto *client = new ReolinkClient;
        leolink::CameraConfig config;
        config.host = QStringLiteral("127.0.0.1");
        config.baichuanPort = 1;
        config.caps.known = true;
        config.caps.baichuan = true;
        client->setCamera(config);
        delete new PtzMenu(client, QStringLiteral("Porch"), [](const QString &) {});
        QStringList said;
        PtzMenu menu(client, QStringLiteral("Porch"), [&said](const QString &what) { said << what; });
        QSignalSpy ready(&menu, &PtzMenu::ready);
        QVERIFY(ready.wait(10000));
        QCOMPARE(menu.actions().size(), 1);   // why it has nothing to offer
        delete client;
        QTest::qWait(50);
    }

    /// The camera gets a new client while a name is being typed: said, not
    /// swallowed.
    void aClientGoneMeanwhileIsSaid()
    {
        FakeCamera camera(QStringLiteral("admin"), QStringLiteral("made-up"));
        camera.loadDocuments(QStringLiteral(LEOLINK_FIXTURES "/e1pro"));
        camera.begin();
        leolink::CameraConfig config;
        config.host = QStringLiteral("127.0.0.1");
        config.user = QStringLiteral("admin");
        config.password = QStringLiteral("made-up");
        config.baichuanPort = camera.port();
        config.caps.known = true;
        config.caps.baichuan = true;
        auto client = std::make_unique<ReolinkClient>();
        client->setCamera(config);
        QStringList said;
        PtzMenu menu(client.get(), QStringLiteral("Porch"), [&said](const QString &what) { said << what; });
        QTRY_VERIFY_WITH_TIMEOUT(entry(menu, QStringLiteral("Save this position…")), 10000);
        QTimer::singleShot(100, &menu, [&client] {
            client.reset();
            auto *name = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
            QVERIFY(name);
            name->setTextValue(QStringLiteral("Gate"));
            name->accept();
        });
        entry(menu, QStringLiteral("Save this position…"))->trigger();
        QCOMPARE(said.size(), 1);
        QVERIFY(said.first().startsWith(QStringLiteral("Porch: not done.")));

        // Or once the name is given and the camera is at it: said too, once.
        said.clear();
        client = std::make_unique<ReolinkClient>();
        client->setCamera(config);
        PtzMenu other(client.get(), QStringLiteral("Porch"), [&said](const QString &what) { said << what; });
        QTRY_VERIFY_WITH_TIMEOUT(entry(other, QStringLiteral("Save this position…")), 10000);
        QTimer::singleShot(100, &other, [] {
            auto *name = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
            QVERIFY(name);
            name->setTextValue(QStringLiteral("Gate"));
            name->accept();
        });
        entry(other, QStringLiteral("Save this position…"))->trigger();
        QCOMPARE(said.size(), 0);
        client.reset();
        QTRY_COMPARE(said.size(), 1);
        QVERIFY(said.first().startsWith(QStringLiteral("Porch: not done.")));
    }

    /// Hidden while an arrow is held — the full-screen view hides its
    /// controls after a few idle seconds, and the PTZ toggle hides the pad.
    /// A hidden button is never released, so no Stop went out and the camera
    /// ran on to the end of its travel. Once the pad is gone, so is the move.
    void hiddenWhileHeldStops()
    {
        PtzPad pad;
        pad.show();
        QSignalSpy moves(&pad, &PtzPad::moveRequested);
        QToolButton *up = button(pad, QStringLiteral("Up"));
        QVERIFY(up);

        QTest::mousePress(up, Qt::LeftButton);
        QCOMPARE(moves.last().first().toString(), QStringLiteral("Up"));
        pad.hide();
        QCOMPARE(moves.last().first().toString(), QStringLiteral("Stop"));

        // Once only: the release that may still come is not a second Stop,
        // and showing the pad again sends nothing.
        const int sent = moves.count();
        QTest::mouseRelease(up, Qt::LeftButton);
        pad.show();
        QCOMPARE(moves.count(), sent);

        // And a press after that works as ever.
        QTest::mousePress(up, Qt::LeftButton);
        QCOMPARE(moves.last().first().toString(), QStringLiteral("Up"));
        QTest::mouseRelease(up, Qt::LeftButton);
        QCOMPARE(moves.last().first().toString(), QStringLiteral("Stop"));
    }

    /// Let go of in code — the tile stopping before it is deleted, which no
    /// hide event precedes — a held move ends with one Stop, and nothing is
    /// sent when none is held.
    void releasedInCodeStops()
    {
        PtzPad pad;
        pad.show();
        QSignalSpy moves(&pad, &PtzPad::moveRequested);
        QToolButton *left = button(pad, QStringLiteral("Left"));
        QVERIFY(left);
        QTest::mousePress(left, Qt::LeftButton);
        pad.release();
        QCOMPARE(moves.count(), 2);
        QCOMPARE(moves.last().first().toString(), QStringLiteral("Stop"));
        QVERIFY(!left->isDown());
        pad.release();
        QTest::mouseRelease(left, Qt::LeftButton);
        QCOMPARE(moves.count(), 2);
    }

    /// Hidden with nothing held sends nothing.
    void hiddenIdleSendsNothing()
    {
        PtzPad pad;
        pad.show();
        QSignalSpy moves(&pad, &PtzPad::moveRequested);
        pad.hide();
        QCOMPARE(moves.count(), 0);
    }

    void theVolumeComesOutOfItsButton()
    {
        QWidget tile;
        tile.resize(300, 200);
        QToolButton speaker(&tile), other(&tile);
        speaker.setFocusPolicy(Qt::TabFocus);
        speaker.setGeometry(270, 170, 30, 30);
        other.setGeometry(0, 170, 30, 30);
        auto *slider = new QSlider(Qt::Horizontal, &tile);
        slider->setFixedWidth(90);
        leolink::VolumePopout popout(&speaker, slider, &tile);
        QVERIFY(!popout.hasSlider());
        popout.takeSlider();
        tile.show();
        QVERIFY(QTest::qWaitForWindowExposed(&tile));
        const auto send = [](QWidget *to, QEvent::Type type, Qt::FocusReason why = Qt::TabFocusReason) {
            if (type == QEvent::Enter) {
                QEnterEvent e({5, 5}, {5, 5}, {5, 5});
                QCoreApplication::sendEvent(to, &e);
            } else if (type == QEvent::Leave) {
                QEvent e(type);
                QCoreApplication::sendEvent(to, &e);
            } else {
                QFocusEvent e(type, why);
                QCoreApplication::sendEvent(to, &e);
            }
        };

        // By the pointer: from the button on to the slider, and off.
        QVERIFY(!popout.isVisible());
        send(&speaker, QEvent::Enter);
        QVERIFY(popout.isVisible() && slider->isVisible());
        QVERIFY(tile.rect().contains(popout.geometry()));
        QCOMPARE(popout.geometry().bottom() + 1, speaker.y());
        send(&speaker, QEvent::Leave);
        send(&popout, QEvent::Enter);
        QTest::qWait(500);
        QVERIFY(popout.isVisible());
        send(&popout, QEvent::Leave);
        QTRY_VERIFY_WITH_TIMEOUT(!popout.isVisible(), 2000);

        // By the keyboard, but not because the window came to the front.
        send(&speaker, QEvent::FocusIn, Qt::ActiveWindowFocusReason);
        QVERIFY(!popout.isVisible());
        send(&speaker, QEvent::FocusIn);
        QVERIFY(popout.isVisible());
        send(&speaker, QEvent::FocusOut);
        send(slider, QEvent::FocusIn);
        QTest::qWait(500);
        QVERIFY(popout.isVisible());
        send(slider, QEvent::FocusOut);
        QTRY_VERIFY_WITH_TIMEOUT(!popout.isVisible(), 2000);

        // The wheel, and nothing to come out where the slider is elsewhere.
        slider->setValue(50);
        QWheelEvent wheel({5, 5}, {5, 5}, {}, {0, 120}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&speaker, &wheel);
        QVERIFY(slider->value() > 50);
        slider->setParent(&tile);
        send(&speaker, QEvent::Enter);
        QVERIFY(!popout.isVisible());
    }

    /// Dragged by the pointer, which then goes away: the keyboard that was on
    /// the slider is not handed on to the next camera's speaker button.
    void theVolumeKeepsToItsCamera()
    {
        QWidget window;
        window.resize(600, 200);
        struct Tile {
            explicit Tile(QWidget *in, int x) : area(in), button(&area), slider(new QSlider(Qt::Horizontal, &area)),
                                                popout(&button, slider, &area)
            {
                area.setGeometry(x, 0, 300, 200);
                button.setFocusPolicy(Qt::TabFocus);
                button.setGeometry(100, 170, 30, 30);
                popout.takeSlider();
            }
            QWidget area;
            QToolButton button;
            QSlider *slider;
            leolink::VolumePopout popout;
        } one(&window, 0), two(&window, 300);
        window.show();
        window.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QEnterEvent enter({5, 5}, {5, 5}, {5, 5});
        QCoreApplication::sendEvent(&one.button, &enter);
        QTest::mouseClick(one.slider, Qt::LeftButton);
        one.slider->setFocus(Qt::MouseFocusReason);
        QVERIFY(one.slider->hasFocus() && one.popout.isVisible());
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(&one.button, &leave);
        QTest::mouseMove(&window, {150, 20});
        QTRY_VERIFY_WITH_TIMEOUT(!one.popout.isVisible(), 2000);
        QTest::qWait(100);
        QVERIFY(!two.button.hasFocus());
        QVERIFY(!two.popout.isVisible());
    }

    /// Zoom is offered only on a camera with a zoom lens.
    void zoomOnlyWhereThereIsOne()
    {
        PtzPad pad;
        pad.show();
        QToolButton *in = button(pad, QStringLiteral("Zoom in"));
        QToolButton *out = button(pad, QStringLiteral("Zoom out"));
        QVERIFY(in && out);
        QVERIFY(!in->isVisible());
        QVERIFY(!out->isVisible());

        pad.setZoomAvailable(true);
        QVERIFY(in->isVisible());
        QSignalSpy moves(&pad, &PtzPad::moveRequested);
        QTest::mousePress(in, Qt::LeftButton);
        QTest::mouseRelease(in, Qt::LeftButton);
        QCOMPARE(moves.count(), 2);
        QCOMPARE(moves.first().first().toString(), QStringLiteral("ZoomInc"));
    }
};

QTEST_MAIN(TestPtzPad)
#include "tst_ptzpad.moc"
