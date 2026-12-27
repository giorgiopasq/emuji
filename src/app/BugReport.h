// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - "Report a problem": what happened, in the user's words, what the
// computer is and the logs (with the user's name taken out of the paths),
// sent to Emuji's own server. Nothing leaves before send(), which only the
// button calls. What is shown and what is sent are the same snapshot, taken
// when the window opens.
#pragma once

#include <QByteArray>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;

namespace emuji {

class LibraryModel;
class Settings;

class BugReport : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool sending READ sending NOTIFY stateChanged)
    // The code of the report that arrived ("EMJ-..."), or why it didn't.
    Q_PROPERTY(QString reportId READ reportId NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    Q_PROPERTY(int maxMessageBytes READ maxMessageBytes CONSTANT)

public:
    // The server's limits, in bytes.
    static constexpr int kMaxMessage = 8000;
    static constexpr int kMaxSystem = 8000;
    static constexpr int kMaxZip = 1500000;

    // `server`: https only. No default, so that a test has to bring its own.
    BugReport(const Settings *settings, const LibraryModel *library, const QUrl &server, QObject *parent = nullptr);
    ~BugReport() override;

    bool sending() const { return !m_reply.isNull(); }
    QString reportId() const { return m_id; }
    QString error() const { return m_error; }
    int maxMessageBytes() const { return kMaxMessage; }

    // The window opens: system information and logs are read now, and stay
    // as they are until it opens again.
    Q_INVOKABLE void prepare();
    // Bytes the message takes, as sent.
    Q_INVOKABLE int messageBytes(const QString &message) const;
    // All that would be sent, line by line.
    Q_INVOKABLE QStringList preview(const QString &message, const QString &email, bool withLogs) const;
    Q_INVOKABLE void send(const QString &message, const QString &email, bool withLogs);
    // Stops a report on its way.
    Q_INVOKABLE void cancel();

    // What Emuji knows about this computer (English: the report goes to an
    // international project).
    QString systemInfo() const;
    // The user's name out of a text: home folders become ~.
    static QString anonymise(const QString &text);
    // system.txt, comment.txt and the logs that are not empty.
    QByteArray zip(const QString &message) const;
    void setTimeoutMs(int ms) { m_timeout.setInterval(ms); } // tests

Q_SIGNALS:
    void stateChanged();
    void stopped(); // cancelled or out of time: the rest of the report stays here

private:
    void finished(QNetworkReply *reply);
    void end(const QString &id, const QString &error);

    const Settings *m_settings;
    const LibraryModel *m_library;
    const QUrl m_server;
    QNetworkAccessManager *m_net;
    QPointer<QNetworkReply> m_reply;
    QTimer m_timeout;
    bool m_timedOut = false;
    QString m_id, m_error;
    QByteArray m_answer;

    QString m_system;
    QByteArray m_appLog, m_gameLog; // cleaned, UTF-8, cut to fit
};

} // namespace emuji
