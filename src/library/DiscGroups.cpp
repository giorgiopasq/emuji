// SPDX-License-Identifier: GPL-3.0-or-later
#include "DiscGroups.h"
#include "CoverFetcher.h"

#include "core/DiscImage.h"
#include "core/SystemCatalog.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QLoggingCategory>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QTextStream>

#include <algorithm>

Q_DECLARE_LOGGING_CATEGORY(lcLibrary)

namespace emuji {

namespace {

// "(Disc 2)", "[CD 2]", "Disk 2 of 4", "Disco 2"... in a file name.
const QRegularExpression &discTag()
{
    static const QRegularExpression re(
        QStringLiteral(R"(\s*[\(\[]?\b(?:disc|disk|cd|disco|disque)\s*(\d{1,2})(?:\s*(?:of|di|de|sur)\s*\d{1,2})?[\)\]]?)"),
        QRegularExpression::CaseInsensitiveOption);
    return re;
}

void writeIfChanged(const QString &path, const QByteArray &content)
{
    QFile old(path);
    if (old.open(QIODevice::ReadOnly) && old.readAll() == content)
        return;
    old.close();
    QSaveFile f(path);
    if (f.open(QIODevice::WriteOnly) && f.write(content) == content.size())
        f.commit();
}

// "Final Fantasy IX (Europe) (Disc 1) [SLES-02965]" -> "Final Fantasy IX (Europe)":
// the name shared by every disc of a set.
QString setName(QString name)
{
    if (const QRegularExpressionMatch m = discTag().match(name); m.hasMatch())
        name.remove(m.capturedStart(), m.capturedLength());
    // Game codes some collections add to each disc's name.
    static const QRegularExpression code(QStringLiteral(R"(\s*[\(\[]\s*[A-Z]{4}[-_ ]?\d{3}\.?\d{2}\s*[\)\]])"),
                                         QRegularExpression::CaseInsensitiveOption);
    name.remove(code);
    return name.simplified();
}

struct DiscInfo {
    bool standalone = false; // the database lists it as a game of its own
    int number = 0;          // disc number, 0 if unknown
    QString setKey;          // what the discs of one set share
};

// What a disc is, from its file name and, for PlayStation, from the game code
// on the disc checked against the database (Redump). The database wins:
// "Final Fantasy Origins (Disc 2)" is "Final Fantasy Origins - Final
// Fantasy II (Europe)", a separate game, and a disc named "FF9 CD2 [ITA]"
// is still disc 2 of Final Fantasy IX (Italy).
DiscInfo discInfo(const LibraryEntry &e)
{
    DiscInfo d;
    if (const QRegularExpressionMatch m = discTag().match(e.title); m.hasMatch()) {
        d.number = m.captured(1).toInt();
        d.setKey = setName(e.title).toLower();
    }
    static const QSet<QString> coded = {QStringLiteral("psx"), QStringLiteral("ps2"), QStringLiteral("gc"),
                                        QStringLiteral("wii")};
    if (!coded.contains(e.systemId))
        return d;
    const QStringList names = CoverFetcher::namesForSerial(e.systemId, disc::gameCode(e.path));
    if (names.isEmpty())
        return d; // unknown: trust the file name
    int datNumber = -1;
    QString datSet;
    for (const QString &n : names) {
        const QRegularExpressionMatch m = discTag().match(n);
        if (!m.hasMatch())
            continue;
        datSet = setName(n).toLower();
        const int k = m.captured(1).toInt();
        datNumber = (datNumber < 0 || datNumber == k) ? k : 0; // US sets share one code
    }
    if (datSet.isEmpty()) {
        d.standalone = true;
        return d;
    }
    d.setKey = datSet;
    if (d.number == 0 && datNumber > 0)
        d.number = datNumber;
    return d;
}

// The folder a set lives in. Discs kept in a folder each ("Disc 1/",
// "Final Fantasy IX (Disc 2)/") belong to the folder above.
QString setFolder(const QString &path)
{
    QDir dir = QFileInfo(path).absoluteDir();
    if (discTag().match(dir.dirName()).hasMatch() && dir.cdUp())
        return dir.absolutePath();
    return QFileInfo(path).absolutePath();
}

} // namespace

// Files listed by an .m3u playlist (paths relative to the playlist).
QStringList readPlaylist(const QString &path)
{
    QStringList files;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return files;
    const QDir dir = QFileInfo(path).absoluteDir();
    QTextStream in(&f);
    while (!in.atEnd()) {
        const QString line = in.readLine().trimmed();
        if (line.isEmpty() || line.startsWith(u'#'))
            continue;
        files << QDir::cleanPath(dir.absoluteFilePath(line.section(u'|', 0, 0)));
    }
    return files;
}

// One game per multi-disc set.
// - A playlist (.m3u) the user keeps in the Games folder is the game; the
//   discs it lists are hidden.
// - Otherwise discs named alike ("... (Disc 1)", "... (Disc 2)") in the same
//   folder become one game, played through a playlist Emuji writes in its
//   own data (the Games folder is never written to). Its saves use the name
//   without the disc number, so the memory card is shared by all discs, as
//   on the console; a card saved before from one disc is carried over.
void groupDiscs(QVector<LibraryEntry> &found)
{
    using Entry = LibraryEntry;

    QSet<QString> listed;
    for (Entry &e : found) {
        if (QFileInfo(e.path).suffix().compare(u"m3u", Qt::CaseInsensitive) != 0)
            continue;
        const QStringList files = readPlaylist(e.path);
        for (const QString &f : files)
            listed.insert(f);
        e.discCount = qMax(1, int(files.size()));
        if (!files.isEmpty())
            e.identityPath = files.first();
    }
    if (!listed.isEmpty())
        found.erase(std::remove_if(found.begin(), found.end(),
                                   [&](const LibraryEntry &e) { return listed.contains(QDir::cleanPath(e.path)); }),
                    found.end());

    struct Disc { int number; int index; QString strictKey; };
    // Discs are matched loosely first: title without region or other tags,
    // so a disc known to the database ("Final Fantasy VII (Europe)") joins
    // one that is only known by its file name ("Final Fantasy VII (Disc 1)",
    // a .chd, a patched disc). Only if that gives two discs with the same
    // number (two editions in one folder) are they told apart by region.
    QHash<QString, QList<Disc>> loose; // system/folder/title -> discs
    for (int i = 0; i < found.size(); ++i) {
        Entry &e = found[i];
        const SystemDef *sys = SystemCatalog::instance().byId(e.systemId);
        if (!sys || !sys->extensions.contains(QStringLiteral("m3u")))
            continue; // the system's emulators can't take a disc list
        if (QFileInfo(e.path).suffix().compare(u"m3u", Qt::CaseInsensitive) == 0)
            continue;
        const DiscInfo d = discInfo(e);
        if (d.standalone || d.number <= 0 || d.setKey.isEmpty())
            continue;
        const QString where = e.systemId + u'\n' + setFolder(e.path) + u'\n';
        QString title = normalizeTitle(d.setKey);
        if (title.isEmpty())
            title = d.setKey;
        loose[where + title].append({d.number, i, where + d.setKey});
        qCInfo(lcLibrary) << "Disco" << d.number << e.path << "->" << d.setKey;
    }
    QList<QList<Disc>> sets;
    for (auto it = loose.cbegin(); it != loose.cend(); ++it) {
        QSet<int> numbers;
        for (const Disc &d : it.value())
            numbers.insert(d.number);
        if (numbers.size() == it.value().size()) {
            sets << it.value();
            continue;
        }
        QHash<QString, QList<Disc>> strict;
        for (const Disc &d : it.value())
            strict[d.strictKey].append(d);
        for (auto s = strict.cbegin(); s != strict.cend(); ++s)
            sets << s.value();
    }

    QSet<int> drop;
    QVector<Entry> groups;
    for (QList<Disc> &discs : sets) {
        std::sort(discs.begin(), discs.end(), [](const Disc &a, const Disc &b) { return a.number < b.number; });
        if (discs.size() < 2) {
            found[discs.first().index].discNumber = discs.first().number;
            continue;
        }
        const LibraryEntry &first = found.at(discs.first().index);
        QString base = setName(first.title);
        if (base.isEmpty())
            base = first.title;

        Entry g = first;
        g.title = base;
        g.gameId = base;
        g.discCount = int(discs.size());
        g.discNumber = 0;
        g.identityPath = first.path;
        QByteArray list;
        for (const Disc &d : discs) {
            list += found.at(d.index).path.toUtf8() + '\n';
            drop.insert(d.index);
        }
        // Named after the folder too: two sets with the same name in
        // different folders get different lists.
        const QString key = QString::fromLatin1(
            QCryptographicHash::hash(QFileInfo(first.path).absolutePath().toUtf8(), QCryptographicHash::Sha1)
                .toHex().left(8));
        g.path = QDir(Paths::playlistDir(g.systemId)).filePath(base + u'-' + key + QStringLiteral(".m3u"));
        writeIfChanged(g.path, list);

        // Memory card: the set shares one; start from the newest a disc had.
        const QString saveDir = Paths::saveDir(g.systemId);
        const QString sram = QDir(saveDir).filePath(g.gameId + QStringLiteral(".srm"));
        if (!QFileInfo::exists(sram)) {
            QFileInfo newest;
            for (const Disc &d : discs) {
                const QFileInfo fi(QDir(saveDir).filePath(found.at(d.index).gameId + QStringLiteral(".srm")));
                if (fi.exists() && (!newest.exists() || fi.lastModified() > newest.lastModified()))
                    newest = fi;
            }
            if (newest.exists())
                QFile::copy(newest.absoluteFilePath(), sram);
        }
        groups << g;
    }
    if (drop.isEmpty())
        return;
    QVector<Entry> kept;
    for (int i = 0; i < found.size(); ++i)
        if (!drop.contains(i))
            kept << found.at(i);
    kept += groups;
    found = std::move(kept);
}

} // namespace emuji
