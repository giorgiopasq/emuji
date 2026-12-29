// SPDX-License-Identifier: GPL-3.0-or-later
#include "SaveKeeper.h"

#include "SecretStore.h"
#include "core/Background.h"
#include "core/SavesLock.h"
#include "core/SystemCatalog.h"
#include "library/GameIdentity.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QLocale>
#include <QLoggingCategory>
#include <QPointer>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>

Q_LOGGING_CATEGORY(lcKeeper, "emuji.keeper", QtInfoMsg)

namespace emuji {

static const QString kUrl = QStringLiteral("sync/address"), kUser = QStringLiteral("sync/user"), kOn = QStringLiteral("sync/on");
static constexpr int kBeforeGame = 12000; // ms: then it is played with what is here

static QString account(const QString &user, const QString &address) { return user + QStringLiteral(" ") + address; }

SaveKeeper::SaveKeeper(QObject *parent)
    : QObject(parent)
{
    if (saves::claim(Paths::dataRoot()))
        later([] {
            sets::finishPending();
            return std::function<void()>();
        });
}

void SaveKeeper::later(Job job, bool visible, bool first)
{
    if (first)
        m_jobs.prepend({std::move(job), visible});
    else
        m_jobs.append({std::move(job), visible});
    if (visible && !m_busy) {
        m_busy = true;
        Q_EMIT busyChanged();
    }
    next();
}

void SaveKeeper::next()
{
    if (m_working || m_playing)
        return;
    if (m_jobs.isEmpty()) {
        if (std::exchange(m_busy, false))
            Q_EMIT busyChanged();
        return;
    }
    const Waiting w = m_jobs.takeFirst();
    m_working = true;
    m_stop = false;
    Q_EMIT workingChanged();
    QPointer<SaveKeeper> self(this);
    background::run([self, job = w.job] {
        const auto then = job();
        QMetaObject::invokeMethod(qApp, [self, then] {
            if (!self)
                return;
            self->m_working = false;
            Q_EMIT self->workingChanged();
            if (then)
                then();
            self->next();
        }, Qt::QueuedConnection);
    });
}

// --- export and import ---------------------------------------------------------

QUrl SaveKeeper::suggestedExport() const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    return QUrl::fromLocalFile(dir + QStringLiteral("/Emuji saves ") + QDate::currentDate().toString(Qt::ISODate) + QStringLiteral(".zip"));
}

void SaveKeeper::exportTo(const QUrl &url)
{
    QString file = url.toLocalFile();
    if (file.isEmpty() || m_playing)
        return;
    if (QFileInfo(file).suffix().compare(u"zip", Qt::CaseInsensitive) != 0)
        file += QStringLiteral(".zip");
    later([this, file] {
        const QList<sets::Set> all = sets::all();
        QString error;
        const bool ok = !all.isEmpty() && sets::pack(all, file, &error);
        const qsizetype n = all.size();
        if (!ok)
            qCWarning(lcKeeper) << "Export failed:" << error;
        return std::function<void()>([this, ok, n, file] {
            Q_EMIT notice(n == 0 ? tr("There are no saves to export yet.")
                          : ok   ? tr("Saves exported to %1").arg(QDir::toNativeSeparators(file))
                                 : tr("The saves could not be exported. Check that the folder can be written and that there is enough space."));
        });
    }, true);
}

void SaveKeeper::inspect(const QUrl &url)
{
    if (m_playing)
        return;
    const QString file = url.toLocalFile();
    later([this, file] {
        QString error;
        const auto inside = sets::list(file, &error);
        QList<sets::Meeting> meetings;
        QList<bool> newer;
        int fresh = 0, same = 0;
        QStringList different;
        if (inside)
            for (const sets::Set &s : *inside) {
                const sets::Local l = sets::meet(s);
                meetings << l.meeting;
                newer << (s.saved() > l.set.saved());
                fresh += l.meeting == sets::Meeting::New;
                same += l.meeting == sets::Meeting::Same;
                if (l.meeting == sets::Meeting::Different)
                    different << (s.title.isEmpty() ? s.name : s.title);
            }
        else
            qCWarning(lcKeeper) << "Import:" << file << error;
        return std::function<void()>([=, this] {
            m_archive = file;
            m_inside = inside.value_or(QList<sets::Set>());
            m_meetings = meetings;
            m_newer = newer;
            Q_EMIT inspected(inside.has_value(), inside ? QString() : tr("This file isn't an export of Emuji's saves, or it is damaged."), fresh, same, different);
        });
    }, true);
}

