// SPDX-License-Identifier: GPL-3.0-or-later
#include "SystemCatalog.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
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
        s.requiresHwRender = o.value(QStringLiteral("requiresHwRender")).toBool();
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
    if (system.biosAnyOf.isEmpty())
        return {};
    const QDir dir(Paths::systemDir());
    // Be lenient with case: SCPH5501.BIN works too.
    const QStringList entries = dir.entryList(QDir::Files);
    for (const QString &e : entries)
        for (const QString &name : system.biosAnyOf)
            if (e.compare(name, Qt::CaseInsensitive) == 0)
                return {};
    return QObject::tr("%1 ha bisogno del BIOS della console. Copia uno di questi file (%2) nella cartella %3")
        .arg(system.name, system.biosAnyOf.join(QStringLiteral(", ")), dir.absolutePath());
}

namespace Paths {

static QString ensure(const QString &path)
{
    QDir().mkpath(path);
    return path;
}

QString dataRoot()
{
    const QString env = qEnvironmentVariable("EMUJI_DATA_DIR");
    if (!env.isEmpty())
        return ensure(env);
    return ensure(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
                  + QStringLiteral("/emuji"));
}

QString systemDir() { return ensure(dataRoot() + QStringLiteral("/system")); }
QString saveDir(const QString &systemId) { return ensure(dataRoot() + QStringLiteral("/saves/") + systemId); }
QString stateDir(const QString &systemId, const QString &gameId)
{
    return ensure(dataRoot() + QStringLiteral("/states/") + systemId + u'/' + gameId);
}
QString userCoreDir() { return ensure(dataRoot() + QStringLiteral("/cores")); }

} // namespace Paths

} // namespace emuji
