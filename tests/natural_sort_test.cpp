// SPDX-License-Identifier: GPL-3.0-or-later
// The library's order: numbers and Roman numerals as numbers, not letters.
#include "library/NaturalSort.h"

#include <QCoreApplication>
#include <QStringList>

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
    return bad ? 1 : 0;
}
