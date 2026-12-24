// SPDX-License-Identifier: GPL-3.0-or-later
// Disc images and game headers of every console. The first byte picks the
// file's extension, the rest is the file.
#include "fuzz.h"

#include "core/DiscImage.h"

using namespace emuji;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    static const char *const exts[] = {"iso", "bin", "cso", "chd", "pbp", "gcm", "rvz", "wbfs",
                                       "gcz", "ciso", "3ds", "pkg", "sfo", "zso"};
    if (size < 1)
        return 0;
    const QString ext = QString::fromLatin1(exts[data[0] % std::size(exts)]);
    const QString path = fuzz::write(QStringLiteral("game.") + ext,
                                     QByteArray::fromRawData(reinterpret_cast<const char *>(data + 1), qsizetype(size - 1)));
    const QString sys = disc::detectSystem(path);
    REQUIRE(sys.isEmpty() || sys == u"psp" || sys == u"ps2" || sys == u"psx" || sys == u"ps3" || sys == u"gc" || sys == u"wii");
    disc::gameCode(path);
    disc::pspSerial(path);
    REQUIRE(disc::nintendoDiscId(path).size() <= 6);
    disc::ps3Serial(path);
    disc::pbpTitle(path);
    disc::pkgSystem(path);
    REQUIRE(disc::ctrHeader(path).productCode.size() <= 16);
    disc::sfoText(path, "TITLE");
    disc::sfoText(path, "TITLE_ID");
    return 0;
}
