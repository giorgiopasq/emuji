// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - moving the Emuji folder: games, BIOS files and saves, to another
// folder or disk. On the same disk it is a change of name, done at once; on
// another one everything is copied, dates included (the resume points and the
// sync go by them), and the folder of before goes only when the new one is
// whole, on the disk for good and written in the settings, and of it only what
// was copied and is still the same. Cut short at any
// point, the next start goes on or cleans up.
#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>

namespace emuji {

class LibraryModel;
class SaveKeeper;
class Settings;

class FolderMover : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY changed) // 0-1; below 0: not known yet
    Q_PROPERTY(QString target READ target NOTIFY changed)

public:
    FolderMover(Settings *settings, LibraryModel *library, SaveKeeper *keeper, QObject *parent = nullptr);

    bool busy() const { return m_busy; }
    double progress() const { return m_progress; }
    QString target() const { return m_target; }

    // Into a folder the user chose; answered by finished().
    Q_INVOKABLE void moveTo(const QString &location);
    Q_INVOKABLE void stop() { m_stop = true; }

    enum class End { Moved, Stopped, SamePlace, Inside, Taken, NoSpace, BigFile, InUse, CannotWrite, CannotCopy };
    struct Result {
        End end = End::Moved;
        QString detail; // the file it stopped at
        qint64 needed = 0, available = 0;
        QStringList left; // in the folder of before: new or changed since, or not to be deleted
    };
    // The work itself, settings included (the tests call it directly).
    // `renaming`: false has the tests copy on one disk too.
    static Result move(const QString &from, const QString &location, const std::atomic<bool> &stop,
                       const std::function<void(double)> &progress = {}, bool renaming = true);
    // Where it would go: the place chosen if it is an empty "Emuji" folder,
    // else "Emuji" in it.
    static QString targetFor(const QString &location);
    // At start, before anything looks at the folder: a move cut short.
    static void recover();

Q_SIGNALS:
    void changed();
    // `error` empty: moved (or stopped by the user).
    void finished(bool moved, const QString &error);

private:
    static QString explain(const Result &r, const QString &target);

    Settings *m_settings;
    LibraryModel *m_library;
    SaveKeeper *m_keeper;
    bool m_busy = false;
    double m_progress = -1;
    QString m_target;
    std::atomic<bool> m_stop{false};
};

} // namespace emuji
