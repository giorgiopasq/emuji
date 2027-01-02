// SPDX-License-Identifier: GPL-3.0-or-later
#include "SystemCatalog.h"
#include "core/WriteWhole.h"
#include "DiscImage.h"
#include "Platform.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCoreApplication>
#include <QLoggingCategory>
#include <QStandardPaths>

Q_LOGGING_CATEGORY(lcCatalog, "emuji.catalog")

namespace emuji {

const SystemCatalog &SystemCatalog::instance()
{
    static const SystemCatalog catalog;
    return catalog;
}

SystemCatalog::SystemCatalog()
{
    QFile f(QStringLiteral(":/emuji/data/systems.json"));
    if (!f.open(QIODevice::ReadOnly))
        qFatal("systems.json missing from the resources");
    const auto doc = QJsonDocument::fromJson(f.readAll());
    for (const auto &v : doc.object().value(QStringLiteral("systems")).toArray()) {
        const auto o = v.toObject();
        SystemDef s;
        s.id = o.value(QStringLiteral("id")).toString();
        s.name = o.value(QStringLiteral("name")).toString();
        for (const auto &e : o.value(QStringLiteral("extensions")).toArray())
            s.extensions << e.toString().toLower();
        for (const auto &c : o.value(QStringLiteral("cores")).toArray())
            s.cores << c.toString();
        const auto opts = o.value(QStringLiteral("options")).toObject();
        for (auto it = opts.begin(); it != opts.end(); ++it)
            s.options.insert(it.key().toUtf8(), it.value().toString().toUtf8());
        // "gameOptions": [{"games": ["SLES-51818", ...], "options": {...}, "why": "..."}]
        for (const auto &g : o.value(QStringLiteral("gameOptions")).toArray()) {
            const QJsonObject group = g.toObject();
            QHash<QByteArray, QByteArray> gopts;
            const auto go = group.value(QStringLiteral("options")).toObject();
            for (auto it = go.begin(); it != go.end(); ++it)
                gopts.insert(it.key().toUtf8(), it.value().toString().toUtf8());
            for (const auto &code : group.value(QStringLiteral("games")).toArray())
                s.gameOptions.insert(code.toString().toUpper(), gopts);
        }
        {
            const QJsonObject lang = o.value(QStringLiteral("languageOption")).toObject();
            s.languageKey = lang.value(QStringLiteral("key")).toString().toUtf8();
            const QJsonObject values = lang.value(QStringLiteral("values")).toObject();
            for (auto it = values.begin(); it != values.end(); ++it)
                s.languageValues.insert(it.key(), it.value().toString().toUtf8());
        }
        if (o.contains(QStringLiteral("resolution"))) {
            const QJsonObject r = o.value(QStringLiteral("resolution")).toObject();
            s.resolution.key = r.value(QStringLiteral("key")).toString().toUtf8();
            s.resolution.lines = r.value(QStringLiteral("lines")).toInt();
            s.resolution.integrated = r.value(QStringLiteral("integrated")).toDouble(1);
            s.resolution.discrete = r.value(QStringLiteral("discrete")).toDouble(1);
            for (const QJsonValue &v : r.value(QStringLiteral("values")).toArray())
                s.resolution.values.append({v.toArray().at(0).toDouble(), v.toArray().at(1).toString().toUtf8()});
            const QJsonObject with = r.value(QStringLiteral("with")).toObject();
            for (auto it = with.begin(); it != with.end(); ++it)
                s.withGpu.insert(it.key().toUtf8(), it.value().toString().toUtf8());
        }
        s.requiresHwRender = o.value(QStringLiteral("requiresHwRender")).toBool();
        s.hwSharedContext = o.value(QStringLiteral("hwSharedContext")).toBool();
        s.preferVulkan = o.value(QStringLiteral("renderer")).toString() == u"vulkan";
        s.saveStates = o.value(QStringLiteral("saveStates")).toBool(true);
        s.usualLoadErrors = o.value(QStringLiteral("usualLoadErrors")).toBool();
        s.experimental = o.value(QStringLiteral("experimental")).toBool();
        s.consoleStorage = o.value(QStringLiteral("consoleStorage")).toBool();
        for (const auto &f : o.value(QStringLiteral("firmwareLinks")).toArray())
            s.firmwareLinks << f.toString();
        s.firmwareInstalled = o.value(QStringLiteral("firmwareInstalled")).toString();
        for (const QJsonValue &v : o.value(QStringLiteral("removeBeforeStart")).toArray())
            s.removeBeforeStart << v.toString();
        const QJsonObject note = o.value(QStringLiteral("storageNote")).toObject();
        s.storageNote = note.value(QStringLiteral("file")).toString();
        s.storageNoteValue = note.value(QStringLiteral("value")).toString();
        {
            const QJsonObject dl = o.value(QStringLiteral("firmwareDownload")).toObject();
            s.firmwareList = dl.value(QStringLiteral("list")).toString();
            for (const auto &f : dl.value(QStringLiteral("files")).toArray()) {
                const QJsonObject fo = f.toObject();
                s.firmwareFiles.append({fo.value(QStringLiteral("name")).toString(), fo.value(QStringLiteral("url")).toString(),
                                        qint64(fo.value(QStringLiteral("size")).toDouble()),
                                        fo.value(QStringLiteral("sha256")).toString().toLower(),
                                        fo.value(QStringLiteral("pattern")).toString()});
            }
        }
        s.portDevice = unsigned(o.value(QStringLiteral("portDevice")).toInt());
        s.database = o.value(QStringLiteral("database")).toString();
        s.biosFolder = o.value(QStringLiteral("biosFolder")).toString();
        s.biosLink = o.value(QStringLiteral("biosLink")).toString();
        s.biosSize = qint64(o.value(QStringLiteral("biosSize")).toDouble());
        s.sharedSystemDir = o.value(QStringLiteral("sharedSystemDir")).toString();
        s.cacheLink = o.value(QStringLiteral("cacheLink")).toString();
        s.assets = o.value(QStringLiteral("assets")).toString();
        s.assetsCheck = o.value(QStringLiteral("assetsCheck")).toString();
        s.keyboardProfile = o.value(QStringLiteral("keyboardProfile")).toString(QStringLiteral("nintendo"));
        s.keyboardStick = o.value(QStringLiteral("keyboardStick")).toBool();
        s.analogStick = o.value(QStringLiteral("analogStick")).toBool();
        s.ownBios = o.value(QStringLiteral("ownBios")).toString();
        for (const auto &b : o.value(QStringLiteral("biosAnyOf")).toArray())
            s.biosAnyOf << b.toString();
        m_systems << s;
    }
}

const SystemDef *SystemCatalog::byId(const QString &id) const
{
    for (const auto &s : m_systems)
        if (s.id == id)
            return &s;
    return nullptr;
}

const SystemDef *SystemCatalog::byExtension(const QString &ext) const
{
    const QString e = ext.toLower();
    for (const auto &s : m_systems)
        if (s.extensions.contains(e))
            return &s;
    return nullptr;
}

namespace {

// A file inside a PS Vita game folder (eboot.bin, sce_sys/, sce_module/...):
// the folder, up to a few levels above, holds sce_sys/param.sfo.
bool insideVitaGame(const QFileInfo &fi)
{
    QDir dir = fi.absoluteDir();
    for (int i = 0; i < 4; ++i) {
        if (QFileInfo::exists(dir.filePath(QStringLiteral("sce_sys/param.sfo"))))
            return true;
        if (!dir.cdUp())
            break;
    }
    return false;
}

// A file inside a PS3 game folder: a PS3_GAME (or PS3_UPDATE...) folder on the way.
bool insidePs3Game(const QString &path)
{
    const QStringList parts = QDir::fromNativeSeparators(path).split(u'/');
    for (int i = 0; i + 1 < parts.size(); ++i)
        for (const char *d : {"PS3_GAME", "PS3_UPDATE", "PS3_EXTRA", "PS3_VPRM"})
            if (parts[i].compare(QLatin1String(d), Qt::CaseInsensitive) == 0)
                return true;
    return false;
}

} // namespace

const SystemDef *SystemCatalog::forFile(const QString &path) const
{
    const QFileInfo info(path);
    const QString ext = info.suffix().toLower();
    // PS3 and PS Vita games are folders: one file stands for the game.
    auto takes = [this, &ext](const char *id) -> const SystemDef * {
        const SystemDef *s = byId(QLatin1String(id));
        return s && s->extensions.contains(ext) ? s : nullptr;
    };
    if (ext == u"sfb")
        return info.fileName().compare(u"PS3_DISC.SFB", Qt::CaseInsensitive) == 0 ? takes("ps3") : nullptr;
    if (ext == u"sfo") {
        // PS3_GAME/PARAM.SFO of a folder without PS3_DISC.SFB (digital or
        // trimmed dumps); with one, the .sfb stands for the game.
        if (info.fileName().compare(u"PARAM.SFO", Qt::CaseInsensitive) != 0
            || info.dir().dirName().compare(u"PS3_GAME", Qt::CaseInsensitive) != 0)
            return nullptr;
        QDir game = info.absoluteDir();
        game.cdUp();
        for (const QFileInfo &e : game.entryInfoList(QDir::Files))
            if (e.fileName().compare(u"PS3_DISC.SFB", Qt::CaseInsensitive) == 0)
                return nullptr;
        return takes("ps3");
    }
    if (ext == u"pkg") {
        const QString id = disc::pkgSystem(path);
        return id.isEmpty() ? nullptr : takes(id.toLatin1().constData());
    }
    if (ext == u"vpk")
        return takes("psvita");
    if (info.fileName().compare(u"eboot.bin", Qt::CaseInsensitive) == 0 && !disc::vitaSfo(path).isEmpty())
        return byId(QStringLiteral("psvita"));
    if (insidePs3Game(path) || insideVitaGame(info))
        return nullptr; // the rest of such a folder belongs to its game
    if (ext == u"m3u") {
        // A disc list belongs to the system of its first disc.
        QFile f(path);
        if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
            while (!f.atEnd()) {
                const QString line = QString::fromUtf8(f.readLine()).trimmed().section(u'|', 0, 0);
                if (line.isEmpty() || line.startsWith(u'#'))
                    continue;
                const QString first = QDir::cleanPath(QFileInfo(path).absoluteDir().absoluteFilePath(line));
                const SystemDef *s = QFileInfo(first).suffix().compare(u"m3u", Qt::CaseInsensitive) != 0
                                         ? forFile(first) : nullptr;
                return s && s->extensions.contains(ext) ? s : nullptr;
            }
        }
        return nullptr;
    }
    // Disc images shared by several systems (Sony's, GameCube and Wii): look inside.
    if (ext == u"iso" || ext == u"cso" || ext == u"pbp" || ext == u"cue" || ext == u"ccd" || ext == u"chd"
        || ext == u"gcm" || ext == u"rvz" || ext == u"wia" || ext == u"gcz" || ext == u"ciso" || ext == u"wbfs") {
        if (const QString id = disc::detectSystem(path); !id.isEmpty()) {
            const SystemDef *s = byId(id);
            // Recognised, but that system doesn't take this format (yet).
            return s && s->extensions.contains(ext) ? s : nullptr;
        }
        // An .iso nobody recognises: GameCube and Wii discs always carry
        // their magic, so it is most likely PSP homebrew, as before.
        if (ext == u"iso")
            return byId(QStringLiteral("psp"));
    }
    // .exe: only a PlayStation program ("PS-X EXE" at the start), not any
    // Windows program that happens to be in the folder.
    if (ext == u"exe") {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) && f.read(8) == QByteArrayLiteral("PS-X EXE") ? byExtension(ext) : nullptr;
    }
    return byExtension(ext);
}

