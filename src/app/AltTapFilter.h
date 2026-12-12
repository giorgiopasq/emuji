// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - window-wide keys, wherever the focus is (library, game, dialogs):
//  - Alt pressed and released alone opens the menu bar, as in KDE apps;
//  - F11 (or Ctrl+F) toggles full screen;
//  - Esc held for two seconds leaves full screen.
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
    void escapeHeld();         // Esc kept down for kEscapeHoldMs

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    bool m_armed = false;
    QTimer m_escapeTimer;
};

} // namespace emuji
