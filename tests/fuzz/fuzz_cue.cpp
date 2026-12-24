// SPDX-License-Identifier: GPL-3.0-or-later
// Cue sheets and playlists, beside a disc image: what they name must stay in
// their folder, whatever they say.
#include "fuzz.h"

#include "core/DiscImage.h"
#include "core/ResumeManifest.h"
#include "library/import/GameDetector.h"

using namespace emuji;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 1)
        return 0;
    static const QString bin = [] {
        fuzz::write(QStringLiteral("../emuji-fuzz-outside.bin"), "x");
        fuzz::write(QStringLiteral("Game (Track 2).bin"), QByteArray(2352, '\0'));
        return fuzz::write(QStringLiteral("Game.bin"), QByteArray(2048 * 20, '\0'));
    }();
    const QString ext = QStringList{QStringLiteral("cue"), QStringLiteral("m3u"), QStringLiteral("ccd")}.at(data[0] % 3);
    const QString list = fuzz::write(QStringLiteral("Game.") + ext,
                                     QByteArray::fromRawData(reinterpret_cast<const char *>(data + 1), qsizetype(size - 1)));
    const QString root = QDir::cleanPath(fuzz::folder()) + u'/';
    for (const QString &f : importer::cueFiles(list))
        REQUIRE(QDir::cleanPath(f).startsWith(root));
    for (const QString &f : resume::gameFiles(list))
        REQUIRE(QDir::cleanPath(f).startsWith(root));
    for (const importer::Unit &u : importer::unitsOf({list, bin}, false)) {
        for (const QString &f : u.files)
            REQUIRE(QDir::cleanPath(f).startsWith(root));
        importer::systemOf(u);
    }
    disc::detectSystem(list);
    disc::gameCode(list);
    QFile::remove(list);
    return 0;
}