void SaveKeeper::importInspected(const QString &different)
{
    if (m_playing)
        return;
    QList<sets::Set> wanted;
    for (qsizetype i = 0; i < m_inside.size(); ++i)
        if (m_meetings.at(i) == sets::Meeting::New
            || (m_meetings.at(i) == sets::Meeting::Different && (different == u"theirs" || (different == u"newest" && m_newer.at(i)))))
            wanted << m_inside.at(i);
    if (!saves::claim(Paths::dataRoot())) {
        Q_EMIT notice(tr("Another Emuji is open and is using the same saves. Close it, then try again."));
        return;
    }
    later([this, wanted, file = m_archive] {
        QString error;
        const bool ok = wanted.isEmpty() || sets::restore(file, wanted, &error);
        if (!ok)
            qCWarning(lcKeeper) << "Import failed:" << error;
        const int n = int(wanted.size());
        return std::function<void()>([this, ok, n] {
            Q_EMIT savesChanged();
            Q_EMIT notice(ok ? tr("%n save(s) imported", "", n) : tr("The saves could not be imported: what was here is as it was."));
            if (ok && n > 0 && syncOn())
                syncNow();
        });
    }, true);
}

// --- previous versions -----------------------------------------------------------

static QString fingerprintOf(const QString &systemId, const QString &gameId, const QString &path)
{
    const GameIndex index(Paths::dataRoot());
    if (const QString its = index.owner(systemId, gameId); !its.isEmpty())
        return its;
    for (auto it = index.records().cbegin(); it != index.records().cend(); ++it)
        if (it->systemId == systemId && it->name == gameId)
            return it.key();
    return knownFingerprint(path);
}

QVariantList SaveKeeper::versions(const QString &systemId, const QString &gameId, const QString &gamePath) const
{
    QVariantList out;
    for (const sets::Version &v : sets::versions(systemId, gameId, fingerprintOf(systemId, gameId, gamePath)))
        out << QVariantMap{{QStringLiteral("file"), v.file},
                           {QStringLiteral("date"), QLocale().toString(QDateTime::fromMSecsSinceEpoch(v.set.saved()), QLocale::ShortFormat)},
                           {QStringLiteral("name"), v.set.isGame() ? QString() : v.set.name},
                           {QStringLiteral("size"), QLocale().formattedDataSize(v.set.size())},
                           {QStringLiteral("computer"), v.set.computer}};
    return out;
}

void SaveKeeper::goBack(const QString &version)
{
    if (m_playing)
        return;
    if (!saves::claim(Paths::dataRoot())) {
        Q_EMIT notice(tr("Another Emuji is open and is using the same saves. Close it, then try again."));
        return;
    }
    later([this, version] {
        QString error;
        const auto inside = sets::list(version, &error);
        const bool ok = inside && sets::restore(version, *inside, &error);
        if (!ok)
            qCWarning(lcKeeper) << "Previous version not restored:" << error;
        return std::function<void()>([this, ok] {
            Q_EMIT savesChanged();
            Q_EMIT notice(ok ? tr("Done. The saves that were here are among the previous versions.")
                             : tr("This version could not be restored: your saves are as they were."));
            if (ok && syncOn())
                syncNow();
        });
    }, true);
}

// --- sync ---------------------------------------------------------------------------

bool SaveKeeper::syncOn() const { return QSettings().value(kOn, false).toBool(); }
QString SaveKeeper::syncAddress() const { return QSettings().value(kUrl).toString(); }
QString SaveKeeper::syncUser() const { return QSettings().value(kUser).toString(); }

