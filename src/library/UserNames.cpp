// SPDX-License-Identifier: GPL-3.0-or-later
#include "UserNames.h"

#include "core/SystemCatalog.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSaveFile>

namespace emuji::names {

static QString path(File file)
{
    const QString name = file == File::Recent   ? QStringLiteral("/recent.json")
                         : file == File::Titles ? QStringLiteral("/titles.json")
                                                : QStringLiteral("/sort-names.json");
    return Paths::dataRoot() + name;
}

QJsonObject read(File file)
{
    QFile f(path(file));
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}

bool write(File file, const QJsonObject &names)
{
    QDir().mkpath(Paths::dataRoot());
    const QByteArray json = QJsonDocument(names).toJson(file == File::Recent ? QJsonDocument::Compact : QJsonDocument::Indented);
    QSaveFile f(path(file));
    return f.open(QIODevice::WriteOnly) && f.write(json) == json.size() && f.commit();
}

void rename(const QList<Rename> &renames)
{
    for (const File file : {File::Recent, File::Titles, File::SortAs}) {
        QJsonObject names = read(file);
        bool moved = false;
        for (const Rename &r : renames) {
            const QString from = r.systemId + u'/' + r.from;
            if (names.contains(from)) {
                names.insert(r.systemId + u'/' + r.to, names.value(from));
                names.remove(from);
                moved = true;
            }
        }
        if (moved)
            write(file, names);
    }
}

} // namespace emuji::names
