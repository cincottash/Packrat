#include "MakeRoom.h"

#include "Duplicates.h"
#include "Format.h"
#include "Ssh.h"

#include <QJsonArray>
#include <QLatin1Char>
#include <QLatin1String>
#include <QRegularExpression>
#include <QRegularExpressionMatch>
#include <QSet>
#include <QUrl>

#include <algorithm>
#include <utility>

namespace core::room {

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }
constexpr qint64 kDaySeconds = 24 * 60 * 60;

QString trimmed(QString p)
{
    while (p.size() > 1 && p.endsWith(QLatin1Char('/'))) p.chop(1);
    return p;
}
bool isBelow(const QString& path, const QString& folder) { return path.size() > folder.size() + 1 && path.startsWith(folder) && path.at(folder.size()) == QLatin1Char('/'); }
QString nameOf(const QString& path) { return path.section(QLatin1Char('/'), -1); }

// The rows that nowCommand() and trashNowCommand() print for one path.
const char* const kLooks =
    "LC_ALL=C; export LC_ALL; printf 'NOW\\t%s\\n' \"$(date +%s)\"; k_n=0; "
    "k_is() { if [ -L \"$1\" ]; then printf '%s\\tl\\n' \"$k_n\"; "
    "elif [ -d \"$1\" ]; then k_d=$(find \"$1/\" \\( -type d ! \\( -readable -executable \\) -printf 'X 0 0 0\\n' -prune \\) -o -printf '%y %s %T@ %n\\n' 2>/dev/null | "
    "awk '$1 == \"X\" { x = 1; next } $1 != \"d\" { n++; s += $2; if ($4 > 1) t++ } int($3) > m { m = int($3) } END { printf \"%d %.0f %.0f %d %d\", n, s, m, x, t }'); "
    "printf '%s\\td\\t%s %s\\n' \"$k_n\" \"$k_d\" \"$(stat -c '%i %m' -- \"$1\")\"; "
    "elif [ -f \"$1\" ]; then printf '%s\\tf\\t1 %s\\n' \"$k_n\" \"$(stat -c '%s %Y 0 %h %i %m' -- \"$1\")\"; "
    "elif [ -e \"$1\" ]; then printf '%s\\to\\n' \"$k_n\"; else printf '%s\\t-\\n' \"$k_n\"; fi; k_n=$((k_n+1)); }; ";

QList<Now> rows(qsizetype paths, const QByteArray& output, qint64* clock)
{
    QList<Now> l(paths);
    *clock = 0;
    bool whole = false;
    for (const QByteArray& line : output.split('\n')) {
        const QList<QByteArray> t = line.split('\t');
        if (t.value(0) == "NOW") *clock = t.value(1).trimmed().toLongLong();
        if (line.trimmed() == "END") whole = true;
        bool number = false;
        const int i = t.value(0).toInt(&number);
        if (!number || i < 0 || i >= paths || t.value(1).size() != 1) continue;
        Now n;
        n.type = t.at(1).at(0);
        if (n.type == 'f' || n.type == 'd') {
            const QList<QByteArray> x = t.value(2).split(' ');
            if (x.size() < 7) continue;
            n.count = x.at(0).toInt();
            n.size = x.at(1).toLongLong();
            n.modified = x.at(2).toLongLong();
            n.closed = x.at(3) != "0";
            n.twins = n.type == 'f' ? qMax(0, x.at(4).toInt() - 1) : x.at(4).toInt();
            n.number = QString::fromLatin1(x.at(5));
            n.mount = QString::fromUtf8(x.mid(6).join(' '));
            if (n.number.isEmpty() || !n.mount.startsWith(QLatin1Char('/'))) continue;
        }
        l[i] = n;
    }
    if (!whole) *clock = 0;                       // the answer was cut off: nothing in it counts
    return l;
}

}  // namespace

const QList<Kind>& kinds()
{
    static const QList<Kind> all{Kind::LeftOver, Kind::Twice};
    return all;
}

