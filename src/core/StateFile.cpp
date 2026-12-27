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
// reading: the note, its size, this.
const QByteArray kNoteMagic("EMUJINT1", 8);
constexpr qsizetype kTail = 4 + 8;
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

// Size of the note in a file that ends with `tail`, or -1.
qint64 noteSize(const QByteArray &tail, qint64 fileSize)
{
    if (tail.size() != kTail || !tail.endsWith(kNoteMagic))
        return -1;
    const quint32 size = qFromLittleEndian<quint32>(tail.constData());
    return size <= kMaxNote && kHead + qint64(size) + kTail <= fileSize ? qint64(size) : -1;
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
    char size[4];
    qToLittleEndian<quint32>(quint32(text.size()), size);
    return out + text + QByteArray(size, 4) + kNoteMagic;
}

QByteArray read(const QString &path)
{
    const QByteArray file = readFile(path);
    if (!file.startsWith(kMagic) || file.size() < kHead)
        return file;
    const qint64 note = noteSize(file.right(kTail), file.size());
    const qsizetype packed = file.size() - kHead - (note >= 0 ? qsizetype(note) + kTail : 0);
    // Without a note: perhaps not one of ours after all (a raw state that
    // happens to start with the magic), handed over as it is, the core checks
    // it. With one it is ours, and damaged.
    const QByteArray otherwise = note >= 0 ? QByteArray() : file;
    const quint64 size = qFromLittleEndian<quint64>(file.constData() + kMagic.size());
    // The biggest real states (Wii) are around 100 MB; zlib can't expand
    // more than about a thousand times. Anything beyond is not allocated.
    if (size > quint64(512) << 20 || size > quint64(file.size()) * 1100)
        return otherwise;
    QByteArray raw(qsizetype(size), Qt::Uninitialized);
    uLongf len = uLongf(size);
    if (uncompress(reinterpret_cast<Bytef *>(raw.data()), &len,
                   reinterpret_cast<const Bytef *>(file.constData() + kHead), uLong(packed)) != Z_OK
        || len != size)
        return otherwise;
    return raw;
}

QJsonObject note(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || f.size() < kHead + kTail || f.read(kMagic.size()) != kMagic || !f.seek(f.size() - kTail))
        return {};
    const qint64 size = noteSize(f.read(kTail), f.size());
    if (size < 0 || !f.seek(f.size() - kTail - size))
        return {};
    return QJsonDocument::fromJson(f.read(size)).object();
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
