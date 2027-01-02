// When a YouTube channel is looked at by itself, without its windows: by hand, as Settings say for all channels, or at a
// time of its own. A time that was missed (Packrat wasn't running) is due at the next start, once, however many were missed.
#pragma once

#include "Repeat.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QTime>

namespace core::times {

struct Plan {
    enum How { Settings, Hand, Day, Week, Hours, Custom };
    How how = Settings;         // As in Settings: Check for New Videos there counts, as it does without a plan
    QTime at = QTime(3, 0);     // Day, Week
    int days = 0;               // Week: 1 is Monday, 2 Tuesday, 4 Wednesday ... 64 Sunday
    int hours = 6;              // Hours: 1 to 168
    Repeat often;               // Custom
    static Plan custom(const Repeat& r);        // what can't be used is As in Settings
    bool isOwn() const { return how == Day || how == Week || how == Hours || how == Custom; }
    bool operator==(const Plan& p) const { return text() == p.text(); }
    QString text() const;       // as it is kept: "", "hand", "day 03:00", "week 65 08:00", "hours 6", "custom {…}"
    static Plan of(const QString& text);        // what can't be read is As in Settings
};
QString label(const Plan& p);                   // "Every Day at 3:00 AM", "Every Sunday at 8:00 AM", "Every 6 Hours"
QString daysText(int days);                     // "Sundays", "Mondays and Thursdays", "Weekdays", "Weekends", "Every Day"

// When a plan of its own is due after the last check, or after it was chosen if that was later (choosing "Every Day at 3:00
// AM" at noon doesn't check at once). Invalid: never by itself. In the past: it is due now.
QDateTime nextDue(const Plan& p, const QDateTime& last, const QDateTime& chosen, const QDateTime& now);
bool isDue(const Plan& p, const QDateTime& last, const QDateTime& chosen, const QDateTime& now);

// "Today at 3:00 AM, 2 new", "December 27, nothing new", "Not checked yet". found: -1 if nobody counted.
QString lastText(const QDateTime& last, int found, const QDateTime& now);
QString whenText(const QDateTime& t, const QDateTime& now);     // "Today at 3:00 AM", "Tomorrow at 3:00 AM", "Sunday at 8:00 AM"

}  // namespace core::times
