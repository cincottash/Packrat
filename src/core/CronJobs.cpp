#include "CronJobs.h"

#include "Commands.h"
#include "MediaFolders.h"
#include "Ssh.h"

#include <QCryptographicHash>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#include <QTime>

#include <algorithm>
#include <utility>

namespace core::cron {

const char kOff[] = "# Packrat switched this off: ";

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }
QString script(const QString& text) { return QStringLiteral("sh -c ") + shellQuote(text); }

// A line's own end: "\n", "\r\n", or nothing at the end of the table.
QByteArray endOf(const QByteArray& line) { return line.endsWith("\r\n") ? QByteArray("\r\n") : line.endsWith('\n') ? QByteArray("\n") : QByteArray(); }
QByteArray bare(const QByteArray& line) { return line.chopped(endOf(line).size()); }

// "  0 3 * * *   command": what stands before the time, the time, the gap, the command.
struct Parts {
    QByteArray lead, when, gap, command;
    bool ok = false;
};
Parts partsOf(const QByteArray& line)
{
    static const QRegularExpression one(QStringLiteral("^([ \\t]*)(@[A-Za-z]+|(?:[^ \\t]+[ \\t]+){4}[^ \\t]+)([ \\t]+)(.*)$"), QRegularExpression::DotMatchesEverythingOption);
    const auto m = one.match(QString::fromLatin1(line));             // (every byte is a letter of its own this way)
    if (!m.hasMatch()) return {};
    return {m.captured(1).toLatin1(), m.captured(2).toLatin1(), m.captured(3).toLatin1(), m.captured(4).toLatin1(), true};
}

bool isSetting(const QByteArray& line, QByteArray* name = nullptr, QByteArray* value = nullptr)
{
    static const QRegularExpression one(QStringLiteral("^[ \\t]*(\"[^\"]*\"|'[^']*'|[A-Za-z_][A-Za-z0-9_]*)[ \\t]*=[ \\t]*(.*?)[ \\t]*$"));
    const auto m = one.match(QString::fromLatin1(line));
    if (!m.hasMatch()) return false;
    const auto plain = [](QByteArray b) {
        if (b.size() > 1 && (b.startsWith('"') || b.startsWith('\'')) && b.endsWith(b.at(0))) b = b.mid(1, b.size() - 2);
        return b;
    };
    if (name) *name = plain(m.captured(1).toLatin1());
    if (value) *value = plain(m.captured(2).toLatin1());
    return true;
}

QString simplify(const QByteArray& when) { return QString::fromLatin1(when).simplified(); }

// The time of a line into the job; false: it can't be read.
bool takeTime(Job* j, const QByteArray& when)
{
    j->when = simplify(when);
    if (j->when.compare(QLatin1String("@reboot"), Qt::CaseInsensitive) == 0) {
        j->when = QStringLiteral("@reboot");
        j->atStart = true;
        return true;
    }
    j->time = parse(j->when);
    return j->time.isValid();
}

// What a comment right over a line says of it; empty: it's no name.
QString nameOfComment(const QByteArray& line)
{
    QString s = QString::fromUtf8(line).trimmed();
    while (s.startsWith(QLatin1Char('#'))) s = s.mid(1).trimmed();
    while (s.endsWith(QLatin1Char('#')) || s.endsWith(QLatin1Char('-')) || s.endsWith(QLatin1Char('='))) s = s.chopped(1).trimmed();
    while (s.startsWith(QLatin1Char('-')) || s.startsWith(QLatin1Char('='))) s = s.mid(1).trimmed();
    static const QRegularExpression letter(QStringLiteral("\\p{L}")), head(QStringLiteral("^m(in(ute)?)?\\s+h(our)?\\s+d"), QRegularExpression::CaseInsensitiveOption);
    if (!letter.match(s).hasMatch() || head.match(s).hasMatch()) return {};
    if (const Parts p = partsOf(s.toUtf8()); p.ok) {                 // a line that somebody took out by hand
        Job j;
        if (takeTime(&j, p.when)) return {};
    }
    if (isSetting(s.toUtf8())) return {};
    return s.size() > 90 ? s.left(89).trimmed() + QChar(0x2026) : s;
}

// "/home/sam/duck.sh >/dev/null 2>&1": "duck.sh"; "sleep 30 && /home/sam/start.sh": "start.sh".
QString nameOfCommand(const QString& command)
{
    QStringList l;
    for (QString w : command.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts)) {
        static const QRegularExpression ends(QStringLiteral("^(\\d?[<>]|&>|[|;&])")), setting(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*="));
        if ((w == QLatin1String("&&") || w == QLatin1String(";")) && (l.value(0) == QLatin1String("sleep") || l.value(0) == QLatin1String("cd"))) {
            l.clear();                                               // (only what leads up to it)
            continue;
        }
        if (ends.match(w).hasMatch()) break;
        if (l.isEmpty() && setting.match(w).hasMatch()) continue;
        const bool last = w.endsWith(QLatin1Char(';'));
        if (last) w.chop(1);
        if (l.isEmpty() && w.contains(QLatin1Char('/'))) w = w.section(QLatin1Char('/'), -1);
        if (!w.isEmpty()) l << w;
        if (last || l.size() == 4) break;
    }
    const QString s = l.join(QLatin1Char(' '));
    if (s.isEmpty()) return command.trimmed().left(40);
    return s.size() > 48 ? s.left(47) + QChar(0x2026) : s;
}

QString flat(QString s)
{
    for (QChar& c : s)
        if (c.unicode() < 0x20 || c.unicode() == 0x7f) c = QLatin1Char(' ');
    return s;
}

// The name in "# Packrat 1a2b3c4d Name: command". A name may have a colon itself: what comes after it is known.
QString nameOfOwn(const QByteArray& comment, const QString& command)
{
    const QString s = QString::fromUtf8(comment).section(QLatin1Char(' '), 3);
    const QString line = flat(oneLine(command));
    for (qsizetype i = s.indexOf(QLatin1String(": ")); i > 0 && !line.isEmpty(); i = s.indexOf(QLatin1String(": "), i + 1)) {
        QString rest = s.mid(i + 2);
        if (rest.endsWith(QChar(0x2026)) && line.startsWith(rest.chopped(1))) return s.left(i);
        if (rest == line) return s.left(i);
    }
    const qsizetype i = s.indexOf(QLatin1String(": "));
    return (i > 0 ? s.left(i) : s).trimmed();
}

