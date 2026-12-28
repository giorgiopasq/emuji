// SPDX-License-Identifier: GPL-3.0-or-later
// How sharp the picture is drawn: chosen, then corrected by how it went.
#include <QCoreApplication>
#include <QTemporaryDir>

#include <cstdio>

#include "core/Picture.h"
#include "core/SystemCatalog.h"
#include "isolate.h"

using namespace emuji;
using namespace emuji::picture;

static int bad = 0;
static void check(bool ok, const char *what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    bad += !ok;
}
static Session played(double speed, double load, int windows = 12)
{
    Session s;
    for (int i = 0; i < windows; ++i)
        s.add(speed, load);
    return s;
}

int main(int argc, char **argv)
{
#ifndef _WIN32
    static const QTemporaryDir home;
    qputenv("XDG_DATA_HOME", QFile::encodeName(home.path()));
#endif
    QCoreApplication app(argc, argv);
    isolateData();
    int wrong = 0;
    for (const auto &[name, kind] : QList<std::pair<const char *, Gpu>>{
             {"NVIDIA GeForce RTX 5080 Laptop GPU/PCIe/SSE2", Gpu::Discrete}, {"NVIDIA GeForce GTX 1650/PCIe/SSE2", Gpu::Discrete},
             {"AMD Radeon RX 7600 (radeonsi, navi33, LLVM 19.1.1)", Gpu::Discrete}, {"AMD Radeon 890M Graphics (radeonsi, strix1, ACO)", Gpu::Integrated},
             {"AMD Radeon Graphics (radeonsi, renoir, LLVM 17)", Gpu::Integrated}, {"AMD Radeon(TM) Graphics", Gpu::Integrated},
             {"AMD Radeon RX Vega 11 Graphics (raven)", Gpu::Integrated}, {"AMD Custom GPU 0405 (radeonsi, vangogh)", Gpu::Integrated},
             {"Mesa Intel(R) UHD Graphics 620 (KBL GT2)", Gpu::Integrated}, {"Mesa Intel(R) Arc(tm) Graphics (MTL)", Gpu::Integrated},
             {"Mesa Intel(R) Arc(tm) A770 Graphics (DG2)", Gpu::Discrete}, {"Intel(R) Arc(TM) B580 Graphics", Gpu::Discrete},
             {"llvmpipe (LLVM 20.1.2, 256 bits)", Gpu::Software}, {"GDI Generic", Gpu::Software}, {"", Gpu::Software}})
        if (gpuClass(QString::fromUtf8(name)) != kind) {
            std::printf("     %s\n", name);
            ++wrong;
        }
    check(wrong == 0, "graphics cards are told apart");

    const auto &catalog = SystemCatalog::instance();
    int systems = 0;
    for (const SystemDef &d : catalog.systems()) {
        const Steps &s = d.resolution;
        if (!s.isValid())
            continue;
        ++systems;
        bool rising = true;
        for (int i = 1; i < s.values.size(); ++i)
            rising = rising && s.values.at(i).first > s.values.at(i - 1).first && !s.values.at(i).second.isEmpty();
        wrong += !rising || d.options.contains(s.key) || s.integrated < s.values.first().first || s.discrete < s.integrated;
    }
    check(wrong == 0 && systems == 9, "nine consoles, their steps in order, set in one place only");

    const Steps ps2 = catalog.byId(QStringLiteral("ps2"))->resolution, psp = catalog.byId(QStringLiteral("psp"))->resolution;
    auto at = [](const Steps &s, int n) { return s.values.at(n).first; };
    check(at(ps2, choose(ps2, Gpu::Integrated, 1080, {})) == 2 && at(ps2, choose(ps2, Gpu::Discrete, 1080, {})) == 4, "PlayStation 2: 2x on an integrated card, 4x on a real one");
    check(at(ps2, choose(ps2, Gpu::Discrete, 768, {})) == 2, "no more than the screen shows");
    check(at(psp, choose(psp, Gpu::Integrated, 1600, {})) == 4 && at(psp, choose(psp, Gpu::Discrete, 1440, {})) == 6, "PSP: as before, and more on a better screen");
    check(choose(psp, Gpu::Software, 2160, {}) == 0, "with no graphics card, the console's own");

    // Slow: a step less; then right.
    Learned l = played(0.8, 1.2).lesson(ps2, 2, 1440, {});
    check(l.scale == 2 && l.ceiling == 4 && at(ps2, choose(ps2, Gpu::Discrete, 1440, l)) == 2, "a slow game is drawn with less detail the next time");
    l = played(1, 0.1).lesson(ps2, 1, 1440, l);
    check(l.scale == 2, "and doesn't go up and down for ever");
    l = played(0.8, 1.2).lesson(ps2, 2, 1440, {});
    l = played(0.81, 1.2).lesson(ps2, 1, 1440, l);
    check(l.scale == 4 && l.settled && at(ps2, choose(ps2, Gpu::Discrete, 1440, l)) == 4, "if it didn't help, the detail comes back");
    check(played(0.8, 1.2).lesson(ps2, 2, 1440, l).scale == 4, "for good");
    // Room to spare: a step more, as far as the screen.
    l = played(1, 0.15).lesson(ps2, 1, 1440, {});
    check(l.scale == 4, "with room to spare, more detail");
    check(played(1, 0.4).lesson(ps2, 1, 1440, {}).scale == 0, "not when there is only a little");
    check(played(1, 0.05).lesson(psp, 3, 1080, {}).scale == 0, "nor past what the screen shows");
    check(played(0.5, 2, 4).lesson(ps2, 2, 1440, {}).scale == 0, "a few seconds say nothing");
    check(played(0.5, 2).lesson(ps2, 0, 1440, {}).scale == 0, "nothing below the console's own");

    remember(QStringLiteral("ps2/A"), QStringLiteral("card"), QStringLiteral("core 1"), {4, 8, 0.7, true});
    const Learned back = recall(QStringLiteral("ps2/A"), QStringLiteral("card"), QStringLiteral("core 1"));
    check(back.scale == 4 && back.ceiling == 8 && back.slowness == 0.7 && back.settled, "remembered");
    check(recall(QStringLiteral("ps2/A"), QStringLiteral("another card"), QStringLiteral("core 1")).scale == 0, "for that graphics card only");
    const Learned updated = recall(QStringLiteral("ps2/A"), QStringLiteral("card"), QStringLiteral("core 2"));
    check(updated.scale == 4 && updated.ceiling == 0 && !updated.settled, "an emulator updated: the same detail, and it is found out again");
    std::printf(bad ? "%d FAILED\n" : "all good\n", bad);
    return bad != 0;
}