QUrl SaveKeeper::folderUrl() const
{
    QUrl url(syncAddress());
    QString path = url.path();
    while (path.endsWith(u'/'))
        path.chop(1);
    url.setPath(path + QStringLiteral("/Emuji"));
    return url;
}

QString SaveKeeper::explain(WebDav::Error error, int code)
{
    switch (error) {
    case WebDav::Error::None:
    case WebDav::Error::Stopped: return {};
    case WebDav::Error::Offline: return tr("The server doesn't answer. Check the address and the connection.");
    case WebDav::Error::Refused: return tr("The server doesn't accept this user name and password. Some services want a password made for apps.");
    case WebDav::Error::NotDav: return tr("There is no WebDAV folder at this address. In Nextcloud, copy it from the settings of Files: the name in it can be different from your email. For the others, your service's help pages say which one to use.");
    case WebDav::Error::Unsafe: return tr("This connection isn't safe: the address must start with https:// and the server's certificate must be valid.");
    case WebDav::Error::Moved: return tr("The server sends to another address. Use that one: your service's help pages say which it is.");
    case WebDav::Error::Full: return tr("There is no space left on the server.");
    case WebDav::Error::Other: break;
    }
    return code != 0 ? tr("The server answered with error %1.").arg(code) : tr("The server answered with an error.");
}

// Never "they are safe here" for what was to come from the server: here there
// may be older ones, or none.
QString SaveKeeper::explain(const sync::Outcome &o)
{
    if (!o.ok())
        return explain(o.error, o.code);
    if (o.notSent == 0 && o.notReceived == 0)
        return {};
    const QString what = o.notReceived == 0 ? tr("Your latest saves are on this computer, but didn't reach the server.")
                         : o.notSent == 0   ? tr("The latest saves could not be taken from the server: those on this computer may be older, or missing.")
                                            : tr("Sync is not complete: some saves may not be up to date, here or on the other computers.");
    return (o.code != 0 ? what + u' ' + explain(WebDav::Error::Other, o.code) : what) + u' ' + tr("Emuji will try again.");
}

void SaveKeeper::sync(const sync::Scope &scope, int deadline, const std::function<void(const sync::Outcome &)> &done, bool first)
{
    if (m_password.isNull()) {
        // The store may ask the user to open it: not from here.
        const QString who = account(syncUser(), syncAddress());
        later([this, who, scope, deadline, done] {
            secret::Where where = secret::Where::None;
            QString password = secret::load(who, &where);
            return std::function<void()>([this, password, where, scope, deadline, done] {
                m_password = password.isNull() ? QStringLiteral("") : password;
                m_inFile = where == secret::Where::File;
                sync(scope, deadline, done, true);
            });
        }, false, first);
        return;
    }
    const QUrl folder = folderUrl();
    const QString user = syncUser(), password = m_password;
    later([this, folder, user, password, scope, deadline, done] {
        QMetaObject::invokeMethod(qApp, [self = QPointer<SaveKeeper>(this)] {
            if (self) {
                self->m_syncing = true;
                Q_EMIT self->syncChanged();
            }
        }, Qt::QueuedConnection);
        WebDav server(folder, user, password, &m_stop);
        server.setDeadline(deadline);
        sync::Memory memory(folder.toString() + u'\n' + user + u'\n' + QDir(Paths::dataRoot()).absolutePath());
        const sync::Outcome o = sync::run(server, memory, scope, &m_stop);
        return std::function<void()>([this, o, done] {
            m_syncing = false;
            if (!o.ok())
                qCWarning(lcKeeper) << "Sync:" << int(o.error) << o.detail;
            for (const QString &p : o.problems)
                qCWarning(lcKeeper) << "Sync:" << p;
            if (o.received > 0)
                Q_EMIT savesChanged();
            if (o.ok() && !o.conflicts.isEmpty())
                m_status = tr("%n game(s) went on differently on two computers: Emuji asks which saves to use when you play them.", "", int(o.conflicts.size()));
            else if (o.ok() && o.problems.isEmpty())
                m_status = tr("Synced at %1").arg(QLocale().toString(QTime::currentTime(), QLocale::ShortFormat));
            else if (!o.ok() && o.error != WebDav::Error::Stopped)
                m_status = explain(o.error, o.code);
            else if (o.ok() && !explain(o).isEmpty())
                m_status = explain(o);
            else if (o.ok())
                m_status = tr("Some saves could not be synced: it will be tried again.");
            Q_EMIT syncChanged();
            done(o);
        });
    }, false, first);
}