QString key(Kind k)
{
    switch (k) {
    case Kind::LeftOver: return q("leftover");
    case Kind::Twice: return q("twice");
    }
    return {};
}

QString title(Kind k)
{
    switch (k) {
    case Kind::LeftOver: return q("Left-Over Files");
    case Kind::Twice: return q("Duplicates");
    }
    return {};
}

QString shortTitle(Kind k) { return k == Kind::LeftOver ? q("Left-Over") : title(k); }

// ---------------------------------------------------------------------------------------------------------------
// How something is on the server now

QString nowCommand(const QStringList& paths)
{
    QString all = QString::fromLatin1(kLooks);
    for (const QString& p : paths) all += QStringLiteral("k_is ") + shellQuote(p) + QStringLiteral("; ");
    return all + QStringLiteral("printf 'END\\n'");
}

QHash<QString, Now> parseNow(const QStringList& paths, const QByteArray& output, qint64* clock)
{
    QHash<QString, Now> out;
    const QList<Now> l = rows(paths.size(), output, clock);
    if (*clock <= 0) return out;
    for (qsizetype i = 0; i < paths.size(); ++i) out.insert(paths.at(i), l.at(i));
    return out;
}

// ---------------------------------------------------------------------------------------------------------------
// The guards

QString whyNever(const QString& path, const QStringList& folders, const QString& home)
{
    if (!check::isPlain(path) || path.endsWith(QLatin1Char('/')) || path.contains(QLatin1String("//"))) return q("Its name can't be sent to the server.");
    const QStringList parts = path.split(QLatin1Char('/'));
    if (parts.contains(QLatin1String("..")) || parts.contains(QLatin1String("."))) return q("Its name can't be sent to the server.");
    if (const QString why = remote::staysPut(path, home); !why.isEmpty()) return why;
    if (parts.contains(QLatin1String(".Trash")) || path.contains(QLatin1String("/.local/share/Trash")) || std::any_of(parts.cbegin(), parts.cend(), [](const QString& p) { return p.startsWith(QLatin1String(".Trash-")); }))
        return q("It is in the Trash already.");
    bool in = false;
    for (const QString& f : folders) {
        const QString top = trimmed(f);
        if (!top.startsWith(QLatin1Char('/')) || top.size() < 2) continue;
        if (path == top) return q("It is the folder of a library.");
        if (isBelow(top, path)) return q("The folder of a library is in it.");
        in = in || isBelow(path, top);
    }
    return in ? QString() : q("It isn't in a library or a download folder.");
}

QString inUse(const QString& path, const QList<Use>& uses)
{
    const QStringList parts = path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (const Use& u : uses) {
        const QString at = trimmed(u.path);
        if (at.startsWith(QLatin1Char('/')) && at.size() > 1 && (path == at || isBelow(path, at) || isBelow(at, path))) return u.why;
        if (!u.name.isEmpty() && parts.contains(u.name)) return u.why;
    }
    return {};
}

qint64 Offer::size() const
{
    qint64 all = 0;
    for (const Thing& t : things) all += t.size;
    return all;
}

int Offer::files() const
{
    int all = 0;
    for (const Thing& t : things) all += t.isDir ? t.count : 1;
    return all;
}

