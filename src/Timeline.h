// A day of footage as a bar, and where in it the player is.
#pragma once

#include <QAbstractSlider>
#include <QDate>
#include <QList>

#include "Footage.h"

namespace leolink {

/// One day from midnight to midnight, footage filled in, gaps left empty.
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

    /// Where the player is. Does not emit picked().
    void setTime(const QDateTime &when);
    QDateTime time() const { return timeAt(value()); }

    int secondsAt(const QDateTime &when) const;
    QDateTime timeAt(int seconds) const;

signals:
    /// Someone chose this moment, by mouse or keyboard.
    void picked(const QDateTime &when);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    bool event(QEvent *event) override;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

private:
    QRect barRect() const;
    int xAt(int seconds) const;
    int secondsAtX(int x) const;

    QDate m_day;
    QDateTime m_start;
    QList<FootageClip> m_clips;
    bool m_following{false};   ///< moved by the program, which is no choice
};

} // namespace leolink
