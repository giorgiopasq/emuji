// SPDX-License-Identifier: GPL-3.0-or-later
#include "BugReport.h"

#include <QVariantMap>

#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLocale>
#include <QMap>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QSysInfo>
#include <QUrl>
#include <QUrlQuery>

#include <archive.h>
#include <archive_entry.h>

#include "app/Settings.h"
#include "core/Platform.h"
#ifdef interface
#undef interface // windows.h (pulled in by Qt's OpenGL headers) defines it
#endif
#include "core/VkRenderer.h"
#include "library/LibraryModel.h"

namespace emuji {

namespace {

constexpr auto kIssues = "https://github.com/giorgiopasq/emuji/issues/new";
// GitHub refuses longer addresses; the full logs travel in the zip.
constexpr int kMaxUrl = 7500;

QString logDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/emuji");
}

QString package()
{
    if (qEnvironmentVariableIsSet("FLATPAK_ID"))
        return QStringLiteral("Flatpak");
    if (qEnvironmentVariableIsSet("APPIMAGE"))
        return QStringLiteral("AppImage");
#ifdef _WIN32
    // The installer leaves its uninstaller beside Emuji.exe.
    return QFileInfo::exists(QCoreApplication::applicationDirPath() + QStringLiteral("/unins000.exe"))
               ? QStringLiteral("Windows installer")
               : QStringLiteral("Windows zip");
#else
    return QCoreApplication::applicationDirPath().startsWith(u"/usr") ? QStringLiteral("deb/rpm package")
                                                                       : QStringLiteral("built from source");
#endif
}

// The OpenGL driver the interface sees ("NVIDIA GeForce RTX 5080 - 4.6.0 NVIDIA 621.24").
QString openGlDriver()
{
    QOffscreenSurface surface;
    surface.create();
    QOpenGLContext context;
    if (!context.create() || !context.makeCurrent(&surface))
        return QStringLiteral("none");
    auto *gl = context.functions();
    const QString text = QStringLiteral("%1 - %2").arg(
        QString::fromLatin1(reinterpret_cast<const char *>(gl->glGetString(GL_RENDERER))),
        QString::fromLatin1(reinterpret_cast<const char *>(gl->glGetString(GL_VERSION))));
    context.doneCurrent();
    return text;
}

bool addFile(archive *zip, const QString &name, const QByteArray &data)
{
    archive_entry *entry = archive_entry_new();
    archive_entry_set_pathname_utf8(entry, name.toUtf8().constData());
    archive_entry_set_size(entry, data.size());
    archive_entry_set_filetype(entry, AE_IFREG);
    archive_entry_set_perm(entry, 0644);
    archive_entry_set_mtime(entry, QDateTime::currentSecsSinceEpoch(), 0);
    bool ok = archive_write_header(zip, entry) == ARCHIVE_OK
              && archive_write_data(zip, data.constData(), size_t(data.size())) == data.size();
    archive_entry_free(entry);
    return ok;
}

} // namespace

BugReport::BugReport(const Settings *settings, const LibraryModel *library, QObject *parent)
    : QObject(parent)
    , m_settings(settings)
    , m_library(library)
{
}

