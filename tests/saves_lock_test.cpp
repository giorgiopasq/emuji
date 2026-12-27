// SPDX-License-Identifier: GPL-3.0-or-later
// The lock on the Saves folder, between processes, on every system.
// (Run by itself with a file: holds it until its input ends.)
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QProcess>
#include <QTemporaryDir>

#include <cstdio>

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
    isolateData();
    if (argc > 1) {
        FolderLock lock;
        std::puts(lock.acquire(app.arguments().value(1)) ? "held" : "refused");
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
    return bad ? 1 : 0;
}
