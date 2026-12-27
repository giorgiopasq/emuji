// SPDX-License-Identifier: GPL-3.0-or-later
#include "SaveFiles.h"

#include <QFile>
#include <QLoggingCategory>
#include <QSaveFile>

#include <memory>
#include <vector>

Q_LOGGING_CATEGORY(lcSaves, "emuji.saves", QtInfoMsg)

namespace emuji::saves {

bool writeWith(const File &file, const QList<File> &beside)
{
    std::vector<std::unique_ptr<QSaveFile>> ready;
    for (const File &one : QList<File>{file} + beside) {
        auto f = std::make_unique<QSaveFile>(one.path);
        // The flush too: on a full disk that is where a short file shows.
        // Leaving here drops the new files; the old ones were not touched.
        if (!f->open(QIODevice::WriteOnly) || f->write(one.data) != one.data.size() || !f->flush())
            return false;
        ready.push_back(std::move(f));
    }
    if (!ready.front()->commit())
        return false;
    for (size_t i = 1; i < ready.size(); ++i)
        if (!ready[i]->commit())
            qCWarning(lcSaves) << "Non sostituito:" << ready[i]->fileName() << "-" << ready[i]->errorString();
    return true;
}

bool keepCopy(const QString &path, const QByteArray &content)
{
    const QString base = path + u'-' + QString::number(content.size());
    for (int n = 1; n < 100; ++n) {
        const QString copy = n == 1 ? base : base + u'-' + QString::number(n);
        QFile there(copy);
        if (!there.exists())
            return writeWith({copy, content});
        if (there.open(QIODevice::ReadOnly) && there.readAll() == content)
            return true;
    }
    return false;
}

} // namespace emuji::saves
