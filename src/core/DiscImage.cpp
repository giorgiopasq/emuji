// SPDX-License-Identifier: GPL-3.0-or-later
#include "DiscImage.h"

#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QVector>
#include <QtEndian>

#include <zlib.h>

namespace emuji::disc {

namespace {

constexpr qint64 kSector = 2048;
constexpr qint64 kRawSector = 2352;

quint32 le32(const QByteArray &b, qsizetype at)
{
    if (at < 0 || at + 4 > b.size())
        return 0;
    return qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(b.constData() + at));
}

quint16 le16(const QByteArray &b, qsizetype at)
{
    if (at < 0 || at + 2 > b.size())
        return 0;
    return qFromLittleEndian<quint16>(reinterpret_cast<const uchar *>(b.constData() + at));
}

// Random access to the user data of a plain or CISO-compressed image.
class Image {
public:
    bool open(const QString &path)
    {
        m_file.setFileName(path);
        if (!m_file.open(QIODevice::ReadOnly))
            return false;
        const QByteArray head = m_file.read(24);
        if (head.size() == 24 && head.startsWith("CISO")) {
            m_cso = true;
            const quint32 headerSize = le32(head, 4);
            m_total = qint64(qFromLittleEndian<quint64>(reinterpret_cast<const uchar *>(head.constData() + 8)));
            m_blockSize = le32(head, 16);
            m_version = uchar(head.at(20));
            m_align = uchar(head.at(21));
            if (m_blockSize == 0 || m_blockSize > 1 << 20 || m_total <= 0)
                return false;
            const qint64 blocks = (m_total + m_blockSize - 1) / m_blockSize;
            if (blocks > 8 * 1024 * 1024)
                return false;
            m_file.seek(headerSize >= 24 ? headerSize : 24);
            const QByteArray idx = m_file.read((blocks + 1) * 4);
            if (idx.size() != (blocks + 1) * 4)
                return false;
            m_index.resize(blocks + 1);
            for (qint64 i = 0; i <= blocks; ++i)
                m_index[i] = le32(idx, i * 4);
        } else if (head.left(12) == QByteArray("\0\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\0", 12)) {
            // Raw CD sectors (.bin): 2352 bytes, user data after a 16-byte
            // header (mode 1) or 24 (mode 2, PlayStation).
            m_raw = true;
            m_rawHeader = head.size() > 15 && head.at(15) == 2 ? 24 : 16;
            m_total = m_file.size() / kRawSector * kSector;
        } else {
            m_total = m_file.size();
        }
        return true;
    }

    QByteArray read(qint64 offset, qint64 length)
    {
        if (offset < 0 || length <= 0 || offset >= m_total)
            return {};
        length = qMin(length, m_total - offset);
        if (m_raw) {
            QByteArray out;
            while (length > 0) {
                const qint64 sector = offset / kSector, inSector = offset % kSector;
                const qint64 n = qMin(length, kSector - inSector);
                if (!m_file.seek(sector * kRawSector + m_rawHeader + inSector))
                    break;
                const QByteArray part = m_file.read(n);
                out += part;
                if (part.size() != n)
                    break;
                offset += n;
                length -= n;
            }
            return out;
        }
        if (!m_cso) {
            m_file.seek(offset);
            return m_file.read(length);
        }
        QByteArray out;
        while (length > 0) {
            const qint64 block = offset / m_blockSize;
            const QByteArray data = readBlock(block);
            if (data.isEmpty())
                return out;
            const qint64 inBlock = offset % m_blockSize;
            const qint64 n = qMin<qint64>(length, data.size() - inBlock);
            if (n <= 0)
                return out;
            out.append(data.constData() + inBlock, n);
            offset += n;
            length -= n;
        }
        return out;
    }

private:
    QByteArray readBlock(qint64 block)
    {
        if (block + 1 >= m_index.size())
            return {};
        const quint32 raw = m_index[block], next = m_index[block + 1];
        const bool plainFlag = raw & 0x80000000u;
        const qint64 pos = qint64(raw & 0x7FFFFFFFu) << m_align;
        const qint64 end = qint64(next & 0x7FFFFFFFu) << m_align;
        if (end <= pos || !m_file.seek(pos))
            return {};
        const QByteArray stored = m_file.read(end - pos);
        // v1: flag = stored as is. v2: flag = LZ4 (unsupported here), and a
        // block as big as the block size is stored as is.
        if ((m_version < 2 && plainFlag) || (m_version >= 2 && !plainFlag && stored.size() >= qsizetype(m_blockSize)))
            return stored.left(m_blockSize);
        if (m_version >= 2 && plainFlag)
            return {};
        QByteArray out(m_blockSize, Qt::Uninitialized);
        z_stream zs{};
        if (inflateInit2(&zs, -MAX_WBITS) != Z_OK)
            return {};
        zs.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(stored.constData()));
        zs.avail_in = uInt(stored.size());
        zs.next_out = reinterpret_cast<Bytef *>(out.data());
        zs.avail_out = uInt(out.size());
        const int r = inflate(&zs, Z_FINISH);
        inflateEnd(&zs);
        if (r != Z_STREAM_END && r != Z_OK && r != Z_BUF_ERROR)
            return {};
        out.truncate(qsizetype(zs.total_out));
        return out;
    }

