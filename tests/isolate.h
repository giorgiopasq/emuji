// SPDX-License-Identifier: GPL-3.0-or-later
// Tests never touch the data of the Emuji of this computer. On Linux the
// XDG_* folders are set by each test; Windows takes them from no variable, so
// Qt's own test folder is used, emptied first.
#pragma once

#include <QDir>
#include <QStandardPaths>

inline void isolateData()
{
#ifdef _WIN32
    QStandardPaths::setTestModeEnabled(true);
    for (const auto where : {QStandardPaths::GenericDataLocation, QStandardPaths::GenericCacheLocation}) {
        const QString path = QStandardPaths::writableLocation(where);
        if (path.contains(QStringLiteral("qttest")))
            QDir(path + QStringLiteral("/emuji")).removeRecursively();
    }
#endif
}
