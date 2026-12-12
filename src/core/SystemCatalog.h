// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - which system a game belongs to and which core runs it.
//
// One curated core per system, as in OpenEmu: the user never picks an
// emulator. The table lives in data/systems.json (compiled in as a resource)
// so it can be tuned without touching code.
#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

namespace emuji {

struct SystemDef {
    QString id;            // "snes"
    QString name;          // "Super Nintendo"
    QStringList extensions;
    QStringList cores;     // preferred first, by libretro file stem ("snes9x")
    QHash<QByteArray, QByteArray> options; // curated core option overrides
    bool requiresHwRender = false;
    QStringList biosAnyOf; // at least one of these must be in the system folder
    QString database;      // libretro-database DAT, e.g. "no-intro/Nintendo - Game Boy"
};

class SystemCatalog {
public:
    static const SystemCatalog &instance();

    const QList<SystemDef> &systems() const { return m_systems; }
    const SystemDef *byId(const QString &id) const;
    const SystemDef *byExtension(const QString &ext) const;

    // Directories searched for cores, most specific first.
    static QStringList coreSearchPaths();
    // Absolute path of the first installed core for this system, or empty.
    static QString findCore(const SystemDef &system, QString *coreStem = nullptr);
    // Empty if the BIOS requirement is met, otherwise a user-facing explanation.
    static QString biosProblem(const SystemDef &system);

private:
    SystemCatalog();
    QList<SystemDef> m_systems;
};

// Per-user data layout.
//   saves root (user's choice):  saves/<system>, states/<system>/<game>
//   BIOS folder (user's choice): <library>/BIOS
//   app data (XDG, not synced):  ~/.local/share/emuji/cores
namespace Paths {
// Set from the user's settings; empty strings mean "use the XDG default".
void configure(const QString &saveRoot, const QString &biosDir);
QString appDataDir();                                 // ~/.local/share/emuji
QString dataRoot();                                   // saves root
QString systemDir();                                  // BIOS / firmware
QString saveDir(const QString &systemId);             // battery saves
QString stateDir(const QString &systemId, const QString &gameId);
QString userCoreDir();
} // namespace Paths

} // namespace emuji
