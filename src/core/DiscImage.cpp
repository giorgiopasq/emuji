// SPDX-License-Identifier: GPL-3.0-or-later
#include "DiscImage.h"

#include <QFile>
#include <algorithm>
#include <cstring>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QVector>
#include <QtEndian>

#include <zlib.h>

#include <libchdr/chd.h>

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

quint32 be32(const QByteArray &b, qsizetype at)
{
    if (at < 0 || at + 4 > b.size())
        return 0;
    return qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(b.constData() + at));
}

// Codes printed on discs are plain ASCII; they become file names and addresses.
bool isCodeChar(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

// The biggest image there is any point in reading: a Blu-ray is 50 GB.
constexpr quint64 kMaxImage = quint64(128) << 30;

// libchdr believes the sizes a .chd declares, and allocates them: a damaged
// or crafted header of a few bytes could ask for gigabytes. Checked first.
bool saneChd(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QByteArray h = f.read(124);
    if (h.size() < 80 || !h.startsWith("MComprHD"))
        return false;
    auto be64 = [&h](qsizetype at) { return quint64(be32(h, at)) << 32 | be32(h, at + 4); };
    constexpr quint64 maxHunks = 8 * 1024 * 1024; // a dual-layer DVD in 2 KB hunks is half of it
    constexpr quint32 maxHunkBytes = 16u << 20;   // real ones: a few KB to 1 MB
    const quint32 version = be32(h, 12);
    if (version == 3 || version == 4) {
        const quint32 hunkBytes = be32(h, version == 3 ? 76 : 44);
        return hunkBytes > 0 && hunkBytes <= maxHunkBytes && be32(h, 24) <= maxHunks && be64(28) <= kMaxImage;
    }
    if (version != 5 || h.size() < 124)
        return false;
    const quint64 logical = be64(32), mapAt = be64(40);
    const quint32 hunkBytes = be32(h, 56);
    if (hunkBytes == 0 || hunkBytes > maxHunkBytes || logical > kMaxImage || logical / hunkBytes >= maxHunks)
        return false;
    if (be32(h, 16) == 0) // not compressed: the map has no length of its own
        return true;
    if (mapAt > quint64(f.size()) || !f.seek(qint64(mapAt)))
        return false;
    const QByteArray map = f.read(16);
    return map.size() == 16 && be32(map, 0) <= quint64(f.size()) - mapAt;
}

// Random access to the user data of a plain, raw-sector (.bin),
// CISO-compressed or CHD image.
class Image {
public:
    ~Image()
    {
        if (m_chd)
            chd_close(m_chd);
    }

    bool open(const QString &path)
    {
        // A cue sheet or a playlist can name anything: a pipe or a device
        // would block here forever.
        if (!QFileInfo(path).isFile())
            return false;
        if (QFileInfo(path).suffix().compare(u"chd", Qt::CaseInsensitive) == 0)
            return openChd(path);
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
            // Real files use align 0-2; a bigger one would shift offsets past
            // 64 bits (undefined behaviour) on a damaged or crafted file.
            if (m_blockSize == 0 || m_blockSize > 1 << 20 || m_total <= 0 || m_total > qint64(kMaxImage) || m_align > 20)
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
        if (m_chd)
            return readChd(offset, length);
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
    // CHD (MAME's compressed disc format, made by chdman). A CD is stored as
    // 2448-byte frames (2352 + 96 subcode) whatever the track type; where the
    // 2048 bytes of user data sit in a frame depends on the type of the
    // first track. A DVD (PS2, PSP) is stored as plain 2048-byte sectors.
    bool openChd(const QString &path)
    {
        if (!saneChd(path))
            return false;
        if (chd_open(QFile::encodeName(path).constData(), CHD_OPEN_READ, nullptr, &m_chd) != CHDERR_NONE) {
            m_chd = nullptr;
            return false;
        }
        const chd_header *h = chd_get_header(m_chd);
        // Real hunks are a few KB to 1 MB; a crafted header asking for more
        // is no disc we read.
        if (!h || h->hunkbytes == 0 || h->hunkbytes > (16u << 20) || h->unitbytes == 0
            || h->hunkbytes % h->unitbytes != 0)
            return false;
        m_hunkBytes = h->hunkbytes;
        m_unitBytes = h->unitbytes;
        char meta[256] = {};
        constexpr quint32 dvdTag = CHD_MAKE_TAG('D', 'V', 'D', ' ');
        if (chd_get_metadata(m_chd, dvdTag, 0, meta, sizeof(meta), nullptr, nullptr, nullptr) == CHDERR_NONE
            || m_unitBytes == kSector) {
            m_chdDataOffset = 0;
        } else {
            QByteArray track;
            for (const quint32 tag : {quint32(CDROM_TRACK_METADATA2_TAG), quint32(CDROM_TRACK_METADATA_TAG)}) {
                std::memset(meta, 0, sizeof(meta));
                if (chd_get_metadata(m_chd, tag, 0, meta, sizeof(meta) - 1, nullptr, nullptr, nullptr) == CHDERR_NONE) {
                    track = QByteArray(meta);
                    break;
                }
            }
            // "TRACK:1 TYPE:MODE2_RAW SUBTYPE:NONE FRAMES:..."
            const QByteArray type = track.mid(track.indexOf("TYPE:") + 5).split(' ').value(0);
            if (track.isEmpty() || type == "AUDIO")
                return false;
            if (type == "MODE1_RAW")
                m_chdDataOffset = 16;
            else if (type == "MODE2_RAW")
                m_chdDataOffset = 24;
            else if (type == "MODE2" || type == "MODE2_FORM_MIX")
                m_chdDataOffset = 8; // 2336 bytes: subheader, then data
            else
                m_chdDataOffset = 0; // MODE1, MODE2_FORM1: 2048 bytes stored as is
        }
        m_total = qint64(h->logicalbytes / m_unitBytes) * kSector;
        m_hunk.resize(m_hunkBytes);
        return m_total > 0;
    }

    QByteArray readChd(qint64 offset, qint64 length)
    {
        QByteArray out;
        while (length > 0) {
            const qint64 sector = offset / kSector, inSector = offset % kSector;
            const qint64 byte = sector * m_unitBytes + m_chdDataOffset + inSector;
            const qint64 hunk = byte / m_hunkBytes, inHunk = byte % m_hunkBytes;
            if (hunk != m_hunkNumber) {
                if (chd_read(m_chd, quint32(hunk), m_hunk.data()) != CHDERR_NONE)
                    return out;
                m_hunkNumber = hunk;
            }
            const qint64 n = std::min({length, kSector - inSector, qint64(m_hunkBytes) - inHunk});
            out.append(m_hunk.constData() + inHunk, n);
            offset += n;
            length -= n;
        }
        return out;
    }

    QByteArray readBlock(qint64 block)
    {
        if (block + 1 >= m_index.size())
            return {};
        const quint32 raw = m_index[block], next = m_index[block + 1];
        const bool plainFlag = raw & 0x80000000u;
        const qint64 pos = qint64(raw & 0x7FFFFFFFu) << m_align;
        const qint64 end = qint64(next & 0x7FFFFFFFu) << m_align;
        // A stored block is at most the block size (plus alignment): a larger
        // span is a crafted index, not data to allocate.
        if (end <= pos || end - pos > qint64(m_blockSize) * 2 + (qint64(1) << m_align) || !m_file.seek(pos))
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
    chd_file *m_chd = nullptr;
    quint32 m_hunkBytes = 0;
    quint32 m_unitBytes = 0;
    qint64 m_chdDataOffset = 0;
    qint64 m_hunkNumber = -1;
    QByteArray m_hunk;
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

QByteArray sfoValue(const QByteArray &sfo, const QByteArray &key);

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
    return sfoValue(f.read(sfoEnd - sfoAt), key);
}

// A value of a PARAM.SFO (PSP, PS3, PS Vita), from its bytes.
QByteArray sfoValue(const QByteArray &sfo, const QByteArray &key)
{
    if (sfo.left(4) != QByteArray("\0PSF", 4))
        return {};
    const quint32 keys = le32(sfo, 8), data = le32(sfo, 12), count = le32(sfo, 16);
    for (quint32 i = 0; i < count && i < 256; ++i) {
        const qsizetype e = 20 + qsizetype(i) * 16;
        const qsizetype keyAt = keys + le16(sfo, e);
        if (keyAt >= sfo.size())
            break;
        // The key name, NUL-terminated, inside the table.
        if (sfo.mid(keyAt, key.size() + 1) != key + '\0')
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
        if (i != 4 && !isCodeChar(code.at(i)))
            return {};
    return QString::fromLatin1(code);
}

} // namespace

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
            return dataTrack(fi.dir().filePath(line.section(u'|', 0, 0)), depth + 1);
        }
        if (const auto m = fileRe.match(line); m.hasMatch())
            return fi.dir().filePath(m.captured(1));
    }
    return {};
}

} // namespace

