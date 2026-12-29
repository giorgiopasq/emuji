// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - "Add games": what is inside an archive (.zip, .7z, .rar), and the
// limits that keep a hostile one from leaving its folder or filling the disk.
#pragma once

#include <QString>
#include <QStringList>

namespace emuji::importer {

// By its extension.
bool isArchive(const QString &path);
// Unpacks `archivePath` below `dir`. Paths that would leave `dir`, links and
// devices are skipped, and so is a second file of the same name: `skipped`
// has them. False with the reason in *error.
bool unpack(const QString &archivePath, const QString &dir, QStringList *skipped, QString *error);

} // namespace emuji::importer
