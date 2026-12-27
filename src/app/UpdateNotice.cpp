// SPDX-License-Identifier: GPL-3.0-or-later
#include "UpdateNotice.h"

#include "Settings.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSettings>
#include <QVersionNumber>

Q_LOGGING_CATEGORY(lcUpdate, "emuji.update", QtInfoMsg)

namespace emuji {

namespace {
const QString kLatest = QStringLiteral("updates/latest");
const QString kChecked = QStringLiteral("updates/checked");
constexpr qint64 kDay = 24 * 60 * 60;
constexpr qint64 kMaxAnswer = 2 << 20;

QVersionNumber versionOf(const QString &text)
{
    static const QRegularExpression plain(QStringLiteral("^\\d{1,4}\\.\\d{1,4}\\.\\d{1,4}$"));
    return plain.match(text).hasMatch() ? QVersionNumber::fromString(text) : QVersionNumber();
}
} // namespace

UpdateNotice::UpdateNotice(const Settings *settings, const QString &current, const QUrl &releases, QObject *parent)
    : QObject(parent)
    , m_settings(settings)
    , m_current(current)
    , m_releases(releases)
    , m_net(new QNetworkAccessManager(this))
{
    connect(settings, &Settings::updateNoticeChanged, this, [this] {
        Q_EMIT availableChanged();
        check();
    });
}

QString UpdateNotice::available() const
{
    if (!m_settings->updateNotice())
        return {};
    // Kept from the last time it was asked: Emuji itself may be newer by now.
    const QString latest = QSettings().value(kLatest).toString();
    return versionOf(latest) > versionOf(m_current) ? latest : QString();
}

QString UpdateNotice::newest(const QByteArray &releases, const QString &current)
{
    QVersionNumber best = versionOf(current);
    if (best.isNull())
        return {};
    QString found;
    for (const QJsonValue &v : QJsonDocument::fromJson(releases).array()) {
        const QJsonObject release = v.toObject();
        const QString tag = release.value(u"tag_name").toString();
        const QVersionNumber version = tag.startsWith(u'v') ? versionOf(tag.mid(1)) : QVersionNumber();
        if (release.value(u"draft").toBool() || version <= best)
            continue;
        best = version;
        found = tag.mid(1);
    }
    return found;
}

void UpdateNotice::check()
{
    const qint64 now = QDateTime::currentSecsSinceEpoch(), last = QSettings().value(kChecked).toLongLong();
    // (A clock put back doesn't stop it for years.)
    if (!m_settings->updateNotice() || (last <= now && now - last < kDay)) {
        Q_EMIT checked();
        return;
    }
    QNetworkRequest request(m_releases);
    request.setTransferTimeout(20000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setRawHeader("Accept", "application/vnd.github+json");
    QNetworkReply *reply = m_net->get(request);
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 got, qint64 total) {
        if (got > kMaxAnswer || total > kMaxAnswer)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, now] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() == QNetworkReply::NoError && status == 200) {
            const QByteArray list = reply->readAll();
            if (QJsonDocument::fromJson(list).isArray()) {
                const QString before = available();
                QSettings().setValue(kChecked, now);
                QSettings().setValue(kLatest, newest(list, m_current));
                if (available() != before)
                    Q_EMIT availableChanged();
                if (!available().isEmpty())
                    qCInfo(lcUpdate) << "Emuji" << available() << "has been published";
            }
        } else {
            qCInfo(lcUpdate) << "Could not ask for newer versions:" << reply->errorString();
        }
        Q_EMIT checked();
    });
}

} // namespace emuji
