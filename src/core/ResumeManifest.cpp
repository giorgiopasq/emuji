// SPDX-License-Identifier: GPL-3.0-or-later
#include "ResumeManifest.h"

#include "StateFile.h"
#include "WriteWhole.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#include <QUuid>

#include <chrono>
#include <cstdlib>
#include <functional>
#include <numeric>

namespace emuji::resume {

namespace {

constexpr int kVersion = 1;
constexpr int kMaxDepth = 4;     // .m3u -> .cue -> .bin is depth 2
constexpr qint64 kMaxList = 256 * 1024; // larger "playlists" aren't ours to parse

// A file a list names counts only inside the list's own folder (or below
// it): an absolute path or "../" elsewhere is not part of the game.
bool within(const QDir &dir, const QString &path)
{
    // (":/../x" is one of Qt's own addresses, that cleaned becomes "x".)
    if (!QDir::isAbsolutePath(path) || path.startsWith(u':'))
        return false;
    const QString root = QDir::cleanPath(dir.absolutePath());
    const QString rel = QDir(root).relativeFilePath(path);
    return !rel.isEmpty() && rel != u"." && !QDir::isAbsolutePath(rel) && rel != u".."
        && !rel.startsWith(QLatin1String("../"));
}

QString g_ownLists; // see setOwnLists()

bool isOwnList(const QString &path)
{
    return !g_ownLists.isEmpty() && QDir::cleanPath(QFileInfo(path).absoluteFilePath()).startsWith(g_ownLists + u'/');
}

// Files named inside a .m3u / .cue / .ccd, as absolute paths, confined to
// the list's folder.
QStringList referenced(const QString &path, bool followOwn)
{
    const QFileInfo fi(path);
    const QString ext = fi.suffix().toLower();
    const QDir dir = fi.absoluteDir();
    QStringList out;
    if (ext == u"ccd") {
        // CloneCD: the image and subchannel data share the base name.
        for (const char *s : {".img", ".sub"})
            out << dir.filePath(fi.completeBaseName() + QLatin1String(s));
        return out;
    }
    if (ext != u"m3u" && ext != u"cue")
        return out;
    QFile f(path);
    if (fi.size() > kMaxList || !f.open(QIODevice::ReadOnly | QIODevice::Text))
        return out;
    static const QRegularExpression fileRe(QStringLiteral(R"re(^\s*FILE\s+(?:"([^"]+)"|(\S+))\s+\S+\s*$)re"),
                                           QRegularExpression::CaseInsensitiveOption);
    while (!f.atEnd()) {
        const QString line = QString::fromUtf8(f.readLine()).trimmed();
        if (ext == u"m3u") {
            if (line.isEmpty() || line.startsWith(u'#'))
                continue;
            const QString file = QDir::cleanPath(dir.absoluteFilePath(line.section(u'|', 0, 0)));
            if (within(dir, file) || (followOwn && isOwnList(path)))
                out << file;
        } else if (const auto m = fileRe.match(line); m.hasMatch()) {
            const QString name = m.captured(1).isEmpty() ? m.captured(2) : m.captured(1);
            const QString file = QDir::cleanPath(dir.absoluteFilePath(name));
            if (within(dir, file))
                out << file;
        }
    }
    return out;
}

void collect(const QString &path, int depth, QStringList &out, QSet<QString> &seen, bool followOwn)
{
    const QString clean = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    if (seen.contains(clean))
        return;
    seen.insert(clean);
    out << clean;
    // Subchannel data next to a disc image changes how it plays (LibCrypt).
    const QFileInfo fi(clean);
    for (const char *s : {".sbi", ".sub", ".SBI", ".SUB"}) {
        const QString side = fi.absoluteDir().filePath(fi.completeBaseName() + QLatin1String(s));
        if (side != clean && QFileInfo::exists(side) && !seen.contains(side)) {
            seen.insert(side);
            out << side;
        }
    }
    if (depth >= kMaxDepth)
        return;
    for (const QString &r : referenced(clean, followOwn))
        collect(r, depth + 1, out, seen, followOwn);
}

QStringList filesOf(const QString &launched, bool followOwn)
{
    QStringList out;
    QSet<QString> seen;
    collect(launched, 0, out, seen, followOwn);
    return out;
}

// The content of a file in short: all of it up to 64 MB, else its size and
// sixteen pieces of it, spread from start to end. Tells a copy from another
// dump or a re-made image without reading gigabytes; a patch of a few bytes
// in the middle of a large image, with the same size, can escape it.
// `go`: called after every megabyte; false stops there.
QString shortPrint(const QString &path, const std::function<bool()> &go = {})
{
    constexpr qint64 whole = 64LL << 20, piece = 1LL << 20;
    constexpr int pieces = 16;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const qint64 size = f.size();
    QCryptographicHash hash(QCryptographicHash::Sha1);
    if (size <= whole) {
        for (;;) {
            const QByteArray data = f.read(piece);
            if (data.isEmpty())
                break;
            hash.addData(data);
            if (go && !go())
                return {};
        }
        if (f.error() != QFile::NoError || f.pos() != size)
            return {};
        return QString::fromLatin1(hash.result().toHex());
    }
    hash.addData(QByteArray::number(size));
    for (int i = 0; i < pieces; ++i) {
        if (!f.seek((size - piece) / (pieces - 1) * i))
            return {};
        const QByteArray data = f.read(piece);
        if (data.size() != piece)
            return {};
        hash.addData(data);
        if (go && !go())
            return {};
    }
    return QStringLiteral("p:") + QString::fromLatin1(hash.result().toHex());
}

// A list of Emuji's own names its discs by their full path, and is itself in
// Emuji's data: for it the discs go by name alone, and the list is left out.
// The same game in a folder moved, or on another computer, is the same.
struct GameFile {
    QString name, path;
    qint64 size, mtime;
};
QList<GameFile> filesNow(const QString &launched)
{
    const QDir base = QFileInfo(launched).absoluteDir();
    const bool own = isOwnList(launched);
    QList<GameFile> files;
    for (const QString &f : filesOf(launched, true)) {
        if (own && isOwnList(f))
            continue;
        const QFileInfo fi(f);
        // A missing file is recorded too: if it appears later, the game changed.
        files.append({own ? fi.fileName() : base.relativeFilePath(f), f, fi.exists() ? fi.size() : -1,
                      fi.exists() ? fi.lastModified().toMSecsSinceEpoch() : -1});
    }
    return files;
}

// Whether the files noted in a manifest are those the game has now.
bool sameFiles(const QJsonArray &noted, const QString &launched)
{
    const bool own = isOwnList(launched);
    QList<QJsonObject> before;
    for (const QJsonValue &v : noted) {
        QJsonObject o = v.toObject();
        const QString path = o.value(QStringLiteral("path")).toString();
        // Until 0.38.0 the list was there too, with the way from it to the
        // discs; until 0.37.1 the list alone.
        if (own && !path.contains(u'/') && path.endsWith(u".m3u", Qt::CaseInsensitive))
            continue;
        if (own)
            o.insert(QStringLiteral("path"), path.section(u'/', -1));
        before.append(o);
    }
    if (own && before.isEmpty())
        return true; // from 0.37.1 or before: those resume points still count
    const QList<GameFile> now = filesNow(launched);
    if (now.size() != before.size())
        return false;
    for (qsizetype i = 0; i < now.size(); ++i) {
        const QJsonObject &o = before.at(i);
        const GameFile &f = now.at(i);
        if (f.size != qint64(o.value(QStringLiteral("size")).toDouble()))
            return false;
        // The date to two seconds: FAT, and programs that copy or synchronise,
        // don't keep the rest.
        const bool sameDate = std::abs(f.mtime - qint64(o.value(QStringLiteral("mtime")).toDouble())) <= 2000;
        if (sameDate && o.value(QStringLiteral("path")).toString() == f.name)
            continue;
        // Copied without its date, or renamed: the same if the content is.
        const QString print = o.value(QStringLiteral("print")).toString();
        if (f.size < 0 || print.isEmpty() || print != shortPrint(f.path))
            return false;
    }
    return true;
}

// The resume point's manifest: in the state itself, or (from before 0.37.3)
// in the file beside it.
QJsonObject manifestOf(const QString &stateDir)
{
    const QJsonObject note = state::note(statePath(stateDir));
    if (!note.isEmpty())
        return note.value(QStringLiteral("manifest")).toObject();
    if (state::damaged(statePath(stateDir)))
        return {};
    QFile f(manifestPath(stateDir));
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}

} // namespace

QJsonObject noteFor(const QString &core, const QByteArray &manifest, int disc)
{
    QJsonObject note{{QStringLiteral("core"), core}};
    if (!manifest.isEmpty())
        note.insert(QStringLiteral("manifest"), QJsonDocument::fromJson(manifest).object());
    if (disc >= 0)
        note.insert(QStringLiteral("disc"), disc);
    return note;
}

QString coreTag(const QString &name, const QString &version, const QString &commit)
{
    const QString tag = (name + u' ' + version).trimmed();
    const QString known = commit.left(7).toLower();
    static const QRegularExpression hash(QStringLiteral(R"((?<![0-9A-Za-z])(?=[0-9a-f]*[0-9])[0-9a-f]{7,40}(?![0-9A-Za-z]))"));
    if (known.size() < 7 || hash.match(version).hasMatch())
        return tag;
    return tag + u' ' + known;
}

bool sameCore(const QString &made, const QString &now)
{
    static const QRegularExpression added(QStringLiteral("^ [0-9a-f]{7}$"));
    auto isPlusCommit = [](const QString &longer, const QString &shorter) {
        return longer.startsWith(shorter) && added.match(longer.mid(shorter.size())).hasMatch();
    };
    return made == now || isPlusCommit(now, made) || isPlusCommit(made, now);
}

QStringList gameFiles(const QString &launched)
{
    return filesOf(launched, true);
}

Prints::Prints(const QString &launched, const QString &stateDir, int delayMs, int pauseMs)
{
    const bool own = isOwnList(launched);
    QHash<QString, QJsonObject> noted;
    const QJsonArray before = manifestOf(stateDir).value(QStringLiteral("files")).toArray();
    for (const QJsonValue &v : before) {
        const QString path = v.toObject().value(QStringLiteral("path")).toString();
        noted.insert(own ? path.section(u'/', -1) : path, v.toObject());
    }
    QList<GameFile> toRead;
    for (const GameFile &f : filesNow(launched)) {
        const QJsonObject o = noted.value(f.name);
        const QString print = o.value(QStringLiteral("print")).toString();
        if (!print.isEmpty() && f.size == qint64(o.value(QStringLiteral("size")).toDouble())
            && std::abs(f.mtime - qint64(o.value(QStringLiteral("mtime")).toDouble())) <= 2000)
            m_known.insert(f.path, {f.size, f.mtime, print});
        else if (f.size >= 0)
            toRead.append(f);
    }
    if (toRead.isEmpty())
        return;
    // A cartridge is read in a moment: at once, for short sessions too.
    const qint64 all = std::accumulate(toRead.cbegin(), toRead.cend(), qint64(0), [](qint64 n, const GameFile &f) { return n + f.size; });
    if (all <= (64LL << 20)) {
        delayMs = 0;
        pauseMs = 0;
    }
    m_thread = std::thread([this, toRead, delayMs, pauseMs] {
        if (!pause(delayMs))
            return;
        for (const GameFile &f : toRead) {
            const QString print = shortPrint(f.path, [this, pauseMs] { return pause(pauseMs); });
            const std::lock_guard lock(m_mutex);
            if (m_stop)
                return;
            if (!print.isEmpty())
                m_known.insert(f.path, {f.size, f.mtime, print});
        }
    });
}

Prints::~Prints()
{
    {
        const std::lock_guard lock(m_mutex);
        m_stop = true;
    }
    m_wake.notify_all();
    if (m_thread.joinable())
        m_thread.join();
}

bool Prints::pause(int ms)
{
    std::unique_lock lock(m_mutex);
    return !m_wake.wait_for(lock, std::chrono::milliseconds(ms), [this] { return m_stop; });
}

QString Prints::of(const QString &path, qint64 size, qint64 mtime) const
{
    const std::lock_guard lock(m_mutex);
    const auto known = m_known.constFind(path);
    return known != m_known.cend() && known->size == size && known->mtime == mtime ? known->print : QString();
}

void Prints::wait()
{
    if (m_thread.joinable())
        m_thread.join();
}

QByteArray build(const QString &launched, const QString &core, const Prints *prints)
{
    QJsonObject root;
    root.insert(QStringLiteral("version"), kVersion);
    if (!core.isEmpty())
        root.insert(QStringLiteral("core"), core);
    QJsonArray files;
    for (const GameFile &f : filesNow(launched)) {
        QJsonObject o{{QStringLiteral("path"), f.name}, {QStringLiteral("size"), double(f.size)}, {QStringLiteral("mtime"), double(f.mtime)}};
        if (const QString print = prints ? prints->of(f.path, f.size, f.mtime) : shortPrint(f.path); !print.isEmpty())
            o.insert(QStringLiteral("print"), print);
        files.append(o);
    }
    root.insert(QStringLiteral("files"), files);
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

Status check(const QString &stateDir, const QString &launched, const QString &core)
{
    if (!QFileInfo::exists(statePath(stateDir)))
        return Status::None;
    const QJsonObject root = manifestOf(stateDir);
    if (root.value(QStringLiteral("version")).toInt() != kVersion)
        return Status::Changed;
    if (!sameFiles(root.value(QStringLiteral("files")).toArray(), launched))
        return Status::Changed;
    // Older resume points don't say which emulator made them: still used.
    const QString made = root.value(QStringLiteral("core")).toString();
    if (!core.isEmpty() && !made.isEmpty() && !sameCore(made, core))
        return Status::OtherCore;
    return Status::Valid;
}

QString madeBy(const QString &stateDir, const QString &name)
{
    const QString file = QDir(stateDir).filePath(name + QStringLiteral(".state"));
    const QJsonObject note = state::note(file);
    if (!note.isEmpty() || state::damaged(file))
        return note.value(QStringLiteral("core")).toString();
    // From before 0.37.3: beside it.
    if (name == u"auto")
        return manifestOf(stateDir).value(QStringLiteral("core")).toString();
    QFile f(QDir(stateDir).filePath(name + QStringLiteral(".core")));
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).trimmed() : QString();
}

bool setAside(const QString &stateDir, const QString &name, const QString &title)
{
    const QDir dir(stateDir);
    const QString to = dir.filePath(name);
    if (!isPlainName(name) || QFileInfo::exists(to + QStringLiteral(".state")))
        return false;
    // What says what it is goes first; the state, whole, last.
    const QString made = madeBy(stateDir, QStringLiteral("auto"));
    const bool noted = !state::note(statePath(stateDir)).isEmpty();
    writeWhole(to + QStringLiteral(".json"), QJsonDocument(QJsonObject{{QStringLiteral("title"), title}}).toJson());
    if (!noted && !made.isEmpty() && !writeWhole(to + QStringLiteral(".core"), made.toUtf8()))
        return false;
    const QString picture = dir.filePath(QStringLiteral("auto.png"));
    if (QFileInfo::exists(picture))
        QFile::copy(picture, to + QStringLiteral(".png"));
    if (!QFile::rename(statePath(stateDir), to + QStringLiteral(".state"))) {
        for (const char *beside : {".json", ".core", ".png"})
            QFile::remove(to + QLatin1String(beside));
        return false;
    }
    QFile::remove(picture);
    QFile::remove(manifestPath(stateDir));
    return true;
}

QString newStateName(const char *prefix)
{
    return QLatin1String(prefix) + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss-"))
           + QUuid::createUuid().toString(QUuid::Id128).left(12);
}

QString slotName(int slot)
{
    return slot < 0 ? QStringLiteral("auto") : QStringLiteral("slot%1").arg(slot);
}

QString keepForGood(const QString &stateDir, const QString &name)
{
    const QString kept = newStateName("resume-");
    if (name == u"auto") {
        const QString date = QLocale().toString(QFileInfo(statePath(stateDir)).lastModified(), QLocale::ShortFormat);
        return setAside(stateDir, kept, QCoreApplication::translate("emuji::Host", "Resume point of %1").arg(date)) ? kept : QString();
    }
    if (!name.startsWith(u"before-") || !isPlainName(name))
        return {};
    // The state last: until then it is still the one before.
    const QString from = QDir(stateDir).filePath(name), to = QDir(stateDir).filePath(kept);
    const QStringList beside{QStringLiteral(".json"), QStringLiteral(".core"), QStringLiteral(".png")};
    for (const QString &ending : beside)
        if (QFileInfo::exists(from + ending))
            QFile::copy(from + ending, to + ending);
    const bool ok = QFile::rename(from + QStringLiteral(".state"), to + QStringLiteral(".state"));
    for (const QString &ending : beside)
        QFile::remove((ok ? from : to) + ending);
    return ok ? kept : QString();
}

void setOwnLists(const QString &dir)
{
    g_ownLists = QDir::cleanPath(dir);
}

bool isPlainName(const QString &name)
{
    return !name.isEmpty() && name.size() <= 200 && name != u"." && name != u".."
           && !name.contains(u'/') && !name.contains(u'\\') && !name.contains(QChar(0));
}

QString statePath(const QString &stateDir)
{
    return QDir(stateDir).filePath(QStringLiteral("auto.state"));
}

QString manifestPath(const QString &stateDir)
{
    return QDir(stateDir).filePath(QStringLiteral("auto.manifest"));
}

} // namespace emuji::resume
