#include "Repeat.h"

#include "CronJobs.h"
#include "CronTable.h"

#include <QLocale>
#include <QStringList>

namespace core {

namespace {

constexpr const char* kEvery[] = {"day", "week", "month", "weekday", "last"};
constexpr int kAllDays = 127, kWorkDays = 31, kWeekend = 96;

QLocale english() { return QLocale(QLocale::English, QLocale::UnitedStates); }   // the words, as everywhere in Packrat
QDate sundayOf(const QDate& d) { return d.addDays(-(d.dayOfWeek() % 7)); }
bool isLast(const QDate& d) { return d.day() + 7 > d.daysInMonth(); }
int nth(const QDate& d) { return (d.day() - 1) / 7 + 1; }

QString daysText(int days)
{
    if ((days & kAllDays) == kWorkDays) return QStringLiteral("Weekdays");
    if ((days & kAllDays) == kWeekend) return QStringLiteral("Weekends");
    QStringList l;
    for (const int d : {7, 1, 2, 3, 4, 5, 6})
        if (days & Repeat::bit(d)) l << english().dayName(d, QLocale::ShortFormat);
    if (l.isEmpty()) return {};
    const QString last = l.takeLast();
    return l.isEmpty() ? last : l.join(QStringLiteral(", ")) + QStringLiteral(" and ") + last;
}

}  // namespace

bool Repeat::isValid() const
{
    if (!start.isValid() || !at.isValid() || (end.isValid() && end < start)) return false;
    if (every == Day) return step >= 1 && step <= 3;
    if (every == Week) return step >= 1 && step <= 4 && (days & kAllDays) != 0;
    return step == 1;
}

bool Repeat::landsOn(const QDate& d) const
{
    if (!isValid() || !d.isValid() || d < start || (end.isValid() && d > end)) return false;
    switch (every) {
    case Day: return start.daysTo(d) % step == 0;
    case Week: return (days & bit(d.dayOfWeek())) && sundayOf(start).daysTo(sundayOf(d)) / 7 % step == 0;
    case Month: return d.day() == qMin(start.day(), d.daysInMonth());
    case MonthWeekday:
        // (Not every month has a fifth Monday: the fifth is the last one.)
        return d.dayOfWeek() == start.dayOfWeek() && (nth(start) == 5 ? isLast(d) : nth(d) == nth(start));
    case MonthLast: return d.dayOfWeek() == start.dayOfWeek() && isLast(d);
    }
    return false;
}

QList<QDate> Repeat::between(const QDate& from, const QDate& to) const
{
    QList<QDate> out;
    if (!isValid() || !from.isValid() || !to.isValid()) return out;
    const QDate last = end.isValid() ? qMin(end, to) : to;
    for (QDate d = qMax(from, start); d <= last; d = d.addDays(1))
        if (landsOn(d)) out << d;
    return out;
}

QDateTime Repeat::next(const QDateTime& after) const
{
    if (!isValid() || !after.isValid()) return {};
    // No two times are further apart than two months, or one that's gone by today and the next.
    const QDate first = qMax(after.date(), start);
    for (int n = 0; n <= 70; ++n) {
        const QDate d = first.addDays(n);
        if (!landsOn(d)) continue;
        if (const QDateTime t(d, at, after.timeRepresentation()); t.isValid() && t > after) return t;
    }
    return {};
}

QDateTime Repeat::due(const QDateTime& last, const QDateTime& now) const
{
    // A time in the future was written before the clock was put back: it says nothing.
    QDateTime from = last.isValid() && last <= now ? last : QDateTime();
    if (chosen.isValid() && chosen <= now && (!from.isValid() || chosen > from)) from = chosen;
    return next((from.isValid() ? from : now).toTimeZone(now.timeZone()));
}

QString Repeat::everyText() const
{
    const QString weekday = english().dayName(start.isValid() ? start.dayOfWeek() : 1, QLocale::LongFormat);
    static const QStringList order{QStringLiteral("First"), QStringLiteral("Second"), QStringLiteral("Third"), QStringLiteral("Fourth"), QStringLiteral("Last")};
    switch (every) {
    case Day: return step == 1 ? QStringLiteral("Every Day") : QStringLiteral("Every %1 Days").arg(step);
    case Week: return step == 1 ? QStringLiteral("Every Week") : QStringLiteral("Every %1 Weeks").arg(step);
    case Month:
        if (start.day() == 31) return QStringLiteral("Every Month on the Last Day");
        return QStringLiteral("Every Month on the %1").arg(cron::ordinal(qMax(1, start.day())));
    case MonthWeekday: return QStringLiteral("Every Month on the %1 %2").arg(order.at(qBound(1, nth(start), 5) - 1), weekday);
    case MonthLast: return QStringLiteral("Every Month on the Last %1").arg(weekday);
    }
    return {};
}

QString Repeat::label() const
{
    QString s = everyText();
    if (every == Week && (days & kAllDays) != kAllDays) s += QStringLiteral(" on ") + daysText(days);
    else if (every == Week) s = step == 1 ? QStringLiteral("Every Day") : s + QStringLiteral(" on All Days");
    s += QStringLiteral(", ") + cron::clock(at.hour(), at.minute());
    if (end.isValid()) s += QStringLiteral(", Until ") + english().toString(end, QStringLiteral("MMMM d, yyyy"));
    return s;
}

QString Repeat::problem(const QDateTime& now) const
{
    if (every == Week && (days & kAllDays) == 0) return QStringLiteral("Choose at least one day of the week.");
    if (end.isValid() && end < start) return QStringLiteral("The last day is before the first one.");
    if (!isValid()) return QStringLiteral("Choose a first day.");
    if (next(now).isValid()) return {};
    return end < now.date() ? QStringLiteral("The last day is in the past.") : QStringLiteral("There is no such day before it ends.");
}

QJsonObject Repeat::toJson() const
{
    if (!isValid()) return {};
    QJsonObject o{{QStringLiteral("every"), QLatin1String(kEvery[every])}, {QStringLiteral("step"), step}, {QStringLiteral("time"), at.toString(QStringLiteral("HH:mm"))},
                  {QStringLiteral("start"), start.toString(Qt::ISODate)}};
    if (every == Week) o.insert(QStringLiteral("days"), days);
    if (end.isValid()) o.insert(QStringLiteral("end"), end.toString(Qt::ISODate));
    if (chosen.isValid()) o.insert(QStringLiteral("chosen"), chosen.toUTC().toString(Qt::ISODate));
    return o;
}

Repeat Repeat::fromJson(const QJsonObject& o)
{
    const auto text = [&o](const char* k) { return o.value(QLatin1String(k)).toString(); };
    Repeat r;
    for (int i = 0; i < int(std::size(kEvery)); ++i) {
        if (text("every") != QLatin1String(kEvery[i])) continue;
        r.every = Every(i);
        r.step = o.value(QLatin1String("step")).toInt(1);
        r.days = o.value(QLatin1String("days")).toInt() & kAllDays;
        r.at = QTime::fromString(text("time"), QStringLiteral("HH:mm"));
        r.start = QDate::fromString(text("start"), Qt::ISODate);
        r.end = QDate::fromString(text("end"), Qt::ISODate);
        r.chosen = QDateTime::fromString(text("chosen"), Qt::ISODate);
        // An end that can't be read isn't "never": rather nothing than something that goes on for ever.
        if (!r.isValid() || (!text("end").isEmpty() && !r.end.isValid())) return {};
        return r;
    }
    return r;
}

bool Repeat::sameTimes(const Repeat& o) const
{
    return every == o.every && step == o.step && (every != Week || days == o.days) && at == o.at && start == o.start && end == o.end;
}

QString Repeat::longDay(const QDate& d) { return english().toString(d, QStringLiteral("dddd, MMMM d, yyyy")); }

QString Repeat::longMoment(const QDateTime& t, const QDate& today)
{
    return QStringLiteral("%1 at %2").arg(english().toString(t.date(), t.date().year() == today.year() ? QStringLiteral("dddd, MMMM d") : QStringLiteral("dddd, MMMM d, yyyy")), cron::clock(t.time().hour(), t.time().minute()));
}

}  // namespace core
