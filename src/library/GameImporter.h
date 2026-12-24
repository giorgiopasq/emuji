// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - "Add games": files the user downloaded, put where the library finds
// them. Archives (.zip, .7z, .rar) are unpacked, the system is recognised
// from the content, each game goes to Games/<system name>/ (a folder of its
// own when it is several files) and a missing .cue is written for .bin discs.
#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariantList>

#include <functional>

namespace emuji {

class GameImporter : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)

public:
    explicit GameImporter(QObject *parent = nullptr);
    ~GameImporter() override;

    bool busy() const { return m_busy; }
    QString status() const { return m_status; }

    // Where the file dialog opens: the user's Downloads folder.
    Q_INVOKABLE QUrl downloadsFolder() const;
    // The name filters for the file dialog: games and archives.
    Q_INVOKABLE QStringList nameFilters() const;
    Q_INVOKABLE QStringList biosNameFilters() const;
    // Onboarding: one BIOS file for one system ("psx", "ps2"). status:
    // "bios" (placed), "biosExists", "wrong" (not that console's BIOS), "error".
    Q_INVOKABLE QVariantMap addBios(const QUrl &file, const QString &systemId, const QString &gamesDir);
    // A BIOS for this system is in place.
    Q_INVOKABLE bool biosPresent(const QString &systemId) const;
    // Imports the files (and folders) into gamesDir, in the background; ends
    // with finished(results): one entry per game or file left out, with
    // "name", "system", "status" (added, exists, unknown, error) and "detail".
    Q_INVOKABLE void importFiles(const QList<QUrl> &urls, const QString &gamesDir);

    using Progress = std::function<void(const QString &)>;
    // The work itself, synchronous (the tests call it directly).
    static QVariantList importNow(const QStringList &paths, const QString &gamesDir, const Progress &progress = {});

Q_SIGNALS:
    void busyChanged();
    void statusChanged();
    void finished(const QVariantList &results);

private:
    static QVariantList importArchive(const QString &input, const QString &gamesDir, const Progress &progress);
    static QVariantList importLoose(const QString &input, const QString &gamesDir, const Progress &progress);

    bool m_busy = false;
    QString m_status;
};

} // namespace emuji
