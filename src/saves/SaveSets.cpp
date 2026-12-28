// SPDX-License-Identifier: GPL-3.0-or-later
#include "SaveSets.h"

#include "core/SystemCatalog.h"
#include "core/WriteWhole.h"
#include "library/GameIdentity.h"
#include "library/UserNames.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QThread>
#include <QUuid>

#include <archive.h>
#include <archive_entry.h>

#include <algorithm>
#include <filesystem>
#include <map>

Q_LOGGING_CATEGORY(lcSets, "emuji.sets", QtInfoMsg)

namespace emuji::sets {

namespace {

const QString kManifest = QStringLiteral("emuji-saves.json");
constexpr int kVersion = 1;
constexpr qint64 kManifestLimit = 32 << 20;
const QString kGame = QStringLiteral("game:"), kConsole = QStringLiteral("console:"), kName = QStringLiteral("name:");
const QString kOwner = QStringLiteral(".game");
constexpr int kKeep = 10;                      // versions of each set
constexpr qint64 kKeepBytes = 300LL << 20;     // or fewer, past this (two always)

// Where the emulators with a storage of their own keep saves, one per match;
// the rest of it (firmware, installed games, caches, settings) isn't a save.
struct Place {
    const char *system;
    const char *pattern; // "*": one name
};
constexpr Place kPlaces[] = {
    {"psp", "PSP/SAVEDATA/*"},
    {"ps3", "rpcs3/dev_hdd0/home/00000001/savedata/*"},
    {"ps3", "rpcs3/dev_hdd0/home/00000001/trophy/*"},
    {"psvita", "vita3k/ux0/user/00/savedata/*"},
    {"psvita", "vita3k/ux0/user/00/trophy/data/*"},
    {"3ds", "Azahar/sdmc/Nintendo 3DS/*/*/title/*/*/data"},
    {"3ds", "Azahar/sdmc/Nintendo 3DS/*/*/extdata/*/*"},
    {"wii", "User/Wii/title/00010000/*/data"},
    {"wii", "User/Wii/title/00010001/*/data"},
    {"wii", "User/Wii/title/00010004/*/data"},
    {"gc", "User/GC/*/Card A/*"},
    {"gc", "User/GC/*/Card B/*"},
};

QString root() { return Paths::dataRoot(); }
QString folder(const QString &systemId) { return root() + u'/' + systemId; }

// A path that stays where it is put, on every system.
bool safePath(const QString &path)
{
    static const QRegularExpression bad(QStringLiteral(R"([\x00-\x1f\\:*?"<>|])"));
    static const QRegularExpression device(QStringLiteral(R"(^(con|prn|aux|nul|com\d|lpt\d)(\..*)?$)"),
                                           QRegularExpression::CaseInsensitiveOption);
    if (path.isEmpty() || path.size() > 1000)
        return false;
    for (const QString &part : path.split(u'/'))
        if (part.isEmpty() || part.size() > 240 || part == u"." || part == u".." || part.contains(bad) || part.contains(device)
            || part.endsWith(u' ') || part.endsWith(u'.'))
            return false;
    return true;
}

bool isPlace(const QString &systemId, const QString &path)
{
    const QStringList parts = path.split(u'/');
    return std::any_of(std::begin(kPlaces), std::end(kPlaces), [&](const Place &p) {
        const QStringList want = QString::fromLatin1(p.pattern).split(u'/');
        return systemId == QLatin1String(p.system) && want.size() == parts.size()
               && std::equal(want.cbegin(), want.cend(), parts.cbegin(), [](const QString &w, const QString &h) { return w == u"*" || w == h; });
    });
}

// The parts of a game's own set, and no other: what is in an archive may come
// from anywhere.
bool isGamePart(const QString &as)
{
    static const QRegularExpression ok(QStringLiteral(R"(^(save(\.[^./]+|_\d+\.mcd|-[0-9a-f]{8}\.ps2)|state/[^/]+|cover\.png)$)"));
    return as != QStringLiteral("save") + kOwner && ok.match(as).hasMatch() && safePath(as);
}

// Where a part of a game's set goes, below Saves/<system>.
QString placeOf(const QString &as, const QString &name)
{
    if (as.startsWith(u"state/"))
        return QStringLiteral("States/") + name + as.mid(5);
    if (as == u"cover.png")
        return QStringLiteral("Covers/") + name + QStringLiteral(".png");
    return name + as.mid(4);
}

QString placeIn(const Set &s, const QString &as, const QString &name)
{
    return s.isGame() ? placeOf(as, name) : as;
}

File fileAt(const QString &as, const QFileInfo &fi)
{
    return {as, fi.absoluteFilePath(), fi.size(), {}, fi.lastModified().toMSecsSinceEpoch()};
}

Set gameSet(const GameIndex &index, const QString &systemId, const QString &name, const QString &fingerprint)
{
    Set s;
    s.systemId = systemId;
    s.name = name;
    s.key = fingerprint.isEmpty() ? kName + name : kGame + fingerprint;
    const QDir dir(folder(systemId));
    for (const QString &file : index.gameFiles(systemId, name))
        if (file != name + kOwner)
            s.files.append(fileAt(QStringLiteral("save") + file.mid(name.size()), QFileInfo(dir.filePath(file))));
    for (const QFileInfo &fi : QDir(dir.filePath(QStringLiteral("States/") + name)).entryInfoList(QDir::Files, QDir::Name))
        if (!fi.isSymLink() && isGamePart(QStringLiteral("state/") + fi.fileName()))
            s.files.append(fileAt(QStringLiteral("state/") + fi.fileName(), fi));
    // A cover alone isn't worth a set.
    const QFileInfo cover(dir.filePath(QStringLiteral("Covers/") + name + QStringLiteral(".png")));
    if (!s.files.isEmpty() && cover.exists())
        s.files.append(fileAt(QStringLiteral("cover.png"), cover));
    const QString id = systemId + u'/' + name;
    s.title = names::read(names::File::Titles).value(id).toString();
    s.sortName = names::read(names::File::SortAs).value(id).toString();
    s.played = qint64(names::read(names::File::Recent).value(id).toDouble());
    return s;
}

Set consoleSet(const QString &systemId, const QString &place)
{
    Set s;
    s.systemId = systemId;
    s.key = kConsole + place;
    const QStringList parts = place.split(u'/');
    // 3DS, Wii: ".../<title>/data" is told by the title.
    s.name = parts.last() == u"data" && parts.size() > 1 ? parts.at(parts.size() - 2) : parts.last();
    const QString base = folder(systemId) + u'/' + place;
    const QFileInfo own(base);
    if (own.isSymLink())
        return s;
    if (own.isFile()) {
        s.files.append(fileAt(place, own));
        return s;
    }
    QDirIterator it(base, QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QString as = place + it.filePath().mid(base.size());
        if (safePath(as))
            s.files.append(fileAt(as, it.fileInfo()));
        else
            qCWarning(lcSets) << "Not a name for every system, left out:" << it.filePath();
    }
    return s;
}

QStringList placesOf(const QString &systemId)
{
    QStringList out;
    for (const Place &p : kPlaces) {
        if (systemId != QLatin1String(p.system))
            continue;
        QStringList found{QString()};
        for (const QString &part : QString::fromLatin1(p.pattern).split(u'/')) {
            QStringList next;
            for (const QString &f : std::as_const(found)) {
                const QString dir = folder(systemId) + u'/' + f;
                if (part != u"*") {
                    if (QFileInfo::exists(dir + part))
                        next << f + part + u'/';
                } else {
                    for (const QString &name : QDir(dir).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Name))
                        next << f + name + u'/';
                }
            }
            found = next;
        }
        for (const QString &f : std::as_const(found))
            out << f.chopped(1);
    }
    return out;
}

QString sum(const QString &path, qint64 *size)
{
    QFile f(path);
    QCryptographicHash h(QCryptographicHash::Sha1);
    if (!f.open(QIODevice::ReadOnly) || !h.addData(&f) || f.error() != QFile::NoError)
        return {};
    *size = f.pos();
    return QString::fromLatin1(h.result().toHex());
}

QString hashOf(const QList<File> &files)
{
    QStringList lines;
    for (const File &f : files)
        lines << f.as + u'\n' + f.sha1;
    lines.sort();
    return QString::fromLatin1(QCryptographicHash::hash(lines.join(u'\n').toUtf8(), QCryptographicHash::Sha1).toHex());
}

QString archivePath(const Set &s, const File &f)
{
    return s.systemId + u'/' + placeIn(s, f.as, s.name);
}

QByteArray manifestOf(const QList<Set> &sets)
{
    QJsonArray list;
    for (const Set &s : sets) {
        QJsonArray files;
        for (const File &f : s.files)
            files.append(QJsonObject{{QStringLiteral("path"), archivePath(s, f)}, {QStringLiteral("as"), f.as}, {QStringLiteral("size"), f.size},
                                     {QStringLiteral("sha1"), f.sha1}, {QStringLiteral("date"), f.date}});
        QJsonObject o{{QStringLiteral("system"), s.systemId}, {QStringLiteral("key"), s.key}, {QStringLiteral("name"), s.name},
                      {QStringLiteral("files"), files}};
        auto add = [&o](const char *key, const QString &value) {
            if (!value.isEmpty())
                o.insert(QLatin1String(key), value);
        };
        add("title", s.title);
        add("sort", s.sortName);
        add("playedAs", s.playedAs);
        add("computer", s.computer);
        if (s.played > 0)
            o.insert(QStringLiteral("played"), s.played);
        list.append(o);
    }
    return QJsonDocument(QJsonObject{{QStringLiteral("version"), kVersion},
                                     {QStringLiteral("made"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
                                     {QStringLiteral("about"), QStringLiteral("Saves of Emuji (https://emuji.org). Import this file in Emuji, or take the files out of it as they are.")},
                                     {QStringLiteral("sets"), list}}).toJson();
}

QString errorOf(archive *a)
{
    const char *text = archive_error_string(a);
    return text ? QString::fromUtf8(text) : QStringLiteral("unknown error");
}

la_ssize_t writeTo(archive *, void *file, const void *data, size_t size)
{
    return static_cast<QSaveFile *>(file)->write(static_cast<const char *>(data), qint64(size));
}

la_ssize_t readFrom(archive *, void *source, const void **data)
{
    auto *s = static_cast<std::pair<QFile *, QByteArray> *>(source);
    *data = s->second.data();
    return s->first->read(s->second.data(), s->second.size());
}

// An archive being read: through QFile, for any name on any system.
struct Reader {
    QFile file;
    std::pair<QFile *, QByteArray> source{&file, QByteArray(1 << 16, Qt::Uninitialized)};
    archive *a = archive_read_new();
    explicit Reader(const QString &path) : file(path) {}
    ~Reader() { archive_read_free(a); }
    bool open()
    {
        archive_read_support_format_zip_streamable(a);
        return file.open(QIODevice::ReadOnly) && archive_read_open(a, &source, nullptr, readFrom, nullptr) == ARCHIVE_OK;
    }
    // The place of the next entry, -1 at the end. The files are in the order
    // of the manifest: their names here are for people, and what comes out of
    // libarchive depends on the system's locale.
    int next()
    {
        archive_entry *entry = nullptr;
        return archive_read_next_header(a, &entry) >= ARCHIVE_WARN && entry ? ++at : -1;
    }
    int at = -1;
};

bool addEntry(archive *a, const QString &path, qint64 size, qint64 date)
{
    archive_entry *e = archive_entry_new();
    archive_entry_set_pathname_utf8(e, path.toUtf8().constData());
    archive_entry_set_size(e, size);
    archive_entry_set_filetype(e, AE_IFREG);
    archive_entry_set_perm(e, 0644);
    archive_entry_set_mtime(e, date / 1000, 0);
    const bool ok = archive_write_header(a, e) == ARCHIVE_OK;
    archive_entry_free(e);
    return ok;
}

std::optional<QList<Set>> readManifest(const QByteArray &json, QString *error)
{
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    const QJsonValue version = o.value(QStringLiteral("version"));
    if (!version.isDouble() || !o.value(QStringLiteral("sets")).isArray()) {
        *error = QStringLiteral("not an archive of Emuji's saves");
        return std::nullopt;
    }
    if (version.toInt() != kVersion) {
        *error = QStringLiteral("made by a newer Emuji");
        return std::nullopt;
    }
    QSet<QString> systems;
    for (const SystemDef &d : SystemCatalog::instance().systems())
        systems.insert(d.id);
    QList<Set> sets;
    QSet<QString> paths;
    for (const QJsonValue &v : o.value(QStringLiteral("sets")).toArray()) {
        const QJsonObject from = v.toObject();
        auto text = [&from](const char *key) { return from.value(QLatin1String(key)).toString(); };
        Set s;
        s.systemId = text("system");
        s.key = text("key");
        s.name = text("name");
        s.title = text("title").left(300);
        s.sortName = text("sort").left(300);
        s.playedAs = text("playedAs");
        s.computer = text("computer").left(100);
        s.played = from.value(QStringLiteral("played")).toInteger();
        if (!systems.contains(s.systemId)) {
            qCInfo(lcSets) << "Saves of a system this Emuji doesn't have, left out:" << s.systemId;
            continue;
        }
        static const QRegularExpression fingerprint(QStringLiteral("^game:(p:)?[0-9a-f]{40}$"));
        bool ok = !s.name.isEmpty() && !s.name.contains(u'/')
                  && (s.key.startsWith(kConsole) ? safePath(s.key.mid(kConsole.size())) && isPlace(s.systemId, s.key.mid(kConsole.size()))
                                                 : fingerprint.match(s.key).hasMatch() || s.key == kName + s.name);
        const QString place = s.key.mid(kConsole.size());
        QSet<QString> seen;
        for (const QJsonValue &fv : from.value(QStringLiteral("files")).toArray()) {
            const QJsonObject fo = fv.toObject();
            File f;
            f.as = fo.value(QStringLiteral("as")).toString();
            f.path = fo.value(QStringLiteral("path")).toString();
            f.size = fo.value(QStringLiteral("size")).toInteger(-1);
            f.sha1 = fo.value(QStringLiteral("sha1")).toString();
            f.date = fo.value(QStringLiteral("date")).toInteger();
            ok = ok && f.size >= 0 && f.sha1.size() == 40 && !f.path.isEmpty() && !paths.contains(f.path) && !seen.contains(f.as.toLower())
                 && (s.isGame() ? isGamePart(f.as) : safePath(f.as) && (f.as == place || f.as.startsWith(place + u'/')));
            paths.insert(f.path);
            seen.insert(f.as.toLower());
            s.files.append(f);
        }
        if (!ok || s.files.isEmpty()) {
            *error = QStringLiteral("damaged: %1").arg(s.name.left(100));
            return std::nullopt;
        }
        // A name from another system may not do as a file's here.
        static const QRegularExpression bad(QStringLiteral(R"([\x00-\x1f\\:*?"<>|])"));
        if (s.isGame() && !safePath(s.name)) {
#ifdef _WIN32
            s.name.replace(bad, QStringLiteral("_"));
#endif
            while (s.name.endsWith(u'.') || s.name.endsWith(u' '))
                s.name.chop(1);
            if (QString probe = s.name; !safePath(probe.replace(bad, QStringLiteral("_")))) {
                *error = QStringLiteral("damaged: %1").arg(s.name.left(100));
                return std::nullopt;
            }
        }
        s.hash = hashOf(s.files);
        sets.append(s);
    }
    return sets;
}

std::filesystem::path native(const QString &path)
{
#ifdef _WIN32
    return std::filesystem::path(path.toStdWString());
#else
    return std::filesystem::path(QFile::encodeName(path).toStdString());
#endif
}

QString incoming() { return root() + QStringLiteral("/.incoming"); }

// Moves what is ready in `dir` to its place, as its plan says. Done again from
// the start, it ends the same.
bool runPlan(const QString &dir)
{
    QFile f(dir + QStringLiteral("/plan.json"));
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QJsonObject plan = QJsonDocument::fromJson(f.readAll()).object();
    f.close();
    bool ok = true;
    auto insist = [](const auto &act) { // (a file can be in use for a moment)
        for (int n = 0; n < 6; ++n) {
            if (n > 0)
                QThread::msleep(200);
            if (act())
                return true;
        }
        return false;
    };
    for (const QJsonValue &v : plan.value(QStringLiteral("remove")).toArray()) {
        const QString path = root() + u'/' + v.toString();
        ok = insist([&] { return !QFileInfo::exists(path) || QFile::remove(path); }) && ok;
    }
    const QJsonObject files = plan.value(QStringLiteral("files")).toObject();
    for (auto it = files.begin(); it != files.end(); ++it) {
        const QString from = dir + u'/' + it.key(), to = root() + u'/' + it.value().toString();
        if (!QFileInfo::exists(from))
            continue; // already there
        QDir().mkpath(QFileInfo(to).absolutePath());
        const bool moved = insist([&] {
            std::error_code e;
            std::filesystem::rename(native(from), native(to), e);
            return !e;
        });
        if (!moved)
            qCWarning(lcSets) << "Could not replace" << to;
        ok = ok && moved;
    }
    if (ok)
        QDir(dir).removeRecursively();
    return ok;
}

QString versionsDir(const QString &systemId, const QString &key)
{
    return root() + QStringLiteral("/Previous versions/") + systemId + u'/' + shortKey(systemId, key);
}

QString newVersionFile(const QString &dir)
{
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH.mm.ss"));
    // Two in one second: after the last, not in the place of one that was pruned.
    const QStringList same = QDir(dir).entryList({stamp + QStringLiteral("*.zip")}, QDir::Files, QDir::Name);
    if (same.isEmpty())
        return dir + u'/' + stamp + QStringLiteral(".zip");
    const int n = same.last().mid(stamp.size() + 1, 2).toInt(); // ("_02.zip", or ".zip": 0)
    return dir + u'/' + stamp + QStringLiteral("_%1.zip").arg(qMax(2, n + 1), 2, 10, QChar(u'0'));
}

void prune(const QString &dir)
{
    qint64 bytes = 0;
    int n = 0;
    for (const QFileInfo &fi : QDir(dir).entryInfoList({QStringLiteral("*.zip")}, QDir::Files, QDir::Name | QDir::Reversed)) {
        bytes += fi.size();
        if (++n > 2 && (n > kKeep || bytes > kKeepBytes))
            QFile::remove(fi.absoluteFilePath());
    }
}

} // namespace

qint64 Set::saved() const
{
    qint64 newest = 0;
    for (const File &f : files)
        if (f.as != u"cover.png")
            newest = qMax(newest, f.date);
    return newest;
}

qint64 Set::size() const
{
    qint64 bytes = 0;
    for (const File &f : files)
        bytes += f.size;
    return bytes;
}

QString shortKey(const QString &systemId, const QString &key)
{
    return QString::fromLatin1(QCryptographicHash::hash((systemId + u'\n' + key).toUtf8(), QCryptographicHash::Sha256).toHex().left(24));
}

QList<Set> all(const QString &systemId)
{
    QList<Set> out;
    const GameIndex index(root());
    for (const SystemDef &d : SystemCatalog::instance().systems()) {
        if (!systemId.isEmpty() && d.id != systemId)
            continue;
        const QDir dir(folder(d.id));
        if (!dir.exists())
            continue;
        std::map<QString, QString> found; // name -> fingerprint
        for (auto r = index.records().cbegin(); r != index.records().cend(); ++r)
            if (r->systemId == d.id && index.hasSaves(d.id, r->name))
                found[r->name] = r.key();
        // Saves of games Emuji doesn't know: by the name of the files.
        QSet<QString> known;
        for (const auto &[name, fp] : found)
            for (const QString &file : index.gameFiles(d.id, name))
                known.insert(file);
        static const QRegularExpression name(QStringLiteral(R"(^(.+?)(_\d+\.mcd|\.[^.]+)$)"));
        for (const QString &file : dir.entryList(QDir::Files, QDir::Name))
            if (const auto m = name.match(file); !known.contains(file) && m.hasMatch() && !found.contains(m.captured(1)))
                found[m.captured(1)] = index.owner(d.id, m.captured(1));
        for (const QString &states : QDir(dir.filePath(QStringLiteral("States"))).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
            if (!found.contains(states))
                found[states] = index.owner(d.id, states);
        for (const auto &[n, fp] : found) {
            // What is written beside them comes before the index.
            const QString its = index.owner(d.id, n);
            if (Set s = gameSet(index, d.id, n, its.isEmpty() ? fp : its); !s.files.isEmpty())
                out.append(s);
        }
        for (const QString &place : placesOf(d.id))
            if (Set s = consoleSet(d.id, place); !s.files.isEmpty())
                out.append(s);
    }
    // One key, one set: of two copies of a game's saves, those at its name.
    QSet<QString> keys;
    for (qsizetype i = 0; i < out.size(); ++i) {
        const QString key = out[i].systemId + out[i].key;
        const QString fp = out[i].key.mid(kGame.size());
        const auto r = index.records().constFind(fp);
        if (out[i].key.startsWith(kGame) && ((r != index.records().cend() && r->name != out[i].name && index.hasSaves(r->systemId, r->name)) || keys.contains(key)))
            out[i].key = kName + out[i].name;
        else
            keys.insert(key);
    }
    return out;
}

Set ofGame(const QString &systemId, const QString &name, const QString &fingerprint)
{
    return gameSet(GameIndex(root()), systemId, name, fingerprint);
}

bool measure(Set *set)
{
    for (File &f : set->files) {
        f.sha1 = sum(f.path, &f.size);
        if (f.sha1.isEmpty()) {
            qCWarning(lcSets) << "Can't be read:" << f.path;
            return false;
        }
    }
    set->hash = hashOf(set->files);
    return true;
}

bool pack(QList<Set> sets, const QString &file, QString *error, const std::atomic<bool> *stop)
{
    QSaveFile out(file);
    auto fail = [&](const QString &why) {
        *error = why;
        out.cancelWriting();
        return false;
    };
    for (Set &s : sets) {
        if (stop && *stop)
            return fail(QStringLiteral("stopped"));
        if (s.hash.isEmpty() && !measure(&s))
            return fail(QStringLiteral("%1 can't be read").arg(s.name));
    }
    QDir().mkpath(QFileInfo(file).absolutePath());
    if (!out.open(QIODevice::WriteOnly))
        return fail(out.errorString());
    archive *a = archive_write_new();
    archive_write_set_format_zip(a);
    archive_write_set_options(a, "zip:hdrcharset=UTF-8");
    archive_write_set_bytes_in_last_block(a, 1);
    bool ok = archive_write_open(a, &out, nullptr, writeTo, nullptr) == ARCHIVE_OK;
    const QByteArray manifest = manifestOf(sets);
    ok = ok && addEntry(a, kManifest, manifest.size(), QDateTime::currentMSecsSinceEpoch())
         && archive_write_data(a, manifest.constData(), size_t(manifest.size())) == manifest.size();
    QString why;
    QByteArray buffer(1 << 20, Qt::Uninitialized);
    for (const Set &s : std::as_const(sets)) {
        for (const File &f : s.files) {
            if (!ok)
                break;
            QFile in(f.path);
            QCryptographicHash h(QCryptographicHash::Sha1);
            ok = in.open(QIODevice::ReadOnly) && addEntry(a, archivePath(s, f), f.size, f.date);
            qint64 done = 0;
            while (ok && done < f.size) {
                const qint64 n = in.read(buffer.data(), qMin<qint64>(buffer.size(), f.size - done));
                if (n <= 0 || (stop && *stop)) {
                    why = stop && *stop ? QStringLiteral("stopped") : QStringLiteral("%1 can't be read").arg(f.path);
                    ok = false;
                    break;
                }
                h.addData(QByteArrayView(buffer.constData(), n));
                ok = archive_write_data(a, buffer.constData(), size_t(n)) == n;
                done += n;
            }
            // Written to while it was being read: not a save, half of two.
            if (ok && QString::fromLatin1(h.result().toHex()) != f.sha1) {
                why = QStringLiteral("%1 changed while it was being copied").arg(f.path);
                ok = false;
            }
        }
    }
    if (!ok && why.isEmpty())
        why = out.error() != QFile::NoError ? out.errorString() : errorOf(a);
    ok = archive_write_close(a) == ARCHIVE_OK && ok;
    archive_write_free(a);
    if (!ok)
        return fail(why.isEmpty() ? out.errorString() : why);
    if (!out.flush() || !out.commit())
        return fail(out.errorString());
    return true;
}

static QByteArray manifestIn(const QString &file, QString *error)
{
    Reader r(file);
    if (!r.open()) {
        *error = r.file.isOpen() ? errorOf(r.a) : r.file.errorString();
        return {};
    }
    if (r.next() < 0) {
        *error = QStringLiteral("not an archive");
        return {};
    }
    QByteArray json, buffer(1 << 16, Qt::Uninitialized);
    for (;;) {
        const la_ssize_t n = archive_read_data(r.a, buffer.data(), size_t(buffer.size()));
        if (n < 0 || json.size() + n > kManifestLimit) {
            *error = QStringLiteral("damaged");
            return {};
        }
        if (n == 0)
            break;
        json.append(buffer.constData(), n);
    }
    return json;
}

std::optional<QList<Set>> list(const QString &file, QString *error)
{
    const QByteArray json = manifestIn(file, error);
    if (json.isEmpty()) {
        if (error->isEmpty())
            *error = QStringLiteral("not an archive of Emuji's saves");
        return std::nullopt;
    }
    return readManifest(json, error);
}

// The paths of an archive's files, in their order.
static QStringList entriesOf(const QString &file, QString *error)
{
    QStringList out;
    if (const QByteArray json = manifestIn(file, error); !json.isEmpty())
        for (const QJsonValue &s : QJsonDocument::fromJson(json).object().value(QStringLiteral("sets")).toArray())
            for (const QJsonValue &f : s.toObject().value(QStringLiteral("files")).toArray())
                out << f.toObject().value(QStringLiteral("path")).toString();
    return out;
}

// Where a set of another computer goes here, and whose name it takes.
static QString nameHere(GameIndex &index, const Set &s)
{
    if (!s.isGame())
        return s.name;
    if (s.key.startsWith(kGame))
        return index.nameFor(s.key.mid(kGame.size()), s.systemId, s.name);
    return s.name;
}

static Set setAt(const GameIndex &index, const Set &incomingSet, const QString &name)
{
    if (!incomingSet.isGame())
        return consoleSet(incomingSet.systemId, incomingSet.key.mid(kConsole.size()));
    const QString its = index.owner(incomingSet.systemId, name);
    return gameSet(index, incomingSet.systemId, name, incomingSet.key.startsWith(kGame) ? incomingSet.key.mid(kGame.size()) : its);
}

Local meet(const Set &incomingSet)
{
    GameIndex index(root());
    Local l;
    l.set = setAt(index, incomingSet, nameHere(index, incomingSet));
    if (l.set.files.isEmpty())
        l.meeting = Meeting::New;
    else
        l.meeting = measure(&l.set) && l.set.hash == incomingSet.hash ? Meeting::Same : Meeting::Different;
    return l;
}

bool restore(const QString &archiveFile, const QList<Set> &wanted, QString *error)
{
    if (!finishPending()) {
        *error = QStringLiteral("some saves are in use");
        return false;
    }
    GameIndex index(root());
    if (index.readOnly()) {
        *error = QStringLiteral("the index of the saves can't be changed");
        return false;
    }
    struct Work {
        Set set;
        QString name, dir;
        QJsonObject files; // "<n>" -> place below Saves
    };
    std::vector<Work> work;
    QHash<QString, std::pair<size_t, qsizetype>> where; // path in the archive -> set, file
    QDir().mkpath(incoming());
    for (const Set &s : wanted) {
        Work w{s, nameHere(index, s), incoming() + u'/' + QUuid::createUuid().toString(QUuid::Id128), {}};
        if (index.moving(s.systemId, w.name)) {
            *error = QStringLiteral("the saves of %1 are being moved").arg(w.name);
            return false;
        }
        for (qsizetype i = 0; i < s.files.size(); ++i)
            where.insert(s.files.at(i).path, {work.size(), i});
        work.push_back(w);
    }
    auto drop = [&work] {
        for (const Work &w : work)
            QDir(w.dir).removeRecursively();
        QDir().rmdir(incoming());
    };
    auto fail = [&](const QString &why) {
        *error = why;
        drop();
        return false;
    };
    // Everything out of the archive first, and checked: nothing here changes
    // until it is all on this disk.
    Reader r(archiveFile);
    if (!r.open())
        return fail(r.file.isOpen() ? errorOf(r.a) : r.file.errorString());
    const auto order = entriesOf(archiveFile, error);
    qsizetype left = where.size();
    QByteArray buffer(1 << 20, Qt::Uninitialized);
    while (left > 0) {
        const int at = r.next();
        if (at < 0)
            return fail(QStringLiteral("the archive is damaged or incomplete"));
        const auto it = where.constFind(order.value(at - 1));
        if (it == where.cend())
            continue;
        Work &w = work[it->first];
        const File &f = w.set.files.at(it->second);
        QDir().mkpath(w.dir);
        const QString n = QString::number(it->second);
        QFile out(w.dir + u'/' + n);
        QCryptographicHash h(QCryptographicHash::Sha1);
        qint64 done = 0;
        if (!out.open(QIODevice::WriteOnly))
            return fail(out.errorString());
        for (;;) {
            const la_ssize_t got = archive_read_data(r.a, buffer.data(), size_t(buffer.size()));
            if (got == 0)
                break;
            done += got;
            if (got < 0 || done > f.size)
                return fail(QStringLiteral("the archive is damaged or incomplete"));
            h.addData(QByteArrayView(buffer.constData(), got));
            if (out.write(buffer.constData(), got) != got)
                return fail(out.errorString());
        }
        if (!out.flush())
            return fail(out.errorString());
        if (done != f.size || QString::fromLatin1(h.result().toHex()) != f.sha1)
            return fail(QStringLiteral("the archive is damaged or incomplete"));
        if (f.date > 0)
            out.setFileTime(QDateTime::fromMSecsSinceEpoch(f.date), QFileDevice::FileModificationTime);
        w.files.insert(n, w.set.systemId + u'/' + placeIn(w.set, f.as, w.name));
        where.erase(it);
        --left;
    }
    for (Work &w : work) {
        // What is here goes among the previous versions, or nothing moves.
        const Set here = setAt(index, w.set, w.name);
        if (QString why; !here.files.isEmpty() && !keepVersion(here, &why))
            return fail(QStringLiteral("%1 could not be kept among the previous versions: %2").arg(w.name, why));
        QJsonArray remove;
        const QStringList placed = [&w] {
            QStringList l;
            for (const QJsonValue &v : std::as_const(w.files))
                l << v.toString();
            return l;
        }();
        for (const File &f : here.files) {
            const QString place = w.set.systemId + u'/' + placeIn(here, f.as, w.name);
            if (!placed.contains(place, Qt::CaseInsensitive) && f.as != u"cover.png")
                remove.append(place);
        }
        if (w.set.key.startsWith(kGame)) {
            const QString fp = w.set.key.mid(kGame.size());
            if (!writeWhole(w.dir + QStringLiteral("/owner"), GameIndex::ownerText(fp)))
                return fail(QStringLiteral("could not write in %1").arg(w.dir));
            w.files.insert(QStringLiteral("owner"), w.set.systemId + u'/' + w.name + kOwner);
        }
        const QJsonObject plan{{QStringLiteral("files"), w.files}, {QStringLiteral("remove"), remove}};
        if (!writeWhole(w.dir + QStringLiteral("/plan.json"), QJsonDocument(plan).toJson()))
            return fail(QStringLiteral("could not write in %1").arg(w.dir));
    }
    index.save();
    bool ok = true;
    for (const Work &w : work) {
        ok = runPlan(w.dir) && ok;
        const QString id = w.set.systemId + u'/' + w.name;
        for (const auto &[file, value] : {std::pair{names::File::Titles, w.set.title}, std::pair{names::File::SortAs, w.set.sortName}}) {
            if (QJsonObject all = names::read(file); !value.isEmpty() && !all.contains(id)) {
                all.insert(id, value);
                names::write(file, all);
            }
        }
        if (QJsonObject all = names::read(names::File::Recent); w.set.isGame() && qint64(all.value(id).toDouble()) < w.set.played) {
            all.insert(id, double(w.set.played));
            names::write(names::File::Recent, all);
        }
    }
    QDir().rmdir(incoming());
    if (!ok)
        *error = QStringLiteral("some files are in use: closing the program that uses them is enough, Emuji goes on by itself");
    return ok;
}

bool finishPending()
{
    bool ok = true;
    for (const QFileInfo &fi : QDir(incoming()).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (!QFileInfo::exists(fi.absoluteFilePath() + QStringLiteral("/plan.json"))) {
            QDir(fi.absoluteFilePath()).removeRecursively(); // never began
            continue;
        }
        qCInfo(lcSets) << "Completing a replacement of saves that was cut short";
        ok = runPlan(fi.absoluteFilePath()) && ok;
    }
    QDir().rmdir(incoming());
    return ok;
}

bool keepVersion(Set set, QString *error)
{
    QString why;
    if (set.files.isEmpty())
        return true;
    if (!measure(&set)) {
        if (error)
            *error = QStringLiteral("can't be read");
        return false;
    }
    const QString dir = versionsDir(set.systemId, set.key);
    const QStringList there = QDir(dir).entryList({QStringLiteral("*.zip")}, QDir::Files, QDir::Name | QDir::Reversed);
    if (!there.isEmpty())
        if (const auto last = list(dir + u'/' + there.first(), &why); last && !last->isEmpty() && last->first().hash == set.hash)
            return true;
    if (!pack({set}, newVersionFile(dir), &why)) {
        qCWarning(lcSets) << "No previous version kept of" << set.name << "-" << why;
        if (error)
            *error = why;
        return false;
    }
    prune(dir);
    return true;
}

bool keepPacked(const QString &archiveFile, const Set &set)
{
    const QString dir = versionsDir(set.systemId, set.key);
    QDir().mkpath(dir);
    const QString file = newVersionFile(dir), part = file + QStringLiteral(".part");
    QFile::remove(part);
    if (!QFile::copy(archiveFile, part) || !QFile::rename(part, file)) {
        QFile::remove(part);
        return false;
    }
    prune(dir);
    return true;
}

QList<Version> versions(const QString &systemId, const QString &name, const QString &fingerprint)
{
    QList<Version> out;
    const QString game = fingerprint.isEmpty() ? kName + name : kGame + fingerprint;
    const QString own = shortKey(systemId, game);
    const QDir base(root() + QStringLiteral("/Previous versions/") + systemId);
    for (const QString &dir : base.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
        for (const QFileInfo &fi : QDir(base.filePath(dir)).entryInfoList({QStringLiteral("*.zip")}, QDir::Files)) {
            QString error;
            const auto sets = list(fi.absoluteFilePath(), &error);
            if (!sets || sets->size() != 1)
                continue;
            const Set &s = sets->first();
            // A console's storage: what changed while this game was played,
            // or when nobody was playing (an import, the sync).
            if (dir == own || (!s.isGame() && (s.playedAs.isEmpty() || s.playedAs == game)))
                out.append({fi.absoluteFilePath(), s, fi.lastModified()});
        }
    std::sort(out.begin(), out.end(), [](const Version &a, const Version &b) { return a.file.section(u'/', -1) > b.file.section(u'/', -1); });
    return out;
}

} // namespace emuji::sets
