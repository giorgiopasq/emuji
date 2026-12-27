// SPDX-License-Identifier: GPL-3.0-or-later
// Writing what a player can't get back: a save is replaced whole or not at all.
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

#include <functional>

namespace emuji::saves {

struct File {
    QString path;
    QByteArray data;
};

// Replaces `file`, and with it the files that go beside it. All of them are
// written next to the old ones first, and none takes its place until every
// one is on disk: a full disk leaves the old set as it was.
// `file` goes first, and is the only one that counts: false means that it is
// still the old one, true that it is the new one. It must make sense whatever
// becomes of the others (a crash halfway, one of them in use), so whatever
// must be true together belongs inside it: see StateFile.h.
// `ready`, if given, is called when all is on disk and nothing has taken its
// place yet: false stops there.
bool writeWith(const File &file, const QList<File> &beside = {}, const std::function<bool()> &ready = {});

// Reads a save. True with its content, or with nothing when there is no such
// file; false when it is there, or may be, and can't be read whole (tried for
// about a second: a file can be in use for a moment).
bool read(const QString &path, QByteArray *content);

// Keeps `content` beside `path` as "<path>-<size>" ("Game.srm-32768"),
// never over a copy already there. True when a copy exists.
bool keepCopy(const QString &path, const QByteArray &content);

} // namespace emuji::saves
