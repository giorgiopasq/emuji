// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - "Add games": what the window asks for, and the order of the work.
// The work itself is in import/: archives, which games the files make, the
// BIOS, placing them, and doing it whole or not at all.
#include "GameImporter.h"

#include "import/ArchiveExtractor.h"
#include "import/BiosImporter.h"
#include "import/GameDetector.h"
#include "import/GamePlacer.h"
#include "import/ImportResult.h"
#include "import/ImportTransaction.h"

#include "core/Platform.h"
#include "core/Background.h"
#include "core/SystemCatalog.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QStandardPaths>
#include <QTemporaryDir>

namespace emuji {

using namespace importer;

GameImporter::GameImporter(QObject *parent)
    : QObject(parent)
{
}

GameImporter::~GameImporter() = default;

QUrl GameImporter::downloadsFolder() const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    return QUrl::fromLocalFile(QFileInfo::exists(dir) ? dir : QDir::homePath());
}

QStringList GameImporter::nameFilters() const
{
    QStringList exts{QStringLiteral("*.zip"), QStringLiteral("*.7z"), QStringLiteral("*.rar"), QStringLiteral("*.bin"),
                     QStringLiteral("*.img"), QStringLiteral("*.pup"), QStringLiteral("*.sbi")};
    for (const SystemDef &s : SystemCatalog::instance().systems())
        for (const QString &e : s.extensions)
            exts << QStringLiteral("*.") + e;
    exts.removeDuplicates();
    return {tr("Games and archives (%1)").arg(exts.join(u' ')), tr("All files (*)")};
}

QVariantMap GameImporter::addBios(const QUrl &file, const QString &systemId, const QString &gamesDir)
{
    const QString path = file.isLocalFile() ? file.toLocalFile() : file.toString();
    const Bios b = biosOf(path);
    if (b.systemId != systemId)
        return {{QStringLiteral("status"), QStringLiteral("wrong")}, {QStringLiteral("name"), QFileInfo(path).fileName()}};
    return placeBios(b, path, gamesDir);
}

bool GameImporter::biosPresent(const QString &systemId) const
{
    const SystemDef *sys = SystemCatalog::instance().byId(systemId);
    return sys && SystemCatalog::biosProblem(*sys).isEmpty();
}

QStringList GameImporter::biosNameFilters() const
{
    return {tr("BIOS and system software (%1)").arg(QStringLiteral("*.bin *.rom *.pup *.zip *.7z")), tr("All files (*)")};
}

// An archive: unpacked beside the Games folder, its games and BIOS files
// placed; it is deleted only when nothing in it was left behind.
QVariantList GameImporter::importArchive(const QString &input, const QString &gamesDir, const Progress &progress)
{
    const QFileInfo fi(input);
    if (progress)
        progress(tr("Unpacking %1…").arg(fi.fileName()));
    // Beside the Games folder: the same disk (moving is instant) and
    // out of the library's sight.
    QTemporaryDir tmp(QDir(gamesDir).absoluteFilePath(QStringLiteral("../.emuji-import-XXXXXX")));
    QString error;
    QStringList skipped;
    // Marked as Emuji's: only marked ones are cleaned up later.
    if (!tmp.isValid() || !markTemporary(tmp.path())
        || !unpack(input, tmp.path(), &skipped, &error)) {
        qCWarning(lcImport) << "Archive not extracted:" << input << error;
        return {result(fi.fileName(), {}, QStringLiteral("error"), error)};
    }
    int added = 0, failed = 0;
    QVariantList results, unknown;
    // One place says what each outcome means for the archive: added
    // (a game, a BIOS, a .sbi), or left behind (an error, or nothing
    // it belongs to, or a game whose name is taken: it may be another
    // version of it) - which keeps the archive. A BIOS that is there already
    // is neither.
    auto tally = [&](const QVariantMap &r) {
        const QString st = r.value(QStringLiteral("status")).toString();
        added += st == u"added" || st == u"bios";
        failed += st == u"error" || st == u"unknown" || st == u"exists";
        results << r;
    };
    if (!skipped.isEmpty())
        qCWarning(lcImport) << "Not unpacked:" << skipped.first(qMin<qsizetype>(skipped.size(), 20));
    for (const QString &s : std::as_const(skipped)) {
        if (unknown.size() >= 20) // enough to say it
            break;
        if (!isClutter(s))
            unknown << result(s.section(u'/', -1), {}, QStringLiteral("unknown"));
    }
    QStringList inside = filesBelow(tmp.path());
    inside.removeAll(markOf(tmp.path())); // listed on Windows
    for (const QString &f : QStringList(inside)) {
        const Bios b = biosOf(f);
        if (b.systemId.isEmpty())
            continue;
        tally(placeBios(b, f, gamesDir));
        inside.removeAll(f);
        for (const QString &e : b.extra)
            inside.removeAll(e);
    }
    for (const Unit &u : unitsOf(inside, true)) {
        const SystemDef *sys = systemOf(u);
        if (!sys && QFileInfo(u.main).suffix().compare(u"sbi", Qt::CaseInsensitive) == 0) {
            tally(placeSbi(u.main, gamesDir));
            continue;
        }
        if (!sys) {
            if (!isClutter(u.main))
                unknown << result(QFileInfo(u.main.isEmpty() ? u.files.value(0) : u.main).fileName(), {}, QStringLiteral("unknown"));
            continue;
        }
        if (progress)
            progress(tr("Adding %1…").arg(u.title));
        tally(place(u, *sys, gamesDir));
    }
    // Each file not recognised is reported by name, and the archive stays if
    // anything in it was left behind. Else it is deleted, not kept in the
    // trash: a game of the later consoles would take its room twice. Only
    // once what came out of it is on the disk for good.
    results += unknown;
    if (added > 0) {
        const bool gone = failed == 0 && unknown.isEmpty() && platform::writeOut(gamesDir) && QFile::remove(input);
        qCInfo(lcImport) << (gone ? "Archive deleted, all of it was added:" : "Archive left where it was:") << input;
        QVariantMap first = results.first().toMap();
        first.insert(gone ? QStringLiteral("archiveDeleted") : QStringLiteral("archiveKept"), fi.fileName());
        results.first() = first;
    } else if (results.isEmpty()) {
        results << result(fi.fileName(), {}, QStringLiteral("unknown"));
    }
    return results;
}