bool SystemCatalog::assetsMissing(const SystemDef &system)
{
    if (system.assets.isEmpty())
        return false;
    return !QFileInfo::exists(Paths::assetDir(system) + u'/' + system.assetsCheck);
}

QStringList SystemCatalog::coreSearchPaths()
{
    QStringList paths;
    const QString env = qEnvironmentVariable("EMUJI_CORE_DIR");
    if (!env.isEmpty())
        paths << env.split(QDir::listSeparator(), Qt::SkipEmptyParts);
    paths << Paths::userCoreDir();
#ifdef __linux__
    paths
#if defined(__aarch64__)
          << QStringLiteral("/usr/lib/aarch64-linux-gnu/libretro")
#else
          << QStringLiteral("/usr/lib/x86_64-linux-gnu/libretro")
#endif
          << QStringLiteral("/usr/lib/libretro")
          << QStringLiteral("/usr/local/lib/libretro");
#endif
    return paths;
}

QString SystemCatalog::findCore(const SystemDef &system, QString *coreStem)
{
    const QStringList dirs = coreSearchPaths();
    for (const QString &stem : system.cores) {
        for (const QString &dir : dirs) {
            const QString candidate = QDir(dir).filePath(stem + platform::coreSuffix());
            if (QFileInfo::exists(candidate)) {
                if (coreStem)
                    *coreStem = stem;
                return candidate;
            }
        }
    }
    return {};
}

