#include "VolumePopout.h"

#include <QAbstractButton>
#include <QCoreApplication>
#include <QFocusEvent>
#include <QHBoxLayout>
#include <QSlider>

namespace leolink {

VolumePopout::VolumePopout(QAbstractButton *button, QSlider *slider, QWidget *tile)
    : QFrame(tile), m_button(button), m_slider(slider)
{
    setFrameShape(QFrame::StyledPanel);
    setAutoFillBackground(true);
    setBackgroundRole(QPalette::Window);
    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(8, 6, 8, 6);
    hide();

    m_leaving.setSingleShot(true);
    m_leaving.setInterval(400);
    connect(&m_leaving, &QTimer::timeout, this, &VolumePopout::closeUnlessWanted);
    connect(slider, &QSlider::sliderReleased, this, [this] { m_leaving.start(); });
    for (QWidget *w : {static_cast<QWidget *>(button), static_cast<QWidget *>(slider), static_cast<QWidget *>(this)})
        w->installEventFilter(this);
    setTabOrder(button, slider);
}

void VolumePopout::takeSlider()
{
    layout()->addWidget(m_slider);
    m_slider->show();
    hide();
}

bool VolumePopout::hasSlider() const
{
    return m_slider->parentWidget() == this;
}

void VolumePopout::open()
{
    m_leaving.stop();
    if (!hasSlider())
        return;
    const QWidget *tile = parentWidget();
    const QSize size = sizeHint();
    const QPoint at = m_button->mapTo(tile, QPoint(m_button->width() / 2, 0));
    // Touching the button, so that the pointer gets there without leaving.
    setGeometry(qBound(0, at.x() - size.width() / 2, qMax(0, tile->width() - size.width())),
                qMax(0, at.y() - size.height()), size.width(), size.height());
    show();
    raise();
}

void VolumePopout::closeUnlessWanted()
{
    if (!m_keyboard && !m_button->underMouse() && !underMouse() && !m_slider->isSliderDown()) {
        // Hidden with the keyboard on it, it would hand that on as Tab does,
        // to the next camera's button, whose slider would come out.
        m_slider->clearFocus();
        hide();
    }
}

bool VolumePopout::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::Enter:
        open();
        break;
    case QEvent::Leave:
        m_leaving.start();
        break;
    case QEvent::FocusIn: {
        // Not when the window is given back the keyboard: nobody asked for it.
        const auto reason = static_cast<QFocusEvent *>(event)->reason();
        if (reason == Qt::ActiveWindowFocusReason || reason == Qt::PopupFocusReason)
            break;
        m_keyboard = reason != Qt::MouseFocusReason;
        open();
        break;
    }
    case QEvent::FocusOut:
        m_keyboard = false;
        m_leaving.start();
        break;
    case QEvent::Wheel:
        if (watched == m_button && hasSlider()) {
            QCoreApplication::sendEvent(m_slider, event);
            return true;
        }
        break;
    default:
        break;
    }
    return QFrame::eventFilter(watched, event);
}

} // namespace leolink
