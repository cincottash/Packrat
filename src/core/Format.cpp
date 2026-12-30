#include "Format.h"

#include <QLocale>

#include <cmath>

namespace core::fmt {

namespace {
QString& chosenData()
{
    static QString unit = QStringLiteral("auto");
    return unit;
}
QString& chosenSpeed()
{
    static QString unit = QStringLiteral("auto");
    return unit;
}
}  // namespace

void setUnits(const QString& data, const QString& speed)
{
    chosenData() = data.isEmpty() ? QStringLiteral("auto") : data;
    chosenSpeed() = speed.isEmpty() ? QStringLiteral("auto") : speed;
}

QString dataUnit() { return chosenData(); }
QString speedUnit() { return chosenSpeed(); }

static QString number(double v, int decimals)
{
    return QLocale::system().toString(v, 'f', decimals);
}

// In a unit that was chosen by hand a small file isn't "0.00 GB".
static QString atLeast(double v, int decimals, const QString& unit)
{
    const double least = std::pow(10.0, -decimals);
    if (v > 0 && v < least / 2) return QStringLiteral("< ") + number(least, decimals) + unit;
    return number(v, decimals) + unit;
}

QString size(qint64 bytes, const QString& unitIn)
{
    const QString unit = unitIn.isEmpty() ? chosenData() : unitIn;
    const double kb = 1024.0, mb = kb * 1024, gb = mb * 1024, tb = gb * 1024;
    const double b = double(qMax<qint64>(0, bytes));
    if (unit == QLatin1String("KB")) return atLeast(b / kb, b < 10 * kb ? 1 : 0, QStringLiteral(" KB"));
    if (unit == QLatin1String("MB")) return atLeast(b / mb, b < 10 * mb ? 1 : 0, QStringLiteral(" MB"));
    if (unit == QLatin1String("GB")) return atLeast(b / gb, 2, QStringLiteral(" GB"));
    if (unit == QLatin1String("TB")) return atLeast(b / tb, b < 10 * gb ? 3 : 2, QStringLiteral(" TB"));
    if (b >= 1000 * gb) return number(b / tb, 2) + QStringLiteral(" TB");
    if (b >= 1000 * mb) return number(b / gb, b >= 100 * gb ? 0 : 1) + QStringLiteral(" GB");
    if (b >= 1000 * kb) return number(b / mb, b >= 100 * mb ? 0 : 1) + QStringLiteral(" MB");
    if (b >= kb) return number(b / kb, 0) + QStringLiteral(" KB");
    return number(b, 0) + QStringLiteral(" B");
}

QString speed(double bps, const QString& unitIn)
{
    const QString unit = unitIn.isEmpty() ? chosenSpeed() : unitIn;
    bps = qMax(0.0, bps);
    if (unit == QLatin1String("Mbit/s")) return number(bps * 8 / 1e6, 1) + QStringLiteral(" Mbit/s");
    if (unit == QLatin1String("MB/s")) return number(bps / (1024.0 * 1024), 1) + QStringLiteral(" MB/s");
    if (unit == QLatin1String("KB/s")) return number(bps / 1024.0, 0) + QStringLiteral(" KB/s");
    if (bps >= 1000.0 * 1024) return number(bps / (1024.0 * 1024), 1) + QStringLiteral(" MB/s");
    return number(bps / 1024.0, 0) + QStringLiteral(" KB/s");
}

QString percent(double hundredths, int decimals) { return number(hundredths, decimals) + QLatin1Char('%'); }

QString length(int seconds)
{
    seconds = qMax(0, seconds);
    const int h = seconds / 3600, m = (seconds / 60) % 60, s = seconds % 60;
    if (h > 0) return QStringLiteral("%1:%2:%3").arg(h).arg(m, 2, 10, QLatin1Char('0')).arg(s, 2, 10, QLatin1Char('0'));
    return QStringLiteral("%1:%2").arg(m).arg(s, 2, 10, QLatin1Char('0'));
}

QString timeLeft(qint64 seconds)
{
    if (seconds < 60) return QStringLiteral("~%1 s").arg(qMax<qint64>(1, seconds));
    const qint64 min = (seconds + 30) / 60;
    if (min < 60) return QStringLiteral("~%1 min").arg(min);
    const qint64 h = min / 60;
    if (h < 48) return QStringLiteral("~%1 h %2 min").arg(h).arg(min % 60);
    return QStringLiteral("~%1 d %2 h").arg(h / 24).arg(h % 24);
}

QString when(const QDateTime& t, const QDateTime& nowIn)
{
    if (!t.isValid()) return {};
    const QLocale l = QLocale::system();
    const QDate day = t.toLocalTime().date(), today = (nowIn.isValid() ? nowIn : QDateTime::currentDateTime()).toLocalTime().date();
    const qint64 ago = day.daysTo(today);
    if (ago == 0) return QStringLiteral("Today ") + l.toString(t.toLocalTime().time(), QLocale::ShortFormat);
    if (ago == 1) return QStringLiteral("Yesterday");
    const QString format = l.dateFormat(QLocale::ShortFormat);
    const bool dayFirst = format.indexOf(QLatin1Char('d')) < format.indexOf(QLatin1Char('M')) && !format.startsWith(QLatin1Char('y'));
    // The words in English, as everything else in the app.
    const QLocale en(QLocale::English, QLocale::UnitedStates);
    const QString s = en.toString(day, dayFirst ? QStringLiteral("d MMM") : QStringLiteral("MMM d"));
    // Within the last months the year goes without saying (a date in the future has it).
    if (ago > 0 && ago < 300) return s;
    return dayFirst ? s + en.toString(day, QStringLiteral(" yyyy")) : s + en.toString(day, QStringLiteral(", yyyy"));
}

QString moment(const QDateTime& t, const QDateTime& nowIn)
{
    if (!t.isValid()) return {};
    const QLocale l = QLocale::system(), en(QLocale::English, QLocale::UnitedStates);
    const QDateTime local = t.toLocalTime();
    const qint64 ago = local.date().daysTo((nowIn.isValid() ? nowIn : QDateTime::currentDateTime()).toLocalTime().date());
    const QString format = l.dateFormat(QLocale::ShortFormat), time = l.toString(local.time(), QLocale::ShortFormat);
    if (ago == 0) return QStringLiteral("Today, ") + time;
    if (ago == 1) return QStringLiteral("Yesterday, ") + time;
    const bool dayFirst = format.indexOf(QLatin1Char('d')) < format.indexOf(QLatin1Char('M')) && !format.startsWith(QLatin1Char('y'));
    const bool year = !(ago > 0 && ago < 300);
    const QString day = en.toString(local.date(), dayFirst ? (year ? QStringLiteral("d MMMM yyyy") : QStringLiteral("d MMMM"))
                                                           : (year ? QStringLiteral("MMMM d, yyyy") : QStringLiteral("MMMM d")));
    return day + QStringLiteral(", ") + time;
}

QString count(qint64 n) { return QLocale::system().toString(n); }

QString countOf(qint64 n, const QString& one, const QString& many)
{
    return count(n) + QLatin1Char(' ') + (n == 1 ? one : many);
}

QString breakable(const QString& path)
{
    constexpr int kLongest = 16;            // letters in a row without a place to go on in the next line
    const QChar place(0x200B);              // a zero-width space: nothing to see
    QString s;
    s.reserve(path.size() + path.size() / 6);
    int run = 0;
    for (const QChar c : path) {
        if (run >= kLongest && !c.isLowSurrogate() && !c.isMark()) {
            s += place;
            run = 0;
        }
        s += c;
        if (c.isSpace()) {
            run = 0;
        } else if (QStringLiteral("\\/._-").contains(c) && s.size() > 1) {   // (no "/" alone at the end of a line)
            s += place;
            run = 0;
        } else {
            ++run;
        }
    }
    return s;
}

}  // namespace core::fmt