QString hashOf(const QByteArray& bytes) { return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha1).toHex().left(8)); }

QList<int> numbers(quint64 bits)
{
    QList<int> l;
    for (int i = 0; i < 64; ++i)
        if (bits >> i & 1) l << i;
    return l;
}

// Every so many, from 0 on: how many; 0: not so.
int evenly(const QList<int>& l, int all)
{
    const int step = l.size() > 1 ? l.at(1) - l.at(0) : 0;
    if (!step || l.at(0) || all % step || l.size() != all / step) return 0;
    for (int i = 1; i < l.size(); ++i)
        if (l.at(i) - l.at(i - 1) != step) return 0;
    return step;
}

const QLocale& english()
{
    static const QLocale l(QLocale::English, QLocale::UnitedStates);
    return l;
}

QString monthAndDay(const QDate& d, bool shorter, bool year)
{
    const QString month = shorter ? QStringLiteral("MMM") : QStringLiteral("MMMM");
    QString f = dayFirst() ? QStringLiteral("d ") + month : month + QStringLiteral(" d");
    if (year) f += dayFirst() ? QStringLiteral(" yyyy") : QStringLiteral(", yyyy");
    return english().toString(d, f);
}

// The place of a job's line in this table, as it was read; -1: it isn't there so.
int placeOf(const QList<QByteArray>& lines, const Job& j)
{
    if (j.line >= 0 && j.line < lines.size() && lines.at(j.line) == j.raw) return j.line;
    return -1;
}

QString title(const QString& s)
{
    static const QSet<QString> small{QStringLiteral("at"), QStringLiteral("of"), QStringLiteral("the"), QStringLiteral("on"), QStringLiteral("to"), QStringLiteral("and"), QStringLiteral("in"), QStringLiteral("but"), QStringLiteral("as"), QStringLiteral("a"), QStringLiteral("from")};
    QStringList l = s.split(QLatin1Char(' '));
    for (int i = 0; i < l.size(); ++i)
        if (!l.at(i).isEmpty() && (i == 0 || !small.contains(l.at(i)))) l[i][0] = l.at(i).at(0).toUpper();
    return l.join(QLatin1Char(' '));
}

const char kAfter[] = "# Packrat: starts afterwards", kOnce[] = "# Packrat: once on ";

}  // namespace

bool Job::operator==(const Job& o) const
{
    return key == o.key && from == o.from && name == o.name && when == o.when && atStart == o.atStart && says == o.says && command == o.command && on == o.on && problem == o.problem && line == o.line && raw == o.raw && zone == o.zone && id == o.id &&
           file == o.file && after == o.after && once == o.once && done == o.done && where == o.where && user == o.user && next == o.next && last == o.last;
}

// ---------------------------------------------------------------------------------------------------------------
// The table

QList<Job> jobsIn(const QByteArray& table)
{
    QList<Job> all;
    const QList<QByteArray> lines = linesOf(table);
    const QList<Entry> own = entries(table);
    QHash<QString, int> seen;
    QSet<QString> had;
    QByteArray zone, above;                                          // the comment right over the line
    const QByteArray mark(kOff);
    for (int i = 0; i < lines.size(); ++i) {
        const QByteArray line = bare(lines.at(i)), over = std::exchange(above, QByteArray());
        if (line.trimmed().isEmpty()) continue;
        if (const QString id = ownerOf(line); !id.isEmpty()) {
            const auto e = std::find_if(own.cbegin(), own.cend(), [&id](const Entry& one) { return one.id == id; });
            const QByteArray there = lines.at(i).endsWith('\n') ? lines.at(i).chopped(1) : lines.at(i);
            if (e == own.cend() || e->call != there || had.contains(id)) continue;   // (the comment over it)
            had.insert(id);
            Job j;
            j.key = j.id = id;
            j.line = i;
            j.raw = lines.at(i);
            j.zone = zone;
            QByteArray body = line;
            if (body.startsWith(mark)) body = body.mid(mark.size());
            else if (body.trimmed().startsWith('#')) {               // made a comment of by hand
                body = body.trimmed();
                while (body.startsWith('#') || body.startsWith(' ') || body.startsWith('\t')) body = body.mid(1);
            }
            j.on = body == line;
            j.comment = bare(e->comment);
            j.name = nameOfOwn(j.comment, {});
            if (j.name.isEmpty()) j.name = QStringLiteral("Job %1").arg(id);
            const Parts p = partsOf(body);
            if (!p.ok || !takeTime(&j, p.when)) j.problem = QStringLiteral("Its time can't be read: %1").arg(p.ok ? j.when : QString::fromUtf8(body));
            all << j;
            continue;
        }
        const bool off = line.startsWith(mark);
        const QByteArray body = off ? line.mid(mark.size()) : line;
        if (!off && body.trimmed().startsWith('#')) {
            above = body;
            continue;
        }
        QByteArray name, value;
        if (!off && isSetting(body, &name, &value)) {
            if (name == "CRON_TZ") zone = value;
            continue;
        }
        Job j;
        j.from = From::Crontab;
        j.line = i;
        j.raw = lines.at(i);
        j.zone = zone;
        j.on = !off;
        j.id = hashOf(body);
        j.key = QStringLiteral("line/%1/%2").arg(j.id).arg(seen[j.id]++);
        const Parts p = partsOf(body);
        if (!p.ok || p.command.trimmed().isEmpty()) {
            j.when = QString();
            j.command = QString::fromUtf8(body).trimmed();
            j.problem = QStringLiteral("This line can't be read: it isn't a time with a command after it.");
        } else {
            j.command = QString::fromUtf8(p.command).trimmed();
            if (!takeTime(&j, p.when)) j.problem = QStringLiteral("Its time can't be read: %1").arg(j.when);
        }
        j.name = nameOfComment(over);
        if (j.name.isEmpty()) j.name = j.problem.isEmpty() ? nameOfCommand(j.command) : QString::fromUtf8(body).simplified().left(90);
        all << j;
    }
    return all;
}

