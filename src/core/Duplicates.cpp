#include "Duplicates.h"

#include "Format.h"

#include <QMap>

#include <algorithm>
#include <map>

namespace core::check {

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }
QString nameOf(const QString& path) { return path.section(QLatin1Char('/'), -1); }
QString parentOf(const QString& path) { return path.left(path.lastIndexOf(QLatin1Char('/'))); }
bool isBelow(const QString& path, const QString& folder) { return path.size() > folder.size() + 1 && path.startsWith(folder) && path.at(folder.size()) == QLatin1Char('/'); }
int numberOf(int season, int episode) { return season * 100000 + episode; }

// Every number of an episode that some of these copies have, and the files that hold it.
QHash<int, QStringList> held(const Finding& f, const std::function<bool(int)>& which)
{
    QHash<int, QStringList> out;
    for (int i = 0; i < f.versions.size(); ++i)
        if (which(i))
            for (const Episode& e : f.versions.at(i).episodes)
                for (int n = e.first; n <= e.last; ++n) out[numberOf(e.season, n)] << e.path;
    return out;
}
bool covered(const Episode& e, const QHash<int, QStringList>& by)
{
    for (int n = e.first; n <= e.last; ++n)
        if (!by.contains(numberOf(e.season, n))) return false;
    return true;
}

}  // namespace

bool isShow(const Finding& f) { return f.kind == Kind::Twice && !f.versions.isEmpty() && f.versions.first().isShow(); }

QSet<int> others(const Finding& f, int keep)
{
    QSet<int> l;
    for (int i = 0; i < f.versions.size(); ++i)
        if (i != keep) l.insert(i);
    return l;
}

// ---------------------------------------------------------------------------------------------------------------
// In words

QString copyTitle(const Version& v)
{
    if (v.isShow()) return nameOf(v.folder);
    return bareName(nameOf(v.path()));
}

QString copyPlace(const Finding& f, int copy)
{
    const Version& v = f.versions.at(copy);
    if (v.isShow()) return parentOf(v.folder);
    const QString in = parentOf(v.path());
    // All of them in the film's own folder: the library's folder says enough.
    const bool together = std::all_of(f.versions.cbegin(), f.versions.cend(), [&in](const Version& o) { return parentOf(o.path()) == in; });
    return together && !f.root.isEmpty() && isBelow(in, f.root) ? f.root : in;
}

QString seasonsText(QList<int> n)
{
    std::sort(n.begin(), n.end());
    n.erase(std::unique(n.begin(), n.end()), n.end());
    const bool specials = n.removeAll(0) > 0;
    QStringList parts;
    for (qsizetype i = 0; i < n.size();) {
        qsizetype k = i;
        while (k + 1 < n.size() && n.at(k + 1) == n.at(k) + 1) ++k;
        parts << (k == i ? QString::number(n.at(i)) : k == i + 1 ? QStringLiteral("%1, %2").arg(n.at(i)).arg(n.at(k)) : QStringLiteral("%1-%2").arg(n.at(i)).arg(n.at(k)));
        i = k + 1;
    }
    const QString seasons = parts.isEmpty() ? QString() : q(parts.size() > 1 || parts.first().contains(QLatin1Char('-')) || parts.first().contains(QLatin1Char(',')) ? "Seasons " : "Season ") + parts.join(q(", "));
    return !specials ? seasons : seasons.isEmpty() ? q("Specials") : seasons + q(" and Specials");
}

QString copyText(const Version& v)
{
    if (v.isShow()) {
        QList<int> seasons;
        for (const Episode& e : v.episodes) seasons << e.season;
        return seasonsText(seasons);
    }
    QStringList l{versionText(v)};
    if (const jelly::Stream* s = v.video(); s && !s->codec.isEmpty()) l << pictureCodec(*s, v.container);
    l.removeAll(QString());
    return l.isEmpty() ? v.container.toUpper() : l.join(q(", "));
}

