// SPDX-License-Identifier: GPL-3.0-or-later
#include "ArchiveExtractor.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStorageInfo>

#include <archive.h>
#include <archive_entry.h>

#include <algorithm>

namespace emuji::importer {

namespace {

constexpr qint64 kMaxUnpacked = qint64(64) << 30; // nothing a game needs is larger (a PS3 Blu-ray is 50 GB)
constexpr int kMaxEntries = 100000;                // a PS3 game has some thousands of files
// Games compress a few times at most; a zip bomb by thousands. Past 4 GB,
// more than 20 times the archive's size is not a game.
constexpr qint64 kRatioFrom = qint64(4) << 30;
constexpr qint64 kMaxRatio = 20;

} // namespace

bool isArchive(const QString &path)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    return ext == u"zip" || ext == u"7z" || ext == u"rar";
}

// Unpacks `archive` below `dir`. Paths that would leave `dir`, links and
// devices are skipped, and so is a second file of the same name (or that the
// disk takes for the same): `skipped` has them, for the archive to be kept.
bool unpack(const QString &archivePath, const QString &dir, QStringList *skipped, QString *error)
{
    struct archive *a = archive_read_new();
    archive_read_support_filter_all(a);
    archive_read_support_format_all(a);
    if (archive_read_open_filename(a, QFile::encodeName(archivePath).constData(), 1 << 16) != ARCHIVE_OK) {
        *error = QString::fromUtf8(archive_error_string(a));
        archive_read_free(a);
        return false;
    }
    const QString root = QDir::cleanPath(QDir(dir).absolutePath()) + u'/';
    const qint64 archiveSize = QFileInfo(archivePath).size();
    // Never fill the disk: 1 GB stays free. With less than that already,
    // nothing is unpacked; only when the system can't tell how much is free
    // (room < 0) does it go by the write errors alone.
    const QStorageInfo disk(dir);
    const qint64 avail = disk.isValid() && disk.isReady() ? disk.bytesAvailable() : -1;
    const qint64 room = avail < 0 ? -1 : std::max<qint64>(0, avail - (qint64(1) << 30));
    qint64 total = 0;
    int entries = 0;
    bool ok = true;
    struct archive_entry *entry = nullptr;
    QByteArray buffer(1 << 20, Qt::Uninitialized);
    while (ok) {
        const int r = archive_read_next_header(a, &entry);
        if (r == ARCHIVE_EOF)
            break;
        if (r < ARCHIVE_WARN) {
            *error = QString::fromUtf8(archive_error_string(a));
            ok = false;
            break;
        }
        if (++entries > kMaxEntries) {
            *error = QStringLiteral("archive with too many files");
            ok = false;
            break;
        }
        const QString name = QString::fromUtf8(archive_entry_pathname_utf8(entry) ? archive_entry_pathname_utf8(entry)
                                                                                    : archive_entry_pathname(entry));
        const QString target = QDir::cleanPath(QDir(dir).absoluteFilePath(name));
        if (name.isEmpty() || QDir::isAbsolutePath(name) || !(target + u'/').startsWith(root)
            || archive_entry_filetype(entry) != AE_IFREG || QFileInfo(target).isSymLink() || QFileInfo::exists(target)) {
            if (archive_entry_filetype(entry) != AE_IFDIR)
                skipped->append(name);
            archive_read_data_skip(a);
            continue;
        }
        QDir().mkpath(QFileInfo(target).absolutePath());
        QFile out(target);
        if (!out.open(QIODevice::WriteOnly)) {
            *error = out.errorString();
            ok = false;
            break;
        }
        for (;;) {
            const la_ssize_t n = archive_read_data(a, buffer.data(), size_t(buffer.size()));
            if (n == 0)
                break;
            if (n < 0) {
                *error = QString::fromUtf8(archive_error_string(a));
                ok = false;
                break;
            }
            total += n;
            if (total > kMaxUnpacked || (total > kRatioFrom && total > archiveSize * kMaxRatio)) {
                *error = QStringLiteral("archive too large");
                ok = false;
                break;
            }
            if (room >= 0 && total > room) {
                *error = QStringLiteral("not enough free disk space");
                ok = false;
                break;
            }
            if (out.write(buffer.constData(), n) != n) {
                *error = out.errorString();
                ok = false;
                break;
            }
        }
        // What was still in memory: a disk that is full may say so only now.
        if (ok && !out.flush()) {
            *error = out.errorString();
            ok = false;
        }
    }
    archive_read_free(a);
    return ok;
}

} // namespace emuji::importer
