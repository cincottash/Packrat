#include "MediaFolders.h"

#include "Format.h"

#include <QRegularExpression>

#include <algorithm>

namespace core::mediafolders {

namespace {
QString nameOf(const QString& path) { return path.section(QLatin1Char('/'), -1); }
bool inside(const QString& path, const QString& folder) { return folder == QLatin1String("/") ? path.size() > 1 : path.startsWith(folder + QLatin1Char('/')); }
}  // namespace

QStringList holdsChoices() { return {QStringLiteral("movies"), QStringLiteral("tv"), QStringLiteral("music"), QString()}; }

QString holdsText(const QString& holds)
{
    return holds == QLatin1String("movies") ? QStringLiteral("Movies")
           : holds == QLatin1String("tv")   ? QStringLiteral("TV Shows")
           : holds == QLatin1String("music") ? QStringLiteral("Music")
                                             : QStringLiteral("Everything");
}

QString guessHolds(const QString& folder)
{
    const QString n = nameOf(tidy(folder)).toLower();
    static const QRegularExpression tv(QStringLiteral("(?:^|[^a-z])(?:tv|tvshows?|shows?|series|serien|anime)(?:$|[^a-z])")),
        movies(QStringLiteral("(?:^|[^a-z])(?:movies?|films?|filme|kino)(?:$|[^a-z])")), music(QStringLiteral("(?:^|[^a-z])(?:music|musik)(?:$|[^a-z])"));
    const bool shows = tv.match(n).hasMatch(), films = movies.match(n).hasMatch();
    if (shows && films) return {};                 // "Movies and TV": both
    return shows ? QStringLiteral("tv") : films ? QStringLiteral("movies") : music.match(n).hasMatch() ? QStringLiteral("music") : QString();
}

QString holdsOfLibrary(const QString& kind)
{
    return kind == QLatin1String("movies") ? QStringLiteral("movies") : kind == QLatin1String("tvshows") ? QStringLiteral("tv") : kind == QLatin1String("music") ? kind : QString();
}

QString tidy(const QString& typed)
{
    QString t = typed.trimmed();
    while (t.size() > 1 && t.endsWith(QLatin1Char('/'))) t.chop(1);
    return t;
}

QString problem(const QString& folder, const QList<MediaFolder>& others)
{
    const QString f = tidy(folder);
    if (f.isEmpty()) return QStringLiteral("Type the folder's path on the server, or choose it.");
    if (!f.startsWith(QLatin1Char('/')) && !f.startsWith(QLatin1Char('~'))) return QStringLiteral("A media folder is a full path on the server, starting with /.");
    for (const MediaFolder& o : others) {
        const QString t = tidy(o.path);
        if (t.isEmpty()) continue;
        if (t == f) return QStringLiteral("%1 is in the list already.").arg(f);
        if (inside(f, t)) return QStringLiteral("%1 is inside %2, which is in the list already. Everything in it would count twice. To have it on its own, change or remove %2 first.").arg(f, t);
        if (inside(t, f)) return QStringLiteral("%1 is around %2, which is in the list already. Everything in that one would count twice.").arg(f, t);
    }
    return {};
}

QString startFor(const QList<MediaFolder>& all, const QString& holds)
{
    for (const QString& h : {holds, QString()})
        for (const MediaFolder& m : all)
            if (m.holds == h) return m.path;
    return all.isEmpty() ? QString() : all.first().path;
}

QString title(const QString& path, const QStringList& all)
{
    const QString p = tidy(path), name = nameOf(p);
    if (name.isEmpty()) return p;
    const bool twice = std::any_of(all.cbegin(), all.cend(), [&](const QString& o) { return tidy(o) != p && nameOf(tidy(o)) == name; });
    const QString in = nameOf(parentRemote(p));
    return twice ? QStringLiteral("%1 (%2)").arg(name, in.isEmpty() ? QStringLiteral("/") : in) : name;
}

QString targetFor(const QList<MediaFolder>& all, const QStringList& tops)
{
    QString best;
    qsizetype most = -1;
    for (const MediaFolder& m : all) {
        const QString path = tidy(m.path), to = path.startsWith(QLatin1Char('/')) && tops.contains(nameOf(path)) ? parentRemote(path) : path;
        const auto n = std::count_if(tops.cbegin(), tops.cend(), [&](const QString& t) {
            return (to == path && m.holds.isEmpty()) || std::any_of(all.cbegin(), all.cend(), [&](const MediaFolder& o) { return tidy(o.path) == joinRemote(to, t); });
        });
        if (n <= most) continue;
        most = n;
        best = to;
    }
    return best;
}

QString summary(const QList<MediaFolder>& all)
{
    if (all.isEmpty()) return QStringLiteral("No Media Folder");
    if (all.size() == 1) return all.first().path;
    QStringList kinds;
    for (const QString& h : holdsChoices()) {
        const auto n = std::count_if(all.cbegin(), all.cend(), [&h](const MediaFolder& m) { return m.holds == h; });
        if (n > 0) kinds << (n > 1 ? QStringLiteral("%1 (%2)").arg(holdsText(h)).arg(n) : holdsText(h));
    }
    return QStringLiteral("%1 folders: %2").arg(all.size()).arg(kinds.join(QStringLiteral(", ")));
}

// ---------------------------------------------------------------------------------------------------------------
// On the server

QString lookCommand(const QStringList& folders, bool find)
{
    QString c = QStringLiteral(
        "LC_ALL=C; export LC_ALL; "
        // kind, folder: a line for it, with its drive's free and whole room in blocks of 1024 bytes and the folders in it
        "k_one() { if [ -d \"$2/\" ]; then k_n=$(find \"$2/\" -mindepth 1 -maxdepth 1 -type d ! -name '.*' 2>/dev/null | wc -l); k_k=$1; k_p=$2; "
        "set -- $(df -Pk \"$2/\" 2>/dev/null | tail -n 1); printf '%s\\t%s\\t%s\\t%s\\t%s\\n' \"$k_k\" \"$4\" \"$2\" \"$k_n\" \"$k_p\"; "
        "else printf 'M\\t\\t\\t\\t%s\\n' \"$2\"; fi; }; ");
    for (const QString& f : folders) c += QStringLiteral("k_one A %1; ").arg(shellQuote(f));
    if (find)
        c += QStringLiteral(
            "k_t=; command -v timeout >/dev/null 2>&1 && k_t='timeout 20'; "
            "{ df -Pk 2>/dev/null | while read -r k_dev k_all k_used k_free k_pct k_at; do case \"$k_dev\" in tmpfs|devtmpfs|udev|shm|none|efivarfs|overlay) continue;; esac; "
            "case \"$k_at\" in /|/boot*|/snap*|/run/user*|/run/credentials*|/dev*|/sys*|/proc*|/var/lib/*|/etc/*|/usr/*) continue;; /*) printf '%s\\n' \"$k_at\";; esac; done; "
            "for k_at in /srv /mnt /media /home /data /storage; do [ -d \"$k_at/\" ] && printf '%s\\n' \"$k_at\"; done; } | sort -u | "
            "while IFS= read -r k_at; do $k_t find \"$k_at\" -xdev -mindepth 1 -maxdepth 3 -type d \\( -name '.*' -o -name 'lost+found' -o -name '@eaDir' -o -name '#recycle' -o -name '$RECYCLE.BIN' \\) -prune "
            "-o -type d \\( -iname '*movies' -o -iname 'movies *' -o -iname movie -o -iname '*films' -o -iname film -o -iname filme -o -iname '*shows' -o -iname '* tv' -o -iname tv "
            "-o -iname 'tv *' -o -iname tvshow -o -iname '*series' -o -iname serien -o -iname anime -o -iname '*music' -o -iname musik \\) -print -prune 2>/dev/null; done | "
            "head -n 40 | while IFS= read -r k_d; do k_one F \"$k_d\"; done; ");
    return c + QStringLiteral("true");
}

QList<Seen> parseLook(const QString& output)
{
    QList<Seen> all;
    for (const QString& line : output.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const QString kind = line.section(QLatin1Char('\t'), 0, 0);
        if ((kind != QLatin1String("A") && kind != QLatin1String("F") && kind != QLatin1String("M")) || line.count(QLatin1Char('\t')) < 4) continue;
        const auto number = [&line](int i, qint64 by) {
            bool ok = false;
            const qint64 n = line.section(QLatin1Char('\t'), i, i).trimmed().toLongLong(&ok);
            return ok ? n * by : qint64(-1);
        };
        Seen s;
        s.path = line.section(QLatin1Char('\t'), 4);
        s.there = kind != QLatin1String("M");
        s.found = kind == QLatin1String("F");
        s.free = number(1, 1024);
        s.total = number(2, 1024);
        s.folders = int(number(3, 1));
        if (!s.path.isEmpty() && std::none_of(all.cbegin(), all.cend(), [&s](const Seen& o) { return o.path == s.path; })) all << s;
    }
    return all;
}

QList<Found> suggestions(const QList<Seen>& seen, const QList<Library>& libraries, const QList<MediaFolder>& have)
{
    QList<Found> l;
    const auto taken = [&](const QString& path) {
        return std::any_of(have.cbegin(), have.cend(), [&path](const MediaFolder& m) { return tidy(m.path) == path; }) ||
               std::any_of(l.cbegin(), l.cend(), [&path](const Found& f) { return f.folder.path == path || inside(path, f.folder.path); });
    };
    const auto inIt = [](const Seen& s) { return s.folders < 0 ? QString() : s.folders == 0 ? QStringLiteral("no folders in it") : fmt::countOf(s.folders, QStringLiteral("folder"), QStringLiteral("folders")); };
    for (const Library& lib : libraries)
        for (const QString& f : lib.folders) {
            const QString path = tidy(f);
            const auto s = std::find_if(seen.cbegin(), seen.cend(), [&path](const Seen& x) { return x.path == path && x.there; });
            if (s == seen.cend() || taken(path)) continue;
            QString about = inIt(*s);
            about += (about.isEmpty() ? QString() : QStringLiteral(", ")) + QStringLiteral("in Jellyfin's library %1").arg(lib.name);
            const QString holds = holdsOfLibrary(lib.kind);
            l << Found{{path, holds.isEmpty() ? guessHolds(path) : holds}, about};
        }
    for (const Seen& s : seen) {
        const QString holds = guessHolds(s.path);
        if (!s.found || holds.isEmpty() || taken(s.path)) continue;
        // One around a folder of Jellyfin's would hold that one twice.
        if (std::any_of(l.cbegin(), l.cend(), [&s](const Found& f) { return inside(f.folder.path, s.path); })) continue;
        l << Found{{s.path, holds}, inIt(s)};
    }
    return l;
}

}  // namespace core::mediafolders
