// SPDX-License-Identifier: GPL-3.0-or-later
#include "AltTapFilter.h"

#include <QKeyEvent>

namespace emuji {

bool AltTapFilter::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::KeyPress: {
        auto *k = static_cast<QKeyEvent *>(event);
        if (k->isAutoRepeat())
            break;
        // Armed only by a bare Alt; any other key (Alt+G, Alt+Tab...) disarms.
        m_armed = k->key() == Qt::Key_Alt && k->modifiers() == Qt::AltModifier;
        break;
    }
    case QEvent::KeyRelease: {
        auto *k = static_cast<QKeyEvent *>(event);
        if (k->isAutoRepeat())
            break;
        if (k->key() == Qt::Key_Alt && m_armed) {
            m_armed = false;
            Q_EMIT tapped();
        }
        break;
    }
    case QEvent::MouseButtonPress:
    case QEvent::Wheel:
    case QEvent::FocusOut:
        m_armed = false;
        break;
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}

} // namespace emuji
