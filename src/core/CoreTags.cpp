// SPDX-License-Identifier: GPL-3.0-or-later
#include "CoreTags.h"

#include "WriteWhole.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>

Q_LOGGING_CATEGORY(lcTags, "emuji.coretags", QtInfoMsg)

namespace emuji::CoreTags {

namespace {

QString file()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/emuji/core-tags.json");
}

QJsonObject load()
{
    QFile f(file());
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}

// This very file, and the record beside it (which has the commit).
QString stamp(const QString &path)
{
    QString out;
    for (const QString &p : {path, path + QStringLiteral(".json")}) {
        const QFileInfo fi(p);
        out += QStringLiteral("%1 %2 ").arg(fi.exists() ? fi.size() : -1).arg(fi.exists() ? fi.lastModified().toMSecsSinceEpoch() : 0);
    }
    return out;
}

} // namespace

void remember(const QString &path, const QString &tag)
{
    const QString key = QFileInfo(path).absoluteFilePath();
    QJsonObject all = load();
    const QJsonObject now{{QStringLiteral("stamp"), stamp(path)}, {QStringLiteral("tag"), tag}};
    if (tag.isEmpty() || all.value(key).toObject() == now)
        return;
    all.insert(key, now);
    QDir().mkpath(QFileInfo(file()).absolutePath());
    writeWhole(file(), QJsonDocument(all).toJson());
}

QString of(const QString &path, const QString &systemDir, const QString &host)
{
    const QJsonObject known = load().value(QFileInfo(path).absoluteFilePath()).toObject();
    if (known.value(QStringLiteral("stamp")).toString() == stamp(path))
        return known.value(QStringLiteral("tag")).toString();
    QTemporaryDir dir;
    const QString answer = dir.filePath(QStringLiteral("tag"));
    QProcess process;
    process.setProcessChannelMode(QProcess::ForwardedChannels);
    process.start(host, {QStringLiteral("--core-tag"), path, QStringLiteral("--system-dir"), systemDir, QStringLiteral("--output"), answer});
    if (!process.waitForFinished(8000)) {
        process.kill();
        process.waitForFinished(1000);
    }
    QFile f(answer);
    const QString tag = f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).trimmed() : QString();
    if (tag.isEmpty())
        qCWarning(lcTags) << "Versione non nota:" << path;
    remember(path, tag);
    return tag;
}

} // namespace emuji::CoreTags
