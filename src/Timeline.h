// A day of footage as a bar, and where in it the player is.
#pragma once

#include <QAbstractSlider>
#include <QDate>
#include <QList>

#include "Footage.h"

namespace leolink {

/// Something that was seen, shown in a row of its sort.
struct TimelineMark {
    QDateTime start;
    QDateTime end;
    QString sort;   ///< one of eventSorts()
};

/// One day from midnight to midnight, footage filled in, gaps left empty.
///
/// Above it a row, by name, for each sort of event the day has.
///
/// A slider whose value is the seconds since the day began, so it has the
/// keyboard and the screen reader's interface of one. Seconds that passed, not
/// what a clock showed: the day the clocks change has 23 or 25 hours, and two
/// moments that both read 02:30 are two places on it.
class Timeline : public QAbstractSlider {
    Q_OBJECT

public:
    explicit Timeline(QWidget *parent = nullptr);

    void setDay(const QDate &day);
    QDate day() const { return m_day; }
    void setClips(const QList<FootageClip> &clips);
    void setMarks(const QList<TimelineMark> &marks);
    /// The part of the day to be saved, either end of which may be missing.
    void setSpan(const QDateTime &from, const QDateTime &to);

    /// Where the player is. Does not emit picked().
    void setTime(const QDateTime &when);
    QDateTime time() const { return timeAt(value()); }

    int secondsAt(const QDateTime &when) const;
    QDateTime timeAt(int seconds) const;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    /// Someone chose this moment: by pointing at it, or \a stepped, a step
    /// from where it was.
    void picked(const QDateTime &when, bool stepped = false);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    bool event(QEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;

private:
    /// The value is a number of seconds; this is what it means.
    void describe();
    QRect barRect() const;
    QRect rowRect(int row) const;
    QRect markRect(const TimelineMark &mark) const;
    /// The mark at a place, or null.
    const TimelineMark *markAt(const QPoint &pos) const;
    int xAt(int seconds) const;
    int secondsAtX(int x) const;

    QDate m_day;
    QDateTime m_start;
    QList<FootageClip> m_clips;
    QList<TimelineMark> m_marks;
    QDateTime m_from;
    QDateTime m_to;
    QStringList m_rows;        ///< the sorts there are, from the top
    int m_names{0};            ///< room for their names, left of the bar
    bool m_following{false};   ///< moved by the program, which is no choice
    bool m_stepping{false};
    QPoint m_pressed;          ///< where the mouse went down
    bool m_dragging{false};
};

} // namespace leolink
