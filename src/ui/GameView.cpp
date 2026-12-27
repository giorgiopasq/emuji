// SPDX-License-Identifier: GPL-3.0-or-later
#include "GameView.h"

#include <QThread>

#include <QMouseEvent>
#include <QQuickWindow>
#include <QScreen>
#include <QRunnable>
#include <QSGImageNode>
#include <QSGTexture>
#include <QSGTextureProvider>

#include <cmath>

namespace emuji {

class FrameTextureProvider : public QSGTextureProvider {
public:
    QSGTexture *texture() const override { return m_texture; }
    void set(QSGTexture *t)
    {
        if (m_texture == t)
            return;
        m_texture = t;
        Q_EMIT textureChanged();
    }

private:
    QSGTexture *m_texture = nullptr;
};

namespace {
// Deletes the provider on the render thread, where it lives.
class ProviderCleanup : public QRunnable {
public:
    explicit ProviderCleanup(FrameTextureProvider *p) : m_p(p) {}
    void run() override { delete m_p; }

private:
    FrameTextureProvider *m_p;
};
} // namespace

GameView::~GameView()
{
    if (m_provider && window())
        window()->scheduleRenderJob(new ProviderCleanup(m_provider), QQuickWindow::BeforeSynchronizingStage);
    else
        delete m_provider;
}

void GameView::releaseResources()
{
    if (m_provider && window()) {
        window()->scheduleRenderJob(new ProviderCleanup(m_provider), QQuickWindow::BeforeSynchronizingStage);
        m_provider = nullptr;
    }
}

QSGTextureProvider *GameView::textureProvider() const
{
    if (!m_provider)
        m_provider = new FrameTextureProvider;
    return m_provider;
}

void GameView::setDrawFrame(bool on)
{
    if (m_drawFrame == on)
        return;
    m_drawFrame = on;
    Q_EMIT drawFrameChanged();
    update();
}

void GameView::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    m_size = newGeometry.size();
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    Q_EMIT pictureChanged();
}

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
        connect(m_emulator, &Emulator::geometryChanged, this, &GameView::pictureChanged);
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
    Q_EMIT pictureChanged();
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
    if (!m_emulator || m_frameSize.isEmpty() || m_size.width() <= 0 || m_size.height() <= 0)
        return {};
    double aspect = m_emulator->aspectRatio();
    if (aspect <= 0)
        aspect = double(m_frameSize.width()) / m_frameSize.height();

    double w = m_size.width();
    double h = w / aspect;
    if (h > m_size.height()) {
        h = m_size.height();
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
    return QRectF((m_size.width() - w) / 2.0, (m_size.height() - h) / 2.0, w, h);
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
        if (m_provider)
            m_provider->set(nullptr);
        delete node;
        return nullptr;
    }
    if (!node) {
        node = window()->createImageNode();
        node->setOwnsTexture(true);
    }
    if (m_frameSize != frame.size()) {
        m_frameSize = frame.size();
        QMetaObject::invokeMethod(this, &GameView::pictureChanged, Qt::QueuedConnection);
    }

    QSGTexture *tex = window()->createTextureFromImage(frame);
    tex->setFiltering(m_smooth ? QSGTexture::Linear : QSGTexture::Nearest);
    node->setTexture(tex); // frees the previous texture
    if (m_provider)
        m_provider->set(tex);
    node->setFiltering(m_smooth ? QSGTexture::Linear : QSGTexture::Nearest);
    // Hidden: an effect draws the frame instead; keep it as a texture.
    node->setRect(m_drawFrame ? pictureRect() : QRectF());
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
