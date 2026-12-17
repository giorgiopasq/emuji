// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - automatic cover art.
//
// For each game:
//  1. identify it: CRC32 of the file against the system's No-Intro / Redump
//     DAT from libretro-database; if the hash is unknown (or the file is a
//     disc image, too big to hash), match the file name against the DAT
//     names, preferring European releases;
//  2. download the box art from libretro-thumbnails;
//  3. cache it in ~/.cache/emuji/covers/<system>/<game>.png.
// Games with no cover are remembered for a week so we do not ask again on
// every start.
#pragma once

#include <QHash>
#include <QMultiHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>

#include <deque>
#include <memory>

class QNetworkAccessManager;

namespace emuji {

struct SystemDef;

class CoverFetcher : public QObject {
    Q_OBJECT

public:
    struct Request {
        QString path;     // game file
        QString systemId;
        QString gameId;   // file base name, used as cache key
        QString lookup;   // file that identifies the game, if not `path` (first disc of a set)
    };

    explicit CoverFetcher(QObject *parent = nullptr);
    ~CoverFetcher() override;

    void setEnabled(bool on) { m_enabled = on; }

    // Cached cover for this game, or empty.
    static QString cachedCover(const QString &systemId, const QString &gameId);
    // Official title from a previous identification, or empty.
    static QString cachedTitle(const QString &systemId, const QString &gameId);

    // Database names for a game code, from the cached DAT (empty if the
    // DAT has not been downloaded yet).
    static QStringList namesForSerial(const QString &systemId, const QString &serial);

    void request(const Request &r);
    // Only the official name (for games whose cover the user chose).
    void requestTitle(const Request &r);
    // Forgets any cached result for this game and looks it up again.
    void retry(const Request &r);
    void cancelAll();

Q_SIGNALS:
    // coverPath empty: no cover found. title: official name (may be empty).
    void coverReady(const QString &gamePath, const QString &coverPath, const QString &title);
    // The list of wrong boxes changed for these systems: their cached covers
    // were removed and should be requested again.
    void fixesChanged(const QStringList &systems);
    void titleReady(const QString &path, const QString &title);

public:
    // Parsed DAT: hash -> name, normalized title -> names.
    struct Index {
        QHash<quint32, QString> byCrc;
        QMultiHash<QString, QString> byTitle;
        QMultiHash<QString, QString> bySerial; // game code from the cartridge header (GBA, NDS)
    };

private:
    struct Job {
        Request req;
        QStringList candidates; // DAT names to try, best first
        int next = 0;
        int attempts = 0; // network failures so far
        bool followed = false; // the current name came from a link
        bool titleOnly = false; // only the official name (the cover is the user's)
    };

    void pump();
    void updateCoverFixes();
    void ensureIndex(const QString &systemId);
    void identify(Job job);
    void fetchNext(std::shared_ptr<Job> job);
    void finishTitle(const Job &job);
    static QString officialTitle(const QString &datName);
    void finish(const Job &job, const QString &coverPath, const QString &title);

    QNetworkAccessManager *m_net;
    bool m_enabled = true;
    int m_generation = 0;
    int m_active = 0;
    std::deque<Job> m_waiting;                 // waiting for their system's index
    QHash<QString, std::shared_ptr<const Index>> m_indexes;
    QSet<QString> m_indexLoading;
    QSet<QString> m_inFlight;                  // game paths being processed
};

// Exposed for tests.
QString normalizeTitle(const QString &name);
// The name without what dumping tools add ("Final Fantasy XIII.dec" -> "Final Fantasy XIII").
QString stripDumpSuffix(const QString &name);
QString thumbnailFileName(const QString &datName);

} // namespace emuji