namespace {

// Is it still what the check saw, on the drive that is looked at, and does its going free anything?
QString asItWas(const Thing& t, const Input& in)
{
    if (in.clock <= 0 || !in.now.contains(t.path)) return q("It couldn't be looked at on the server.");
    const Now& n = in.now[t.path];
    if (n.type == '?') return q("It couldn't be looked at on the server.");
    if (n.type == '-') return q("It isn't there any more.");
    if (n.type != (t.isDir ? 'd' : 'f')) return q("It isn't what it was at the check.");
    if (n.closed) return q("Not everything in it can be read.");
    if (n.modified > in.clock - check::kFresh) return q("It changed a moment ago: something may still be writing it.");
    if (n.size != t.size || n.modified != t.modified || (t.isDir && n.count != t.count)) return q("It changed since the check.");
    if (n.twins > 0) return t.isDir ? q("Files in it have a second name on this drive (hard links), so nothing would be free.") : q("It has a second name on this drive (a hard link), so nothing would be free.");
    if (!in.drive.isEmpty() && n.mount != in.drive) return q("It is on another drive.");
    return {};
}

// The copy that is kept: there, whole, and a file of its own.
QString copyStays(const Step& s, const Input& in)
{
    if (s.stay.isEmpty()) return q("It isn't known which copy stays.");
    for (const QString& p : s.stay) {
        if (p == s.thing.path) return q("It is the copy that stays.");
        const Now n = in.now.value(p);
        if (n.type != 'f' || n.size <= 0) return q("The copy that would stay isn't there any more.");
        if (const Now own = in.now.value(s.thing.path); own.number == n.number && own.mount == n.mount) return q("It is the same file as the copy that would stay.");
    }
    return {};
}

// Left-over files are never a film: one that Jellyfin has, or a folder with one in it, isn't left over.
QString holdsFilm(const QString& path, const QList<check::FilmFiles>& films)
{
    for (const check::FilmFiles& f : films)
        for (const check::File& x : f.files)
            if (x.path == path || isBelow(x.path, path)) return QStringLiteral("%1 is in Jellyfin, so it isn't left over.").arg(f.title());
    return {};
}

Step stepOf(const Offer& o, const Thing& t) { return {t, o.kind, t.of.isEmpty() ? o.why : q("Goes with It"), o.name, o.stay, o.keeps}; }

}  // namespace

QString whyNot(const Step& s, const Input& in)
{
    if (!in.readOnly.isEmpty()) return in.readOnly;
    if (const QString why = whyNever(s.thing.path, in.folders, in.home); !why.isEmpty()) return why;
    if (const QString why = inUse(s.thing.path, in.uses); !why.isEmpty()) return why;
    if (s.kind == Kind::LeftOver)
        if (const QString why = holdsFilm(s.thing.path, in.films); !why.isEmpty()) return why;
    if (const QString why = asItWas(s.thing, in); !why.isEmpty()) return why;
    return s.kind == Kind::Twice ? copyStays(s, in) : QString();
}

// ---------------------------------------------------------------------------------------------------------------
// What can go

