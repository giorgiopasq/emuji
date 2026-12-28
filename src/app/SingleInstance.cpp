// SPDX-License-Identifier: GPL-3.0-or-later
#include "SingleInstance.h"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QLoggingCategory>
#include <QStandardPaths>
#include <QTimer>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

Q_LOGGING_CATEGORY(lcInstance, "emuji.instance")

namespace emuji {

namespace {
constexpr int kMaxMessage = 64 * 1024;
constexpr int kAnswerTimeout = 10000; // closing with a big save, a slow disk
const QByteArray kTaken = QByteArrayLiteral("ok\n");

QString meetingDir()
{
#ifndef _WIN32
    // Every Flatpak has a runtime folder of its own, but for this part of it.
    const QString id = qEnvironmentVariable("FLATPAK_ID");
    const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (!id.isEmpty() && QDir(runtime + QStringLiteral("/app/") + id).exists())
        return runtime + QStringLiteral("/app/") + id;
    if (!runtime.isEmpty())
        return runtime;
#endif
    return QDir::tempPath();
}
} // namespace

SingleInstance::SingleInstance(QObject *parent)
    : QObject(parent)
{
}

SingleInstance::~SingleInstance() = default;

QString SingleInstance::serverName()
{
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (const auto where : {QStandardPaths::GenericConfigLocation, QStandardPaths::GenericDataLocation})
        hash.addData(QDir(QStandardPaths::writableLocation(where)).absolutePath().toUtf8() + '\n');
    const QString name = QStringLiteral("emuji-") + QString::fromLatin1(hash.result().toHex().left(16));
#ifdef _WIN32
    return name; // a named pipe
#else
    return meetingDir() + u'/' + name;
#endif
}

SingleInstance::Answer SingleInstance::handOver(const QByteArray &message)
{
    QLocalSocket socket;
    socket.connectToServer(serverName());
    if (!socket.waitForConnected(1000))
        return Answer::Nobody;
#ifdef _WIN32
    // This one was started by the user, so it may give its place in front away.
    AllowSetForegroundWindow(ASFW_ANY);
#endif
    socket.write(message);
    QElapsedTimer t;
    t.start();
    QByteArray answer;
    while (t.elapsed() < kAnswerTimeout) {
        if (socket.waitForReadyRead(200))
            answer += socket.readAll();
        if (answer.startsWith(kTaken))
            return Answer::Taken;
        if (socket.state() != QLocalSocket::ConnectedState)
            return Answer::Gone;
    }
    return Answer::Silent;
}

bool SingleInstance::acquire(const QString &path, bool resume)
{
    // Two starts at the same moment: one at a time from here on.
    QLockFile lock(meetingDir() + u'/' + QFileInfo(serverName()).fileName() + QStringLiteral(".lock"));
    lock.setStaleLockTime(2 * kAnswerTimeout);
    if (!lock.tryLock(kAnswerTimeout + 5000))
        qCWarning(lcInstance) << "Start lock not obtained:" << lock.error();

    const QByteArray message = QJsonDocument(QJsonObject{{QStringLiteral("path"), path},
                                                         {QStringLiteral("resume"), resume},
                                                         {QStringLiteral("token"), qEnvironmentVariable("XDG_ACTIVATION_TOKEN")}})
                                   .toJson(QJsonDocument::Compact)
        + '\n';
    const Answer answer = handOver(message);
    if (answer == Answer::Taken)
        return false;
    if (answer == Answer::Silent)
        qCWarning(lcInstance) << "Another Emuji window is open but doesn't answer";

    m_server = std::make_unique<QLocalServer>();
    m_server->setSocketOptions(QLocalServer::UserAccessOption); // this user only
    // The one left by an Emuji that crashed. Not that of one that is open but
    // doesn't answer: if it comes back it is still the one to talk to.
    if (answer != Answer::Silent)
        QLocalServer::removeServer(serverName());
    if (!m_server->listen(serverName())) {
        // Never a reason not to start.
        qCWarning(lcInstance) << "Later starts can't be recognised:" << m_server->errorString();
        m_server.reset();
        return true;
    }
    connect(m_server.get(), &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *socket = m_server->nextPendingConnection())
            incoming(socket);
    });
    return true;
}

void SingleInstance::incoming(QLocalSocket *socket)
{
    connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
    if (m_closing)
        return;
    auto read = [this, socket] {
        if (m_closing)
            return;
        if (!socket->canReadLine()) {
            if (socket->bytesAvailable() > kMaxMessage)
                socket->abort();
            return;
        }
        const QJsonObject request = QJsonDocument::fromJson(socket->readLine(kMaxMessage)).object();
        socket->disconnect(this);
        if (request.isEmpty())
            return socket->abort();
        socket->write(kTaken);
        socket->flush();
        socket->disconnectFromServer();
        Q_EMIT requested(request.value(u"path").toString(), request.value(u"resume").toBool(true),
                         request.value(u"token").toString());
    };
    connect(socket, &QLocalSocket::readyRead, this, read);
    QTimer::singleShot(kAnswerTimeout, socket, [socket] { socket->abort(); });
    if (socket->bytesAvailable() > 0)
        read();
}

} // namespace emuji
