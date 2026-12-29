// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - what the interface asks about saves: export, import, previous
// versions, sync. One thing at a time, on a thread of its own; a game that is
// about to start comes before everything else.
#pragma once

#include "SaveSets.h"
#include "SyncEngine.h"

#include <QObject>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <atomic>
#include <functional>

namespace emuji {

class SaveKeeper : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("One, made by the app")

    // The user is waiting for it (export, import, going back).
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(bool syncOn READ syncOn NOTIFY syncChanged)
    Q_PROPERTY(bool syncing READ syncing NOTIFY syncChanged)
    Q_PROPERTY(QString syncAddress READ syncAddress NOTIFY syncChanged)
    Q_PROPERTY(QString syncUser READ syncUser NOTIFY syncChanged)
    Q_PROPERTY(QString syncStatus READ syncStatus NOTIFY syncChanged)
    Q_PROPERTY(bool passwordInFile READ passwordInFile NOTIFY syncChanged)
    // There is no password store here: said before a password is typed.
    Q_PROPERTY(bool noStore READ noStore NOTIFY syncChanged)

public:
    explicit SaveKeeper(QObject *parent = nullptr);

    bool busy() const { return m_busy; }
    // Saves are being read or put in place: nobody else moves them.
    bool working() const { return m_working; }

    Q_INVOKABLE QUrl suggestedExport() const;
    Q_INVOKABLE void exportTo(const QUrl &file);
    // Looks into an archive; answered by inspected().
    Q_INVOKABLE void inspect(const QUrl &file);
    // Then: those that aren't here, and of those that are different the ones
    // of the file ("theirs") or, for each, the one played last ("newest").
    Q_INVOKABLE void importInspected(const QString &different);

    Q_INVOKABLE QVariantList versions(const QString &systemId, const QString &gameId, const QString &gamePath) const;
    Q_INVOKABLE void goBack(const QString &version);

    // --- sync ---
    bool syncOn() const;
    bool syncing() const { return m_syncing; }
    QString syncAddress() const;
    QString syncUser() const;
    QString syncStatus() const { return m_status; }
    bool passwordInFile() const { return m_inFile; }
    bool noStore() const { return m_noStore; }
    Q_INVOKABLE void lookForStore();
    // Tries the server first; answered by connected().
    Q_INVOKABLE void connectTo(const QString &address, const QString &user, const QString &password);
    Q_INVOKABLE void disconnectSync();
    Q_INVOKABLE void syncNow();
    // Before a game: its saves from the server, a few seconds at most.
    // Answered by ready() with the same `context`, or by conflict(), whatever
    // else is waiting. With a game still running it is ready() at once: its
    // saves can't be touched (Main.qml ends it first).
    Q_INVOKABLE void beforeGame(const QString &systemId, const QString &gameId, const QString &gamePath, const QString &context);
    // The answer to conflict(): "here" or "there". Then ready().
    Q_INVOKABLE void resolve(const QString &choice);
    // A game is about to start: what is going on ends or gives way, and nothing
    // else begins until gameEnded(), or release() if it didn't start.
    // False: the saves are still being worked on, the game can't start.
    Q_INVOKABLE bool hold();
    Q_INVOKABLE void release();
    // `another`: the next game is starting already.
    Q_INVOKABLE void gameEnded(const QString &systemId, const QString &gameId, bool another);
    // At exit: what is still to be sent, for so long at most.
    void finish(int ms);

Q_SIGNALS:
    void busyChanged();
    void workingChanged();
    void syncChanged();
    void notice(const QString &text);
    // Saves have changed under the library.
    void savesChanged();
    void inspected(bool ok, const QString &error, int fresh, int same, const QStringList &different);
    void connected(bool ok, const QString &error);
    void ready(const QString &context);
    void conflict(const QString &title, double here, double there, const QString &computer);

private:
    using Job = std::function<std::function<void()>()>; // on the thread; what it returns, on the interface's
    void later(Job job, bool visible = false, bool first = false);
    void next();
    void sync(const sync::Scope &scope, int deadline, const std::function<void(const sync::Outcome &)> &done, bool first = false);
    void report(const sync::Outcome &o, bool quiet);
    static QString explain(WebDav::Error error, int code = 0);
    static QString explain(const sync::Outcome &o); // what didn't pass; empty: all did
    QUrl folderUrl() const;

    struct Waiting {
        Job job;
        bool visible;
    };
    QList<Waiting> m_jobs;
    bool m_busy = false, m_working = false, m_syncing = false;
    std::atomic<bool> m_stop{false}; // the job of now gives way
    bool m_again = false;            // a whole sync that gave way
    bool m_playing = false;
    qint64 m_started = 0; // ms
    bool m_told = false;             // that the server doesn't answer
    QString m_status, m_password;
    bool m_inFile = false, m_noStore = false;
    QString m_archive;
    QList<sets::Set> m_inside;
    QList<sets::Meeting> m_meetings;
    QList<bool> m_newer; // the one of the file is
    sync::Scope m_scope; // of the game waiting for an answer
    QString m_context;
    int m_request = 0; // one for each game about to start
    void answer(int request);
};

} // namespace emuji