namespace {

QList<Offer> leftOver(const Input& in)
{
    QList<Offer> l;
    for (const check::Finding& f : in.findings) {
        if (f.kind != check::Kind::LeftOver || f.path.isEmpty() || f.size <= 0) continue;    // (an empty folder gives no room)
        Offer o;
        o.kind = Kind::LeftOver;
        o.id = key(o.kind) + QLatin1Char(':') + f.path;
        o.name = f.name;
        o.why = f.what;
        o.note = f.what;
        o.place = f.path.left(f.path.lastIndexOf(QLatin1Char('/')));
        o.when = f.modified > 0 ? QDateTime::fromSecsSinceEpoch(f.modified) : QDateTime();
        o.things << Thing{f.path, f.size, f.modified, f.isDir, f.count};
        o.cannot = f.cannot;
        l << o;
    }
    return l;
}

QList<Offer> twice(const Input& in)
{
    QHash<QString, check::File> known;
    for (const check::FilmFiles& f : in.films)
        for (const check::File& x : f.files) known.insert(x.path, x);
    for (const check::File& x : in.copies) known.insert(x.path, x);
    QHash<QString, QList<const check::File*>> beside;           // what lies in a folder of theirs, by folder
    for (const check::File& x : in.copies) beside[x.path.left(x.path.lastIndexOf(QLatin1Char('/')))] << &x;
    QList<Offer> l;
    for (const check::Finding& f : in.findings) {
        if (f.kind != check::Kind::Twice || f.versions.size() < 2) continue;
        const int keep = check::keepFirst(f.versions, check::Keep::Better);
        const QStringList names = check::versionNames(f.versions);
        const check::Version& stays = f.versions.at(keep);
        for (int i = 0; i < f.versions.size(); ++i) {
            const check::Version& v = f.versions.at(i);
            if (i == keep || v.paths.isEmpty()) continue;
            // Of a show only the episodes that the copy that stays has too.
            const check::Going g = v.isShow() ? check::goingOf(f, i, check::others(f, keep)) : check::Going{v.paths, stays.paths, {}, v.size};
            if (g.paths.isEmpty()) continue;
            const QString kept = v.isShow() ? check::copyPlace(f, keep) + QLatin1Char('/') + check::copyTitle(stays) : names.value(keep);
            Offer o;
            o.kind = Kind::Twice;
            o.id = key(o.kind) + QLatin1Char(':') + (v.isShow() ? v.folder : v.path());
            o.name = f.year > 0 ? QStringLiteral("%1 (%2)").arg(f.name).arg(f.year) : f.name;
            o.why = q("Second Copy");
            o.note = v.isShow() ? QStringLiteral("Keeps the copy in %1").arg(kept) : QStringLiteral("%1 goes, %2 stays").arg(names.value(i).startsWith(q("File ")) ? q("This one") : names.value(i), kept.startsWith(q("File ")) ? q("the other one") : kept);
            o.place = v.isShow() ? v.folder : v.path();
            o.keeps = v.isShow() ? QStringLiteral("%1: the copy in %2 stays").arg(o.name, kept) : QStringLiteral("%1: %2 stays, %3").arg(o.name, kept, stays.path());
            o.texts = v.isShow() ? check::textsLost(f, check::others(f, keep)) : 0;
            o.when = v.added;
            o.stay = g.stays;
            for (const QString& p : g.paths) {
                const auto x = known.constFind(p);
                if (x == known.constEnd()) o.cannot = q("Its size isn't known. A new Media Inspection finds it.");
                o.things << (x == known.constEnd() ? Thing{p, g.paths.size() == 1 ? g.size : 0, 0, false, 1} : Thing{p, x->size, x->modified, false, 1});
                // Its subtitles, its text and its picture go along: nothing else there needs them.
                if (v.isShow())
                    for (const QString& s : check::besideOf({p}, beside.value(p.left(p.lastIndexOf(QLatin1Char('/')))))) o.things << Thing{s, known[s].size, known[s].modified, false, 1, p};
            }
            l << o;
        }
    }
    return l;
}

}  // namespace

QStringList pathsOf(const check::Finding& f)
{
    if (f.kind != check::Kind::Twice) return {f.path};
    QStringList l;
    for (const check::Version& v : f.versions) l += v.paths;
    return l;
}

QList<check::Finding> listedAgain(QList<check::Finding> now, const QList<check::Finding>& before, const QSet<QString>& away, const QStringList& back)
{
    for (check::Finding f : before) {
        const QStringList its = pathsOf(f);
        if (std::none_of(its.cbegin(), its.cend(), [&back](const QString& p) { return back.contains(p); })) continue;
        if (f.kind == check::Kind::Twice) {
            if (!check::without(f, [&away](const QString& p) { return away.contains(p); })) continue;
        } else if (away.contains(f.path)) {
            continue;
        }
        const auto same = std::find_if(now.begin(), now.end(), [&f](const check::Finding& o) { return o.id == f.id; });
        if (same == now.end()) now << f;
        else *same = f;
    }
    return now;
}

QStringList toLookAt(const Input& in)
{
    QStringList l;
    QSet<QString> had;
    const auto add = [&](const QString& p) {
        if (!had.contains(p) && whyNever(p, in.folders, in.home).isEmpty()) {
            had.insert(p);
            l << p;
        }
    };
    for (const QList<Offer>& some : {leftOver(in), twice(in)})
        for (const Offer& o : some) {
            for (const Thing& t : o.things) add(t.path);
            for (const QString& p : o.stay) add(p);
        }
    return l;
}

