// SPDX-License-Identifier: GPL-3.0-or-later
#include "SystemCatalog.h"
#include "DiscImage.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCoreApplication>
#include <QStandardPaths>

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
        qFatal("systems.json mancante dalle risorse");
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
        s.requiresHwRender = o.value(QStringLiteral("requiresHwRender")).toBool();
        s.hwSharedContext = o.value(QStringLiteral("hwSharedContext")).toBool();
        s.preferVulkan = o.value(QStringLiteral("renderer")).toString() == u"vulkan";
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

const SystemDef *SystemCatalog::forFile(const QString &path) const
{
    const QString ext = QFileInfo(path).suffix().toLower();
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
        paths << env.split(u':', Qt::SkipEmptyParts);
    paths << Paths::userCoreDir()
          << QStringLiteral("/usr/lib/x86_64-linux-gnu/libretro")
          << QStringLiteral("/usr/lib/aarch64-linux-gnu/libretro")
          << QStringLiteral("/usr/lib/libretro")
          << QStringLiteral("/usr/local/lib/libretro");
    return paths;
}

QString SystemCatalog::findCore(const SystemDef &system, QString *coreStem)
{
    const QStringList dirs = coreSearchPaths();
    for (const QString &stem : system.cores) {
        for (const QString &dir : dirs) {
            const QString candidate = QDir(dir).filePath(stem + QStringLiteral("_libretro.so"));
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
        return QCoreApplication::translate("SystemCatalog", "%1 needs the console BIOS: add the file dumped from your console (%2 MB) with Add games, or copy it into the folder %3")
            .arg(system.name).arg(system.biosSize / (1024 * 1024)).arg(dir.absolutePath());
    return QCoreApplication::translate("SystemCatalog", "%1 needs the console BIOS: add the file dumped from your console with Add games (Emuji recognises it), or copy one of these files (%2) into the folder %3")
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
        const QFileInfo fi(link);
        if (fi.isSymLink()) {
            if (fi.symLinkTarget() != target) {
                QFile::remove(link);
                QFile::link(target, link);
            }
        } else if (!fi.exists()) {
            QDir().mkpath(QFileInfo(link).absolutePath());
            QFile::link(target, link);
        } // a real folder there (made before): left as it is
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

QString systemDir(const SystemDef &system)
{
    if (!system.biosLink.isEmpty()) {
        // <app data>/system/ps2/pcsx2/bios -> <Emuji>/Bios/ps2
        const QString dir = assetDir(system);
        const QString link = dir + u'/' + system.biosLink;
        const QString target = biosDir(system);
        const QFileInfo fi(link);
        if (fi.isSymLink()) {
            if (fi.symLinkTarget() != target) { // the Emuji folder moved: relink
                QFile::remove(link);
                QFile::link(target, link);
            }
        } else if (fi.exists()) {
            // A real file or folder there is not ours to delete.
            qWarning("%s is not a link: the BIOS in Bios/%s won't be seen",
                     qPrintable(link), qPrintable(system.biosFolder));
        } else {
            QDir().mkpath(QFileInfo(link).absolutePath());
            QFile::link(target, link);
        }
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
QString userCoreDir() { return ensure(appDataDir() + QStringLiteral("/cores")); }

QString playlistDir(const QString &systemId) { return ensure(appDataDir() + QStringLiteral("/playlists/") + systemId); }

} // namespace Paths

} // namespace emuji
