#include "SyncPlan.h"

#include "Ssh.h"
#include "Unfinished.h"

#include <QCryptographicHash>
#include <QDir>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QStringDecoder>
#include <algorithm>

namespace core::sync {

namespace {

constexpr int MostPath = 259;                   // Windows' 260 with the zero at its end
constexpr int MostName = 255;                   // bytes, on every usual file system of a server
constexpr qint64 Near = 2;                      // seconds: FAT and exFAT keep only every second one

// The same for two names that Windows can't keep apart, or that look the same.
QString folded(const QString& path)
{
    return path.normalized(QString::NormalizationForm_C).toCaseFolded();
}

QString parentOf(const QString& path)
{
    const qsizetype at = path.lastIndexOf(QLatin1Char('/'));
    return at < 0 ? QString() : path.left(at);
}

QString nameOf(const QString& path)
{
    return path.mid(path.lastIndexOf(QLatin1Char('/')) + 1);
}

// What is left alone, by folded path: everything below it, too.
struct Blocked {
    QHash<QString, int> at;                     // -> its place in the plan's list
    int find(const QString& path) const
    {
        if (at.isEmpty()) return -1;
        for (QString p = folded(path); !p.isEmpty(); p = parentOf(p)) {
            const auto it = at.constFind(p);
            if (it != at.constEnd()) return *it;
        }
        return -1;
    }
};

// All folders of a side: those it names and those its files are in.
QSet<QString> foldersOf(const Listing& l)
{
    QSet<QString> all = l.folders;
    for (auto it = l.files.constBegin(); it != l.files.constEnd(); ++it)
        for (QString p = parentOf(it.key()); !p.isEmpty() && !all.contains(p); p = parentOf(p)) all.insert(p);
    return all;
}

Blocked leftAlone(const Listing& pc, const Listing& server, const State& last, const Rules& r, QList<Left>* left)
{
    Blocked b;
    const auto add = [&](Odd why, const QStringList& paths) {
        if (b.find(paths.first()) >= 0) return;             // inside something that's left alone already
        b.at.insert(folded(paths.first()), int(left->size()));
        left->append({why, paths, 0});
    };

    const QSet<QString> pcFolders = foldersOf(pc), serverFolders = foldersOf(server);
    QStringList all = QStringList(pcFolders.cbegin(), pcFolders.cend()) + QStringList(serverFolders.cbegin(), serverFolders.cend()) +
                      pc.files.keys() + server.files.keys() + pc.odd.keys() + server.odd.keys();
    all.sort();
    all.removeDuplicates();

    // One name in two spellings. The topmost one counts: below a folder with two spellings every path has two.
    QHash<QString, QStringList> spellings;
    for (const QString& p : std::as_const(all)) spellings[folded(p)].append(p);
    QStringList twice;
    for (auto it = spellings.constBegin(); it != spellings.constEnd(); ++it)
        if (it->size() > 1) twice.append(it.key());
    std::sort(twice.begin(), twice.end(), [](const QString& a, const QString& c) { return a.size() != c.size() ? a.size() < c.size() : a < c; });
    for (const QString& f : std::as_const(twice)) add(Odd::SameName, spellings.value(f));

    for (const Listing* l : {&pc, &server})
        for (auto it = l->odd.constBegin(); it != l->odd.constEnd(); ++it) add(it.value(), {it.key()});
    for (const QString& p : last.aside)
        if (pc.files.contains(p) || server.files.contains(p)) add(Odd::Aside, {p});

    for (const QString& p : std::as_const(all)) {           // sorted: a folder comes before what's in it
        const QString name = nameOf(p);
        if (r.windows && !windowsCanName(name)) add(Odd::WindowsName, {p});
        else if (name.toUtf8().size() > MostName) add(Odd::LongName, {p});
        else if ((pc.files.contains(p) && serverFolders.contains(p)) || (server.files.contains(p) && pcFolders.contains(p))) add(Odd::FileAndFolder, {p});
        else if (r.windows && r.pcRoot + 1 + p.size() > MostPath && (pc.files.contains(p) || server.files.contains(p))) add(Odd::LongPath, {p});
    }
    return b;
}

bool sameTimes(const File& p, const File& s, bool known)
{
    // Known on both sides and changed since: a second apart may be another version. New here: what another program
    // copied has the same time, as well as its drive can keep it.
    return p.size == s.size && qAbs(p.time - s.time) <= (known ? 0 : Near);
}

enum class Look { Same, Different, Unsure };                // Unsure: the same size, other times
Look compared(const QString& path, const File& p, const File& s, const std::optional<Known>& k, const State& last)
{
    if (k && k->pc == p && k->server == s) return Look::Same;
    if (const auto a = last.alike.constFind(path); a != last.alike.constEnd() && a->pc == p && a->server == s) return Look::Same;
    if (p.size != s.size) return Look::Different;
    return sameTimes(p, s, k.has_value()) ? Look::Same : Look::Unsure;
}

// The PC's time and the server's, by one clock.
qint64 serverTime(const Row& row, const Rules& r)
{
    return row.server->time - (qAbs(r.clock) > Near ? r.clock : 0);
}

bool sameAge(const Row& row, const Rules& r) { return qAbs(row.pc->time - serverTime(row, r)) <= Near; }

// The side with the older one of the two, whose name gets the date. As old as each other: the one that's copied to.
Side olderSide(const Row& row, const Rules& r)
{
    if (sameAge(row, r)) return r.direction == Direction::ToPc ? Side::Pc : Side::Server;
    return row.pc->time < serverTime(row, r) ? Side::Pc : Side::Server;
}

// Keep Both changes only the side that's copied to when the pair goes one way, so that one has to be the older.
bool canKeepBoth(const Row& row, const Rules& r)
{
    if (!row.pc || !row.server || row.dated.isEmpty()) return false;
    return r.direction == Direction::Both || olderSide(row, r) == (r.direction == Direction::ToPc ? Side::Pc : Side::Server);
}

// New files only: may this be done? A copy to where nothing is, and nothing else.
bool onlyAdds(const Row& row, Do d)
{
    return d == Do::Skip || (d == Do::ToServer && row.pc && !row.server) || (d == Do::ToPc && row.server && !row.pc);
}

std::optional<Known> knownOf(const State& s, const QString& path)
{
    const auto it = s.files.constFind(path);
    return it == s.files.constEnd() ? std::nullopt : std::optional<Known>(*it);
}

}  // namespace

QStringList toCheck(const Listing& pc, const Listing& server, const State& last, const Rules& r)
{
    QList<Left> left;
    const Blocked blocked = leftAlone(pc, server, last, r, &left);
    QStringList out;
    for (auto it = pc.files.constBegin(); it != pc.files.constEnd(); ++it) {
        const auto s = server.files.constFind(it.key());
        if (s == server.files.constEnd() || compared(it.key(), *it, *s, knownOf(last, it.key()), last) != Look::Unsure) continue;
        if (blocked.find(it.key()) < 0) out.append(it.key());
    }
    return out;
}

Plan plan(const Listing& pc, const Listing& server, const State& last, const Rules& r, const QSet<QString>& sameInside)
{
    Plan out;
    const Blocked blocked = leftAlone(pc, server, last, r, &out.left);

    QSet<QString> taken;                                    // names a dated file can't have
    for (const Listing* l : {&pc, &server}) {
        for (auto it = l->files.constBegin(); it != l->files.constEnd(); ++it) taken.insert(folded(it.key()));
        for (const QString& f : l->folders) taken.insert(folded(f));
        for (auto it = l->odd.constBegin(); it != l->odd.constEnd(); ++it) taken.insert(folded(it.key()));
    }

    // What was left alone stays remembered: once it can be compared again, it isn't new.
    for (auto it = last.files.constBegin(); it != last.files.constEnd(); ++it)
        if (blocked.find(it.key()) >= 0) out.known.insert(it.key(), *it);

    QStringList paths = pc.files.keys();
    for (auto it = server.files.constBegin(); it != server.files.constEnd(); ++it)
        if (!pc.files.contains(it.key())) paths.append(it.key());
    QSet<QString> counted;
    for (const QString& path : std::as_const(paths)) {
        if (const int at = blocked.find(path); at >= 0) {
            if (!counted.contains(folded(path))) ++out.left[at].files;
            counted.insert(folded(path));
            continue;
        }
        ++out.files;
        Row row;
        row.path = path;
        if (const auto p = pc.files.constFind(path); p != pc.files.constEnd()) row.pc = *p;
        if (const auto s = server.files.constFind(path); s != server.files.constEnd()) row.server = *s;
        row.known = knownOf(last, path);
        const auto& k = row.known;
        const bool pcChanged = k && (!row.pc || !(*row.pc == k->pc));
        const bool serverChanged = k && (!row.server || !(*row.server == k->server));

        if (row.pc && row.server) {
            const Look l = compared(path, *row.pc, *row.server, k, last);
            if (l == Look::Same || (l == Look::Unsure && sameInside.contains(path))) {
                out.same.insert(path, {*row.pc, *row.server});
                continue;
            }
            row.group = k && pcChanged != serverChanged ? Group::OneSide : Group::BothSides;
            const qint64 older = qMin(row.pc->time, serverTime(row, r));
            for (int n = 1; n < 1000; ++n) {
                const QString d = datedPath(path, QDateTime::fromSecsSinceEpoch(older), n);
                if (taken.contains(folded(d))) continue;
                if (nameOf(d).toUtf8().size() > MostName || (r.windows && r.pcRoot + 1 + d.size() > MostPath)) break;
                row.dated = d;
                break;
            }
            if (row.group == Group::BothSides && !row.dated.isEmpty()) taken.insert(folded(row.dated));
        } else if (!k) {
            row.group = row.pc ? Group::NewOnPc : Group::NewOnServer;
        } else {
            // Gone on one side. When the other one changed since, that change would be lost with it: both changed.
            // (New files only: there is nothing to lose, and so nothing to choose.)
            row.group = (row.pc ? pcChanged : serverChanged) && !r.newOnly ? Group::BothSides : Group::Deleted;
        }
        if (k) out.known.insert(path, *k);
        row.action = decide(row, r);
        out.rows.append(row);
    }
    std::sort(out.rows.begin(), out.rows.end(), [](const Row& a, const Row& b) {
        if (a.group != b.group) return a.group < b.group;
        const int c = QString::compare(a.path, b.path, Qt::CaseInsensitive);
        return c != 0 ? c < 0 : a.path < b.path;
    });
    return out;
}

Do decide(const Row& row, const Rules& r)
{
    const bool toServer = r.direction != Direction::ToPc, toPc = r.direction != Direction::ToServer;
    const Do up = toServer ? Do::ToServer : Do::Skip, down = toPc ? Do::ToPc : Do::Skip;
    if (r.newOnly) {
        // One that's on a single side is new to the other, unless it was there and was cleared: then it stays cleared. (One
        // way, what is missing on the side that's copied to is copied again, as with the other rules.)
        if (row.pc && row.server) return Do::Skip;
        if (r.direction == Direction::Both && row.known) return Do::Skip;
        return row.pc ? up : down;
    }
    switch (row.group) {
    case Group::NewOnPc: return up;
    case Group::NewOnServer: return down;
    case Group::OneSide:
        return row.pc && row.known && !(*row.pc == row.known->pc) ? up : down;
    case Group::Deleted:
        // One way: a file missing where it's copied to is copied there again. Missing where it comes from, it was deleted.
        if (row.pc) {
            if (r.direction == Direction::ToServer) return Do::ToServer;
            return r.deletions == Deletions::Trash ? Do::TrashPc : Do::Skip;
        }
        if (r.direction == Direction::ToPc) return Do::ToPc;
        return r.deletions == Deletions::Trash ? Do::TrashServer : Do::Skip;
    case Group::BothSides: break;
    }

    // Changed on both sides; "deleted" is one way to change. Then the one that's left comes back, whatever the rule.
    if (!row.pc || !row.server) {
        const Do back = row.pc ? up : down;
        return back != Do::Skip && r.conflict == Conflict::Ask ? Do::Ask : back;
    }
    if (r.conflict == Conflict::Ask) return Do::Ask;
    if (r.conflict == Conflict::Newer) return sameAge(row, r) ? Do::Ask : olderSide(row, r) == Side::Server ? up : down;
    if (row.dated.isEmpty()) return Do::Ask;
    return canKeepBoth(row, r) ? Do::KeepBoth : Do::Skip;   // Skip: each side keeps its own, and neither is lost
}

QList<Do> choices(const Row& row, const Rules& r)
{
    const bool toServer = r.direction != Direction::ToPc, toPc = r.direction != Direction::ToServer;
    QList<Do> out;
    if (r.newOnly) {
        for (const Do d : {Do::ToServer, Do::ToPc})
            if (onlyAdds(row, d) && (d == Do::ToServer ? toServer : toPc)) out.append(d);
        out.append(Do::Skip);
        return out;
    }
    if (row.pc && toServer) out.append(Do::ToServer);
    if (row.server && toPc) out.append(Do::ToPc);
    if (row.pc && row.server) {
        if (canKeepBoth(row, r)) out.append(Do::KeepBoth);
    } else if (r.deletions == Deletions::Trash && row.known) {
        if (row.server && toServer) out.append(Do::TrashServer);
        if (row.pc && toPc) out.append(Do::TrashPc);
    }
    out.append(Do::Skip);
    return out;
}

QList<Step> steps(const Row& row, Do action, const Rules& r)
{
    if (r.newOnly && !onlyAdds(row, action)) return {};     // whoever asks for it
    switch (action) {
    case Do::Skip:
    case Do::Ask: return {};
    case Do::ToServer:
        if (!row.pc) return {};
        return {{Step::Copy, Side::Server, row.path, {}, row.server.has_value()}};
    case Do::ToPc:
        if (!row.server) return {};
        return {{Step::Copy, Side::Pc, row.path, {}, row.pc.has_value()}};
    case Do::TrashServer:
        if (!row.server) return {};
        return {{Step::Trash, Side::Server, row.path, {}, false}};
    case Do::TrashPc:
        if (!row.pc) return {};
        return {{Step::Trash, Side::Pc, row.path, {}, false}};
    case Do::KeepBoth: break;
    }
    if (!canKeepBoth(row, r)) return {};
    const Side older = olderSide(row, r);
    QList<Step> out{{Step::Rename, older, row.path, row.dated, false}};
    if (r.direction == Direction::Both) out.append({Step::Copy, other(older), row.dated, {}, false});
    out.append({Step::Copy, older, row.path, {}, false});
    return out;
}

State after(const Plan& p, const QMap<QString, std::optional<Known>>& done, const QDateTime& when)
{
    State s;
    s.files = p.same;
    s.files.insert(p.known);
    for (auto it = done.constBegin(); it != done.constEnd(); ++it) {
        if (*it) s.files.insert(it.key(), **it);
        else s.files.remove(it.key());
    }
    s.when = when;
    return s;
}

void Totals::add(const Row& row, Do action, const Rules& r)
{
    switch (action) {
    case Do::Skip: return;
    case Do::Ask: ++ask; return;
    case Do::ToServer:
        if (!row.pc) return;
        ++toServer;
        bytesToServer += row.pc->size;
        if (row.server) ++replaced;
        break;
    case Do::ToPc:
        if (!row.server) return;
        ++toPc;
        bytesToPc += row.server->size;
        if (row.pc) ++replaced;
        break;
    case Do::KeepBoth:
        if (!row.pc || !row.server) return;
        // The older one goes one way, the newer one the other. (One way: only the newer one is copied.)
        if (r.direction != Direction::ToPc) ++toServer, bytesToServer += row.pc->size;
        if (r.direction != Direction::ToServer) ++toPc, bytesToPc += row.server->size;
        break;
    case Do::TrashServer:
    case Do::TrashPc: ++deleted; break;
    }
    ++all;
}

Totals totals(const Plan& p, const Rules& r)
{
    Totals t;
    for (const Row& row : p.rows) t.add(row, row.action, r);
    return t;
}

std::optional<Side> suddenlyEmpty(const Listing& pc, const Listing& server, const State& last, const Rules& r)
{
    if (last.files.isEmpty()) return {};
    if (pc.files.isEmpty() && !(r.newOnly && r.direction == Direction::ToServer)) return Side::Pc;
    if (server.files.isEmpty() && !(r.newOnly && r.direction == Direction::ToPc)) return Side::Server;
    return {};
}

bool tooManyForUnwatched(const Totals& t, int filesInFolder)
{
    return t.trashed() > MostUnwatched || t.trashed() * 10 > qMax(filesInFolder, 10);
}

std::optional<Overlap> overlap(const Folders& one, const QList<Folders>& all, bool windows)
{
    const auto clean = [](QString p, bool pc, bool fold) {
        p = QDir::cleanPath(pc ? QDir::fromNativeSeparators(p.trimmed()) : p.trimmed());
        if (fold) p = folded(p);
        return p.endsWith(QLatin1Char('/')) ? p : p + QLatin1Char('/');
    };
    const auto touch = [](const QString& a, const QString& b) { return a.startsWith(b) || b.startsWith(a); };
    for (const Folders& f : all) {
        if (f.id == one.id) continue;
        if (!one.pc.trimmed().isEmpty() && !f.pc.trimmed().isEmpty() && touch(clean(one.pc, true, windows), clean(f.pc, true, windows)))
            return Overlap{f.name, Side::Pc, f.pc};
        if (one.server == f.server && !one.serverFolder.trimmed().isEmpty() && !f.serverFolder.trimmed().isEmpty() &&
            touch(clean(one.serverFolder, false, false), clean(f.serverFolder, false, false)))
            return Overlap{f.name, Side::Server, f.serverFolder};
    }
    return {};
}

bool isSkipped(const QString& name, bool folder)
{
    const QString n = name.toLower();
    if (folder)
        return n == QLatin1String(".trash") || n.startsWith(QLatin1String(".trash-")) || n.startsWith(QLatin1String(".packrat-")) ||
               n == QLatin1String("$recycle.bin") || n == QLatin1String("system volume information") || n == QLatin1String("lost+found") ||
               n == QLatin1String("@eadir") || n == QLatin1String("#recycle");
    if (n == QLatin1String("thumbs.db") || n == QLatin1String("ehthumbs.db") || n == QLatin1String("desktop.ini") || n == QLatin1String(".ds_store")) return true;
    if (n.endsWith(QLatin1String(".tmp")) || n.endsWith(QLatin1String(".temp")) || n.endsWith(QLatin1String(".yta-part")) || n.endsWith(QLatin1String(".part"))) return true;
    if (isOurHalf(name)) return true;
    if (n.startsWith(QLatin1String("~$")) || n.startsWith(QLatin1String(".~lock.")) || n.startsWith(QLatin1String(".nfs0")) || n.startsWith(QLatin1String(".fuse_hidden"))) return true;
    return !half::finishedName(name).isEmpty();
}

static const QString halfStart = QStringLiteral(".packrat-");

QString halfName(const QString& path)
{
    return halfStart + QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha256).toHex().left(12));
}

