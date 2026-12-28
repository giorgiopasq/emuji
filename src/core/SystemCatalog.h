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

#include "Picture.h"

namespace emuji {

struct SystemDef {
    QString id;            // "snes"
    QString name;          // "Super Nintendo"
    QStringList extensions;
    QStringList cores;     // preferred first, by libretro file stem ("mgba")
    QHash<QByteArray, QByteArray> options; // curated core option overrides
    // Core option that sets the console's language, and its value for each
    // Emuji language ("it" -> "Italian"): games speak the user's language.
    QByteArray languageKey;
    QHash<QString, QByteArray> languageValues;
    // Options for single games, by game code ("SLES-51818"): fixes the
    // emulator needs for that game only. Applied over `options`.
    QHash<QString, QHash<QByteArray, QByteArray>> gameOptions;
    // How much sharper than the console the picture can be ("resolution"), and
    // what else a graphics card makes possible ("with").
    picture::Steps resolution;
    QHash<QByteArray, QByteArray> withGpu;
    bool requiresHwRender = false;
    bool hwSharedContext = false; // grant RETRO_ENVIRONMENT_SET_HW_SHARED_CONTEXT (Dolphin)
    bool preferVulkan = false;
    bool saveStates = true;
    // The core logs errors at every start, with every game (Azahar: no network, no
    // console keys): they say nothing about how the game was loaded.
    bool usualLoadErrors = false;
    bool experimental = false;    // shown as such: many games may not work yet       // "saveStates": false where the core can't serialize
    // "consoleStorage": the core keeps a console's storage (installed
    // firmware, saves, installed games) in its system folder: that folder is
    // then the user's save folder for the system, and the firmware files in
    // Bios/<biosFolder> are linked into it under these names.
    bool consoleStorage = false;
    QStringList firmwareLinks;    // paths inside the system folder, e.g. "vita3k/PSP2UPDAT.PUP"
    QString firmwareInstalled;    // path inside the system folder once the core installed it
    // Files an emulator writes with absolute paths of the Emuji folder in
    // them, which break when the folder moves (systems.json):
    QStringList removeBeforeStart; // removed before each start; the core writes them again
    QString storageNote;           // a file that must name the core's own folder...
    QString storageNoteValue;      // ...<system dir>/<this>, rewritten before each start
    // What Emuji fetches from Sony into Bios/<biosFolder>: the version it
    // knows, by its own address. Sony's update list, which only names the
    // newest one, is asked where a file is when it isn't there any more.
    struct FirmwareSource {
        QString name;
        QString url;     // of this very version; empty: from the list
        qint64 size = 0; // 0: not known
        QString sha256;  // lower case hex; without one the file is never installed
        QString pattern; // its first group is the file's address in the list
    };
    QString firmwareList;
    QList<FirmwareSource> firmwareFiles;
    // libretro device for every controller port; 0 = plain joypad. Wii:
    // Dolphin's "Wii Remote + Nunchuk" (3 << 8 | joypad = 769).
    unsigned portDevice = 0;
    // This emulator has a free BIOS of its own (SwanStation: OpenBIOS) and
    // uses it when the console's isn't there: the better one, not needed.
    QString ownBios;
    QStringList biosAnyOf; // at least one of these must be in the system folder
    QString keyboardProfile = QStringLiteral("nintendo"); // default keyboard layout
    bool keyboardStick = false; // the arrow keys also move the left stick (3DS Circle Pad)
    bool analogStick = false;   // games read the stick: it does not also press the d-pad
    QString biosFolder;    // subfolder of Bios/ for proprietary firmware, empty if none
    // Cores that look for the BIOS in a folder of their own inside the system
    // directory (LRPS2: "pcsx2/bios") get a system directory in the app's
    // data, with that folder linked to the user's Bios/<biosFolder>. Whatever
    // else the core writes there (caches, configs) stays out of the Bios folder.
    QString biosLink;
    // BIOS files whose names vary (PS2 dumps): any file of exactly this size
    // in the Bios folder counts, instead of biosAnyOf.
    qint64 biosSize = 0;
    // Systems served by one emulator (Dolphin: GameCube and Wii) can share
    // its system folder in the app's data, so support files come once.
    QString sharedSystemDir;
    // A folder the core writes inside the save directory that holds only
    // what can be rebuilt (Dolphin's shader cache, "User/Cache"): linked to
    // ~/.cache/emuji/<system>, so it isn't synced with the saves.
    QString cacheLink;
    QString database;      // libretro-database DAT, e.g. "no-intro/Nintendo - Game Boy"
    // Support files the core needs (fonts, compatibility tables), downloaded
    // with it into the app's data — never into the user's Bios folder.
    QString assets;        // support files published with the core in emuji-cores ("PPSSPP.zip")
    QString assetsCheck;   // file that proves they're installed, "PPSSPP/compat.ini"
};

class SystemCatalog {
public:
    static const SystemCatalog &instance();

    const QList<SystemDef> &systems() const { return m_systems; }
    const SystemDef *byId(const QString &id) const;
    const SystemDef *byExtension(const QString &ext) const;
    // The system a file belongs to. Extensions shared by several Sony systems
    // (.iso, .pbp) are told apart by looking inside the file: a PSP disc has a
    // PSP_GAME folder, a PS2 disc a SYSTEM.CNF with BOOT2, a PS1 eboot the
    // "ME" category. Returns nullptr for files no enabled system can run.
    const SystemDef *forFile(const QString &path) const;
    // True when the system's support files still have to be downloaded.
    static bool assetsMissing(const SystemDef &system);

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
QString systemDir(const SystemDef &system);           // the core's system directory
// Before a game starts: what an emulator remembered of where the Emuji folder
// was (absolute paths) set to where it is now, so that moving or copying the
// folder breaks nothing (removeBeforeStart, storageNote).
void prepareStart(const SystemDef &system);
QString biosDir(const SystemDef &system);             // the user's Bios/<biosFolder>
QString assetDir(const SystemDef &system);            // app-managed support files (PPSSPP assets)
QString saveDir(const QString &systemId);
QString saveDirFor(const SystemDef &system); // saveDir(), with the cache link in place
QString stateDir(const QString &systemId, const QString &gameId);
// Same path, without creating it.
QString statePath(const QString &systemId, const QString &gameId);
// Cover chosen by the user: <Emuji>/Saves/<system>/Covers/<game>.png (not created).
QString customCoverPath(const QString &systemId, const QString &gameId);
QString userCoreDir();
QString playlistsRoot(); // the lists Emuji writes for multi-disc games, one folder per system
QString playlistDir(const QString &systemId);         // disc lists Emuji writes for multi-disc games
} // namespace Paths

} // namespace emuji
