// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - provisional game list: every file in the library folder whose
// extension belongs to a known system. The real library (identification by
// hash, cover art, collections) comes in phase 2; this is enough to make the
// folder chosen during onboarding useful right away.
#pragma once

#include "LibraryEntry.h"

#include <QAbstractListModel>
#include <QString>
#include <QSet>
#include <QUrl>
#include <QVariantList>
#include <QVector>
#include <QtQml/qqmlregistration.h>

#include <atomic>
#include <memory>

namespace emuji {

class LibraryModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")

    Q_PROPERTY(bool scanning READ scanning NOTIFY scanningChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    // Sidebar: [{id, name, count}] for every playable system, in catalog order.
    Q_PROPERTY(QVariantList systems READ systems NOTIFY countChanged)

public:
    enum Role {
        TitleRole = Qt::UserRole + 1,
        PathRole,
        SystemIdRole,
        SystemNameRole,
        ResumeImageRole, // file:// URL of the auto-save screenshot, or empty
        CoverRole,       // file:// URL of the box art, or empty
        DisplayTitleRole, // official title when identified, else the file name
        CustomCoverRole,  // true when the user picked the cover
        GameIdRole,       // name of the game's saves
        LastPlayedRole,   // msecs since epoch, 0 = never
        DiscCountRole,    // > 1: several discs grouped into one game
        DiscNumberRole,   // a lone disc of a multi-disc game ("Disc 2"), else 0
        SortKeyRole       // what the library is ordered by: the user's "Sort as", else the title
    };

    explicit LibraryModel(QObject *parent = nullptr);
    ~LibraryModel() override;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    bool scanning() const { return m_scanning; }
    int count() const { return int(m_entries.size()); }
    QVariantList systems() const;

    // Rescans the folder in the background. Folders in `skip` are ignored.
    Q_INVOKABLE void rescan(const QString &folder, const QStringList &skip = {});
    // Refreshes the "resume" screenshots without rescanning.
    Q_INVOKABLE void refreshResumeImages();
    // Looks up the cover of one game again.
    Q_INVOKABLE void retryCover(const QString &path);
    Q_INVOKABLE bool hasCover(const QString &path) const;
    // Uses an image chosen by the user as the cover (any format Qt reads).
    // Records that a game was just started (for "Recently played").
    Q_INVOKABLE void markPlayed(const QString &gamePath, const QString &gameId);
    // Title shown for a game in the library, or empty if it isn't there.
    Q_INVOKABLE QString titleFor(const QString &gamePath) const;
    // The id of the system that plays it, or empty.
    Q_INVOKABLE QString systemOf(const QString &gamePath) const;
    // The user's own name for a game (kept with the saves, Saves/titles.json,
    // so it survives updates and moves to other computers). Empty: back to
    // the automatic name.
    Q_INVOKABLE void renameGame(const QString &gamePath, const QString &title);
    Q_INVOKABLE bool hasUserTitle(const QString &gamePath) const;
    // "Sort as": a name used only for the order ("Final Fantasy 1" for
    // Final Fantasy Origins); the title shown doesn't change. Empty: none.
    Q_INVOKABLE void setSortName(const QString &gamePath, const QString &name);
    Q_INVOKABLE QString sortNameFor(const QString &gamePath) const;
    // Emuji's language changed: titles shown in it (one cartridge, every
    // language) and the order that follows them are asked again.
    void languageChanged();
    Q_INVOKABLE bool setCustomCover(const QString &gamePath, const QUrl &image);
    // Back to the automatic cover.
    Q_INVOKABLE void resetCover(const QString &gamePath);
    // A game that is no longer at `path`: scans again and looks for the very
    // same file (its content, not its name) elsewhere in the Games folder.
    // Answered by movedGameFound().
    Q_INVOKABLE void findMovedGame(const QString &path, const QString &gameId, const QString &gamesDir);
    // Whether this game's saves are where it will look for them. Right after a
    // scan they may not be: a game just renamed is recognised by its content,
    // which takes a moment. Then ask for it with prepareGame(), answered by
    // gamePrepared().
    // The name of a game's saves, for one opened by its path alone (command
    // line, file manager). Meant for after the first scan.
    Q_INVOKABLE QString gameIdFor(const QString &path) const;
    Q_INVOKABLE bool scanned() const { return m_scanned && !m_scanning; }
    Q_INVOKABLE bool gameReady(const QString &path) const;
    Q_INVOKABLE void prepareGame(const QString &path);
    // Just before the game starts: whose the saves at `gameId` are is on disk
    // before the first of them. Empty, or why the game can't start.
    Q_INVOKABLE QString claimGame(const QString &path, const QString &gameId);
    Q_INVOKABLE bool fileExists(const QString &path) const;
    // Its folder is about to move: what goes on in the background is given up
    // (rescan() begins again).
    void standStill();

    // Removes a game's files: to the system trash, or deleted for good when
    // `permanently` is true. Its folder goes too when nothing else is in it.
    // Anything there that Emuji doesn't know to be the game's stays, unless
    // `withExtras`. Saves and save states stay. Only games inside gamesDir.
    // Empty on success, otherwise what went wrong.
    Q_INVOKABLE QString removeGame(const QString &gamePath, const QString &gamesDir, bool permanently = false,
                                   bool withExtras = false);
    // Those other files, as paths below gamesDir.
    Q_INVOKABLE QStringList removalExtras(const QString &gamePath, const QString &gamesDir) const;
    // Automatic cover download (on by default).
    void setCoverFetching(bool on);

Q_SIGNALS:
    void scanningChanged();
    void countChanged();
    // Every game of the last scan has been recognised, and its saves are at
    // its name (or will be tried again at the next scan).
    void identified();
    void movedGameFound(const QString &path, const QString &gameId); // empty: not found
    void gamePrepared(const QString &path);
    // The saves at this game's name are another's and can't be moved away.
    void savesInUse(const QString &path); // by another Emuji
    void savesNotReady(const QString &path, const QString &why);
    // Renamed games were recognised and their saves followed them.
    void gamesRenamed(int count);
    // Another game's saves were at a renamed game's new name: they are kept,
    // under the name `keptAs`.
    void savesSetAside(const QString &name, const QString &keptAs);

public:
    // A game is running: saves don't move until it ends.
    void setPlaying(bool playing);
    using Entry = LibraryEntry;
    static QString cleanTitle(const QString &fileTitle) { return emuji::cleanTitle(fileTitle); }

private:
    QString whyNot(const QString &path, bool later) const;
    QString savesFolder(const QString &path) const; // as shown to the user
    int rowOf(const QString &path) const; // -1 if not in the library
    void onCoverReady(const QString &path, const QString &cover, const QString &title);
    void requestCovers();
    void identifyGames(int generation);
    void identificationDone();
    void applyRenames(int count);

    class CoverFetcher *m_covers = nullptr;
    QVector<Entry> m_entries;
    bool m_scanning = false;
    bool m_scanned = false; // at least once
    bool m_playing = false;
    bool m_identifyLater = false; // when the running game ends
    bool m_identifying = false;
    bool m_identifyAgain = false; // something was left: also if the next scan finds nothing new
    QHash<QString, QString> m_settled; // file -> its stamp when its saves were put in place
    QString m_folder; // of the last scan
    QStringList m_skip;
    QSet<QString> m_toPrepare;
    struct Lost {
        QString systemId, gameId, fingerprint;
        bool wanted = false;
    } m_lost;
    std::shared_ptr<std::atomic<int>> m_generation = std::make_shared<std::atomic<int>>(0);
};

} // namespace emuji
