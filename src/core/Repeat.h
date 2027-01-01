// A moment that comes again and again: every few days, every few weeks on chosen weekdays, or every month, at a time of the
// day, from a first day on and, if wanted, up to a last one. For what Packrat does automatically while it's open; the
// server's own jobs have cron (CronTable). A month's day is taken from the start: one on the 31st lands on the last day of
// a shorter month. Weeks are counted from Sunday, as the calendar shows them.
#pragma once

#include <QDate>
#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QTime>

namespace core {

struct Repeat {
    enum Every {
        Day,            // every 1 to 3 days
        Week,           // every 1 to 4 weeks, on `days`
        Month,          // on the start's day: "on the 4th"
        MonthWeekday,   // on the start's weekday: "on the First Monday"
        MonthLast       // "on the Last Monday"
    };
    Every every = Week;
    int step = 1;
    int days = 0;       // Week: 1 is Monday, 2 Tuesday ... 64 Sunday (as in CheckTimes)
    QTime at = QTime(3, 0);
    QDate start;
    QDate end;          // the last day it may land on; not valid: never ends
    QDateTime chosen;   // when it was set: nothing before it was missed

    bool isValid() const;                                       // false: it never comes, and it's as good as not set
    bool landsOn(const QDate& d) const;
    QList<QDate> between(const QDate& from, const QDate& to) const;   // with both of them
    // The first time after `after`, in its time zone. Not valid: it's over. An hour that the clock leaps over in spring
    // becomes the one after it, and of one that comes twice in fall the first counts.
    QDateTime next(const QDateTime& after) const;
    // When it's next due after it was done last; in the past: now, once, however many were missed.
    QDateTime due(const QDateTime& last, const QDateTime& now) const;

    QString everyText() const;                                  // "Every 2 Weeks", "Every Month on the First Monday"
    QString label() const;                                      // "Every 2 Weeks on Mon and Thu, 3:00 AM"
    QString problem(const QDateTime& now) const;                // why it will never come, as a sentence; empty: it will

    QJsonObject toJson() const;
    static Repeat fromJson(const QJsonObject& o);               // what can't be read isn't valid
    bool sameTimes(const Repeat& o) const;                      // everything but `chosen`

    static int bit(int dayOfWeek) { return 1 << (dayOfWeek - 1); }   // 1 is Monday, as in QDate
    static QString longDay(const QDate& d);                     // "Monday, January 4, 2027"
    // "Monday, January 4 at 3:00 AM"; with its year when that's another one.
    static QString longMoment(const QDateTime& t, const QDate& today);
};

}  // namespace core
