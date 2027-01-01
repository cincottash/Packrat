#include "WatchStats.h"

#include "Format.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace core::watch {

using jelly::Item;
using jelly::kTicks;

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }
QString str(const QJsonObject& o, const char* key) { return o.value(QLatin1String(key)).toString(); }

// "2026-12-31T11:57:48.4955705Z": with the milliseconds, a start and its stop can be less than a second apart.
QDateTime exactDate(const QString& text)
{
    QDateTime t = jelly::parseDate(text);
    if (t.isValid() && text.size() > 20 && text.at(19) == QLatin1Char('.')) {
        QString part;
        for (int i = 20; i < text.size() && part.size() < 3 && text.at(i).isDigit(); ++i) part += text.at(i);
        while (part.size() < 3) part += QLatin1Char('0');
        t = t.addMSecs(part.toInt());
    }
    return t;
}

QString keyOf(const QString& user, const QString& item) { return user + QLatin1Char('/') + item; }

const QLocale& english()
{
    static const QLocale l(QLocale::English, QLocale::UnitedStates);
    return l;
}
bool dayFirst()                               // "3 Dec": where the system writes a date so
{
    const QString format = QLocale::system().dateFormat(QLocale::ShortFormat);
    return format.indexOf(QLatin1Char('d')) < format.indexOf(QLatin1Char('M')) && !format.startsWith(QLatin1Char('y'));
}
QString oneDecimal(double v)                  // "30.5", "11", "1,204"
{
    const bool whole = v >= 99.95 || std::abs(v - std::round(v)) < 0.05;
    return QLocale::system().toString(whole ? std::round(v) : v, 'f', whole ? 0 : 1);
}
bool byName(const QString& a, const QString& b) { return QString::localeAwareCompare(a.toCaseFolded(), b.toCaseFolded()) < 0; }

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// The activity log

LogPage parseLog(const QByteArray& body)
{
    LogPage p;
    const QJsonDocument d = QJsonDocument::fromJson(body);
    p.ok = d.isObject() && d.object().value(QLatin1String("Items")).isArray();
    p.total = d.object().value(QLatin1String("TotalRecordCount")).toInt();
    for (const QJsonValue& v : d.object().value(QLatin1String("Items")).toArray()) {
        const QJsonObject o = v.toObject();
        ++p.read;
        Entry e;
        e.at = exactDate(str(o, "Date"));
        if (!e.at.isValid()) continue;
        if (!p.oldest.isValid() || e.at < p.oldest) p.oldest = e.at;
        const QString type = str(o, "Type");
        e.stop = type == QLatin1String("VideoPlaybackStopped");
        if (!e.stop && type != QLatin1String("VideoPlayback")) continue;
        e.id = qint64(o.value(QLatin1String("Id")).toDouble());
        e.user = jelly::plainId(str(o, "UserId"));
        e.item = jelly::plainId(str(o, "ItemId"));
        e.text = str(o, "Name");
        p.entries << e;
    }
    return p;
}

qint64 longest(qint64 ticks)
{
    const qint64 length = ticks / kTicks;
    return length <= 0 ? 4 * 3600 : length + qMax<qint64>(15 * 60, length / 4);
}

Words wordsIn(const QString& text)
{
    static const QRegularExpression line(q("^(.+?) (?:is playing|has finished playing) (.+) on (.*)$"), QRegularExpression::DotMatchesEverythingOption);
    const auto m = line.match(text);
    return m.hasMatch() ? Words{m.captured(1), m.captured(2), m.captured(3)} : Words();
}

QString deviceIn(const QString& text, const QString& title, const QStringList& devices)
{
    // The device's name is only a word of the text, and that is in the server's language.
    const qsizetype at = title.isEmpty() ? -1 : text.lastIndexOf(title);
    const QString rest = at < 0 ? text : text.mid(at + title.size());
    if (at >= 0 && rest.startsWith(QLatin1String(" on "))) return rest.mid(4);
    if (const Words w = wordsIn(text); !w.device.isEmpty()) return w.device;
    QString found;
    for (const QString& d : devices)
        if (d.size() > found.size() && rest.contains(d)) found = d;
    return found;
}