void give(Job* j, const QString& file)
{
    j->file = file;
    const Content c = contentOf(file);
    j->command = c.command;
    j->after = c.after;
    j->once = c.once;
    if (const QString name = nameOfOwn(j->comment, c.command); !name.isEmpty()) j->name = name;
}

QByteArray switched(const QByteArray& table, const Job& j, bool on)
{
    QList<QByteArray> lines = linesOf(table);
    const int at = placeOf(lines, j);
    if (at < 0) return {};
    const QByteArray mark(kOff);
    QByteArray line = lines.at(at);
    if (!on) {
        if (j.on) line.prepend(mark);
    } else if (line.startsWith(mark)) {
        line = line.mid(mark.size());
    } else if (j.isOwn() && !j.on) {                                 // (by hand)
        while (line.startsWith('#') || line.startsWith(' ') || line.startsWith('\t')) line = line.mid(1);
    }
    lines[at] = line;
    return lines.join();
}

bool canRewrite(const Job& j)
{
    QByteArray line = bare(j.raw);
    if (line.startsWith(kOff)) line = line.mid(qsizetype(sizeof(kOff)) - 1);
    const Parts p = partsOf(line);
    return p.ok && QString::fromUtf8(p.command).toUtf8() == p.command;
}

QByteArray lineFor(const Job& j, const QString& when, const QString& command)
{
    QByteArray line = bare(j.raw);
    const QByteArray mark = line.startsWith(kOff) ? QByteArray(kOff) : QByteArray();
    const Parts p = partsOf(line.mid(mark.size()));
    if (!p.ok) return line;
    // Only what is another one now: the gaps, and letters nobody here can read, stay as somebody wrote them.
    const QByteArray time = simplify(p.when) == when.simplified() ? p.when : when.simplified().toLatin1();
    const QByteArray what = QString::fromUtf8(p.command).trimmed() == command.trimmed() ? p.command : command.trimmed().toUtf8();
    return mark + p.lead + time + p.gap + what;
}

QByteArray rewritten(const QByteArray& table, const Job& j, const QString& when, const QString& command)
{
    QList<QByteArray> lines = linesOf(table);
    const int at = placeOf(lines, j);
    if (at < 0) return {};
    lines[at] = lineFor(j, when, command) + endOf(j.raw);
    return lines.join();
}

QByteArray taken(const QByteArray& table, const Job& j, QByteArray* said)
{
    QList<QByteArray> lines = linesOf(table);
    const int at = placeOf(lines, j);
    if (at < 0) return {};
    QByteArrayList gone;
    if (j.isOwn()) {
        for (QByteArray& line : lines)
            if (ownerOf(bare(line)) == j.id) gone << bare(std::exchange(line, QByteArray("")));
    } else {
        // The comment that is its name goes along, unless another line stands right below and may be meant by it too.
        const bool named = at > 0 && ownerOf(bare(lines.at(at - 1))).isEmpty() && !lines.at(at - 1).startsWith(kOff) && lines.at(at - 1).trimmed().startsWith('#') && !nameOfComment(bare(lines.at(at - 1))).isEmpty();
        const bool more = at + 1 < lines.size() && !lines.at(at + 1).trimmed().isEmpty() && (!lines.at(at + 1).trimmed().startsWith('#') || lines.at(at + 1).startsWith(kOff));
        if (named && !more) gone << bare(std::exchange(lines[at - 1], QByteArray("")));
        gone << bare(std::exchange(lines[at], QByteArray("")));
    }
    if (said) *said = gone.join('\n');
    const QByteArray r = lines.join();
    return r.isNull() ? QByteArray("") : r;
}

int otherLines(const QByteArray& table, const Job& j)
{
    if (j.isOwn()) return otherLines(table, j.id);
    return otherLines(table, QString()) - 1;
}

int otherLines(const QByteArray& table, const QString& id)
{
    int n = 0;
    for (const QByteArray& line : linesOf(table))
        if (!line.trimmed().isEmpty() && (id.isEmpty() || ownerOf(bare(line)) != id)) ++n;
    return n;
}

// ---------------------------------------------------------------------------------------------------------------
// The file of a job

QString fileOf(const Content& c)
{
    QStringList l;
    if (c.after) l << QLatin1String(kAfter);
    if (c.once.isValid()) l << QLatin1String(kOnce) + c.once.toString(Qt::ISODate);
    QString command = c.command;
    command.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    while (command.endsWith(QLatin1Char('\n'))) command.chop(1);
    if (command.contains(QLatin1Char('\n'))) l << QStringLiteral("set -e");
    return (l << command).join(QLatin1Char('\n'));
}

Content contentOf(const QString& file)
{
    Content c;
    QStringList l = file.split(QLatin1Char('\n'));
    while (!l.isEmpty() && l.first().startsWith(QLatin1String("# Packrat: "))) {
        const QString one = l.takeFirst();
        if (one == QLatin1String(kAfter)) c.after = true;
        else if (one.startsWith(QLatin1String(kOnce))) c.once = QDate::fromString(one.mid(qsizetype(sizeof(kOnce)) - 1), Qt::ISODate);
    }
    if (l.size() > 2 && l.first() == QLatin1String("set -e")) l.removeFirst();
    c.command = l.join(QLatin1Char('\n'));
    while (c.command.endsWith(QLatin1Char('\n'))) c.command.chop(1);
    return c;
}

QString oneLine(const QString& command)
{
    QStringList l;
    for (const QString& one : command.split(QLatin1Char('\n')))
        if (!one.trimmed().isEmpty()) l << one.trimmed();
    return l.join(QStringLiteral("; "));
}

QString commandProblem(const QString& command)
{
    if (command.trimmed().isEmpty()) return QStringLiteral("There is no command yet.");
    for (const QChar ch : command)
        if ((ch.unicode() < 0x20 && ch != QLatin1Char('\n') && ch != QLatin1Char('\t') && ch != QLatin1Char('\r')) || ch.unicode() == 0x7f) return QStringLiteral("There is a letter in it that can't be seen. Type the command anew.");
    if (command.size() > 20000) return QStringLiteral("That is too long for one job. Save it as a script on the server, and run that here.");
    return {};
}

