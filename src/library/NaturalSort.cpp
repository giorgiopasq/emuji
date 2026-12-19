// SPDX-License-Identifier: GPL-3.0-or-later
#include "NaturalSort.h"

#include <QList>

namespace emuji {

int romanValue(const QString &word)
{
    if (word.isEmpty() || word.size() > 15)
        return 0;
    auto digit = [](QChar c) {
        switch (c.unicode()) {
        case 'I': return 1;
        case 'V': return 5;
        case 'X': return 10;
        default: return 0;
        }
    };
    int total = 0;
    for (qsizetype i = 0; i < word.size(); ++i) {
        const int v = digit(word[i]);
        if (v == 0)
            return 0;
        const int next = i + 1 < word.size() ? digit(word[i + 1]) : 0;
        total += next > v ? -v : v;
    }
    // Only the regular spelling counts: written back, it must be the same.
    static const struct { int value; const char *text; } table[] = {
        {10, "X"}, {9, "IX"}, {5, "V"}, {4, "IV"}, {1, "I"}};
    QString back;
    int rest = total;
    for (const auto &t : table)
        while (rest >= t.value) {
            back += QLatin1String(t.text);
            rest -= t.value;
        }
    return total > 0 && total < 40 && back == word ? total : 0;
}

namespace {

struct Token {
    bool number = false;
    qint64 value = 0;
    QString text;
};

// Words and numbers; spaces and punctuation only separate them.
QList<Token> tokens(const QString &s)
{
    QList<Token> out;
    qsizetype i = 0;
    while (i < s.size()) {
        if (s[i].isDigit()) {
            qsizetype j = i;
            while (j < s.size() && s[j].isDigit())
                ++j;
            Token t;
            t.number = true;
            t.value = s.mid(i, std::min<qsizetype>(j - i, 15)).toLongLong();
            out << t;
            i = j;
        } else if (s[i].isLetter()) {
            qsizetype j = i;
            while (j < s.size() && s[j].isLetter())
                ++j;
            const QString word = s.mid(i, j - i);
            Token t;
            // A Roman numeral after another word ("Final Fantasy VII"), not
            // a title's first word ("I Am Setsuna", "X-Men").
            if (const int r = out.isEmpty() ? 0 : romanValue(word); r > 0) {
                t.number = true;
                t.value = r;
            } else {
                t.text = word;
            }
            out << t;
            i = j;
        } else {
            ++i;
        }
    }
    return out;
}

} // namespace

int naturalCompare(const QString &a, const QString &b)
{
    const QList<Token> ta = tokens(a), tb = tokens(b);
    for (qsizetype i = 0; i < ta.size() && i < tb.size(); ++i) {
        const Token &x = ta[i], &y = tb[i];
        if (x.number && y.number) {
            if (x.value != y.value)
                return x.value < y.value ? -1 : 1;
        } else if (x.number != y.number) {
            return x.number ? -1 : 1; // "Final Fantasy IX" before "Final Fantasy Anthology"
        } else if (const int c = QString::localeAwareCompare(x.text.toCaseFolded(), y.text.toCaseFolded()); c != 0) {
            return c;
        }
    }
    if (ta.size() != tb.size())
        return ta.size() < tb.size() ? -1 : 1; // "Crash Bandicoot" before "Crash Bandicoot 2"
    return QString::localeAwareCompare(a, b);
}

} // namespace emuji
