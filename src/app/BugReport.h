// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - "Report a problem": what the computer is, the logs (with the
// user's name taken out of the paths) in a zip, and a GitHub issue opened
// already filled in, where the user only adds the zip.
#pragma once

#include <QObject>
#include <QVariantMap>
#include <QString>
#include <QtQml/qqmlregistration.h>

namespace emuji {

class LibraryModel;
class Settings;

class BugReport : public QObject
{
    Q_OBJECT

public:
    BugReport(const Settings *settings, const LibraryModel *library, QObject *parent = nullptr);

    // What Emuji knows about this computer, as shown and sent (English: the
    // report goes to an international project).
    Q_INVOKABLE QString systemInfo() const;
    // Writes emuji-report-<date>.zip (system information, the comment and,
    // with logs, the anonymised logs) to Downloads; opens the GitHub issue
    // page filled in and the folder with the zip. Returns the zip's path, or
    // empty if it could not be written (the page still opens).
    // {zip, opened (the browser), url (to copy when it didn't open)}.
    Q_INVOKABLE QVariantMap send(const QString &comment, bool withLogs);

    // The user's name out of a text: home folders become ~.
    static QString anonymise(const QString &text);
    // The zip alone, in folder: its path, or empty.
    QString writeZip(const QString &comment, bool withLogs, const QString &folder) const;
    // The GitHub page, filled in (zipName: the file to attach, or empty).
    // The end of emuji-core.log goes in only with withLogs.
    QString issueUrl(const QString &comment, const QString &zipName, bool withLogs = true) const;

private:
    QString logText(const char *name) const;

    const Settings *m_settings;
    const LibraryModel *m_library;
};

} // namespace emuji
