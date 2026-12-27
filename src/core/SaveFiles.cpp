// SPDX-License-Identifier: GPL-3.0-or-later
#include "SaveFiles.h"

#include <QFile>
#include <QLoggingCategory>
#include <QSaveFile>

#include <chrono>
#include <filesystem>
#include <memory>
#include <thread>
#include <vector>

Q_LOGGING_CATEGORY(lcSaves, "emuji.saves", QtInfoMsg)

namespace emuji::saves {

bool writeWith(const File &file, const QList<File> &beside, const std::function<bool()> &ready)
{
    std::vector<std::unique_ptr<QSaveFile>> written;
    for (const File &one : QList<File>{file} + beside) {
        auto f = std::make_unique<QSaveFile>(one.path);
        // The flush too: on a full disk that is where a short file shows.
        // Leaving here drops the new files; the old ones were not touched.
        if (!f->open(QIODevice::WriteOnly) || f->write(one.data) != one.data.size() || !f->flush())
            return false;
        written.push_back(std::move(f));
    }
    if (ready && !ready())
        return false;
    if (!written.front()->commit())
        return false;
    for (size_t i = 1; i < written.size(); ++i)
        if (!written[i]->commit())
            qCWarning(lcSaves) << "Non sostituito:" << written[i]->fileName() << "-" << written[i]->errorString();
    return true;
}

bool read(const QString &path, QByteArray *content)
{
#ifdef _WIN32
    const std::filesystem::path file(path.toStdWString());
#else
    const std::filesystem::path file(QFile::encodeName(path).toStdString());
#endif
    for (int attempt = 0; attempt < 5; ++attempt) {
        if (attempt > 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        content->clear();
        // Not QFile::exists(): it says no for a folder that can't be looked into.
        std::error_code error;
        const auto status = std::filesystem::symlink_status(file, error);
        if (status.type() == std::filesystem::file_type::not_found)
            return true;
        QFile f(path);
        if (f.open(QIODevice::ReadOnly)) {
            const qint64 size = f.size();
            *content = f.readAll();
            if (f.error() == QFileDevice::NoError && content->size() == size)
                return true;
        }
        qCWarning(lcSaves) << "Salvataggio non leggibile:" << path << "-" << f.errorString();
    }
    content->clear();
    return false;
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
