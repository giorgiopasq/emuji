// SPDX-License-Identifier: GPL-3.0-or-later
#include "StateFile.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QtEndian>

#include <cstring>

#include <zlib.h>

namespace emuji::state {

namespace {

// Zlib behind a small header: PSP states are ~80 MB of mostly empty memory
// and shrink to a few MB. Files written before that (raw) are still read.
const QByteArray kMagic("EMUJIZ1\0", 8);
constexpr qsizetype kHead = 8 + 8; // magic, size of the raw state
// After the compressed state, where zlib (and so older versions) stops
// reading, a tail: the note, its checksum, its size, a mark. That a file must
// have one is said at its start too, in the second byte of the zlib header
// (0x5E for 0x01: a level of compression no one had used here, and that no
// reader looks at): a file cut short is damaged, not one from before.
constexpr char kWithNote = 0x5E;
const QByteArray kNoteMagic("EMUJINT2", 8);
constexpr qsizetype kTail = 4 + 4 + 8;
// 0.37.3 only: no checksum, nothing at the start.
const QByteArray kNoteMagic1("EMUJINT1", 8);
constexpr qsizetype kTail1 = 4 + 8;
constexpr quint32 kMaxNote = 4 * 1024 * 1024;

QByteArray hash(const QByteArray &data)
{
    return QCryptographicHash::hash(data, QCryptographicHash::Sha1).toHex();
}

QByteArray readFile(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

quint32 checksum(const QByteArray &data)
{
    return quint32(crc32(0, reinterpret_cast<const Bytef *>(data.constData()), uInt(data.size())));
}

struct Tail {
    enum { None, Good, Damaged } is = None;
    qint64 size = 0; // of all of it
    QJsonObject note;
};

Tail readTail(QFile &f)
{
    Tail out;
    const qint64 all = f.size();
    if (all < kHead + 2 || !f.seek(0))
        return out;
    const QByteArray head = f.read(kHead + 2);
    if (!head.startsWith(kMagic))
        return out;
    const bool expected = head.at(kHead + 1) == kWithNote;
    if (expected)
        out.is = Tail::Damaged; // until it proves good
    if (all < kHead + 2 + kTail1 || !f.seek(all - kTail1))
        return out;
    const QByteArray end = f.read(kTail1); // the size and the mark
    if (end.size() != kTail1)
        return out;
    const bool first = !expected && end.endsWith(kNoteMagic1);
    if (!first && !(expected && end.endsWith(kNoteMagic)))
        return out;
    out.is = Tail::Damaged;
    const qint64 size = qFromLittleEndian<quint32>(end.constData());
    out.size = size + (first ? kTail1 : kTail);
    if (size > kMaxNote || out.size > all - kHead - 2 || !f.seek(all - out.size))
        return out;
    const QByteArray note = f.read(size);
    const QByteArray sum = first ? QByteArray() : f.read(4);
    if (note.size() != size || (!first && (sum.size() != 4 || qFromLittleEndian<quint32>(sum.constData()) != checksum(note))))
        return out;
    out.note = QJsonDocument::fromJson(note).object();
    if (!out.note.isEmpty())
        out.is = Tail::Good;
    return out;
}

} // namespace

QByteArray pack(const QByteArray &raw, QJsonObject note, const QByteArray &png)
{
    note.insert(QStringLiteral("picture"), png.isEmpty() ? QString() : QString::fromLatin1(hash(png)));
    const QByteArray text = QJsonDocument(note).toJson(QJsonDocument::Compact);
    uLongf bound = compressBound(uLong(raw.size()));
    QByteArray out(kHead + qsizetype(bound), Qt::Uninitialized);
    std::memcpy(out.data(), kMagic.constData(), size_t(kMagic.size()));
    qToLittleEndian<quint64>(quint64(raw.size()), out.data() + kMagic.size());
    if (text.size() > qsizetype(kMaxNote)
        || compress2(reinterpret_cast<Bytef *>(out.data() + kHead), &bound,
                     reinterpret_cast<const Bytef *>(raw.constData()), uLong(raw.size()), 1) != Z_OK)
        return {};
    out.truncate(kHead + qsizetype(bound));
    out[kHead + 1] = kWithNote;
    char numbers[8];
    qToLittleEndian<quint32>(checksum(text), numbers);
    qToLittleEndian<quint32>(quint32(text.size()), numbers + 4);
    return out + text + QByteArray(numbers, 8) + kNoteMagic;
}

QByteArray read(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const Tail tail = readTail(f);
    if (tail.is == Tail::Damaged || !f.seek(0))
        return {};
    const QByteArray file = f.readAll();
    if (!file.startsWith(kMagic) || file.size() < kHead)
        return file;
    // Without a note: perhaps not one of ours after all (a raw state that
    // happens to start with the magic), handed over as it is, the core checks
    // it. With one it is ours, and damaged.
    const QByteArray otherwise = tail.is == Tail::Good ? QByteArray() : file;
    const quint64 size = qFromLittleEndian<quint64>(file.constData() + kMagic.size());
    // The biggest real states (Wii) are around 100 MB; zlib can't expand
    // more than about a thousand times. Anything beyond is not allocated.
    if (size > quint64(512) << 20 || size > quint64(file.size()) * 1100)
        return otherwise;
    QByteArray raw(qsizetype(size), Qt::Uninitialized);
    uLongf len = uLongf(size);
    uLong used = uLong(file.size() - kHead - tail.size);
    const uLong given = used;
    if (uncompress2(reinterpret_cast<Bytef *>(raw.data()), &len, reinterpret_cast<const Bytef *>(file.constData() + kHead), &used) != Z_OK
        || len != size)
        return otherwise;
    // Something after the state that is no note: one of 0.37.3, cut short.
    return used == given ? raw : QByteArray();
}

QJsonObject note(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? readTail(f).note : QJsonObject();
}

bool damaged(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) && readTail(f).is == Tail::Damaged;
}

QString picture(const QString &stateDir, const QString &name)
{
    const QDir dir(stateDir);
    const QString png = dir.filePath(name + QStringLiteral(".png"));
    if (!QFile::exists(png))
        return {};
    const QJsonObject n = note(dir.filePath(name + QStringLiteral(".state")));
    if (!n.isEmpty() && n.value(QStringLiteral("picture")).toString() != QLatin1String(hash(readFile(png))))
        return {};
    return png;
}

} // namespace emuji::state