bool isOurHalf(const QString& name)
{
    // Exactly what copying makes of halfName(): ".packrat-<12>.<8>.yta-part" on the server, ".packrat-<12>.<8>.part" here.
    static const QRegularExpression form(QStringLiteral("^\\.packrat-[0-9a-f]{12}(\\.[0-9a-f]{8}\\.(yta-)?part)?$"));
    return form.match(name).hasMatch();
}

bool windowsCanName(const QString& name)
{
    if (name.isEmpty() || name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' '))) return false;
    for (const QChar c : name)
        if (c.unicode() < 32 || QStringLiteral("<>:\"|?*\\/").contains(c)) return false;
    static const QSet<QString> devices = [] {
        QSet<QString> s{QStringLiteral("CON"), QStringLiteral("PRN"), QStringLiteral("AUX"), QStringLiteral("NUL")};
        for (int i = 1; i <= 9; ++i) s << QStringLiteral("COM%1").arg(i) << QStringLiteral("LPT%1").arg(i);
        return s;
    }();
    return !devices.contains(name.section(QLatin1Char('.'), 0, 0).trimmed().toUpper());
}

QString datedPath(const QString& path, const QDateTime& when, int number)
{
    const QString name = nameOf(path);
    qsizetype dot = name.lastIndexOf(QLatin1Char('.'));
    if (dot <= 0) dot = name.size();                        // ".nomedia" has no ending
    QString date = when.toString(QStringLiteral("yyyy-MM-dd"));
    if (number > 1) date += QLatin1Char(' ') + QString::number(number);
    return path.left(path.size() - name.size()) + name.left(dot) + QStringLiteral(" (%1)").arg(date) + name.mid(dot);
}