namespace {

// The GameCube / Wii disc header: "gc", "wii" or empty; *id gets the
// 6-character disc ID when it is readable.
QString nintendoHeader(const QByteArray &h, QString *id)
{
    if (h.size() < 0x20)
        return {};
    const QString sys = be32(h, 0x18) == 0x5D1C9EA3u ? QStringLiteral("wii")
                      : be32(h, 0x1C) == 0xC2339F3Du ? QStringLiteral("gc") : QString();
    if (!sys.isEmpty() && id) {
        const QByteArray code = h.left(6);
        bool ok = true;
        for (char c : code)
            ok = ok && isCodeChar(c);
        *id = ok ? QString::fromLatin1(code).toUpper() : QString();
    }
    return sys;
}

// GameCube / Wii discs (Dolphin's formats). Returns "gc", "wii" or empty;
// *id gets the 6-character disc ID ("GALE01") when the format keeps it
// readable. The disc header: ID at 0, Wii magic 5D1C9EA3 at 0x18, GameCube
// magic C2339F3D at 0x1C.
QString nintendoDisc(const QString &path, QString *id)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    auto fromHeader = [id](const QByteArray &h) { return nintendoHeader(h, id); };
    const QByteArray head = f.read(0x100);
    if (head.startsWith("RVZ\x01") || head.startsWith("WIA\x01")) {
        // Header 2 follows the 0x48-byte header 1: disc type (1 GameCube,
        // 2 Wii), then a copy of the disc header at 0x58.
        const quint32 type = be32(head, 0x48);
        if (type != 1 && type != 2)
            return {};
        fromHeader(head.mid(0x58, 0x80)); // only for *id: the type says gc or wii
        return type == 2 ? QStringLiteral("wii") : QStringLiteral("gc");
    }
    if (le32(head, 0) == 0xB10BC001u) { // GCZ: sub type 0 GameCube, 1 Wii; data compressed
        if (id)
            id->clear();
        return le32(head, 4) == 1 ? QStringLiteral("wii") : QStringLiteral("gc");
    }
    if (head.startsWith("WBFS")) { // Wii only; the disc header is at 0x200
        f.seek(0x200);
        const QString sys = fromHeader(f.read(0x80));
        return sys.isEmpty() ? QStringLiteral("wii") : sys;
    }
    if (ext == u"ciso" && head.startsWith("CISO")) { // Dolphin's CISO: data from 0x8000
        f.seek(0x8000);
        return fromHeader(f.read(0x80));
    }
    return fromHeader(head);
}

} // namespace

