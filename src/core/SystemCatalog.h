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
    QString keyboardProfile = QStringLiteral("nintendo"); // default keyboard layout
    QString biosFolder;    // subfolder of Bios/ for proprietary firmware, empty if none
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

// Per-user data layout:
//   <Emuji>/Bios/<biosFolder>          firmware, given to the core as its system directory
//   <Emuji>/Saves/<system>/<game>.srm  battery saves (and core-managed saves)
//   <Emuji>/Saves/<system>/States/<game>/auto.state, slot1.state + .png
//   ~/.local/share/emuji/cores         optional user cores (not synced)
namespace Paths {
// Set from the user's settings; empty strings mean "use the XDG default".
void configure(const QString &saveRoot, const QString &biosRoot);
QString appDataDir();                                 // ~/.local/share/emuji
QString dataRoot();                                   // <Emuji>/Saves
QString systemDir(const SystemDef &system);           // BIOS folder for this system
QString saveDir(const QString &systemId);
QString stateDir(const QString &systemId, const QString &gameId);
// Same path, without creating it.
QString statePath(const QString &systemId, const QString &gameId);
// Cover chosen by the user: <Emuji>/Saves/<system>/Covers/<game>.png (not created).
QString customCoverPath(const QString &systemId, const QString &gameId);
QString userCoreDir();
} // namespace Paths

} // namespace emuji
