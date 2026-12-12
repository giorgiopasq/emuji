// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - window-wide keys, wherever the focus is (library, game, dialogs):
//  - Alt pressed and released alone opens the menu bar, as in KDE apps;
//  - F11 (or Ctrl+F) toggles full screen;
//  - Esc is decided on release: a short press is a "tap" (pause in game),
//    held for two seconds it leaves full screen and is not a tap.
#pragma once

#include <QObject>
#include <QTimer>

namespace emuji {

class AltTapFilter : public QObject {
    Q_OBJECT
public:
    explicit AltTapFilter(QObject *parent = nullptr);

    static constexpr int kEscapeHoldMs = 2000;

Q_SIGNALS:
    void tapped();             // Alt alone
    void toggleFullScreen();   // F11, Ctrl+F
    void escapePressed();      // Esc went down (where the press started matters)
    void escapeTapped();       // Esc released before kEscapeHoldMs
    void escapeHeld();         // Esc kept down for kEscapeHoldMs

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    bool m_armed = false;
    bool m_escapeDown = false;
    QTimer m_escapeTimer;
};

} // namespace emuji