QString nintendoDiscId(const QString &path)
{
    QString id;
    nintendoDisc(path, &id);
    return id;
}

QString detectSystem(const QString &path)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    if (ext == u"iso" || ext == u"gcm" || ext == u"rvz" || ext == u"wia" || ext == u"gcz" || ext == u"ciso"
        || ext == u"wbfs") {
        if (const QString n = nintendoDisc(path, nullptr); !n.isEmpty())
            return n;
        if (ext != u"iso")
            return {};
    }
    if (ext == u"pbp") {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly) || f.read(4) != QByteArray("\0PBP", 4))
            return {};
        return pbpParam(path, "CATEGORY") == "ME" ? QStringLiteral("psx") : QStringLiteral("psp");
    }

    const QString track = dataTrack(path);
    Image img;
    if (track.isEmpty() || !img.open(track))
        return {};
    // A GameCube or Wii disc packed as .chd: no Nintendo emulator here reads
    // that format, but it must not be taken for a PlayStation disc either.
    if (const QString n = nintendoHeader(img.read(0, 0x80), nullptr); !n.isEmpty())
        return n;
    bool iso = false;
    if (findInRoot(img, "PSP_GAME", &iso).found)
        return QStringLiteral("psp");
    if (iso && (findInRoot(img, "PS3_DISC.SFB").found || findInRoot(img, "PS3_GAME").found))
        return QStringLiteral("ps3");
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

QString gameCode(const QString &path)
{
    // GameCube / Wii: the 4-character game code, first part of the disc ID.
    {
        QString id;
        if (!nintendoDisc(path, &id).isEmpty())
            return id.left(4);
    }
    if (QFileInfo(path).suffix().compare(u"pbp", Qt::CaseInsensitive) == 0)
        return withDash(pbpParam(path, "DISC_ID"));

    const QString track = dataTrack(path);
    Image img;
    if (track.isEmpty() || !img.open(track))
        return {};
    const Entry cnf = findInRoot(img, "SYSTEM.CNF");
    if (!cnf.found)
        return {};
    // PS1: BOOT = cdrom:\SLES_040.34;1    PS2: BOOT2 = cdrom0:\SLES_523.07;1
    const QByteArray text = img.read(qint64(cnf.lba) * kSector, qMin<quint32>(cnf.size, 4096)).toUpper();
    static const QRegularExpression bootRe(QStringLiteral(R"(BOOT2?\s*=\s*CDROM0?:\\?([^;\s]+))"));
    const auto m = bootRe.match(QString::fromLatin1(text));
    if (!m.hasMatch())
        return {};
    QString exe = m.captured(1).section(u'\\', -1);
    exe.remove(u'.');
    exe.replace(u'_', u'-');
    return withDash(exe.toLatin1());
}

QString ps1Serial(const QString &path)
{
    return gameCode(path);
}