QString BugReport::anonymise(const QString &text)
{
    QString out = text;
    // The home folder in both spellings, then any other user folder.
    const QString home = QDir::homePath();
    for (const QString &h : {home, QDir::toNativeSeparators(home)})
        if (h.size() > 3)
            out.replace(h, QStringLiteral("~"), Qt::CaseInsensitive);
    // Disks mounted for the user (/media/<user>, /run/media/<user>) too.
    static const QRegularExpression users(
        QStringLiteral(R"(((?:[A-Za-z]:)?[/\\](?:Users|home|media)[/\\])[^/\\\n"']+)"),
        QRegularExpression::CaseInsensitiveOption);
    out.replace(users, QStringLiteral("\\1<user>"));
    // And the user name wherever else it is a whole folder of a path.
    QStringList names{QDir::home().dirName(), qEnvironmentVariable("USER"), qEnvironmentVariable("USERNAME")};
    names.removeDuplicates();
    for (const QString &name : names) {
        if (name.size() < 3 || name == u"<user>")
            continue;
        const QRegularExpression folder(
            QStringLiteral(R"((?<=[/\\])%1(?=[/\\]|$|[\s"':,;)]))").arg(QRegularExpression::escape(name)),
            QRegularExpression::CaseInsensitiveOption | QRegularExpression::MultilineOption);
        out.replace(folder, QStringLiteral("<user>"));
    }
    return out;
}

QString BugReport::systemInfo() const
{
    QStringList lines;
    lines << QStringLiteral("Emuji: %1 (%2)").arg(m_settings->appVersion(), package());
    lines << QStringLiteral("OS: %1, kernel %2, %3")
                 .arg(QSysInfo::prettyProductName(), QSysInfo::kernelVersion(), QSysInfo::currentCpuArchitecture());
#ifndef _WIN32
    lines << QStringLiteral("Desktop: %1, %2")
                 .arg(qEnvironmentVariable("XDG_CURRENT_DESKTOP", QStringLiteral("?")),
                      qEnvironmentVariable("XDG_SESSION_TYPE", QStringLiteral("?")));
#endif
    lines << QStringLiteral("CPU: %1").arg(platform::cpuName());
    lines << QStringLiteral("RAM: %1 GB").arg(QString::number(platform::totalMemoryMB() / 1024.0, 'f', 1));
    const QStringList vulkan = VkRenderer::deviceNames();
    lines << QStringLiteral("Vulkan: %1").arg(vulkan.isEmpty() ? QStringLiteral("not available") : vulkan.join(u"; "));
    lines << QStringLiteral("OpenGL: %1").arg(openGlDriver());
    lines << QStringLiteral("Qt: %1, interface language %2").arg(QString::fromLatin1(qVersion()), m_settings->language());
    if (m_library) {
        QMap<QString, int> perSystem;
        for (int i = 0; i < m_library->rowCount(); ++i)
            ++perSystem[m_library->data(m_library->index(i), LibraryModel::SystemIdRole).toString()];
        QStringList parts;
        for (auto it = perSystem.cbegin(); it != perSystem.cend(); ++it)
            parts << QStringLiteral("%1 %2").arg(it.key()).arg(it.value());
        lines << QStringLiteral("Library: %1 games (%2)").arg(m_library->rowCount()).arg(parts.join(u", "));
    }
    return anonymise(lines.join(u'\n'));
}

QString BugReport::logText(const char *name) const
{
    QFile f(logDir() + u'/' + QLatin1String(name));
    if (!f.open(QIODevice::ReadOnly))
        return {};
    // The last 4 MB at most: what matters is the end.
    if (f.size() > 4 * 1024 * 1024)
        f.seek(f.size() - 4 * 1024 * 1024);
    return anonymise(QString::fromUtf8(f.readAll()));
}

QString BugReport::issueUrl(const QString &comment, const QString &zipName, bool withLogs) const
{
    QString firstLine = comment.trimmed().section(u'\n', 0, 0).left(70);
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("template"), QStringLiteral("bug.yml"));
    query.addQueryItem(QStringLiteral("title"), firstLine.isEmpty() ? QStringLiteral("Problem report") : firstLine);
    query.addQueryItem(QStringLiteral("what"), comment.trimmed());
    query.addQueryItem(QStringLiteral("system"), systemInfo());
    QString logs = zipName.isEmpty() ? QStringLiteral("(no logs attached)")
                                     : QStringLiteral("Attach %1 here (drag it into this box).").arg(zipName);
    QUrl url(QString::fromLatin1(kIssues));
    // The end of the game's log, as long as the address allows - only when
    // the user chose to send the logs: otherwise not even read.
    const QString core = withLogs ? logText("emuji-core.log") : QString();
    if (withLogs && !zipName.isEmpty() && !core.isEmpty()) {
        QStringList tail = core.split(u'\n', Qt::SkipEmptyParts);
        for (int n = std::min<int>(40, int(tail.size())); n > 0; n -= 5) {
            const QString text = logs + QStringLiteral("\n\nLast lines of emuji-core.log:\n")
                                 + tail.mid(tail.size() - n).join(u'\n');
            QUrlQuery q = query;
            q.addQueryItem(QStringLiteral("log"), text);
            url.setQuery(q);
            if (url.toEncoded().size() <= kMaxUrl)
                return QString::fromLatin1(url.toEncoded());
        }
    }
    query.addQueryItem(QStringLiteral("log"), logs);
    url.setQuery(query);
    return QString::fromLatin1(url.toEncoded());
}

QString BugReport::writeZip(const QString &comment, bool withLogs, const QString &folder) const
{
    const QString path = folder + QStringLiteral("/emuji-report-%1.zip")
                                      .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")));
    bool written = false;
    if (archive *zip = archive_write_new()) {
        archive_write_set_format_zip(zip);
#ifdef _WIN32
        const bool open = archive_write_open_filename_w(zip, reinterpret_cast<const wchar_t *>(path.utf16())) == ARCHIVE_OK;
#else
        const bool open = archive_write_open_filename(zip, QFile::encodeName(path).constData()) == ARCHIVE_OK;
#endif
        if (open) {
            written = addFile(zip, QStringLiteral("system.txt"), systemInfo().toUtf8())
                      && addFile(zip, QStringLiteral("comment.txt"), comment.toUtf8());
            if (withLogs)
                for (const char *log : {"emuji.log", "emuji-core.log"}) {
                    const QString text = logText(log);
                    if (!text.isEmpty())
                        written = written && addFile(zip, QLatin1String(log), text.toUtf8());
                }
            written = archive_write_close(zip) == ARCHIVE_OK && written;
        }
        archive_write_free(zip);
    }
    if (!written) {
        QFile::remove(path);
        return {};
    }
    return path;
}

QVariantMap BugReport::send(const QString &comment, bool withLogs)
{
    QString folder = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (folder.isEmpty() || !QDir().mkpath(folder))
        folder = QDir::homePath();
    const QString zip = writeZip(comment, withLogs, folder);
    const QString url = issueUrl(comment, zip.isEmpty() ? QString() : QFileInfo(zip).fileName(), withLogs);
    // Whether the browser opened: if not, the window shows the address to copy.
    const bool opened = QDesktopServices::openUrl(QUrl(url));
    if (!zip.isEmpty())
        QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
    return {{QStringLiteral("zip"), zip}, {QStringLiteral("opened"), opened}, {QStringLiteral("url"), url}};
}

} // namespace emuji