QString episodesText(const QList<Episode>& l)
{
    QMap<int, QList<int>> seasons;
    for (const Episode& e : l)
        for (int n = e.first; n <= e.last; ++n)
            if (!seasons[e.season].contains(n)) seasons[e.season] << n;
    QStringList lines;
    for (auto i = seasons.cbegin(); i != seasons.cend(); ++i)
        lines << QStringLiteral("%1: %2 %3").arg(i.key() == 0 ? q("Specials") : QStringLiteral("Season %1").arg(i.key()), i.value().size() == 1 ? q("episode") : q("episodes"), numbersText(i.value()));
    return lines.join(QLatin1Char('\n'));
}

Finding copyRow(const Finding& f, int copy)
{
    const Version& v = f.versions.at(copy);
    Finding r;
    r.kind = Kind::Twice;
    r.path = v.isShow() ? v.folder : v.path();
    r.id = f.id + QLatin1Char('\n') + r.path;
    r.name = copyTitle(v);
    r.folder = copyPlace(f, copy);
    r.root = f.root;
    r.what = copyText(v);
    r.missing = onlyText(f, copy);
    r.cannot = f.cannot;
    r.why = v.isShow() && !r.missing.isEmpty() ? q("Only in this one:\n") + episodesText(onlyIn(f, copy)) : QString();
    r.isDir = v.isShow();
    r.size = v.size;
    r.modified = v.added.isValid() ? v.added.toSecsSinceEpoch() : 0;
    r.count = int(qMax(qsizetype(1), v.episodes.size()));
    r.item = v.item;
    r.itemType = v.item.isEmpty() ? QString() : v.isShow() ? q("Series") : q("Movie");
    return r;
}

// ---------------------------------------------------------------------------------------------------------------
// What goes

Going goingOf(const Finding& f, int copy, const QSet<int>& away)
{
    Going g;
    if (copy < 0 || copy >= f.versions.size() || !away.contains(copy)) return g;
    const auto stays = [&away](int i) { return !away.contains(i); };
    const Version& v = f.versions.at(copy);
    if (!v.isShow()) {
        for (int i = 0; i < f.versions.size() && g.stays.isEmpty(); ++i)
            if (stays(i)) g.stays = f.versions.at(i).paths;        // (none: that one isn't there any more)
        if (g.stays.isEmpty()) return g;                       // one of them always stays
        g.paths = v.paths;
        g.size = v.size;
        return g;
    }
    const QHash<int, QStringList> by = held(f, stays);
    QSet<QString> had;
    for (const Episode& e : v.episodes) {
        if (!covered(e, by)) {
            g.only << e;
            continue;
        }
        if (e.linked) continue;                                // the same file: its going frees nothing
        g.paths << e.path;
        g.size += e.size;
        for (int n = e.first; n <= e.last; ++n)
            for (const QString& p : by.value(numberOf(e.season, n)))
                if (!had.contains(p)) {
                    had.insert(p);
                    g.stays << p;
                }
    }
    return g;
}

QList<Episode> onlyIn(const Finding& f, int copy)
{
    QList<Episode> l;
    if (!isShow(f) || copy < 0 || copy >= f.versions.size()) return l;
    const QHash<int, QStringList> by = held(f, [copy](int i) { return i != copy; });
    for (const Episode& e : f.versions.at(copy).episodes)
        if (!covered(e, by)) l << e;
    return l;
}

namespace {
// Whole seasons by their numbers, the rest counted.
QString amount(const QList<Episode>& l, const std::function<bool(int season)>& whole)
{
    QList<int> seasons;
    int some = 0;
    for (const Episode& e : l) {
        if (whole(e.season)) seasons << e.season;
        else some += e.last - e.first + 1;
    }
    const QString a = seasonsText(seasons), b = some > 0 ? fmt::countOf(some, q("episode"), q("episodes")) : QString();
    if (a.isEmpty() || b.isEmpty()) return a + b;
    return a + q(" plus ") + b;                                 // "Season 5 and Specials plus 1 episode"
}
}  // namespace

QString leftText(const Finding& f, int copy, const QSet<int>& away)
{
    QSet<int> theirs;                                          // seasons that those that stay have something of
    for (int i = 0; i < f.versions.size(); ++i)
        if (!away.contains(i))
            for (const Episode& e : f.versions.at(i).episodes) theirs.insert(e.season);
    return amount(goingOf(f, copy, away).only, [&theirs](int s) { return !theirs.contains(s); });
}

