// SPDX-License-Identifier: GPL-3.0-or-later
// The zip reader of downloaded emulators: limits checked on the archive's
// index before anything is unpacked (a stored entry whose sizes disagree,
// an entry over 1 GB, over 4 GB in all), names that would leave the folder.
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QTemporaryDir>

#include <cstdio>
#include <zlib.h>

#include "core/ZipReader.h"
#include "full_disk.h"

using namespace emuji;

namespace {

struct Entry {
    QByteArray name;
    QByteArray data;   // stored as is (method 0) unless deflated is set
    quint16 method = 0;
    quint32 declaredSize = 0xFFFFFFFE; // 0xFFFFFFFE: the real size
};

void le16(QByteArray &b, quint16 v) { b.append(char(v & 0xFF)).append(char(v >> 8)); }
void le32(QByteArray &b, quint32 v) { le16(b, quint16(v & 0xFFFF)); le16(b, quint16(v >> 16)); }

QByteArray makeZip(const QList<Entry> &entries)
{
    QByteArray body, cd;
    for (const Entry &e : entries) {
        const quint32 crc = quint32(crc32(0L, reinterpret_cast<const Bytef *>(e.data.constData()), uInt(e.data.size())));
        const quint32 size = e.declaredSize == 0xFFFFFFFE ? quint32(e.data.size()) : e.declaredSize;
        const quint32 offset = quint32(body.size());
        le32(body, 0x04034b50); le16(body, 20); le16(body, 0); le16(body, e.method); le16(body, 0); le16(body, 0);
        le32(body, crc); le32(body, quint32(e.data.size())); le32(body, size);
        le16(body, quint16(e.name.size())); le16(body, 0); body.append(e.name); body.append(e.data);
        le32(cd, 0x02014b50); le16(cd, 20); le16(cd, 20); le16(cd, 0); le16(cd, e.method); le16(cd, 0); le16(cd, 0);
        le32(cd, crc); le32(cd, quint32(e.data.size())); le32(cd, size);
        le16(cd, quint16(e.name.size())); le16(cd, 0); le16(cd, 0); le16(cd, 0); le16(cd, 0); le32(cd, 0);
        le32(cd, offset); cd.append(e.name);
    }
    QByteArray zip = body;
    const quint32 cdOffset = quint32(zip.size());
    zip.append(cd);
    le32(zip, 0x06054b50); le16(zip, 0); le16(zip, 0);
    le16(zip, quint16(entries.size())); le16(zip, quint16(entries.size()));
    le32(zip, quint32(cd.size())); le32(zip, cdOffset); le16(zip, 0);
    return zip;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    int bad = 0;
    auto check = [&bad](bool ok, const char *what) {
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
        bad += ok ? 0 : 1;
    };
    QString name, error;

    const QByteArray good = makeZip({{"core.so", "ELF data", 0}});
    check(unzipFirst(good, &name, &error) == "ELF data" && name == u"core.so", "a plain archive is read");

    error.clear();
    check(unzipFirst(makeZip({{"a", "1234", 0, 9999}}), &name, &error).isEmpty()
              && error.contains(u"too large"), "stored entry whose sizes disagree: refused");

    error.clear();
    check(unzipFirst(makeZip({{"a", "x", 8, 0x80000000u}}), &name, &error).isEmpty()
              && error.contains(u"too large"), "an entry declaring 2 GB: refused");

    // Five entries of 1 GB each (the most one may be): over 4 GB in all.
    // Refused on the index, before any of them is inflated (no 1 GB
    // allocation: this returns at once).
    QList<Entry> five;
    for (int i = 0; i < 5; ++i)
        five.append({QByteArray("part") + QByteArray::number(i), "x", 8, 1u << 30});
    error.clear();
    QElapsedTimer t;
    t.start();
    const bool refused = unzipFirst(makeZip(five), &name, &error).isEmpty();
    check(refused && error.contains(u"too large once unpacked") && t.elapsed() < 500,
          "over 4 GB in all: refused before unpacking");

    QList<Entry> many;
    for (int i = 0; i < 20001; ++i)
        many.append({QByteArray("f") + QByteArray::number(i), "x", 0});
    error.clear();
    check(unzipFirst(makeZip(many), &name, &error).isEmpty() && error.contains(u"too many files"),
          "over 20000 files: refused");

    QTemporaryDir dir;
    error.clear();
    check(!unzipTo(makeZip({{"../escape.txt", "no", 0}}), dir.path(), &error)
              && !QFileInfo::exists(QDir(dir.path()).filePath(QStringLiteral("../escape.txt"))),
          "a name leaving the folder: refused");
    check(unzipTo(makeZip({{"sub/file.txt", "yes", 0}}), dir.path(), &error)
              && QFileInfo::exists(QDir(dir.path()).filePath(QStringLiteral("sub/file.txt"))),
          "a name inside the folder: written");
#ifdef __linux__
    {
        // The write fits the buffer; only the flush meets the full disk.
        const FullDisk full(1000);
        check(!unzipTo(makeZip({{"big.bin", QByteArray(5000, 'x').constData(), 0}}), dir.path(), &error)
                  && error.contains(u"cannot write"),
              "a full disk while unpacking is an error, not a short file");
    }
#endif
    return bad ? 1 : 0;
}
