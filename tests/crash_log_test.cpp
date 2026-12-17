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

#include "core/Platform.h"
#include "core/ResumeManifest.h"

#ifdef _WIN32
#include <windows.h>
#endif

using namespace emuji;

int main(int argc, char **argv)
{
    if (argc == 3 && qstrcmp(argv[1], "crash") == 0) {
#ifdef _WIN32
        SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX); // no dialog in the CI
#endif
        platform::installCrashLog(QString::fromLocal8Bit(argv[2]));
        platform::setCrashActivity(QStringLiteral("prova di crash"));
        volatile int *nowhere = nullptr;
        *nowhere = 1;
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

    // Resume point: which emulator made it.
    int bad = ok ? 0 : 1;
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
    check(resume::check(states, game) == resume::Status::Valid, "emulator not given (the app's check): resumed");
    write(resume::manifestPath(states), resume::build(game));
    check(resume::check(states, game, swan) == resume::Status::Valid, "older resume point without the emulator: resumed");
    return bad ? 1 : 0;
}