void SaveKeeper::report(const sync::Outcome &o, bool quiet)
{
    const QString why = explain(o);
    if (why.isEmpty()) {
        m_told = false;
        return;
    }
    if (o.error == WebDav::Error::Stopped || (quiet && m_told))
        return;
    m_told = true;
    Q_EMIT notice(o.ok() ? why : tr("Saves not synced. %1").arg(why));
}

void SaveKeeper::lookForStore()
{
    if (syncOn())
        return;
    later([this] {
        const bool there = secret::storeThere();
        return std::function<void()>([this, there] {
            m_noStore = !there;
            Q_EMIT syncChanged();
        });
    });
}

void SaveKeeper::connectTo(const QString &typed, const QString &user, const QString &password)
{
    QString address = typed.trimmed();
    if (!address.contains(u"://"))
        address.prepend(QStringLiteral("https://"));
    QUrl url(address, QUrl::StrictMode);
    if (!url.isValid())
        url = QUrl(address);
    if (url.scheme() == u"davs" || url.scheme() == u"webdavs")
        url.setScheme(QStringLiteral("https"));
    else if (url.scheme() == u"dav" || url.scheme() == u"webdav")
        url.setScheme(QStringLiteral("http"));
    url.setUserInfo(QString());
    if (!WebDav::acceptable(url)) {
        Q_EMIT connected(false, explain(WebDav::Error::Unsafe));
        return;
    }
    later([this, url, user, password, known = m_noStore] {
        // The folder the user gave has to be there; Emuji's is made in it.
        WebDav given(url, user, password);
        given.setDeadline(30000);
        QHash<QString, WebDav::Entry> files;
        const bool ok = given.list(&files, false);
        const auto error = given.error();
        const int code = given.code();
        if (!ok)
            qCWarning(lcKeeper) << "WebDAV:" << int(error) << given.detail();
        const auto where = ok ? secret::save(account(user, url.toString()), password, known) : secret::Where::None;
        return std::function<void()>([=, this] {
            if (!ok) {
                Q_EMIT connected(false, explain(error, code));
                return;
            }
            if (where == secret::Where::None) {
                // Nothing in a file before the user knows: the page says it
                // now, and connecting again is the answer.
                m_noStore = true;
                Q_EMIT syncChanged();
                Q_EMIT connected(false, tr("The system's password store didn't take the password. Unlock it and try again, or connect to keep it in a file as written here."));
                return;
            }
            QSettings s;
            s.setValue(kUrl, url.toString());
            s.setValue(kUser, user);
            s.setValue(kOn, true);
            m_password = password.isNull() ? QStringLiteral("") : password;
            m_inFile = where == secret::Where::File;
            m_status.clear();
            m_told = false;
            Q_EMIT syncChanged();
            Q_EMIT connected(true, {});
            syncNow();
        });
    });
}

void SaveKeeper::disconnectSync()
{
    m_stop = true;
    m_again = false;
    const QString who = account(syncUser(), syncAddress());
    QSettings s;
    s.remove(QStringLiteral("sync"));
    m_password = QString();
    m_status.clear();
    Q_EMIT syncChanged();
    later([who] {
        secret::forget(who);
        sync::Memory::forgetAll();
        return std::function<void()>();
    });
}

