#pragma once

#include <QApplication>
#include <QEvent>
#include <QWidget>

/// For tests that show windows with video in them and look at no picture:
/// Qt 6.4 crashes in rhiFlush() painting one offscreen. 6.10 doesn't. There,
/// no window is painted, and all work as ever. Call it before the first is
/// shown.
inline void leaveWindowsUnpainted()
{
#if QT_VERSION < QT_VERSION_CHECK(6, 10, 0)
    struct Filter : QObject {
        using QObject::QObject;
        bool eventFilter(QObject *o, QEvent *e) override
        {
            auto *w = e->type() == QEvent::Show ? qobject_cast<QWidget *>(o) : nullptr;
            if (w && w->isWindow())
                w->setUpdatesEnabled(false);
            return false;
        }
    };
    if (QGuiApplication::platformName() == QLatin1String("offscreen"))
        qApp->installEventFilter(new Filter(qApp));
#endif
}
