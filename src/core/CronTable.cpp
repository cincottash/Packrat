#include "CronTable.h"

#include "Commands.h"
#include "Ssh.h"

#include <QHash>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#include <QTime>

#include <algorithm>
#include <bit>

namespace core::cron {

namespace {

const QStringList kWeekdays = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
const QStringList kMonths = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};

struct Field {
    const char* name;
    int least, most;
    const QStringList* names;             // their first three letters count
};
const Field kFields[5] = {{"minute", 0, 59, nullptr}, {"hour", 0, 23, nullptr}, {"day of the month", 1, 31, nullptr}, {"month", 1, 12, &kMonths}, {"day of the week", 0, 7, &kWeekdays}};

int numberOf(const QString& s, const Field& f)
{
    static const QRegularExpression digits(QStringLiteral("^\\d{1,2}$"));
    if (digits.match(s).hasMatch()) {
        const int n = s.toInt();
        return n >= f.least && n <= f.most ? n : -1;
    }
    if (f.names && s.size() == 3)
        for (int i = 0; i < f.names->size(); ++i)
            if (f.names->at(i).left(3).compare(s, Qt::CaseInsensitive) == 0) return i + f.least;
    return -1;
}

// A field's numbers as bits; 0: it can't be read.
quint64 bitsOf(const QString& text, const Field& f)
{
    quint64 bits = 0;
    for (const QString& part : text.split(QLatin1Char(','))) {
        const QStringList by = part.split(QLatin1Char('/'));
        if (by.size() > 2 || by.at(0).isEmpty()) return 0;
        int step = 1, from = f.least, to = f.most;
        if (by.size() == 2) {
            bool ok = false;
            step = by.at(1).toInt(&ok);
            if (!ok || step < 1 || step > f.most) return 0;
        }
        if (by.at(0) != QLatin1String("*")) {
            const QStringList ends = by.at(0).split(QLatin1Char('-'));
            if (ends.size() > 2 || (ends.size() == 1 && by.size() == 2)) return 0;   // ("5/2": not every cron takes it)
            from = numberOf(ends.at(0), f);
            to = numberOf(ends.last(), f);
            if (from < 0 || to < 0 || from > to) return 0;
        } else if (f.most == 7) {
            to = 6;
        }
        for (int i = from; i <= to; i += step) bits |= quint64(1) << (f.most == 7 && i == 7 ? 0 : i);
    }
    return bits;
}

QList<int> numbers(quint64 bits)
{
    QList<int> l;
    for (int i = 0; i < 64; ++i)
        if (bits >> i & 1) l << i;
    return l;
}

QString andList(const QStringList& l)
{
    if (l.size() < 2) return l.value(0);
    return l.mid(0, l.size() - 1).join(QStringLiteral(", ")) + QStringLiteral(" and ") + l.last();
}

// "1 to 7", "1, 3 and 5": three or more in a row as a range.
QString ranges(const QList<int>& all, const std::function<QString(int)>& name)
{
    QStringList l;
    for (int i = 0; i < all.size();) {
        int e = i;
        while (e + 1 < all.size() && all.at(e + 1) == all.at(e) + 1) ++e;
        if (e - i >= 2) {
            l << name(all.at(i)) + QStringLiteral(" to ") + name(all.at(e));
            i = e + 1;
        } else {
            l << name(all.at(i++));
        }
    }
    return andList(l);
}

bool isDayFirst()
{
    const QString f = QLocale::system().dateFormat(QLocale::ShortFormat);
    return f.indexOf(QLatin1Char('d')) < f.indexOf(QLatin1Char('M')) && !f.startsWith(QLatin1Char('y'));
}

bool dayMatches(const When& w, const QDate& d)
{
    if (!(w.months >> d.month() & 1)) return false;
    const bool day = w.days >> d.day() & 1, weekday = w.weekdays >> (d.dayOfWeek() % 7) & 1;
    return w.anyDay || w.anyWeekday ? day && weekday : day || weekday;   // (cron's own rule: both named means either of them)
}

// The moments a wall clock shows this: none in the hour that is left out, two in the one that comes twice.
QList<qint64> moments(const QDateTime& wall, const QTimeZone& zone)
{
    const qint64 as = wall.toSecsSinceEpoch();                       // (read as if it were UTC)
    const auto offset = [&zone](qint64 t) { return zone.offsetFromUtc(QDateTime::fromSecsSinceEpoch(t, QTimeZone::UTC)); };
    const int first = offset(as - 86400), second = offset(as + 86400);
    QList<qint64> l;
    if (offset(as - first) == first) l << as - first;
    if (second != first && offset(as - second) == second) l << as - second;
    std::sort(l.begin(), l.end());
    return l;
}

// When the clock was put on, near this wall time.
qint64 changeNear(qint64 as, const QTimeZone& zone)
{
    const auto offset = [&zone](qint64 t) { return zone.offsetFromUtc(QDateTime::fromSecsSinceEpoch(t, QTimeZone::UTC)); };
    qint64 low = as - 2 * 86400, high = as + 2 * 86400;
    const int before = offset(low);
    if (offset(high) == before) return as - before;
    while (high - low > 1) {
        const qint64 middle = low + (high - low) / 2;
        (offset(middle) == before ? low : high) = middle;
    }
    return high;
}

}  // namespace