Found find(const Input& in)
{
    Found r;
    QList<Offer> all = leftOver(in) + twice(in);
    for (Offer& o : all) {
        bool never = o.things.isEmpty(), other = false, gone = false;
        for (const Thing& t : std::as_const(o.things)) {
            if (!t.of.isEmpty()) continue;            // (a subtitle that can't go is no reason for its episode to stay)
            const Step s = stepOf(o, t);
            never = never || !whyNever(t.path, in.folders, in.home).isEmpty();
            if (in.clock > 0) {
                const Now n = in.now.value(t.path);
                gone = gone || n.type == '-';
                other = other || (!in.drive.isEmpty() && !n.mount.isEmpty() && n.mount != in.drive);
            }
            if (o.cannot.isEmpty()) o.cannot = whyNot(s, in);
        }
        if (never || other || gone) continue;     // never offered, on another drive, or gone since the check
        r.offers << o;
    }
    const auto place = [](Kind k) { return int(kinds().indexOf(k)); };
    std::stable_sort(r.offers.begin(), r.offers.end(), [&](const Offer& a, const Offer& b) { return a.kind != b.kind ? place(a.kind) < place(b.kind) : a.size() > b.size(); });
    return r;
}

qint64 Found::size(Kind k) const
{
    qint64 all = 0;
    for (const Offer& o : offers)
        if (o.kind == k && o.cannot.isEmpty()) all += o.size();
    return all;
}

int Found::count(Kind k) const { return int(std::count_if(offers.cbegin(), offers.cend(), [k](const Offer& o) { return o.kind == k && o.cannot.isEmpty(); })); }

// Of each path no more than two are kept: enough to say whether another one than the offer itself has it.
void Taken::note(Owners* to, const QString& path, const Offer& o)
{
    QList<Owner>& l = (*to)[path];
    if (l.size() < 2 && std::none_of(l.cbegin(), l.cend(), [&o](const Owner& x) { return x.id == o.id; })) l << Owner{o.id, o.kind};
}

const Taken::Owner* Taken::other(const Owners& in, const QString& path, const QString& id)
{
    const auto at = in.constFind(path);
    if (at == in.constEnd()) return nullptr;
    for (const Owner& x : *at)
        if (x.id != id) return &x;
    return nullptr;
}

void Taken::add(const Offer& o)
{
    const auto put = [&o](Owners* itself, Owners* around, const QString& path) {
        note(itself, path, o);
        for (qsizetype i = path.lastIndexOf(QLatin1Char('/')); i > 0; i = path.lastIndexOf(QLatin1Char('/'), i - 1)) note(around, path.left(i), o);
    };
    for (const Thing& t : o.things) put(&m_goes, &m_aroundGoes, t.path);
    for (const QString& p : o.stay) put(&m_stays, &m_aroundStays, p);
}

const Taken::Owner* Taken::meets(const Owners& itself, const Owners& around, const QString& path, const QString& id)
{
    if (const Owner* x = other(itself, path, id)) return x;
    if (const Owner* x = other(around, path, id)) return x;           // something in this folder
    for (qsizetype i = path.lastIndexOf(QLatin1Char('/')); i > 0; i = path.lastIndexOf(QLatin1Char('/'), i - 1))
        if (const Owner* x = other(itself, path.left(i), id)) return x;   // the folder around it
    return nullptr;
}

QString Taken::why(const Offer& o) const
{
    for (const Thing& t : o.things)
        if (const Owner* x = meets(m_goes, m_aroundGoes, t.path, o.id)) return QStringLiteral("It is chosen under %1 already.").arg(title(x->kind));
    for (const QString& p : o.stay)
        if (const Owner* x = meets(m_goes, m_aroundGoes, p, o.id)) return QStringLiteral("The copy that would stay is chosen under %1.").arg(title(x->kind));
    for (const Thing& t : o.things)
        if (const Owner* x = meets(m_stays, m_aroundStays, t.path, o.id)) return QStringLiteral("It is the copy that stays: the other one is chosen under %1.").arg(title(x->kind));
    return {};
}

QString clash(const Offer& o, const QList<Offer>& chosen)
{
    Taken t;
    for (const Offer& c : chosen) t.add(c);
    return t.why(o);
}

