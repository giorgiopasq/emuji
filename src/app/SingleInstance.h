// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - one window at a time. A second start (a double click on a game with
// Emuji already open) hands the game to the first and leaves: two of them
// would write the same saves, the last one closed over the other's.
#pragma once

#include <QObject>
#include <QString>

#include <memory>

class QLocalServer;
class QLocalSocket;

namespace emuji {

class SingleInstance : public QObject
{
    Q_OBJECT
public:
    explicit SingleInstance(QObject *parent = nullptr);
    ~SingleInstance() override;

    // False: another Emuji is open and has taken the request, this one has to
    // leave. One that is closing is waited for: its saves are being written.
    // `path`: absolute, or empty to bring the window forward only.
    bool acquire(const QString &path, bool resume);

    // This one is about to end: a later start is no longer answered, it waits
    // for the end and takes its place.
    void closing() { m_closing = true; }

    // Where the two meet: the same for the same settings and saves folders.
    static QString serverName();

Q_SIGNALS:
    // From a later start. `token`: the desktop's permission to come forward.
    void requested(const QString &path, bool resume, const QString &token);

private:
    enum class Answer { Nobody, Taken, Gone, Silent };
    static Answer handOver(const QByteArray &message);
    void incoming(QLocalSocket *socket);

    std::unique_ptr<QLocalServer> m_server;
    bool m_closing = false;
};

} // namespace emuji
