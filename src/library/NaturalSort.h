// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - the order of titles in the library: numbers compared as numbers,
// Roman numerals too ("Final Fantasy VI" < "VII" < "VIII" < "IX",
// "Crash Bandicoot" < "Crash Bandicoot 2" < "Crash Bandicoot 3").
#pragma once

#include <QString>

namespace emuji {

// < 0, 0 or > 0, like QString::compare.
int naturalCompare(const QString &a, const QString &b);

// The value of a Roman numeral in capitals from I to XXXIX ("IX" -> 9), 0
// when the word isn't one or isn't written the regular way ("IIII", "VX").
// Only I, V and X: "DX", "CD", "MIX" in titles are not numbers.
int romanValue(const QString &word);

// Where a title stands in its series when the title alone doesn't say it
// (data/series.json): "Pokemon 10" for Pokémon Emerald, "Final Fantasy 1"
// for Final Fantasy Origins. Empty when the title isn't in a listed series.
QString seriesKey(const QString &title);

// How an official title is shown (data/series.json, "titles"): "Final
// Fantasy Origins - Final Fantasy II" -> "Final Fantasy II (Origins)", and
// "Pokemon Ultra Sun" -> "Pokemon Ultrasole" when Emuji is in Italian
// (language: "it", "fr"…; empty = Emuji's). Unchanged when no rule applies.
QString shownTitle(const QString &official, const QString &language = QString());

} // namespace emuji
