// SPDX-License-Identifier: GPL-3.0-or-later
#include "GameArt.h"

#include "core/DiscImage.h"
#include "core/SystemCatalog.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>

#include <archive.h>
#include <archive_entry.h>

namespace emuji {

// PS3 and PS Vita games carry their own art, which the thumbnail archive
// mostly lacks: the Vita's start screen (sce_sys/pic0.png, else the
// LiveArea background or the icon), the PS3's title icon (ICON0.PNG beside
// PARAM.SFO). Read from the game's folder, from inside a .vpk, or, for a
// .pkg (encrypted), from where the emulator installed it.
namespace {

bool isPng(const QByteArray &data)
{
    return data.startsWith("\x89PNG") && data.size() < (16 << 20);
}

// `rel` below `dir`, whatever the case of each part.
QString findBelow(const QDir &dir, const QString &rel)
{
    QDir d = dir;
    const QStringList parts = rel.split(u'/');
    for (int i = 0; i < parts.size(); ++i) {
        QString match;
        for (const QFileInfo &e : d.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot))
            if (e.fileName().compare(parts.at(i), Qt::CaseInsensitive) == 0)
                match = e.absoluteFilePath();
        if (match.isEmpty())
            return {};
        if (i + 1 == parts.size())
            return match;
        d = QDir(match);
    }
    return {};
}

QByteArray readPng(const QString &path)
{
    QFile f(path);
    if (path.isEmpty() || f.size() > (16 << 20) || !f.open(QIODevice::ReadOnly))
        return {};
    const QByteArray data = f.readAll();
    return isPng(data) ? data : QByteArray();
}

// A .vpk is a zip of the game's folder.
QByteArray fromVpk(const QString &path, const QStringList &names)
{
    struct archive *a = archive_read_new();
    archive_read_support_format_zip(a);
    archive_read_support_filter_all(a);
    QHash<QString, QByteArray> found;
    if (archive_read_open_filename(a, QFile::encodeName(path).constData(), 1 << 16) == ARCHIVE_OK) {
        struct archive_entry *e = nullptr;
        while (archive_read_next_header(a, &e) == ARCHIVE_OK) {
            const QString name = QString::fromUtf8(archive_entry_pathname(e)).toLower();
            for (const QString &n : names) {
                if (name != n.toLower() || archive_entry_size(e) > (16 << 20))
                    continue;
                QByteArray data(archive_entry_size(e), Qt::Uninitialized);
                if (archive_read_data(a, data.data(), size_t(data.size())) == data.size() && isPng(data))
                    found.insert(n, data);
            }
        }
    }
    archive_read_free(a);
    for (const QString &n : names)
        if (found.contains(n))
            return found.value(n);
    return {};
}

// The title id of a PKG: its content id ("EP0700-PCSB00563_00-...") at 0x30.
QString pkgTitleId(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QByteArray h = f.read(0x30 + 0x24);
    if (h.size() < 0x30 + 0x24 || !h.startsWith("\x7FPKG"))
        return {};
    const QString content = QString::fromLatin1(h.mid(0x30, 0x24));
    static const QRegularExpression re(QStringLiteral(R"(^[A-Z0-9]{6}-([A-Z]{4}[0-9]{5})_)"));
    const auto m = re.match(content);
    return m.hasMatch() ? m.captured(1) : QString();
}

} // namespace

const QStringList &artNames(const QString &systemId)
{
    static const QStringList vita{QStringLiteral("sce_sys/pic0.png"), QStringLiteral("sce_sys/livearea/contents/bg0.png"),
                                  QStringLiteral("sce_sys/icon0.png")};
    static const QStringList ps3{QStringLiteral("PS3_GAME/ICON0.PNG"), QStringLiteral("ICON0.PNG"), QStringLiteral("PS3_GAME/PIC1.PNG")};
    static const QStringList none;
    return systemId == u"psvita" ? vita : systemId == u"ps3" ? ps3 : none;
}

QByteArray ownArt(const QString &systemId, const QString &gamePath)
{
    const QStringList &names = artNames(systemId);
    if (names.isEmpty())
        return {};
    const QFileInfo fi(gamePath);
    const QString ext = fi.suffix().toLower();
    if (ext == u"vpk")
        return fromVpk(gamePath, names);
    // Installed by the emulator into the console's storage, a folder
    // named after the title id (Vita: ux0/app/<id>, PS3: dev_hdd0/game/<id>):
    // plain files there, even when the game's own folder keeps them
    // encrypted (a Vita dump with sce_pfs).
    auto installed = [&](const QString &id) -> QByteArray {
        if (id.isEmpty() || !QDir(Paths::saveDir(systemId)).exists())
            return {};
        QDirIterator it(Paths::saveDir(systemId), {id}, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QDir dir(it.next());
            for (const QString &n : names)
                if (const QByteArray d = readPng(findBelow(dir, n)); !d.isEmpty())
                    return d;
            // PS3: the icon sits in the game's own folder.
            if (const QByteArray d = readPng(findBelow(dir, QStringLiteral("ICON0.PNG"))); !d.isEmpty())
                return d;
        }
        return {};
    };
    if (ext == u"pkg")
        return installed(pkgTitleId(gamePath));
    // A folder game: from its file upwards, a few folders.
    QDir dir = fi.isDir() ? QDir(gamePath) : fi.absoluteDir();
    for (int up = 0; up < 3; ++up) {
        for (const QString &n : names)
            if (const QByteArray d = readPng(findBelow(dir, n)); !d.isEmpty())
                return d;
        if (!dir.cdUp())
            break;
    }
    // Its images unreadable (encrypted): the emulator's installed copy.
    const QString sfo = systemId == u"psvita" ? disc::vitaSfo(gamePath) : disc::ps3Sfo(gamePath);
    return sfo.isEmpty() ? QByteArray() : installed(disc::sfoText(sfo, "TITLE_ID"));
}

} // namespace emuji
