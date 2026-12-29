// SPDX-License-Identifier: GPL-3.0-or-later
// "Add games" archives (.zip, .7z, .rar): unpacked files stay in their
// folder, and no links or devices are made.
#include "fuzz.h"

#include "library/import/ArchiveExtractor.h"

#include <QDirIterator>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 1)
        return 0;
    static const char *const exts[] = {"zip", "7z", "rar"};
    const QString archive = fuzz::write(QStringLiteral("a.") + QLatin1String(exts[data[0] % 3]),
                                        QByteArray::fromRawData(reinterpret_cast<const char *>(data + 1), qsizetype(size - 1)));
    const QString base = fuzz::folder() + QStringLiteral("/unpack");
    const QString in = base + QStringLiteral("/in");
    QDir().mkpath(in);
    QString error;
    QStringList skipped;
    emuji::importer::unpack(archive, in, &skipped, &error);
    const auto all = QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot;
    REQUIRE(QDir(base).entryList(all) == QStringList{QStringLiteral("in")});
    QDirIterator it(in, all, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        REQUIRE(!it.fileInfo().isSymLink() && (it.fileInfo().isFile() || it.fileInfo().isDir()));
    }
    QDir(base).removeRecursively();
    return 0;
}