QString onlyText(const Finding& f, int copy) { return leftText(f, copy, {copy}); }

QString goingText(const Finding& f, int copy, const QSet<int>& away)
{
    const Going g = goingOf(f, copy, away);
    if (!g.paths.isEmpty() && g.only.isEmpty() && g.paths.size() >= f.versions.at(copy).paths.size()) return q("Everything");
    const QSet<QString> paths(g.paths.cbegin(), g.paths.cend());
    QList<Episode> go;
    QSet<int> rest;
    for (const Episode& e : f.versions.at(copy).episodes) {
        if (paths.contains(e.path)) go << e;
        else rest.insert(e.season);
    }
    return amount(go, [&rest](int s) { return !rest.contains(s); });
}

// ---------------------------------------------------------------------------------------------------------------
// After some went

bool settle(Finding& f)
{
    const bool show = std::any_of(f.versions.cbegin(), f.versions.cend(), [](const Version& v) { return v.isShow(); });
    if (show) {
        for (Version& v : f.versions) {
            v.paths.clear();
            v.size = 0;
            for (const Episode& e : std::as_const(v.episodes)) {
                v.paths << e.path;
                v.size += e.size;
            }
        }
        f.versions.removeIf([](const Version& v) { return v.episodes.isEmpty(); });
        // Seasons spread over two drives are one show. It is there twice when they share an episode, or when two folders
        // beside each other are for the same show.
        QList<Version> twice;
        for (int i = 0; i < f.versions.size(); ++i) {
            const Version& v = f.versions.at(i);
            const bool beside = std::any_of(f.versions.cbegin(), f.versions.cend(), [&v](const Version& o) { return o.folder != v.folder && parentOf(o.folder) == parentOf(v.folder); });
            const QHash<int, QStringList> by = held(f, [i](int k) { return k != i; });
            const bool shared = std::any_of(v.episodes.cbegin(), v.episodes.cend(), [&by](const Episode& e) {
                for (int n = e.first; n <= e.last; ++n)
                    if (by.contains(numberOf(e.season, n))) return true;
                return false;
            });
            if (beside || shared) twice << v;
        }
        f.versions = twice;
    }
    f.count = int(f.versions.size());
    f.size = couldGo(f.versions, Keep::Better);
    if (f.versions.size() < 2) return false;
    if (show) f.path = f.versions.first().folder;
    return true;
}

bool without(Finding& f, const std::function<bool(const QString&)>& gone)
{
    if (isShow(f)) {
        for (Version& v : f.versions) v.episodes.removeIf([&gone](const Episode& e) { return gone(e.path); });
    } else {
        f.versions.removeIf([&gone](const Version& v) { return std::any_of(v.paths.cbegin(), v.paths.cend(), gone); });
    }
    return settle(f);
}

// ---------------------------------------------------------------------------------------------------------------
// What is moved

QStringList foldersOf(const Finding& f)
{
    QStringList l;
    for (const Version& v : f.versions) {
        const QString in = v.isShow() ? v.folder : parentOf(v.path());
        if (in.size() > 1 && !l.contains(in)) l << in;
    }
    return l;
}

QStringList besideOf(const QSet<QString>& videos, const QList<const File*>& folder)
{
    QHash<QString, bool> names;                                 // of its videos: do all that are called so count
    bool any = false;
    for (const File* x : folder)
        if (isVideoName(nameOf(x->path))) {
            const bool its = videos.contains(x->path);
            const QString bare = bareName(nameOf(x->path));
            names.insert(bare, its && names.value(bare, true));
            any = any || its;
        }
    QStringList l;
    for (const File* x : any ? folder : QList<const File*>()) {
        const QString name = nameOf(x->path);
        if (!isBesideName(name)) continue;
        QString of;                                             // the longest name that it begins with is its own
        for (auto b = names.cbegin(); b != names.cend(); ++b)
            if (b.key().size() > of.size() && name.size() > b.key().size() && name.startsWith(b.key()) && !name.at(b.key().size()).isLetterOrNumber()) of = b.key();
        if (!of.isEmpty() && names.value(of)) l << x->path;
    }
    return l;
}