QString SystemCatalog::biosProblem(const SystemDef &system)
{
    if (system.biosAnyOf.isEmpty() && system.biosSize <= 0)
        return {};
    // (Not installed yet: the one Emuji downloads.)
    if (QString core; !system.ownBios.isEmpty() && (findCore(system, &core).isEmpty() || core == system.ownBios))
        return {};
    // Firmware the core installed once is enough (the update file may be gone).
    if (system.consoleStorage && !system.firmwareInstalled.isEmpty()
        && QFileInfo::exists(Paths::saveDir(system.id) + u'/' + system.firmwareInstalled))
        return {};
    if (system.consoleStorage) {
        const QDir dir(Paths::biosDir(system));
        QStringList missing;
        for (const QString &name : system.biosAnyOf) {
            bool found = false;
            for (const QFileInfo &e : dir.entryInfoList(QDir::Files))
                found |= e.fileName().compare(name, Qt::CaseInsensitive) == 0;
            if (!found)
                missing << name;
        }
        if (missing.isEmpty())
            return {};
        return QCoreApplication::translate("SystemCatalog", "%1 needs the console's system software (%2): download it from the PlayStation website, then add it with Add BIOS")
            .arg(system.name, missing.join(QStringLiteral(", ")));
    }
    const QDir dir(Paths::biosDir(system));
    const QFileInfoList entries = dir.entryInfoList(QDir::Files);
    for (const QFileInfo &e : entries) {
        if (system.biosSize > 0 && e.size() == system.biosSize)
            return {};
        // Be lenient with case: SCPH5501.BIN works too.
        for (const QString &name : system.biosAnyOf)
            if (e.fileName().compare(name, Qt::CaseInsensitive) == 0)
                return {};
    }
    if (system.biosAnyOf.isEmpty())
        return QCoreApplication::translate("SystemCatalog", "%1 needs the console BIOS: add the file dumped from your console (%2 MB) with Add BIOS, or copy it into the folder %3")
            .arg(system.name).arg(system.biosSize / (1024 * 1024)).arg(dir.absolutePath());
    return QCoreApplication::translate("SystemCatalog", "%1 needs the console BIOS: add the file dumped from your console with Add BIOS (Emuji recognises it), or copy one of these files (%2) into the folder %3")
        .arg(system.name, system.biosAnyOf.join(QStringLiteral(", ")), dir.absolutePath());
}

