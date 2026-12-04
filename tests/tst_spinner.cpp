// The connecting spinner: what it repaints while it turns.

#include <QPaintEvent>
#include <QTest>

#include "Spinner.h"

using leolink::Spinner;

namespace {

/// Records the area of every paint event the spinner gets.
class PaintCounter : public QObject {
public:
    QList<QRect> rects;

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::Paint)
            rects.append(static_cast<QPaintEvent *>(event)->rect());
        return false;
    }
};

} // namespace

class TestSpinner : public QObject {
    Q_OBJECT

private slots:
    /// It turned by repainting the whole tile 25 times a second, for as long
    /// as a camera stayed unreachable. Only the ring moves.
    void turningRepaintsOnlyTheRing()
    {
        Spinner spinner;
        spinner.setText(QStringLiteral("connecting…"));
        spinner.resize(960, 540);
        PaintCounter counter;
        spinner.installEventFilter(&counter);
        spinner.show();
        QVERIFY(QTest::qWaitForWindowExposed(&spinner));
        QTRY_VERIFY(!counter.rects.isEmpty());
        counter.rects.clear();

        QTest::qWait(400);   // about ten steps
        QVERIFY(counter.rects.size() >= 3);
        const int whole = spinner.width() * spinner.height();
        for (const QRect &rect : std::as_const(counter.rects)) {
            // The ring at this size is 64 px across, plus its stroke.
            QVERIFY2(rect.width() * rect.height() < whole / 20,
                     qPrintable(QStringLiteral("repainted %1x%2")
                                    .arg(rect.width()).arg(rect.height())));
        }
    }

    /// Anything else that changes, such as the text, still repaints it all.
    void aNewTextRepaintsTheWhole()
    {
        Spinner spinner;
        spinner.resize(640, 360);
        PaintCounter counter;
        spinner.installEventFilter(&counter);
        spinner.show();
        QVERIFY(QTest::qWaitForWindowExposed(&spinner));
        QTRY_VERIFY(!counter.rects.isEmpty());
        counter.rects.clear();
        spinner.setText(QStringLiteral("camera is reconfiguring…"));
        QTRY_VERIFY(std::any_of(counter.rects.cbegin(), counter.rects.cend(),
                                [&spinner](const QRect &r) { return r == spinner.rect(); }));
    }
};

QTEST_MAIN(TestSpinner)
#include "tst_spinner.moc"
