// SPDX-License-Identifier: GPL-3.0-or-later
#include "ResumableDownload.h"
#include "ReplyCheck.h"

#include <QFile>
#include <QLoggingCategory>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>

Q_LOGGING_CATEGORY(lcResume, "emuji.coredownload")

namespace emuji {

ResumableDownload::ResumableDownload(QNetworkAccessManager *net, const QUrl &url, const QString &path,
                                     qint64 maxSize, QObject *parent)
    : QObject(parent), m_net(net), m_url(url), m_path(path), m_maxSize(maxSize)
{
}

ResumableDownload::~ResumableDownload()
{
    if (m_reply)
        m_reply->abort();
    delete m_file;
}

void ResumableDownload::start()
{
    m_attempt = 0;
    m_resumed = false;
    m_aborted = false;
    request(0);
}

void ResumableDownload::abort()
{
    m_aborted = true;
    if (m_reply)
        m_reply->abort();
}

void ResumableDownload::request(qint64 from)
{
    delete m_file;
    m_file = new QFile(m_path);
    // From the start: a new file. Resuming: written on from what arrived,
    // at an explicit position (not Append, which on Windows won't let the
    // file be cut back to nothing when the server sends it all again).
    if (!m_file->open(from > 0 ? QIODevice::ReadWrite : QIODevice::WriteOnly | QIODevice::Truncate)
        || (from > 0 && (m_file->size() != from || !m_file->seek(from)))) {
        Q_EMIT finished(false, false, QStringLiteral("cannot write to disk (%1: %2)").arg(m_path, m_file->errorString()));
        return;
    }
    m_from = from;
    m_checkedStatus = false;
    m_writeError.clear();
    QNetworkRequest req(m_url);
    req.setTransferTimeout(120000);
    if (from > 0)
        req.setRawHeader("Range", "bytes=" + QByteArray::number(from) + '-');
    m_reply = m_net->get(req);
    connect(m_reply, &QNetworkReply::readyRead, this, [this] {
        // An error's page is not a piece of the file.
        if (m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() >= 400) {
            m_reply->readAll();
            return;
        }
        if (!m_checkedStatus) {
            m_checkedStatus = true;
            // Asked for the rest, got the whole file (200, not 206): start
            // the file over with it rather than append it.
            const int status = m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (m_from > 0 && status != 206) {
                qCWarning(lcResume) << "Il server non riprende i download: riparto da zero";
                if (!m_file->resize(0) || !m_file->seek(0)) {
                    m_writeError = m_file->errorString();
                    m_reply->abort();
                    return;
                }
                m_from = 0;
            }
        }
        const QByteArray chunk = m_reply->readAll();
        // Disk full, or no longer writable: stop at once, and say so (not
        // a damaged download, not something another try would mend).
        if (m_file->write(chunk) != chunk.size()) {
            m_writeError = m_file->errorString();
            m_reply->abort();
            return;
        }
        if (m_file->size() > m_maxSize)
            m_reply->abort();
    });
    connect(m_reply, &QNetworkReply::downloadProgress, this, [this](qint64 got, qint64 total) {
        // In the log every 32 MB: a slow server and a stuck one look alike
        // otherwise.
        const qint64 at = m_from + got;
        if (at / (32 << 20) != m_logged) {
            m_logged = at / (32 << 20);
            qCInfo(lcResume) << "Ricevuti" << (at >> 20) << "MB" << (total > 0 ? "di" : "")
                             << (total > 0 ? QString::number((m_from + total) >> 20) + QStringLiteral(" MB") : QString());
        }
        Q_EMIT progress(at, total > 0 ? m_from + total : -1);
    });
    connect(m_reply, &QNetworkReply::finished, this, &ResumableDownload::onFinished);
}

void ResumableDownload::onFinished()
{
    QNetworkReply *reply = m_reply;
    reply->deleteLater();
    const bool tooBig = m_file->size() > m_maxSize;
    if (m_writeError.isEmpty() && !tooBig && reply->error() == QNetworkReply::NoError) {
        const QByteArray rest = reply->readAll();
        if (m_file->write(rest) != rest.size())
            m_writeError = m_file->errorString();
    }
    if (m_writeError.isEmpty() && !m_file->flush())
        m_writeError = m_file->errorString();
    const qint64 have = m_file->size();
    m_file->close();
    if (!m_writeError.isEmpty()) {
        qCWarning(lcResume) << "Download fermato: non riesco a scrivere" << m_path << m_writeError;
        Q_EMIT finished(false, false, QStringLiteral("cannot write to disk (%1)").arg(m_writeError));
        return;
    }

    if (m_aborted) {
        Q_EMIT finished(false, true, QStringLiteral("cancelled"));
        return;
    }
    if (tooBig) {
        Q_EMIT finished(false, false, QStringLiteral("larger than expected"));
        return;
    }
    if (arrivedWhole(reply, have - m_from)) {
        Q_EMIT finished(true, false, {});
        return;
    }
    const QString why = reply->error() == QNetworkReply::NoError ? QStringLiteral("connection closed before the end")
                                                                 : reply->errorString();
    // A dropped connection, a timeout, a server error: try again, from
    // what already arrived, a little later each time. Not there at all: no
    // use in asking again.
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status != 403 && status != 404 && status != 410 && ++m_attempt < m_maxAttempts) {
        qCWarning(lcResume).noquote() << "Download interrotto (" + why + "), tentativo"
                                      << m_attempt + 1 << "di" << m_maxAttempts << "da" << have << "byte";
        if (have > 0)
            m_resumed = true;
        QTimer::singleShot(m_retryDelayMs * m_attempt, this, [this, have] {
            if (!m_aborted)
                request(have);
            else
                Q_EMIT finished(false, true, QStringLiteral("cancelled"));
        });
        return;
    }
    Q_EMIT finished(false, false, why);
}

} // namespace emuji
