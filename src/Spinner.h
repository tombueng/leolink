// A small indeterminate progress indicator drawn with QPainter.
#pragma once

#include <QWidget>

class QTimer;

namespace leolink {

/// Rotating arc used while a camera is connecting.
///
/// Drawn rather than animated from image files: it scales to any tile size and
/// picks up the palette, so it never looks pasted on. The timer only runs while
/// the widget is visible — a wall of eight cameras should not keep repainting
/// spinners nobody is looking at.
class Spinner : public QWidget {
    Q_OBJECT

public:
    explicit Spinner(QWidget *parent = nullptr);

    void setText(const QString &text);
    QString text() const { return m_text; }
    /// Still: the ring stops and stays as a faint circle, and nothing is
    /// repainted until the text changes. For a camera that will be away a
    /// while, where a turning ring promises progress that isn't happening and
    /// costs a repaint 25 times a second for as long as it is up.
    void setAnimated(bool animated);
    bool isAnimated() const { return m_animated; }

protected:
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    /// Where the ring is drawn, and how thick: the only part that moves.
    QRectF ringRect() const;
    int ringThickness() const;

    QTimer *m_timer;
    int m_angle{0};
    bool m_animated{true};
    QString m_text;
};

} // namespace leolink