QList<Viewing> viewings(QList<Entry> log, const Facts& facts)
{
    std::sort(log.begin(), log.end(), [](const Entry& a, const Entry& b) { return a.at != b.at ? a.at < b.at : a.id < b.id; });
    QList<Viewing> all;
    QHash<QString, QList<qsizetype>> open;    // of a user and a film: those that were started
    QSet<qint64> known;
    // Two devices are told apart when both are known.
    const auto fits = [](const QString& a, const QString& b) { return a.isEmpty() || b.isEmpty() || a == b; };
    for (const Entry& e : std::as_const(log)) {
        // (while the log is read in pages it can grow: its lines move on, and one comes twice)
        if (e.id && known.contains(e.id)) continue;
        known.insert(e.id);
        if (e.user.isEmpty() || e.item.isEmpty()) continue;
        const QString key = keyOf(e.user, e.item), device = deviceIn(e.text, facts.title ? facts.title(e.item) : QString(), facts.devices);
        const qint64 most = longest(facts.ticks ? facts.ticks(e.item) : 0) * 1000;
        QList<qsizetype>& mine = open[key];
        qsizetype best = -1;
        for (qsizetype i = 0; i < mine.size(); ++i) {
            const Viewing& v = all.at(mine.at(i));
            if (fits(v.device, device) && (best < 0 || v.device == device || all.at(mine.at(best)).device != device)) best = i;
        }
        if (e.stop) {
            if (best < 0) continue;           // its start isn't in the log (any more)
            Viewing& v = all[mine.at(best)];
            v.to = qMin(e.at, v.from.addMSecs(most));
            mine.removeAt(best);
            continue;
        }
        if (best >= 0) {
            // Started twice: the same viewing goes on (after a connection was lost), unless it would be too long ago.
            if (all.at(mine.at(best)).from.msecsTo(e.at) <= most) continue;
            mine.removeAt(best);
        }
        Viewing v;
        v.user = e.user;
        v.item = e.item;
        v.device = device;
        v.from = e.at;
        const Words w = wordsIn(e.text);
        v.who = w.who;
        v.what = w.what;
        mine << all.size();
        all << v;
    }
    QHash<QString, int> playing;
    for (const Playing& p : facts.now) ++playing[keyOf(p.user, p.item)];
    for (auto it = open.begin(); it != open.end(); ++it) {
        for (qsizetype i = it->size() - 1; i >= 0; --i) {
            Viewing& v = all[it->at(i)];
            const qint64 ago = v.from.msecsTo(facts.at);
            if (int& n = playing[it.key()]; n > 0) {
                --n;
                v.running = true;
            } else {
                // (what plays was asked for a moment before the log)
                v.running = ago <= (facts.nowKnown ? 2 * 60 * 1000 : longest(facts.ticks ? facts.ticks(v.item) : 0) * 1000);
            }
        }
    }
    std::stable_sort(all.begin(), all.end(), [](const Viewing& a, const Viewing& b) { return a.from > b.from; });
    return all;
}

// ---------------------------------------------------------------------------------------------------------------
// What Jellyfin remembers

ItemPage parsePage(const QByteArray& body)
{
    ItemPage p;
    const QJsonDocument d = QJsonDocument::fromJson(body);
    p.ok = d.isObject() && d.object().value(QLatin1String("Items")).isArray();
    p.total = d.object().value(QLatin1String("TotalRecordCount")).toInt();
    for (const QJsonValue& v : d.object().value(QLatin1String("Items")).toArray()) {
        const QJsonObject o = v.toObject(), own = o.value(QLatin1String("UserData")).toObject();
        ++p.read;
        Item i = jelly::parseItem(o);
        // A film can be there in several versions: all of them take up room.
        qint64 size = 0;
        for (const QJsonValue& s : o.value(QLatin1String("MediaSources")).toArray()) size += qint64(s.toObject().value(QLatin1String("Size")).toDouble());
        i.size = size;
        const QString id = jelly::plainId(i.id);
        Seen s;
        s.times = own.value(QLatin1String("PlayCount")).toInt();
        s.done = i.played;
        s.at = i.at;
        s.last = exactDate(str(own, "LastPlayedDate"));
        if (s.any()) p.seen.insert(id, s);
        p.lastTimes = s.times;
        p.items << i;
    }
    return p;
}

QString All::person(const QString& id) const
{
    for (const Person& p : people)
        if (p.id == id) return p.name;
    return {};
}

