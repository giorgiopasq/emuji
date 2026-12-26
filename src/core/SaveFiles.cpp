// SPDX-License-Identifier: GPL-3.0-or-later
#include "SaveFiles.h"

#include <QFile>
#include <QSaveFile>

#include <memory>
#include <vector>

namespace emuji::saves {

bool writeTogether(const QList<File> &files)
{
    std::vector<std::unique_ptr<QSaveFile>> ready;
    for (const File &file : files) {
        auto f = std::make_unique<QSaveFile>(file.path);
        // The flush too: on a full disk that is where a short file shows.
        // Leaving here drops the new files; the old ones were not touched.
        if (!f->open(QIODevice::WriteOnly) || f->write(file.data) != file.data.size() || !f->flush())
            return false;
        ready.push_back(std::move(f));
    }
    for (const auto &f : ready)
        if (!f->commit())
            return false;
    return true;
}

bool keepCopy(const QString &path, const QByteArray &content)
{
    const QString base = path + u'-' + QString::number(content.size());
    for (int n = 1; n < 100; ++n) {
        const QString copy = n == 1 ? base : base + u'-' + QString::number(n);
        QFile there(copy);
        if (!there.exists())
            return writeTogether({{copy, content}});
        if (there.open(QIODevice::ReadOnly) && there.readAll() == content)
            return true;
    }
    return false;
}

} // namespace emuji::saves
