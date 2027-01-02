// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - a password, in the system's own store: Secret Service on Linux
// (KWallet, GNOME Keyring), Credential Manager on Windows, Keychain on macOS. Where there is none
// (a window manager by itself, the Steam Deck's game mode), a file that only
// this user can read, and Emuji says so.
#pragma once

#include <QString>

namespace emuji::secret {

// The system has one, open or not.
bool storeThere();
enum class Where { None, Store, File };
// `inFile`: the user knows that there is no store, and that it goes in a file.
// Without, a store that doesn't take it is a failure (None).
Where save(const QString &account, const QString &password, bool inFile);
// Empty if there is none, or the store doesn't open.
QString load(const QString &account, Where *where = nullptr);
void forget(const QString &account);

} // namespace emuji::secret
