// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QSaveFile>
#include <QString>

namespace emuji {

// Replaces a file, whole or not at all. Not QSaveFile alone: on a full disk
// its commit() succeeds with a small file cut short, because what is still in
// its buffer is written there and nobody looks at how that went.
inline bool writeWhole(const QString &path, const QByteArray &data)
{
    QSaveFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(data) == data.size() && f.flush() && f.commit();
}

} // namespace emuji