// A file or a folder as it is on disk, with what belongs to it beside it.
QVariantList GameImporter::importLoose(const QString &input, const QString &gamesDir, const Progress &progress)
{
    const QFileInfo fi(input);
    QVariantList results;
    QStringList files = fi.isDir() ? filesBelow(input) : QStringList{QDir::cleanPath(fi.absoluteFilePath())};
    for (const QString &f : QStringList(files)) {
        const Bios b = biosOf(f);
        if (b.systemId.isEmpty())
            continue;
        results << placeBios(b, f, gamesDir);
        files.removeAll(f);
        for (const QString &e : b.extra)
            files.removeAll(e);
    }
    if (files.isEmpty())
        return results;
    // A .cue picked alone takes its .bin files along; a .bin picked alone
    // finds its cue (or the other tracks) beside it.
    QStringList set = files;
    if (!fi.isDir()) {
        const QString ext = fi.suffix().toLower();
        if (ext == u"bin" || ext == u"img") {
            int track = 0;
            const QString disc = withoutTrack(fi.completeBaseName(), &track);
            for (const QString &f : fi.absoluteDir().entryList(QDir::Files)) {
                const QFileInfo o(fi.absoluteDir().filePath(f));
                int t = 0;
                const QString suf = o.suffix().toLower();
                if ((suf == u"cue" || suf == u"ccd") && cueFiles(o.absoluteFilePath()).contains(fi.absoluteFilePath()))
                    set << o.absoluteFilePath();
                else if (suf == u"bin" && withoutTrack(o.completeBaseName(), &t) == disc)
                    set << o.absoluteFilePath();
            }
            set.removeDuplicates();
        }
    }
    for (const Unit &u : unitsOf(set, false)) {
        const SystemDef *sys = systemOf(u);
        if (!sys && QFileInfo(u.main).suffix().compare(u"sbi", Qt::CaseInsensitive) == 0) {
            results << placeSbi(u.main, gamesDir);
            continue;
        }
        if (!sys) {
            results << result(QFileInfo(u.main.isEmpty() ? u.files.value(0) : u.main).fileName(), {}, QStringLiteral("unknown"));
            continue;
        }
        if (progress)
            progress(tr("Adding %1…").arg(u.title));
        results << place(u, *sys, gamesDir);
    }
    return results;
}

QVariantList GameImporter::importNow(const QStringList &paths, const QString &gamesDir, const Progress &progress)
{
    recoverInterrupted(gamesDir);
    QVariantList results;
    QDir().mkpath(gamesDir);
    for (const QString &input : paths) {
        if (!QFileInfo::exists(input))
            continue;
        results += isArchive(input) ? importArchive(input, gamesDir, progress) : importLoose(input, gamesDir, progress);
    }
    return results;
}

void GameImporter::importFiles(const QList<QUrl> &urls, const QString &gamesDir)
{
    if (m_busy || urls.isEmpty())
        return;
    QStringList paths;
    for (const QUrl &u : urls)
        if (u.isLocalFile())
            paths << u.toLocalFile();
    m_busy = true;
    Q_EMIT busyChanged();
    QPointer<GameImporter> self(this);
    background::run([self, paths, gamesDir] {
        auto progress = [self](const QString &text) {
            QMetaObject::invokeMethod(qApp, [self, text] {
                if (self) {
                    self->m_status = text;
                    Q_EMIT self->statusChanged();
                }
            }, Qt::QueuedConnection);
        };
        const QVariantList results = importNow(paths, gamesDir, progress);
        QMetaObject::invokeMethod(qApp, [self, results] {
            if (!self)
                return;
            self->m_busy = false;
            self->m_status.clear();
            Q_EMIT self->statusChanged();
            Q_EMIT self->busyChanged();
            Q_EMIT self->finished(results);
        }, Qt::QueuedConnection);
    });
}

} // namespace emuji