// ---------------------------------------------------------------------------------------------------------------
// What was confirmed

qint64 Plan::size() const
{
    qint64 all = 0;
    for (const Step& s : steps) all += s.thing.size;
    return all;
}

int Plan::files() const
{
    int all = 0;
    for (const Step& s : steps) all += s.thing.isDir ? s.thing.count : 1;
    return all;
}

bool Plan::holds(const QString& path) const { return std::any_of(steps.cbegin(), steps.cend(), [&path](const Step& s) { return s.thing.path == path; }); }

Plan plan(const QList<Offer>& chosen, const Input& in)
{
    Plan p;
    p.server = in.server;
    p.drive = in.drive;
    Taken before;
    for (const Offer& o : chosen) {
        // A film goes whole or not at all: half of one is of no use to anybody.
        QString why = !o.cannot.isEmpty() ? o.cannot : before.why(o);
        for (const Thing& t : o.things)
            if (why.isEmpty() && t.of.isEmpty()) why = whyNot(stepOf(o, t), in);
        for (const Thing& t : o.things) {
            if (!why.isEmpty()) p.left << qMakePair(t.path, why);
            else if (const QString own = t.of.isEmpty() ? QString() : whyNot(stepOf(o, t), in); !own.isEmpty()) p.left << qMakePair(t.path, own);
            else if (!p.holds(t.path)) p.steps << stepOf(o, t);
        }
        if (why.isEmpty()) before.add(o);
    }
    return p;
}

QStringList toLookAt(const QList<Step>& some)
{
    QStringList l;
    for (const Step& s : some)
        for (const QString& p : QStringList{s.thing.path, s.thing.of} + s.stay)
            if (!p.isEmpty() && !l.contains(p)) l << p;
    return l;
}

Round round(const Plan& confirmed, const QList<Step>& some, const Input& in)
{
    Round r;
    for (const Step& asked : some) {
        const QString& path = asked.thing.path;
        // What counts is how it stands in the confirmed list, not what somebody says of it now.
        const auto s = std::find_if(confirmed.steps.cbegin(), confirmed.steps.cend(), [&path](const Step& x) { return x.thing.path == path; });
        QString why = s == confirmed.steps.cend() ? q("It wasn't in the list.") : whyNot(*s, in);
        if (why.isEmpty())
            for (const QString& p : s->stay)
                if (confirmed.holds(p)) why = q("The copy that would stay is in the list too.");
        // A subtitle goes after its episode, or not at all.
        if (why.isEmpty() && !s->thing.of.isEmpty() && !r.going.contains(s->thing.of) && in.now.value(s->thing.of).type != '-') why = q("Its episode stays.");
        if (!why.isEmpty()) r.stayed << qMakePair(path, why);
        else if (!r.going.contains(path)) r.going << path;
    }
    return r;
}

QString moveCommand(const Plan& confirmed, const QStringList& going)
{
    QStringList l;
    for (const QString& p : going)
        if (confirmed.holds(p) && !l.contains(p)) l << p;
    return l.isEmpty() ? QString() : remote::trashCommand(l);
}

// ---------------------------------------------------------------------------------------------------------------
// What this page put into the Trash

QString Kept::path() const { return item.trashDir + QStringLiteral("/files/") + item.name; }

QDate Kept::due() const
{
    // The whole of the 7 days, also when it went there in the evening: the day after they are over at that time.
    return put.toLocalTime().date().addDays(kDays);
}

QJsonObject Kept::toJson() const
{
    return {{q("server"), server}, {q("drive"), drive}, {q("trash"), item.trashDir}, {q("name"), item.name}, {q("from"), item.originalPath}, {q("dir"), was.type == 'd'}, {q("size"), double(was.size)},
            {q("modified"), double(was.modified)}, {q("count"), was.count}, {q("number"), was.number}, {q("mount"), was.mount}, {q("note"), note}, {q("clock"), double(clock)}, {q("put"), put.toUTC().toString(Qt::ISODate)}, {q("why"), why}};
}

