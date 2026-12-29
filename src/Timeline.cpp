#include "Timeline.h"

#include "DetectionKind.h"

#include <algorithm>
#include <utility>

#include <QApplication>
#include <QHash>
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
        m_stepping = action != SliderToMinimum && action != SliderToMaximum;   // the wheel is SliderMove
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
    m_marks.clear();
    m_from = m_to = {};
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

void Timeline::setMarks(const QList<TimelineMark> &marks)
{
    m_marks = marks;
    m_rows.clear();
    m_names = 0;
    for (const QString &sort : eventSorts()) {
        const bool any = std::any_of(marks.cbegin(), marks.cend(),
                                     [&](const TimelineMark &mark) { return mark.sort == sort; });
        if (!any)
            continue;
        m_rows << sort;
        m_names = qMax(m_names, fontMetrics().horizontalAdvance(detectionName(sort)) + 8);
    }
    updateGeometry();
    update();
}

void Timeline::setSpan(const QDateTime &from, const QDateTime &to)
{
    m_from = from;
    m_to = to;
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
    return rect().adjusted(6 + m_names, 4 + int(m_rows.size()) * fontMetrics().height(), -6,
                           -(fontMetrics().height() + 6));
}

QRect Timeline::rowRect(int row) const
{
    const int height = fontMetrics().height();
    return {6, 2 + row * height, width() - 12, height};
}

QRect Timeline::markRect(const TimelineMark &mark) const
{
    const QRect row = rowRect(int(m_rows.indexOf(mark.sort)));
    const int from = xAt(secondsAt(mark.start));
    return {from, row.top() + 2, qMax(4, xAt(secondsAt(mark.end)) - from), row.height() - 4};
}

const TimelineMark *Timeline::markAt(const QPoint &pos) const
{
    // The latest, where they are too close to tell apart: it is drawn on top.
    for (auto mark = m_marks.crbegin(); mark != m_marks.crend(); ++mark)
        if (m_rows.contains(mark->sort) && markRect(*mark).adjusted(-2, -2, 2, 2).contains(pos))
            return &*mark;
    return nullptr;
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
    // Themes differ in what they call Mid; a faint text colour always shows.
    QColor faint = palette().color(QPalette::WindowText);
    faint.setAlpha(80);
    painter.setPen(faint);
    painter.drawRect(bar.adjusted(0, 0, -1, -1));

    for (int row = 0; row < m_rows.size(); ++row) {
        painter.setPen(palette().color(QPalette::WindowText));
        painter.drawText(rowRect(row), Qt::AlignLeft | Qt::AlignVCenter, detectionName(m_rows.at(row)));
        painter.setPen(faint);
        painter.drawLine(bar.left(), rowRect(row).center().y(), bar.right(), rowRect(row).center().y());
    }
    for (const TimelineMark &mark : m_marks) {
        // Told apart by its row and that row's name; the colour only helps.
        static const QHash<QString, QColor> colours{
            {QStringLiteral("person"), QColor(0xd5, 0x5e, 0x00)},
            {QStringLiteral("vehicle"), QColor(0x00, 0x72, 0xb2)},
            {QStringLiteral("animal"), QColor(0x00, 0x9e, 0x73)},
            {QStringLiteral("face"), QColor(0xcc, 0x79, 0xa7)},
            {QStringLiteral("package"), QColor(0xb8, 0x86, 0x0b)},
            {QStringLiteral("visitor"), QColor(0x7b, 0x5c, 0xc8)}};
        if (m_rows.contains(mark.sort))
            painter.fillRect(markRect(mark), colours.value(mark.sort, QColor(0x80, 0x80, 0x80)));
    }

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
        const QDateTime when(m_day, QTime(hour, 0));
        if (!when.isValid() || when.time().hour() != hour)
            continue;   // skipped by the clocks
        const int x = xAt(secondsAt(when));
        painter.drawLine(x, bar.bottom(), x, bar.bottom() + 3);
        painter.drawText(QRect(x, bar.bottom() + 3, label, fontMetrics().height()),
                         Qt::AlignLeft | Qt::AlignTop,
                         QTime(hour, 0).toString(QStringLiteral("HH:mm")));
    }

    // The part to be saved, in brackets.
    if (m_from.isValid() && m_to.isValid()) {
        QColor shade = palette().color(QPalette::WindowText);
        shade.setAlpha(50);
        const int from = xAt(secondsAt(m_from));
        painter.fillRect(QRect(from, bar.top(), xAt(secondsAt(m_to)) - from, bar.height()), shade);
    }
    for (const bool begins : {true, false}) {
        const QDateTime &end = begins ? m_from : m_to;
        if (!end.isValid())
            continue;
        const int at = xAt(secondsAt(end));
        const int arm = begins ? at : at - 5;
        const QColor ink = palette().color(QPalette::WindowText);
        painter.fillRect(QRect(at - 1, bar.top(), 2, bar.height()), ink);
        painter.fillRect(QRect(arm, bar.top(), 6, 2), ink);
        painter.fillRect(QRect(arm, bar.bottom() - 1, 6, 2), ink);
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
    const QPoint pos = event->position().toPoint();
    m_pressed = pos;
    m_dragging = false;
    const TimelineMark *mark = markAt(pos);
    setValue(mark ? secondsAt(mark->start) : secondsAtX(pos.x()));
}

void Timeline::mouseMoveEvent(QMouseEvent *event)
{
    if (!isSliderDown())
        return;
    // A pixel is minutes: a hand that trembles has not chosen others.
    m_dragging = m_dragging || (event->position().toPoint() - m_pressed).manhattanLength() >=
                                   QApplication::startDragDistance();
    if (!m_dragging)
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
        const auto clock = [](const QDateTime &when) {
            return when.toString(QStringLiteral("HH:mm:ss"));
        };
        QString text = clock(timeAt(secondsAtX(help->pos().x())));
        if (const TimelineMark *mark = markAt(help->pos()))
            text = QStringLiteral("%1, %2 – %3")
                       .arg(detectionName(mark->sort), clock(mark->start), clock(mark->end));
        QToolTip::showText(help->globalPos(), text, this);
        return true;
    }
    return QAbstractSlider::event(event);
}

QSize Timeline::sizeHint() const
{
    return {600, 34 + (1 + int(m_rows.size())) * fontMetrics().height()};
}

QSize Timeline::minimumSizeHint() const
{
    return {200, sizeHint().height()};
}

} // namespace leolink