void settle(QList<Viewing>& all, const QList<Person>& people)
{
    QHash<QString, const Person*> of;
    for (const Person& p : people) of.insert(p.id, &p);
    QSet<QString> later;                      // the newest first: after it, only older ones come
    for (Viewing& v : all) {
        v.end = NotKnown;
        v.at = 0;
        const QString key = keyOf(v.user, v.item);
        if (later.contains(key)) continue;
        later.insert(key);
        const Person* p = of.value(v.user);
        if (!p || v.running || !p->seen.contains(v.item)) continue;
        const Seen s = p->seen.value(v.item);
        // Jellyfin's mark is of this time only if this was the last time: not when it was played once more after the log ends.
        constexpr qint64 kMargin = 2 * 60;
        const QDateTime end = v.to.isValid() ? v.to : v.from;
        if (!s.last.isValid() || s.last < v.from.addSecs(-kMargin) || s.last > end.addSecs(kMargin)) continue;
        if (s.done) v.end = Finished;
        else if (s.at > 0) {
            v.end = Left;
            v.at = s.at;
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Who has which color

int Lanes::of(const QString& user) const
{
    for (qsizetype i = 0; i < lanes.size(); ++i)
        if (lanes.at(i).users.contains(user)) return int(i);
    return -1;
}

Lanes lanes(const All& all)
{
    struct One {
        QString id, name;
        qint64 much = 0;
    };
    QList<One> l;
    QHash<QString, qsizetype> at;
    for (const Person& p : all.people) {
        One one{p.id, p.name};
        for (const Seen& s : p.seen) one.much += qMax(1, s.times);
        at.insert(p.id, l.size());
        l << one;
    }
    for (const Viewing& v : all.viewings) {
        if (!at.contains(v.user)) {           // a user who was removed since
            at.insert(v.user, l.size());
            l << One{v.user, v.who.isEmpty() ? q("Removed User") : v.who};
        }
        ++l[at.value(v.user)].much;
    }
    l.removeIf([](const One& o) { return !o.much; });
    Lanes r;
    QStringList rest;
    if (l.size() > kColors) {
        std::stable_sort(l.begin(), l.end(), [&all](const One& a, const One& b) { return (a.id == all.me) != (b.id == all.me) ? a.id == all.me : a.much > b.much; });
        for (const One& o : l.mid(kColors)) rest << o.id;
        l = l.mid(0, kColors);
        r.others = true;
    }
    std::stable_sort(l.begin(), l.end(), [&all](const One& a, const One& b) { return (a.id == all.me) != (b.id == all.me) ? a.id == all.me : byName(a.name, b.name); });
    for (const One& o : std::as_const(l)) r.lanes << Lanes::Lane{o.name, {o.id}};
    if (r.others) r.lanes << Lanes::Lane{q("Others"), rest};
    return r;
}

// ---------------------------------------------------------------------------------------------------------------
// The cards

QDate firstDay(Range r, const QDate& today)
{
    switch (r) {
    case Weeks4: return today.addDays(-27);
    case Weeks12: return today.addDays(-83);
    case Months12: {
        const QDate d = today.addMonths(-11);
        return QDate(d.year(), d.month(), 1);
    }
    case Start: break;
    }
    return {};
}

qint64 Bar::all() const
{
    qint64 n = 0;
    for (const qint64 x : each) n += x;
    return n;
}

Chart chart(const QList<Viewing>& v, const Lanes& l, Range r, const QDate& today, const QTimeZone& zone, const QDate& since)
{
    Chart c;
    if (r == Start) r = Weeks4;
    const QDate first = firstDay(r, today);
    const int count = r == Weeks4 ? 28 : 12;
    for (int i = 0; i < count; ++i) {
        Bar b;
        b.from = r == Weeks4 ? first.addDays(i) : r == Weeks12 ? first.addDays(7 * i) : first.addMonths(i);
        b.to = r == Weeks4 ? b.from : r == Weeks12 ? b.from.addDays(6) : qMin(today, b.from.addMonths(1).addDays(-1));
        b.each.fill(0, l.lanes.size());
        b.kept = since.isValid() && b.to >= since;
        c.bars << b;
    }
    c.each.fill(0, l.lanes.size());
    const auto barOf = [&](const QDate& d) {
        if (d < first || d > today) return -1;
        if (r == Weeks4) return int(first.daysTo(d));
        if (r == Weeks12) return int(first.daysTo(d) / 7);
        return (d.year() - first.year()) * 12 + d.month() - first.month();
    };
    for (const Viewing& one : v) {
        const int lane = one.ms() > 0 ? l.of(one.user) : -1;
        if (lane < 0) continue;
        // Each day its part: where a day begins is asked of the time zone, so the short and the long day of the year fit too.
        QDate day = one.from.toTimeZone(zone).date();
        const QDate last = one.to.toTimeZone(zone).date();
        for (QDateTime from = one.from; day <= last; day = day.addDays(1)) {
            const QDateTime next = day.addDays(1).startOfDay(zone).toUTC(), to = day == last ? one.to : qMin(one.to, next);
            const qint64 ms = qMax<qint64>(0, from.msecsTo(to));
            from = to;
            const int bar = barOf(day);
            if (bar < 0) continue;
            c.bars[bar].each[lane] += ms;
            c.each[lane] += ms;
            c.all += ms;
        }
    }
    const int together = r == Weeks4 ? 7 : 1;
    for (int i = 0; i < count; i += together) {
        Chart::Group g;
        g.bars = together;
        for (int k = 0; k < together; ++k) g.all += c.bars.at(i + k).all();
        const Bar& b = c.bars.at(i);
        g.text = r == Weeks4 ? spanText(b.from, c.bars.at(i + 6).to) : r == Weeks12 ? dayText(b.from, b.from.addDays(1)) : english().toString(b.from, q("MMM"));
        c.groups << g;
    }
    return c;
}

Scale scale(qint64 most)
{
    for (const int m : {5, 10, 20})
        if (most > 0 && most <= m * 3 * 60000LL) return {double(m), true};
    for (double tens = 1;; tens *= 10)
        for (const int m : {1, 2, 3, 4, 5, 6, 8})
            if (const Scale s{m * tens, false}; double(most) <= s.top()) return s;
}

namespace {
void sortTops(QList<Top>& l)
{
    std::sort(l.begin(), l.end(), [](const Top& a, const Top& b) { return a.all != b.all ? a.all > b.all : a.name != b.name ? byName(a.name, b.name) : a.id < b.id; });
}
}  // namespace

Most most(const All& all, const Lanes& l, Range r, const QDate& today, const QTimeZone& zone)
{
    QHash<QString, Top> films, shows;
    const auto add = [&l](QHash<QString, Top>& into, const QString& id, const QString& name, int lane, int n) {
        Top& t = into[id];
        if (t.id.isEmpty()) {
            t.id = id;
            t.name = name;
            t.each.fill(0, l.lanes.size());
        }
        t.each[lane] += n;
        t.all += n;
    };
    const auto count = [&](const QString& user, const QString& item, int times) {
        const int lane = l.of(user);
        const auto i = all.items.constFind(item);
        if (lane < 0 || i == all.items.constEnd()) return;
        if (i->type == QLatin1String("Movie")) add(films, item, title(*i), lane, times);
        // (a show has no count of its own: its episodes are counted, each one once for each user)
        else if (i->type == QLatin1String("Episode") && !i->seriesId.isEmpty()) add(shows, jelly::plainId(i->seriesId), i->series, lane, 1);
    };
    if (r == Start) {
        for (const Person& p : all.people)
            for (auto it = p.seen.begin(); it != p.seen.end(); ++it)
                if (it->any()) count(p.id, it.key(), qMax(1, it->times));
    } else {
        const QDate first = firstDay(r, today);
        QHash<QString, int> times;
        for (const Viewing& v : all.viewings)
            if (v.from.toTimeZone(zone).date() >= first) ++times[keyOf(v.user, v.item)];
        for (auto it = times.begin(); it != times.end(); ++it) {
            const qsizetype slash = it.key().indexOf(QLatin1Char('/'));
            count(it.key().left(slash), it.key().mid(slash + 1), it.value());
        }
    }
    Most m;
    m.films = films.values();
    m.shows = shows.values();
    sortTops(m.films);
    sortTops(m.shows);
    return m;
}

QStringList neverOpened(const All& all)
{
    QSet<QString> opened;
    for (const Person& p : all.people)
        for (auto it = p.seen.begin(); it != p.seen.end(); ++it)
            if (it->any()) opened.insert(it.key());
    // (and what the log tells of somebody who was removed since)
    for (const Viewing& v : all.viewings) opened.insert(v.item);
    QStringList l;
    for (const QString& id : all.films)
        if (!opened.contains(id)) l << id;
    return l;
}

QStringList never(const All& all, int months, const QDate& today, const QTimeZone& zone)
{
    QStringList l = neverOpened(all);
    if (months > 0) {
        const QDate last = today.addMonths(-months);
        l.removeIf([&](const QString& id) {
            const auto i = all.items.constFind(id);
            const QDateTime added = i == all.items.constEnd() ? QDateTime() : i->added;
            return !added.isValid() || added.toTimeZone(zone).date() > last;
        });
    }
    std::sort(l.begin(), l.end(), [&all](const QString& a, const QString& b) {
        const qint64 x = all.sizes.value(a), y = all.sizes.value(b);
        if (x != y) return x > y;
        const auto i = all.items.constFind(a), k = all.items.constFind(b);
        return i != all.items.constEnd() && k != all.items.constEnd() && byName(i->name, k->name);
    });
    return l;
}

// ---------------------------------------------------------------------------------------------------------------
// In words

QString title(const Item& i)
{
    if (i.type != QLatin1String("Episode") || i.series.isEmpty()) return i.year > 0 && i.type == QLatin1String("Movie") ? QStringLiteral("%1 (%2)").arg(i.name).arg(i.year) : i.name;
    if (i.season < 0 || i.episode < 0) return QStringLiteral("%1: %2").arg(i.series, i.name);
    const auto two = [](int n) { return QStringLiteral("%1").arg(n, 2, 10, QLatin1Char('0')); };
    QString s = QStringLiteral("%1 S%2E%3").arg(i.series, two(i.season), two(i.episode));
    if (i.episodeEnd > i.episode) s += QStringLiteral("-E") + two(i.episodeEnd);
    return s;
}

QString logTitle(const Item& i) { return i.series.isEmpty() ? i.name : i.series + QStringLiteral(" - ") + i.name; }

QString nameOf(const All& all, const Viewing& v)
{
    if (const auto i = all.items.constFind(v.item); i != all.items.constEnd()) return title(*i);
    return v.what.isEmpty() ? q("A Film That Was Removed") : v.what;
}

QString whoOf(const All& all, const Viewing& v)
{
    const QString name = all.person(v.user);
    return !name.isEmpty() ? name : v.who.isEmpty() ? q("Removed User") : v.who;
}

QString hours(qint64 ms)
{
    const qint64 minutes = (ms + 30000) / 60000;
    if (ms > 0 && minutes < 1) return q("1 min");
    if (minutes < 60) return QStringLiteral("%1 min").arg(minutes);
    return oneDecimal(double(ms) / 3600000.0) + QStringLiteral(" h");
}

QString hoursLong(qint64 ms)
{
    const qint64 minutes = ms > 0 ? qMax<qint64>(1, (ms + 30000) / 60000) : 0;
    if (minutes < 60) return fmt::countOf(minutes, q("minute"), q("minutes"));
    const QString n = oneDecimal(double(ms) / 3600000.0);
    return n + (n == QLatin1String("1") ? QStringLiteral(" hour") : QStringLiteral(" hours"));
}

QString dayText(const QDate& d, const QDate& today, bool full)
{
    if (!d.isValid()) return {};
    const QString month = full ? q("MMMM") : q("MMM");
    const qint64 ago = d.daysTo(today);
    const bool year = ago < 0 || ago >= 300;
    if (dayFirst()) return english().toString(d, QStringLiteral("d ") + month + (year ? QStringLiteral(" yyyy") : QString()));
    return english().toString(d, month + QStringLiteral(" d") + (year ? QStringLiteral(", yyyy") : QString()));
}

QString whenText(const QDateTime& t, const QDateTime& now, const QTimeZone& zone)
{
    if (!t.isValid()) return {};
    const QDateTime local = t.toTimeZone(zone);
    const QDate today = now.toTimeZone(zone).date();
    const QString day = local.date() == today ? q("Today") : dayText(local.date(), today);
    return day + QStringLiteral(", ") + QLocale::system().toString(local.time(), QLocale::ShortFormat);
}

QString spanText(const QDate& from, const QDate& to)
{
    const QLocale& en = english();
    const bool same = from.month() == to.month() && from.year() == to.year();
    if (dayFirst()) return QStringLiteral("%1 to %2").arg(en.toString(from, same ? q("d") : q("d MMM")), en.toString(to, q("d MMM")));
    return QStringLiteral("%1 to %2").arg(en.toString(from, q("MMM d")), en.toString(to, same ? q("d") : q("MMM d")));
}

// ---------------------------------------------------------------------------------------------------------------
// As a table

QByteArray csv(const QList<QStringList>& rows, QChar separator)
{
    QString s;
    for (const QStringList& row : rows) {
        QStringList cells;
        for (QString c : row) {
            if (c.contains(separator) || c.contains(QLatin1Char('"')) || c.contains(QLatin1Char('\n')) || c.contains(QLatin1Char('\r')) || c != c.trimmed())
                c = QLatin1Char('"') + c.replace(QLatin1Char('"'), QLatin1String("\"\"")) + QLatin1Char('"');
            cells << c;
        }
        s += cells.join(separator) + QStringLiteral("\r\n");
    }
    return QByteArray("\xEF\xBB\xBF") + s.toUtf8();
}

namespace {
QString number(double v, int decimals)        // as a spreadsheet on this PC reads one: its decimal sign, no thousands
{
    QLocale l = QLocale::system();
    l.setNumberOptions(QLocale::OmitGroupSeparator);
    return l.toString(v, 'f', decimals);
}
QString stamp(const QDateTime& t) { return t.toString(q("yyyy-MM-dd HH:mm")); }
}  // namespace

QList<QStringList> viewingTable(const All& all, const QTimeZone& zone, const QString& user)
{
    QList<QStringList> rows{{q("When"), q("Who"), q("What"), q("Minutes"), q("Ended"), q("Device")}};
    for (const Viewing& v : all.viewings) {
        if (v.running || (!user.isEmpty() && v.user != user)) continue;
        rows << QStringList{stamp(v.from.toTimeZone(zone)), whoOf(all, v), nameOf(all, v), v.to.isValid() ? number(v.ms() > 0 ? qMax(1.0, double(v.ms()) / 60000.0) : 0, 0) : QString(),
                            v.end == Finished ? q("Finished") : v.end == Left ? QStringLiteral("Left at %1").arg(jelly::clock(v.at)) : QString(), v.device};
    }
    return rows;
}

QList<QStringList> hoursTable(const Chart& c, const Lanes& l)
{
    QStringList head{q("From"), q("To")};
    for (const Lanes::Lane& one : l.lanes) head << QStringLiteral("%1 (hours)").arg(one.name);
    QList<QStringList> rows{head << q("Together (hours)")};
    for (const Bar& b : c.bars) {
        QStringList row{b.from.toString(Qt::ISODate), b.to.toString(Qt::ISODate)};
        // (a day the log doesn't reach stays empty: a 0 would say that nobody watched)
        for (const qint64 ms : b.each) row << (b.kept ? number(double(ms) / 3600000.0, 2) : QString());
        rows << (row << (b.kept ? number(double(b.all()) / 3600000.0, 2) : QString()));
    }
    return rows;
}

QList<QStringList> mostTable(const Most& m, const Lanes& l)
{
    QStringList head{q("Kind"), q("Title")};
    for (const Lanes::Lane& one : l.lanes) head << one.name;
    QList<QStringList> rows{head << q("Together")};
    const auto put = [&rows](const QList<Top>& tops, const QString& kind) {
        for (const Top& t : tops) {
            QStringList row{kind, t.name};
            for (const int n : t.each) row << QString::number(n);
            rows << (row << QString::number(t.all));
        }
    };
    put(m.films, q("Film, times played"));
    put(m.shows, q("Show, episodes played"));
    return rows;
}

QList<QStringList> neverTable(const All& all, const QStringList& films, const QTimeZone& zone)
{
    QList<QStringList> rows{{q("Title"), q("Added"), q("Size (MB)"), q("File")}};
    for (const QString& id : films) {
        const Item i = all.items.value(id);
        rows << QStringList{title(i), i.added.isValid() ? i.added.toTimeZone(zone).date().toString(Qt::ISODate) : QString(),
                            all.sizes.contains(id) ? number(double(all.sizes.value(id)) / (1024.0 * 1024), 1) : QString(), i.path};
    }
    return rows;
}

}  // namespace core::watch
