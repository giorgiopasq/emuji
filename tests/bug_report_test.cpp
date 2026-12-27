// SPDX-License-Identifier: GPL-3.0-or-later
// "Report a problem": the user's name never leaves the computer, the zip
// holds what it says, the GitHub address stays within GitHub's limit.
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QUrl>

#include <cstdio>

#include "app/BugReport.h"
#include "app/Settings.h"

using namespace emuji;

int main(int argc, char **argv)
{
    QTemporaryDir tmp;
    qputenv("HOME", QFile::encodeName(tmp.path() + QStringLiteral("/home/mario.rossi")));
    qputenv("XDG_DATA_HOME", QFile::encodeName(tmp.path() + QStringLiteral("/home/mario.rossi/.local/share")));
    QGuiApplication app(argc, argv);
    int bad = 0;
    auto check = [&bad](bool ok, const char *what) {
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
        bad += ok ? 0 : 1;
    };
    const QString home = QDir::homePath();
    check(BugReport::anonymise(home + QStringLiteral("/Emuji/Games/x.iso")) == u"~/Emuji/Games/x.iso", "home folder becomes ~");
    check(BugReport::anonymise(QStringLiteral("C:/Users/Giorgio Pasqualini/Emuji/Games/x.iso"))
              == u"C:/Users/<user>/Emuji/Games/x.iso", "Windows user folder anonymised");
    check(BugReport::anonymise(QStringLiteral("path=C:\\Users\\Giorgio Pasqualini\\AppData"))
              == u"path=C:\\Users\\<user>\\AppData", "Windows backslashes too");
    check(BugReport::anonymise(QStringLiteral("/home/someone/Games")) == u"/home/<user>/Games", "other homes too");
    check(BugReport::anonymise(QStringLiteral("/run/media/someone/Disk/Emuji")) == u"/run/media/<user>/Disk/Emuji",
          "external disks (udisks) too");
    check(BugReport::anonymise(QStringLiteral("/media/someone/Disk")) == u"/media/<user>/Disk", "/media too");
    const QString me = QDir::home().dirName();
    if (me.size() >= 3) {
        check(BugReport::anonymise(QStringLiteral("/mnt/") + me + QStringLiteral("/Games\nD:\\") + me)
                  == u"/mnt/<user>/Games\nD:\\<user>",
              "user name as a folder anywhere");
        check(BugReport::anonymise(QStringLiteral("/mnt/x") + me + QStringLiteral("y/Games"))
                  == QStringLiteral("/mnt/x") + me + QStringLiteral("y/Games"),
              "part of another folder name left alone");
    }

    // A log as Emuji writes it.
    const QString logs = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/emuji");
    QDir().mkpath(logs);
    QFile core(logs + QStringLiteral("/emuji-core.log"));
    core.open(QIODevice::WriteOnly);
    for (int i = 0; i < 3000; ++i)
        core.write(QStringLiteral("line %1 %2/Emuji/Games/game.iso\n").arg(i).arg(home).toUtf8());
    core.close();

    Settings settings;
    BugReport report(&settings, nullptr);
    const QString info = report.systemInfo();
    check(info.contains(u"Emuji: ") && info.contains(u"OS: ") && info.contains(u"Vulkan: "), "system information");
    const QString zip = report.writeZip(QStringLiteral("The game crashes"), true, tmp.path());
    check(!zip.isEmpty() && QFile::exists(zip), "zip written");
    QProcess unzip;
    unzip.start(QStringLiteral("unzip"), {QStringLiteral("-p"), zip, QStringLiteral("emuji-core.log")});
    unzip.waitForFinished();
    const QByteArray inside = unzip.readAllStandardOutput();
    check(inside.contains("line 2999 ~/Emuji/Games/game.iso") && !inside.contains("mario.rossi"),
          "log in the zip, without the user's name");
    const QString url = report.issueUrl(QStringLiteral("The game crashes"), QStringLiteral("emuji-report.zip"));
    check(url.size() <= 7500 && url.contains(u"template=bug.yml") && url.contains(u"line%202999"),
          "GitHub address within its limit, with the end of the log");
    check(!QUrl::fromPercentEncoding(url.toUtf8()).contains(u"mario.rossi"), "no user name in the address");
    // "Attach Emuji's logs" off: no line of a log in the zip or the address.
    QDir().mkpath(tmp.path() + QStringLiteral("/nologs"));
    const QString zip2 = report.writeZip(QStringLiteral("The game crashes"), false, tmp.path() + QStringLiteral("/nologs"));
    QProcess list;
    list.start(QStringLiteral("unzip"), {QStringLiteral("-p"), zip2});
    list.waitForFinished();
    const QByteArray all = list.readAllStandardOutput();
    check(!zip2.isEmpty() && !all.contains("line 2999") && all.contains("The game crashes"),
          "logs off: the zip has the comment and the system, no log");
    const QString urlNoLogs = report.issueUrl(QStringLiteral("The game crashes"), QFileInfo(zip2).fileName(), false);
    check(!QUrl::fromPercentEncoding(urlNoLogs.toUtf8()).contains(u"line 2999")
              && !QUrl::fromPercentEncoding(urlNoLogs.toUtf8()).contains(u"emuji-core.log"),
          "logs off: no line of the log in the GitHub address");
    // Settings that can't be written: setting Emuji up doesn't say it worked.
    {
        QCoreApplication::setOrganizationName(QStringLiteral("emuji-test"));
        QCoreApplication::setApplicationName(QStringLiteral("emuji-test"));
        QFile file(tmp.path() + QStringLiteral("/not a folder"));
        file.open(QIODevice::WriteOnly);
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, file.fileName());
        Settings unwritable;
        check(!unwritable.setupFolders(tmp.path() + QStringLiteral("/new")) && !unwritable.completeOnboarding(tmp.path() + QStringLiteral("/new")),
              "settings that can't be written: said");
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, tmp.path() + QStringLiteral("/config"));
        Settings writable;
        check(writable.completeOnboarding(tmp.path() + QStringLiteral("/new")), "that can: done");
    }
    return bad ? 1 : 0;
}
