#include "AutoRules.h"

#include "Format.h"
#include "LibraryCheck.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QMap>
#include <QRegularExpression>

#include <algorithm>
#include <limits>
#include <utility>

namespace core::autodl {

namespace {

inline QString q(const char* s) { return QString::fromLatin1(s); }

constexpr qint64 kGB = 1LL << 30, kMB = 1LL << 20;
constexpr qint64 kNotKnown = 5 * kGB;                        // what an entry without a size counts for in a day's limit

int qualityOf(const QString& name)
{
    static const QRegularExpression re(q("(?<![\\p{L}\\p{N}])(?:(2160|1440|1080|720|576|480|360)[pi]|(4k|uhd)|(dvd(?:rip|r|scr)?|sdtv|vhsrip))(?![\\p{L}\\p{N}])"), QRegularExpression::CaseInsensitiveOption);
    int loose = 0;                                           // "UHD" says less than "1080p" behind it
    for (auto it = re.globalMatch(name); it.hasNext();) {
        const auto m = it.next();
        if (!m.captured(1).isEmpty()) return m.captured(1).toInt();
        if (loose == 0) loose = !m.captured(2).isEmpty() ? 2160 : 480;
    }
    return loose;
}

// What is remembered of something that came, and what is looked for before the same comes again: an episode is also there in a
// whole season, a season not whole any more with one episode of it, a film without a year is the one with a year.
QStringList remembered(const QStringList& keys)
{
    QStringList l;
    for (const QString& k : keys) {
        l << k;
        const QStringList p = k.split(QLatin1Char('|'));
        if (p.first() == q("e") && p.size() == 4) l << QStringLiteral("E|%1|%2").arg(p.at(1), p.at(2));
        if (p.first() == q("f")) l << QStringLiteral("F|") + p.value(1);
    }
    return l;
}
QStringList lookedFor(const QStringList& keys)
{
    QStringList l;
    for (const QString& k : keys) {
        l << k;
        const QStringList p = k.split(QLatin1Char('|'));
        if (p.first() == q("e") && p.size() == 4) l << QStringLiteral("s|%1|%2").arg(p.at(1), p.at(2));
        if (p.first() == q("s")) l << QStringLiteral("E|%1|%2").arg(p.value(1), p.value(2));
        if (p.first() == q("f")) l << QStringLiteral("o|") + p.value(1);
        if (p.first() == q("o")) l << QStringLiteral("F|") + p.value(1);
    }
    return l;
}

QStringList alternatives(const QString& typed)               // "buster keaton, the general": what is between the commas
{
    QStringList l;
    for (const QString& part : typed.split(QLatin1Char(',')))
        if (const QString n = normalizeTitle(part); !n.isEmpty()) l << n;
    return l;
}

bool nameFits(const QStringList& any, const QString& words)
{
    for (const QString& one : any) {
        bool all = true;
        for (const QString& w : one.split(QLatin1Char(' '))) all = all && words.contains(QLatin1Char(' ') + w + QLatin1Char(' '));
        if (all) return true;
    }
    return false;
}

bool oneOff(const QString& a, const QString& b)              // a letter more, less or another one
{
    if (qAbs(a.size() - b.size()) > 1) return false;
    qsizetype i = 0;
    while (i < a.size() && i < b.size() && a.at(i) == b.at(i)) ++i;
    if (a.size() == b.size()) return QStringView(a).mid(i + 1) == QStringView(b).mid(i + 1);
    return a.size() > b.size() ? QStringView(a).mid(i + 1) == QStringView(b).mid(i) : QStringView(a).mid(i) == QStringView(b).mid(i + 1);
}

// Almost the right name: one of several words, or one that was typed a little differently.
bool nameNear(const QStringList& any, const QString& title)
{
    const QStringList have = title.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    static const QSet<QString> small = {q("the"), q("and"), q("of"), q("for"), q("in"), q("a")};
    for (const QString& one : any)
        for (const QString& w : one.split(QLatin1Char(' '))) {
            if (w.size() < 4 || small.contains(w)) continue;
            for (const QString& h : have)
                if (h == w || (w.size() >= 5 && oneOff(w, h))) return true;
        }
    return false;
}

QString roundSize(qint64 bytes)
{
    return bytes % kGB == 0 ? QStringLiteral("%1 GB").arg(bytes / kGB) : bytes % kMB == 0 && bytes < kGB ? QStringLiteral("%1 MB").arg(bytes / kMB) : fmt::size(bytes);
}

QString dayText(const QDate& d, const QDate& today)
{
    const QLocale en(QLocale::English, QLocale::UnitedStates);   // the words in English, as everything else
    return en.toString(d, d.year() == today.year() || d.daysTo(today) < 300 ? q("MMMM d") : q("MMMM d, yyyy"));
}

QString timeOf(const QDateTime& t) { return QLocale::system().toString(t.toLocalTime().time(), QLocale::ShortFormat); }

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Titles

Read read(const QString& title)
{
    Read r;
    r.words = QLatin1Char(' ') + normalizeTitle(title) + QLatin1Char(' ');
    r.quality = qualityOf(title);
    static const QRegularExpression mended(q(" (?:repack|proper|rerip)\\d? "));
    r.again = mended.match(r.words).hasMatch();
    // The titles come from the one reader of names (ReleaseName.h). It knows films and episodes; for a whole season and a show
    // named by its dates it gets an episode's number in place of theirs.
    static const QRegularExpression day(q("(?<!\\d)((?:19|20)\\d{2})[ ._-](0[1-9]|1[0-2])[ ._-](0[1-9]|[12]\\d|3[01])(?!\\d)"));
    static const QRegularExpression season(q("(?<![A-Za-z0-9])(?:S|Seasons?[ ._-]?)(\\d{1,2})(?:[ ._]?(?:-|to|&)[ ._]?(?:S|Season[ ._-]?)?(\\d{1,2}))?(?![A-Za-z0-9])"), QRegularExpression::CaseInsensitiveOption);
    Release rel = parseRelease(title);
    if (rel.kind == Release::Episode) {
        r.what = Read::Episodes;
        r.season = rel.season;
        const int last = rel.lastEpisode > rel.episode && rel.lastEpisode - rel.episode < 40 ? rel.lastEpisode : rel.episode;
        for (int e = rel.episode; e <= last; ++e) r.episodes << e;
    } else if (const auto s = season.match(title); s.hasMatch() && s.capturedStart() > 0) {
        r.what = Read::Season;
        r.season = s.captured(1).toInt();
        r.lastSeason = qMax(r.season, s.captured(2).toInt());
        if (r.lastSeason - r.season > 60) r.lastSeason = r.season;
        rel = parseRelease(title.left(s.capturedStart()) + q(" S01E01"));
    } else if (const auto d = day.match(title); d.hasMatch() && d.capturedStart() > 0) {
        r.what = Read::Day;
        r.day = QDate(d.captured(1).toInt(), d.captured(2).toInt(), d.captured(3).toInt());
        rel = parseRelease(title.left(d.capturedStart()) + q(" S01E01"));
        rel.year = 0;
    } else if (rel.year > 0) {
        r.what = Read::Film;
    }
    r.title = rel.title;
    r.year = rel.year;
    r.plain = normalizeTitle(rel.title);
    if (r.plain.isEmpty()) {                                 // nothing but numbers and tags: the whole name is its title
        r.title = title.simplified();
        r.plain = r.words.trimmed();
    }
    return r;
}

QString episodeText(int season, int episode) { return QStringLiteral("S%1E%2").arg(season, 2, 10, QLatin1Char('0')).arg(episode, 2, 10, QLatin1Char('0')); }

std::optional<QPair<int, int>> episodeTyped(const QString& text)
{
    static const QRegularExpression re(q("^\\s*(?:season|s)?\\s*(\\d{1,2})(?:[\\s,.]*(?:episode|ep|e|x)[\\s.]*|[\\s,.]+)(\\d{1,3})\\s*$"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression whole(q("^\\s*(?:season|s)\\s*(\\d{1,2})\\s*$"), QRegularExpression::CaseInsensitiveOption);
    if (const auto m = re.match(text); m.hasMatch()) return qMakePair(m.captured(1).toInt(), m.captured(2).toInt());
    if (const auto m = whole.match(text); m.hasMatch()) return qMakePair(m.captured(1).toInt(), 1);
    return std::nullopt;
}

QString Read::name() const
{
    switch (what) {
    case Episodes: {
        QString s = title + QLatin1Char(' ') + episodeText(season, episodes.value(0));
        if (episodes.size() > 1) s += QStringLiteral("E%1").arg(episodes.last(), 2, 10, QLatin1Char('0'));
        return s;
    }
    case Season: return lastSeason > season ? QStringLiteral("%1, Seasons %2 to %3").arg(title).arg(season).arg(lastSeason) : QStringLiteral("%1, Season %2").arg(title).arg(season);
    case Day: return QStringLiteral("%1, %2").arg(title, QLocale(QLocale::English, QLocale::UnitedStates).toString(day, q("MMMM d, yyyy")));
    case Film: return QStringLiteral("%1 (%2)").arg(title).arg(year);
    case Other: break;
    }
    return title;
}

QStringList Read::keys() const
{
    QStringList l;
    switch (what) {
    case Episodes:
        for (const int e : episodes) l << QStringLiteral("e|%1|%2|%3").arg(plain).arg(season).arg(e);
        break;
    case Season:
        for (int s = season; s <= qMax(season, lastSeason); ++s) l << QStringLiteral("s|%1|%2").arg(plain).arg(s);
        break;
    case Day: l << QStringLiteral("d|%1|%2").arg(plain, day.toString(Qt::ISODate)); break;
    case Film: l << QStringLiteral("f|%1|%2").arg(plain).arg(year); break;
    case Other: l << QStringLiteral("o|") + plain; break;
    }
    return l;
}

// ---------------------------------------------------------------------------------------------------------------
// Feeds

QDateTime nextLook(const Feed& f, int minutes)
{
    if (minutes <= 0) return {};
    if (!f.tried.isValid()) return QDateTime::fromSecsSinceEpoch(0);
    const int most = qMax(minutes, 6 * 60);
    const int wait = f.fails < 2 ? minutes : int(qMin<qint64>(most, qint64(minutes) << qMin(f.fails - 1, 10)));
    const QDateTime t = f.tried.addSecs(qint64(wait) * 60);
    return f.notBefore.isValid() && f.notBefore > t ? f.notBefore : t;
}

QStringList take(Feed& f, const feed::Doc& doc, const QDateTime& now, const QSet<QString>& wanted)
{
    const bool first = !f.read.isValid();
    QHash<QString, Item> had;
    for (const Item& i : std::as_const(f.items)) had.insert(i.entry.id, i);
    const QSet<QString> gone(f.gone.cbegin(), f.gone.cend());
    QList<Item> all;
    QStringList fresh;
    for (const feed::Entry& e : doc.entries) {
        Item i = had.take(e.id);
        const bool known = !i.feed.isEmpty();
        const bool other = known && i.entry.title != e.title;
        i.entry = e;
        i.feed = f.id;
        i.kept = i.linkLater = false;
        if (!known || other) i.read = read(e.title);
        if (!known) {
            i.seen = now;
            i.before = first || gone.contains(e.id);
            if (!i.before) fresh << i.id();
        }
        all << i;
    }
    for (const Item& i : std::as_const(f.items)) {           // (in their order)
        if (!had.contains(i.entry.id)) continue;
        if (wanted.contains(i.id()) && i.seen.secsTo(now) < 7 * 24 * 3600) {
            all << i;
            all.last().kept = true;
        } else {
            f.gone << i.entry.id;
        }
    }
    if (f.gone.size() > 4000) f.gone = f.gone.mid(f.gone.size() - 3000);
    f.items = all;
    f.read = f.tried = now;
    f.since = f.notBefore = {};
    f.fails = 0;
    f.problem.clear();
    f.trouble.clear();
    f.broken = doc.broken;
    return fresh;
}

// ---------------------------------------------------------------------------------------------------------------
// The library

bool Library::hasFilm(const QString& plain, int year) const
{
    for (int y = year - 1; y <= year + 1; ++y)               // (a film's year is another one in another country)
        if (films.contains(QStringLiteral("%1|%2").arg(plain).arg(y))) return true;
    return false;
}

QString librarySentence(const Library& l, const Read& r)
{
    const QString jelly = QStringLiteral("Sign in on the Jellyfin page, and nothing that is there comes again.");
    if (l.from == Library::Nothing) return QStringLiteral("Packrat can't tell yet what is in your library. ") + jelly;
    const Show show = l.shows.value(r.plain);
    const QString name = show.name.isEmpty() ? r.title : show.name;
    if (l.from == Library::Check) {
        int n = 0;
        for (const QSet<int>& e : show.missing) n += int(e.size());
        return (n > 0 ? QStringLiteral("The last Media Inspection found %1 of %2 missing on %3. ").arg(fmt::countOf(n, q("episode"), q("episodes")), name, l.server)
                      : QStringLiteral("The last Media Inspection of %1 tells only what is missing. ").arg(l.server))
               + jelly;
    }
    if (name.isEmpty() || !l.asked.contains(r.plain)) return {};
    if (r.what == Read::Film) {
        if (l.hasFilm(r.plain, r.year)) return QStringLiteral("%1 has %2. Packrat reads that from the library, so a film never comes twice.").arg(l.server, r.name());
        return QStringLiteral("%1 doesn't have %2 yet. Packrat reads that from the library, so a film never comes twice.").arg(l.server, r.name());
    }
    QList<int> seasons;
    for (auto it = show.have.cbegin(); it != show.have.cend(); ++it)
        if (it.key() > 0 && !it.value().isEmpty()) seasons << it.key();
    if (seasons.isEmpty()) return QStringLiteral("%1 has nothing of %2 yet. Packrat reads that from the library, so an episode never comes twice.").arg(l.server, name);
    return QStringLiteral("%1 has %2 %3 of %4. Packrat reads that from the library, so an episode never comes twice.")
        .arg(l.server, seasons.size() == 1 ? q("season") : q("seasons"), check::numbersText(seasons), name);
}

// ---------------------------------------------------------------------------------------------------------------
// Rules

bool Rule::sameAs(const Rule& r) const
{
    return alternatives(lookFor) == alternatives(r.lookFor) && alternatives(notWith) == alternatives(r.notWith) && qualities == r.qualities && repacks == r.repacks && which == r.which
           && (which != Which::New || (fromSeason == r.fromSeason && fromEpisode == r.fromEpisode)) && most == r.most && feeds == r.feeds;
}

QString qualityText(const QList<int>& l)
{
    if (l.isEmpty()) return QStringLiteral("Any Quality");
    QStringList s;
    for (const int n : l) s << QStringLiteral("%1p").arg(n);
    const QString last = s.takeLast();
    return s.isEmpty() ? last : s.join(q(", ")) + q(" or ") + last;
}

QString whichText(const Rule& r)
{
    if (r.which == Which::Missing) return QStringLiteral("Only Missing Ones");
    return r.which == Which::All ? QStringLiteral("All Episodes") : QStringLiteral("Only New Ones, from %1").arg(episodeText(r.fromSeason, r.fromEpisode));
}

QString mostText(qint64 bytes) { return bytes <= 0 ? QStringLiteral("Any Size") : QStringLiteral("Up to %1 Each").arg(roundSize(bytes)); }

QString problemOf(const Rule& r)
{
    if (alternatives(r.lookFor).isEmpty()) return QStringLiteral("Say under Look For what the rule is for first.");
    return {};
}

// ---------------------------------------------------------------------------------------------------------------
// What is kept

template <typename List>
static auto findIn(List& l, const QString& id) -> decltype(&l.first())
{
    for (auto& x : l)
        if (x.id == id) return &x;
    return nullptr;
}
Feed* Book::feed(const QString& id) { return findIn(feeds, id); }
const Feed* Book::feed(const QString& id) const { return findIn(feeds, id); }
Rule* Book::rule(const QString& id) { return findIn(rules, id); }
const Rule* Book::rule(const QString& id) const { return findIn(rules, id); }

const Item* Book::item(const QString& id) const
{
    if (const Feed* f = feed(id.section(QLatin1Char('/'), 0, 0)))
        for (const Item& i : f->items)
            if (i.id() == id) return &i;
    return nullptr;
}

QList<const Item*> Book::items(const Rule* of) const
{
    QList<const Item*> l;
    for (const Feed& f : feeds)
        if (!of || of->feeds.isEmpty() || of->feeds.contains(f.id))
            for (const Item& i : f.items) l << &i;
    return l;
}

void Book::index() const
{
    if (m_indexed == taken.size()) return;
    m_index.clear();
    for (int i = 0; i < taken.size(); ++i) {
        const Taken& t = taken.at(i);
        m_index[QStringLiteral("i|") + t.item] << i;
        if (!t.hash.isEmpty()) m_index[QStringLiteral("h|") + t.hash] << i;
        for (const QString& k : remembered(t.keys)) m_index[k] << i;
    }
    m_indexed = taken.size();
}

bool Book::blocks(const Taken& t) { return t.state != Taken::Failed; }

const Taken* Book::takenItem(const Item& i) const
{
    index();
    QList<int> at = m_index.value(QStringLiteral("i|") + i.id());
    if (!i.entry.hash.isEmpty()) at << m_index.value(QStringLiteral("h|") + i.entry.hash);
    const Taken* failed = nullptr;
    for (const int n : std::as_const(at)) {
        if (blocks(taken.at(n))) return &taken.at(n);
        failed = &taken.at(n);
    }
    return failed;
}

const Taken* Book::takenKeys(const Read& r) const
{
    index();
    for (const QString& k : lookedFor(r.keys()))
        for (const int n : m_index.value(k))
            if (blocks(taken.at(n))) return &taken.at(n);
    return nullptr;
}

static QStringList neverKeys(const Item& i)
{
    QStringList l{QStringLiteral("i|") + i.id(), QStringLiteral("w|") + i.read.words.trimmed()};
    if (!i.entry.hash.isEmpty()) l << QStringLiteral("h|") + i.entry.hash;
    return l;
}

bool Book::isNever(const Item& i) const
{
    if (never.isEmpty()) return false;
    for (const QString& k : neverKeys(i))
        if (never.contains(k)) return true;
    return false;
}

void Book::setNever(const Item& i, bool on)
{
    for (const QString& k : neverKeys(i)) {
        never.removeAll(k);
        if (on) never << k;
    }
}

void Book::begin(const Item& i, const Rule* r, const QDateTime& now)
{
    Taken t;
    for (qsizetype n = taken.size() - 1; n >= 0; --n)
        if (taken.at(n).item == i.id() && !blocks(taken.at(n))) t.tries = taken.takeAt(n).tries;
    t.item = i.id();
    t.rule = r ? r->id : QString();
    t.title = i.entry.title;
    if (const Feed* f = feed(i.feed)) t.feed = f->name;
    t.hash = i.entry.hash;
    t.keys = i.read.keys();
    t.bytes = i.entry.bytes;
    t.at = now;
    t.state = Taken::Trying;
    taken << t;
    touched();
}

void Book::end(const QString& item, bool ok, const QString& problem, const QDateTime& now, bool forGood)
{
    for (qsizetype n = taken.size() - 1; n >= 0; --n) {
        Taken& t = taken[n];
        if (t.item != item || t.state != Taken::Trying) continue;
        t.state = ok ? Taken::Added : Taken::Failed;
        t.problem = ok ? QString() : problem;
        if (!ok) {
            t.tries = forGood ? kTries : t.tries + 1;
            t.at = now;
        }
        touched();
        return;
    }
}

QDateTime Book::again(const Taken& t) { return t.tries >= kTries ? QDateTime() : t.at.addSecs(1800LL << qMax(0, t.tries - 1)); }

int Book::countToday(const QDateTime& now, qint64* bytes) const
{
    const QDate today = now.toLocalTime().date();
    int n = 0;
    qint64 b = 0;
    for (qsizetype i = taken.size() - 1; i >= 0; --i) {
        const Taken& t = taken.at(i);
        if (t.rule.isEmpty() || !blocks(t) || t.at.toLocalTime().date() != today) continue;
        ++n;
        b += t.bytes > 0 ? t.bytes : kNotKnown;
    }
    if (bytes) *bytes = b;
    return n;
}

int Book::leftToday(const QDateTime& now) const
{
    if (perDay.startsWith(QLatin1Char('g'))) return overLimit(1, now).isEmpty() ? std::numeric_limits<int>::max() : 0;
    return int(std::clamp<qint64>(QStringView(perDay).mid(1).toLongLong() - countToday(now, nullptr), 0, std::numeric_limits<int>::max()));
}

QString Book::overLimit(qint64 bytes, const QDateTime& now) const
{
    qint64 had = 0;
    const int n = countToday(now, &had);
    const qint64 most = QStringView(perDay).mid(1).toLongLong();
    if (perDay.startsWith(QLatin1Char('g'))) {
        const qint64 next = bytes > 0 ? bytes : kNotKnown;
        if (next > most * kGB) return QStringLiteral("It is larger than the %1 GB that may come in a day.").arg(most);
        return had + next > most * kGB ? QStringLiteral("Tomorrow: %1 came today, and %2 GB is the most in a day.").arg(fmt::size(had)).arg(most) : QString();
    }
    return n >= most ? QStringLiteral("Tomorrow: %1 came today, the most in a day.").arg(fmt::count(n)) : QString();
}

QString perDayText(const QString& p)
{
    return p.startsWith(QLatin1Char('g')) ? QStringLiteral("At Most %1 GB a Day").arg(p.mid(1)) : QStringLiteral("At Most %1 a Day").arg(p.mid(1));
}

qint64 keepFree(qint64 total) { return qBound(10 * kGB, total / 20, 50 * kGB); }

QString roomLeft(qint64 free, qint64 total, qint64 coming, qint64 bytes, const QString& drive)
{
    if (free < 0 || total <= 0) return {};
    const qint64 keep = keepFree(total);
    if (free - qMax<qint64>(0, coming) - qMax<qint64>(0, bytes) >= keep) return {};
    return QStringLiteral("%1 is nearly full: %2 are free%3, and %4 stay free.")
        .arg(drive, fmt::size(free), coming > 0 ? QStringLiteral(", %1 are still coming").arg(fmt::size(coming)) : QString(), roundSize(keep % kGB == 0 ? keep : (keep / kGB) * kGB));
}

// ---- the file

namespace {

QString stamp(const QDateTime& t) { return t.isValid() ? t.toUTC().toString(Qt::ISODate) : QString(); }
QDateTime stampOf(const QJsonValue& v) { return QDateTime::fromString(v.toString(), Qt::ISODate).toLocalTime(); }

void put(QJsonObject& o, const char* k, const QString& v)
{
    if (!v.isEmpty()) o.insert(q(k), v);
}
void put(QJsonObject& o, const char* k, const QStringList& v)
{
    if (!v.isEmpty()) o.insert(q(k), QJsonArray::fromStringList(v));
}
QStringList list(const QJsonValue& v)
{
    QStringList l;
    for (const QJsonValue& x : v.toArray()) l << x.toString();
    return l;
}

QJsonObject toJson(const Item& i)
{
    const feed::Entry& e = i.entry;
    QJsonObject o{{q("id"), e.id}, {q("title"), e.title}, {q("seen"), stamp(i.seen)}};
    // A link with somebody's key in it isn't written down: it comes again with the next look.
    if (!feed::hasSecret(e.link)) put(o, "link", e.link);
    if (i.linkLater || feed::hasSecret(e.link)) o.insert(q("link_later"), true);
    if (!feed::hasSecret(e.page)) put(o, "page", e.page);
    put(o, "hash", e.hash);
    put(o, "when", stamp(e.when));
    if (e.bytes > 0) o.insert(q("bytes"), e.bytes);
    if (e.seeds >= 0) o.insert(q("seeds"), e.seeds);
    if (i.before) o.insert(q("before"), true);
    if (i.kept) o.insert(q("kept"), true);
    return o;
}

Item itemOf(const QJsonObject& o, const QString& feed)
{
    Item i;
    i.feed = feed;
    i.entry.id = o.value(q("id")).toString();
    i.entry.title = o.value(q("title")).toString();
    i.entry.link = o.value(q("link")).toString();
    i.entry.page = o.value(q("page")).toString();
    i.entry.hash = o.value(q("hash")).toString();
    i.entry.when = stampOf(o.value(q("when")));
    i.entry.bytes = o.value(q("bytes")).toInteger(-1);
    i.entry.seeds = o.value(q("seeds")).toInt(-1);
    i.seen = stampOf(o.value(q("seen")));
    i.before = o.value(q("before")).toBool() || !i.seen.isValid();
    i.kept = o.value(q("kept")).toBool();
    i.linkLater = o.value(q("link_later")).toBool();
    i.read = read(i.entry.title);
    return i;
}

}  // namespace

QByteArray Book::toJson() const
{
    QJsonArray fs, rs, ts;
    for (const Feed& f : feeds) {
        QJsonObject o{{q("id"), f.id}, {q("name"), f.name}};
        if (f.secret) o.insert(q("secret"), true);
        else put(o, "address", f.address);
        put(o, "etag", f.etag);
        put(o, "modified", f.modified);
        put(o, "read", stamp(f.read));
        put(o, "tried", stamp(f.tried));
        put(o, "since", stamp(f.since));
        put(o, "not_before", stamp(f.notBefore));
        put(o, "problem", f.problem);
        put(o, "trouble", f.trouble);
        put(o, "gone", f.gone);
        if (f.fails > 0) o.insert(q("fails"), f.fails);
        QJsonArray items;
        for (const Item& i : f.items) items << autodl::toJson(i);
        o.insert(q("items"), items);
        fs << o;
    }
    for (const Rule& r : rules) {
        QJsonObject o{{q("id"), r.id}, {q("name"), r.name}, {q("most"), r.most}, {q("on"), r.on}};
        put(o, "look_for", r.lookFor);
        put(o, "not_with", r.notWith);
        QStringList qs;
        for (const int n : r.qualities) qs << QString::number(n);
        put(o, "qualities", qs);
        put(o, "episodes", r.which == Which::All ? QString() : r.which == Which::Missing ? q("missing") : episodeText(r.fromSeason, r.fromEpisode));
        put(o, "feeds", r.feeds);
        put(o, "save_to", r.saveTo);
        put(o, "since", stamp(r.since));
        put(o, "also", r.also);
        put(o, "passed", r.passed);
        if (r.repacks) o.insert(q("repacks"), true);
        if (r.changed) o.insert(q("changed"), true);
        rs << o;
    }
    for (const Taken& t : taken) {
        QJsonObject o{{q("item"), t.item}, {q("title"), t.title}, {q("at"), stamp(t.at)}};
        put(o, "rule", t.rule);
        put(o, "feed", t.feed);
        put(o, "hash", t.hash);
        put(o, "keys", t.keys);
        put(o, "problem", t.problem);
        if (t.bytes > 0) o.insert(q("bytes"), t.bytes);
        if (t.state != Taken::Added) o.insert(q("state"), t.state == Taken::Trying ? q("trying") : q("failed"));
        if (t.tries > 0) o.insert(q("tries"), t.tries);
        if (t.most > 0) o.insert(q("most"), t.most);
        ts << o;
    }
    return QJsonDocument(QJsonObject{{q("version"), 1}, {q("minutes"), minutes}, {q("per_day"), perDay}, {q("feeds"), fs}, {q("rules"), rs}, {q("taken"), ts}, {q("never"), QJsonArray::fromStringList(never)}})
        .toJson(QJsonDocument::Compact);
}

bool Book::fromJson(const QByteArray& json)
{
    const QJsonObject all = QJsonDocument::fromJson(json).object();
    if (!all.value(q("version")).isDouble() || !all.value(q("rules")).isArray()) return false;
    *this = Book();
    minutes = qBound(0, all.value(q("minutes")).toInt(30), 7 * 24 * 60);
    if (minutes > 0) minutes = qMax(10, minutes);
    static const QRegularExpression day(q("^[ng][1-9]\\d{0,3}$"));
    if (const QString p = all.value(q("per_day")).toString(); day.match(p).hasMatch()) perDay = p;
    never = list(all.value(q("never")));
    for (const QJsonValue& v : all.value(q("feeds")).toArray()) {
        const QJsonObject o = v.toObject();
        Feed f;
        f.id = o.value(q("id")).toString();
        f.name = o.value(q("name")).toString();
        f.address = o.value(q("address")).toString();
        f.secret = o.value(q("secret")).toBool();
        f.etag = o.value(q("etag")).toString();
        f.modified = o.value(q("modified")).toString();
        f.read = stampOf(o.value(q("read")));
        f.tried = stampOf(o.value(q("tried")));
        f.since = stampOf(o.value(q("since")));
        f.notBefore = stampOf(o.value(q("not_before")));
        f.problem = o.value(q("problem")).toString();
        f.trouble = o.value(q("trouble")).toString();
        f.gone = list(o.value(q("gone")));
        f.fails = o.value(q("fails")).toInt();
        if (f.id.isEmpty() || feed(f.id)) continue;
        for (const QJsonValue& i : o.value(q("items")).toArray())
            if (const Item one = itemOf(i.toObject(), f.id); !one.entry.id.isEmpty() && !one.entry.title.isEmpty()) f.items << one;
        // "Nothing has changed" as the next answer wouldn't bring the links back.
        if (std::any_of(f.items.cbegin(), f.items.cend(), [](const Item& i) { return i.linkLater && !i.kept; })) f.etag = f.modified = QString();
        feeds << f;
    }
    for (const QJsonValue& v : all.value(q("rules")).toArray()) {
        const QJsonObject o = v.toObject();
        Rule r;
        r.id = o.value(q("id")).toString();
        if (r.id.isEmpty() || rule(r.id)) continue;
        r.name = o.value(q("name")).toString();
        r.lookFor = o.value(q("look_for")).toString();
        r.notWith = o.value(q("not_with")).toString();
        for (const QString& n : list(o.value(q("qualities")))) r.qualities << n.toInt();
        const QString e = o.value(q("episodes")).toString();
        if (const auto from = episodeTyped(e)) {
            r.which = Which::New;
            r.fromSeason = from->first;
            r.fromEpisode = from->second;
        } else if (e == q("missing")) {
            r.which = Which::Missing;
        }
        r.most = qMax<qint64>(0, o.value(q("most")).toInteger(r.most));
        r.feeds = list(o.value(q("feeds")));
        r.saveTo = o.value(q("save_to")).toString();
        r.since = stampOf(o.value(q("since")));
        r.also = list(o.value(q("also")));
        r.passed = list(o.value(q("passed")));
        r.repacks = o.value(q("repacks")).toBool();
        r.changed = o.value(q("changed")).toBool();
        r.on = o.value(q("on")).toBool() && r.since.isValid() && problemOf(r).isEmpty();
        rules << r;
    }
    for (const QJsonValue& v : all.value(q("taken")).toArray()) {
        const QJsonObject o = v.toObject();
        Taken t;
        t.item = o.value(q("item")).toString();
        t.title = o.value(q("title")).toString();
        t.at = stampOf(o.value(q("at")));
        t.rule = o.value(q("rule")).toString();
        t.feed = o.value(q("feed")).toString();
        t.hash = o.value(q("hash")).toString();
        t.keys = list(o.value(q("keys")));
        t.problem = o.value(q("problem")).toString();
        t.bytes = o.value(q("bytes")).toInteger(-1);
        t.tries = o.value(q("tries")).toInt();
        t.most = o.value(q("most")).toInteger();
        // Packrat ended before the engine answered: it may have it. Rather one that has to be added by hand than one that comes twice.
        t.state = o.value(q("state")).toString() == q("failed") ? Taken::Failed : Taken::Added;
        taken << t;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------------------------
// Which entries fit

QList<Verdict> judge(const Book& book, const Rule& rule, const Library& library, const QDateTime& now, bool asOff)
{
    const bool on = rule.on && !asOff;
    const QStringList any = alternatives(rule.lookFor);
    QList<QPair<QString, QString>> without;                  // as compared, as typed
    for (const QString& part : rule.notWith.split(QLatin1Char(',')))
        if (const QString n = normalizeTitle(part); !n.isEmpty()) without << qMakePair(n, part.trimmed());
    const QSet<QString> also(rule.also.cbegin(), rule.also.cend());
    QSet<QString> passed;
    if (on)
        for (const QString& k : remembered(rule.passed)) passed.insert(k);

    const auto look = [&](const Item& i) -> std::pair<Why, QString> {
        const Read& r = i.read;
        const feed::Entry& e = i.entry;
        const QString never = QStringLiteral("Never, as you chose");
        if (!nameFits(any, r.words)) {
            const Taken* t = book.takenItem(i);              // (added by another rule, or by hand)
            return {Why::OtherName, book.isNever(i) ? never : t && Book::blocks(*t) ? cameText(*t, now) : QStringLiteral("Other name")};
        }
        if (book.isNever(i)) return {Why::Never, never};
        if (const Taken* t = book.takenItem(i)) {
            if (Book::blocks(*t)) return {Why::Came, cameText(*t, now)};
            const QDateTime again = Book::again(*t);
            if (!again.isValid()) return {Why::Failed, QStringLiteral("It couldn't be added")};
            if (again > now) return {Why::Failed, on ? QStringLiteral("Tried again at %1").arg(timeOf(again)) : QStringLiteral("It couldn't be added")};
        }
        for (const auto& [n, typed] : without)
            if (r.words.contains(QLatin1Char(' ') + n + QLatin1Char(' '))) return {Why::NotWith, QStringLiteral("“%1” is under Not With").arg(typed)};
        if (rule.most > 0 && e.bytes > rule.most) return {Why::Size, QStringLiteral("Over %1").arg(roundSize(rule.most))};
        if (rule.most > 0 && e.bytes <= 0) return {Why::NoSize, QStringLiteral("The feed doesn't say its size")};
        if (!rule.qualities.isEmpty() && r.quality == 0) return {Why::NoQuality, QStringLiteral("No quality in its name")};
        if (!rule.qualities.isEmpty() && !rule.qualities.contains(r.quality)) return {Why::Quality, QStringLiteral("Quality is %1p").arg(r.quality)};
        if (e.link.isEmpty() && (on || !i.linkLater))
            return {Why::NoLink, i.kept ? QStringLiteral("The feed doesn't have it any more") : i.linkLater ? QStringLiteral("Its link comes with the next look") : QStringLiteral("No torrent in this entry")};
        if (const Taken* t = book.takenKeys(r)) {
            const QString came = cameText(*t, now);          // (not this one: the same film or episode)
            return {Why::Same, t->state == Taken::Added ? QStringLiteral("Another version was %1").arg(came.left(1).toLower() + came.mid(1)) : t->state == Taken::Trying ? QStringLiteral("Another version is being added") : came};
        }
        const auto show = library.shows.constFind(r.plain);
        if (library.from == Library::Server && show != library.shows.cend()) {
            if (r.what == Read::Episodes && std::any_of(r.episodes.cbegin(), r.episodes.cend(), [&](int n) { return show->have.value(r.season).contains(n); })) return {Why::InLibrary, QStringLiteral("In the library already")};
            if (r.what == Read::Season)
                for (int s = r.season; s <= qMax(r.season, r.lastSeason); ++s)
                    if (!show->have.value(s).isEmpty()) return {Why::InLibrary, QStringLiteral("In the library already")};
        }
        if (library.from == Library::Server && r.what == Read::Film && library.hasFilm(r.plain, r.year)) return {Why::InLibrary, QStringLiteral("In the library already")};
        if (rule.which == Which::New) {
            if (r.what != Read::Episodes && r.what != Read::Season) return {Why::NoEpisode, QStringLiteral("No episode in its name")};
            const int first = r.what == Read::Season ? 1 : r.episodes.value(0);
            if (qMakePair(r.season, first) < qMakePair(rule.fromSeason, rule.fromEpisode)) return {Why::Early, QStringLiteral("Before %1").arg(episodeText(rule.fromSeason, rule.fromEpisode))};
        }
        if (rule.which == Which::Missing) {
            if (r.what != Read::Episodes) return {Why::NoEpisode, r.what == Read::Season ? QStringLiteral("A whole season") : QStringLiteral("No episode in its name")};
            if (library.from == Library::Nothing) return {Why::NotKnown, QStringLiteral("What is missing isn't known")};
            const QSet<int> gaps = show != library.shows.cend() ? show->missing.value(r.season) : QSet<int>();
            if (!std::all_of(r.episodes.cbegin(), r.episodes.cend(), [&](int n) { return gaps.contains(n); })) 
                return {Why::NotMissing, library.from == Library::Server && (show == library.shows.cend() || show->have.value(r.season).isEmpty()) ? QStringLiteral("Its season isn't there at all") : QStringLiteral("Not one of the missing ones")};
        }
        if (on && !also.contains(i.id())) {
            // (One whose own date is days older than the rule is an old one too: sites put them in again.)
            bool was = i.before || i.seen <= rule.since || (e.when.isValid() && e.when < rule.since.addDays(-2));
            for (const QString& k : lookedFor(r.keys())) was = was || passed.contains(k);
            if (was) return {Why::Before, QStringLiteral("Was there before")};
        }
        return {Why::Fits, on ? QStringLiteral("Comes next") : QStringLiteral("Would be downloaded")};
    };

    QList<Verdict> l;
    for (const Item* i : book.items(&rule)) {
        Verdict v;
        v.item = i;
        std::tie(v.why, v.text) = look(*i);
        v.near = v.why != Why::OtherName || nameNear(any, i->read.plain);
        l << v;
    }

    // Of several versions of the same, the best one comes: by the order of the qualities, then a mended one if that is wished,
    // then the one that was there first. Single episodes go before a whole season.
    QList<Verdict*> fit;
    for (Verdict& v : l)
        if (v.fits()) fit << &v;
    const auto rank = [&rule](const Read& r) { return rule.qualities.isEmpty() ? -r.quality : int(rule.qualities.indexOf(r.quality)); };
    std::stable_sort(fit.begin(), fit.end(), [&](const Verdict* a, const Verdict* b) {
        const Read &x = a->item->read, &y = b->item->read;
        if ((x.what == Read::Season) != (y.what == Read::Season)) return y.what == Read::Season;
        if (rank(x) != rank(y)) return rank(x) < rank(y);
        if (rule.repacks && x.again != y.again) return x.again;
        if (a->item->seen != b->item->seen) return a->item->seen < b->item->seen;
        return a->item->entry.when.isValid() && b->item->entry.when.isValid() && a->item->entry.when < b->item->entry.when;
    });
    QHash<QString, const Item*> chosen;
    for (Verdict* v : std::as_const(fit)) {
        const Read& r = v->item->read;
        const Item* other = nullptr;
        for (const QString& k : lookedFor(r.keys()))
            if (!other) other = chosen.value(k);
        if (!v->item->entry.hash.isEmpty() && !other) other = chosen.value(QStringLiteral("h|") + v->item->entry.hash);
        if (!other) {
            for (const QString& k : remembered(r.keys())) chosen.insert(k, v->item);
            if (!v->item->entry.hash.isEmpty()) chosen.insert(QStringLiteral("h|") + v->item->entry.hash, v->item);
            continue;
        }
        v->why = Why::Better;
        const QString which = r.what == Read::Episodes ? episodeText(r.season, r.episodes.value(0)) : QStringLiteral("It");
        const Feed* from = book.feed(other->feed);
        if (r.what == Read::Season && other->read.what == Read::Episodes) v->text = QStringLiteral("Its episodes come one by one");
        else if (other->read.what == Read::Season && r.what == Read::Episodes) v->text = QStringLiteral("%1 comes with the season").arg(which);
        else if (other->read.quality != r.quality && other->read.quality > 0) v->text = QStringLiteral("%1 is there in %2p").arg(which).arg(other->read.quality);
        else if (other->feed != v->item->feed && from) v->text = QStringLiteral("%1 is there from %2").arg(which, from->name);
        else v->text = QStringLiteral("%1 is there once already").arg(which);
    }

    const auto group = [](const Verdict& v) { return v.fits() ? 0 : v.near ? 1 : 2; };
    const auto time = [](const Verdict& v) { return v.item->entry.when.isValid() ? v.item->entry.when : v.item->seen; };
    std::stable_sort(l.begin(), l.end(), [&](const Verdict& a, const Verdict& b) {
        if (group(a) != group(b)) return group(a) < group(b);
        if (a.fits()) {
            const Read &x = a.item->read, &y = b.item->read;
            if (x.plain != y.plain) return x.plain < y.plain;
            if (x.season != y.season) return x.season < y.season;
            return x.episodes.value(0) < y.episodes.value(0);
        }
        return time(a) > time(b);
    });
    return l;
}

int fitting(const QList<Verdict>& l, qint64* bytes)
{
    int n = 0;
    qint64 b = 0;
    for (const Verdict& v : l)
        if (v.fits()) {
            ++n;
            b += qMax<qint64>(0, v.item->entry.bytes);
        }
    if (bytes) *bytes = b;
    return n;
}

void turnOn(Rule& r, const Book& book, const Library& library, const QStringList& also, const QDateTime& now)
{
    r.passed.clear();
    r.also.clear();
    for (const Verdict& v : judge(book, r, library, now, true)) {
        if (!v.fits()) continue;
        if (also.contains(v.item->id())) r.also << v.item->id();
        else r.passed << v.item->read.keys();
    }
    r.on = true;
    r.changed = false;
    r.since = now;
}

void passFirst(Book& book, const QString& feed, const Library& library, const QDateTime& now)
{
    for (Rule& r : book.rules) {
        if (!r.on || (!r.feeds.isEmpty() && !r.feeds.contains(feed))) continue;
        for (const Verdict& v : judge(book, r, library, now, true))
            if (v.fits() && v.item->feed == feed && v.item->before)
                for (const QString& k : v.item->read.keys())
                    if (!r.passed.contains(k)) r.passed << k;
    }
}

Rule ruleLike(const Item& i, const QString& id)
{
    Rule r;
    r.id = id;
    r.name = i.read.title;
    r.lookFor = i.read.plain;
    if (i.read.quality >= 2160) r.qualities = {2160, 1080};
    else if (i.read.quality >= 720) r.qualities = {1080, 720};
    if (i.read.what == Read::Episodes || i.read.what == Read::Season) {
        r.which = Which::New;
        r.fromSeason = i.read.season;
        r.fromEpisode = qMax(1, i.read.episodes.value(0, 1));
    }
    for (const qint64 step : {500 * kMB, kGB, 2 * kGB, 3 * kGB, 5 * kGB, 10 * kGB, 20 * kGB, 50 * kGB}) {
        r.most = step;
        if (i.entry.bytes <= 0) r.most = 10 * kGB;
        if (i.entry.bytes <= 0 || step >= i.entry.bytes + i.entry.bytes / 3) break;
    }
    return r;
}

QStringList titlesOf(const Book& book, const QList<Rule>& rules)
{
    QStringList l;
    QSet<QString> have;
    const auto add = [&](const QString& title, const QString& plain) {
        if (plain.isEmpty() || have.contains(plain)) return;
        have.insert(plain);
        l << title;
    };
    for (const Rule& r : rules) {
        const QStringList any = alternatives(r.lookFor);
        const qsizetype before = l.size();
        for (const Item* i : book.items(&r)) {
            if (l.size() - before >= 25) break;
            if (nameFits(any, i->read.words)) add(i->read.title, i->read.plain);
        }
        if (l.size() == before)
            for (const QString& a : any) add(a, a);
    }
    return l;
}

// ---------------------------------------------------------------------------------------------------------------
// Words

QString ageText(const QDateTime& t, const QDateTime& now)
{
    if (!t.isValid()) return {};
    const qint64 s = t.secsTo(now);
    const auto of = [](qint64 n, const char* one, const char* many) { return fmt::countOf(n, q(one), q(many)); };
    if (s < 60) return QStringLiteral("just now");
    if (s < 3600) return of(s / 60, "minute", "minutes");
    if (s < 24 * 3600) return of(s / 3600, "hour", "hours");
    const qint64 d = s / (24 * 3600);
    if (d < 14) return of(d, "day", "days");
    if (d < 60) return of(d / 7, "week", "weeks");
    return d < 730 ? of(d / 30, "month", "months") : of(d / 365, "year", "years");
}

QString sinceText(const QDateTime& t, const QDateTime& now)
{
    const QDate day = t.toLocalTime().date(), today = now.toLocalTime().date();
    return day == today ? timeOf(t) : day.daysTo(today) == 1 ? QStringLiteral("yesterday") : dayText(day, today);
}

QString feedText(const Feed& f, const QDateTime& now)
{
    if (!f.problem.isEmpty()) return QStringLiteral("%1 since %2").arg(f.trouble.isEmpty() ? QStringLiteral("No answer") : f.trouble, sinceText(f.since.isValid() ? f.since : f.tried, now));
    if (!f.read.isValid()) return QStringLiteral("Not looked at yet");
    const auto n = std::count_if(f.items.cbegin(), f.items.cend(), [](const Item& i) { return !i.kept; });
    const QString age = ageText(f.read, now);
    return QStringLiteral("%1, %2").arg(fmt::countOf(n, q("entry"), q("entries")), age == q("just now") ? age : age + q(" ago"));
}

QString ruleText(const Book& book, const Rule& r, const QDateTime& now, bool shown)
{
    if (!r.on) return r.changed ? QStringLiteral("Off, it was changed") : shown ? QStringLiteral("Off, being tried") : QStringLiteral("Off");
    const QDate today = now.toLocalTime().date();
    int month = 0;
    QDateTime last;
    for (const Taken& t : book.taken) {
        if (t.rule != r.id || t.state != Taken::Added) continue;
        const QDate d = t.at.toLocalTime().date();
        month += d.year() == today.year() && d.month() == today.month();
        if (!last.isValid() || t.at > last) last = t.at;
    }
    if (month > 0) return QStringLiteral("On, %1 added this month").arg(fmt::count(month));
    return last.isValid() ? QStringLiteral("On, the last one came %1").arg(sinceText(last, now)) : QStringLiteral("On, nothing found yet");
}

QString cameText(const Taken& t, const QDateTime& now)
{
    if (t.state == Taken::Trying) return QStringLiteral("Being added");
    if (t.state == Taken::Failed) return QStringLiteral("It couldn't be added");
    const bool today = t.at.toLocalTime().date() == now.toLocalTime().date();
    return today ? QStringLiteral("Added today, %1").arg(timeOf(t.at)) : QStringLiteral("Added %1").arg(sinceText(t.at, now));
}

}  // namespace core::autodl