QByteArray toJson(const State& s, const Folders& of)
{
    const auto list = [](const QMap<QString, Known>& from) {
        QJsonObject o;
        for (auto it = from.constBegin(); it != from.constEnd(); ++it)
            o.insert(it.key(), QJsonArray{it->pc.size, it->pc.time, it->server.size, it->server.time});
        return o;
    };
    return QJsonDocument(QJsonObject{{QStringLiteral("version"), 1},
                                     {QStringLiteral("pc"), of.pc},
                                     {QStringLiteral("server"), of.server},
                                     {QStringLiteral("serverFolder"), of.serverFolder},
                                     {QStringLiteral("when"), s.when.isValid() ? s.when.toUTC().toString(Qt::ISODate) : QString()},
                                     {QStringLiteral("mount"), s.serverMount},
                                     {QStringLiteral("pcMount"), s.pcMount},
                                     {QStringLiteral("drives"), QJsonArray::fromStringList(s.serverDrives)},
                                     {QStringLiteral("aside"), QJsonArray::fromStringList(s.aside)},
                                     {QStringLiteral("alike"), list(s.alike)},
                                     {QStringLiteral("files"), list(s.files)}})
        .toJson(QJsonDocument::Compact);
}

State fromJson(const QByteArray& data, const Folders& of)
{
    const QJsonObject o = QJsonDocument::fromJson(data).object();
    if (o.value(QStringLiteral("version")).toInt() != 1 || o.value(QStringLiteral("pc")).toString() != of.pc ||
        o.value(QStringLiteral("server")).toString() != of.server || o.value(QStringLiteral("serverFolder")).toString() != of.serverFolder)
        return {};
    State s;
    s.when = QDateTime::fromString(o.value(QStringLiteral("when")).toString(), Qt::ISODate);
    s.serverMount = o.value(QStringLiteral("mount")).toString();
    s.pcMount = o.value(QStringLiteral("pcMount")).toString();
    for (const QJsonValue& v : o.value(QStringLiteral("drives")).toArray()) s.serverDrives << v.toString();
    for (const QJsonValue& v : o.value(QStringLiteral("aside")).toArray()) s.aside << v.toString();
    const auto list = [&o](const QString& key, QMap<QString, Known>* to) {
        const QJsonObject from = o.value(key).toObject();
        for (auto it = from.constBegin(); it != from.constEnd(); ++it) {
            const QJsonArray a = it.value().toArray();
            if (a.size() != 4) return false;
            to->insert(it.key(), {{a.at(0).toInteger(), a.at(1).toInteger()}, {a.at(2).toInteger(), a.at(3).toInteger()}});
        }
        return true;
    };
    // A file cut short or changed by hand: rather nothing than half. (Without a sync nothing is remembered as the same.)
    if (!list(QStringLiteral("files"), &s.files) || !list(QStringLiteral("alike"), &s.alike)) return {};
    if (!s.when.isValid()) s.files.clear();
    return s;
}