QString sfoText(const QString &sfoPath, const char *key)
{
    QFile f(sfoPath);
    if (f.size() > 64 * 1024 || !f.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(sfoValue(f.readAll(), key)).simplified();
}

QString ps3Sfo(const QString &path)
{
    const QFileInfo fi(path);
    if (fi.fileName().compare(u"PARAM.SFO", Qt::CaseInsensitive) == 0)
        return path;
    if (fi.fileName().compare(u"PS3_DISC.SFB", Qt::CaseInsensitive) == 0) {
        // PS3_GAME/PARAM.SFO beside it, whatever the case of the names.
        for (const QFileInfo &d : fi.dir().entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
            if (d.fileName().compare(u"PS3_GAME", Qt::CaseInsensitive) == 0)
                for (const QFileInfo &e : QDir(d.absoluteFilePath()).entryInfoList(QDir::Files))
                    if (e.fileName().compare(u"PARAM.SFO", Qt::CaseInsensitive) == 0)
                        return e.absoluteFilePath();
    }
    return {};
}

QString vitaSfo(const QString &path)
{
    const QFileInfo fi(path);
    if (fi.fileName().compare(u"eboot.bin", Qt::CaseInsensitive) != 0)
        return {};
    for (const QFileInfo &d : fi.dir().entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
        if (d.fileName().compare(u"sce_sys", Qt::CaseInsensitive) == 0)
            for (const QFileInfo &e : QDir(d.absoluteFilePath()).entryInfoList(QDir::Files))
                if (e.fileName().compare(u"param.sfo", Qt::CaseInsensitive) == 0)
                    return e.absoluteFilePath();
    return {};
}

QString ps3Serial(const QString &path)
{
    if (const QString sfo = ps3Sfo(path); !sfo.isEmpty())
        return withDash(sfoText(sfo, "TITLE_ID").toLatin1());
    if (QFileInfo(path).suffix().compare(u"iso", Qt::CaseInsensitive) != 0)
        return {};
    // A disc image: PS3_DISC.SFB in its root holds the title ID at 0x220.
    Image img;
    if (!img.open(path))
        return {};
    const Entry sfb = findInRoot(img, "PS3_DISC.SFB");
    if (!sfb.found || sfb.size < 0x230)
        return {};
    const QByteArray data = img.read(qint64(sfb.lba) * kSector, 0x230);
    if (data.size() < 0x230 || !data.startsWith(".SFB"))
        return {};
    return withDash(data.mid(0x220, 10));
}

QString vitaSerial(const QString &path)
{
    const QString sfo = vitaSfo(path);
    return sfo.isEmpty() ? QString() : withDash(sfoText(sfo, "TITLE_ID").toLatin1());
}

QString pbpTitle(const QString &path)
{
    return QString::fromUtf8(pbpParam(path, "TITLE")).simplified();
}

QString pkgSystem(const QString &path)
{
    // PKG header: magic 7F 'P' 'K' 'G', revision (2 bytes), type (2 bytes,
    // big-endian): 1 PS3, 2 PSP / PS Vita.
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QByteArray h = f.read(8);
    if (h.size() < 8 || !h.startsWith("\x7FPKG"))
        return {};
    const int type = (uchar(h[6]) << 8) | uchar(h[7]);
    return type == 1 ? QStringLiteral("ps3") : type == 2 ? QStringLiteral("psvita") : QString();
}

CtrHeader ctrHeader(const QString &path)
{
    // A cartridge dump (NCSD) holds partitions; the game is the first, an
    // NCCH. A .cxi is that NCCH alone. Both headers: 0x200 bytes, magic at 0x100.
    CtrHeader h;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return h;
    QByteArray head = f.read(0x200);
    if (head.size() < 0x200)
        return h;
    qint64 ncch = 0;
    if (head.mid(0x100, 4) == "NCSD") {
        const auto *p = reinterpret_cast<const uchar *>(head.constData()) + 0x120;
        const quint32 units = quint32(p[0]) | quint32(p[1]) << 8 | quint32(p[2]) << 16 | quint32(p[3]) << 24;
        ncch = qint64(units) * 0x200;
        if (ncch <= 0 || ncch + 0x200 > f.size() || !f.seek(ncch))
            return h;
        head = f.read(0x200);
        if (head.size() < 0x200)
            return h;
    }
    if (head.mid(0x100, 4) != "NCCH")
        return h;
    h.valid = true;
    // Flags byte 7, bit 2: "NoCrypto". Without it the contents are encrypted.
    h.encrypted = !(uchar(head.at(0x18F)) & 0x04);
    QByteArray code = head.mid(0x150, 16);
    if (const int nul = code.indexOf('\0'); nul >= 0)
        code.truncate(nul);
    for (char ch : code)
        if (!(isCodeChar(ch) || ch == '-'))
            return h;
    h.productCode = QString::fromLatin1(code).toUpper();
    return h;
}

} // namespace emuji::disc