void markTexts(Finding& f, const QHash<QString, QList<const File*>>& files)
{
    QHash<QString, QSet<QString>> with;                         // by folder: the videos that have some, without their endings
    for (Version& v : f.versions)
        for (Episode& e : v.episodes) {
            const QString folder = parentOf(e.path);
            if (!with.contains(folder)) {
                QSet<QString> videos, &some = with[folder];
                const QList<const File*> all = files.value(folder);
                for (const File* x : all)
                    if (const QString name = nameOf(x->path); isVideoName(name)) videos.insert(bareName(name));
                for (const File* x : all) {
                    const QString name = nameOf(x->path);
                    if (!isSubtitleName(name)) continue;
                    for (qsizetype i = name.size() - 1; i > 0; --i)          // the longest name that it begins with is its own
                        if (!name.at(i).isLetterOrNumber() && videos.contains(name.left(i))) {
                            some.insert(name.left(i));
                            break;
                        }
                }
            }
            e.texts = with.value(folder).contains(bareName(nameOf(e.path)));
        }
}

int textsLost(const Finding& f, const QSet<int>& away)
{
    QSet<std::pair<int, int>> has;                              // with subtitles, in a copy that stays
    for (int i = 0; i < f.versions.size(); ++i) {
        if (away.contains(i)) continue;
        const Version& v = f.versions.at(i);
        // In the files themselves (of one of its episodes it is known): then they all count as having some.
        if (std::any_of(v.streams.cbegin(), v.streams.cend(), [](const jelly::Stream& s) { return s.type == QLatin1String("Subtitle") && !s.external; })) return 0;
        for (const Episode& e : v.episodes)
            for (int n = e.first; e.texts && n <= e.last; ++n) has.insert({e.season, n});
    }
    QSet<std::pair<int, int>> lost;
    for (const int i : away) {
        if (i < 0 || i >= f.versions.size()) continue;
        const QStringList going = goingOf(f, i, away).paths;
        for (const Episode& e : f.versions.at(i).episodes)
            for (int n = e.first; e.texts && n <= e.last; ++n)
                if (!has.contains({e.season, n}) && going.contains(e.path)) lost.insert({e.season, n});
    }
    return int(lost.size());
}

