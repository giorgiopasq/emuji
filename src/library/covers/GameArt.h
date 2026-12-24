// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - automatic cover art: the picture a PS3 or PS Vita game carries.
#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

namespace emuji {

// The images to look for, best first; empty for systems whose games have none.
const QStringList &artNames(const QString &systemId);
// The game's own art (a PNG), or empty.
QByteArray ownArt(const QString &systemId, const QString &gamePath);

} // namespace emuji
