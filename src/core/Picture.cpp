// SPDX-License-Identifier: GPL-3.0-or-later
#include "Picture.h"

#include "SystemCatalog.h"
#include "WriteWhole.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace emuji::picture {

Gpu gpuClass(const QString &renderer)
{
    static const auto i = QRegularExpression::CaseInsensitiveOption;
    static const QRegularExpression software(QStringLiteral("llvmpipe|softpipe|swrast|swiftshader|lavapipe|software|GDI Generic|Basic Render"), i);
    static const QRegularExpression discrete(QStringLiteral("NVIDIA|GeForce|Quadro|\\bRTX\\b|\\bGTX\\b|nouveau|\\bNV\\d|Radeon (RX|Pro|VII|R9|HD)|\\bArc\\b.*\\b[AB]\\d{3}"), i);
    // "Radeon RX Vega 11 Graphics" is in the processor.
    static const QRegularExpression inside(QStringLiteral("Vega \\d+ Graphics|Radeon(\\(TM\\))? Graphics|Radeon(\\(TM\\))? \\d{3}M\\b|Tegra"), i);
    if (renderer.isEmpty() || renderer.contains(software))
        return Gpu::Software;
    return renderer.contains(discrete) && !renderer.contains(inside) ? Gpu::Discrete : Gpu::Integrated;
}

// The first step that fills the screen; one a hair short of it does.
static int enough(const Steps &s, int screenLines)
{
    if (screenLines <= 0)
        screenLines = 1080;
    for (int n = 0; n < s.values.size(); ++n)
        if (s.values.at(n).first * s.lines >= screenLines * 0.97)
            return n;
    return int(s.values.size()) - 1;
}

static int upTo(const Steps &s, double scale)
{
    int best = 0;
    for (int n = 0; n < s.values.size(); ++n)
        if (s.values.at(n).first <= scale + 1e-6)
            best = n;
    return best;
}

int choose(const Steps &s, Gpu gpu, int screenLines, const Learned &learned)
{
    const int target = enough(s, screenLines);
    if (gpu == Gpu::Software)
        return 0;
    if (learned.scale > 0)
        return std::min(target, upTo(s, learned.scale));
    return std::min(target, upTo(s, gpu == Gpu::Discrete ? s.discrete : s.integrated));
}

void Session::add(double speed, double load)
{
    ++m_count;
    m_slow += speed < 0.96;
    m_speed += speed;
    m_load += load;
}

Learned Session::lesson(const Steps &s, int used, int screenLines, const Learned &before) const
{
    if (m_count < 6 || used < 0 || used >= s.values.size()) // a minute
        return before;
    Learned now = before;
    const double speed = m_speed / m_count, load = m_load / m_count, scale = s.values.at(used).first;
    if (m_slow * 4 >= m_count) {
        // Slow one time in four or more.
        if (now.settled)
            return now;
        if (now.slowness > 0 && scale < now.ceiling && speed < now.slowness + 0.03) {
            // With less detail it goes no faster: back to where it was.
            now.scale = now.ceiling;
            now.settled = true;
            return now;
        }
        if (used == 0)
            return now;
        now.ceiling = scale;
        now.slowness = speed;
        now.scale = s.values.at(used - 1).first;
        return now;
    }
    // Room for the next step? It takes at most as many times longer as it has
    // more pixels.
    if (m_slow == 0 && !now.settled && used + 1 < s.values.size() && used < enough(s, screenLines)) {
        const double next = s.values.at(used + 1).first;
        if ((now.ceiling <= 0 || next < now.ceiling - 1e-6) && load * (next * next) / (scale * scale) < 0.75) {
            now.scale = next;
            return now;
        }
    }
    if (now.scale > 0 || now.ceiling > 0)
        now.scale = std::max(now.scale, scale);
    return now;
}

static QString file() { return Paths::appDataDir() + QStringLiteral("/picture.json"); }

static QJsonObject readAll()
{
    QFile f(file());
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}

static QString idOf(const QString &game, const QString &gpu) { return game + QStringLiteral(" @ ") + gpu; }

Learned recall(const QString &game, const QString &gpu, const QString &core)
{
    const QJsonObject o = readAll().value(idOf(game, gpu)).toObject();
    if (o.value(QStringLiteral("core")).toString() != core)
        return {o.value(QStringLiteral("scale")).toDouble(), 0, 0, false};
    return {o.value(QStringLiteral("scale")).toDouble(), o.value(QStringLiteral("ceiling")).toDouble(),
            o.value(QStringLiteral("slowness")).toDouble(), o.value(QStringLiteral("settled")).toBool()};
}

void remember(const QString &game, const QString &gpu, const QString &core, const Learned &l)
{
    QJsonObject all = readAll();
    all.insert(idOf(game, gpu), QJsonObject{{QStringLiteral("scale"), l.scale}, {QStringLiteral("ceiling"), l.ceiling},
                                            {QStringLiteral("slowness"), l.slowness}, {QStringLiteral("settled"), l.settled}, {QStringLiteral("core"), core}});
    writeWhole(file(), QJsonDocument(all).toJson(QJsonDocument::Compact));
}

} // namespace emuji::picture
