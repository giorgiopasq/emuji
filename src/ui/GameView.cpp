// SPDX-License-Identifier: GPL-3.0-or-later
#include "GameView.h"

#include <QThread>

#include <QMouseEvent>
#include <QQuickWindow>
#include <QScreen>
#include <QSGImageNode>
#include <QSGTexture>

#include <cmath>

namespace emuji {

GameView::GameView(QQuickItem *parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents, true);
    setAcceptedMouseButtons(Qt::LeftButton);
    connect(this, &QQuickItem::windowChanged, this, &GameView::attachWindow);
}

void GameView::attachWindow(QQuickWindow *window)
{
    if (!window)
        return;
    // Each presented frame is a vsync tick for the core host, and asks for
    // the next frame: while a game runs, the view redraws at the display rate.
    connect(window, &QQuickWindow::frameSwapped, this, [this] {
        if (m_emulator && m_emulator->running() && !m_emulator->paused()) {
            m_emulator->vsyncTick();
            // With the threaded render loop (real OpenGL drivers) this runs on
            // the render thread, where update() is ignored: post it to ours.
            if (thread() == QThread::currentThread())
                update();
            else
                QMetaObject::invokeMethod(this, &QQuickItem::update, Qt::QueuedConnection);
        }
    }, Qt::DirectConnection);
    auto updateRate = [this, window] {
        if (m_emulator && window->screen())
            m_emulator->setDisplayRate(window->screen()->refreshRate());
    };
    connect(window, &QWindow::screenChanged, this, updateRate);
    connect(this, &GameView::emulatorChanged, this, updateRate);
    updateRate();
}

void GameView::setEmulator(Emulator *e)
{
    if (m_emulator == e)
        return;
    if (m_emulator)
        disconnect(m_emulator, nullptr, this, nullptr);
    m_emulator = e;
    if (m_emulator) {
        connect(m_emulator, &Emulator::geometryChanged, this, &QQuickItem::update);
        connect(m_emulator, &Emulator::runningChanged, this, &QQuickItem::update);
        connect(m_emulator, &Emulator::pausedChanged, this, &QQuickItem::update);
    }
    Q_EMIT emulatorChanged();
    update();
}

void GameView::setIntegerScaling(bool on)
{
    if (m_integer == on)
        return;
    m_integer = on;
    Q_EMIT integerScalingChanged();
    update();
}

void GameView::setSmoothFiltering(bool on)
{
    if (m_smooth == on)
        return;
    m_smooth = on;
    Q_EMIT smoothChanged();
    update();
}

QRectF GameView::pictureRect() const
{
    if (!m_emulator || m_frameSize.isEmpty() || width() <= 0 || height() <= 0)
        return {};
    double aspect = m_emulator->aspectRatio();
    if (aspect <= 0)
        aspect = double(m_frameSize.width()) / m_frameSize.height();

    double w = width();
    double h = w / aspect;
    if (h > height()) {
        h = height();
        w = h * aspect;
    }
    if (m_integer) {
        // Largest whole multiple of the native height that fits.
        const double scale = std::floor(h / m_frameSize.height());
        if (scale >= 1) {
            h = scale * m_frameSize.height();
            w = h * aspect;
        }
    }
    return QRectF((width() - w) / 2.0, (height() - h) / 2.0, w, h);
}

QSGNode *GameView::updatePaintNode(QSGNode *old, UpdatePaintNodeData *)
{
    auto *node = static_cast<QSGImageNode *>(old);
    if (!m_emulator) {
        delete node;
        return nullptr;
    }
    const QImage frame = m_emulator->currentFrame();
    if (frame.isNull()) {
        delete node;
        return nullptr;
    }
    if (!node) {
        node = window()->createImageNode();
        node->setOwnsTexture(true);
    }
    m_frameSize = frame.size();

    QSGTexture *tex = window()->createTextureFromImage(frame);
    tex->setFiltering(m_smooth ? QSGTexture::Linear : QSGTexture::Nearest);
    node->setTexture(tex);
    node->setFiltering(m_smooth ? QSGTexture::Linear : QSGTexture::Nearest);
    node->setRect(pictureRect());
    node->setSourceRect(QRectF(0, 0, frame.width(), frame.height()));
    return node;
}

void GameView::sendPointer(const QPointF &pos, bool pressed)
{
    if (!m_emulator)
        return;
    const QRectF r = pictureRect();
    if (r.isEmpty())
        return;
    m_emulator->pointerEvent((pos.x() - r.x()) / r.width(), (pos.y() - r.y()) / r.height(), pressed);
}

void GameView::mousePressEvent(QMouseEvent *e)
{
    sendPointer(e->position(), true);
    e->accept();
}

void GameView::mouseMoveEvent(QMouseEvent *e)
{
    sendPointer(e->position(), true);
    e->accept();
}

void GameView::mouseReleaseEvent(QMouseEvent *e)
{
    sendPointer(e->position(), false);
    e->accept();
}

} // namespace emuji
