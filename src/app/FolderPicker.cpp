// SPDX-License-Identifier: GPL-3.0-or-later
#include "FolderPicker.h"

#include "core/Background.h"

#include <QCollator>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QWindow>

#ifdef Q_OS_LINUX
#include <cerrno>
#include <dirent.h>
#include <sys/stat.h>
#endif

namespace emuji {

namespace {

struct Listing {
    QStringList folders;
    bool ok = false;
};

// Off the interface's thread: any of these calls may never return.
Listing list(const QString &path)
{
    Listing out;
#ifdef Q_OS_LINUX
    DIR *dir = ::opendir(QFile::encodeName(path).constData());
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
    Q_UNUSED(path)
#endif
    return out;
}

// The other disks, from the list of the system: nothing is asked of the disks
// themselves. Not what a program mounts for a cloud: Emuji's folder isn't for
// those. (In the user's folder they are in the tree already.)
QStringList disks()
{
    QStringList out;
    QFile mounts(QStringLiteral("/proc/self/mounts"));
    if (!mounts.open(QIODevice::ReadOnly))
        return out;
    for (const QByteArray &line : mounts.readAll().split('\n')) {
        const QList<QByteArray> parts = line.split(' ');
        QByteArray raw = parts.value(1);
        raw.replace("\\040", " ").replace("\\011", "\t").replace("\\134", "\\");
        const QString at = QFile::decodeName(raw);
        const bool disk = at.startsWith(u"/media/") || at.startsWith(u"/run/media/") || at.startsWith(u"/mnt/") || at == u"/mnt";
        if (disk && !parts.value(2).startsWith("fuse.") && !at.contains(u"/.") && !out.contains(at) && out.size() < 16)
            out << at;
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
    beginResetModel();
    m_rows.clear();
    m_rows.append({QDir::homePath(), {}, 0});
    for (const QString &d : disks())
        m_rows.append({d, d.section(u'/', -1), 0});
    endResetModel();
    // Down to the folder of now, opening those above it one by one.
    m_reveal.clear();
    const QString folder = QDir::cleanPath(m_folder);
    int root = 0;
    for (int i = 0; i < m_rows.size(); ++i)
        if (folder == m_rows.at(i).path || folder.startsWith(m_rows.at(i).path + u'/')) {
            root = i;
            m_reveal = folder;
        }
    setCurrent(root);
    if (m_reveal != m_rows.at(root).path)
        toggle(root);
}

int FolderPicker::rowOf(const QString &path) const
{
    for (int i = 0; i < m_rows.size(); ++i)
        if (m_rows.at(i).path == path)
            return i;
    return -1;
}

int FolderPicker::rowCount(const QModelIndex &parent) const { return parent.isValid() ? 0 : int(m_rows.size()); }

QHash<int, QByteArray> FolderPicker::roleNames() const
{
    return {{Name, "name"}, {Depth, "depth"}, {Open, "open"}, {Childless, "childless"}};
}

QVariant FolderPicker::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const Row &r = m_rows.at(index.row());
    switch (role) {
    case Name: return r.name;
    case Depth: return r.depth;
    case Open: return r.open;
    case Childless: return r.state == Known && r.inside.isEmpty();
    }
    return {};
}

void FolderPicker::setCurrent(int row)
{
    if (row < 0 || row >= m_rows.size())
        return;
    m_current = m_rows.at(row).path;
    Q_EMIT currentChanged();
    if (m_rows.at(row).state == Unknown || m_rows.at(row).state == Failed)
        read(row);
}

void FolderPicker::toggle(int row)
{
    if (row < 0 || row >= m_rows.size())
        return;
    Row &r = m_rows[row];
    r.open = !r.open;
    Q_EMIT dataChanged(index(row), index(row));
    if (r.open) {
        if (r.state == Known)
            fill(row);
        else if (r.state != Reading)
            read(row);
        return;
    }
    int end = row + 1;
    while (end < m_rows.size() && m_rows.at(end).depth > r.depth)
        ++end;
    if (end == row + 1)
        return;
    const bool inside = m_current.startsWith(r.path + u'/');
    beginRemoveRows({}, row + 1, end - 1);
    m_rows.remove(row + 1, end - row - 1);
    endRemoveRows();
    if (inside)
        setCurrent(row);
}

// The row after which the folders of an open one are shown.
void FolderPicker::fill(int row)
{
    const Row r = m_rows.at(row);
    if (r.inside.isEmpty())
        return;
    beginInsertRows({}, row + 1, row + int(r.inside.size()));
    int at = row;
    for (const QString &name : r.inside)
        m_rows.insert(++at, {r.path + u'/' + name, name, r.depth + 1});
    endInsertRows();
    if (m_reveal.isEmpty())
        return;
    for (int i = row + 1; i <= at; ++i) {
        const QString path = m_rows.at(i).path;
        if (m_reveal != path && !m_reveal.startsWith(path + u'/'))
            continue;
        if (m_reveal == path)
            m_reveal.clear();
        setCurrent(i);
        if (!m_reveal.isEmpty())
            toggle(i);
        return;
    }
    m_reveal.clear();
}

void FolderPicker::read(int row)
{
    const QString path = m_rows.at(row).path;
    m_rows[row].state = Reading;
    Q_EMIT currentChanged();
    // One that never ends stays on its thread.
    background::run([self = QPointer<FolderPicker>(this), path] {
        const Listing l = list(path);
        QMetaObject::invokeMethod(qApp, [self, l, path] {
            const int at = self ? self->rowOf(path) : -1;
            if (at < 0 || self->m_rows.at(at).state != Reading)
                return;
            Row &r = self->m_rows[at];
            r.state = l.ok ? Known : Failed;
            r.inside = l.folders;
            r.open = r.open && l.ok;
            const bool open = r.open;
            Q_EMIT self->dataChanged(self->index(at), self->index(at));
            Q_EMIT self->currentChanged();
            if (open)
                self->fill(at);
        }, Qt::QueuedConnection);
    });
}

} // namespace emuji