Kept Kept::fromJson(const QJsonObject& o)
{
    Kept k;
    k.server = o.value(q("server")).toString();
    k.drive = o.value(q("drive")).toString();
    k.item.trashDir = o.value(q("trash")).toString();
    k.item.name = o.value(q("name")).toString();
    k.item.originalPath = o.value(q("from")).toString();
    k.was.type = o.value(q("dir")).toBool() ? 'd' : 'f';
    k.item.isDir = k.was.type == 'd';
    k.was.size = k.item.bytes = qint64(o.value(q("size")).toDouble());
    k.was.modified = qint64(o.value(q("modified")).toDouble());
    k.was.count = o.value(q("count")).toInt();
    k.was.number = o.value(q("number")).toString();
    k.was.mount = o.value(q("mount")).toString();
    k.note = o.value(q("note")).toString();
    k.clock = qint64(o.value(q("clock")).toDouble());
    k.put = QDateTime::fromString(o.value(q("put")).toString(), Qt::ISODate).toLocalTime();
    k.item.deleted = k.put;
    k.why = o.value(q("why")).toString();
    return k;
}

QString trashNowCommand(const QList<remote::TrashItem>& items)
{
    QString all = QString::fromLatin1(kLooks) + QStringLiteral("k_note() { [ -f \"$1\" ] && [ ! -L \"$1\" ] && printf 'NOTE\\t%s\\t%s|%s\\n' \"$k_n\" "
                                                               "\"$(sed -n 's/^Path=//p' \"$1\" | head -n 1)\" \"$(sed -n 's/^DeletionDate=//p' \"$1\" | head -n 1)\"; }; ");
    for (const remote::TrashItem& i : items) {
        const QString look = QStringLiteral("k_note %1; k_is %2; ").arg(shellQuote(i.trashDir + QStringLiteral("/info/") + i.name + QStringLiteral(".trashinfo")), shellQuote(i.trashDir + QStringLiteral("/files/") + i.name));
        const QString top = trashTop(i.trashDir);
        // A drive that isn't there now (unplugged, not mounted): then nothing is said, rather than that the item is gone.
        if (top.isEmpty()) all += look;
        else all += QStringLiteral("if [ -d %1 ] || [ \"$(stat -c %m -- %2 2>/dev/null)\" = %2 ]; then %3else k_n=$((k_n+1)); fi; ").arg(shellQuote(i.trashDir + QStringLiteral("/files")), shellQuote(top), look);
    }
    return all + QStringLiteral("printf 'END\\n'");
}

QString trashTop(const QString& trashDir)
{
    static const QRegularExpression shape(q("^(/.*)?/\\.Trash(?:-\\d+|/\\d+)$"));
    const QRegularExpressionMatch m = shape.match(trashDir);
    if (!m.hasMatch()) return {};
    return m.captured(1).isEmpty() ? q("/") : m.captured(1);
}

bool isNoteOf(const QString& note, const remote::TrashItem& item)
{
    const QString from = QUrl::fromPercentEncoding(note.section(QLatin1Char('|'), 0, -2).toUtf8());
    if (from.isEmpty()) return false;
    if (from.startsWith(QLatin1Char('/'))) return from == item.originalPath;
    const QString top = trashTop(item.trashDir);
    return !top.isEmpty() && (top == QLatin1String("/") ? top : top + QLatin1Char('/')) + from == item.originalPath;
}

bool isSound(const Kept& k)
{
    const QString &dir = k.item.trashDir, &name = k.item.name, &from = k.item.originalPath;
    if (k.server.isEmpty() || !k.put.isValid() || name.isEmpty() || name.contains(QLatin1Char('/')) || name == QLatin1String(".") || name == QLatin1String("..")) return false;
    if (trashTop(dir).isEmpty() && !dir.endsWith(QLatin1String("/.local/share/Trash"))) return false;
    for (const QString& p : {dir, from})
        if (!check::isPlain(p) || p.split(QLatin1Char('/')).contains(QLatin1String(".."))) return false;
    return check::isPlain(QLatin1Char('/') + name);
}