QString forCheck(const QString& command)
{
    QString s = command;
    s.replace(QLatin1String("\\\n"), QLatin1String(" "));
    QStringList l;
    for (const QString& one : s.split(QLatin1Char('\n')))
        if (const QString t = one.trimmed(); !t.isEmpty() && !t.startsWith(QLatin1Char('#'))) l << t;
    return l.join(QStringLiteral(" ; "));
}

// ---------------------------------------------------------------------------------------------------------------
// Times

QString ordinal(int day)
{
    const int last = day % 10;
    const char* end = day / 10 == 1 ? "th" : last == 1 ? "st" : last == 2 ? "nd" : last == 3 ? "rd" : "th";
    return QString::number(day) + QLatin1String(end);
}

QString shortWords(const Job& j)
{
    if (!j.says.isEmpty()) return j.says;
    if (j.atStart) return QStringLiteral("At Server Start");
    const When& w = j.time;
    if (!j.problem.isEmpty() || w.fields.isEmpty() || !w.isValid()) return j.when.isEmpty() ? QStringLiteral("Can't be read") : j.when;
    if (j.once.isValid()) return QStringLiteral("Once, %1").arg(monthAndDay(j.once, true, false));
    const QList<int> minutes = numbers(w.minutes), hours = numbers(w.hours), days = numbers(w.days), months = numbers(w.months), weekdays = numbers(w.weekdays);
    const bool allDays = days.size() == 31, allWeek = weekdays.size() == 7, allYear = months.size() == 12;
    QString time;
    bool often = false;
    if (hours.size() == 24) {
        often = true;
        if (minutes.size() == 60) time = QStringLiteral("Every Minute");
        else if (minutes.size() == 1) time = minutes.at(0) ? QStringLiteral("Every Hour, %1 Past").arg(minutes.at(0)) : QStringLiteral("Every Hour");
        else if (const int n = evenly(minutes, 60)) time = QStringLiteral("Every %1 Minutes").arg(n);
    } else if (const int n = evenly(hours, 24); n && minutes.size() == 1) {
        often = true;
        time = minutes.at(0) ? QStringLiteral("Every %1 Hours, %2 Past").arg(n).arg(minutes.at(0)) : QStringLiteral("Every %1 Hours").arg(n);
    } else if (minutes.size() * hours.size() <= 2) {
        QStringList l;
        for (const int h : hours)
            for (const int m : minutes) l << clock(h, m);
        time = l.join(QStringLiteral(" and "));
    }
    if (time.isEmpty()) return title(words(w));
    QString day;
    if (allDays && allWeek && allYear) day = often ? QString() : QStringLiteral("Every Day");
    else if (allDays && allYear && weekdays.size() == 1) day = english().dayName(weekdays.at(0) ? weekdays.at(0) : 7) + QLatin1Char('s');
    else if (allDays && allYear && weekdays == QList<int>{1, 2, 3, 4, 5}) day = QStringLiteral("Monday to Friday");
    else if (allDays && allYear && weekdays == QList<int>{0, 6}) day = QStringLiteral("Weekends");
    else if (allWeek && allYear && days.size() == 1) day = QStringLiteral("%1 of the Month").arg(ordinal(days.at(0)));
    else if (allWeek && days.size() == 1 && months.size() == 1) day = QStringLiteral("Every ") + monthAndDay(QDate(2028, months.at(0), days.at(0)), false, false);
    else return title(words(w));
    return day.isEmpty() ? time : day + QStringLiteral(", ") + time;
}

QString titleWords(const Job& j)
{
    if (j.once.isValid()) return QStringLiteral("Once, on %1").arg(monthAndDay(j.once, false, true)) + (j.time.isValid() && !j.time.fields.isEmpty() ? QStringLiteral(" at ") + clock(numbers(j.time.hours).value(0), numbers(j.time.minutes).value(0)) : QString());
    if (!j.says.isEmpty() || j.atStart || !j.problem.isEmpty() || j.time.fields.isEmpty()) return shortWords(j);
    return title(words(j.time));
}

QTimeZone zoneFor(const Job& j, const QTimeZone& server)
{
    if (j.zone.isEmpty()) return server;
    const QTimeZone own(j.zone);
    return own.isValid() ? own : server;
}

QDateTime nextOf(const Job& j, const QDateTime& now, const QTimeZone& server)
{
    if (j.next > 0) return QDateTime::fromSecsSinceEpoch(j.next, server);
    if (!j.on || j.atStart || !j.problem.isEmpty() || j.time.fields.isEmpty() || !j.time.isValid() || j.done) return {};
    const QTimeZone zone = zoneFor(j, server);
    const qint64 from = now.toSecsSinceEpoch();
    const QList<qint64> soon = between(j.time, from + 1, from + 26 * 3600, zone, 1);   // (quicker than next() for a line that runs every minute)
    QDateTime t = soon.isEmpty() ? next(j.time, now, zone) : QDateTime::fromSecsSinceEpoch(soon.first(), zone);
    if (j.once.isValid() && t.isValid() && t.date() != j.once) return {};
    return t.isValid() ? t.toTimeZone(server) : t;
}

QList<QDateTime> nextRuns(const Job& j, const QDateTime& now, const QTimeZone& server, int n)
{
    QList<QDateTime> l;
    QDateTime t = now;
    while (l.size() < n) {
        t = nextOf(j, t, server);
        if (!t.isValid()) break;
        l << t;
        if (j.once.isValid() || j.next > 0) break;
    }
    return l;
}

QString shortMoment(const QDateTime& t, const QDateTime& now)
{
    const QDate d = t.date(), today = now.toTimeZone(t.timeZone()).date();
    const qint64 away = today.daysTo(d);
    const QString day = away == 0 ? QStringLiteral("Today") : away == 1 ? QStringLiteral("Tomorrow") : away == -1 ? QStringLiteral("Yesterday")
                        : away > 1 && away < 7 ? english().dayName(d.dayOfWeek())
                                               : monthAndDay(d, true, d.year() != today.year() && qAbs(away) > 180);
    return day + QStringLiteral(", ") + clock(t.time().hour(), t.time().minute());
}

