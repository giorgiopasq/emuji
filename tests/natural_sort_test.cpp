// SPDX-License-Identifier: GPL-3.0-or-later
// The library's order: numbers and Roman numerals as numbers, not letters.
#include "library/NaturalSort.h"

#include <QCoreApplication>
#include <QStringList>

#include <algorithm>

#include <cstdio>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    int bad = 0;
    auto before = [&bad](const char *a, const char *b, const char *what) {
        const bool ok = emuji::naturalCompare(QString::fromUtf8(a), QString::fromUtf8(b)) < 0
                        && emuji::naturalCompare(QString::fromUtf8(b), QString::fromUtf8(a)) > 0;
        std::printf("%s %s: \"%s\" before \"%s\"\n", ok ? "ok  " : "FAIL", what, a, b);
        bad += ok ? 0 : 1;
    };
    before("Final Fantasy VI", "Final Fantasy VII", "Roman numerals");
    before("Final Fantasy VIII", "Final Fantasy IX", "Roman numerals: IX after VIII");
    before("Final Fantasy IX", "Final Fantasy Anthology", "a numbered game before a word");
    before("Final Fantasy 1", "Final Fantasy II", "a Sort as name with a digit among Roman numerals");
    before("Final Fantasy II", "Final Fantasy III", "Roman numerals II, III");
    before("Crash Bandicoot", "Crash Bandicoot 2 - Cortex Strikes Back", "the first one before the sequel");
    before("Crash Bandicoot 2 - Cortex Strikes Back", "Crash Bandicoot 3 - Warped", "2 before 3");
    before("Mega Man 2", "Mega Man 10", "numbers, not digits: 2 before 10");
    before("I Am Setsuna", "Ico", "a title's first word is a word, not a number");
    before("The Legend of Zelda - Link's Awakening DX", "The Legend of Zelda - Link's Awakening EX",
           "DX is a word, not 510");
    before("Sonic CD", "Sonic Colors", "CD is a word, not 400");
    std::printf("%s\n", emuji::romanValue(QStringLiteral("IIII")) == 0 && emuji::romanValue(QStringLiteral("XIV")) == 14
                            ? "ok   only regular numerals"
                            : "FAIL only regular numerals");
    bad += emuji::romanValue(QStringLiteral("IIII")) == 0 && emuji::romanValue(QStringLiteral("XIV")) == 14 ? 0 : 1;

    // Series in their order (data/series.json), with the titles of a real
    // library: shuffled, they must come out as listed.
    auto key = [](const QString &t) {
        const QString k = emuji::seriesKey(t);
        return k.isEmpty() ? t : k;
    };
    auto inOrder = [&](const QStringList &expected, const char *what) {
        QStringList got = expected;
        std::reverse(got.begin(), got.end());
        std::rotate(got.begin(), got.begin() + got.size() / 2, got.end());
        std::stable_sort(got.begin(), got.end(), [&](const QString &a, const QString &b) {
            return emuji::naturalCompare(key(a), key(b)) < 0;
        });
        const bool ok = got == expected;
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            for (const QString &t : got)
                std::printf("       %s  [%s]\n", qPrintable(t), qPrintable(key(t)));
        bad += ok ? 0 : 1;
    };
    inOrder({QStringLiteral("Pokemon - Versione Rossa"), QStringLiteral("Pokemon - Versione Blu"),
             QStringLiteral("Pokemon - Versione Gialla")},
            "Pokemon on Game Boy: Red, Blue, Yellow");
    inOrder({QStringLiteral("Pokemon - Versione Oro"), QStringLiteral("Pokemon - Versione Argento"),
             QStringLiteral("Pokemon - Versione Cristallo")},
            "Pokemon on Game Boy Color: Gold, Silver, Crystal");
    inOrder({QStringLiteral("Pokemon - Versione Rubino"), QStringLiteral("Pokemon - Versione Zaffiro"),
             QStringLiteral("Pokemon - Versione Smeraldo"), QStringLiteral("Pokemon - Versione Rosso Fuoco"),
             QStringLiteral("Pokemon - Versione Verde Foglia")},
            "Pokemon on Game Boy Advance: Ruby, Sapphire, Emerald, FireRed, LeafGreen");
    inOrder({QStringLiteral("Pokemon - Versione Diamante"), QStringLiteral("Pokemon - Versione Perla"),
             QStringLiteral("Pokemon - Versione Platino"), QStringLiteral("Pokemon - Versione Oro HeartGold"),
             QStringLiteral("Pokemon - Versione Argento SoulSilver"), QStringLiteral("Pokemon - Versione Nera"),
             QStringLiteral("Pokemon - Versione Bianca"), QStringLiteral("Pokemon - Versione Nera 2"),
             QStringLiteral("Pokemon - Versione Bianca 2")},
            "Pokemon on DS: Diamond to White 2");
    inOrder({QStringLiteral("Pokemon X"), QStringLiteral("Pokemon Y"), QStringLiteral("Pokemon Omega Ruby"),
             QStringLiteral("Pokemon Alpha Sapphire"), QStringLiteral("Pokemon Sun"), QStringLiteral("Pokemon Moon"),
             QStringLiteral("Pokemon Ultra Sun"), QStringLiteral("Pokemon Ultra Moon")},
            "Pokemon on 3DS: X to Ultra Moon");
    inOrder({QStringLiteral("Pokémon Red Version"), QStringLiteral("Pokemon - Blaue Edition"),
             QStringLiteral("Pokemon - Version Jaune - Edition Speciale Pikachu"), QStringLiteral("Pokemon Pinball")},
            "Pokemon in other languages, and a spin-off after the main games");
    inOrder({QStringLiteral("Final Fantasy Origins"), QStringLiteral("Final Fantasy Anthology - European Edition"),
             QStringLiteral("Final Fantasy VI"), QStringLiteral("Final Fantasy VII"), QStringLiteral("Final Fantasy VIII"),
             QStringLiteral("Final Fantasy IX")},
            "Final Fantasy on PlayStation: Origins (I) and Anthology (IV) in their place");
    inOrder({QStringLiteral("Final Fantasy"), QStringLiteral("Final Fantasy II"), QStringLiteral("Final Fantasy III"),
             QStringLiteral("Final Fantasy IV - The Complete Collection"), QStringLiteral("Crisis Core - Final Fantasy VII")},
            "Final Fantasy on PSP: I, II, III, IV, then Crisis Core after VII");
    inOrder({QStringLiteral("Final Fantasy Tactics Advance"), QStringLiteral("Final Fantasy I & II - Dawn of Souls"),
             QStringLiteral("Final Fantasy IV Advance"), QStringLiteral("Final Fantasy V Advance"),
             QStringLiteral("Final Fantasy VI Advance")},
            "Final Fantasy on Game Boy Advance: Tactics Advance, then Dawn of Souls, IV, V, VI");
    // Games inside a compilation, shown as that game and ordered as it.
    auto shown = [&bad](const char *official, const char *expected) {
        const QString got = emuji::shownTitle(QString::fromUtf8(official));
        const bool ok = got == QString::fromUtf8(expected);
        std::printf("%s shown as \"%s\" (got \"%s\")\n", ok ? "ok  " : "FAIL", expected, qPrintable(got));
        bad += ok ? 0 : 1;
    };
    shown("Final Fantasy Origins - Final Fantasy", "Final Fantasy (Origins)");
    shown("Final Fantasy Origins - Final Fantasy II", "Final Fantasy II (Origins)");
    shown("Final Fantasy Anthology - European Edition - Final Fantasy IV", "Final Fantasy IV (Anthology)");
    shown("Final Fantasy Anthology - European Edition - Final Fantasy V", "Final Fantasy V (Anthology)");
    shown("Final Fantasy Anthology - Final Fantasy VI", "Final Fantasy VI (Anthology)");
    shown("Final Fantasy - 20th Anniversary Edition", "Final Fantasy");
    shown("Pokemon - Versione Gialla - Speciale Edizione Pikachu", "Pokemon - Versione Gialla");
    shown("Pokemon - Yellow Version - Special Pikachu Edition", "Pokemon - Yellow Version");
    shown("Pokemon - Version Jaune - Edition Speciale Pikachu", "Pokemon - Version Jaune");
    // One cartridge, every language: shown in Emuji's.
    auto inLang = [&bad](const char *official, const char *lang, const char *expected) {
        const QString got = emuji::shownTitle(QString::fromUtf8(official), QString::fromUtf8(lang));
        const bool ok = got == QString::fromUtf8(expected);
        std::printf("%s %s in \"%s\": \"%s\" (got \"%s\")\n", ok ? "ok  " : "FAIL", official, lang, expected, qPrintable(got));
        bad += ok ? 0 : 1;
    };
    inLang("Pokemon Ultra Sun", "it", "Pokemon Ultrasole");
    inLang("Pokemon Omega Ruby", "it", "Pokemon Rubino Omega");
    inLang("Pokemon Alpha Sapphire", "fr", "Pokemon Saphir Alpha");
    inLang("Pokemon Moon", "de", "Pokemon Mond");
    inLang("Pokemon Sun", "es", "Pokemon Sol");
    inLang("Pokemon Ultra Moon", "en", "Pokemon Ultra Moon");
    inLang("Pokemon X", "it", "Pokemon X");
    // Written with the accent: recognised, and the accent kept.
    inLang("Pokémon Moon", "it", "Pokémon Luna");
    inLang("Pokémon - Versione Gialla - Speciale Edizione Pikachu", "it", "Pokémon - Versione Gialla");
    inOrder({QStringLiteral("Pokemon X"), QStringLiteral("Pokemon Y"), QStringLiteral("Pokemon Rubino Omega"),
             QStringLiteral("Pokemon Zaffiro Alpha"), QStringLiteral("Pokemon Sole"), QStringLiteral("Pokemon Luna"),
             QStringLiteral("Pokemon Ultrasole"), QStringLiteral("Pokemon Ultraluna")},
            "Pokemon on 3DS with the Italian names: X to Ultra Moon");
    inOrder({QStringLiteral("Pokemon Rubis Omega"), QStringLiteral("Pokemon Saphir Alpha"), QStringLiteral("Pokemon Soleil"),
             QStringLiteral("Pokemon Lune"), QStringLiteral("Pokemon Ultra-Soleil"), QStringLiteral("Pokemon Ultra-Lune")},
            "Pokemon on 3DS with the French names");
    shown("Final Fantasy IV - The Complete Collection", "Final Fantasy IV (Complete Collection)");
    shown("Final Fantasy Origins", "Final Fantasy Origins");
    shown("Final Fantasy VII", "Final Fantasy VII");
    inOrder({QStringLiteral("Final Fantasy (Origins)"), QStringLiteral("Final Fantasy II (Origins)"),
             QStringLiteral("Final Fantasy IV (Anthology)"), QStringLiteral("Final Fantasy V (Anthology)"),
             QStringLiteral("Final Fantasy VI"), QStringLiteral("Final Fantasy VII")},
            "Final Fantasy on PlayStation with the compilation discs renamed: I, II, IV, V, VI, VII");
    inOrder({QStringLiteral("Final Fantasy"), QStringLiteral("Final Fantasy II"), QStringLiteral("Final Fantasy III"),
             QStringLiteral("Final Fantasy IV (Complete Collection)"), QStringLiteral("Crisis Core - Final Fantasy VII")},
            "Final Fantasy on PSP with the names shown: I, II, III, IV, Crisis Core");
    inOrder({QStringLiteral("Final Fantasy X"), QStringLiteral("Final Fantasy X-2"), QStringLiteral("Final Fantasy XII")},
            "Final Fantasy X-2 between X and XII");
    inOrder({QStringLiteral("Crash Bandicoot"), QStringLiteral("Crash Bandicoot 2 - Cortex Strikes Back"),
             QStringLiteral("Crash Bandicoot 3 - Warped"), QStringLiteral("CTR - Crash Team Racing"),
             QStringLiteral("Crash Bash")},
            "Crash: 1, 2, 3, CTR, Bash");
    inOrder({QStringLiteral("Spyro the Dragon"), QStringLiteral("Spyro 2 - Ripto's Rage!"),
             QStringLiteral("Spyro - Year of the Dragon")},
            "Spyro: 1, 2, 3");
    return bad ? 1 : 0;
}