namespace Paths {

static QString ensure(const QString &path)
{
    QDir().mkpath(path);
    return path;
}

static QString g_saveRoot;
static QString g_biosRoot;

void configure(const QString &saveRoot, const QString &biosRoot)
{
    g_saveRoot = saveRoot;
    g_biosRoot = biosRoot;
}

QString appDataDir()
{
    return ensure(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/emuji"));
}

QString dataRoot()
{
    const QString env = qEnvironmentVariable("EMUJI_DATA_DIR");
    if (!env.isEmpty())
        return ensure(env);
    if (!g_saveRoot.isEmpty())
        return ensure(g_saveRoot);
    return appDataDir();
}

QString assetDir(const SystemDef &system)
{
    const QString name = system.sharedSystemDir.isEmpty() ? system.id : system.sharedSystemDir;
    return ensure(appDataDir() + QStringLiteral("/system/") + name);
}

QString saveDirFor(const SystemDef &system)
{
    const QString dir = saveDir(system.id);
    if (!system.cacheLink.isEmpty()) {
        // <Saves>/gc/User/Cache -> ~/.cache/emuji/gc
        const QString link = dir + u'/' + system.cacheLink;
        const QString target = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation)
                               + QStringLiteral("/emuji/") + system.id;
        QDir().mkpath(target);
        platform::ensureLink(target, link, true); // a real folder there (made before): left as it is
    }
    return dir;
}

QString biosDir(const SystemDef &system)
{
    QString root;
    if (qEnvironmentVariableIsEmpty("EMUJI_DATA_DIR") && !g_biosRoot.isEmpty())
        root = g_biosRoot;
    else
        root = dataRoot() + QStringLiteral("/Bios");
    return ensure(system.biosFolder.isEmpty() ? root : root + u'/' + system.biosFolder);
}

void prepareStart(const SystemDef &system)
{
    const QString dir = systemDir(system);
    // RPCS3's config/vfs.yml holds the folder it was given the first time
    // ($(EmulatorDir)); kept, a moved Emuji folder has it look for the
    // firmware, and write saves, where the folder used to be. Without the
    // file, the core writes it again with the folder it is given now.
    for (const QString &rel : system.removeBeforeStart) {
        const QString path = dir + u'/' + rel;
        if (QFileInfo(path).isFile() && !QFile::remove(path))
            qCWarning(lcCatalog) << "Could not remove" << path;
    }
    // Vita3K's storage_location.txt names the folder it last used: another
    // one and it moves "its" data from there at the start, over what is in
    // the folder now (a copy of the Emuji folder left behind would overwrite
    // newer saves). It must name the folder it is given now.
    if (!system.storageNote.isEmpty()) {
        const QString note = dir + u'/' + system.storageNote;
        const QByteArray value = (dir + u'/' + system.storageNoteValue).toUtf8() + '\n';
        QFile current(note);
        if (!(current.open(QIODevice::ReadOnly) && current.readAll() == value)) {
            current.close();
            QDir().mkpath(QFileInfo(note).absolutePath());
            if (!writeWhole(note, value))
                qCWarning(lcCatalog) << "Could not write" << note;
            else
                qCInfo(lcCatalog) << "Location of the emulator's data updated:" << note;
        }
    }
}

QString systemDir(const SystemDef &system)
{
    if (system.consoleStorage) {
        // PS3, PS Vita: the core installs the firmware and keeps the
        // console's storage (saves, installed games) in its system folder,
        // so that folder is the system's save folder; the firmware the user
        // added to Bios/<system> is linked in where the core looks for it.
        const QString dir = saveDir(system.id);
        const QString bios = biosDir(system);
        for (const QString &rel : system.firmwareLinks) {
            // The file in Bios/, whatever the case of its name; none: a stale
            // link of ours goes, a real file there (the user's) stays.
            QString target;
            const QString want = QFileInfo(rel).fileName();
            for (const QFileInfo &e : QDir(bios).entryInfoList(QDir::Files))
                if (e.fileName().compare(want, Qt::CaseInsensitive) == 0)
                    target = e.absoluteFilePath();
            platform::ensureLink(target, dir + u'/' + rel, false);
        }
        return dir;
    }
    if (!system.biosLink.isEmpty()) {
        // <app data>/system/ps2/pcsx2/bios -> <Emuji>/Bios/ps2
        const QString dir = assetDir(system);
        const QString link = dir + u'/' + system.biosLink;
        // The Emuji folder moved: relinked. A real file or folder there is
        // not ours to delete.
        if (!platform::ensureLink(biosDir(system), link, true))
            qWarning("%s is not a link: the BIOS in Bios/%s won't be seen",
                     qPrintable(link), qPrintable(system.biosFolder));
        return dir;
    }
    // Cores that bring their own support files and need no firmware from the
    // user (PPSSPP) get a system folder of their own inside the app's data.
    if (!system.assets.isEmpty() && system.biosFolder.isEmpty())
        return assetDir(system);
    return biosDir(system);
}

QString saveDir(const QString &systemId) { return ensure(dataRoot() + u'/' + systemId); }
QString statePath(const QString &systemId, const QString &gameId)
{
    return dataRoot() + u'/' + systemId + QStringLiteral("/States/") + gameId;
}
QString stateDir(const QString &systemId, const QString &gameId) { return ensure(statePath(systemId, gameId)); }
QString customCoverPath(const QString &systemId, const QString &gameId)
{
    return dataRoot() + u'/' + systemId + QStringLiteral("/Covers/") + gameId + QStringLiteral(".png");
}
QString userCoreDir()
{
    // An ARM PC runs the x64 Emuji too, and may have had that one first: each
    // has its emulators, the other's don't load in it.
#if defined(_WIN32) && defined(__aarch64__)
    return ensure(appDataDir() + QStringLiteral("/cores-arm64"));
#else
    return ensure(appDataDir() + QStringLiteral("/cores"));
#endif
}

QString playlistsRoot() { return appDataDir() + QStringLiteral("/playlists"); }
QString playlistDir(const QString &systemId) { return ensure(playlistsRoot() + u'/' + systemId); }

} // namespace Paths

} // namespace emuji
