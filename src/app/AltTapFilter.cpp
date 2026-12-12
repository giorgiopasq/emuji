// SPDX-License-Identifier: GPL-3.0-or-later
#include "AltTapFilter.h"

#include <QKeyEvent>
#include <QWindow>

namespace emuji {

AltTapFilter::AltTapFilter(QObject *parent)
    : QObject(parent)
{
    m_escapeTimer.setSingleShot(true);
    m_escapeTimer.setInterval(kEscapeHoldMs);
    connect(&m_escapeTimer, &QTimer::timeout, this, &AltTapFilter::escapeHeld);
}

bool AltTapFilter::eventFilter(QObject *watched, QEvent *event)
{
    // Key events reach the window first, then items: look at them once.
    const bool isWindow = qobject_cast<QWindow *>(watched) != nullptr;

    switch (event->type()) {
    case QEvent::KeyPress: {
        if (!isWindow)
            break;
        auto *k = static_cast<QKeyEvent *>(event);
        if (k->isAutoRepeat())
            break;
        m_armed = k->key() == Qt::Key_Alt && k->modifiers() == Qt::AltModifier;
        if (k->key() == Qt::Key_Escape) {
            m_escapeDown = true;
            m_escapeTimer.start();
            Q_EMIT escapePressed();
        }
        if (k->key() == Qt::Key_F11 || (k->key() == Qt::Key_F && k->modifiers() == Qt::ControlModifier)) {
            Q_EMIT toggleFullScreen();
            return true; // handled here, not again by the items
        }
        break;
    }
    case QEvent::KeyRelease: {
        if (!isWindow)
            break;
        auto *k = static_cast<QKeyEvent *>(event);
        if (k->isAutoRepeat())
            break;
        if (k->key() == Qt::Key_Escape && m_escapeDown) {
            m_escapeDown = false;
            // Still counting: it was a short press. (After a hold the timer
            // has already fired and the release means nothing.)
            if (m_escapeTimer.isActive()) {
                m_escapeTimer.stop();
                Q_EMIT escapeTapped();
            }
        }
        if (k->key() == Qt::Key_Alt && m_armed) {
            m_armed = false;
            Q_EMIT tapped();
        }
        break;
    }
    case QEvent::MouseButtonPress:
    case QEvent::Wheel:
        m_armed = false;
        break;
    case QEvent::FocusOut:
        // Items lose focus all the time (the pause menu takes it): only the
        // window losing focus cancels a press in progress.
        if (isWindow) {
            m_armed = false;
            m_escapeDown = false;
            m_escapeTimer.stop();
        }
        break;
    case QEvent::WindowDeactivate:
        m_armed = false;
        m_escapeDown = false;
        m_escapeTimer.stop();
        break;
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}

} // namespace emuji