QString longMoment(const QDateTime& t, const QDateTime& now)
{
    const QDate d = t.date(), today = now.toTimeZone(t.timeZone()).date();
    const qint64 away = today.daysTo(d);
    const QString day = away == 0 ? QStringLiteral("Today") : away == 1 ? QStringLiteral("Tomorrow") : away == -1 ? QStringLiteral("Yesterday")
                        : away > 1 && away < 7 ? english().dayName(d.dayOfWeek())
                                               : monthAndDay(d, false, d.year() != today.year());
    return day + QStringLiteral(" at ") + clock(t.time().hour(), t.time().minute());
}

const Run* lastRun(const QList<Run>& runs)
{
    for (const Run& r : runs)
        if (!r.now && !r.left) return &r;
    return nullptr;
}

bool failed(const QList<Run>& runs)
{
    const Run* r = lastRun(runs);
    return r && resultOf(*r).tone == QLatin1String("warn");
}

qint64 usually(const QList<Run>& runs)
{
    QList<qint64> good, all;
    for (const Run& r : runs) {
        if (r.now || r.left || r.cut || r.stopped || r.end < r.start) continue;
        all << r.end - r.start;
        if (r.code == 0) good << r.end - r.start;
    }
    if (good.isEmpty()) good = all;                                  // (one that fails is often over sooner)
    if (good.isEmpty()) return -1;
    std::sort(good.begin(), good.end());
    return good.at(good.size() / 2);
}

// ---------------------------------------------------------------------------------------------------------------
// On the server

QString filesCommand(const QStringList& ids)
{
    return script(QStringLiteral("LC_ALL=C; export LC_ALL\n"
                                 "d=$HOME/.local/share/packrat\n"
                                 "for i in %1; do\n"
                                 "    [ -r \"$d/results/$i/.once\" ] && printf 'ONCE\\t%s\\t%s\\n' \"$i\" \"$(sed q \"$d/results/$i/.once\")\"\n"
                                 "    [ -r \"$d/commands/$i\" ] || continue\n"
                                 "    n=$(wc -c < \"$d/commands/$i\") || continue\n"
                                 "    printf 'FILE\\t%s\\t%s\\n' \"$i\" $((n)); cat \"$d/commands/$i\"; printf '\\n'\n"
                                 "done\n"
                                 "exit 0\n").arg(ids.join(QLatin1Char(' '))));
}

Files parseFiles(const QByteArray& out)
{
    Files f;
    for (qsizetype i = 0; i < out.size();) {
        const qsizetype end = out.indexOf('\n', i);
        if (end < 0) break;
        const QList<QByteArray> w = out.mid(i, end - i).split('\t');
        i = end + 1;
        if (w.size() != 3) continue;
        if (w.at(0) == "ONCE") {
            if (const QDate d = QDate::fromString(QString::fromLatin1(w.at(2)).trimmed(), Qt::ISODate); d.isValid()) f.ran.insert(QString::fromLatin1(w.at(1)), d);
        } else if (w.at(0) == "FILE") {
            QByteArray text = out.mid(i, qMax<qsizetype>(0, w.at(2).toLongLong()));
            i += text.size() + 1;
            if (text.endsWith('\n')) text.chop(1);
            f.text.insert(QString::fromLatin1(w.at(1)), QString::fromUtf8(text));
        }
    }
    return f;
}

QString systemCommand()
{
    return script(QStringLiteral(
        "LC_ALL=C; TZ=UTC; export LC_ALL TZ\n"
        "for f in /etc/crontab /etc/cron.d/*; do\n"
        "    [ -f \"$f\" ] && [ -r \"$f\" ] || continue\n"
        "    case $f in *~|*.dpkg-*|*.rpmsave|*.rpmnew|*.rpmorig|*.swp|*.disabled|*.bak) continue;; esac\n"
        "    n=$(wc -c < \"$f\") || continue\n"
        "    printf 'FILE\\t%s\\t%s\\n' \"$f\" $((n)); cat \"$f\"; printf '\\n'\n"
        "done\n"
        "for p in hourly daily weekly monthly; do\n"
        "    for f in /etc/cron.$p/*; do\n"
        "        case $f in *~|*.dpkg-*|*.rpmsave|*.rpmnew|*.rpmorig|*.swp|*.disabled|*.bak) continue;; esac\n"
        "        [ -f \"$f\" ] && [ -x \"$f\" ] && printf 'PART\\t%s\\t%s\\n' \"$p\" \"${f##*/}\"\n"
        "    done\n"
        "done\n"
        "printf 'TIMERS\\n'\n"
        "command -v systemctl >/dev/null 2>&1 && systemctl show '*.timer' --no-pager -p Id -p Description -p ActiveState -p Unit -p TimersCalendar -p TimersMonotonic -p NextElapseUSecRealtime -p LastTriggerUSec 2>/dev/null\n"
        "exit 0\n"));
}

QString calendarFields(const QString& calendar)
{
    static const QRegularExpression all(QStringLiteral("^(?:([A-Za-z.,]+) )?(\\*|\\d{4})-([0-9*/,.]+)-([0-9*/,.]+) ([0-9*/,.]+):([0-9*/,.]+):(\\d\\d)(?: UTC)?$"));
    const auto m = all.match(calendar.trimmed());
    if (!m.hasMatch() || m.captured(2) != QLatin1String("*")) return {};
    // "00/6": from 0 on, every sixth. "01..05": a range.
    const auto field = [](const QString& s, int most) -> QString {
        if (s == QLatin1String("*")) return s;
        QStringList l;
        for (const QString& one : s.split(QLatin1Char(','))) {
            const QString from = one.section(QLatin1Char('/'), 0, 0), step = one.section(QLatin1Char('/'), 1);
            bool ok = false;
            if (from.contains(QLatin1String(".."))) {
                l << QStringLiteral("%1-%2").arg(from.section(QLatin1String(".."), 0, 0).toInt()).arg(from.section(QLatin1String(".."), 1).toInt());
                continue;
            }
            const int a = from == QLatin1String("*") ? 0 : from.toInt(&ok);
            if (step.isEmpty()) l << QString::number(a);
            else if (const int n = step.toInt(); n > 0) l << (a == 0 ? QStringLiteral("*/%1").arg(n) : QStringLiteral("%1-%2/%3").arg(a).arg(most).arg(n));
        }
        return l.join(QLatin1Char(','));
    };
    QString days = m.captured(1);
    days.replace(QLatin1String(".."), QLatin1String("-"));
    if (days.isEmpty()) days = QStringLiteral("*");
    const QString f = QStringLiteral("%1 %2 %3 %4 %5").arg(field(m.captured(6), 59), field(m.captured(5), 23), field(m.captured(4), 31), field(m.captured(3), 12), days);
    return parse(f).isValid() ? parse(f).fields : QString();
}

