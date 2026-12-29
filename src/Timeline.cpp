#include "Timeline.h"

#include <utility>

#include <QHelpEvent>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QStyleOptionFocusRect>
#include <QToolTip>

namespace leolink {

Timeline::Timeline(QWidget *parent) : QAbstractSlider(parent)
{
    setOrientation(Qt::Horizontal);
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setSingleStep(10);
    setPageStep(600);
    setAccessibleName(tr("Time of day"));
    setDay(QDate::currentDate());
    // The keys, the wheel and a screen reader all end up here.
    connect(this, &QAbstractSlider::actionTriggered, this, [this](int action) {
        m_stepping = action >= SliderSingleStepAdd && action <= SliderPageStepSub;
    });
    connect(this, &QAbstractSlider::valueChanged, this, [this] {
        update();
        if (!m_following && !isSliderDown()) {
            describe();
            emit picked(time(), std::exchange(m_stepping, false));
        }
    });
}

void Timeline::setDay(const QDate &day)
{
    m_day = day;
    m_start = day.startOfDay();
    m_clips.clear();
    m_following = true;
    setRange(0, int(m_start.secsTo(day.addDays(1).startOfDay())) - 1);
    setValue(0);
    m_following = false;
    update();
}

void Timeline::setClips(const QList<FootageClip> &clips)
{
    m_clips = clips;
    update();
}

int Timeline::secondsAt(const QDateTime &when) const
{
    return int(qBound(qint64(minimum()), m_start.secsTo(when), qint64(maximum())));
}

QDateTime Timeline::timeAt(int seconds) const
{
    return m_start.addSecs(seconds);
}

void Timeline::setTime(const QDateTime &when)
{
    if (isSliderDown())
        return;
    m_following = true;
    setValue(secondsAt(when));
    m_following = false;
}

void Timeline::describe()
{
    setAccessibleDescription(QLocale().toString(time().time(), QStringLiteral("HH:mm:ss")));
}

void Timeline::focusInEvent(QFocusEvent *event)
{
    describe();
    QAbstractSlider::focusInEvent(event);
}

QRect Timeline::barRect() const
{
    return rect().adjusted(6, 4, -6, -(fontMetrics().height() + 6));
}

int Timeline::xAt(int seconds) const
{
    const QRect bar = barRect();
    return bar.left() + int(qint64(seconds) * qMax(1, bar.width() - 1) / qMax(1, maximum()));
}

int Timeline::secondsAtX(int x) const
{
    const QRect bar = barRect();
    const qint64 seconds = qint64(x - bar.left()) * maximum() / qMax(1, bar.width() - 1);
    return int(qBound(qint64(minimum()), seconds, qint64(maximum())));
}

void Timeline::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const QRect bar = barRect();
    painter.fillRect(bar, palette().color(QPalette::Base));
    for (const FootageClip &clip : m_clips) {
        const int from = xAt(secondsAt(clip.start));
        // Seconds are less than a pixel wide, and must still be seen.
        const int width = qMax(2, xAt(secondsAt(clip.end)) - from);
        painter.fillRect(QRect(from, bar.top(), width, bar.height()),
                         palette().color(isEnabled() ? QPalette::Active : QPalette::Disabled,
                                         QPalette::Highlight));
    }
    painter.setPen(palette().color(QPalette::Mid));
    painter.drawRect(bar.adjusted(0, 0, -1, -1));

    // As many hours as there is room for.
    painter.setPen(palette().color(QPalette::WindowText));
    const int label = fontMetrics().horizontalAdvance(QStringLiteral("00:00 ")) + 8;
    int step = 1;
    for (const int candidate : {1, 2, 3, 4, 6, 12, 24}) {
        step = candidate;
        if (xAt(candidate * 3600) - xAt(0) >= label)
            break;
    }
    for (int hour = 0; hour < 24; hour += step) {
        const int x = xAt(secondsAt(QDateTime(m_day, QTime(hour, 0))));
        painter.drawLine(x, bar.bottom(), x, bar.bottom() + 3);
        painter.drawText(QRect(x, bar.bottom() + 3, label, fontMetrics().height()),
                         Qt::AlignLeft | Qt::AlignTop,
                         QTime(hour, 0).toString(QStringLiteral("HH:mm")));
    }

    const int x = xAt(sliderPosition());
    painter.fillRect(QRect(x - 2, bar.top() - 3, 5, bar.height() + 6),
                     palette().color(QPalette::Window));
    painter.fillRect(QRect(x - 1, bar.top() - 3, 3, bar.height() + 6),
                     palette().color(QPalette::WindowText));

    if (hasFocus()) {
        QStyleOptionFocusRect option;
        option.initFrom(this);
        option.rect = rect();
        style()->drawPrimitive(QStyle::PE_FrameFocusRect, &option, &painter, this);
    }
}

void Timeline::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
        return;
    setSliderDown(true);
    setValue(secondsAtX(event->position().toPoint().x()));
}

void Timeline::mouseMoveEvent(QMouseEvent *event)
{
    if (!isSliderDown())
        return;
    setValue(secondsAtX(event->position().toPoint().x()));
    QToolTip::showText(event->globalPosition().toPoint(),
                       QLocale().toString(time().time(), QStringLiteral("HH:mm:ss")), this);
}

void Timeline::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || !isSliderDown())
        return;
    // Once, where it was let go: every step in between would have been a seek.
    setSliderDown(false);
    emit picked(time());
}

bool Timeline::event(QEvent *event)
{
    if (event->type() == QEvent::ToolTip) {
        auto *help = static_cast<QHelpEvent *>(event);
        QToolTip::showText(help->globalPos(),
                           timeAt(secondsAtX(help->pos().x())).toString(QStringLiteral("HH:mm:ss")),
                           this);
        return true;
    }
    return QAbstractSlider::event(event);
}

QSize Timeline::sizeHint() const
{
    return {600, 34 + fontMetrics().height()};
}

QSize Timeline::minimumSizeHint() const
{
    return {200, sizeHint().height()};
}

} // namespace leolink
