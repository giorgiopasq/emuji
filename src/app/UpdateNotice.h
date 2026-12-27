// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - says that a newer Emuji has been published; nothing else.
//
// Emuji updates its emulators, not itself: how it was installed (package,
// Flatpak, AppImage, installer) decides who may replace it, and its packages
// aren't signed yet. Without this, whoever has a version with a serious
// defect would never know there is another. Once a day it reads the public
// list of releases; it sends nothing, and can be turned off in the settings.
#pragma once

#include <QObject>
#include <QString>
#include <QUrl>

class QNetworkAccessManager;

namespace emuji {

class Settings;

class UpdateNotice : public QObject
{
    Q_OBJECT
    // "0.38.4", or empty: this one is the newest, as far as is known.
    Q_PROPERTY(QString available READ available NOTIFY availableChanged)
public:
    UpdateNotice(const Settings *settings, const QString &current, const QUrl &releases, QObject *parent = nullptr);

    QString available() const;
    // Asks, if allowed and not already done in the last day.
    void check();
    // The highest version in GitHub's list of releases that comes after
    // `current`; empty if none. Drafts and anything not "vX.Y.Z" don't count.
    static QString newest(const QByteArray &releases, const QString &current);

Q_SIGNALS:
    void availableChanged();
    void checked(); // an answer has arrived, or none will

private:
    const Settings *m_settings;
    QString m_current;
    QUrl m_releases;
    QNetworkAccessManager *m_net;
};

} // namespace emuji