QList<Job> parseSystem(const QByteArray& out)
{
    QList<Job> all;
    QHash<QString, QString> parts;                                   // when the scripts of a folder run: "daily", "25 6 * * *"
    QList<std::pair<QString, QString>> scripts;
    qsizetype i = 0;
    const auto next = [&]() {
        const qsizetype end = out.indexOf('\n', i);
        const QByteArray line = out.mid(i, end < 0 ? -1 : end - i);
        i = end < 0 ? out.size() : end + 1;
        return line;
    };
    bool timers = false;
    while (i < out.size() && !timers) {
        const QList<QByteArray> w = next().split('\t');
        if (w.at(0) == "TIMERS") timers = true;
        else if (w.at(0) == "PART" && w.size() == 3) scripts << std::pair(QString::fromLatin1(w.at(1)), QString::fromUtf8(w.at(2)));
        else if (w.at(0) == "FILE" && w.size() == 3) {
            const QByteArray text = out.mid(i, qMax<qsizetype>(0, w.at(2).toLongLong()));
            i += text.size() + 1;
            const QString file = QString::fromUtf8(w.at(1));
            QByteArray above, zone;
            int n = 0;
            for (const QByteArray& one : linesOf(text)) {
                const QByteArray line = bare(one), over = std::exchange(above, QByteArray());
                if (line.trimmed().isEmpty()) continue;
                if (line.trimmed().startsWith('#')) {
                    above = line;
                    continue;
                }
                QByteArray name, value;
                if (isSetting(line, &name, &value)) {
                    if (name == "CRON_TZ") zone = value;
                    continue;
                }
                Job j;
                j.from = From::System;
                j.where = file;
                j.zone = zone;
                j.raw = one;
                j.key = QStringLiteral("system/%1/%2").arg(file).arg(n++);
                const Parts p = partsOf(line);
                const QString rest = QString::fromUtf8(p.command).trimmed();   // the user, then the command
                j.user = rest.section(QRegularExpression(QStringLiteral("\\s+")), 0, 0);
                j.command = rest.mid(j.user.size()).trimmed();
                if (!p.ok || j.command.isEmpty() || !takeTime(&j, p.when)) {
                    j.problem = QStringLiteral("This line can't be read.");
                    j.command = QString::fromUtf8(line).trimmed();
                } else {
                    static const QRegularExpression folder(QStringLiteral("/etc/cron\\.(hourly|daily|weekly|monthly)\\b"));
                    if (const auto m = folder.match(j.command); m.hasMatch() && j.command.contains(QLatin1String("run-parts"))) {
                        parts.insert(m.captured(1), j.when);         // (its scripts are listed by themselves)
                        continue;
                    }
                }
                j.name = nameOfComment(over);
                // A file of its own in cron.d is named after what it does: "e2scrub_all".
                if (j.name.isEmpty() && j.problem.isEmpty() && file.startsWith(QLatin1String("/etc/cron.d/"))) j.name = n == 1 ? file.section(QLatin1Char('/'), -1) : QStringLiteral("%1 (%2)").arg(file.section(QLatin1Char('/'), -1)).arg(n);
                if (j.name.isEmpty()) j.name = j.problem.isEmpty() ? nameOfCommand(j.command) : j.command.left(90);
                all << j;
            }
        }
    }
    static const QHash<QString, QString> usual{{QStringLiteral("hourly"), QStringLiteral("Every Hour")}, {QStringLiteral("daily"), QStringLiteral("Every Day")}, {QStringLiteral("weekly"), QStringLiteral("Every Week")}, {QStringLiteral("monthly"), QStringLiteral("Every Month")}};
    for (const auto& [folder, name] : std::as_const(scripts)) {
        Job j;
        j.from = From::System;
        j.where = QStringLiteral("/etc/cron.%1/%2").arg(folder, name);
        j.key = QStringLiteral("system/") + j.where;
        j.name = name;
        j.user = QStringLiteral("root");
        j.command = j.where;
        if (!parts.contains(folder) || !takeTime(&j, parts.value(folder).toLatin1())) j.says = usual.value(folder);   // (anacron has its own way)
        all << j;
    }
    // systemd: blocks of "Name=value", an empty line between them
    QHash<QString, QString> f;
    const auto take = [&] {
        const QString id = f.value(QStringLiteral("Id"));
        if (id.isEmpty() || f.value(QStringLiteral("ActiveState")) == QLatin1String("inactive")) return f.clear();
        Job j;
        j.from = From::System;
        j.where = id;
        j.key = QStringLiteral("system/") + id;
        j.user = QStringLiteral("root");
        const QString unit = f.value(QStringLiteral("Unit"));
        j.command = QStringLiteral("systemctl start ") + (unit.isEmpty() ? id.chopped(6) + QStringLiteral(".service") : unit);
        j.name = f.value(QStringLiteral("Description"));
        if (j.name.isEmpty() || j.name == id) j.name = id.chopped(6);
        static const QRegularExpression calendar(QStringLiteral("OnCalendar=([^;]+?) ;")), every(QStringLiteral("On(?:UnitActive|UnitInactive)USec=([^;]+?) ;"));
        const auto c = calendar.match(f.value(QStringLiteral("TimersCalendar")));
        const QString when = c.hasMatch() ? calendarFields(c.captured(1)) : QString();
        if (!when.isEmpty()) {
            j.when = when;
            j.time = parse(when);
        } else if (c.hasMatch()) {
            j.says = c.captured(1).trimmed();
        } else if (const auto e = every.match(f.value(QStringLiteral("TimersMonotonic"))); e.hasMatch()) {
            const QString t = e.captured(1).trimmed();
            j.says = t == QLatin1String("1d") ? QStringLiteral("Every Day") : t == QLatin1String("1w") ? QStringLiteral("Every Week") : t == QLatin1String("1h") ? QStringLiteral("Every Hour") : QStringLiteral("Every ") + t;
        } else {
            j.says = QStringLiteral("After a Server Start");
        }
        const auto moment = [&f](const char* name) -> qint64 {       // "Thu 2026-12-31 18:00:00 UTC"
            const QStringList w = f.value(QLatin1String(name)).split(QLatin1Char(' '));
            if (w.size() < 3) return 0;
            const QDateTime t(QDate::fromString(w.at(1), Qt::ISODate), QTime::fromString(w.at(2).left(8), QStringLiteral("HH:mm:ss")), QTimeZone::UTC);
            return t.isValid() ? t.toSecsSinceEpoch() : 0;
        };
        j.next = moment("NextElapseUSecRealtime");
        j.last = moment("LastTriggerUSec");
        all << j;
        f.clear();
    };
    while (i < out.size()) {
        const QString line = QString::fromUtf8(next());
        if (line.trimmed().isEmpty()) take();
        else if (const qsizetype e = line.indexOf(QLatin1Char('=')); e > 0) f.insert(line.left(e), line.mid(e + 1).trimmed());
    }
    take();
    return all;
}