Removal removalOf(const Finding& all, const QSet<int>& away, bool also, const QList<File>& now, const QStringList& roots, const QSet<QString>& open)
{
    Removal r;
    QHash<QString, const File*> there;
    for (const File& x : now) there.insert(x.path, &x);
    const auto isThere = [&there](const QString& p) {
        const File* x = there.value(p);
        return x && x->type == 'f' && x->size > 0;
    };
    // Only what is there at this moment counts, for those that go and for those that stay.
    Finding f = all;
    for (Version& v : f.versions) {
        v.episodes.removeIf([&isThere](const Episode& e) { return !isThere(e.path); });
        for (Episode& e : v.episodes) {
            e.size = there.value(e.path)->size;
            e.linked = false;
        }
        if (!v.isShow() && std::any_of(v.paths.cbegin(), v.paths.cend(), [&isThere](const QString& p) { return !isThere(p); })) v.paths.clear();
    }
    bool stays = false;                                         // one of them always does, and it has to be there
    for (int i = 0; i < f.versions.size(); ++i)
        stays = stays || (!away.contains(i) && (f.versions.at(i).isShow() ? !f.versions.at(i).episodes.isEmpty() : !f.versions.at(i).paths.isEmpty()));
    if (!stays) return r;

    QSet<QString> going, kept, asked;
    QSet<QByteArray> keptFiles;
    for (int i = 0; i < f.versions.size(); ++i) {
        if (away.contains(i)) continue;
        QStringList its = f.versions.at(i).paths;
        if (f.versions.at(i).isShow()) its.clear();
        for (const Episode& e : f.versions.at(i).episodes) its << e.path;
        for (const QString& p : std::as_const(its)) {
            kept.insert(p);
            if (const QByteArray& s = there.value(p)->which(); !s.isEmpty()) keptFiles.insert(s);
        }
    }
    const auto take = [&](const QString& p) {
        const File* x = there.value(p);
        if (!x || kept.contains(p) || going.contains(p)) return;
        if (!x->which().isEmpty() && keptFiles.contains(x->which())) {
            ++r.linked;
            return;
        }
        going.insert(p);
        ++r.videos;
    };
    for (const int i : away) {
        if (i < 0 || i >= f.versions.size()) continue;
        const Going g = goingOf(f, i, away);
        for (const QString& p : g.paths) take(p);
        for (const QString& p : g.stays)
            if (!asked.contains(p)) {
                asked.insert(p);
                r.stays << p;
            }
        if (also)
            for (const Episode& e : g.only) take(e.path);
        else
            r.left += int(g.only.size());
    }
    if (going.isEmpty()) return r;
    if (r.stays.isEmpty()) {                                    // only what no other copy has: that there is one is looked at all the same
        r.stays = QStringList(kept.cbegin(), kept.cend());
        r.stays.sort();
    }

    // What belongs to an episode goes with it: its subtitles, its text, its picture.
    QHash<QString, QList<const File*>> in;                      // by folder
    QSet<QString> shut;                                         // shut: something in it can't be read, or is more than a file
    for (const File& x : now) {
        if (x.type == 'f') in[parentOf(x.path)] << &x;
        if (x.type != 'd' && x.type != 'f') shut.insert(x.path);
    }
    markTexts(f, in);
    r.texts = textsLost(f, away);
    QSet<QString> moving = going;
    for (auto i = in.cbegin(); i != in.cend(); ++i) {
        if (isShow(f))
            for (const QString& p : besideOf(going, i.value())) moving.insert(p);
    }

    // A folder goes as one when a video of it goes and there is nothing else in it but pictures and texts.
    std::map<QString, bool> whole;
    const auto isWhole = [&](const QString& dir) {
        const auto had = whole.find(dir);
        if (had != whole.end()) return had->second;
        bool ok = isPlain(dir) && !open.contains(dir) && std::none_of(roots.cbegin(), roots.cend(), [&dir](const QString& r) { return r == dir || isBelow(r, dir); })
                  && std::any_of(roots.cbegin(), roots.cend(), [&dir](const QString& r) { return isBelow(dir, r); })
                  && std::none_of(shut.cbegin(), shut.cend(), [&dir](const QString& p) { return p == dir || isBelow(p, dir); });
        bool any = false;
        for (auto i = in.cbegin(); ok && i != in.cend(); ++i) {
            if (i.key() != dir && !isBelow(i.key(), dir)) continue;
            for (const File* x : i.value()) {
                any = any || going.contains(x->path);
                ok = ok && (moving.contains(x->path) || (!kept.contains(x->path) && isBesideName(nameOf(x->path))));
            }
        }
        return whole[dir] = ok && any;
    };
    const auto row = [&](const QString& path, bool dir) {
        Finding g;
        g.kind = Kind::Twice;
        g.path = path;
        g.name = nameOf(path);
        g.folder = parentOf(path);
        g.isDir = dir;
        g.size = 0;
        g.count = 0;
        if (!dir) {
            const File* x = there.value(path);
            g.size = x->size;
            g.modified = x->modified;
            g.count = 1;
            g.what = going.contains(path) ? (isShow(f) ? q("Episode") : q("Film")) : q("Goes with It");
        } else {
            g.what = q("Whole Folder");
            for (const File& x : now)
                if (x.type == 'f' && isBelow(x.path, path)) {
                    g.size += x.size;
                    ++g.count;
                }
        }
        r.size += g.size;
        r.go << g;
    };
    QStringList files(moving.cbegin(), moving.cend());
    files.sort();
    r.files = files;
    QStringList taken;
    for (const QString& p : std::as_const(files)) {
        if (std::any_of(taken.cbegin(), taken.cend(), [&p](const QString& d) { return isBelow(p, d); })) continue;
        QString top;
        for (QString d = parentOf(p); d.size() > 1 && isWhole(d); d = parentOf(d)) top = d;
        if (!top.isEmpty()) {
            taken << top;
            row(top, true);
        } else {
            row(p, false);
        }
    }
    return r;
}

}  // namespace core::check
