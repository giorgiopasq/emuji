// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - "Add games": what is inside an archive (.zip, .7z, .rar), and the
// limits that keep a hostile one from leaving its folder or filling the disk.
#pragma once

#include <QString>

namespace emuji::importer {

// By its extension.
bool isArchive(const QString &path);
// Unpacks `archivePath` below `dir`. Paths that would leave `dir`, links and
// devices are skipped. False with the reason in *error.
bool unpack(const QString &archivePath, const QString &dir, QString *error);

} // namespace emuji::importer
