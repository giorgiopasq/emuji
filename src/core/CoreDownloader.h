// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - downloads a missing emulator core.
//
// Emulators come from the emuji-cores repository: built by its CI from
// pinned sources, listed with their SHA-256 in index.json. When a game needs
// a core that is not installed, Emuji takes the system's preferred one from
// that list, checks it, unpacks it into ~/.local/share/emuji/cores (with any
// support files it needs) and starts the game. Cores there take precedence
// over the distribution's ones.
#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

#include <functional>

class QNetworkAccessManager;
class QNetworkReply;

namespace emuji {

struct SystemDef;

class CoreDownloader : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")

    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged) // 0..1, -1 unknown
    Q_PROPERTY(QString systemName READ systemName NOTIFY busyChanged)

public:
    explicit CoreDownloader(QObject *parent = nullptr);

    bool busy() const { return m_busy; }
    double progress() const { return m_progress; }
    QString systemName() const { return m_systemName; }

    // System id whose core is missing for this game, or empty.
    Q_INVOKABLE QString missingCoreFor(const QString &gamePath) const;
    // Downloads the core for a system; `context` is handed back in finished().
    Q_INVOKABLE void download(const QString &systemId, const QString &context);
    Q_INVOKABLE void cancel();
    // Looks once, in the background, for newer builds of the cores Emuji
    // downloaded itself (a .json record beside them): those are fetched again
    // before their next game, through missingCoreFor.
    void checkUpdates();

    // Extracts the first file of a zip archive (stored or deflated).
    static QByteArray unzipFirst(const QByteArray &zip, QString *name, QString *error);
    // Walks every file of a zip archive; the callback returns false to stop.
    static bool unzipEach(const QByteArray &zip,
                          const std::function<bool(const QString &name, const QByteArray &data)> &fn,
                          QString *error);
    // Unpacks a whole archive below `dir`, refusing paths that escape it.
    static bool unzipTo(const QByteArray &zip, const QString &dir, QString *error);

Q_SIGNALS:
    void busyChanged();
    void progressChanged();
    void finished(bool ok, const QString &error, const QString &context);

private:
    void fetchIndex();
    void fetchCore();
    void coreReady();
    void fetchAssets();
    void done(bool ok, const QString &error);

    QNetworkAccessManager *m_net;
    QPointer<QNetworkReply> m_reply;
    bool m_busy = false;
    double m_progress = -1;
    QString m_systemName;
    QString m_systemId;
    QString m_context;
    QJsonObject m_entry; // the chosen core in index.json
    bool isOutdated(const SystemDef &system) const;
    QSet<QString> m_outdated; // library file names with a newer build published
};

} // namespace emuji
