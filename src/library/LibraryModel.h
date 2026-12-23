// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - provisional game list: every file in the library folder whose
// extension belongs to a known system. The real library (identification by
// hash, cover art, collections) comes in phase 2; this is enough to make the
// folder chosen during onboarding useful right away.
#pragma once

#include <QAbstractListModel>
#include <QString>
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
    // Removes a game's files (its folder, when the folder holds this game
    // only): to the system trash, or deleted for good when permanently is
    // true. Saves and save states stay. Only games inside gamesDir. Empty on
    // success, otherwise what went wrong.
    // A game that is no longer at oldPath, found again after a rescan
    // (moved into another folder): its new path, or empty.
    Q_INVOKABLE QString movedGame(const QString &oldPath, const QString &gameId) const;
    Q_INVOKABLE bool fileExists(const QString &path) const;
    Q_INVOKABLE QString removeGame(const QString &gamePath, const QString &gamesDir, bool permanently = false);
    // Automatic cover download (on by default).
    void setCoverFetching(bool on);

Q_SIGNALS:
    void scanningChanged();
    void countChanged();
    // Renamed games were recognised and their saves followed them.
    void gamesRenamed(int count);

public:
    struct Entry {
        QString title;  // file name without extension
        QString gameId; // name used for saves: the title, or "<folder> - <title>" if titles collide
        QString path;
        QString systemId;
        QString systemName;
        QString resumeImage;
        QString cover;
        QString officialTitle;
        bool customCover = false;
        qint64 lastPlayed = 0;
        int discCount = 1;
        int discNumber = 0;
        QString identityPath; // file that identifies the game (first disc of a group); empty = path
        QString localCover;   // an image beside the game (its own folder), or empty
        bool localCoverNamed = false; // named for the game (wins over the downloaded box)
        QString userTitle;    // the name the user gave the game, or empty
        QString sortName;     // the user's "Sort as", or empty
    };
    // The user's "Sort as", else the game's place in its series
    // (data/series.json), else its title.
    static QString sortKey(const Entry &e);
    // The title Emuji gives a game by itself (no name of the user's).
    static QString automaticTitle(const Entry &e);
    // Title shown for a game: the user's, the database's, else the file
    // name without its release tags ("Final Fantasy XIII (Europe) (En,Fr)").
    static QString displayTitle(const Entry &e);
    static QString cleanTitle(const QString &fileTitle);

private:
    int rowOf(const QString &path) const; // -1 if not in the library
    void onCoverReady(const QString &path, const QString &cover, const QString &title);
    void requestCovers();
    void identifyGames(int generation);
    static QString recentFile();
public:
    static QString recentFileForRead() { return recentFile(); }
private:
    void applyRenames(int count);

    class CoverFetcher *m_covers = nullptr;
    QVector<Entry> m_entries;
    bool m_scanning = false;
    std::shared_ptr<std::atomic<int>> m_generation = std::make_shared<std::atomic<int>>(0);
};

} // namespace emuji