QList<InTrash> parseTrashNow(const QList<remote::TrashItem>& items, const QByteArray& output, qint64* clock)
{
    QList<InTrash> l(items.size());
    const QList<Now> now = rows(items.size(), output, clock);
    if (*clock <= 0) return l;
    for (qsizetype i = 0; i < l.size(); ++i) l[i].now = now.at(i);
    for (const QByteArray& line : output.split('\n')) {
        const QList<QByteArray> t = line.split('\t');
        bool number = false;
        const int i = t.value(1).toInt(&number);
        if (t.value(0) == "NOTE" && number && i >= 0 && i < l.size() && t.size() == 3) l[i].note = QString::fromUtf8(t.at(2)).trimmed();
    }
    return l;
}

bool remember(Kept* k, const InTrash& seen, qint64 clock)
{
    if (clock <= 0 || (seen.now.type != 'f' && seen.now.type != 'd') || seen.now.number.isEmpty() || seen.note.size() < 3) return false;
    k->was = seen.now;
    k->note = seen.note;
    k->clock = clock;
    k->item.isDir = seen.now.type == 'd';
    k->item.bytes = seen.now.size;
    return true;
}

bool isDue(const Kept& k, const QDateTime& now) { return k.put.isValid() && k.put.addDays(kDays) <= now; }

LeftOut leftOut(const QList<Kept>& items, const QByteArray& trashNow, For what, const QDateTime& now)
{
    LeftOut r;
    QList<remote::TrashItem> asked;
    for (const Kept& k : items) asked << k.item;
    qint64 clock = 0;
    const QList<InTrash> seen = parseTrashNow(asked, trashNow, &clock);
    for (int i = 0; i < items.size(); ++i) {
        const Kept& k = items.at(i);
        const Now &a = k.was, &b = seen.at(i).now;
        QString why;
        if (clock <= 0 || b.type == '?') {
            why = q("The Trash couldn't be looked at.");
        } else if (b.type == '-') {
            why = q("It isn't in the Trash any more.");
            r.gone << i;
        } else if (k.note.isEmpty() || seen.at(i).note != k.note || a.type != b.type || a.number != b.number) {
            why = q("Something else has its place in the Trash now.");
            r.gone << i;
        } else if (b.closed || a.size != b.size || a.modified != b.modified || a.count != b.count) {
            why = b.closed ? q("It can't be looked into in the Trash.") : q("It was changed in the Trash. Only the Files page has it now.");
            if (!b.closed) r.gone << i;                            // (this page would never touch it again)
        } else if (what == For::Good && (!isDue(k, now) || clock - k.clock < kDays * kDaySeconds)) {
            why = QStringLiteral("It hasn't been in the Trash for %1 days yet.").arg(kDays);
        }
        if (!why.isEmpty()) r.why.insert(i, why);
    }
    return r;
}

QString emptyCommand(const QList<Kept>& confirmed, const QList<Kept>& going, const QDateTime& now)
{
    QList<remote::TrashItem> l;
    for (const Kept& k : going)
        if (confirmed.contains(k) && isDue(k, now)) l << k.item;
    return l.isEmpty() ? QString() : remote::deleteFromTrashCommand(l);
}

QString restoreCommand(const QList<Kept>& confirmed, const QList<Kept>& going)
{
    QList<remote::TrashItem> l;
    for (const Kept& k : going)
        if (confirmed.contains(k)) l << k.item;
    return l.isEmpty() ? QString() : remote::restoreCommand(l);
}

qint64 sizeOf(const QList<Kept>& l)
{
    qint64 all = 0;
    for (const Kept& k : l) all += k.was.size;
    return all;
}

int filesOf(const QList<Kept>& l)
{
    int all = 0;
    for (const Kept& k : l) all += k.was.type == 'd' ? k.was.count : 1;
    return all;
}

}  // namespace core::room
