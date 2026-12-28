#pragma once

#include <QString>

// Names in the order people expect: "Season 2" before "Season 10", capitals and accents not set apart. Qt's own
// QCollator does this on Windows and Linux, but on Android it compares plain character codes.
namespace core {

inline int naturalCompare(const QString& a, const QString& b)
{
    const auto folded = [](QChar c) {
        const QString parts = c.unicode() < 0x80 ? QString() : c.decomposition();
        return (parts.isEmpty() ? c : parts.at(0)).toCaseFolded();
    };
    const auto digit = [](QChar c) { return c >= QLatin1Char('0') && c <= QLatin1Char('9'); };
    qsizetype i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (digit(a.at(i)) && digit(b.at(j))) {
            // Two numbers: without their leading zeros the longer one is bigger.
            while (i < a.size() && a.at(i) == QLatin1Char('0')) ++i;
            while (j < b.size() && b.at(j) == QLatin1Char('0')) ++j;
            qsizetype m = i, n = j;
            while (m < a.size() && digit(a.at(m))) ++m;
            while (n < b.size() && digit(b.at(n))) ++n;
            if (m - i != n - j) return m - i < n - j ? -1 : 1;
            for (; i < m; ++i, ++j)
                if (a.at(i) != b.at(j)) return a.at(i) < b.at(j) ? -1 : 1;
            continue;
        }
        const QChar x = folded(a.at(i)), y = folded(b.at(j));
        if (x != y) return x < y ? -1 : 1;
        ++i;
        ++j;
    }
    if (i < a.size()) return 1;
    if (j < b.size()) return -1;
    return QString::compare(a, b);   // the same but for capitals, accents or zeros: always in the same order
}

}  // namespace core
