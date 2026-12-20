// SPDX-License-Identifier: GPL-3.0-or-later
#include "NaturalSort.h"

#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QLocale>
#include <QMutex>
#include <QRegularExpression>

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

namespace {

struct SeriesGame {
    QRegularExpression match;
    QString rank;
};
struct TitleRule {
    QRegularExpression match;
    QString show;
    QJsonObject inLanguage; // "it": "...", "fr": "..."
};
struct Series {
    QString name;
    QRegularExpression series, exclude;
    QList<SeriesGame> games;
};

// Without accents and in lower case: "Pokémon" and "Pokemon", "Grüne" and
// "Grune" are the same to the patterns.
QString folded(const QString &title)
{
    const QString d = title.normalized(QString::NormalizationForm_D);
    QString out;
    out.reserve(d.size());
    for (const QChar c : d)
        if (c.category() != QChar::Mark_NonSpacing)
            out += c;
    return out.toCaseFolded().replace(u'\u00df', QStringLiteral("ss")).simplified();
}

QJsonObject seriesFile()
{
    QFile f(QStringLiteral(":/emuji/data/series.json"));
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}

const QList<TitleRule> &titleRules()
{
    static const QList<TitleRule> list = [] {
        QList<TitleRule> out;
        for (const QJsonValue &v : seriesFile().value(QStringLiteral("titles")).toArray())
            out.append({QRegularExpression(v.toObject().value(QStringLiteral("match")).toString(),
                                           QRegularExpression::CaseInsensitiveOption),
                        v.toObject().value(QStringLiteral("show")).toString(), v.toObject()});
        return out;
    }();
    return list;
}

const QList<Series> &allSeries()
{
    static const QList<Series> list = [] {
        QList<Series> out;
        QFile f(QStringLiteral(":/emuji/data/series.json"));
        if (!f.open(QIODevice::ReadOnly))
            return out; // not bundled (some test programs): no series
        const auto opts = QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption;
        for (const QJsonValue &v : QJsonDocument::fromJson(f.readAll()).object().value(QStringLiteral("series")).toArray()) {
            const QJsonObject o = v.toObject();
            Series s;
            s.name = o.value(QStringLiteral("name")).toString();
            s.series = QRegularExpression(o.value(QStringLiteral("series")).toString(), opts);
            const QString ex = o.value(QStringLiteral("exclude")).toString();
            if (!ex.isEmpty())
                s.exclude = QRegularExpression(ex, opts);
            for (const QJsonValue &g : o.value(QStringLiteral("games")).toArray())
                s.games.append({QRegularExpression(g.toObject().value(QStringLiteral("match")).toString(), opts),
                                g.toObject().value(QStringLiteral("rank")).toString()});
            out.append(s);
        }
        return out;
    }();
    return list;
}

} // namespace

QString shownTitle(const QString &official, const QString &language)
{
    for (const TitleRule &r : titleRules()) {
        const QRegularExpressionMatch m = r.match.match(official);
        if (!m.hasMatch())
            continue;
        const QString lang = language.isEmpty() ? QLocale().name().left(2) : language;
        QString out = r.inLanguage.value(lang).toString(r.show);
        for (int i = m.lastCapturedIndex(); i >= 1; --i)
            out.replace(QStringLiteral("\\%1").arg(i), m.captured(i));
        return out;
    }
    return official;
}

QString seriesKey(const QString &title)
{
    // Asked over and over while sorting, from the library's thread too.
    static QMutex lock;
    static QHash<QString, QString> known;
    {
        QMutexLocker l(&lock);
        if (const auto it = known.constFind(title); it != known.cend())
            return *it;
    }
    const QString t = folded(title);
    QString key;
    for (const Series &s : allSeries()) {
        if (!s.series.match(t).hasMatch() || (!s.exclude.pattern().isEmpty() && s.exclude.match(t).hasMatch()))
            continue;
        for (const SeriesGame &g : s.games)
            if (g.match.match(t).hasMatch()) {
                key = s.name + u' ' + g.rank;
                break;
            }
        break;
    }
    QMutexLocker l(&lock);
    known.insert(title, key);
    return key;
}

} // namespace emuji
