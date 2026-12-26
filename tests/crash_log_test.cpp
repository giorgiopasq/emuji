// SPDX-License-Identifier: GPL-3.0-or-later
// A process that crashes leaves one line in its log: the exception or
// signal, the module and what it was doing. Runs itself as the process that
// crashes.
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>

#include <cstdio>
#include <thread>

#include "core/Platform.h"
#include "core/ResumeManifest.h"

#ifdef _WIN32
#include <windows.h>
#endif

using namespace emuji;

// The crash under test is wanted: the sanitizers leave it alone.
#ifdef __GNUC__
__attribute__((noinline, no_sanitize("undefined")))
#endif
static void crash()
{
    volatile int *volatile nowhere = nullptr; // read at run time: not optimised away
    *nowhere = 1;
}

// A recursion without end: the stack runs out.
#ifdef __GNUC__
__attribute__((noinline, no_sanitize("undefined", "address")))
#endif
static int overflow(int depth)
{
    volatile char block[4096];
    block[depth % 4096] = char(depth);
    return overflow(depth + 1) + block[(depth + 1) % 4096];
}

int main(int argc, char **argv)
{
    if (argc == 3 && (qstrcmp(argv[1], "crash") == 0 || qstrcmp(argv[1], "overflow") == 0 || qstrcmp(argv[1], "thread") == 0)) {
#ifdef _WIN32
        SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX); // no dialog in the CI
#endif
        platform::installCrashLog(QString::fromLocal8Bit(argv[2]));
        platform::setCrashActivity(QStringLiteral("prova di crash"));
        if (qstrcmp(argv[1], "overflow") == 0)
            return overflow(argc);
        if (qstrcmp(argv[1], "thread") == 0)
            std::thread(crash).join();
        crash();
        return 0;
    }
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    const QString log = dir.filePath(QStringLiteral("emuji-core.log"));
    QFile f(log);
    f.open(QIODevice::WriteOnly);
    f.write("una riga prima\n");
    f.close();
    QProcess p;
    p.start(QCoreApplication::applicationFilePath(), {QStringLiteral("crash"), log});
    p.waitForFinished(30000);
    f.open(QIODevice::ReadOnly);
    const QString text = QString::fromUtf8(f.readAll());
    std::printf("%s", qPrintable(text));
    const bool crashed = p.exitStatus() == QProcess::CrashExit || p.exitCode() != 0;
    const bool ok = crashed && text.startsWith(u"una riga prima") && text.contains(u"CRASH: ")
                    && text.contains(u"crash_log_test") && text.contains(u"durante: prova di crash");
    std::printf("%s crash line in the log\n", ok ? "ok  " : "FAIL");

    QFile::remove(log);
    p.start(QCoreApplication::applicationFilePath(), {QStringLiteral("overflow"), log});
    p.waitForFinished(30000);
    QFile o(log);
    const bool opened = o.open(QIODevice::ReadOnly);
    const bool overflowed = opened && o.readAll().contains("CRASH: ");
    std::printf("%s crash line in the log when the stack runs out\n", overflowed ? "ok  " : "FAIL");

    QFile::remove(log);
    p.start(QCoreApplication::applicationFilePath(), {QStringLiteral("thread"), log});
    p.waitForFinished(30000);
    QFile t(log);
    const bool threadLogged = t.open(QIODevice::ReadOnly) && t.readAll().contains("CRASH: ");
    std::printf("%s crash line in the log for a crash in another thread\n", threadLogged ? "ok  " : "FAIL");

    // Resume point: which emulator made it.
    int bad = (ok ? 0 : 1) + (overflowed ? 0 : 1) + (threadLogged ? 0 : 1);
    auto check = [&bad](bool good, const char *what) {
        std::printf("%s %s\n", good ? "ok  " : "FAIL", what);
        bad += good ? 0 : 1;
    };
    const QString game = dir.filePath(QStringLiteral("game.iso"));
    QFile g(game);
    g.open(QIODevice::WriteOnly);
    g.write("game");
    g.close();
    const QString states = dir.filePath(QStringLiteral("states"));
    QDir().mkpath(states);
    auto write = [](const QString &path, const QByteArray &data) {
        QFile out(path);
        out.open(QIODevice::WriteOnly);
        out.write(data);
    };
    write(resume::statePath(states), "state");
    const QString swan = QStringLiteral("SwanStation 1.0.0 c79458a");
    write(resume::manifestPath(states), resume::build(game, swan));
    check(resume::check(states, game, swan) == resume::Status::Valid, "same emulator: resumed");
    check(resume::check(states, game, QStringLiteral("SwanStation 1.0.1 0000000")) == resume::Status::OtherCore,
          "another version: not resumed");
    // Emulators that report a release only: told apart by the commit.
    const QString snes = resume::coreTag(QStringLiteral("Snes9x"), QStringLiteral("1.63"), QStringLiteral("921f9f7b83660eb4"));
    check(snes == u"Snes9x 1.63 921f9f7", "an emulator without its commit in the version: added");
    check(resume::coreTag(QStringLiteral("PPSSPP"), QStringLiteral("30ac244"), QStringLiteral("30ac244e0647")) == u"PPSSPP 30ac244"
              && resume::coreTag(QStringLiteral("LRPS2"), QStringLiteral("v2.0.0-b87aa77"), QStringLiteral("b87aa7746e94")) == u"LRPS2 v2.0.0-b87aa77",
          "a version that has the commit: left as it is");
    check(resume::coreTag(QStringLiteral("mGBA"), QStringLiteral("0.10.5"), {}) == u"mGBA 0.10.5", "commit not known: as before");
    check(!resume::sameCore(snes, QStringLiteral("Snes9x 1.63 0000000")), "same release, other commit: another emulator");
    check(resume::sameCore(QStringLiteral("Snes9x 1.63"), snes) && resume::sameCore(snes, QStringLiteral("Snes9x 1.63")),
          "a save made before the commit was noted: still loaded");
    check(!resume::sameCore(QStringLiteral("Snes9x 1.6"), QStringLiteral("Snes9x 1.63")), "another release: another emulator");
    check(resume::check(states, game) == resume::Status::Valid, "emulator not given (the app's check): resumed");
    write(resume::manifestPath(states), resume::build(game));
    check(resume::check(states, game, swan) == resume::Status::Valid, "older resume point without the emulator: resumed");
    return bad ? 1 : 0;
}
