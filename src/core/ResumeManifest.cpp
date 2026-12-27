// SPDX-License-Identifier: GPL-3.0-or-later
#include "ResumeManifest.h"

#include "StateFile.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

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

// A list of Emuji's own names its discs by their full path, and is itself in
// Emuji's data: for it the discs go by name alone, and the list is left out.
// The same game in a folder moved, or on another computer, is the same.
QJsonArray describe(const QString &launched)
{
    const QDir base = QFileInfo(launched).absoluteDir();
    const bool own = isOwnList(launched);
    QJsonArray files;
    for (const QString &f : filesOf(launched, true)) {
        if (own && isOwnList(f))
            continue;
        const QFileInfo fi(f);
        QJsonObject o;
        o.insert(QStringLiteral("path"), own ? fi.fileName() : base.relativeFilePath(f));
        // A missing file is recorded too: if it appears later, the game changed.
        o.insert(QStringLiteral("size"), fi.exists() ? double(fi.size()) : -1.0);
        o.insert(QStringLiteral("mtime"), fi.exists() ? double(fi.lastModified().toMSecsSinceEpoch()) : -1.0);
        files.append(o);
    }
    return files;
}

// Whether the files noted in a manifest are those the game has now.
bool sameFiles(const QJsonArray &noted, const QString &launched)
{
    if (!isOwnList(launched))
        return noted == describe(launched);
    // Until 0.38.0 the list was there too, with the way from it to the discs;
    // until 0.37.1 the list alone: those resume points still count.
    QJsonArray discs;
    for (const QJsonValue &v : noted) {
        QJsonObject o = v.toObject();
        const QString path = o.value(QStringLiteral("path")).toString();
        if (!path.contains(u'/') && path.endsWith(u".m3u", Qt::CaseInsensitive))
            continue;
        o.insert(QStringLiteral("path"), path.section(u'/', -1));
        discs.append(o);
    }
    return discs.isEmpty() || discs == describe(launched);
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

QByteArray build(const QString &launched, const QString &core)
{
    QJsonObject root;
    root.insert(QStringLiteral("version"), kVersion);
    if (!core.isEmpty())
        root.insert(QStringLiteral("core"), core);
    root.insert(QStringLiteral("files"), describe(launched));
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
