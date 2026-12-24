// SPDX-License-Identifier: GPL-3.0-or-later
#include "ImportTransaction.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

Q_LOGGING_CATEGORY(lcImport, "emuji.import", QtInfoMsg)

namespace emuji::importer {

namespace {

// What is still being copied into the library is gathered in a folder
// <name>.emuji-part, which the library doesn't list; the game takes its real
// name only once complete (a rename, instant), so a copy cut short - Emuji
// closed, the power gone - never looks like a game already added.
// A folder is Emuji's by its mark, kMark inside it, never by its name: one
// of the user's that happens to end in .emuji-part is never listed as
// Emuji's, emptied or removed. What is being copied sits in its "data"
// subfolder, beside the mark.
const QString kPart = QStringLiteral(".emuji-part");
const QString kMark = QStringLiteral(".emuji-temporary");
// In a part folder: everything was gathered and is being moved into a game
// folder already there (see finishFolder).
const QString kMoving = QStringLiteral(".emuji-moving");

bool isOurs(const QString &dir)
{
    return QFileInfo(dir).isDir() && QFileInfo(QDir(dir).filePath(kMark)).isFile();
}

// Byte for byte: a size alone doesn't say two files are the same.
bool sameContent(const QString &a, const QString &b)
{
    QFile fa(a), fb(b);
    if (!QFileInfo(a).isFile() || !QFileInfo(b).isFile() || fa.size() != fb.size() || !fa.open(QIODevice::ReadOnly)
        || !fb.open(QIODevice::ReadOnly))
        return false;
    while (!fa.atEnd()) {
        const QByteArray x = fa.read(1 << 20), y = fb.read(1 << 20);
        if (x.isEmpty() || x != y)
            return false;
    }
    return fb.atEnd();
}

// Part folders of Emuji 0.35.12 to 0.35.16 had no mark and kept the files
// at their top. The one kind that can be told from a folder of the user's
// is one with the note (a name only Emuji writes) beside a game folder of
// the same name: it is given the mark and today's layout, then finished
// like any other. One without the note can't be told apart: left alone.
// Cut short halfway (some files already in data/), it goes on from there
// the next time; the mark comes last, once nothing is left at the top -
// before that, Emuji's clean-up would throw away what is still there.
bool adoptLegacyPart(const QString &part)
{
    const QDir p(part);
    if (!QFileInfo(p.filePath(kMoving)).isFile() || !QFileInfo(part.chopped(kPart.size())).isDir())
        return false;
    if (!QDir().mkpath(payload(part)))
        return false;
    for (const QString &name : p.entryList(QDir::Files | QDir::Hidden)) {
        if (name == kMoving)
            continue;
        const QString to = QDir(payload(part)).filePath(name);
        // Already moved by an earlier try, the same bytes: this one is extra.
        if (QFileInfo::exists(to) && sameContent(p.filePath(name), to)) {
            QFile::remove(p.filePath(name));
            continue;
        }
        if (!QFile::rename(p.filePath(name), to))
            return false;
    }
    qCInfo(lcImport) << "Importazione interrotta di una versione precedente, la riprendo:" << part;
    return writeChecked(p.filePath(kMark), "emuji\n");
}

// A game of several files (a cue and its tracks): gathered in
// <folder>.emuji-part, which becomes <folder> once everything is in it (one
// rename). When <folder> is already there (another disc of the same game),
// the files go in one by one: first a note, kMoving, is written in the
// part folder, saying that everything is gathered. Cut short after it, the
// next import finishes the moves (finishMoves) instead of throwing the
// folder away, so no game is left half in the library. The file the
// library lists (the cue) goes in last.

bool finishMoves(const QString &part, const QString &dest, const QString &last)
{
    const QDir p(payload(part));
    QStringList names = p.entryList(QDir::Files | QDir::Hidden);
    if (!last.isEmpty() && names.removeAll(last) > 0)
        names << last;
    for (const QString &name : std::as_const(names)) {
        const QString to = QDir(dest).filePath(name);
        // A move is a rename, so a file is never in both places after a cut.
        // One of that name already there is not taken for ours unless its
        // bytes are the same; otherwise everything stops, nothing removed.
        if (QFileInfo::exists(to)) {
            if (!sameContent(p.filePath(name), to)) {
                qCWarning(lcImport) << "C'è già un altro file con quel nome:" << to;
                return false;
            }
            QFile::remove(p.filePath(name));
            continue;
        }
        if (!QFile::rename(p.filePath(name), to))
            return false;
    }
    dropPart(part);
    return true;
}

} // namespace

QString payload(const QString &part)
{
    return QDir(part).filePath(QStringLiteral("data"));
}

bool writeChecked(const QString &path, const QByteArray &bytes)
{
    QFile f(path);
    bool ok = f.open(QIODevice::WriteOnly | QIODevice::Truncate) && f.write(bytes) == bytes.size();
    ok = f.flush() && ok;
    f.close();
    return ok && f.error() == QFileDevice::NoError;
}

// Gone in an order that leaves the mark last: cut short, what is left is
// still known as Emuji's.
void dropPart(const QString &part)
{
    if (!isOurs(part))
        return;
    QDir(payload(part)).removeRecursively();
    for (const QString &name : QDir(part).entryList(QDir::Files | QDir::Hidden))
        if (name != kMark)
            QFile::remove(QDir(part).filePath(name));
    QFile::remove(QDir(part).filePath(kMark));
    QDir().rmdir(part);
}

// A fresh part folder for <dest>, or empty when the name is taken by
// something that isn't Emuji's (left alone, the import stops).
QString makePart(const QString &dest)
{
    const QString part = dest + kPart;
    if (QFileInfo::exists(part)) {
        if (!isOurs(part)) {
            qCWarning(lcImport) << "C'è già qualcosa con quel nome, non di Emuji: non lo tocco" << part;
            return {};
        }
        // Half moved into the library and still to be finished: neither
        // reused nor dropped, whatever is imported now.
        if (QFileInfo::exists(QDir(part).filePath(kMoving))) {
            qCWarning(lcImport) << "Un'importazione precedente è ancora da completare: non la tocco" << part;
            return {};
        }
        dropPart(part);
    }
    if (!QDir().mkpath(payload(part)) || !writeChecked(QDir(part).filePath(kMark), "emuji\n")) {
        QDir(payload(part)).removeRecursively();
        QDir().rmdir(part);
        return {};
    }
    return part;
}

bool moveFile(const QString &from, const QString &to)
{
    if (QFile::rename(from, to))
        return true;
    // Another file system: copied into a part folder, then renamed into
    // place, then the original removed.
    const QString part = makePart(to);
    if (part.isEmpty())
        return false;
    const QString copy = QDir(payload(part)).filePath(QFileInfo(to).fileName());
    if (!QFile::copy(from, copy) || !QFile::rename(copy, to)) {
        dropPart(part);
        return false;
    }
    dropPart(part);
    QFile::remove(from);
    return true;
}

// Moves a folder: a rename on the same disk, else a copy that is removed
// again if it can't be finished; the original goes only once all is copied.
bool moveFolder(const QString &from, const QString &to)
{
    if (QDir().rename(from, to))
        return true;
    // Another file system: copied into a part folder, renamed when whole.
    const QString part = makePart(to);
    if (part.isEmpty())
        return false;
    const QString copy = QDir(payload(part)).filePath(QStringLiteral("folder"));
    const QDir src(from);
    bool ok = QDir().mkpath(copy);
    QDirIterator it(from, QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (ok && it.hasNext()) {
        const QString f = it.next();
        const QString t = QDir(copy).filePath(src.relativeFilePath(f));
        ok = QDir().mkpath(QFileInfo(t).absolutePath()) && QFile::copy(f, t);
    }
    if (!ok || !QDir().rename(copy, to)) {
        dropPart(part);
        return false;
    }
    dropPart(part);
    QDir(from).removeRecursively();
    return true;
}

bool finishFolder(const QString &part, const QString &dest, const QString &last)
{
    if (!QFileInfo::exists(dest)) {
        if (!QDir().rename(payload(part), dest))
            return false;
        dropPart(part);
        return true;
    }
    // The note keeps the name to move last, for finishing it later too.
    QSaveFile note(QDir(part).filePath(kMoving));
    const QByteArray l = last.toUtf8();
    if (!note.open(QIODevice::WriteOnly) || note.write(l) != l.size() || !note.commit())
        return false;
    return finishMoves(part, dest, last);
}

// The part folder holds everything and its note: some of it may be in the
// library already, so it is kept for the next import to finish.
bool isPending(const QString &part)
{
    return QFileInfo::exists(QDir(part).filePath(kMoving));
}

bool markTemporary(const QString &dir)
{
    return writeChecked(QDir(dir).filePath(kMark), "emuji\n");
}

QString markOf(const QString &dir)
{
    return QDir::cleanPath(QDir(dir).filePath(kMark));
}

void recoverInterrupted(const QString &gamesDir)
{
    // Looked for only where Emuji makes them (Games/<system>/), and
    // only folders with Emuji's mark: anything else is the user's.
    QStringList stale;
    for (const QFileInfo &sysDir : QDir(gamesDir).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
        for (const QFileInfo &p : QDir(sysDir.absoluteFilePath())
                                      .entryInfoList({QStringLiteral("*") + kPart}, QDir::Dirs | QDir::Hidden))
            if (isOurs(p.absoluteFilePath()) || adoptLegacyPart(p.absoluteFilePath()))
                stale << p.absoluteFilePath();
    for (const QString &p : std::as_const(stale)) {
        const QString dest = p.chopped(kPart.size());
        if (QFileInfo::exists(QDir(p).filePath(kMoving)) && QFileInfo(dest).isDir()) {
            qCInfo(lcImport) << "Completo un'importazione interrotta:" << dest;
            QFile note(QDir(p).filePath(kMoving));
            const QString last = note.open(QIODevice::ReadOnly) ? QString::fromUtf8(note.readAll()) : QString();
            note.close();
            if (!finishMoves(p, dest, last))
                qCWarning(lcImport) << "Non riesco ancora a completarla: resta per la prossima volta" << p;
            continue; // never thrown away once noted
        }
        qCInfo(lcImport) << "Tolgo una copia rimasta a metà:" << p;
        dropPart(p);
    }
    const QDir root(QDir(gamesDir).absoluteFilePath(QStringLiteral("..")));
    for (const QFileInfo &d : root.entryInfoList({QStringLiteral(".emuji-import-*")}, QDir::Dirs | QDir::Hidden))
        if (d.lastModified().secsTo(QDateTime::currentDateTime()) > 3600
            && QFileInfo(QDir(d.absoluteFilePath()).filePath(kMark)).isFile())
            QDir(d.absoluteFilePath()).removeRecursively();
}

} // namespace emuji::importer
