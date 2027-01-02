// SPDX-License-Identifier: GPL-3.0-or-later
// The lock on the Saves folder, between processes, on every system.
// (Run by itself with a file: holds it until its input ends.)
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QProcess>
#include <QTemporaryDir>

#include <cstdio>
#ifndef _WIN32
#include <unistd.h>
#endif

#include "core/SavesLock.h"
#include "isolate.h"

using namespace emuji;

int main(int argc, char **argv)
{
#ifndef _WIN32
    static const QTemporaryDir home; // (the second process gets the first's)
    if (argc == 1)
        qputenv("XDG_CACHE_HOME", QFile::encodeName(home.path()));
#endif
    QCoreApplication app(argc, argv);
    isolateData(argc == 1);
    if (argc > 1) {
        FolderLock lock;
        std::puts(lock.acquire(app.arguments().value(1), 0, app.arguments().value(2)) ? "held" : "refused");
        std::fflush(stdout);
        std::getchar();
        return 0;
    }
    int bad = 0;
    auto check = [&bad](bool ok, const char *what) {
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
        bad += !ok;
    };
    QTemporaryDir tmp;
    const QString file = tmp.filePath(QStringLiteral("Saves è")) + QStringLiteral("/.playing.lock");
    QDir().mkpath(QFileInfo(file).absolutePath());
    QProcess other;
    auto start = [&](QProcess &p) {
        p.start(app.applicationFilePath(), {file});
        p.waitForReadyRead(20000);
        return p.readAllStandardOutput().trimmed();
    };
    check(start(other) == "held", "the first has it");
    FolderLock mine;
    check(!mine.acquire(file), "another process doesn't");
    QProcess third;
    check(start(third) == "refused", "nor a third");
    third.kill();
    third.waitForFinished();
    other.write("\n");
    other.closeWriteChannel();
    other.waitForFinished();
    check(mine.acquire(file) && mine.acquire(file), "closed: free again");
    check(start(third) == "refused", "and now it is this one's");
    third.kill();
    third.waitForFinished();
    mine.release();
    check(start(other) == "held", "let go: the other's again");
    other.kill(); // a crash
    QElapsedTimer t;
    t.start();
    check(mine.acquire(file, 10000), "after a crash nothing stays locked");
    std::printf("     (%lld ms)\n", static_cast<long long>(t.elapsed()));
    other.waitForFinished();
    mine.release();
    // Nothing can be created there: one plays all the same, but only one.
    const QString nowhere = tmp.filePath(QStringLiteral("not there")) + QStringLiteral("/.playing.lock");
    check(mine.acquire(nowhere), "a folder that can't be written is no reason not to play");
    check(start(other) == "held", "(another folder)");
    third.start(app.applicationFilePath(), {nowhere});
    third.waitForReadyRead(20000);
    check(third.readAllStandardOutput().trimmed() == "refused", "but not in two at once");
    third.kill();
    third.waitForFinished();
    other.kill();
    other.waitForFinished();
    // The same folder from another package, user or computer: nothing on this
    // computer is shared, only a subfolder that can be written.
    const QString sub = tmp.filePath(QStringLiteral("gba/.playing.lock"));
    QDir().mkpath(QFileInfo(sub).absolutePath());
    QTemporaryDir elsewhere;
    auto apart = [&](QProcess &p) {
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("XDG_CACHE_HOME"), elsewhere.path());
        p.setProcessEnvironment(env);
        p.start(app.applicationFilePath(), {nowhere, sub});
        p.waitForReadyRead(20000);
        return p.readAllStandardOutput().trimmed();
    };
    mine.release();
    check(mine.acquire(nowhere, 0, sub) && apart(third) == "refused", "nor from another package: the lock is beside the saves");
    third.kill();
    third.waitForFinished();
    mine.release();
    check(apart(third) == "held", "(and it is free again)");
    third.kill();
    third.waitForFinished();
#ifndef _WIN32
    // Its file was made by another user.
    check(start(other) == "held", "(held)");
    if (geteuid() != 0) {
        QFile::setPermissions(file, QFile::ReadOwner);
        QProcess theirs;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("XDG_CACHE_HOME"), elsewhere.path());
        theirs.setProcessEnvironment(env);
        theirs.start(app.applicationFilePath(), {file});
        theirs.waitForReadyRead(20000);
        check(theirs.readAllStandardOutput().trimmed() == "refused", "a lock that can only be read counts too");
        theirs.kill();
        theirs.waitForFinished();
    }
    other.kill();
    other.waitForFinished();
#endif
    return bad ? 1 : 0;
}
