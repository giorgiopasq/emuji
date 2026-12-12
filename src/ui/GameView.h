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

public:
    explicit GameView(QQuickItem *parent = nullptr);

    Emulator *emulator() const { return m_emulator; }
    void setEmulator(Emulator *e);
    bool integerScaling() const { return m_integer; }
    void setIntegerScaling(bool on);
    bool smoothFiltering() const { return m_smooth; }
    void setSmoothFiltering(bool on);

    // Rectangle (item coordinates) where the picture is drawn.
    Q_INVOKABLE QRectF pictureRect() const;

Q_SIGNALS:
    void emulatorChanged();
    void integerScalingChanged();
    void smoothChanged();

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;

private:
    void sendPointer(const QPointF &pos, bool pressed);
    void attachWindow(QQuickWindow *window);

    QPointer<Emulator> m_emulator;
    QSize m_frameSize;
    bool m_integer = false;
    bool m_smooth = true;
};

} // namespace emuji
