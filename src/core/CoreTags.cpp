// SPDX-License-Identifier: GPL-3.0-or-later
#include "CoreTags.h"

#include "Background.h"
#include "WriteWhole.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QMutex>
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

QMutex g_mutex; // the file, and what didn't answer
QHash<QString, QString> g_silent; // path -> stamp

bool known(const QString &path, QString *tag)
{
    QMutexLocker lock(&g_mutex);
    const QString key = QFileInfo(path).absoluteFilePath(), now = stamp(path);
    if (g_silent.value(key) == now) {
        tag->clear();
        return true;
    }
    const QJsonObject o = load().value(key).toObject();
    *tag = o.value(QStringLiteral("tag")).toString();
    return o.value(QStringLiteral("stamp")).toString() == now;
}

} // namespace

QString hostBinary()
{
    return qEnvironmentVariable("EMUJI_CORE_HOST", QCoreApplication::applicationFilePath());
}

void remember(const QString &path, const QString &tag)
{
    if (tag.isEmpty())
        return;
    QMutexLocker lock(&g_mutex);
    const QString key = QFileInfo(path).absoluteFilePath();
    QJsonObject all = load();
    const QJsonObject now{{QStringLiteral("stamp"), stamp(path)}, {QStringLiteral("tag"), tag}};
    if (all.value(key).toObject() == now)
        return;
    all.insert(key, now);
    QDir().mkpath(QFileInfo(file()).absolutePath());
    writeWhole(file(), QJsonDocument(all).toJson());
}

Trial tryOut(const QString &path, const QString &systemDir, const QString &host, int timeoutMs)
{
    Trial trial;
    QTemporaryDir dir;
    const QString answer = dir.filePath(QStringLiteral("tag"));
    QProcess process;
    process.setProcessChannelMode(QProcess::ForwardedChannels);
    process.start(host, {QStringLiteral("--core-tag"), path, QStringLiteral("--system-dir"), systemDir, QStringLiteral("--output"), answer});
    QElapsedTimer t;
    t.start();
    do
        trial.ended = process.waitForFinished(100) || process.state() == QProcess::NotRunning;
    while (!trial.ended && t.elapsed() < timeoutMs && !background::stopping());
    // (Not by error(): it still says "timed out" after a wait of the loop above.)
    trial.clean = trial.ended && process.error() != QProcess::FailedToStart && process.exitStatus() == QProcess::NormalExit
                  && process.exitCode() == 0;
    if (!trial.ended) {
        process.kill();
        process.waitForFinished(1000);
    }
    QFile f(answer);
    trial.tag = f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).trimmed() : QString();
    return trial;
}

QString of(const QString &path, const QString &systemDir, const QString &host, int timeoutMs)
{
    QString tag;
    if (known(path, &tag))
        return tag;
    const QString before = stamp(path);
    const Trial trial = tryOut(path, systemDir, host, timeoutMs);
    tag = trial.tag;
    if (tag.isEmpty() && (trial.ended || timeoutMs >= 4000)) { // (it had its time)
        // Not asked again until Emuji is next started, or the file changes:
        // whoever waits here is the window.
        qCWarning(lcTags) << "Version not known:" << path;
        QMutexLocker lock(&g_mutex);
        g_silent.insert(QFileInfo(path).absoluteFilePath(), before);
    }
    remember(path, tag);
    return tag;
}

} // namespace emuji::CoreTags
