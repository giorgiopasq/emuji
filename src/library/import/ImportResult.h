// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - "Add games": the outcome of one game or file, as the window shows
// it. status: added, exists, unknown, error; bios, biosExists for a BIOS.
#pragma once

#include <QString>
#include <QVariantMap>

namespace emuji::importer {

inline QVariantMap result(const QString &name, const QString &system, const QString &status, const QString &detail = {})
{
    return {{QStringLiteral("name"), name},
            {QStringLiteral("system"), system},
            {QStringLiteral("status"), status},
            {QStringLiteral("detail"), detail}};
}

} // namespace emuji::importer
