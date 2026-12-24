// SPDX-License-Identifier: GPL-3.0-or-later
// The zip reader for downloaded emulators.
#include "fuzz.h"

#include "core/ZipReader.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    const QByteArray zip = QByteArray::fromRawData(reinterpret_cast<const char *>(data), qsizetype(size));
    qint64 total = 0;
    QString error;
    emuji::unzipEach(zip, [&](const QString &, const QByteArray &d) { total += d.size(); return true; }, &error);
    REQUIRE(total <= qint64(4) << 30);
    // Unpacked: nothing may end up beside the folder.
    const QString base = fuzz::folder() + QStringLiteral("/zip");
    QDir().mkpath(base + QStringLiteral("/in"));
    emuji::unzipTo(zip, base + QStringLiteral("/in"), &error);
    REQUIRE(QDir(base).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot) == QStringList{QStringLiteral("in")});
    QDir(base).removeRecursively();
    return 0;
}