    QFile m_file;
    bool m_cso = false;
    bool m_raw = false;
    qint64 m_rawHeader = 0;
    qint64 m_total = 0;
    quint32 m_blockSize = 0;
    int m_version = 0;
    int m_align = 0;
    QVector<quint32> m_index;
};

struct Entry {
    quint32 lba = 0;
    quint32 size = 0;
    bool found = false;
};

// Looks up a name in the root directory of an ISO 9660 volume.
Entry findInRoot(Image &img, const QByteArray &wanted, bool *isIso = nullptr)
{
    const QByteArray pvd = img.read(16 * kSector, kSector);
    const bool iso = pvd.size() == kSector && pvd.at(0) == 1 && pvd.mid(1, 5) == "CD001";
    if (isIso)
        *isIso = iso;
    if (!iso)
        return {};
    const quint32 rootLba = le32(pvd, 156 + 2);
    const quint32 rootSize = qMin<quint32>(le32(pvd, 156 + 10), 64 * 1024);
    const QByteArray dir = img.read(qint64(rootLba) * kSector, rootSize);
    for (qsizetype off = 0; off < dir.size();) {
        const int len = uchar(dir.at(off));
        if (len == 0) { // records never cross a sector: jump to the next one
            off = (off / kSector + 1) * kSector;
            continue;
        }
        if (off + 33 > dir.size())
            break;
        QByteArray name = dir.mid(off + 33, uchar(dir.at(off + 32))).toUpper();
        if (const int semi = name.indexOf(';'); semi >= 0)
            name.truncate(semi);
        if (name == wanted)
            return {le32(dir, off + 2), le32(dir, off + 10), true};
        off += len;
    }
    return {};
}

// PARAM.SFO value for a key, from the eboot of a .pbp.
QByteArray pbpParam(const QString &path, const QByteArray &key)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QByteArray head = f.read(40);
    if (head.size() < 40 || head.left(4) != QByteArray("\0PBP", 4))
        return {};
    const quint32 sfoAt = le32(head, 8), sfoEnd = le32(head, 12);
    if (sfoEnd <= sfoAt || sfoEnd - sfoAt > 64 * 1024 || !f.seek(sfoAt))
        return {};
    const QByteArray sfo = f.read(sfoEnd - sfoAt);
    if (sfo.left(4) != QByteArray("\0PSF", 4))
        return {};
    const quint32 keys = le32(sfo, 8), data = le32(sfo, 12), count = le32(sfo, 16);
    for (quint32 i = 0; i < count && i < 256; ++i) {
        const qsizetype e = 20 + qsizetype(i) * 16;
        const qsizetype keyAt = keys + le16(sfo, e);
        if (keyAt >= sfo.size())
            break;
        if (QByteArray(sfo.constData() + keyAt) != key)
            continue;
        const quint32 len = le32(sfo, e + 4);
        QByteArray value = sfo.mid(data + le32(sfo, e + 12), qMin<quint32>(len, 256));
        if (const int nul = value.indexOf('\0'); nul >= 0)
            value.truncate(nul);
        return value;
    }
    return {}; // key absent
}

