// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - automatic cover art: the game databases (No-Intro and Redump DAT
// files) and how titles are compared.
#pragma once

#include <QByteArray>
#include <QHash>
#include <QMultiHash>
#include <QString>

#include <memory>

namespace emuji {

// Parsed DAT: hash -> name, normalized title -> names.
struct DatIndex {
    QHash<quint32, QString> byCrc;
    QMultiHash<QString, QString> byTitle;
    QMultiHash<QString, QString> bySerial; // game code from the cartridge header (GBA, NDS)
};

// Parses a clrmamepro DAT.
std::shared_ptr<const DatIndex> parseDat(const QByteArray &data);

QString normalizeTitle(const QString &name);
// The name without what dumping tools add ("Final Fantasy XIII.dec" -> "Final Fantasy XIII").
QString stripDumpSuffix(const QString &name);
QString thumbnailFileName(const QString &datName);

} // namespace emuji
