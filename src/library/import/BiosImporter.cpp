// SPDX-License-Identifier: GPL-3.0-or-later
#include "BiosImporter.h"
#include "ImportResult.h"
#include "ImportTransaction.h"

#include "core/SystemCatalog.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <algorithm>

namespace emuji::importer {

Bios biosOf(const QString &path)
{
    const QFileInfo fi(path);
    const qint64 size = fi.size();
    // PS3 and PS Vita system software, as Sony serves it: PS3UPDAT.PUP,
    // PSP2UPDAT.PUP, PSP2UPDAT_PREINST.PUP, PSP2UPDAT_FONT.PUP. A PUP file
    // starts with "SCEUF".
    const QString upper = fi.fileName().toUpper();
    if (upper.endsWith(u".PUP")) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly) || !f.read(8).startsWith("SCEUF"))
            return {};
        // "PS3UPDAT (1).PUP": a browser's name for a second download.
        static const QRegularExpression name(QStringLiteral(R"(^(PS3UPDAT|PSP2UPDAT_PREINST|PSP2UPDAT_FONT|PSP2UPDAT)( ?\(\d+\))?\.PUP$)"));
        const auto m = name.match(upper);
        if (!m.hasMatch())
            return {};
        const QString base = m.captured(1) + QStringLiteral(".PUP");
        return {base == u"PS3UPDAT.PUP" ? QStringLiteral("ps3") : QStringLiteral("psvita"), base, {}};
    }
    if (size != 512 * 1024 && size != 4 * 1024 * 1024)
        return {};
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QByteArray data = f.readAll();
    const SystemDef *ps1 = SystemCatalog::instance().byId(QStringLiteral("psx"));
    // PS1: 512 KB; the PS3's ps1_rom.bin is a 4 MB one, known by its name.
    const bool ps1Name = ps1 && std::any_of(ps1->biosAnyOf.begin(), ps1->biosAnyOf.end(), [&](const QString &n) {
        return n.compare(fi.fileName(), Qt::CaseInsensitive) == 0;
    });
    if ((size == 512 * 1024 || ps1Name) && data.contains("Sony Computer Entertainment")) {
        if (ps1Name)
            return {QStringLiteral("psx"), fi.fileName().toLower(), {}};
        // "System ROM Version 4.1 12/16/97 E": A America, E Europe, J Japan.
        // Every PS1 BIOS has it; a disc image that merely mentions Sony doesn't.
        static const QRegularExpression version(QStringLiteral(R"(System ROM Version [0-9.]+ [0-9/]+ ([AEJ]))"));
        const auto m = version.match(QString::fromLatin1(data));
        if (!m.hasMatch())
            return {};
        const QChar region = m.captured(1).at(0);
        const QString name = region == u'E' ? QStringLiteral("scph5502.bin")
                           : region == u'J' ? QStringLiteral("scph5500.bin") : QStringLiteral("scph5501.bin");
        return {QStringLiteral("psx"), name, {}};
    }
    // PS2: 4 MB, the module table near the start: 16-byte entries, the first
    // "RESET", the next "ROMDIR".
    const qsizetype reset = size == 4 * 1024 * 1024 ? data.left(0x10000).indexOf(QByteArray("RESET\0", 6)) : -1;
    if (reset >= 0 && data.mid(reset + 16, 7) == QByteArray("ROMDIR\0", 7)) {
        Bios b{QStringLiteral("ps2"), fi.fileName(), {}};
        const QString base = fi.absolutePath() + u'/' + fi.completeBaseName();
        for (const char *ext : {".nvm", ".mec", ".rom1", ".rom2", ".erom", ".NVM", ".MEC", ".ROM1", ".ROM2", ".EROM"})
            if (QFileInfo::exists(base + QLatin1String(ext)))
                b.extra << base + QLatin1String(ext);
        return b;
    }
    return {};
}

QVariantMap placeBios(const Bios &b, const QString &path, const QString &gamesDir)
{
    const SystemDef *sys = SystemCatalog::instance().byId(b.systemId);
    if (!sys || sys->biosFolder.isEmpty())
        return result(QFileInfo(path).fileName(), {}, QStringLiteral("unknown"));
    // Bios/ beside Games/, as the Emuji folder is laid out.
    const QString dir = QDir::cleanPath(QDir(gamesDir).absoluteFilePath(QStringLiteral("../Bios/")) + u'/' + sys->biosFolder);
    const QString shown = QStringLiteral("Bios/") + sys->biosFolder;
    const QString target = QDir(dir).filePath(b.name);
    if (!QDir().mkpath(dir))
        return result(b.name, sys->name, QStringLiteral("error"), shown);
    // Its companion files (PS2: .erom, .nvm…) go first, then the BIOS: one
    // that can't be moved stops it before the BIOS is there, so a later try
    // does it all again. They are completed when the BIOS is already there
    // too. One already there is kept as it is, never replaced: the .nvm is
    // where the console keeps its settings, so it differs from a fresh one
    // as soon as it's used.
    bool completed = false;
    for (const QString &e : b.extra) {
        const QString t = QDir(dir).filePath(QFileInfo(e).fileName());
        if (QFileInfo(t).isFile())
            continue;
        if (QFileInfo::exists(t) || !moveFile(e, t)) { // something else by that name: stop
            qCWarning(lcImport) << "Non riesco a spostare" << e << "->" << t;
            return result(b.name, sys->name, QStringLiteral("error"), shown);
        }
        completed = true;
    }
    // Something by the BIOS's name that isn't a file (a folder): an error,
    // not "already there".
    if (QFileInfo::exists(target) && !QFileInfo(target).isFile()) {
        qCWarning(lcImport) << "Al posto del BIOS c'è qualcos'altro:" << target;
        return result(b.name, sys->name, QStringLiteral("error"), shown);
    }
    if (QFileInfo::exists(target)) {
        if (completed)
            qCInfo(lcImport) << "BIOS" << sys->id << "già presente, completati i file che lo accompagnano";
        return result(b.name, sys->name, completed ? QStringLiteral("bios") : QStringLiteral("biosExists"), shown);
    }
    if (!moveFile(path, target))
        return result(b.name, sys->name, QStringLiteral("error"), shown);
    qCInfo(lcImport) << "BIOS" << sys->id << "->" << target;
    return result(b.name, sys->name, QStringLiteral("bios"), shown);
}

} // namespace emuji::importer