namespace {

// In a session of its own, where there is the tool for it: it goes on when the connection ends, and can be stopped as a whole.
const char kDetached[] = "s=; command -v setsid >/dev/null 2>&1 && s=setsid\n";

QString asBytes(const QByteArray& b) { return QStringLiteral("$(%1; echo .)").arg(printBytes(b)); }

}  // namespace

QString startCommand(const QString& id)
{
    return script(QString::fromLatin1(kDetached) +
                  QStringLiteral("d=$HOME/.local/share/packrat\n"
                                 "[ -r \"$d/commands/%1\" ] || { echo 'Its file is not on the server any more.' >&2; exit 66; }\n"
                                 "[ -r \"$d/run\" ] || { echo 'Packrat'\\''s script is not on the server any more.' >&2; exit 66; }\n"
                                 "$s nohup /bin/sh \"$d/run\" %1 now >/dev/null 2>&1 </dev/null &\n"
                                 "exit 0\n").arg(id));
}

QString startLineCommand(const QByteArray& table, const Job& j)
{
    // As cron reads it: the first % that has no \ before it ends the command, what follows is typed into it.
    QByteArray body = bare(j.raw);
    if (body.startsWith(kOff)) body = body.mid(qsizetype(sizeof(kOff)) - 1);
    const QByteArray line = partsOf(body).command;
    QByteArray command, typed;
    bool after = false;
    for (qsizetype i = 0; i < line.size(); ++i) {
        QByteArray& to = after ? typed : command;
        if (line.at(i) == '\\' && i + 1 < line.size() && line.at(i + 1) == '%') {
            to += '%';
            ++i;
        } else if (line.at(i) == '%') {
            if (after) typed += '\n';
            after = true;
        } else {
            to += line.at(i);
        }
    }
    if (after) typed += '\n';
    QString shell = QStringLiteral("/bin/sh"), path = QStringLiteral("/usr/bin:/bin"), home, more;
    const QList<QByteArray> lines = linesOf(table);
    for (int i = 0; i < qMin<qsizetype>(j.line, lines.size()); ++i) {
        QByteArray name, value;
        if (lines.at(i).trimmed().startsWith('#') || !isSetting(bare(lines.at(i)), &name, &value)) continue;
        const QString n = QString::fromUtf8(name), v = QString::fromUtf8(value);
        if (n == QLatin1String("SHELL")) shell = v;
        else if (n == QLatin1String("PATH")) path = v;
        else if (n == QLatin1String("HOME")) home = v;
        else if (n != QLatin1String("LOGNAME") && n != QLatin1String("USER")) more += QLatin1Char(' ') + shellQuote(n + QLatin1Char('=') + v);
    }
    const QString inner = QStringLiteral(
        ": @NAME@ @ID@ ;\n"                               // (seen in its command line: whose run it is)
        "b=$(date +%s); echo \"$b $$\" > \"$o/.now\"\n"
        "k=; trap 'k=1' TERM; rm -f \"$o/.code\" \"$o/.stop\"\n"
        "{ { printf %s \"$t\" | env -i HOME=\"$h\" LOGNAME=\"$u\" USER=\"$u\" SHELL=\"$sh\" PATH=\"$p\"@MORE@ \"$sh\" -c \"$c\" 2>&1; echo $? > \"$o/.code\"; } | (trap '' TERM; exec tail -c 16000 > \"$o/.text\"); }\n"
        "r=$(cat \"$o/.code\" 2>/dev/null || echo 255)\n"
        "if [ -n \"$k\" ] && [ \"$r\" != 0 ]; then r=cut; [ -e \"$o/.stop\" ] && r=stop; fi\n"
        "{ echo \"$(date +%s) $r\"; cat \"$o/.text\"; } > \"$o/.new\" && mv -f \"$o/.new\" \"$o/$b\"\n"
        "rm -f \"$o/.now\" \"$o/.code\" \"$o/.text\" \"$o/.stop\"\n"
        "ls \"$o\" | sort -rn | sed 1,10d | while read -r f; do rm -f \"$o/$f\"; done\n").replace(QLatin1String("@NAME@"), QLatin1String(kRunsLine)).replace(QLatin1String("@ID@"), j.id).replace(QLatin1String("@MORE@"), more);
    QString s = QStringLiteral("umask 077\no=$HOME/.local/share/packrat/results/@ID@\nmkdir -p \"$o\" || exit 73\n").replace(QLatin1String("@ID@"), j.id);
    s += QString::fromLatin1(kDetached);
    s += QStringLiteral("c=") + asBytes(command) + QStringLiteral("; c=${c%.}\nt=") + asBytes(typed) + QStringLiteral("; t=${t%.}\n");
    s += QStringLiteral("u=$(id -un); sh=") + shellQuote(shell) + QStringLiteral("; p=") + shellQuote(path) + QStringLiteral("; h=") + (home.isEmpty() ? QStringLiteral("$HOME") : shellQuote(home)) + QLatin1Char('\n');
    s += QStringLiteral("export o c t u sh p h\ncd \"$h\" || exit 73\n$s nohup sh -c ") + shellQuote(inner) + QStringLiteral(" >/dev/null 2>&1 </dev/null &\nexit 0\n");
    return script(s);
}

