// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QNetworkReply>

namespace emuji {

// Whether all of the answer arrived: `got` bytes of it are here. Qt may report
// no error for a connection the server dropped half-way, and hand over a part
// as if it were the whole; the length the server announced tells. (Not known
// for compressed answers: Qt has already unpacked them.)
inline bool arrivedWhole(const QNetworkReply *reply, qint64 got)
{
    if (reply->error() != QNetworkReply::NoError)
        return false;
    const QVariant length = reply->header(QNetworkRequest::ContentLengthHeader);
    return !length.isValid() || reply->hasRawHeader("Content-Encoding") || got >= length.toLongLong();
}

} // namespace emuji
