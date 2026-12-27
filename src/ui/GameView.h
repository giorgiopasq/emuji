// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - Qt Quick item that shows the running game.
//
// Draws the latest frame, aspect-correct and centred, with nearest-neighbour
// filtering so pixels stay sharp. Mouse/touch on the picture is forwarded to
// the core as a libretro pointer (used by the Nintendo DS touch screen).
#pragma once

#include <QPointer>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

#include "core/Emulator.h"

namespace emuji {

class GameView : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(emuji::Emulator *emulator READ emulator WRITE setEmulator NOTIFY emulatorChanged)
    Q_PROPERTY(bool integerScaling READ integerScaling WRITE setIntegerScaling NOTIFY integerScalingChanged)
    Q_PROPERTY(bool smooth READ smoothFiltering WRITE setSmoothFiltering NOTIFY smoothChanged)
    // Where the picture is drawn, and the size of the frame it shows.
    Q_PROPERTY(QRectF picture READ pictureRect NOTIFY pictureChanged)
    Q_PROPERTY(QSize frameSize READ frameSize NOTIFY pictureChanged)
    // false: keep the frame (as a texture provider for a ShaderEffect that
    // draws it, e.g. to round blocky text) but don't draw it here.
    Q_PROPERTY(bool drawFrame READ drawFrame WRITE setDrawFrame NOTIFY drawFrameChanged)

public:
    explicit GameView(QQuickItem *parent = nullptr);
    ~GameView() override;

    Emulator *emulator() const { return m_emulator; }
    void setEmulator(Emulator *e);
    bool integerScaling() const { return m_integer; }
    void setIntegerScaling(bool on);
    bool smoothFiltering() const { return m_smooth; }
    void setSmoothFiltering(bool on);

    // Rectangle (item coordinates) where the picture is drawn.
    Q_INVOKABLE QRectF pictureRect() const;
    QSize frameSize() const { return m_frameSize; }
    bool drawFrame() const { return m_drawFrame; }
    void setDrawFrame(bool on);

    // The current frame as a texture, for ShaderEffects (render thread).
    bool isTextureProvider() const override { return true; }
    QSGTextureProvider *textureProvider() const override;

Q_SIGNALS:
    void emulatorChanged();
    void integerScalingChanged();
    void smoothChanged();
    void pictureChanged();
    void drawFrameChanged();

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;
    void releaseResources() override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;

private:
    void sendPointer(const QPointF &pos, bool pressed);
    void attachWindow(QQuickWindow *window);

    QPointer<Emulator> m_emulator;
    QSize m_frameSize;
    bool m_drawFrame = true;
    // The item's size, for pictureRect(). Not width() and height(): bindings
    // on `picture` would depend on them as well as on pictureChanged, be
    // evaluated twice for one resize, the second time inside the first, and
    // Qt would go on with observers already freed.
    QSizeF m_size;
    mutable class FrameTextureProvider *m_provider = nullptr; // render thread
    bool m_integer = false;
    bool m_smooth = true;
};

} // namespace emuji
