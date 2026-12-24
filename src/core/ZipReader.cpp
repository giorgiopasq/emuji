// SPDX-License-Identifier: GPL-3.0-or-later
#include "ZipReader.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QtEndian>

#include <zlib.h>

namespace emuji {

namespace {

template <typename T>
T readLE(const QByteArray &data, qsizetype offset)
{
    return qFromLittleEndian<T>(reinterpret_cast<const uchar *>(data.constData() + offset));
}

} // namespace

bool unzipEach(const QByteArray &zip, const std::function<bool(const QString &, const QByteArray &)> &fn, QString *error)
{
    auto fail = [error](const QString &e) {
        if (error)
            *error = e;
        return false;
    };
    // End of central directory: last 22..65557 bytes.
    const qsizetype minEocd = 22;
    if (zip.size() < minEocd)
        return fail(QStringLiteral("too small"));
    qsizetype eocd = -1;
    for (qsizetype i = zip.size() - minEocd; i >= 0 && i >= zip.size() - 65557; --i) {
        if (readLE<quint32>(zip, i) == 0x06054b50) {
            eocd = i;
            break;
        }
    }
    if (eocd < 0)
        return fail(QStringLiteral("not a zip file"));
    // At most 65535 entries in the format (16 bits; zip64 is refused). Each
    // entry at most 1 GB, all of them together at most 4 GB once unpacked,
    // whatever the compression: checked on the headers before unpacking.
    constexpr quint64 kMaxEntry = quint64(1) << 30;
    constexpr quint64 kMaxTotal = quint64(4) << 30;
    // And at most 20000 files: Dolphin's support files, the most today,
    // are 2727; the format's 65535 is no limit for a folder to fill.
    constexpr quint16 kMaxEntries = 20000;
    const quint16 entries = readLE<quint16>(zip, eocd + 10);
    if (entries > kMaxEntries)
        return fail(QStringLiteral("too many files in the archive"));
    const qsizetype cdStart = readLE<quint32>(zip, eocd + 16);
    {
        // First pass, on the central directory only: the limits hold before
        // anything is unpacked or allocated.
        quint64 total = 0;
        qsizetype at = cdStart;
        for (quint16 n = 0; n < entries; ++n) {
            if (at < 0 || at + 46 > zip.size() || readLE<quint32>(zip, at) != 0x02014b50)
                return fail(QStringLiteral("bad central directory"));
            const quint16 method = readLE<quint16>(zip, at + 10);
            const quint32 compSize = readLE<quint32>(zip, at + 20);
            const quint32 size = readLE<quint32>(zip, at + 24);
            if (size > kMaxEntry || compSize > kMaxEntry || (method == 0 && compSize != size))
                return fail(QStringLiteral("entry too large"));
            total += size;
            if (total > kMaxTotal)
                return fail(QStringLiteral("archive too large once unpacked"));
            at += 46 + readLE<quint16>(zip, at + 28) + readLE<quint16>(zip, at + 30) + readLE<quint16>(zip, at + 32);
        }
    }
    qsizetype cd = cdStart;

    for (quint16 n = 0; n < entries; ++n) {
        if (cd + 46 > zip.size() || readLE<quint32>(zip, cd) != 0x02014b50)
            return fail(QStringLiteral("bad central directory"));
        const quint16 method = readLE<quint16>(zip, cd + 10);
        const quint32 crc = readLE<quint32>(zip, cd + 16);
        const quint32 compSize = readLE<quint32>(zip, cd + 20);
        const quint32 size = readLE<quint32>(zip, cd + 24);
        const quint16 nameLen = readLE<quint16>(zip, cd + 28);
        const quint16 extraLen = readLE<quint16>(zip, cd + 30);
        const quint16 commentLen = readLE<quint16>(zip, cd + 32);
        const quint32 localOffset = readLE<quint32>(zip, cd + 42);
        const QString name = QString::fromUtf8(zip.mid(cd + 46, nameLen));
        cd += 46 + nameLen + extraLen + commentLen;

        if (name.endsWith(u'/'))
            continue; // directory entry
        if (compSize == 0xFFFFFFFFu || size == 0xFFFFFFFFu)
            return fail(QStringLiteral("zip64 archives are not supported"));
        if (qsizetype(localOffset) + 30 > zip.size() || readLE<quint32>(zip, localOffset) != 0x04034b50)
            return fail(QStringLiteral("bad local header"));
        const quint16 localNameLen = readLE<quint16>(zip, localOffset + 26);
        const quint16 localExtraLen = readLE<quint16>(zip, localOffset + 28);
        const qsizetype dataOffset = localOffset + 30 + localNameLen + localExtraLen;
        if (dataOffset + qsizetype(compSize) > zip.size())
            return fail(QStringLiteral("truncated"));

        QByteArray out;
        if (method == 0) {
            out = zip.mid(dataOffset, compSize);
        } else if (method == 8) {
            out.resize(size);
            z_stream zs{};
            if (inflateInit2(&zs, -MAX_WBITS) != Z_OK)
                return fail(QStringLiteral("zlib"));
            zs.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(zip.constData() + dataOffset));
            zs.avail_in = compSize;
            zs.next_out = reinterpret_cast<Bytef *>(out.data());
            zs.avail_out = size;
            const int r = inflate(&zs, Z_FINISH);
            inflateEnd(&zs);
            if (r != Z_STREAM_END || zs.total_out != size)
                return fail(QStringLiteral("inflate failed: %1").arg(name));
        } else {
            return fail(QStringLiteral("unsupported compression %1").arg(method));
        }
        if (crc32(0L, reinterpret_cast<const Bytef *>(out.constData()), uInt(out.size())) != crc)
            return fail(QStringLiteral("checksum mismatch: %1").arg(name));
        if (!fn(name, out))
            return true;
    }
    return true;
}

QByteArray unzipFirst(const QByteArray &zip, QString *name, QString *error)
{
    QByteArray result;
    bool found = false;
    const bool ok = unzipEach(zip, [&](const QString &n, const QByteArray &data) {
        if (name)
            *name = n;
        result = data;
        found = true;
        return false;
    }, error);
    if (ok && !found && error)
        *error = QStringLiteral("empty archive");
    return ok ? result : QByteArray();
}

bool unzipTo(const QByteArray &zip, const QString &dir, QString *error)
{
    const QDir root(dir);
    if (!QDir().mkpath(dir)) {
        if (error)
            *error = QStringLiteral("cannot create %1").arg(dir);
        return false;
    }
    const QString rootPath = QDir::cleanPath(root.absolutePath()) + u'/';
    bool writeOk = true;
    const bool ok = unzipEach(zip, [&](const QString &name, const QByteArray &data) {
        const QString target = QDir::cleanPath(root.absoluteFilePath(name));
        if (QDir::isAbsolutePath(name) || !target.startsWith(rootPath)) {
            if (error)
                *error = QStringLiteral("unsafe path in archive: %1").arg(name);
            return writeOk = false;
        }
        QDir().mkpath(QFileInfo(target).absolutePath());
        QFile f(target);
        // The flush too: on a full disk that is where a short file shows.
        if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.flush()) {
            if (error)
                *error = QStringLiteral("cannot write %1").arg(target);
            return writeOk = false;
        }
        return true;
    }, error);
    return ok && writeOk;
}

} // namespace emuji
