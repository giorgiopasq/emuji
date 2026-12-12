// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - games are identified by their content, saves keep the ROM's name.
//
// Every game gets a fingerprint (SHA-1 of the file, or of its size, start
// and end for very large disc images). <Emuji>/Saves/library.json maps each
// fingerprint to the system and the file name the game had last time. When
// the user renames a ROM, the saves, quick saves and chosen cover follow it
// to the new name, so they stay recognisable by name in the Saves folder.
#pragma once

#include <QHash>
#include <QString>
#include <QStringList>

namespace emuji {

// Content fingerprint; cached by path, size and modification time.
QString gameFingerprint(const QString &path);

class GameIndex {
public:
    struct Record {
        QString systemId;
        QString name; // ROM file name without extension
    };

    // Loads <saves root>/library.json.
    explicit GameIndex(const QString &savesRoot);

    // Reconciles the library with the index. `games` holds (fingerprint,
    // systemId, name) for every game currently in the Games folder. Returns
    // the renames that were applied, old name -> new name, per system.
    struct Rename {
        QString systemId;
        QString from;
        QString to;
    };
    QList<Rename> reconcile(const QList<std::tuple<QString, QString, QString>> &games);

    bool save() const;

private:
    void moveGameFiles(const Rename &r) const;

    QString m_file;
    QString m_savesRoot;
    QHash<QString, Record> m_records;
};

} // namespace emuji
