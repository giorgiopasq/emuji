// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - the zip archives of the emulators Emuji downloads.
//
// A small zip reader of our own, not libarchive as for "Add games": the
// emulators' archives are checked in memory (SHA-256, then each entry's CRC
// and size bounds) before anything touches the disk, and this keeps the code
// that runs on downloaded data short enough to read in one go.
#pragma once

#include <QByteArray>
#include <QString>

#include <functional>

namespace emuji {

// Walks every file of a zip archive; the callback returns false to stop.
// False when the archive is refused, with the reason in *error.
bool unzipEach(const QByteArray &zip, const std::function<bool(const QString &name, const QByteArray &data)> &fn,
               QString *error);
// The first file of a zip archive (stored or deflated).
QByteArray unzipFirst(const QByteArray &zip, QString *name, QString *error);
// Unpacks a whole archive below `dir`, refusing paths that escape it.
bool unzipTo(const QByteArray &zip, const QString &dir, QString *error);

} // namespace emuji