QString drivesCommand()
{
    return QStringLiteral(
        "k_p=$(pwd -P); k_p=${k_p%/}; awk '{ m = $2; gsub(/\\\\040/, \" \", m); gsub(/\\\\011/, \"\\t\", m); gsub(/\\\\134/, \"\\\\\\\\\", m); print m }' /proc/self/mounts 2>/dev/null | "
        "while IFS= read -r m; do case \"$m\" in \"$k_p\"/?*) printf 'D%s\\0' \"${m#\"$k_p\"/}\";; esac; done; ");
}

void missDrives(ServerListing* now, State* last)
{
    const auto below = [](const QString& path, const QString& folder) { return path.startsWith(folder + QLatin1Char('/')); };
    QStringList known = now->drives;
    for (const QString& d : std::as_const(last->serverDrives)) {
        if (known.contains(d) || std::none_of(last->files.keyBegin(), last->files.keyEnd(), [&](const QString& f) { return below(f, d); })) continue;
        known << d;
        now->list.odd.insert(d, Odd::NoDrive);
    }
    last->serverDrives = known;
}

QString listCommand(const QString& folder)
{
    // T: its clock. M: the drive. D: a drive in it. Then a line for each thing (c: a folder that can't be looked into), and E when it came
    // to its end: without that one, or with another number than 0, files are missing from the list.
    return QStringLiteral(
               "if ! [ -d %1 ]; then printf 'N\\0'; exit 0; fi; cd -- %1 || exit 1; "
               "printf 'T%s\\0' \"$(date +%s)\"; printf 'M%s\\0' \"$(stat -c %m . 2>/dev/null)\"; %2"
               "LC_ALL=C find . -ignore_readdir_race -mindepth 1 "
               "\\( -type d \\( -name '.Trash-*' -o -name '.packrat-*' -o -name 'lost+found' -o -name '@eaDir' -o -name '#recycle' \\) -prune \\) "
               "-o \\( -type d \\( ! -readable -o ! -executable \\) -printf 'c\\t0\\t0\\t%P\\0' -prune \\) "
               "-o -printf '%y\\t%s\\t%T@\\t%P\\0'; printf 'E%s\\0' \"$?\"")
        .replace(QLatin1String("%2"), drivesCommand())
        .replace(QLatin1String("%1"), shellQuote(folder));
}

