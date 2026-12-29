// A slider that comes out of its button.
#pragma once

#include <QFrame>
#include <QTimer>

class QAbstractButton;
class QSlider;

namespace leolink {

/// Holds the volume slider where a tile's strip has no room for it, above the
/// speaker button: there while the pointer is on either, or once Tab has
/// brought the keyboard to the button, from where it goes on to the slider.
/// The wheel over the button turns it too. Pressing the button stays what it
/// is, muting.
///
/// Laid over the picture by the tile, as PtzPad is.
class VolumePopout : public QFrame {
    Q_OBJECT

public:
    VolumePopout(QAbstractButton *button, QSlider *slider, QWidget *tile);

    /// Takes the slider in, from wherever it was, or lets it be taken out:
    /// without it, nothing comes out.
    void takeSlider();
    bool hasSlider() const;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void open();
    void closeUnlessWanted();

    QAbstractButton *m_button;
    QSlider *m_slider;
    QTimer m_leaving;         ///< time to get from the button to the slider
    bool m_keyboard{false};   ///< the keyboard is on the button or the slider
};

} // namespace leolink
