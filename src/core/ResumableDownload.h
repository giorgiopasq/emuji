// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - a large download to a file that survives dropped connections:
// after a break it asks for the rest only (HTTP Range) and appends it; if
// the server answers with the whole file instead, it starts the file over
// rather than append the wrong bytes. A few tries, each a little later.
// Used for system software from Sony, whose servers drop connections now
// and then; the caller still checks what arrived (size, SHA-256).
#pragma once

#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>

class QFile;
class QNetworkAccessManager;
class QNetworkReply;

namespace emuji {

class ResumableDownload : public QObject {
    Q_OBJECT
public:
    ResumableDownload(QNetworkAccessManager *net, const QUrl &url, const QString &path, qint64 maxSize,
                      QObject *parent = nullptr);
    ~ResumableDownload() override;

    void setMaxAttempts(int n) { m_maxAttempts = n; }
    void setRetryDelayMs(int ms) { m_retryDelayMs = ms; }
    // Starts from nothing: whatever is at `path` is replaced.
    void start();
    void abort();

    // Whether some of the file came from a resumed connection.
    bool resumed() const { return m_resumed; }

Q_SIGNALS:
    void progress(qint64 got, qint64 total);
    // ok: the file is complete at `path` (as far as the server said).
    // cancelled: abort() was called. error: why it failed, otherwise.
    void finished(bool ok, bool cancelled, const QString &error);

private:
    void request(qint64 from);
    void onFinished();

    QNetworkAccessManager *m_net;
    QUrl m_url;
    QString m_path;
    qint64 m_maxSize;
    int m_maxAttempts = 5;
    int m_retryDelayMs = 2000;
    int m_attempt = 0;
    bool m_resumed = false;
    bool m_aborted = false;
    qint64 m_from = 0;
    bool m_checkedStatus = false;
    qint64 m_logged = 0;
    QString m_writeError; // set when the disk refused a write
    QFile *m_file = nullptr;
    QPointer<QNetworkReply> m_reply;
};

} // namespace emuji
