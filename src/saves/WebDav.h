// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - the little of WebDAV that the sync of the saves needs. Calls wait
// for their answer: made from a thread of their own, never the interface's.
#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QUrl>

#include <atomic>
#include <memory>

class QNetworkAccessManager;
class QNetworkReply;

namespace emuji {

class WebDav
{
public:
    enum class Error {
        None,
        Offline,  // no answer: no network, server down, too slow
        Refused,  // user or password not accepted
        NotDav,   // that address isn't a WebDAV folder
        Unsafe,   // its certificate can't be trusted
        Moved,    // it answers from another address: the password doesn't follow
        Full,     // no space left there
        Stopped,
        Other,
    };
    struct Entry {
        QString etag; // or date and size, where the server has none
        qint64 size = 0;
    };

    WebDav(const QUrl &folder, const QString &user, const QString &password, const std::atomic<bool> *stop = nullptr);
    ~WebDav();

    // Files of the folder, by name. The folder (not its parents) is made if
    // `create` and it isn't there.
    bool list(QHash<QString, Entry> *files, bool create);
    bool get(const QString &name, const QString &toFile);
    // A new file, whole or not at all: sent under another name (never ".part":
    // Nextcloud keeps it for itself and answers 400), then moved to its own. Never over another: if there is one it is the same (names are of
    // the content), and that will do. `files`: the folder, afterwards.
    bool put(const QString &name, const QString &file, QHash<QString, Entry> *files);

    bool remove(const QString &name);

    // Stops waiting, all calls together, after this long (0: never).
    void setDeadline(int ms);
    Error error() const { return m_error; }
    void setError(Error e, const QString &detail) { m_code = 0; fail(e, detail); }
    QString detail() const { return m_detail; } // for the log
    int code() const { return m_code; } // the answer that was an error; 0: none came

    // Whether a password may be sent there: https, or http inside the house.
    static bool acceptable(const QUrl &url);

private:
    QByteArray call(const QByteArray &verb, const QUrl &url, int *status, const QList<std::pair<QByteArray, QByteArray>> &headers = {},
                    const QByteArray &body = {}, const QString &fromFile = {}, const QString &toFile = {});
    QUrl urlOf(const QString &name) const;
    bool fail(Error e, const QString &detail);

    QUrl m_folder;
    QString m_user, m_password;
    const std::atomic<bool> *m_stop;
    std::unique_ptr<QNetworkAccessManager> m_net;
    qint64 m_deadline = 0;
    Error m_error = Error::None;
    int m_code = 0;
    QString m_detail;
};

} // namespace emuji
