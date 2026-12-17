// SPDX-License-Identifier: GPL-3.0-or-later
#include "SaveStatesModel.h"

#include "core/ResumeManifest.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QSaveFile>
#include <QUrl>

#include <algorithm>

namespace emuji {

SaveStatesModel::SaveStatesModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int SaveStatesModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_items.size());
}

QVariant SaveStatesModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_items.size())
        return {};
    const Item &it = m_items.at(index.row());
    switch (role) {
    case NameRole: return it.name;
    case Qt::DisplayRole:
    case TitleRole: return it.title;
    case KindRole: return int(it.kind);
    case ImageRole: return it.image;
    case DateRole: return QLocale().toString(it.date, QLocale::ShortFormat);
    default: return {};
    }
}

QHash<int, QByteArray> SaveStatesModel::roleNames() const
{
    return {{NameRole, "name"}, {TitleRole, "title"}, {KindRole, "kind"}, {ImageRole, "image"}, {DateRole, "date"}};
}

void SaveStatesModel::setDirectory(const QString &dir)
{
    if (dir == m_dir)
        return;
    m_dir = dir;
    Q_EMIT directoryChanged();
    refresh();
}

void SaveStatesModel::refresh()
{
    QVector<Item> items;
    const QDir dir(m_dir);
    const QFileInfoList states = m_dir.isEmpty() ? QFileInfoList()
                                                 : dir.entryInfoList({QStringLiteral("*.state")}, QDir::Files);
    for (const QFileInfo &fi : states) {
        Item it;
        it.name = fi.completeBaseName();
        it.date = fi.lastModified();
        const QString png = dir.filePath(it.name + QStringLiteral(".png"));
        // The ?t= suffix makes QML reload an overwritten screenshot.
        if (QFileInfo::exists(png))
            it.image = QUrl::fromLocalFile(png).toString() + QStringLiteral("?t=")
                + QString::number(QFileInfo(png).lastModified().toMSecsSinceEpoch());
        if (it.name == QLatin1String("auto")) {
            it.kind = Resume;
            it.title = QCoreApplication::translate("SaveStates", "Resume point");
        } else if (it.name == QLatin1String("slot1")) {
            it.kind = Quick;
            it.title = QCoreApplication::translate("SaveStates", "Quick save");
        } else {
            it.kind = User;
            QFile meta(dir.filePath(it.name + QStringLiteral(".json")));
            if (meta.open(QIODevice::ReadOnly))
                it.title = QJsonDocument::fromJson(meta.readAll()).object().value(QStringLiteral("title")).toString();
            if (it.title.isEmpty())
                it.title = QLocale().toString(it.date, QLocale::LongFormat);
        }
        items << it;
    }
    // Resume point, quick save, then user saves, newest first.
    std::sort(items.begin(), items.end(), [](const Item &a, const Item &b) {
        if (a.kind != b.kind)
            return a.kind < b.kind;
        return a.date > b.date;
    });
    beginResetModel();
    m_items = items;
    endResetModel();
    Q_EMIT countChanged();
}

QString SaveStatesModel::newName() const
{
    return QStringLiteral("save-") + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
}

bool SaveStatesModel::rename(const QString &name, const QString &title)
{
    if (m_dir.isEmpty() || !resume::isPlainName(name) || name == QLatin1String("auto") || name == QLatin1String("slot1"))
        return false;
    QSaveFile f(QDir(m_dir).filePath(name + QStringLiteral(".json")));
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(QJsonDocument(QJsonObject{{QStringLiteral("title"), title.trimmed()}}).toJson());
    const bool ok = f.commit();
    refresh();
    return ok;
}

bool SaveStatesModel::remove(const QString &name)
{
    if (m_dir.isEmpty() || !resume::isPlainName(name))
        return false;
    const QDir dir(m_dir);
    bool ok = QFile::remove(dir.filePath(name + QStringLiteral(".state")));
    QFile::remove(dir.filePath(name + QStringLiteral(".png")));
    QFile::remove(dir.filePath(name + QStringLiteral(".json")));
    QFile::remove(dir.filePath(name + QStringLiteral(".core")));
    refresh();
    return ok;
}

} // namespace emuji
