// SPDX-License-Identifier: GPL-3.0-or-later
#include "OldCores.h"

#include "CoreTags.h"
#include "Platform.h"
#include "ResumeManifest.h"
#include "WriteWhole.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>

Q_LOGGING_CATEGORY(lcOldCores, "emuji.oldcores", QtInfoMsg)

namespace emuji::OldCores {

namespace {
QString root() { return QDir(Paths::userCoreDir()).filePath(QStringLiteral("previous")); }

bool readAll(const QString &path, QByteArray *data)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    *data = f.readAll();
    return f.error() == QFileDevice::NoError && data->size() == f.size();
}
} // namespace

bool keep(const QString &path)
{
    if (!QFileInfo::exists(path))
        return true;
    QByteArray library, record;
    if (!readAll(path, &library))
        return false;
    const QString recordPath = path + QStringLiteral(".json");
    if (QFileInfo::exists(recordPath) && !readAll(recordPath, &record))
        return false;
    // One folder for each build. The library last: with it, the rest is there.
    const QString name = QString::fromLatin1(QCryptographicHash::hash(library + record, QCryptographicHash::Sha256).toHex().left(16));
    const QString dir = root() + u'/' + name;
    const QString copy = dir + u'/' + QFileInfo(path).fileName();
    if (QFileInfo(copy).size() == library.size())
        return true;
    if (!QDir().mkpath(dir) || (!record.isEmpty() && !writeWhole(copy + QStringLiteral(".json"), record)) || !writeWhole(copy, library)) {
        qCWarning(lcOldCores) << "Could not keep" << path << "in" << dir;
        return false;
    }
    QFile::setPermissions(copy, QFile::permissions(path));
    qCInfo(lcOldCores) << "Kept for the saves made with it:" << copy;
    return true;
}

QString thatMade(const QString &made, const SystemDef &system, const QString &host)
{
    const QString systemDir = Paths::systemDir(system);
    const QString installed = SystemCatalog::findCore(system);
    if (installed.isEmpty())
        return {};
    const QString now = CoreTags::of(installed, systemDir, host);
    if (made.isEmpty() || now.isEmpty() || resume::sameCore(made, now))
        return installed;
    // The newest first. The very same build before one that may be the same.
    QString maybe;
    for (const QFileInfo &dir : QDir(root()).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time)) {
        for (const QString &stem : system.cores) {
            const QString path = dir.absoluteFilePath() + u'/' + stem + platform::coreSuffix();
            if (!QFileInfo::exists(path))
                continue;
            const QString tag = CoreTags::of(path, systemDir, host);
            if (tag == made)
                return path;
            if (maybe.isEmpty() && !tag.isEmpty() && resume::sameCore(made, tag))
                maybe = path;
        }
    }
    return maybe;
}

} // namespace emuji::OldCores
