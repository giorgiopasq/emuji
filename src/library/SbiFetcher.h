// SPDX-License-Identifier: GPL-3.0-or-later
// LibCrypt data for PAL PlayStation discs.
//
// Some European PlayStation discs (LibCrypt) keep a key in the disc's
// subchannel, which a .bin/.cue copy loses: the emulator then needs the
// .sbi file beside the disc, and refuses the game without it. Those files
// are published by Redump, per disc and as one pack: before a PlayStation
// disc starts, Emuji looks it up in the pack (downloaded once, kept) by the
// disc's Redump names and puts the .sbi beside it. Discs without LibCrypt
// are not in the pack, and are left as they are.
#pragma once

#include <QObject>
#include <QtQml/qqmlregistration.h>
#include <QHash>
#include <QSet>
#include <QString>

#include <functional>

class QNetworkAccessManager;

namespace emuji {

class SbiFetcher : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
public:
    explicit SbiFetcher(QObject *parent = nullptr);

    // Is there a lookup to do before starting this game? PlayStation discs
    // (cue, chd, pbp, ccd, or a .m3u of them) with no .sbi beside them: files
    // lost on the way to another folder are put back. Once per session, or
    // again after a while if the pack could not be had.
    Q_INVOKABLE bool needsLookup(const QString &gamePath) const;
    // Looks the disc up and writes its .sbi if Redump has one; then
    // finished(context), whatever the outcome (the game starts anyway).
    Q_INVOKABLE void lookup(const QString &gamePath, const QString &context);

    // The .sbi for these names in a Redump pack, if any (for tests).
    static QByteArray findInPack(const QByteArray &pack, const QStringList &names, QString *found = nullptr);
    // Names the disc may have in Redump: its file name, the DAT's names
    // for its game code, but for those of its other discs (`number`: its
    // place in a .m3u, where its name doesn't say; 0: none).
    static QStringList candidateNames(const QString &gamePath, int number = 0);
    // Itself, or the discs of a .m3u.
    static QStringList discsOf(const QString &gamePath);
    static QString sbiPathFor(const QString &gamePath);

Q_SIGNALS:
    void finished(const QString &context);

private:
    int place(const QString &gamePath, const QByteArray &pack); // how many were written
    void download(int attempt, const std::function<void()> &then);

    QNetworkAccessManager *m_net = nullptr;
    QSet<QString> m_looked; // games already looked up this session
    QHash<QString, qint64> m_failed; // and when, if there was no pack to look in
};

} // namespace emuji
