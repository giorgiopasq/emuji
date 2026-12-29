// SPDX-License-Identifier: GPL-3.0-or-later
#include "FolderPicker.h"

#include "core/Background.h"

#include <QCollator>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QStandardPaths>
#include <QUrl>
#include <QWindow>
#include <QXmlStreamReader>

#ifdef Q_OS_LINUX
#include <cerrno>
#include <dirent.h>
#include <sys/stat.h>
#endif

namespace emuji {

namespace {

struct Listing {
    QString path;
    QStringList folders;
    bool ok = false;
};

// Off the interface's thread: any of these calls may never return.
Listing list(QString path, bool nearest)
{
    Listing out;
#ifdef Q_OS_LINUX
    DIR *dir = nullptr;
    while (!(dir = ::opendir(QFile::encodeName(path).constData())) && nearest && path != u"/")
        path = path.section(u'/', 0, -2).isEmpty() ? QStringLiteral("/") : path.section(u'/', 0, -2);
    out.path = path;
    if (!dir)
        return out;
    errno = 0;
    while (const dirent *e = ::readdir(dir)) {
        if (e->d_name[0] == '.')
            continue;
        bool folder = e->d_type == DT_DIR;
        // Only for what the names don't say (links, some disks).
        if (e->d_type == DT_LNK || e->d_type == DT_UNKNOWN) {
            struct stat s;
            folder = ::fstatat(::dirfd(dir), e->d_name, &s, 0) == 0 && S_ISDIR(s.st_mode);
            errno = 0;
        }
        if (folder)
            out.folders << QFile::decodeName(e->d_name);
    }
    out.ok = errno == 0;
    ::closedir(dir);
    QCollator order;
    order.setCaseSensitivity(Qt::CaseInsensitive);
    order.setNumericMode(true);
    std::sort(out.folders.begin(), out.folders.end(), order);
#else
    Q_UNUSED(nearest)
    out.path = path;
#endif
    return out;
}

// The user's folder, the usual ones in it (Desktop, Documents...) and the other
// disks, from the lists of the system: nothing is asked of the folders
// themselves. Not the others KDE's windows have at their side: they are the
// clouds', and Emuji's folder isn't for those.
QVariantList placesNow()
{
    QVariantList out{QVariantMap{{QStringLiteral("name"), QString()}, {QStringLiteral("path"), QDir::homePath()}}};
    auto add = [&out](const QString &name, const QString &path) {
        const bool twice = std::any_of(out.cbegin(), out.cend(), [&path](const QVariant &p) { return p.toMap().value(QStringLiteral("path")).toString() == path; });
        if (!twice && path != u"/" && out.size() < 16)
            out << QVariantMap{{QStringLiteral("name"), name}, {QStringLiteral("path"), path}};
    };
    QFile side(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/user-places.xbel"));
    if (side.open(QIODevice::ReadOnly)) {
        // KDE writes the usual ones in English, and translates them as it
        // shows them: their folder's name is already in the user's language.
        static const QStringList usual{QStringLiteral("Desktop"), QStringLiteral("Documents"), QStringLiteral("Downloads"),
                                       QStringLiteral("Music"), QStringLiteral("Pictures"), QStringLiteral("Videos")};
        QXmlStreamReader x(&side);
        QString path, name;
        bool hidden = false;
        while (!x.atEnd()) {
            x.readNext();
            if (x.isStartElement() && x.name() == u"bookmark") {
                const QUrl url(x.attributes().value(QLatin1String("href")).toString());
                path = url.isLocalFile() ? QDir::cleanPath(url.toLocalFile()) : QString();
                name.clear();
                hidden = false;
            } else if (x.isStartElement() && x.name() == u"title" && name.isEmpty()) {
                name = x.readElementText(QXmlStreamReader::SkipChildElements);
            } else if (x.isStartElement() && x.name() == u"IsHidden") {
                hidden = x.readElementText(QXmlStreamReader::SkipChildElements) == u"true";
            } else if (x.isEndElement() && x.name() == u"bookmark" && !path.isEmpty() && !hidden && usual.contains(name)) {
                add(path.section(u'/', -1), path);
            }
        }
    }
    QFile mounts(QStringLiteral("/proc/self/mounts"));
    if (!mounts.open(QIODevice::ReadOnly))
        return out;
    const QString home = QDir::homePath() + u'/';
    for (const QByteArray &line : mounts.readAll().split('\n')) {
        QByteArray raw = line.split(' ').value(1);
        raw.replace("\\040", " ").replace("\\011", "\t").replace("\\134", "\\");
        const QString at = QFile::decodeName(raw);
        const bool disk = at.startsWith(u"/media/") || at.startsWith(u"/run/media/") || at.startsWith(u"/mnt/") || at == u"/mnt" || at.startsWith(home);
        if (disk && !at.contains(u"/."))
            add(at.section(u'/', -1), at);
    }
    return out;
}

} // namespace

FolderPicker::~FolderPicker() { delete m_dialog; }

bool FolderPicker::ours()
{
#ifdef Q_OS_LINUX
    // (In a Flatpak the desktop's window is another program's, and only that
    // gives access to what is chosen.)
    return qEnvironmentVariable("XDG_CURRENT_DESKTOP").split(u':').contains(u"KDE") && !QFile::exists(QStringLiteral("/.flatpak-info"));
#else
    return false;
#endif
}

void FolderPicker::openNative()
{
    if (m_dialog)
        return; // there already
    QWindow *window = QGuiApplication::focusWindow();
    m_dialog = new QFileDialog;
    connect(m_dialog, &QDialog::finished, m_dialog, &QObject::deleteLater);
    m_dialog->setWindowTitle(m_title);
    m_dialog->setFileMode(QFileDialog::Directory);
    m_dialog->setOption(QFileDialog::ShowDirsOnly);
    m_dialog->setDirectory(m_folder);
    // In front of Emuji's window, which isn't a widget.
    m_dialog->winId();
    if (m_dialog->windowHandle())
        m_dialog->windowHandle()->setTransientParent(window);
    connect(m_dialog, &QFileDialog::accepted, this, [this] {
        if (const QString chosen = m_dialog->selectedFiles().value(0); !chosen.isEmpty())
            Q_EMIT picked(QDir::cleanPath(chosen));
    });
    m_dialog->setWindowModality(Qt::ApplicationModal);
    m_dialog->show();
}

void FolderPicker::start()
{
    m_places = placesNow();
    Q_EMIT placesChanged();
    read(m_folder.startsWith(u'/') ? m_folder : QDir::homePath(), true);
}

void FolderPicker::go(const QString &path)
{
    QString to = path.trimmed();
    if (to == u"~" || to.startsWith(u"~/"))
        to = QDir::homePath() + to.mid(1);
    read(to.startsWith(u'/') ? to : QDir::homePath() + u'/' + to, false);
}

void FolderPicker::enter(const QString &name) { read(m_path + u'/' + name, false); }

void FolderPicker::up() { read(m_path + QStringLiteral("/.."), false); }

void FolderPicker::read(const QString &path, bool nearest)
{
    const QString clean = QDir::cleanPath(path); // (of the text only)
    const int request = ++m_request;
    m_path = clean;
    m_folders.clear();
    m_reading = true;
    m_failed = false;
    Q_EMIT changed();
    Q_EMIT readingChanged();
    // One that never ends stays on its thread; whoever goes elsewhere has the
    // answer of the last one asked.
    background::run([self = QPointer<FolderPicker>(this), clean, nearest, request] {
        const Listing l = list(clean, nearest);
        QMetaObject::invokeMethod(qApp, [self, l, request] {
            if (!self || request != self->m_request)
                return;
            self->m_path = l.path;
            self->m_folders = l.folders;
            self->m_reading = false;
            self->m_failed = !l.ok;
            Q_EMIT self->changed();
            Q_EMIT self->readingChanged();
        }, Qt::QueuedConnection);
    });
}

} // namespace emuji
