// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - "Add games": files that appear in the library whole or not at all.
// What is being copied sits in <name>.emuji-part, marked as Emuji's, until
// it is complete; an import cut short at any point is finished or cleaned
// up by the next one, and the user's originals go only at the very end.
#pragma once

#include <QByteArray>
#include <QLoggingCategory>
#include <QString>

Q_DECLARE_LOGGING_CATEGORY(lcImport)

namespace emuji::importer {

// Written, flushed and closed without an error.
bool writeChecked(const QString &path, const QByteArray &bytes);

// A fresh part folder for <dest>, or empty when its name is taken by
// something that isn't Emuji's or by an import still to finish.
QString makePart(const QString &dest);
// Where, in a part folder, the files being copied go.
QString payload(const QString &part);
// Removes a part folder; only one with Emuji's mark.
void dropPart(const QString &part);
// The part folder becomes <dest>, or its files go into <dest> when that is
// already there, `last` after all the others.
bool finishFolder(const QString &part, const QString &dest, const QString &last);
// It has the note of finishFolder: it must stay for the next import.
bool isPending(const QString &part);

// A rename, or on another disk a copy that shows up only when complete; the
// original goes last.
bool moveFile(const QString &from, const QString &to);
bool moveFolder(const QString &from, const QString &to);

// Emuji's mark, in any temporary folder of an import.
bool markTemporary(const QString &dir);
QString markOf(const QString &dir);

// What a previous import left when it was cut short: finished when
// everything had been gathered, else removed. One import runs at a time.
void recoverInterrupted(const QString &gamesDir);

} // namespace emuji::importer