ServerListing parseList(const QByteArray& out)
{
    ServerListing r;
    bool ended = false;
    for (qsizetype from = 0; from < out.size();) {
        const qsizetype to = out.indexOf('\0', from);
        if (to < 0) break;                                  // cut off in the middle of a name
        const QByteArrayView line = QByteArrayView(out).sliced(from, to - from);
        from = to + 1;
        if (line == "N") {
            r.missing = true;
            return r;
        }
        const qsizetype a = line.indexOf('\t'), b = a < 0 ? -1 : line.indexOf('\t', a + 1), c = b < 0 ? -1 : line.indexOf('\t', b + 1);
        if (c < 0) {
            if (line.startsWith('T')) r.clock = line.sliced(1).trimmed().toLongLong();
            else if (line.startsWith('M')) r.mount = QString::fromUtf8(line.sliced(1)).trimmed();
            else if (line.startsWith('D')) r.drives << QString::fromUtf8(line.sliced(1));
            else if (line.startsWith('E')) ended = line.sliced(1).trimmed() == "0";
            continue;
        }
        QStringDecoder text(QStringDecoder::Utf8);
        const QString path = text.decode(line.sliced(c + 1));
        const char kind = line.isEmpty() ? '?' : line.front();
        const QString name = nameOf(path);
        const QByteArrayView time = line.sliced(b + 1, c - b - 1);
        const qsizetype dot = time.indexOf('.');
        const File file{line.sliced(a + 1, b - a - 1).toLongLong(), (dot < 0 ? time : time.first(dot)).toLongLong()};
        if (kind == 'f' && isOurHalf(name)) r.list.halves.insert(path, file);
        // Inside a folder that's never synced ("$RECYCLE.BIN/...").
        bool inside = false;
        for (qsizetype slash = path.indexOf(QLatin1Char('/')), start = 0; slash >= 0 && !inside; start = slash + 1, slash = path.indexOf(QLatin1Char('/'), start))
            inside = isSkipped(path.mid(start, slash - start), true);
        if (inside || isSkipped(name, kind == 'd' || kind == 'c')) continue;
        if (text.hasError() || path.contains(QChar(QChar::ReplacementCharacter))) {
            r.list.odd.insert(path, Odd::BadLetters);
            continue;
        }
        if (kind == 'd') r.list.folders.insert(path);
        else if (kind == 'c') r.list.odd.insert(path, Odd::Closed);
        else if (kind == 'l') r.list.odd.insert(path, Odd::Link);
        else if (kind != 'f') r.list.odd.insert(path, Odd::Special);
        else r.list.files.insert(path, file);
    }
    r.ok = ended;
    return r;
}

}  // namespace core::sync