QString placeCommand(const QString& id, const QString& file)
{
    return script(QStringLiteral("umask 077\nd=$HOME/.local/share/packrat\nmkdir -p \"$d/commands\" \"$d/results\" || exit 73\n") + printBytes(runner()) +
                  QStringLiteral(" > \"$d/run.new\" && chmod 700 \"$d/run.new\" && mv -f \"$d/run.new\" \"$d/run\" || exit 73\n") + printBytes(file.toUtf8() + '\n') +
                  QStringLiteral(" > \"$d/commands/%1\" || exit 73\nexit 0\n").arg(id));
}

QString dropCommand(const QString& id)
{
    return script(QStringLiteral("d=$HOME/.local/share/packrat\nrm -f \"$d/commands/%1\"\no=$d/results/%1\n"
                                 "[ ! -d \"$o\" ] || { rm -f \"$o\"/[0-9]* \"$o/.lock\" \"$o/.wait\" \"$o/.once\" \"$o/.now\" \"$o/.code\" \"$o/.text\" \"$o/.stop\" \"$o/.new\"; rmdir \"$o\" 2>/dev/null; }\nexit 0\n").arg(id));
}

QString stopCommand(const QString& id)
{
    // Started by cron, the script need not lead its process group: cron's own shell may stand before it. The group is only
    // taken when that run leads it; otherwise the script and everything it started are ended one by one, itself first.
    // ("kill -TERM -- -5" is an error in dash, the shell of Debian and Ubuntu; "kill -s TERM -- -5" is right everywhere.)
    return script(oursFunction() +
                  QStringLiteral("group() {\n"
                                 "    if [ -r /proc/$$/stat ]; then { sed 's/.*) //' \"/proc/$1/stat\" | cut -d ' ' -f 3; } 2>/dev/null\n"
                                 "    else ps -o pgid= -p \"$1\" 2>/dev/null | tr -d ' '; fi\n"
                                 "}\n"
                                 "i=%1\n"
                                 "{ read -r b p < \"$HOME/.local/share/packrat/results/$i/.now\"; } 2>/dev/null || exit 0\n"
                                 "ours \"$p\" \"$i\" || exit 0\n"
                                 ": > \"$HOME/.local/share/packrat/results/$i/.stop\"\n"   // (so the run says that it was stopped, and not cut off)
                                 "g=$(group \"$p\")\n"
                                 "if [ \"$g\" != \"$(group $$)\" ] && ours \"$g\" \"$i\"; then kill -s TERM -- \"-$g\" 2>/dev/null && exit 0; fi\n"
                                 "if [ -r /proc/$$/stat ]; then t=$(cat /proc/[0-9]*/stat 2>/dev/null | sed -n 's/^\\([0-9]*\\) (.*) [A-Za-z] \\([0-9]*\\) .*/\\1 \\2/p')\n"
                                 "else t=$(ps -A -o pid= -o ppid= 2>/dev/null); fi\n"
                                 "l=$p; n=$p\n"
                                 "while [ -n \"$n\" ]; do\n"
                                 "    n=$(echo $(printf '%s\\n' \"$t\" | while read -r a b; do case \" $n \" in *\" $b \"*) echo \"$a\";; esac; done))\n"
                                 "    l=\"$l $n\"\n"
                                 "done\n"
                                 "for a in $l; do kill -s TERM \"$a\" 2>/dev/null; done\n"
                                 "exit 0\n").arg(id));
}

// ---------------------------------------------------------------------------------------------------------------
// Examples

QList<Example> examples(const QString& mediaFolder)
{
    const QString media = mediaFolder.trimmed().isEmpty() ? QStringLiteral("/media/films") : mediaFolder.trimmed();
    const QString at = commands::quoted(media).isEmpty() ? shellQuote(media) : commands::quoted(media);
    const QString around = mediafolders::guessHolds(media).isEmpty() ? media : parentRemote(media);      // (photos aren't in the folder of the films)
    const QString photos = commands::quoted((around.endsWith(QLatin1Char('/')) ? around : around + QLatin1Char('/')) + QStringLiteral("Photos/"));
    return {
        {.name = QStringLiteral("Check Films for Damage"),
         .command = QStringLiteral("cd %1\nsha256sum --quiet -c films.sha256").arg(at),
         .note = QStringLiteral("It compares every film with a list of fingerprints. That list has to be made once, with this line in the Console:"),
         .first = QStringLiteral("cd %1 && find . -type f \\( -name \"*.mkv\" -o -name \"*.mp4\" \\) -exec sha256sum {} + > films.sha256").arg(at),
         .when = QStringLiteral("0 3 * * *")},
        {.name = QStringLiteral("Copy a Folder to Another Drive"),
         .command = QStringLiteral("mountpoint /mnt/backup\nrsync -a --stats %1 /mnt/backup/Photos/").arg(photos),
         .note = QStringLiteral("Change both folders, and /mnt/backup, to yours. Files that are gone from the first folder stay in the copy, and without the other drive nothing is copied."),
         .first = {},
         .when = QStringLiteral("0 1 * * *")},
        {.name = QStringLiteral("Write Down Free Space"),
         .command = QStringLiteral("{ date; df -h; } >> \"$HOME/free-space.txt\""),
         .note = QStringLiteral("It adds to the file free-space.txt in your home folder on the server."),
         .first = {},
         .when = QStringLiteral("0 8 * * 1")},
        {.name = QStringLiteral("Check Drive Health"),
         .command = QStringLiteral("sudo smartctl -H /dev/sda"),
         .note = QStringLiteral("It asks the drive how it is, and fails when the drive says that it is failing. Change /dev/sda to the drive you mean."),
         .first = {},
         .when = QStringLiteral("0 2 * * 6")},
        {.name = QStringLiteral("Restart a Container"),
         .command = QStringLiteral("docker restart jellyfin"),
         .note = QStringLiteral("Change jellyfin to the container you mean. Whoever watches something then is interrupted."),
         .first = {},
         .when = QStringLiteral("0 5 * * 1")},
    };
}

}  // namespace core::cron
