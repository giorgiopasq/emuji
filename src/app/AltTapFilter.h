// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - pressing and releasing Alt alone opens the menu bar, as in KDE apps.
#pragma once

#include <QObject>

namespace emuji {

class AltTapFilter : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;

Q_SIGNALS:
    void tapped();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    bool m_armed = false;
};

} // namespace emuji
