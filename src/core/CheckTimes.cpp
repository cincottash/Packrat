#include "CheckTimes.h"

#include "Format.h"

#include <QJsonDocument>
#include <QLocale>
#include <QStringList>

namespace core::times {

namespace {

QString clock(const QTime& t) { return QLocale::system().toString(t, QLocale::ShortFormat); }
QLocale english() { return QLocale(QLocale::English, QLocale::UnitedStates); }   // the words, as everywhere in Packrat

}  // namespace

QString Plan::text() const
{
    switch (how) {
    case Hand: return QStringLiteral("hand");
    case Day: return QStringLiteral("day ") + at.toString(QStringLiteral("HH:mm"));
    case Week: return QStringLiteral("week %1 ").arg(days) + at.toString(QStringLiteral("HH:mm"));
    case Hours: return QStringLiteral("hours %1").arg(hours);
    case Custom: return QStringLiteral("custom ") + QString::fromUtf8(QJsonDocument(often.toJson()).toJson(QJsonDocument::Compact));
    case Settings: break;
    }
    return {};
}

Plan Plan::custom(const Repeat& r)
{
    Plan p;
    if (!r.isValid()) return p;
    p.how = Custom;
    p.often = r;
    return p;
}

Plan Plan::of(const QString& text)
{
    if (text.startsWith(QLatin1String("custom "))) return custom(Repeat::fromJson(QJsonDocument::fromJson(text.mid(7).toUtf8()).object()));
    Plan p;
    const QStringList w = text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const QString how = w.value(0);
    const QTime at = QTime::fromString(w.value(how == QLatin1String("week") ? 2 : 1), QStringLiteral("HH:mm"));
    if (how == QLatin1String("hand")) {
        p.how = Hand;
    } else if (how == QLatin1String("day") && at.isValid()) {
        p.how = Day;
        p.at = at;
    } else if (how == QLatin1String("week") && at.isValid() && w.value(1).toInt() > 0 && w.value(1).toInt() < 128) {
        p.how = Week;
        p.at = at;
        p.days = w.value(1).toInt();
    } else if (how == QLatin1String("hours") && w.value(1).toInt() >= 1 && w.value(1).toInt() <= 168) {
        p.how = Hours;
        p.hours = w.value(1).toInt();
    }
    return p;
}

QString daysText(int days)
{
    if ((days & 127) == 127) return QStringLiteral("Every Day");
    if (days == 31) return QStringLiteral("Weekdays");
    if (days == 96) return QStringLiteral("Weekends");
    QStringList l;
    for (int d = 1; d <= 7; ++d)
        if (days & (1 << (d - 1))) l << english().dayName(d, QLocale::LongFormat) + QLatin1Char('s');
    if (l.isEmpty()) return {};
    const QString last = l.takeLast();
    return l.isEmpty() ? last : l.join(QStringLiteral(", ")) + QStringLiteral(" and ") + last;
}

QString label(const Plan& p)
{
    switch (p.how) {
    case Plan::Hand: return QStringLiteral("Manually");
    case Plan::Day: return QStringLiteral("Every Day at %1").arg(clock(p.at));
    case Plan::Week: {
        // "Every Sunday at 8:00 AM", as the other schedules say it; with more days "Mondays and Thursdays at 8:00 AM".
        const QString days = daysText(p.days);
        const bool one = p.days > 0 && (p.days & (p.days - 1)) == 0;
        return QStringLiteral("%1 at %2").arg(one ? QStringLiteral("Every ") + days.chopped(1) : days, clock(p.at));
    }
    case Plan::Hours: return p.hours == 1 ? QStringLiteral("Every Hour") : QStringLiteral("Every %1 Hours").arg(p.hours);
    case Plan::Custom: return p.often.label();
    case Plan::Settings: break;
    }
    return QStringLiteral("As in Settings");
}

QDateTime nextDue(const Plan& p, const QDateTime& last, const QDateTime& chosen, const QDateTime& now)
{
    if (!p.isOwn() || (p.how == Plan::Week && (p.days & 127) == 0)) return {};
    // A time in the future was written before the clock was put back: it says nothing.
    QDateTime from;
    if (last.isValid() && last <= now) from = last;
    if (chosen.isValid() && chosen <= now && (!from.isValid() || chosen > from)) from = chosen;
    if (p.how == Plan::Custom) return p.often.next((from.isValid() ? from : now).toLocalTime());
    if (!from.isValid()) return now;
    if (p.how == Plan::Hours) return from.addSecs(qint64(p.hours) * 3600);
    const QDate first = from.toLocalTime().date();
    for (int n = 0; n <= 8; ++n) {
        const QDate d = first.addDays(n);
        if (p.how == Plan::Week && !(p.days & (1 << (d.dayOfWeek() - 1)))) continue;
        // (An hour the clock leaps over in spring becomes the one after it.)
        if (const QDateTime t(d, p.at); t.isValid() && t > from) return t;
    }
    return {};
}

bool isDue(const Plan& p, const QDateTime& last, const QDateTime& chosen, const QDateTime& now)
{
    const QDateTime t = nextDue(p, last, chosen, now);
    return t.isValid() && t <= now;
}

QString whenText(const QDateTime& t, const QDateTime& now)
{
    const QDateTime l = t.toLocalTime();
    const qint64 days = now.toLocalTime().date().daysTo(l.date());
    const QString at = QStringLiteral(" at ") + clock(l.time());
    if (days == 0) return QStringLiteral("Today") + at;
    if (days == 1) return QStringLiteral("Tomorrow") + at;
    if (days == -1) return QStringLiteral("Yesterday") + at;
    if (days > 1 && days < 7) return english().dayName(l.date().dayOfWeek(), QLocale::LongFormat) + at;
    return english().toString(l.date(), qAbs(days) < 300 ? QStringLiteral("MMMM d") : QStringLiteral("MMMM d, yyyy"));
}

QString lastText(const QDateTime& last, int found, const QDateTime& now)
{
    if (!last.isValid()) return QStringLiteral("Not checked yet");
    const QString when = whenText(last, now);
    return found < 0 ? when : found == 0 ? when + QStringLiteral(", nothing new") : QStringLiteral("%1, %2 new").arg(when, fmt::count(found));
}

}  // namespace core::times
