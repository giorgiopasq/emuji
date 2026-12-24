// SPDX-License-Identifier: GPL-3.0-or-later
#include "GamePlacer.h"
#include "ImportResult.h"
#include "ImportTransaction.h"

#include "core/Platform.h"
#include "core/SystemCatalog.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

namespace emuji::importer {

namespace {

// A cue sheet written on Windows may name its files in another case
// ("TEKKEN.BIN" for Tekken.bin): rewritten with the real names, or the
// emulator wouldn't find them here. False when it couldn't be written.
bool fixCueNames(const Unit &u, const QString &dir)
{
    const QString cuePath = QDir(dir).filePath(QFileInfo(u.main).fileName());
    QFile cue(cuePath);
    if (cue.open(QIODevice::ReadOnly)) {
        QString text = QString::fromUtf8(cue.readAll());
        cue.close();
        bool changed = false;
        static const QRegularExpression fileRe(QStringLiteral(R"re((FILE\s+"?)([^"\r\n]+?)("?\s+\S+\s*)$)re"),
                                               QRegularExpression::CaseInsensitiveOption
                                                   | QRegularExpression::MultilineOption);
        QString fixed;
        qsizetype last = 0;
        auto it = fileRe.globalMatch(text);
        while (it.hasNext()) {
            const auto m = it.next();
            QString name = m.captured(2);
            for (const QString &f : u.files)
                if (QFileInfo(f).fileName().compare(QFileInfo(name).fileName(), Qt::CaseInsensitive) == 0
                    && QFileInfo(f).fileName() != name) {
                    name = QFileInfo(f).fileName();
                    changed = true;
                }
            fixed += text.mid(last, m.capturedStart() - last) + m.captured(1) + name + m.captured(3);
            last = m.capturedEnd();
        }
        fixed += text.mid(last);
        // A new file, not a write into this one: it may be a second name
        // of the user's own cue sheet (a hard link), still theirs.
        // Checked: a cue that couldn't be written stops the import here,
        // before the originals go.
        if (changed) {
            if (!QFile::remove(cuePath) || !writeChecked(cuePath, fixed.toUtf8())) {
                qCWarning(lcImport) << "Non riesco a scrivere" << cuePath << cue.errorString();
                return false;
            }
        }
    }
    return true;
}

} // namespace

QVariantMap place(const Unit &u, const SystemDef &sys, const QString &gamesDir)
{
    const QString systemDir = QDir(gamesDir).filePath(safeName(sys.name));
    if (!u.folder.isEmpty()) {
        const QString dest = QDir(systemDir).filePath(safeName(u.title));
        const QString shown = QDir(gamesDir).relativeFilePath(dest);
        if (QFileInfo::exists(dest))
            return result(u.title, sys.name, QStringLiteral("exists"), shown);
        if (!QDir().mkpath(systemDir) || !moveFolder(u.folder, dest)) {
            qCWarning(lcImport) << "Non riesco a spostare la cartella" << u.folder << "in" << dest;
            return result(u.title, sys.name, QStringLiteral("error"), shown);
        }
        return result(u.title, sys.name, QStringLiteral("added"), shown);
    }
    const bool ownFolder = u.files.size() > 1 || !u.cueText.isEmpty();
    // A PSP folder game keeps its folder name, or the emulator can't tell
    // two EBOOT.PBP apart.
    const QString destDir = ownFolder ? QDir(systemDir).filePath(safeName(u.title)) : systemDir;
    const QString shown = QDir(gamesDir).relativeFilePath(destDir);

    QStringList targets;
    for (const QString &f : u.files)
        targets << QDir(destDir).filePath(QFileInfo(f).fileName());
    if (!u.cueText.isEmpty())
        targets << QDir(destDir).filePath(u.cueName);
    for (const QString &t : std::as_const(targets))
        if (QFileInfo::exists(t))
            return result(u.title, sys.name, QStringLiteral("exists"), shown);

    // One file goes straight in: moveFile is all or nothing. Several are
    // gathered in <folder>.emuji-part as second names of the originals (or
    // copies, on another disk), which stay where they are until the game is
    // complete: cut short at any point, nothing of the user's is lost, and
    // the half-gathered folder is never listed and goes at the next import.
    if (!QDir().mkpath(systemDir))
        return result(u.title, sys.name, QStringLiteral("error"), shown);
    const QString part = ownFolder ? makePart(destDir) : QString();
    if (ownFolder && part.isEmpty())
        return result(u.title, sys.name, QStringLiteral("error"), shown);
    const QString workDir = ownFolder ? payload(part) : destDir;
    auto undo = [&] {
        if (ownFolder)
            dropPart(part);
    };
    for (const QString &f : u.files) {
        const QString t = QDir(workDir).filePath(QFileInfo(f).fileName());
        const bool ok = ownFolder ? (platform::hardLink(f, t) || QFile::copy(f, t)) : moveFile(f, t);
        if (!ok) {
            qCWarning(lcImport) << "Non riesco a spostare" << f << "in" << destDir;
            undo();
            return result(u.title, sys.name, QStringLiteral("error"), shown);
        }
    }
    if (u.cueText.isEmpty() && QFileInfo(u.main).suffix().compare(u"cue", Qt::CaseInsensitive) == 0
        && !fixCueNames(u, workDir)) {
        undo();
        return result(u.title, sys.name, QStringLiteral("error"), shown);
    }
    if (!u.cueText.isEmpty()) {
        // Checked to the end (flush and close too), like the rewritten one.
        if (!writeChecked(QDir(workDir).filePath(u.cueName), u.cueText.toUtf8())) {
            qCWarning(lcImport) << "Non riesco a scrivere" << u.cueName;
            undo();
            return result(u.title, sys.name, QStringLiteral("error"), shown);
        }
    }
    if (ownFolder && !finishFolder(part, destDir, QFileInfo(u.cueText.isEmpty() ? u.main : u.cueName).fileName())) {
        qCWarning(lcImport) << "Non riesco a completare" << destDir;
        // With the note written, part of it may be in the library already:
        // the folder and its note stay, the next import finishes it.
        if (!isPending(part))
            undo();
        return result(u.title, sys.name, QStringLiteral("error"), shown);
    }
    // Complete in the library: now the originals go (they were moved).
    if (ownFolder)
        for (const QString &f : u.files)
            QFile::remove(f);
    qCInfo(lcImport) << "Aggiunto" << u.title << "(" << sys.id << ") in" << destDir;
    return result(u.title, sys.name, QStringLiteral("added"), shown);
}

// A .sbi on its own, for a PlayStation game already in the library: put
// beside the disc of the same name.
QVariantMap placeSbi(const QString &path, const QString &gamesDir)
{
    const QFileInfo sbi(path);
    const SystemDef *psx = SystemCatalog::instance().byId(QStringLiteral("psx"));
    if (!psx)
        return result(sbi.fileName(), {}, QStringLiteral("unknown"));
    const QString root = QDir(gamesDir).filePath(safeName(psx->name));
    QDirIterator it(root, {QStringLiteral("*.cue"), QStringLiteral("*.chd"), QStringLiteral("*.pbp"), QStringLiteral("*.ccd")},
                    QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QFileInfo disc(it.next());
        if (disc.completeBaseName().compare(sbi.completeBaseName(), Qt::CaseInsensitive) != 0)
            continue;
        const QString target = disc.absoluteDir().filePath(disc.completeBaseName() + QStringLiteral(".sbi"));
        const QString shown = QDir(gamesDir).relativeFilePath(disc.absolutePath());
        if (QFileInfo::exists(target))
            return result(disc.completeBaseName(), psx->name, QStringLiteral("exists"), shown);
        if (!moveFile(path, target))
            return result(disc.completeBaseName(), psx->name, QStringLiteral("error"), shown);
        return result(disc.completeBaseName(), psx->name, QStringLiteral("added"), shown);
    }
    return result(sbi.fileName(), {}, QStringLiteral("unknown"));
}

} // namespace emuji::importer
