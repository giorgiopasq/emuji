// SPDX-License-Identifier: GPL-3.0-or-later
// What the fuzz targets share: a folder of this process, and an invariant
// that ends the run (and keeps the input) when it doesn't hold.
#pragma once

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QLoggingCategory>
#include <QTemporaryDir>

#include <cstdint>
#include <cstdio>
#include <cstdlib>

#define REQUIRE(what)                                                  \
    do {                                                               \
        if (!(what)) {                                                 \
            std::fprintf(stderr, "not true: %s (%s:%d)\n", #what, __FILE__, __LINE__); \
            std::abort();                                              \
        }                                                              \
    } while (0)

namespace fuzz {

// In memory (/dev/shm): thousands of small files a second.
inline QString folder()
{
    static QTemporaryDir dir(QDir(QStringLiteral("/dev/shm")).exists() ? QStringLiteral("/dev/shm/emuji-fuzz-XXXXXX")
                                                                       : QDir::tempPath() + QStringLiteral("/emuji-fuzz-XXXXXX"));
    static const bool quiet = [] {
        QLoggingCategory::setFilterRules(QStringLiteral("*=false"));
        return true;
    }();
    Q_UNUSED(quiet)
    return dir.path();
}

inline QString write(const QString &name, const QByteArray &data)
{
    const QString path = folder() + u'/' + name;
    QFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        f.write(data);
    return path;
}

} // namespace fuzz