When parse(const QString& text)
{
    When w;
    QString all = text.simplified();
    static const QHash<QString, QString> names = {{"@hourly", "0 * * * *"}, {"@daily", "0 0 * * *"}, {"@midnight", "0 0 * * *"}, {"@weekly", "0 0 * * 0"},
                                                  {"@monthly", "0 0 1 * *"}, {"@yearly", "0 0 1 1 *"}, {"@annually", "0 0 1 1 *"}};
    if (all.startsWith(QLatin1Char('@'))) {
        const QString known = names.value(all.toLower());
        if (known.isEmpty()) {
            w.problem = QStringLiteral("“%1” isn't offered here. Write when it runs with five fields.").arg(all);
            return w;
        }
        all = known;
    }
    const QStringList f = all.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (f.size() != 5) {
        w.problem = f.size() > 5 ? QStringLiteral("Only the five fields of the time go here, without the command.")
                                 : QStringLiteral("It needs five fields: minute, hour, day of the month, month, day of the week.");
        return w;
    }
    quint64 bits[5];
    for (int i = 0; i < 5; ++i) {
        bits[i] = bitsOf(f.at(i), kFields[i]);
        if (bits[i]) continue;
        w.problem = QStringLiteral("“%1” isn't a %2 (%3 to %4).").arg(f.at(i), QLatin1String(kFields[i].name)).arg(kFields[i].least).arg(kFields[i].most);
        return w;
    }
    w.minutes = bits[0];
    w.hours = quint32(bits[1]);
    w.days = quint32(bits[2]);
    w.months = quint32(bits[3]);
    w.weekdays = quint32(bits[4]);
    w.byTheClock = f.at(0).startsWith(QLatin1Char('*')) || f.at(1).startsWith(QLatin1Char('*'));
    w.anyDay = f.at(2).startsWith(QLatin1Char('*'));
    w.anyWeekday = f.at(4).startsWith(QLatin1Char('*'));
    w.fields = f.join(QLatin1Char(' ')).toLower();
    // February 30 and its like never come (a day of the week beside it does).
    if (w.anyDay || w.anyWeekday) {
        static const int most[13] = {0, 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        bool comes = false;
        for (const int m : numbers(w.months))
            for (const int d : numbers(w.days)) comes = comes || d <= most[m];
        if (!comes) w.problem = QStringLiteral("That day never comes.");
    }
    return w;
}

QString clock(int hour, int minute) { return QLocale::system().toString(QTime(hour, minute), QLocale::ShortFormat); }

QString words(const When& w)
{
    if (!w.isValid()) return {};
    const QList<int> minutes = numbers(w.minutes), hours = numbers(w.hours), days = numbers(w.days), months = numbers(w.months), weekdays = numbers(w.weekdays);
    const auto even = [](const QList<int>& l, int all) {             // every so many, from 0 on: how many; 0: not so
        const int step = l.size() > 1 ? l.at(1) - l.at(0) : 0;
        if (!step || l.at(0) || all % step || l.size() != all / step) return 0;
        for (int i = 1; i < l.size(); ++i)
            if (l.at(i) - l.at(i - 1) != step) return 0;
        return step;
    };
    const auto number = [](int n) { return QString::number(n); };
    QString time;
    bool at = false;                                                 // "at 4:00 AM": the days are said before it
    if (hours.size() == 24) {
        if (minutes.size() == 60) time = QStringLiteral("every minute");
        else if (minutes == QList<int>{0}) time = QStringLiteral("every hour");
        else if (const int n = even(minutes, 60)) time = QStringLiteral("every %1 minutes").arg(n);
        else time = QStringLiteral("every hour, %1 %2 past").arg(ranges(minutes, number), minutes == QList<int>{1} ? QStringLiteral("minute") : QStringLiteral("minutes"));
    } else if (minutes.size() * hours.size() <= 6) {
        QStringList l;
        for (const int h : hours)
            for (const int m : minutes) l << clock(h, m);
        time = QStringLiteral("at ") + andList(l);
        at = true;
    } else {
        // "from 2:00 AM to 4:45 AM and from 8:00 PM to 8:45 PM": from the first run to the last
        QStringList l;
        bool spans = false;
        for (int i = 0, e = 0; i < hours.size(); i = ++e) {
            for (e = i; e + 1 < hours.size() && hours.at(e + 1) == hours.at(e) + 1;) ++e;
            const QString from = clock(hours.at(i), minutes.first()), to = clock(hours.at(e), minutes.last());
            l << (from == to ? QStringLiteral("at ") + from : QStringLiteral("from %1 to %2").arg(from, to));
            spans = spans || from != to;
        }
        const QString in = andList(l);
        if (const int n = even(hours, 24); n && minutes == QList<int>{0}) time = QStringLiteral("every %1 hours").arg(n);
        else if (minutes.size() == 1 && !spans) time = QStringLiteral("at ") + ranges(hours, [&](int h) { return clock(h, minutes.first()); }), at = true;
        else if (minutes.size() == 1) time = QStringLiteral("every hour ") + in;
        else if (minutes.size() == 60) time = QStringLiteral("every minute ") + in;
        else if (const int m = even(minutes, 60)) time = QStringLiteral("every %1 minutes ").arg(m) + in;
        else time = QStringLiteral("%1 minutes past the hour, ").arg(ranges(minutes, number)) + in;
    }
    const QString inMonths = months.size() == 12 ? QString() : ranges(months, [](int m) { return kMonths.at(m - 1); });
    const bool allDays = days.size() == 31, allWeek = weekdays.size() == 7;
    QString week, month;
    if (!allWeek) {
        if (weekdays == QList<int>{1, 2, 3, 4, 5}) week = QStringLiteral("Monday to Friday");
        else if (weekdays == QList<int>{0, 6}) week = QStringLiteral("Saturday and Sunday");
        else {
            QList<int> l = weekdays;
            if (l.first() == 0) l.append(l.takeFirst() + 7);         // (a week ends with Sunday)
            week = (l.size() == 1 ? QStringLiteral("every ") : QString()) + ranges(l, [](int d) { return kWeekdays.at(d % 7); });
        }
    }
    if (!allDays) month = QStringLiteral("on %1 %2 of %3").arg(days.size() == 1 ? QStringLiteral("day") : QStringLiteral("days"), ranges(days, number), inMonths.isEmpty() ? QStringLiteral("every month") : inMonths);
    QString day;
    const bool either = !w.anyDay && !w.anyWeekday;
    if (either && (allDays || allWeek)) day = QString();
    else if (!month.isEmpty() && !week.isEmpty()) day = either ? month + QStringLiteral(", and ") + week + QStringLiteral(" as well") : week + QStringLiteral(", but only ") + month;
    else day = month.isEmpty() ? week : month;
    if (month.isEmpty() && !inMonths.isEmpty()) day += (day.isEmpty() ? QStringLiteral("every day in ") : QStringLiteral(" in ")) + inMonths;
    QString s;
    if (at) s = (day.isEmpty() ? QStringLiteral("every day") : day) + QLatin1Char(' ') + time;
    else s = day.isEmpty() ? time : time + QStringLiteral(", ") + day;
    return s.left(1).toUpper() + s.mid(1);
}

QDateTime next(const When& w, const QDateTime& after, const QTimeZone& zone)
{
    if (!w.isValid() || !after.isValid() || !zone.isValid()) return {};
    const qint64 from = after.toSecsSinceEpoch();
    const QList<int> minutes = numbers(w.minutes), hours = numbers(w.hours);
    QDate day = after.toTimeZone(zone).date();
    // February 29 on a certain day of the week can be 40 years away.
    for (int n = 0; n < 366 * 41; ++n, day = day.addDays(1)) {
        if (!dayMatches(w, day)) continue;
        qint64 best = -1;
        for (const int h : hours) {
            for (const int m : minutes) {
                const QDateTime wall(day, QTime(h, m), QTimeZone::UTC);
                QList<qint64> l = moments(wall, zone);
                if (l.isEmpty() && !w.byTheClock) l << changeNear(wall.toSecsSinceEpoch(), zone);   // cron makes up for it at once
                if (l.size() > 1 && !w.byTheClock) l.removeLast();                                  // ... and doesn't run it twice
                for (const qint64 t : l)
                    if (t > from && (best < 0 || t < best)) best = t;
            }
            if (best >= 0 && !w.byTheClock) break;                   // (the later ones are later)
        }
        if (best >= 0) return QDateTime::fromSecsSinceEpoch(best, zone);
    }
    return {};
}

QList<qint64> between(const When& w, qint64 from, qint64 to, const QTimeZone& zone, int most)
{
    QList<qint64> l;
    if (!w.isValid() || !zone.isValid() || to <= from) return l;
    const auto offset = [&zone](qint64 t) { return zone.offsetFromUtc(QDateTime::fromSecsSinceEpoch(t, QTimeZone::UTC)); };
    const int before = offset(from - 86400);
    const bool steady = offset(to + 86400) == before;               // (the clocks don't change: no need to ask for every minute)
    const QList<int> minutes = numbers(w.minutes), hours = numbers(w.hours);
    const QDate end = QDateTime::fromSecsSinceEpoch(to, zone).date();
    for (QDate day = QDateTime::fromSecsSinceEpoch(from, zone).date(); day <= end && l.size() < most; day = day.addDays(1)) {
        if (!dayMatches(w, day)) continue;
        const qint64 midnight = QDateTime(day, QTime(0, 0), QTimeZone::UTC).toSecsSinceEpoch();
        for (const int h : hours)
            for (const int m : minutes) {
                const qint64 wall = midnight + h * 3600 + m * 60;
                QList<qint64> at{wall - before};
                if (!steady) {
                    at = moments(QDateTime::fromSecsSinceEpoch(wall, QTimeZone::UTC), zone);
                    if (at.isEmpty() && !w.byTheClock) at << changeNear(wall, zone);
                    if (at.size() > 1 && !w.byTheClock) at.removeLast();
                }
                for (const qint64 t : std::as_const(at))
                    if (t >= from && t < to) l << t;
            }
    }
    std::sort(l.begin(), l.end());
    l.erase(std::unique(l.begin(), l.end()), l.end());
    return l.size() > most ? l.mid(0, most) : l;
}

bool dayFirst() { return isDayFirst(); }

QString fieldsOf(const Choice& c)
{
    if (c.every == QLatin1String("hour")) return QStringLiteral("%1 * * * *").arg(c.minute);
    const QString time = QStringLiteral("%1 %2 ").arg(c.minute).arg(c.hour);
    if (c.every == QLatin1String("weekdays")) return time + QStringLiteral("* * 1-5");
    if (c.every == QLatin1String("month1")) return time + QStringLiteral("1 * *");
    if (c.every == QLatin1String("month15")) return time + QStringLiteral("15 * *");
    if (c.every.size() == 1) return time + QStringLiteral("* * ") + c.every;
    return time + QStringLiteral("* * *");
}

Choice choiceOf(const QString& fields)
{
    const QStringList f = fields.split(QLatin1Char(' '));
    Choice c{QStringLiteral("other"), 4, 0};
    bool minute = false, hour = false;
    if (f.size() != 5) return c;
    const int m = f.at(0).toInt(&minute), h = f.at(1).toInt(&hour);
    if (!minute || (!hour && f.at(1) != QLatin1String("*"))) return c;
    c.minute = m;
    if (hour) c.hour = h;
    const QString rest = f.mid(2).join(QLatin1Char(' '));
    if (!hour) {
        if (rest == QLatin1String("* * *")) c.every = QStringLiteral("hour");
        return c;
    }
    static const QRegularExpression weekday(QStringLiteral("^\\* \\* ([0-6])$"));
    if (rest == QLatin1String("* * *")) c.every = QStringLiteral("day");
    else if (rest == QLatin1String("* * 1-5")) c.every = QStringLiteral("weekdays");
    else if (rest == QLatin1String("1 * *")) c.every = QStringLiteral("month1");
    else if (rest == QLatin1String("15 * *")) c.every = QStringLiteral("month15");
    else if (const auto one = weekday.match(rest); one.hasMatch()) c.every = one.captured(1);
    return c;
}

QString dayAndTime(const QDateTime& t)
{
    const QLocale en(QLocale::English, QLocale::UnitedStates);       // (the words in English, as everything else in the app)
    return en.toString(t.date(), isDayFirst() ? QStringLiteral("dddd, d MMMM") : QStringLiteral("dddd, MMMM d")) + QStringLiteral(" at ") + clock(t.time().hour(), t.time().minute());
}

QString took(qint64 s)
{
    if (s < 60) return s <= 0 ? QStringLiteral("Under 1 s") : QStringLiteral("%1 s").arg(s);
    if (s < 3600) return s % 60 ? QStringLiteral("%1 min %2 s").arg(s / 60).arg(s % 60) : QStringLiteral("%1 min").arg(s / 60);
    return s % 3600 / 60 ? QStringLiteral("%1 h %2 min").arg(s / 3600).arg(s % 3600 / 60) : QStringLiteral("%1 h").arg(s / 3600);
}

// ---------------------------------------------------------------------------------------------------------------
// The table

namespace {

const char kRun[] = "\"$HOME/.local/share/packrat/run\"";

QString idOfComment(const QByteArray& line)
{
    static const QRegularExpression ours(QStringLiteral("^# Packrat ([0-9a-f]{8}) "));
    const auto m = ours.match(QString::fromLatin1(line));
    return m.hasMatch() ? m.captured(1) : QString();
}

// Also one that somebody made a comment of, or gave another time.
QString idOfCall(const QByteArray& line)
{
    static const QRegularExpression ours(QStringLiteral("/bin/sh \"\\$HOME/\\.local/share/packrat/run\" ([0-9a-f]{8})\\s*$"));
    const auto m = ours.match(QString::fromLatin1(line));
    return m.hasMatch() ? m.captured(1) : QString();
}

QByteArray bare(const QByteArray& line) { return line.endsWith('\n') ? line.chopped(1) : line; }
QString idOf(const QByteArray& line)
{
    const QString c = idOfComment(bare(line));
    return c.isEmpty() ? idOfCall(bare(line)) : c;
}

// A setting that would count for the lines under it too.
bool changesLinesBelow(const QByteArray& line)
{
    static const QRegularExpression one(QStringLiteral("^\\s*[\"']?(CRON_TZ|TZ|SHELL|HOME|ENV|BASH_ENV|RANDOM_DELAY|START_HOURS_RANGE)[\"']?\\s*="));
    return one.match(QString::fromLatin1(line)).hasMatch();
}

}  // namespace

QList<QByteArray> linesOf(const QByteArray& table)
{
    QList<QByteArray> l;
    for (qsizetype i = 0; i < table.size();) {
        const qsizetype n = table.indexOf('\n', i);
        const qsizetype end = n < 0 ? table.size() : n + 1;
        l << table.mid(i, end - i);
        i = end;
    }
    return l;
}

QString ownerOf(const QByteArray& line) { return idOf(line); }

QByteArray commentFor(const QString& id, const QString& name, const QString& line)
{
    QString s = QStringLiteral("# Packrat %1 %2: %3").arg(id, name.simplified(), line);
    for (QChar& c : s)
        if (c.unicode() < 0x20 || c.unicode() == 0x7f) c = QLatin1Char(' ');
    if (s.size() > 300) s = s.left(s.at(298).isHighSurrogate() ? 298 : 299) + QChar(0x2026);   // (it's there to be read: the command itself is in a file)
    return s.toUtf8();
}

QByteArray callFor(const QString& id, const QString& when) { return (when + QStringLiteral(" /bin/sh ") + QLatin1String(kRun) + QLatin1Char(' ') + id).toLatin1(); }

QList<Entry> entries(const QByteArray& table)
{
    QList<Entry> l;
    const auto at = [&l](const QString& id) -> Entry& {
        for (Entry& e : l)
            if (e.id == id) return e;
        l << Entry{id, {}, {}};
        return l.last();
    };
    for (const QByteArray& one : linesOf(table)) {
        const QByteArray line = bare(one);
        if (const QString id = idOfComment(line); !id.isEmpty()) {
            if (Entry& e = at(id); e.comment.isEmpty()) e.comment = line;
        } else if (const QString call = idOfCall(line); !call.isEmpty()) {
            if (Entry& e = at(call); e.call.isEmpty()) e.call = line;
        }
    }
    return l;
}

QByteArray with(const QByteArray& table, const QString& id, const QByteArray& comment, const QByteArray& call)
{
    QList<QByteArray> lines = linesOf(table);
    int at = -1;
    for (int i = 0; i < lines.size(); ++i)
        if (idOf(lines.at(i)) == id) {
            if (at < 0) at = i;
            lines[i].clear();
        }
    if (at < 0) {
        at = int(lines.size());
        for (int i = 0; i < lines.size(); ++i)
            if (changesLinesBelow(lines.at(i))) {
                at = i;
                while (at > 0 && lines.at(at - 1).startsWith('#') && idOf(lines.at(at - 1)).isEmpty()) --at;   // (what is said about it stays with it)
                break;
            }
    }
    QByteArray r = lines.mid(0, at).join();
    if (!r.isEmpty() && !r.endsWith('\n')) r += '\n';
    r += comment + '\n' + call + '\n';
    return r + lines.mid(at).join();
}

QByteArray without(const QByteArray& table, const QString& id)
{
    QByteArray r;
    for (const QByteArray& line : linesOf(table))
        if (idOf(line) != id) r += line;
    return r;
}

bool setsZone(const QByteArray& table)
{
    static const QRegularExpression one(QStringLiteral("^\\s*(CRON_TZ|TZ)\\s*="), QRegularExpression::MultilineOption);
    return one.match(QString::fromLatin1(table)).hasMatch();
}

// ---------------------------------------------------------------------------------------------------------------
// The scripts

namespace {

// The user's own shell, if it is one that can be given a command; else sh.
const char kShell[] =
    "s=$(getent passwd \"$(id -u)\" 2>/dev/null | cut -d: -f7)\n"
    "[ -n \"$s\" ] || s=$(sed -n \"s|^$(id -un):.*:||p\" /etc/passwd 2>/dev/null)\n"
    "case ${s##*/} in sh|bash|dash|ash|ksh|ksh93|mksh|zsh|fish) [ -x \"$s\" ] || s=/bin/sh;; *) s=/bin/sh;; esac\n";
// As a sign-in over SSH has it, before the shell reads its own files.
const char kPath[] = "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin";

QString script(const QString& text) { return QStringLiteral("sh -c ") + shellQuote(text); }

QString clean(QByteArray bytes)
{
    QString s = QString::fromUtf8(bytes);
    static const QRegularExpression colors(QStringLiteral("\x1b(\\[[0-9;?]*[A-Za-z]|\\][^\x07\x1b]*(\x07|\x1b\\\\)|[()][A-Za-z0-9])"));
    s.remove(colors);
    s.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    QStringList lines = s.split(QLatin1Char('\n'));
    for (QString& l : lines) {
        if (const int r = int(l.lastIndexOf(QLatin1Char('\r'), -2)); r >= 0) l = l.mid(r + 1);   // a line that was written over
        l.remove(QLatin1Char('\r'));
        for (QChar& c : l)
            if (c.unicode() < 0x20 && c != QLatin1Char('\t')) c = QLatin1Char(' ');
    }
    return lines.join(QLatin1Char('\n')).trimmed();
}

QString firstLine(const QByteArray& err)
{
    QString s = QString::fromUtf8(err).trimmed().section(QLatin1Char('\n'), 0, 0).trimmed();
    if (s.startsWith(QLatin1String("crontab: "))) s = s.mid(9);
    return s;
}

}  // namespace

QByteArray runner()
{
    return QByteArray(
               "#!/bin/sh\n"
               "# Packrat put this here. The lines \"# Packrat ...\" in this user's crontab call it with the id of a command in the folder\n"
               "# \"commands\". It runs the command as after a sign-in, never twice at once, and keeps its last ten runs in \"results\".\n"
               "umask 077\n"
               "id=$1\n"
               "d=$HOME/.local/share/packrat\n"
               "case $id in ''|*[!0-9a-f]*) exit 64;; esac\n"
               "o=$d/results/$id\n"
               "[ -r \"$d/commands/$id\" ] || { echo \"Packrat: the command $id isn't there any more.\" >&2; exit 66; }\n"
               "mkdir -p \"$o\" || exit 73\n"
               // What the first lines of its file say (CronJobs.h); a saved command's file has none of them.
               "h=$(sed -n '/^# Packrat: /!q;p' \"$d/commands/$id\")\n"
               "w=$(printf '%s\\n' \"$h\" | sed -n 's/^# Packrat: once on \\([0-9-]*\\)$/\\1/p')\n"
               "a=; case $h in *'# Packrat: starts afterwards'*) a=1;; esac\n"
               "left() {\n"
               "    n=$(date +%s)\n"
               "    l=$(ls \"$o\" | sort -n | tail -n 1)\n"
               "    [ -n \"$l\" ] && case $(head -n 1 \"$o/$l\") in *left) rm -f \"$o/$l\";; esac\n"
               "    echo \"$n left\" > \"$o/$n\"\n"
               "    exit 0\n"
               "}\n"
               "if command -v flock >/dev/null 2>&1; then\n"
               "    exec 9>\"$o/.lock\"\n"
               "    if ! flock -n 9; then\n"
               "        [ -n \"$a\" ] || left\n"
               "        exec 8>\"$o/.wait\"\n"                       // (one may wait for it to end, not a whole line of them)
               "        flock -n 8 || left\n"
               "        flock 9\n"
               "        exec 8>&-\n"
               "    fi\n"
               "else\n"
               "    if ! mkdir \"$o/.locked\" 2>/dev/null; then\n"
               "        p=$(cat \"$o/.locked/pid\" 2>/dev/null)\n"
               "        [ -n \"$p\" ] && kill -0 \"$p\" 2>/dev/null && left\n"
               "    fi\n"
               "    echo $$ > \"$o/.locked/pid\"\n"
               "fi\n"
               // One for a single day: its line comes again next year. Started by hand ("now") it doesn't count.
               "if [ -n \"$w\" ] && [ \"$2\" != now ]; then\n"
               "    if [ \"${w%%-*}\" != \"$(date +%Y)\" ] || [ \"$(cat \"$o/.once\" 2>/dev/null)\" = \"$w\" ]; then\n"
               "        [ -d \"$o/.locked\" ] && { rm -f \"$o/.locked/pid\"; rmdir \"$o/.locked\"; }\n"
               "        exit 0\n"
               "    fi\n"
               "    echo \"$w\" > \"$o/.once\"\n"
               "fi\n"
               "if [ -r \"$o/.now\" ]; then\n"
               "    read -r n p < \"$o/.now\"\n"
               "    [ -n \"$n\" ] && echo \"$n cut\" > \"$o/$n\"\n"
               "fi\n"
               "b=$(date +%s)\n"
               "echo \"$b $$\" > \"$o/.now\"\n")
           + kShell
           // ("set -e" means something else to fish.)
           + "case ${s##*/} in fish) [ \"$(sed '/^# Packrat: /d' \"$d/commands/$id\" | sed q)\" = 'set -e' ] && s=/bin/sh;; esac\n"
             "SHELL=$s; PATH=" + kPath + "; USER=$(id -un); LOGNAME=$USER; export SHELL PATH USER LOGNAME\n"
             "if [ -z \"$LANG\" ]; then\n"
             "    for f in /etc/default/locale /etc/locale.conf; do [ -r \"$f\" ] && LANG=$(sed -n 's/^LANG=\"\\{0,1\\}\\([A-Za-z0-9_.@-]*\\).*/\\1/p' \"$f\"); done\n"
             "    [ -n \"$LANG\" ] && export LANG\n"
             "fi\n"
             "cd \"$HOME\" || exit 73\n"
             "rm -f \"$o/.code\" \"$o/.stop\"\n"
             // Told to end (by Stop, which leaves .stop, or because the server goes off), it still writes down what there was.
             "k=; trap 'k=1' TERM\n"
             "{ { \"$s\" -l -c \"$(cat \"$d/commands/$id\")\" </dev/null 2>&1; echo $? > \"$o/.code\"; } | (trap '' TERM; exec tail -c 16000 > \"$o/.text\"); } 9>&-\n"
             "e=$(date +%s)\n"
             "c=$(cat \"$o/.code\" 2>/dev/null)\n"
             "if [ -n \"$k\" ] && [ \"$c\" != 0 ]; then c=cut; [ -e \"$o/.stop\" ] && c=stop; fi\n"
             "{ echo \"$e ${c:-255}\"; cat \"$o/.text\"; } > \"$o/.new\" && mv -f \"$o/.new\" \"$o/$b\"\n"
             "rm -f \"$o/.now\" \"$o/.code\" \"$o/.text\" \"$o/.stop\"\n"
             "ls \"$o\" | sort -rn | sed 1,10d | while read -r f; do rm -f \"$o/$f\"; done\n"
             "[ -d \"$o/.locked\" ] && { rm -f \"$o/.locked/pid\"; rmdir \"$o/.locked\"; }\n"
             "exit 0\n";
}

QString lookCommand()
{
    return script(QStringLiteral(
        "LC_ALL=C; export LC_ALL\n"
        "command -v crontab >/dev/null 2>&1 || { printf 'NONE\\t1\\n'; exit 0; }\n"
        "z=$(timedatectl show -p Timezone --value 2>/dev/null)\n"
        "[ -n \"$z\" ] || z=$(cat /etc/timezone 2>/dev/null)\n"
        "[ -n \"$z\" ] || z=$(readlink -f /etc/localtime 2>/dev/null | sed -n 's|.*/zoneinfo/||p')\n"
        "printf 'ZONE\\t%s\\nNOW\\t%s\\nOFFSET\\t%s\\n' \"$z\" \"$(date +%s)\" \"$(date +%z)\"\n"
        "r=1\n"
        "if ! systemctl is-active --quiet cron crond cronie cron.target 2>/dev/null && [ -r /proc/1/comm ]; then\n"
        "    r=0; for f in /proc/[0-9]*/comm; do read -r c < \"$f\"; case $c in cron|crond|cronie|fcron|dcron|busybox) r=1;; esac; done 2>/dev/null\n"
        "fi\n"
        "printf 'RUNS\\t%s\\nTABLE\\n' \"$r\"\n"
        "crontab -l </dev/null\n"));
}

Look parseLook(const QByteArray& out, const QByteArray& err, int exitCode)
{
    Look l;
    const qsizetype table = out.startsWith("TABLE\n") ? 0 : out.indexOf("\nTABLE\n") + 1;
    const QByteArray head = table > 0 ? out.left(table) : out;
    for (const QByteArray& line : head.split('\n')) {
        const QByteArray key = line.left(qMax<qsizetype>(0, line.indexOf('\t'))), value = line.mid(line.indexOf('\t') + 1).trimmed();
        if (key == "NONE") l.none = true;
        else if (key == "ZONE") l.zone = QString::fromLatin1(value);
        else if (key == "NOW") l.now = value.toLongLong();
        else if (key == "RUNS") l.running = value != "0";
        else if (key == "OFFSET" && value.size() == 5) l.offset = (value.at(0) == '-' ? -60 : 60) * (value.mid(1, 2).toInt() * 60 + value.mid(3, 2).toInt());
    }
    if (l.none) return l;
    if (table <= 0) {
        l.problem = QStringLiteral("The server's answer about its schedule couldn't be read.");
        return l;
    }
    l.table = out.mid(table + 6);
    if (exitCode != 0) {
        const QString said = QString::fromUtf8(err);
        // Nobody has written one yet (the second way of saying it is BusyBox's).
        const bool empty = said.contains(QLatin1String("no crontab for"), Qt::CaseInsensitive) || said.contains(QLatin1String("No such file"), Qt::CaseInsensitive);
        if (!empty || !l.table.isEmpty()) {
            l.table.clear();
            l.problem = said.contains(QLatin1String("not allowed"), Qt::CaseInsensitive) ? QStringLiteral("The server doesn't allow this user a schedule (cron.allow and cron.deny there say who has one).")
                                                                                         : QStringLiteral("The server's schedule couldn't be read: %1").arg(firstLine(err));
            return l;
        }
    }
    l.ok = true;
    return l;
}

QTimeZone zoneOf(const Look& l)
{
    const QTimeZone named(l.zone.toLatin1());
    if (!l.zone.isEmpty() && named.isValid()) return named;
    return QTimeZone::fromSecondsAheadOfUtc(l.offset);
}

QString printBytes(const QByteArray& bytes)
{
    QString s = QStringLiteral("printf '");
    s.reserve(bytes.size() + 32);
    for (qsizetype i = 0; i < bytes.size(); ++i) {
        const uchar c = uchar(bytes.at(i));
        if (c >= 0x20 && c < 0x7f && c != '\'' && c != '\\' && c != '%' && (i || c != '-')) s += QLatin1Char(char(c));
        else s += QStringLiteral("\\%1").arg(uint(c), 3, 8, QLatin1Char('0'));
    }
    return s + QLatin1Char('\'');
}

QString writeCommand(const Write& w)
{
    // In a shell of its own ("sh -c"), so that every step may end it. The files are written beside the ones they replace
    // first, so that a full drive is noticed before anything is changed.
    const QString file = QStringLiteral("\"$d/commands/%1\"").arg(w.id);
    QString s = QStringLiteral(
        "LC_ALL=C; export LC_ALL; umask 077\n"
        "d=$HOME/.local/share/packrat\n"
        "mkdir -p \"$d/commands\" \"$d/results\" \"$d/crontab-before\" || exit 73\n"
        "w=$(mktemp -d \"$d/new.XXXXXX\") || exit 73\n"
        "trap 'rm -f \"$w/was\" \"$w/now\" \"$w/err\" \"$w/after\" \"$w/run\" \"$w/line\"; rmdir \"$w\" 2>/dev/null' EXIT\n");
    s += QStringLiteral("{ %1 > \"$w/was\" && %2 > \"$w/after\" && %3 > \"$w/run\"").arg(printBytes(w.before), printBytes(w.after), printBytes(runner()));
    if (!w.line.isEmpty()) s += QStringLiteral(" && %1 > \"$w/line\"").arg(printBytes(w.line.toUtf8() + '\n'));
    s += QStringLiteral(
        "; } || exit 73\n"
        "had=1\n"
        "crontab -l </dev/null > \"$w/now\" 2> \"$w/err\" || {\n"
        "    had=0\n"
        "    if [ -s \"$w/now\" ] || ! grep -q -i -e 'no crontab for' -e 'no such file' \"$w/err\"; then cat \"$w/err\" >&2; exit 74; fi\n"
        "}\n"
        "[ \"$(cat \"$w/now\"; echo .)\" = \"$(cat \"$w/was\"; echo .)\" ] || exit 75\n"
        // The last five tables as they were, each once.
        "if [ $had = 1 ]; then\n"
        "    cp \"$w/now\" \"$d/crontab-before/$(date +%Y%m%d-%H%M%S)-$$\" || exit 73\n"
        "    ls \"$d/crontab-before\" | sort -r | sed 1,5d | while read -r f; do case $f in [0-9]*-[0-9]*) rm -f \"$d/crontab-before/$f\";; esac; done\n"
        "fi\n");
    // (The script and the command first when a line is added: cron may read the table at once.)
    if (w.id.isEmpty()) {
        s += QStringLiteral("crontab \"$w/after\" >&2 </dev/null || exit 76\n");
    } else if (!w.line.isEmpty()) {
        s += QStringLiteral("chmod 700 \"$w/run\"; mv -f \"$w/run\" \"$d/run\" || exit 73\n"
                            "[ -e %1 ] || cp \"$w/line\" %1 || exit 73\n"
                            "crontab \"$w/after\" >&2 </dev/null || exit 76\n"
                            "mv -f \"$w/line\" %1 || exit 73\n").arg(file);
    } else {
        s += QStringLiteral("crontab \"$w/after\" >&2 </dev/null || exit 76\n"
                            "rm -f %1\n").arg(file);
        if (w.forget) s += QStringLiteral("o=$d/results/%1; [ ! -d \"$o\" ] || { rm -f \"$o\"/[0-9]* \"$o/.lock\" \"$o/.wait\" \"$o/.once\" \"$o/.now\" \"$o/.code\" \"$o/.text\" \"$o/.stop\" \"$o/.new\"; rmdir \"$o\" 2>/dev/null; }\n").arg(w.id);
    }
    return script(s + QStringLiteral("exit 0\n"));
}

QString writeProblem(int exitCode, const QByteArray& err)
{
    const QString said = firstLine(err);
    switch (exitCode) {
    case 0: return {};
    case kChanged: return QStringLiteral("Somebody else changed the server's schedule in the meantime, so nothing was written. Look at the new lines and save once more.");
    case kNoTable: return QStringLiteral("The server's schedule couldn't be read, so nothing was written: %1").arg(said);
    case kRefused: return QStringLiteral("The server's crontab didn't take the lines, so its schedule is as it was: %1").arg(said);
    case kNoFolder: return QStringLiteral("Nothing could be written to the server, so its schedule is as it was: %1").arg(said);
    default: return said.isEmpty() ? QStringLiteral("The schedule wasn't written: the server ended with error %1.").arg(exitCode) : QStringLiteral("The schedule wasn't written: %1").arg(said);
    }
}

QString oursFunction()
{
    // (the script itself, also when cron's own shell stands before it: there its name still has the quotes of the table)
    return QStringLiteral("ours() {\n"
                          "    case $1 in ''|0*|1|*[!0-9]*) return 1;; esac\n"
                          "    if [ -r /proc/$$/cmdline ]; then c=$({ tr '\\0' ' ' < \"/proc/$1/cmdline\"; } 2>/dev/null)\n"
                          "    else c=$(ps -ww -o args= -p \"$1\" 2>/dev/null); fi\n"
                          "    case \"$c \" in *\"packrat/run $2 \"*|*\"packrat/run\\\" $2 \"*|*\"") + QLatin1String(kRunsLine) + QStringLiteral(" $2 \"*) return 0;; esac\n"
                          "    return 1\n"
                          "}\n");
}

QString runsCommand(const QStringList& ids)
{
    return script(QStringLiteral("LC_ALL=C; export LC_ALL\n") + oursFunction() + QStringLiteral(
                      "for i in %1; do\n"
                      "    o=$HOME/.local/share/packrat/results/$i\n"
                      "    [ -d \"$o\" ] || continue\n"
                      "    if [ -r \"$o/.now\" ]; then read -r s p < \"$o/.now\"; if ours \"$p\" \"$i\"; then a=1; else a=0; fi; printf 'NOW\\t%s\\t%s\\t%s\\n' \"$i\" \"$s\" \"$a\"; fi\n"
                      "    ls \"$o\" | sort -rn | sed 10q | while read -r f; do\n"
                      "        n=$(wc -c < \"$o/$f\") || continue\n"
                      "        printf 'RUN\\t%s\\t%s\\t%s\\n' \"$i\" \"$f\" $((n)); cat \"$o/$f\"; printf '\\n'\n"
                      "    done\n"
                      "done\n"
                      "exit 0\n").arg(ids.join(QLatin1Char(' '))));
}

QHash<QString, QList<Run>> parseRuns(const QByteArray& out)
{
    QHash<QString, QList<Run>> all;
    for (qsizetype i = 0; i < out.size();) {
        const qsizetype end = out.indexOf('\n', i);
        if (end < 0) break;
        const QList<QByteArray> f = out.mid(i, end - i).split('\t');
        i = end + 1;
        if (f.size() != 4) continue;
        const QString id = QString::fromLatin1(f.at(1));
        Run r;
        r.start = f.at(2).toLongLong();
        if (f.at(0) == "NOW") {
            (f.at(3).trimmed() == "1" ? r.now : r.cut) = true;
            all[id].prepend(r);
        } else if (f.at(0) == "RUN") {
            const QByteArray text = out.mid(i, qMax<qsizetype>(0, f.at(3).toLongLong()));
            i += text.size() + 1;
            const qsizetype first = text.indexOf('\n');
            const QList<QByteArray> head = text.left(first < 0 ? text.size() : first).split(' ');
            if (r.start <= 0 || head.size() != 2) continue;
            r.end = head.at(0).toLongLong();
            r.left = head.at(1) == "left";
            r.cut = head.at(1) == "cut";
            r.stopped = head.at(1) == "stop";
            r.code = head.at(1).toInt();
            r.output = first < 0 ? QString() : clean(text.mid(first + 1));
            all[id] << r;
        }
    }
    return all;
}

Result resultOf(const Run& r)
{
    const QString warn = QStringLiteral("warn"), ok = QStringLiteral("ok");
    if (r.now) return {QStringLiteral("accent"), QStringLiteral("Runs now")};
    if (r.left) return {warn, QStringLiteral("Left out: the last one still ran")};
    if (r.stopped) return {QStringLiteral("muted"), QStringLiteral("Stopped")};
    if (r.cut) return {warn, QStringLiteral("Cut off before its end")};
    const QString& o = r.output;
    const auto has = [&o](const char* s) { return o.contains(QLatin1String(s), Qt::CaseInsensitive); };
    if (r.code == 0) {
        static const QRegularExpression space(QStringLiteral("Total reclaimed space:\\s*([\\d.]+)\\s*([kMGT]?B)")), packages(QStringLiteral("(\\d+) upgraded, (\\d+) newly installed"));
        QString freed;
        double sum = 0;
        int n = 0;
        for (auto it = space.globalMatch(o); it.hasNext(); ++n) {
            const auto m = it.next();
            sum += m.captured(1).toDouble();
            freed = m.captured(1) + QLatin1Char(' ') + (m.captured(2) == QLatin1String("kB") ? QStringLiteral("KB") : m.captured(2));
        }
        if (n == 1) return {ok, sum > 0 ? freed + QStringLiteral(" freed") : QStringLiteral("Nothing to free")};
        if (const auto m = packages.match(o); m.hasMatch()) {
            const int all = m.captured(1).toInt() + m.captured(2).toInt();
            return {ok, all == 0 ? QStringLiteral("Everything is up to date") : all == 1 ? QStringLiteral("1 package updated") : QStringLiteral("%1 packages updated").arg(all)};
        }
        return {ok, QStringLiteral("Done")};
    }
    if (has("Cannot connect to the Docker daemon") || has("failed to connect to the docker API")) return {warn, QStringLiteral("Docker didn't run")};
    static const QRegularExpression differ(QStringLiteral("WARNING: (\\d+) computed checksums? did NOT match")), gone(QStringLiteral("WARNING: (\\d+) listed files? could not be read"));
    if (const auto m = differ.match(o); m.hasMatch()) return {warn, m.captured(1) == QLatin1String("1") ? QStringLiteral("1 file differs") : m.captured(1) + QStringLiteral(" files differ")};
    if (const auto m = gone.match(o); m.hasMatch()) return {warn, m.captured(1) == QLatin1String("1") ? QStringLiteral("1 file is missing") : m.captured(1) + QStringLiteral(" files are missing")};
    if (has("test result: FAILED")) return {warn, QStringLiteral("The drive is failing")};
    if (has("is not a mountpoint")) return {warn, QStringLiteral("The drive isn't connected")};
    if (has("sudo: a password is required") || has("sudo: a terminal is required")) return {warn, QStringLiteral("sudo wanted a password")};
    if (has("[Y/n]") || has("[y/N]")) return {warn, QStringLiteral("It asked a question, and nobody was there")};
    if (r.code == 127) return {warn, QStringLiteral("The command wasn't found")};
    if (has("No space left on device")) return {warn, QStringLiteral("No room left on the drive")};
    if (r.code == 126 || has("Permission denied")) return {warn, QStringLiteral("It wasn't allowed to")};
    if (has("Could not resolve") || has("Temporary failure in name resolution") || has("Temporary failure resolving")) return {warn, QStringLiteral("There was no internet")};
    if (r.code > 128 && r.code < 160) return {warn, QStringLiteral("It was stopped")};
    return {warn, QStringLiteral("Ended with error %1").arg(r.code)};
}

// ---------------------------------------------------------------------------------------------------------------
// Can it run there?

namespace {

// The words a command begins with that aren't it: "FOO=bar", "nohup". sudo: with its own options.
QStringList itself(QStringList w, bool* sudo)
{
    static const QRegularExpression setting(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*="));
    static const QSet<QString> before = {"nohup", "time", "exec", "nice", "ionice", "command", "!"};
    while (!w.isEmpty()) {
        if (setting.match(w.at(0)).hasMatch() || before.contains(w.at(0))) {
            w.removeFirst();
            while (!w.isEmpty() && w.at(0).startsWith(QLatin1Char('-'))) w.removeFirst();
        } else if (w.at(0) == QLatin1String("sudo")) {
            *sudo = true;
            w.removeFirst();
            while (!w.isEmpty() && w.at(0).startsWith(QLatin1Char('-'))) {
                const QString o = w.takeFirst();
                if (o == QLatin1String("--")) break;
                if ((o == QLatin1String("-u") || o == QLatin1String("-g") || o == QLatin1String("-C") || o == QLatin1String("-p")) && !w.isEmpty()) w.removeFirst();
            }
        } else {
            break;
        }
    }
    return w;
}

}  // namespace

QString checkCommand(const QString& line)
{
    QStringList plain, asked;
    bool any = false;
    static const QRegularExpression simple(QStringLiteral("^[A-Za-z0-9_@%+:,./~-]+$"));
    static const QSet<QString> grammar = {"if", "then", "else", "elif", "fi", "for", "while", "until", "do", "done", "case", "esac", "{", "}", "[[", "in", "function"};
    for (const commands::Piece& p : commands::taken(line).all) {
        bool sudo = false;
        const QStringList w = itself(p.words, &sudo);
        any = any || sudo;
        if (w.isEmpty() || !simple.match(w.at(0)).hasMatch() || grammar.contains(w.at(0))) continue;
        if (!sudo) {
            if (!plain.contains(w.at(0))) plain << w.at(0);
            continue;
        }
        QStringList q;
        for (const QString& one : w) q << shellQuote(one);
        const QString all = q.join(QLatin1Char(' '));
        if (!asked.contains(all)) asked << all;
    }
    QString s = QStringLiteral("LC_ALL=C; export LC_ALL\n") + QLatin1String(kShell);
    // "command -v" as the shell on the schedule would see it: a home folder and the usual path, then the user's own files.
    s += QStringLiteral("k() { (cd \"$HOME\"; env -i HOME=\"$HOME\" USER=\"$(id -un)\" LOGNAME=\"$(id -un)\" SHELL=\"$s\" PATH=%1 \"$s\" -l -c \"command -v $1\" </dev/null >/dev/null 2>&1) || printf 'MISSING\\t%s\\n' \"$1\"; }\n").arg(QLatin1String(kPath));
    for (const QString& w : std::as_const(plain)) s += QStringLiteral("k %1\n").arg(w.startsWith(QLatin1Char('~')) ? w : shellQuote(w));
    if (any) {
        s += QStringLiteral("k sudo\nif [ \"$(id -u)\" != 0 ] && command -v sudo >/dev/null 2>&1; then\n"
                            "    if l=$(sudo -k -n -l 2>/dev/null </dev/null); then printf '%s\\n' \"$l\" | sed 's/^/LIST\\t/'; else printf 'ASKS\\t1\\n'; fi\n");
        for (const QString& a : std::as_const(asked)) s += QStringLiteral("    printf 'MAY\\t%s\\n' \"$(sudo -k -n -l -- %1 2>/dev/null </dev/null | sed 1q)\"\n").arg(a);
        s += QStringLiteral("else printf 'ROOT\\t1\\n'; fi\n");
        for (const QString& a : std::as_const(asked)) s += printBytes("NAME\t" + a.toUtf8() + '\n') + QLatin1Char('\n');
    }
    return script(s + QStringLiteral("exit 0\n"));
}

Check parseCheck(const QByteArray& out)
{
    Check c;
    QStringList list, may, names;
    bool asks = false, root = false;
    for (const QString& line : QString::fromUtf8(out).split(QLatin1Char('\n'))) {
        const QString key = line.section(QLatin1Char('\t'), 0, 0), value = line.section(QLatin1Char('\t'), 1);
        if (key == QLatin1String("MISSING")) c.missing << value;
        else if (key == QLatin1String("LIST")) list << value;
        else if (key == QLatin1String("MAY")) may << value.trimmed();
        else if (key == QLatin1String("ASKS")) asks = true;
        else if (key == QLatin1String("ROOT")) root = true;
        else if (key == QLatin1String("NAME")) names << commands::taken(value).all.value(0).words.join(QLatin1Char(' '));
    }
    if (root) return c;
    for (int i = 0; i < names.size(); ++i) {
        if (asks || (!may.value(i).isEmpty() && !freeOfPassword(list.join(QLatin1Char('\n')), may.value(i)))) {
            c.sudo = names.at(i);
            return c;
        }
        if (may.value(i).isEmpty()) c.missing << names.at(i).section(QLatin1Char(' '), 0, 0);
    }
    return c;
}

bool freeOfPassword(const QString& list, const QString& command)
{
    // Its rules, a long one goes on in the next line, further in.
    QStringList rules;
    bool under = false;
    for (const QString& line : list.split(QLatin1Char('\n'))) {
        if (line.contains(QLatin1String("may run the following commands"))) {
            under = true;
            continue;
        }
        if (!under) {
            if (line.contains(QLatin1String("!authenticate"))) return true;
            continue;
        }
        if (line.trimmed().isEmpty()) continue;
        if (line.trimmed().startsWith(QLatin1Char('(')) || rules.isEmpty()) rules << line.trimmed();
        else rules.last() += QLatin1Char(' ') + line.trimmed();
    }
    const auto like = [](const QString& pattern, const QString& text, bool path) {
        QString re;
        for (int i = 0; i < pattern.size(); ++i) {
            const QChar c = pattern.at(i);
            if (c == QLatin1Char('*')) re += path ? QStringLiteral("[^/]*") : QStringLiteral(".*");
            else if (c == QLatin1Char('?')) re += path ? QStringLiteral("[^/]") : QStringLiteral(".");
            else if (c == QLatin1Char('\\') && i + 1 < pattern.size()) re += QRegularExpression::escape(QString(pattern.at(++i)));
            else re += QRegularExpression::escape(QString(c));
        }
        return QRegularExpression(QRegularExpression::anchoredPattern(re)).match(text).hasMatch();
    };
    const QString path = command.section(QLatin1Char(' '), 0, 0), args = command.section(QLatin1Char(' '), 1);
    bool free = false;
    static const QRegularExpression comma(QStringLiteral("(?<!\\\\),\\s*")), tag(QStringLiteral("^([A-Z_]+):\\s*")), who(QStringLiteral("^\\([^)]*\\)\\s*"));
    for (QString rule : rules) {
        rule.remove(who);
        bool pass = false;                                           // without a password, from this command of the rule on
        for (QString one : rule.split(comma, Qt::SkipEmptyParts)) {
            for (auto m = tag.match(one); m.hasMatch(); m = tag.match(one)) {
                if (m.captured(1) == QLatin1String("NOPASSWD")) pass = true;
                else if (m.captured(1) == QLatin1String("PASSWD")) pass = false;
                one = one.mid(m.capturedLength());
            }
            const bool no = one.startsWith(QLatin1Char('!'));
            if (no) one = one.mid(1);
            const QString p = one.section(QLatin1Char(' '), 0, 0), a = one.section(QLatin1Char(' '), 1);
            const bool fits = one == QLatin1String("ALL") || (like(p, path, true) && (a.isEmpty() || (a == QLatin1String("\"\"") ? args.isEmpty() : like(a, args, false))));
            if (fits) free = pass && !no;                            // (the last rule that fits counts)
        }
    }
    return free;
}

}  // namespace core::cron