void SaveKeeper::syncNow()
{
    if (!syncOn() || m_playing || m_syncing)
        return;
    if (!saves::claim(Paths::dataRoot()))
        return;
    m_again = false;
    sync({}, 0, [this](const sync::Outcome &o) {
        if (o.error == WebDav::Error::Stopped)
            m_again = syncOn();
        report(o, true);
    });
}

// Once for each request: an answer that comes when the game has been started
// without it says nothing more.
void SaveKeeper::answer(int request)
{
    if (request != m_request)
        return;
    ++m_request;
    Q_EMIT ready(std::exchange(m_context, {}));
}

void SaveKeeper::beforeGame(const QString &systemId, const QString &gameId, const QString &gamePath, const QString &context)
{
    if (!syncOn() || m_playing || systemId.isEmpty() || !saves::claim(Paths::dataRoot())) {
        Q_EMIT ready(context);
        return;
    }
    m_stop = true; // whatever is going on in the background gives way
    m_again = m_again || m_syncing;
    m_scope = {systemId, gameId, fingerprintOf(systemId, gameId, gamePath), sync::Choice::Ask};
    m_context = context;
    const int request = ++m_request;
    sync(m_scope, kBeforeGame, [this, request](const sync::Outcome &o) {
        if (request != m_request)
            return;
        if (!o.conflicts.isEmpty()) {
            const sync::Conflict &c = o.conflicts.first();
            ++m_request; // the user may take their time
            Q_EMIT conflict(c.here.title.isEmpty() ? c.here.name : c.here.title, double(c.here.saved()), double(c.there.saved()), c.there.computer);
            return;
        }
        report(o, true);
        answer(request);
    }, true);
    // The wait in the queue too has an end.
    QTimer::singleShot(kBeforeGame + 3000, this, [this, request] {
        if (request != m_request)
            return;
        qCWarning(lcKeeper) << "Sync before the game: too long, played with the saves of here";
        m_stop = true;
        answer(request);
    });
}

void SaveKeeper::resolve(const QString &choice)
{
    m_scope.choice = choice == u"there" ? sync::Choice::There : sync::Choice::Here;
    const int request = ++m_request;
    sync(m_scope, 0, [this, request](const sync::Outcome &o) {
        report(o, false);
        answer(request);
    }, true);
}

bool SaveKeeper::hold()
{
    m_playing = true;
    m_stop = true;
    QElapsedTimer t;
    t.start();
    while (m_working && t.elapsed() < 10000)
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents | QEventLoop::WaitForMoreEvents, 50);
    m_started = QDateTime::currentMSecsSinceEpoch();
    return !m_working;
}

void SaveKeeper::release()
{
    m_playing = false;
    next();
}

void SaveKeeper::gameEnded(const QString &systemId, const QString &gameId, bool another)
{
    m_playing = another;
    const QString fp = systemId.isEmpty() ? QString() : fingerprintOf(systemId, gameId, {});
    const qint64 since = m_started - 2000; // (some disks count by two seconds)
    if (another)
        m_started = QDateTime::currentMSecsSinceEpoch();
    if (systemId.isEmpty()) {
        next();
        return;
    }
    // A previous version of what this game has changed.
    later([systemId, gameId, fp, since] {
        for (sets::Set s : sets::all(systemId)) {
            if (s.isGame() ? s.name != gameId : s.saved() < since)
                continue;
            if (!s.isGame())
                s.playedAs = fp.isEmpty() ? QStringLiteral("name:") + gameId : QStringLiteral("game:") + fp;
            sets::keepVersion(s);
        }
        return std::function<void()>();
    });
    if (syncOn() && !fp.isEmpty())
        sync({systemId, gameId, fp, sync::Choice::Ask}, 0, [this](const sync::Outcome &o) {
            m_again = m_again || (syncOn() && o.error == WebDav::Error::Stopped); // another game came first
            report(o, true);
            if (m_again && o.ok() && !m_playing)
                syncNow();
        });
}

void SaveKeeper::finish(int ms)
{
    QElapsedTimer t;
    t.start();
    while (m_working && t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 100);
    m_jobs.clear();
    m_stop = true;
}

} // namespace emuji
