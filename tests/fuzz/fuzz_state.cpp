// SPDX-License-Identifier: GPL-3.0-or-later
// Saved states: they come back from synced folders and other computers.
#include "fuzz.h"

#include "core/ResumeManifest.h"
#include "core/StateFile.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    using namespace emuji;
    const QByteArray file(reinterpret_cast<const char *>(data), qsizetype(size));
    const QString path = fuzz::write(QStringLiteral("auto.state"), file);
    const QByteArray raw = state::read(path);
    REQUIRE(raw.size() <= qsizetype(512) << 20);
    const QJsonObject note = state::note(path);
    resume::madeBy(fuzz::folder(), QStringLiteral("auto"));
    resume::check(fuzz::folder(), path, QStringLiteral("core 1"));
    // Whatever was read can be written again, and reads the same.
    if (raw.size() < 1 << 20) {
        const QByteArray again = state::pack(raw, note, {});
        const QString copy = fuzz::write(QStringLiteral("copy.state"), again);
        REQUIRE(state::read(copy) == raw);
        QJsonObject expected = note;
        expected.insert(QStringLiteral("picture"), QString());
        REQUIRE(state::note(copy) == expected);
    }
    return 0;
}