// "ULES00151" -> "ULES-00151"
QString withDash(QByteArray code)
{
    code = code.trimmed().toUpper();
    if (code.size() == 9 && code.at(4) != '-')
        code.insert(4, '-');
    if (code.size() != 10)
        return {};
    for (int i = 0; i < 10; ++i)
        if (i != 4 && !QChar::fromLatin1(code.at(i)).isLetterOrNumber())
            return {};
    return QString::fromLatin1(code);
}

} // namespace

QString detectSystem(const QString &path)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    if (ext == u"pbp") {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly) || f.read(4) != QByteArray("\0PBP", 4))
            return {};
        return pbpParam(path, "CATEGORY") == "ME" ? QStringLiteral("psx") : QStringLiteral("psp");
    }

    Image img;
    if (!img.open(path))
        return {};
    bool iso = false;
    if (findInRoot(img, "PSP_GAME", &iso).found)
        return QStringLiteral("psp");
    if (!iso)
        return {};
    if (findInRoot(img, "UMD_DATA.BIN").found)
        return QStringLiteral("psp");
    if (const Entry cnf = findInRoot(img, "SYSTEM.CNF"); cnf.found) {
        const QByteArray text = img.read(qint64(cnf.lba) * kSector, qMin<quint32>(cnf.size, 4096)).toUpper();
        if (text.contains("BOOT2"))
            return QStringLiteral("ps2");
        if (text.contains("BOOT"))
            return QStringLiteral("psx");
    }
    return {};
}

QString pspSerial(const QString &path)
{
    if (QFileInfo(path).suffix().compare(u"pbp", Qt::CaseInsensitive) == 0)
        return withDash(pbpParam(path, "DISC_ID"));

    Image img;
    if (!img.open(path))
        return {};
    // UMD_DATA.BIN starts with "ULES-00151|..."
    if (const Entry umd = findInRoot(img, "UMD_DATA.BIN"); umd.found) {
        const QByteArray text = img.read(qint64(umd.lba) * kSector, 64);
        return withDash(text.left(text.indexOf('|') > 0 ? text.indexOf('|') : 10));
    }
    return {};
}

namespace {

// The data track of a .cue / .ccd / .m3u, or the file itself.
QString dataTrack(const QString &path, int depth = 0)
{
    const QFileInfo fi(path);
    const QString ext = fi.suffix().toLower();
    if (ext == u"ccd")
        return fi.dir().filePath(fi.completeBaseName() + QStringLiteral(".img"));
    if (ext != u"cue" && ext != u"m3u")
        return path;
    QFile f(path);
    if (fi.size() > 64 * 1024 || !f.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    static const QRegularExpression fileRe(QStringLiteral(R"re(^\s*FILE\s+"?([^"]+?)"?\s+\S+\s*$)re"),
                                           QRegularExpression::CaseInsensitiveOption);
    while (!f.atEnd()) {
        const QString line = QString::fromUtf8(f.readLine()).trimmed();
        if (ext == u"m3u") {
            if (line.isEmpty() || line.startsWith(u'#') || depth > 0)
                continue;
            return dataTrack(fi.dir().filePath(line), depth + 1);
        }
        if (const auto m = fileRe.match(line); m.hasMatch())
            return fi.dir().filePath(m.captured(1));
    }
    return {};
}

} // namespace

QString ps1Serial(const QString &path)
{
    if (QFileInfo(path).suffix().compare(u"pbp", Qt::CaseInsensitive) == 0)
        return withDash(pbpParam(path, "DISC_ID"));

    const QString track = dataTrack(path);
    Image img;
    if (track.isEmpty() || !img.open(track))
        return {};
    const Entry cnf = findInRoot(img, "SYSTEM.CNF");
    if (!cnf.found)
        return {};
    // BOOT = cdrom:\SLES_040.34;1
    const QByteArray text = img.read(qint64(cnf.lba) * kSector, qMin<quint32>(cnf.size, 4096)).toUpper();
    static const QRegularExpression bootRe(QStringLiteral(R"(BOOT\s*=\s*CDROM:\\?([^;\s]+))"));
    const auto m = bootRe.match(QString::fromLatin1(text));
    if (!m.hasMatch())
        return {};
    QString exe = m.captured(1).section(u'\\', -1);
    exe.remove(u'.');
    exe.replace(u'_', u'-');
    return withDash(exe.toLatin1());
}

} // namespace emuji::disc
