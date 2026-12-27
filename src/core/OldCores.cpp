// SPDX-License-Identifier: GPL-3.0-or-later
#include "OldCores.h"

#include "Background.h"
#include "CoreTags.h"
#include "Platform.h"
#include "ResumeManifest.h"
#include "WriteWhole.h"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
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

QStringList kept(const SystemDef &system) // the newest first
{
    QStringList out;
    for (const QFileInfo &dir : QDir(root()).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time))
        for (const QString &stem : system.cores)
            if (const QString path = dir.absoluteFilePath() + u'/' + stem + platform::coreSuffix(); QFileInfo::exists(path))
                out << path;
    return out;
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
    const QString recordCopy = copy + QStringLiteral(".json");
    // Read, not measured: this one is all that will be left. What is missing
    // or damaged is written again, now that it can be.
    auto whole = [&] {
        QByteArray l, r;
        return readAll(copy, &l) && l == library && (record.isEmpty() || (readAll(recordCopy, &r) && r == record));
    };
    if (whole())
        return true;
    if (!QDir().mkpath(dir) || (!record.isEmpty() && !writeWhole(recordCopy, record)) || !writeWhole(copy, library) || !whole()) {
        qCWarning(lcOldCores) << "Could not keep" << path << "in" << dir;
        return false;
    }
    QFile::setPermissions(copy, QFile::permissions(path));
    qCInfo(lcOldCores) << "Kept for the saves made with it:" << copy;
    return true;
}

QString thatMade(const QString &made, const SystemDef &system, const QString &host)
{
    // The window waits for this: a limit for all of them together.
    QElapsedTimer t;
    t.start();
    auto left = [&t] { return int(qMax<qint64>(1, 10000 - t.elapsed())); };
    const QString systemDir = Paths::systemDir(system);
    const QString installed = SystemCatalog::findCore(system);
    if (installed.isEmpty() || made.isEmpty())
        return installed;
    const QString now = CoreTags::of(installed, systemDir, host, qMin(8000, left()));
    if (now == made)
        return installed;
    // The very same version before one that may be the same (its commit isn't
    // known): the installed one, then the newest.
    QString maybe = !now.isEmpty() && resume::sameCore(made, now) ? installed : QString();
    for (const QString &path : kept(system)) {
        const QString tag = CoreTags::of(path, systemDir, host, qMin(4000, left()));
        if (tag == made)
            return path;
        if (maybe.isEmpty() && !tag.isEmpty() && resume::sameCore(made, tag))
            maybe = path;
        if (t.elapsed() >= 10000)
            break;
    }
    // One installed that doesn't say what it is: only if none of the others will do.
    return !maybe.isEmpty() || !now.isEmpty() ? maybe : installed;
}

void learn(const QString &host)
{
    for (const SystemDef &system : SystemCatalog::instance().systems()) {
        QStringList all = kept(system);
        all.prepend(SystemCatalog::findCore(system));
        for (const QString &path : std::as_const(all)) {
            if (background::stopping())
                return;
            if (!path.isEmpty())
                CoreTags::of(path, Paths::systemDir(system), host, 30000);
        }
    }
}

} // namespace emuji::OldCores
