// The buttons laid over a tile's picture to turn the camera.

#include <QSignalSpy>
#include <QTest>
#include <QToolButton>

#include "PtzPad.h"

using leolink::PtzPad;

namespace {

QToolButton *button(PtzPad &pad, const QString &tip)
{
    for (QToolButton *b : pad.findChildren<QToolButton *>()) {
        if (b->toolTip() == tip)
            return b;
    }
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
