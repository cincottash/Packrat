#include "LibraryCheck.h"

#include "Duplicates.h"
#include "Format.h"
#include "Ssh.h"
#include "Unfinished.h"

#include <QByteArrayView>
#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonValue>
#include <QRegularExpression>

#include <algorithm>
#include <map>
#include <optional>
#include <tuple>
#include <utility>

namespace core::check {

namespace {

QString q(const char* s) { return QString::fromLatin1(s); }

bool isYear(QStringView t) { return t.size() == 4 && (t.startsWith(QLatin1String("19")) || t.startsWith(QLatin1String("20"))) && t.at(2).isDigit() && t.at(3).isDigit(); }

// "No English, German or French"
QString missingText(const QStringList& l) { return l.size() == 1 ? QStringLiteral("No %1").arg(l.first()) : QStringLiteral("No %1 or %2").arg(l.mid(0, l.size() - 1).join(q(", ")), l.last()); }

QStringView nameOf(const QString& path) { return QStringView(path).mid(path.lastIndexOf(QLatin1Char('/')) + 1); }
QString parentOf(const QString& path) { return path.left(qMax(qsizetype(0), path.lastIndexOf(QLatin1Char('/')))); }

// Names in the order people expect ("Season 2" before "Season 10", as core::naturalCompare has it), as a key that is made
// once: comparing 100,000 names piece by piece takes seconds. A number gets its length in front of it.
QString orderKey(const QString& name)
{
    const auto digit = [](QChar c) { return c >= QLatin1Char('0') && c <= QLatin1Char('9'); };
    QString key;
    key.reserve(name.size() + 4);
    for (qsizetype i = 0; i < name.size();) {
        const QChar c = name.at(i);
        if (digit(c)) {
            while (i < name.size() && name.at(i) == QLatin1Char('0')) ++i;
            qsizetype end = i;
            while (end < name.size() && digit(name.at(end))) ++end;
            const qsizetype length = end - i;
            key += QChar(u'0' + char16_t(qMin(length, qsizetype(9))));
            if (length >= 9) key += QChar(char16_t(qMin(length, qsizetype(255))));
            key += QStringView(name).mid(i, length);
            i = end;
            continue;
        }
        const QString parts = c.unicode() < 0x80 ? QString() : c.decomposition();
        key += (parts.isEmpty() ? c : parts.at(0)).toCaseFolded();
        ++i;
    }
    return key;
}

// The ending in small letters, without its dot; empty: none ("Film (1968)", ".hidden").
QString ending(QStringView name)
{
    const qsizetype dot = name.lastIndexOf(QLatin1Char('.'));
    if (dot <= 0 || name.size() - dot > 12) return {};
    const QStringView e = name.mid(dot + 1);
    for (const QChar c : e)
        if (!c.isLetterOrNumber() && c != QLatin1Char('!')) return {};
    return e.toString().toLower();
}
QStringView baseOf(QStringView name)
{
    const QString e = ending(name);
    return e.isEmpty() ? name : name.left(name.size() - e.size() - 1);
}

bool isVideo(const QString& e)
{
    static const QSet<QString> all = {q("mkv"), q("mp4"), q("avi"), q("m4v"), q("mov"), q("wmv"), q("mpg"), q("mpeg"), q("ts"), q("m2ts"), q("mts"), q("webm"), q("flv"),
                                      q("divx"), q("vob"), q("ogm"), q("ogv"), q("3gp"), q("asf"), q("rm"), q("rmvb"), q("f4v"), q("strm")};
    return all.contains(e);
}

// Files that only go with something: alone they are left over.
bool isStray(const QString& e, QStringView name)
{
    static const QSet<QString> all = {q("nfo"), q("txt"), q("jpg"), q("jpeg"), q("png"), q("gif"), q("bmp"), q("webp"), q("tbn"), q("url"), q("sfv"), q("srr"), q("srs"), q("md5"),
                                      q("nzb"), q("website"), q("htm"), q("html"), q("srt"), q("sub"), q("idx"), q("ass"), q("ssa"), q("vtt"), q("smi")};
    return all.contains(e) || name.compare(QLatin1String("Thumbs.db"), Qt::CaseInsensitive) == 0 || name.compare(QLatin1String("desktop.ini"), Qt::CaseInsensitive) == 0 || name == QLatin1String(".DS_Store");
}

// Pictures and texts as media servers and download groups name them: known for what they are wherever they lie.
bool isUsualStray(const QString& e, QStringView base)
{
    static const QSet<QString> endings = {q("nfo"), q("sfv"), q("srr"), q("srs"), q("nzb"), q("url"), q("website")};
    static const QRegularExpression names(q("^(?:.*[-. ])?(?:poster|folder|fanart|cover|backdrop|banner|logo|thumb|landscape|clearart|clearlogo|disc|movie|show|season\\d*|rarbg|yts\\S*|readme)\\d*$"),
                                          QRegularExpression::CaseInsensitiveOption);
    return endings.contains(e) || names.matchView(base).hasMatch();
}

// Folders beside a film or a show that hold what belongs to it.
bool isExtras(QStringView folder)
{
    static const QSet<QString> all = {q("extras"), q("extra"), q("trailers"), q("trailer"), q("behind the scenes"), q("deleted scenes"), q("featurettes"), q("interviews"), q("scenes"), q("shorts"),
                                      q("clips"), q("other"), q("sample"), q("samples"), q("backdrops"), q("theme-music"), q("extrafanart"), q("extrathumbs"), q("metadata"), q("subs"), q("subtitles"), q("bonus")};
    const QString f = folder.toString().toLower();
    return all.contains(f) || f.endsWith(QLatin1String(".trickplay"));
}
bool isSampleFolder(QStringView folder) { return folder.compare(QLatin1String("sample"), Qt::CaseInsensitive) == 0 || folder.compare(QLatin1String("samples"), Qt::CaseInsensitive) == 0; }
bool isExtraFile(QStringView base)
{
    static const QStringList ends = {q("-trailer"), q("-scene"), q("-clip"), q("-interview"), q("-behindthescenes"), q("-deleted"), q("-featurette"), q("-short"), q("-other"), q("-extra"), q(".trailer"), q("_trailer")};
    for (const QString& e : ends)
        if (base.endsWith(e, Qt::CaseInsensitive)) return true;
    return base.compare(QLatin1String("trailer"), Qt::CaseInsensitive) == 0;
}
bool isDisc(QStringView folder) { return folder == QLatin1String("BDMV") || folder == QLatin1String("VIDEO_TS") || folder == QLatin1String("HVDVD_TS") || folder == QLatin1String("CERTIFICATE"); }

// "Charade (1963)", also with something after it: the title and the year.
bool titleYear(QStringView name, QStringView* title = nullptr, int* year = nullptr)
{
    for (qsizetype i = name.indexOf(QLatin1String(" (")); i > 0; i = name.indexOf(QLatin1String(" ("), i + 1)) {
        if (i + 6 >= name.size() || name.at(i + 6) != QLatin1Char(')') || !isYear(name.mid(i + 2, 4))) continue;
        if (i + 7 < name.size() && name.at(i + 7).isLetterOrNumber()) continue;
        if (title) *title = name.left(i);
        if (year) *year = name.mid(i + 2, 4).toInt();
        return true;
    }
    return false;
}

// "S01E03", "s1e3", "S01E01-E02", "S01E01E02", "S01E01-02" anywhere in a name.
bool episodeIn(QStringView n, int* season = nullptr, int* first = nullptr, int* last = nullptr)
{
    const auto digits = [&n](qsizetype i, int most) { qsizetype k = i; while (k < n.size() && k - i < most && n.at(k) >= QLatin1Char('0') && n.at(k) <= QLatin1Char('9')) ++k; return k; };
    const auto isGap = [](QChar c) { return c == QLatin1Char(' ') || c == QLatin1Char('.') || c == QLatin1Char('_') || c == QLatin1Char('-'); };
    for (qsizetype i = 0; i + 3 < n.size(); ++i) {
        if (n.at(i).toUpper() != QLatin1Char('S') || (i > 0 && n.at(i - 1).isLetterOrNumber())) continue;
        const qsizetype s = digits(i + 1, 4);
        if (s == i + 1) continue;
        qsizetype e = s;
        if (e < n.size() && isGap(n.at(e))) ++e;
        if (e >= n.size() || n.at(e).toUpper() != QLatin1Char('E')) continue;
        qsizetype end = digits(e + 1, 6);
        if (end == e + 1) continue;
        if (season) *season = n.mid(i + 1, s - i - 1).toInt();
        const int a = n.mid(e + 1, end - e - 1).toInt();
        if (first) *first = a;
        int b = a;
        while (end < n.size()) {                          // the others of a double episode
            qsizetype k = end;
            const bool gap = isGap(n.at(k)), dash = n.at(k) == QLatin1Char('-');
            if (gap) ++k;
            const bool letter = k < n.size() && n.at(k).toUpper() == QLatin1Char('E');
            if (letter) ++k;
            else if (!dash) break;
            const qsizetype to = digits(k, 6);
            if (to == k || (to < n.size() && n.at(to).isLetter() && n.at(to).toUpper() != QLatin1Char('E'))) break;   // ("-1080p")
            const int c = n.mid(k, to - k).toInt();
            if (c <= b || c > b + 30) break;
            b = c;
            end = to;
        }
        if (last) *last = b;
        return true;
    }
    return false;
}

// "Show 2024-05-01": an episode by its day.
bool hasDay(QStringView n)
{
    for (qsizetype i = 0; i + 9 < n.size(); ++i)
        if (isYear(n.mid(i, 4)) && (n.at(i + 4) == QLatin1Char('-') || n.at(i + 4) == QLatin1Char('.')) && n.at(i + 7) == n.at(i + 4) && n.at(i + 5).isDigit() && n.at(i + 6).isDigit() && n.at(i + 8).isDigit() && n.at(i + 9).isDigit())
            return true;
    return false;
}

// One of the files a long film is split into: "Metropolis cd1", "Metropolis (1927)-part2". rest: the name without it.
int partIn(QStringView base, QString* rest = nullptr)
{
    static const QRegularExpression re(q("^(.+?)[ ._\\-(\\[]+(?:cd|dvd|part|pt|disc|disk)[ ._-]?([1-9]|[a-d])[)\\]]?$"), QRegularExpression::CaseInsensitiveOption);
    const auto m = re.matchView(base);
    if (!m.hasMatch()) return 0;
    if (rest) *rest = m.captured(1).toLower();
    const QChar c = m.capturedView(2).at(0).toLower();
    return c.isDigit() ? c.digitValue() : c.unicode() - 'a' + 1;
}

bool hasWord(QStringView text, QLatin1StringView word)
{
    for (qsizetype i = text.indexOf(word, 0, Qt::CaseInsensitive); i >= 0; i = text.indexOf(word, i + 1, Qt::CaseInsensitive)) {
        const qsizetype end = i + word.size();
        if ((i == 0 || !text.at(i - 1).isLetterOrNumber()) && (end == text.size() || !text.at(end).isLetter())) return true;
    }
    return false;
}

// "the general" -> "The General"; what has large and small letters already stays as it is.
QString titled(const QString& t)
{
    if (t != t.toLower() && t != t.toUpper()) return t;
    static const QSet<QString> small = {q("a"), q("an"), q("and"), q("at"), q("by"), q("for"), q("from"), q("in"), q("of"), q("on"), q("or"), q("the"), q("to"), q("with")};
    QStringList words = t.toLower().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (qsizetype i = 0; i < words.size(); ++i)
        if (i == 0 || i == words.size() - 1 || !small.contains(words.at(i))) words[i][0] = words.at(i).at(0).toUpper();
    return words.join(QLatin1Char(' '));
}

struct Dir {
    QString path;
    int parent = -1, root = -1;
    QList<int> files;                         // in the listing: all that isn't a folder
    int dirs = 0;
    bool closed = false, disc = false, hidden = false, listed = false;
    qint64 modified = 0;
    int keep = 0;                             // files in it that are worth something for themselves
    // with everything below
    int keepAll = 0, all = 0;
    bool closedAll = false, usualAll = true;
    qint64 size = 0, newest = 0;
};

class Tree {
public:
    explicit Tree(const Input& in) : m_in(in)
    {
        for (int i = 0; i < in.folders.size(); ++i) {
            Dir d;
            d.path = in.folders.at(i).path;
            d.root = i;
            d.listed = true;
            m_at.insert(d.path, int(dirs.size()));
            dirs << d;
        }
        const QList<File>& files = in.listing.files;
        endings.resize(files.size());
        QSet<QString> seen;
        for (int i = 0; i < files.size(); ++i) {          // folders first: a file finds its own then
            const File& f = files.at(i);
            if (f.type != 'd' && f.type != 'x') continue;
            const int d = dir(f.path);
            if (d < 0) continue;
            if (dirs.at(d).listed) continue;              // (one of the folders looked through, inside of another one)
            dirs[d].listed = true;
            dirs[d].closed = f.type == 'x';
            dirs[d].modified = f.modified;
        }
        QString last;
        int at = -1;
        for (int i = 0; i < files.size(); ++i) {
            const File& f = files.at(i);
            if (f.type == 'd' || f.type == 'x') continue;
            const qsizetype slash = f.path.lastIndexOf(QLatin1Char('/'));
            if (at < 0 || QStringView(f.path).left(slash) != last) {
                last = f.path.left(slash);
                at = dir(last);
            }
            if (at < 0) continue;
            dirs[at].files << i;
            const QStringView name = nameOf(f.path);
            endings[i] = ending(name);
            if (f.type != 'f' || !isStray(endings.at(i), name)) ++dirs[at].keep;
        }
        // Sums, from the inside out: a folder always comes after the one that holds it.
        for (int d = int(dirs.size()) - 1; d >= 0; --d) {
            Dir& x = dirs[d];
            x.keepAll += x.keep;
            x.all += int(x.files.size());
            x.closedAll = x.closedAll || x.closed;
            x.newest = qMax(x.newest, x.modified);
            for (const int i : std::as_const(x.files)) {
                x.size += files.at(i).size;
                x.newest = qMax(x.newest, files.at(i).modified);
                x.usualAll = x.usualAll && isUsualStray(endings.at(i), baseOf(nameOf(files.at(i).path)));
            }
            if (x.parent < 0) continue;
            Dir& p = dirs[x.parent];
            ++p.dirs;
            p.keepAll += x.keepAll + (isDisc(nameOf(x.path)) ? 1 : 0);
            p.keep += isDisc(nameOf(x.path)) ? 1 : 0;
            p.all += x.all;
            p.closedAll = p.closedAll || x.closedAll;
            p.usualAll = p.usualAll && x.usualAll;
            p.size += x.size;
            p.newest = qMax(p.newest, x.newest);
        }
    }

    // The folder's number, made with those it is in where the list didn't have them (yet); -1: outside of all folders.
    int dir(const QString& path)
    {
        if (const auto it = m_at.constFind(path); it != m_at.cend()) return it.value();
        const qsizetype slash = path.lastIndexOf(QLatin1Char('/'));
        if (slash <= 0) return -1;
        const int p = dir(path.left(slash));
        if (p < 0) return -1;
        Dir d;
        d.path = path;
        d.parent = p;
        d.root = dirs.at(p).root;
        const QStringView name = nameOf(path);
        d.hidden = dirs.at(p).hidden || name.startsWith(QLatin1Char('.'));
        d.disc = dirs.at(p).disc || isDisc(name);
        m_at.insert(path, int(dirs.size()));
        dirs << d;
        return int(dirs.size()) - 1;
    }
    int find(const QString& path) const { return m_at.value(path, -1); }
    bool isRoot(int d) const { return dirs.at(d).path == m_in.folders.at(dirs.at(d).root).path; }
    QString kind(int d) const { return m_in.folders.at(dirs.at(d).root).kind; }
    const QString& root(int d) const { return m_in.folders.at(dirs.at(d).root).path; }
    // "Movies/Detour (1945)": from the folder looked through on
    QString shown(int d) const
    {
        const Folder& r = m_in.folders.at(dirs.at(d).root);
        const QString name = r.name.isEmpty() ? nameOf(r.path).toString() : r.name;
        return name + dirs.at(d).path.mid(r.path.size());
    }
    // The first folder below the one looked through: a film's or a show's own. -1: in none.
    int titleFolder(int d) const
    {
        if (isRoot(d)) return -1;
        while (!isRoot(dirs.at(d).parent)) d = dirs.at(d).parent;
        return d;
    }
    bool inExtras(int d) const
    {
        for (; d >= 0 && !isRoot(d); d = dirs.at(d).parent)
            if (isExtras(nameOf(dirs.at(d).path)) && !titleYear(nameOf(dirs.at(d).path))) return true;
        return false;
    }

    QList<Dir> dirs;
    QStringList endings;                      // of every file in the listing

private:
    const Input& m_in;
    QHash<QString, int> m_at;
};

bool holdsFilms(const QString& kind) { return kind.isEmpty() || kind == QLatin1String("?") || kind == QLatin1String("movies") || kind == QLatin1String("tvshows") || kind == QLatin1String("homevideos") || kind == QLatin1String("mixed"); }
bool isMatched(const jelly::Item& i) { return !i.ids.isEmpty(); }

QString idOf(Kind k, const QString& of) { return key(k) + QLatin1Char('|') + of; }

class Look {
public:
    explicit Look(const Input& in) : m_in(in), m_tree(in) {}

    QList<Finding> run()
    {
        if (m_in.hasFiles) samples();
        if (!stopped() && m_in.hasMedia) matched();
        if (!stopped() && m_in.hasFiles) names();
        if (!stopped() && m_in.hasMedia) facts();
        if (!stopped()) episodes();
        if (!stopped()) twice();
        if (!stopped() && m_in.hasFiles) leftOver();
        if (!stopped() && m_in.hasMedia) streams();
        if (stopped()) return {};
        // find and Jellyfin have an order of their own: here by name, the way people count ("half 9" before "half 10").
        QList<Order> order;
        order.reserve(m_found.size());
        for (qsizetype i = 0; i < m_found.size(); ++i) order << Order{m_found.at(i).kind, orderKey(m_found.at(i).name), i};
        std::sort(order.begin(), order.end(), [this](const Order& a, const Order& b) {
            if (a.kind != b.kind) return a.kind < b.kind;
            if (const int c = a.key.compare(b.key); c != 0) return c < 0;
            const Finding &x = m_found.at(a.at), &y = m_found.at(b.at);
            if (const int c = orderKey(x.what).compare(orderKey(y.what)); c != 0) return c < 0;
            return x.path != y.path ? x.path < y.path : a.at < b.at;
        });
        QList<Finding> sorted;
        sorted.reserve(order.size());
        for (const Order& o : std::as_const(order)) sorted << std::move(m_found[o.at]);
        return sorted;
    }

private:
    struct Order {
        Kind kind;
        QString key;
        qsizetype at;
    };
    bool stopped() const { return m_in.stop && m_in.stop->load(); }
    const File& file(int i) const { return m_in.listing.files.at(i); }

    Finding about(Kind k, int i, int d) const     // a file of the listing
    {
        const File& f = file(i);
        Finding x;
        x.kind = k;
        x.id = idOf(k, f.path);
        x.name = nameOf(f.path).toString();
        x.path = f.path;
        x.folder = m_tree.shown(d);
        x.root = m_tree.root(d);
        x.size = f.size;
        x.modified = f.modified;
        return x;
    }

    // Whether it may go to the Trash: not while it is written, and not with a name a command can't be sure of.
    void mayGo(Finding& f, qint64 newest) const
    {
        f.busy = m_in.listing.now > 0 && newest > m_in.listing.now - kFresh;
        if (f.busy) f.cannot = f.isDir ? q("Something in it changed a moment ago.") : q("It changed a moment ago: something may still be writing it.");
        else if (!isPlain(f.path)) f.cannot = q("Its name has a line break or a character that can't be read, so Packrat leaves it alone.");
    }

    void samples()
    {
        const QLatin1StringView word("sample");
        for (int d = 0; d < m_tree.dirs.size(); ++d) {
            const Dir& x = m_tree.dirs.at(d);
            if (x.hidden || x.disc || x.files.isEmpty()) continue;
            const bool own = !m_tree.isRoot(d) && isSampleFolder(nameOf(x.path));
            QList<int> maybe;
            for (const int i : x.files)
                if (file(i).type == 'f' && isVideo(m_tree.endings.at(i)) && (own || hasWord(baseOf(nameOf(file(i).path)), word))) maybe << i;
            if (maybe.isEmpty()) continue;
            QList<int> films;                             // what they could be samples of
            for (const int from : own ? QList<int>{d, x.parent} : QList<int>{d})
                for (const int i : m_tree.dirs.at(from).files)
                    if (file(i).type == 'f' && isVideo(m_tree.endings.at(i)) && !hasWord(baseOf(nameOf(file(i).path)), word) && !(own && from == d)) films << i;
            for (const int i : std::as_const(maybe)) {
                const qint64 size = file(i).size;
                if (size >= 400000000) continue;
                const QStringView base = baseOf(nameOf(file(i).path));
                QString rest = base.toString();
                static const QRegularExpression re(q("(?<![\\p{L}\\p{N}])samples?(?!\\p{L})"), QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
                rest.remove(re);
                const Release r = parseRelease(rest + q(".mkv"));
                const QString title = normalizeTitle(r.title);
                const Release whole = parseRelease(base + q(".mkv"));
                const bool called = whole.year > 0 && hasWord(whole.title, word);     // a film with that word in its title
                bool larger = false, alike = false;
                for (const int o : std::as_const(films)) {
                    if (file(o).size < size * 3) continue;
                    larger = true;
                    alike = alike || (!title.isEmpty() && normalizeTitle(baseOf(nameOf(file(o).path)).toString()).startsWith(title));
                }
                if (!larger) continue;
                if (own || alike || (!called && (title.isEmpty() || !m_tree.isRoot(d)))) m_samples.insert(i);
            }
        }
    }

    // Which files Jellyfin knows, and whether it knows what they are.
    void matched()
    {
        QHash<QString, bool> shows;
        for (const Media& m : m_in.media)
            if (m.item.type == QLatin1String("Series")) shows.insert(m.item.id, isMatched(m.item));
        for (const Media& m : m_in.media) {
            if (m.missing || m.item.type == QLatin1String("Series")) continue;
            const bool ok = m.item.type == QLatin1String("Episode") ? m.item.season >= 0 && m.item.episode >= 0 && shows.value(m.item.seriesId, true) : isMatched(m.item);
            for (const Version& v : m.versions)
                for (const QString& p : v.paths) m_known.insert(p, ok);
        }
    }

    bool isTv(int d, QStringView base) const
    {
        const QString kind = m_tree.kind(d);
        if (kind == QLatin1String("tvshows")) return true;
        if (kind == QLatin1String("movies")) return false;
        return episodeIn(base) || parseRelease(base + q(".mkv")).kind == Release::Episode;
    }

    void names()
    {
        // The shows there are, in Jellyfin's form: a file of the same show belongs to them.
        QHash<QString, QPair<QString, int>> shows;
        for (int d = 0; d < m_tree.dirs.size(); ++d) {
            QStringView t;
            int year = 0;
            if (!m_tree.isRoot(d) && m_tree.isRoot(m_tree.dirs.at(d).parent) && m_tree.kind(d) == QLatin1String("tvshows") && titleYear(nameOf(m_tree.dirs.at(d).path), &t, &year))
                shows.insert(normalizeTitle(t.toString()), {t.toString(), year});
        }
        for (int d = 0; d < m_tree.dirs.size() && !stopped(); ++d) {
            const Dir& x = m_tree.dirs.at(d);
            if (x.hidden || x.disc || x.files.isEmpty() || !holdsFilms(m_tree.kind(d)) || m_tree.kind(d) == QLatin1String("homevideos") || m_tree.inExtras(d)) continue;
            bool filmFolder = false;
            for (int p = d; !m_tree.isRoot(p); p = m_tree.dirs.at(p).parent) filmFolder = filmFolder || titleYear(nameOf(m_tree.dirs.at(p).path));
            const int own = m_tree.titleFolder(d);
            for (const int i : x.files) {
                const File& f = file(i);
                const QStringView name = nameOf(f.path), base = baseOf(name);
                if (f.type != 'f' || name.startsWith(QLatin1Char('.')) || !isVideo(m_tree.endings.at(i)) || m_samples.contains(i) || isExtraFile(base)) continue;
                const auto known = m_known.constFind(f.path);
                if (known != m_known.cend() && known.value()) continue;
                const bool tv = isTv(d, base);
                if (tv ? own >= 0 && (episodeIn(base) || hasDay(base)) : filmFolder || titleYear(base)) continue;
                Finding n = about(Kind::Names, i, d);
                guess(n, tv, own < 0 ? QString() : nameOf(m_tree.dirs.at(own).path).toString(), nameOf(x.path).toString(), shows);
                m_named.insert(f.path);
                m_found << n;
            }
        }
    }

    void guess(Finding& n, bool tv, const QString& own, const QString& folder, const QHash<QString, QPair<QString, int>>& shows) const
    {
        Release r = parseRelease(n.name, folder);
        if (tv) {
            const bool numbered = r.kind == Release::Episode && r.season >= 0 && r.episode >= 0;
            const Release show = parseRelease(own + q(".mkv"));
            QString title = r.title;
            int year = r.year;
            if (!own.isEmpty() && !show.title.isEmpty() && (title.isEmpty() || titleYear(own) || normalizeTitle(title) == normalizeTitle(show.title))) {
                title = show.title;
                year = show.year > 0 ? show.year : year;
            }
            r.kind = Release::Episode;
            r.title = title;
            r.year = year;
            n.release = r;
            n.what = !numbered ? q("No Number") : q("Numbers");
            n.why = !numbered ? q("There is no season and episode number in the name.")
                    : own.isEmpty() ? q("The episode isn't in a folder of its show.") : q("Season and episode aren't in Jellyfin's form.");
            if (title.isEmpty()) return;
            const auto there = shows.constFind(normalizeTitle(title));
            if (there != shows.cend() && (year == 0 || year == there.value().second)) {
                n.match = {Release::Episode, {}, there.value().first, there.value().second};
                n.guess = numbered ? Guess::Sure : Guess::NeedsMatch;
            } else if (m_in.known) {
                n.match = m_in.known(r);
                n.guess = !numbered || !n.match.isValid() ? Guess::NeedsMatch : year > 0 && n.match.year == year ? Guess::Sure : Guess::Likely;
            } else {
                n.match = {Release::Episode, {}, titled(title), year};
                n.guess = numbered ? Guess::Likely : Guess::NeedsMatch;
            }
            return;
        }
        r.kind = Release::Movie;
        n.release = r;
        n.what = r.title.isEmpty() ? q("No Title") : r.year == 0 ? q("No Year") : q("Title and Year");
        n.why = r.title.isEmpty() ? q("No title can be read from the name.") : r.year == 0 ? q("There is no year in the name.") : q("Title and year aren't in Jellyfin's form.");
        if (r.title.isEmpty()) return;
        if (m_in.known) {
            n.match = m_in.known(r);
            n.guess = !n.match.isValid() ? Guess::NeedsMatch : r.year > 0 && n.match.year == r.year ? Guess::Sure : r.year > 0 ? Guess::Likely : Guess::NeedsMatch;
        } else if (r.year > 0) {
            n.match = {Release::Movie, {}, titled(r.title), r.year};
            n.guess = Guess::Likely;
        }
    }

    Finding of(Kind k, const Media& m) const      // one of Jellyfin's items
    {
        Finding f;
        f.kind = k;
        f.id = idOf(k, jelly::plainId(m.item.id));
        f.name = m.item.type == QLatin1String("Episode") ? jelly::fullName(m.item) : m.item.name;
        f.year = m.item.year;
        f.item = m.item.id;
        f.itemType = m.item.type;
        f.poster = m.item.poster;
        f.path = m.versions.isEmpty() ? m.item.path : m.versions.first().path();
        place(f);
        return f;
    }
    void place(Finding& f) const                  // which of the folders it is in
    {
        const Folder* best = nullptr;
        for (const Folder& r : m_in.folders)
            if (f.path.startsWith(r.path + QLatin1Char('/')) && (!best || r.path.size() > best->path.size())) best = &r;
        if (!best) {
            f.folder = nameOf(parentOf(f.path)).toString();
            return;
        }
        f.root = best->path;
        f.folder = (best->name.isEmpty() ? nameOf(best->path).toString() : best->name) + parentOf(f.path).mid(best->path.size());
    }

    void facts()
    {
        for (const Media& m : m_in.media) {
            const bool show = m.item.type == QLatin1String("Series");
            if (!show && m.item.type != QLatin1String("Movie")) continue;
            const bool poster = !m.item.poster.isNull(), text = !m.item.overview.isEmpty();
            if (poster && text) continue;
            bool named = false;                           // its name is the reason: it is in that list already
            for (const Version& v : m.versions) named = named || m_named.contains(v.path());
            if (named) continue;
            Finding f = of(Kind::Facts, m);
            f.what = poster ? q("No Description") : text ? q("No Poster") : q("No Poster or Description");
            f.why = isMatched(m.item) ? q("Jellyfin knows the title, but didn't get everything about it.") : q("Jellyfin doesn't know which title this is.");
            m_found << f;
        }
    }

    // ---- missing episodes ----
    struct Season {
        QSet<int> there, told;                            // told: Jellyfin says that it is missing
        QString in;                                       // the show's folder that holds it: a file of it
    };
    struct Show {
        QString id, name, path, item;
        int year = 0;
        std::map<int, Season> seasons;
    };
    // "Dragnet (1951) [imdbid-tt1]" and "Dragnet (1951) [imdbid-tt2]" are two shows.
    static bool otherIds(const QString& a, const QString& b)
    {
        static const QRegularExpression re(q("[\\[{(](imdb|tmdb|tvdb)(?:id)?[-=: ]\\s*([a-z0-9]+)[\\]})]"), QRegularExpression::CaseInsensitiveOption);
        QHash<QString, QString> ids;
        for (auto i = re.globalMatch(nameOf(a).toString()); i.hasNext();) {
            const auto m = i.next();
            ids.insert(m.captured(1).toLower(), m.captured(2).toLower());
        }
        for (auto i = re.globalMatch(nameOf(b).toString()); i.hasNext();) {
            const auto m = i.next();
            if (const QString id = ids.value(m.captured(1).toLower()); !id.isEmpty() && id != m.captured(2).toLower()) return true;
        }
        return false;
    }
    // A show can lie in two of the folders, because one drive is full: it is one show all the same. Here under one key each:
    // Jellyfin's id of the first one, or the path of its first folder.
    QHash<QString, QString> sameShows() const
    {
        QHash<QString, QString> to, first;
        if (m_in.hasMedia) {
            for (const Media& m : m_in.media) {
                if (m.item.type != QLatin1String("Series")) continue;
                QStringList keys;
                for (const char* site : {"Tvdb", "Tmdb", "Imdb"})
                    if (const QString id = m.item.ids.value(q(site)); !id.isEmpty()) keys << q(site) + QLatin1Char(':') + id + QLatin1Char('|') + normalizeTitle(m.item.name);      // (two shows with one id: one of them is matched wrongly)
                if (const QString t = normalizeTitle(m.item.name); m.item.year > 0 && !t.isEmpty()) keys << t + QLatin1Char('|') + QString::number(m.item.year);
                QString one = m.item.id;
                for (const QString& k : std::as_const(keys))
                    if (first.contains(k)) { one = first.value(k); break; }
                for (const QString& k : std::as_const(keys))
                    if (!first.contains(k)) first.insert(k, one);
                to.insert(m.item.id, one);
            }
            return to;
        }
        struct Place { QString path; int year, root; };
        QHash<QString, QList<Place>> titles;
        for (int d = 0; d < m_tree.dirs.size(); ++d) {
            if (m_tree.isRoot(d) || !m_tree.isRoot(m_tree.dirs.at(d).parent) || !holdsFilms(m_tree.kind(d)) || m_tree.kind(d) == QLatin1String("movies")) continue;
            const QString& path = m_tree.dirs.at(d).path;
            QStringView t = nameOf(path);
            int year = 0;
            titleYear(t, &t, &year);
            if (const QString key = normalizeTitle(t.toString()); !key.isEmpty()) titles[key] << Place{path, year, m_tree.dirs.at(d).root};
        }
        for (const QList<Place>& all : std::as_const(titles))
            for (qsizetype i = 1; i < all.size(); ++i) {
                const Place& x = all.at(i);
                // The same year; or one of them has none, and no other one could be meant. Two beside each other need the year,
                // and no two different numbers of one site in their names.
                const auto p = std::find_if(all.cbegin(), all.cbegin() + i, [&x](const Place& o) { return o.year == x.year && (o.root != x.root || (x.year > 0 && !otherIds(o.path, x.path))); });
                if (p != all.cbegin() + i) to.insert(x.path, to.value(p->path, p->path));
                else if (all.size() == 2 && all.at(0).root != x.root && (all.at(0).year == 0 || x.year == 0)) to.insert(x.path, all.at(0).path);
            }
        return to;
    }

    struct Group {
        QString id, name, item;
        int year = 0;
        jelly::Picture poster;
        QList<Version> versions;
        QString type = q("Movie");
    };
    // A show in two folders: a copy for each of them. (Two files of an episode in one folder can be parts or two cuts: left alone.)
    QList<Group> showCopies()
    {
        QList<Group> l;
        QHash<QString, int> at;
        const QHash<QString, QString> same = sameShows();
        // The one a file belongs to, made when it is the first.
        const auto copy = [&](const QString& key, const QString& folder, const Group& as) -> Version& {
            int g = at.value(key, -1);
            if (g < 0) {
                g = int(l.size());
                at.insert(key, g);
                l << as;
                l[g].versions.clear();
            }
            for (Version& v : l[g].versions)
                if (v.folder == folder) return v;
            Version v;
            v.folder = folder;
            l[g].versions << v;
            return l[g].versions.last();
        };
        const auto add = [this](Version& to, int season, int first, int last, const Version& v) {
            for (const Episode& e : std::as_const(to.episodes))
                if (e.path == v.path()) return;
            const int i = fileAt(v.path());
            Episode e{season, first, qBound(first, last, first + 50), v.path(), i >= 0 && file(i).type == 'f' ? file(i).size : v.size, false};
            if (to.episodes.isEmpty() || (to.streams.isEmpty() && !v.streams.isEmpty())) {
                to.container = v.container;
                to.streams = v.streams;
                to.bitRate = v.bitRate;
            }
            if (v.added.isValid() && (!to.added.isValid() || v.added > to.added)) to.added = v.added;
            to.episodes << e;
        };
        if (m_in.hasMedia) {
            QHash<QString, const jelly::Item*> shows;
            for (const Media& m : m_in.media)
                if (m.item.type == QLatin1String("Series")) shows.insert(m.item.id, &m.item);
            for (const Media& m : m_in.media) {
                if (m.item.type != QLatin1String("Episode") || m.missing || m.item.season < 0 || m.item.episode < 0 || m.item.seriesId.isEmpty()) continue;
                const jelly::Item* of = shows.value(m.item.seriesId);
                const QString key = same.value(m.item.seriesId, m.item.seriesId);
                for (const Version& v : m.versions) {
                    const QString folder = showFolder(v.path(), of ? of->path : QString());
                    if (folder.isEmpty() || gone(v.path())) continue;
                    const jelly::Item* first = shows.value(key, of);
                    Version& to = copy(key, folder, {QStringLiteral("show|") + jelly::plainId(key), first ? first->name : m.item.series, first ? first->id : key, first ? first->year : 0, first ? first->poster : m.item.poster, {}, q("Series")});
                    if (to.item.isEmpty()) to.item = m.item.seriesId;
                    add(to, m.item.season, m.item.episode, m.item.episodeEnd, v);
                }
            }
        } else if (m_in.hasFiles) {
            for (int d = 0; d < m_tree.dirs.size(); ++d) {
                const Dir& x = m_tree.dirs.at(d);
                const int own = x.files.isEmpty() || x.hidden || x.disc ? -1 : m_tree.titleFolder(d);
                if (own < 0 || !holdsFilms(m_tree.kind(d)) || m_tree.kind(d) == QLatin1String("movies") || m_tree.inExtras(d)) continue;
                for (const int i : x.files) {
                    const QStringView base = baseOf(nameOf(file(i).path));
                    int s = -1, a = 0, b = 0;
                    if (file(i).type != 'f' || !isVideo(m_tree.endings.at(i)) || m_samples.contains(i) || isExtraFile(base) || !episodeOf(base, &s, &a, &b) || s < 0) continue;
                    const QString& path = m_tree.dirs.at(own).path;
                    const QString key = same.value(path, path);
                    Group as{QStringLiteral("show|") + key, nameOf(key).toString(), {}, 0, {}, {}, q("Series")};
                    QStringView t = nameOf(key);
                    titleYear(t, &t, &as.year);
                    as.name = t.toString();
                    Version v;
                    v.paths = {file(i).path};
                    v.size = file(i).size;
                    v.container = m_tree.endings.at(i);
                    v.added = QDateTime::fromSecsSinceEpoch(file(i).modified);
                    add(copy(key, path, as), s, a, b, v);
                }
            }
        }
        for (Group& g : l) {
            std::sort(g.versions.begin(), g.versions.end(), [this](const Version& a, const Version& b) { const int x = rootOf(a.folder), y = rootOf(b.folder); return x != y ? x < y : a.folder < b.folder; });
            for (Version& v : g.versions)
                std::sort(v.episodes.begin(), v.episodes.end(), [](const Episode& a, const Episode& b) { return std::tie(a.season, a.first, a.path) < std::tie(b.season, b.first, b.path); });
        }
        return l;
    }
    // The folder of the show that a file is in: Jellyfin's, or the first one below the folder looked through. Empty: in none.
    QString showFolder(const QString& path, const QString& series) const
    {
        if (!series.isEmpty() && path.startsWith(series + QLatin1Char('/')) && std::none_of(m_in.folders.cbegin(), m_in.folders.cend(), [&series](const Folder& f) { return f.path == series; })) return series;
        const int r = rootOf(path);
        if (r < 0) return {};
        const QString& root = m_in.folders.at(r).path;
        const QString rest = path.mid(root.size() + 1);
        const qsizetype slash = rest.indexOf(QLatin1Char('/'));
        return slash <= 0 ? QString() : root + QLatin1Char('/') + rest.left(slash);
    }
    static bool episodeOf(QStringView base, int* season, int* first, int* last)
    {
        if (episodeIn(base, season, first, last)) return true;
        const Release r = parseRelease(base + q(".mkv"));
        if (r.kind != Release::Episode) return false;
        *season = r.season;
        *first = r.episode;
        *last = qMax(r.episode, r.lastEpisode);
        return true;
    }
    int rootOf(const QString& path) const
    {
        int best = -1;
        for (int i = 0; i < m_in.folders.size(); ++i)
            if (path.startsWith(m_in.folders.at(i).path + QLatin1Char('/')) && (best < 0 || m_in.folders.at(i).path.size() > m_in.folders.at(best).path.size())) best = i;
        return best;
    }

    void episodes()
    {
        QHash<QString, Show> shows;
        QStringList order;
        const QHash<QString, QString> same = sameShows();
        const auto show = [&](const QString& path) -> Show& {
            const QString id = same.value(path, path);
            if (!shows.contains(id)) order << id;
            return shows[id];
        };
        if (m_in.hasMedia) {
            const QDateTime now = m_in.listing.now > 0 ? QDateTime::fromSecsSinceEpoch(m_in.listing.now) : QDateTime::currentDateTime();
            for (const Media& m : m_in.media) {
                if (m.item.type == QLatin1String("Series")) {
                    Show& s = show(m.item.id);
                    if (same.value(m.item.id, m.item.id) != m.item.id) continue;
                    s.name = m.item.name;
                    s.year = m.item.year;
                    s.path = m.item.path;
                    s.item = m.item.id;
                } else if (m.item.type == QLatin1String("Episode") && m.item.season > 0 && m.item.episode >= 0 && !m.item.seriesId.isEmpty()) {
                    Show& s = show(m.item.seriesId);
                    if (s.name.isEmpty()) s.name = m.item.series;
                    if (s.item.isEmpty()) s.item = same.value(m.item.seriesId, m.item.seriesId);
                    if (!m.missing)
                        for (const Version& v : m.versions)
                            if (!gone(v.path()) && s.seasons[m.item.season].in.isEmpty()) s.seasons[m.item.season].in = v.path();
                    if (m.missing && (!m.item.premiered.isValid() || m.item.premiered > now)) continue;      // not there for anybody yet
                    Season& n = s.seasons[m.item.season];
                    for (int e = m.item.episode; e <= qMax(m.item.episode, qMin(m.item.episodeEnd, m.item.episode + 50)); ++e) (m.missing ? n.told : n.there).insert(e);
                }
            }
        } else {
            for (int d = 0; d < m_tree.dirs.size(); ++d) {
                const Dir& x = m_tree.dirs.at(d);
                const int own = x.files.isEmpty() || x.hidden || x.disc ? -1 : m_tree.titleFolder(d);
                if (own < 0 || !holdsFilms(m_tree.kind(d)) || m_tree.kind(d) == QLatin1String("movies") || m_tree.inExtras(d)) continue;
                for (const int i : x.files) {
                    if (!isVideo(m_tree.endings.at(i)) || m_samples.contains(i)) continue;
                    const QStringView base = baseOf(nameOf(file(i).path));
                    int s = 0, a = 0, b = 0;
                    if (!episodeOf(base, &s, &a, &b) || s <= 0) continue;
                    const QString& path = m_tree.dirs.at(own).path;
                    Show& w = show(path);
                    if (w.name.isEmpty()) {
                        QStringView t = nameOf(path);
                        titleYear(t, &t, &w.year);
                        w.name = t.toString();
                        w.path = path;
                    }
                    for (int e = a; e <= qMin(b, a + 50); ++e) w.seasons[s].there.insert(e);
                    if (w.seasons[s].in.isEmpty()) w.seasons[s].in = file(i).path;
                }
            }
        }
        for (const QString& id : std::as_const(order)) {
            const Show& s = shows[id];
            int before = 0;                               // the last number of the season before
            for (const auto& [number, n] : s.seasons) {
                if (n.there.isEmpty()) continue;
                const int least = *std::min_element(n.there.cbegin(), n.there.cend()), most = *std::max_element(n.there.cbegin(), n.there.cend());
                const int was = std::exchange(before, most);
                if (number >= 1900 || most >= 10000) continue;   // a season for a year, numbered by the day
                const int from = least <= 1 || least > 30 || least == was + 1 ? least : 1;      // (numbers that go on from season to season)
                QList<int> gone;
                for (int e = from; e < most; ++e)
                    if (!n.there.contains(e)) gone << e;
                for (const int e : n.told)
                    if (!n.there.contains(e) && !gone.contains(e)) gone << e;
                if (gone.isEmpty()) continue;
                std::sort(gone.begin(), gone.end());
                Finding f;
                f.kind = Kind::Episodes;
                f.id = idOf(Kind::Episodes, (s.item.isEmpty() ? s.path : jelly::plainId(s.item)) + QLatin1Char('|') + QString::number(number));
                f.name = s.name;
                f.year = s.year;
                f.what = QStringLiteral("Season %1").arg(number);
                f.path = s.path;
                if (const int r = rootOf(n.in); r >= 0 && r != rootOf(s.path + q("/-"))) {      // this season is in the other folder
                    const QString& root = m_in.folders.at(r).path;
                    f.path = root + QLatin1Char('/') + n.in.mid(root.size() + 1).section(QLatin1Char('/'), 0, 0);
                }
                f.item = s.item;
                f.itemType = s.item.isEmpty() ? QString() : q("Series");
                f.count = int(gone.size());
                f.missing = numbersText(gone);
                f.last = most;
                f.why = QStringLiteral("Season %1 has %2, up to episode %3.").arg(number).arg(fmt::countOf(n.there.size(), q("episode"), q("episodes"))).arg(most);
                Finding inside = f;
                inside.path += q("/-");                    // the folder shown is the show's own
                place(inside);
                f.folder = inside.folder;
                f.root = inside.root;
                m_found << f;
            }
        }
    }

    // ---- duplicates: a film in two files, a show in two folders ----
    void twice()
    {
        QList<Group> groups;
        QHash<QString, int> at;
        if (m_in.hasMedia) {
            const auto same = [](const jelly::Item& i) { return i.year > 0 ? normalizeTitle(i.name) + QLatin1Char('|') + QString::number(i.year) : QString(); };
            for (const bool known : {true, false}) {      // those Jellyfin knows first: what it doesn't know joins them by its title
                for (const Media& m : m_in.media) {
                    if (m.item.type != QLatin1String("Movie") || m.versions.isEmpty() || isMatched(m.item) != known) continue;
                    QStringList keys;
                    for (const char* site : {"Tmdb", "Imdb"})
                        if (m.item.ids.contains(q(site))) keys << q(site) + QLatin1Char(':') + m.item.ids.value(q(site));
                    if (keys.isEmpty() && !same(m.item).isEmpty()) keys << same(m.item);
                    int g = -1;
                    for (const QString& k : std::as_const(keys))
                        if (g < 0) g = at.value(k, -1);
                    if (g < 0) {
                        g = int(groups.size());
                        groups << Group{jelly::plainId(m.item.id), m.item.name, m.item.id, m.item.year, m.item.poster, {}, q("Movie")};
                    }
                    for (const QString& k : std::as_const(keys)) at.insert(k, g);
                    if (known && !same(m.item).isEmpty() && !at.contains(same(m.item))) at.insert(same(m.item), g);
                    for (Version v : m.versions) {
                        if (std::any_of(groups.at(g).versions.cbegin(), groups.at(g).versions.cend(), [&v](const Version& o) { return o.path() == v.path(); })) continue;
                        if (gone(v.path())) continue;
                        withParts(v);
                        groups[g].versions << v;
                    }
                }
            }
        } else if (m_in.hasFiles) {
            for (int d = 0; d < m_tree.dirs.size(); ++d) {
                const Dir& x = m_tree.dirs.at(d);
                if (x.hidden || x.disc || x.files.isEmpty() || !holdsFilms(m_tree.kind(d)) || m_tree.kind(d) == QLatin1String("tvshows") || m_tree.kind(d) == QLatin1String("homevideos") || m_tree.inExtras(d)) continue;
                for (const int i : x.files) {
                    const QStringView base = baseOf(nameOf(file(i).path));
                    if (file(i).type != 'f' || !isVideo(m_tree.endings.at(i)) || m_samples.contains(i) || isExtraFile(base) || episodeIn(base)) continue;
                    QStringView t;
                    QString name;
                    int year = 0;
                    if (titleYear(base, &t, &year) || (!m_tree.isRoot(d) && titleYear(nameOf(x.path), &t, &year))) {
                        name = t.toString();
                    } else {
                        const Release r = parseRelease(base + q(".mkv"), m_tree.isRoot(d) ? QString() : nameOf(x.path).toString());
                        if (r.kind != Release::Movie || r.year == 0) continue;
                        name = titled(r.title);
                        year = r.year;
                    }
                    const QString k = normalizeTitle(name) + QLatin1Char('|') + QString::number(year);
                    if (k.startsWith(QLatin1Char('|'))) continue;
                    int g = at.value(k, -1);
                    if (g < 0) {
                        g = int(groups.size());
                        at.insert(k, g);
                        groups << Group{k, name, {}, year, {}, {}, q("Movie")};
                    }
                    Version v;
                    v.paths = {file(i).path};
                    v.size = file(i).size;
                    v.container = m_tree.endings.at(i);
                    v.added = QDateTime::fromSecsSinceEpoch(file(i).modified);
                    withParts(v);
                    if (std::any_of(groups.at(g).versions.cbegin(), groups.at(g).versions.cend(), [&v](const Version& o) { return o.paths.contains(v.path()); })) continue;
                    groups[g].versions << v;
                }
            }
        }
        for (Group& g : groups) {
            if (g.versions.size() < 2) continue;
            for (Version& v : g.versions)                     // (a file that was replaced since Jellyfin's last scan: as large as it is now)
                if (const int i = v.paths.size() == 1 ? fileAt(v.path()) : -1; i >= 0 && file(i).type == 'f' && file(i).size > 0) v.size = file(i).size;
            Finding f;
            f.kind = Kind::Twice;
            f.id = idOf(Kind::Twice, g.id);
            f.name = g.name;
            f.year = g.year;
            f.item = g.item;
            f.itemType = g.item.isEmpty() ? QString() : g.type;
            f.poster = g.poster;
            f.path = g.versions.first().path();
            place(f);
            f.versions = g.versions;
            f.count = int(g.versions.size());
            f.size = couldGo(g.versions, Keep::Better);
            f.what = difference(g.versions);
            QSet<QByteArray> same;
            for (const Version& v : std::as_const(g.versions))
                if (const int i = fileAt(v.path()); i >= 0 && !file(i).which().isEmpty()) {
                    if (same.contains(file(i).which())) f.why = q("Two of these are one file with two names: removing one of them frees no room.");
                    same.insert(file(i).which());
                }
            if (!f.why.isEmpty()) f.size = 0;
            m_found << f;
        }
        QHash<QString, QList<const File*>> in;                // what lies beside the episodes, by folder
        for (const Group& g : showCopies()) {
            if (g.versions.size() < 2) continue;
            if (in.isEmpty())
                for (const File& x : m_in.listing.files)
                    if (x.type == 'f') in[parentOf(x.path)] << &x;
            Finding f;
            f.kind = Kind::Twice;
            f.id = idOf(Kind::Twice, g.id);
            f.name = g.name;
            f.year = g.year;
            f.item = g.versions.first().item.isEmpty() ? QString() : g.item;
            f.itemType = f.item.isEmpty() ? QString() : g.type;
            f.poster = g.poster;
            f.versions = g.versions;
            if (!settle(f)) continue;
            QHash<QByteArray, int> names;                     // one file in two of the copies
            const auto sameOf = [this](const Episode& e) { const int i = fileAt(e.path); return i >= 0 ? file(i).which() : QByteArray(); };
            for (const Version& v : std::as_const(f.versions))
                for (const Episode& e : v.episodes)
                    if (const QByteArray s = sameOf(e); !s.isEmpty()) ++names[s];
            bool linked = false;
            for (Version& v : f.versions)
                for (Episode& e : v.episodes) linked = (e.linked = names.value(sameOf(e)) > 1) || linked;
            if (linked) {
                f.why = q("Some of these are one file with two names: removing one of them frees no room.");
                f.size = couldGo(f.versions, Keep::Better);
            }
            markTexts(f, in);
            place(f);
            QList<int> both;
            for (int i = 0; i < f.versions.size(); ++i) {
                QSet<QString> alone;
                for (const Episode& e : onlyIn(f, i)) alone.insert(e.path);
                for (const Episode& e : f.versions.at(i).episodes)
                    if (!alone.contains(e.path)) both << e.season;
            }
            f.what = both.isEmpty() ? q("Two Folders") : seasonsText(both) + q(" Twice");
            m_found << f;
        }
    }

    int fileAt(const QString& path) const
    {
        const int d = m_tree.find(parentOf(path));
        if (d < 0) return -1;
        for (const int i : m_tree.dirs.at(d).files)
            if (file(i).path == path) return i;
        return -1;
    }

    // Jellyfin still has it, but it isn't on the server any more: the folder it was in was read, and it isn't there.
    bool gone(const QString& path) const
    {
        if (!m_in.hasFiles || !m_in.listing.whole || fileAt(path) >= 0) return false;
        QString below = path, in = parentOf(path);
        while (m_tree.find(in) < 0) {
            below = in;
            in = parentOf(in);
            if (in.size() < 2) return false;                          // (in none of the folders looked through)
        }
        const int d = m_tree.find(in);
        if (m_tree.dirs.at(d).closed || m_in.listing.missing.contains(m_tree.root(d))) return false;
        for (const int i : m_tree.dirs.at(d).files)
            if (file(i).path == below) return false;                  // (a link: what is behind it wasn't looked at)
        return true;
    }

    // A film in several files is one version: all of them stay, or all of them go.
    void withParts(Version& v) const
    {
        QString rest;
        const int d = m_tree.find(parentOf(v.path()));
        if (d < 0 || partIn(baseOf(nameOf(v.path())), &rest) == 0) return;
        std::map<int, int> parts;
        for (const int i : m_tree.dirs.at(d).files) {
            QString other;
            const int n = isVideo(m_tree.endings.at(i)) ? partIn(baseOf(nameOf(file(i).path)), &other) : 0;
            if (n > 0 && other == rest) parts.emplace(n, i);
        }
        if (parts.size() < 2) return;
        v.paths.clear();
        v.size = 0;
        for (const auto& [n, i] : parts) {
            v.paths << file(i).path;
            v.size += file(i).size;
        }
    }

    static QString difference(const QList<Version>& v)
    {
        QStringList names;
        for (const Version& one : v)
            if (const QString t = versionText(one); !names.contains(t)) names << t;
        if (names.size() > 1 && names.removeAll(QString()) > 0) names << q("Other");     // nothing in its name says what it is
        return names.size() < 2 ? (names.value(0).isEmpty() ? q("Same Quality") : QStringLiteral("%1, %2 Times").arg(names.first()).arg(v.size())) : names.join(q(", "));
    }

    // ---- left-over files ----
    void leftOver()
    {
        for (int d = 0; d < m_tree.dirs.size() && !stopped(); ++d) {
            const Dir& x = m_tree.dirs.at(d);
            if (x.hidden || x.disc) continue;
            const bool root = m_tree.isRoot(d);
            const bool films = holdsFilms(m_tree.kind(d)), sure = m_tree.kind(d) != QLatin1String("?");
            if (!root && !x.closedAll) {
                const Dir& p = m_tree.dirs.at(x.parent);
                const bool top = m_tree.isRoot(x.parent);
                const QStringView name = nameOf(x.path);
                bool onlySamples = isSampleFolder(name) && x.dirs == 0 && !x.files.isEmpty(), any = false;
                for (const int i : x.files) {
                    any = any || m_samples.contains(i);
                    onlySamples = onlySamples && (m_samples.contains(i) || (file(i).type == 'f' && isStray(m_tree.endings.at(i), nameOf(file(i).path))));
                }
                const bool empty = x.all == 0 && (top || p.all > 0);
                const bool alone = films && x.all > 0 && x.keepAll == 0 && (sure || x.usualAll) && !isExtras(name) && (top || (p.keep == 0 && p.keepAll > 0)) && !m_tree.inExtras(d);
                if (empty || alone || (onlySamples && any)) {
                    Finding f;
                    f.kind = Kind::LeftOver;
                    f.id = idOf(Kind::LeftOver, x.path);
                    f.name = name.toString();
                    f.path = x.path;
                    f.folder = m_tree.shown(x.parent);
                    f.root = m_tree.root(d);
                    f.isDir = true;
                    f.modified = x.newest;
                    f.count = x.all;
                    f.size = empty ? -1 : x.size;
                    f.what = empty ? q("Empty Folder") : alone ? q("No Film in It") : q("Sample");
                    f.why = empty ? (x.dirs > 0 ? q("There is nothing in it but empty folders.") : q("There is nothing in it."))
                            : alone ? q("There are only pictures and texts in it, and no film or episode beside them.") : q("There is only a sample of the film in it.");
                    inside(d, &f.inside);
                    mayGo(f, x.newest);
                    m_found << f;
                    for (const int i : x.files) m_samples.remove(i);
                    continue;
                }
            }
            QSet<QString> bases;                          // what a picture or a text beside it can belong to
            if (root && films && sure) {
                for (const int i : x.files)
                    if (file(i).type != 'f' || !isStray(m_tree.endings.at(i), nameOf(file(i).path))) bases.insert(baseOf(nameOf(file(i).path)).toString().toLower());
            }
            for (const int i : x.files) {
                const File& f = file(i);
                const QStringView name = nameOf(f.path);
                if (f.type != 'f' || name.startsWith(QLatin1Char('.'))) continue;
                QString what, why;
                if (!half::finishedName(name.toString()).isEmpty()) {
                    what = q("Half Download");
                    why = q("Its ending says that it was never finished. A download program may still want it.");
                } else if (m_samples.contains(i)) {
                    what = q("Sample");
                    why = q("A short piece of the film, much smaller than the film itself.");
                } else if (root && films && sure && isStray(m_tree.endings.at(i), name) && beside(name, bases)) {
                    what = q("Stray File");
                    why = q("There is no film of that name beside it.");
                }
                if (what.isEmpty()) continue;
                Finding l = about(Kind::LeftOver, i, d);
                l.what = what;
                l.why = why;
                mayGo(l, f.modified);
                m_found << l;
            }
        }
    }

    // Beside nothing: a picture or a text of the library's own folder whose name goes with none of the films there.
    static bool beside(QStringView name, const QSet<QString>& bases)
    {
        const QString b = baseOf(name).toString().toLower();
        static const QRegularExpression own(q("^(?:poster|folder|fanart|cover|backdrop|banner|logo|landscape|thumb|art|clearart|clearlogo|disc|tvshow|movie|season.*|thumbs|desktop)\\d*$"));
        if (own.match(b).hasMatch()) return false;
        for (qsizetype n = b.size(); n > 0; --n)
            if ((n == b.size() || !b.at(n).isLetterOrNumber()) && bases.contains(b.left(n))) return false;
        return true;
    }

    void inside(int d, QStringList* names) const
    {
        const QString& of = m_tree.dirs.at(d).path;
        for (int k = d; k < m_tree.dirs.size() && names->size() < 6; ++k) {
            const Dir& x = m_tree.dirs.at(k);
            if (k != d && !x.path.startsWith(of + QLatin1Char('/'))) continue;
            for (const int i : x.files)
                if (names->size() < 6) *names << file(i).path.mid(of.size() + 1);
        }
    }

    // ---- subtitles and what has to be converted ----
    void streams()
    {
        for (const Media& m : m_in.media) {
            if (m.missing || (m.item.type != QLatin1String("Movie") && m.item.type != QLatin1String("Episode"))) continue;
            QSet<QString> subtitles, sound;
            bool looked = false, unknown = false;
            if (!m.versions.isEmpty() && std::all_of(m.versions.cbegin(), m.versions.cend(), [this](const Version& v) { return gone(v.path()); })) continue;
            for (const Version& v : m.versions) {
                if (gone(v.path())) continue;
                looked = looked || !v.streams.isEmpty();
                for (const jelly::Stream& s : v.streams) {
                    if (s.type == QLatin1String("Subtitle")) {
                        const QString l = jelly::language(s.language);
                        unknown = unknown || l == QLatin1String("Unknown");
                        subtitles.insert(l);
                    } else if (s.type == QLatin1String("Audio")) {
                        sound.insert(jelly::language(s.language));
                    }
                }
                const QString heavy = heavyText(v);
                if (heavy.isEmpty()) continue;
                Finding f = of(Kind::Heavy, m);
                f.path = v.path();
                f.id = idOf(Kind::Heavy, v.path());
                f.name = nameOf(v.path()).toString();
                f.size = v.size > 0 ? v.size : -1;
                f.what = heavy;
                f.why = q("Most devices can't play it as it is: the server converts it while it plays.");
                place(f);
                m_found << f;
            }
            if (!looked || unknown || m_in.languages.isEmpty()) continue;    // (one without a language may be the right one)
            QStringList none;
            bool heard = false;
            for (const QString& l : m_in.languages) {
                if (!subtitles.contains(l)) none << l;
                heard = heard || sound.contains(l);
            }
            if (none.isEmpty() || (m_in.onlyForeign && heard)) continue;
            Finding f = of(Kind::Subtitles, m);
            f.size = m.versions.first().size > 0 ? m.versions.first().size : -1;
            f.what = missingText(none);
            QStringList has(subtitles.cbegin(), subtitles.cend());
            has.sort();
            f.why = has.isEmpty() ? q("It has no subtitles at all.") : QStringLiteral("It has subtitles in %1.").arg(has.join(q(", ")));
            m_found << f;
        }
    }

    const Input& m_in;
    Tree m_tree;
    QSet<int> m_samples;
    QHash<QString, bool> m_known;
    QSet<QString> m_named;
    QList<Finding> m_found;
};

int lines(const Version& v)                   // how high the picture is; 0: not known
{
    if (const jelly::Stream* s = v.video(); s && s->width > 0) return s->width >= 3200 ? 2160 : s->width >= 2300 ? 1440 : s->width >= 1800 ? 1080 : s->width >= 1200 ? 720 : qMax(1, s->height);
    const QString n = nameOf(v.path()).toString();
    static const QRegularExpression re(q("(?<![\\p{L}\\p{N}])(?:(2160|1440|1080|720|576|480)[pi]|(4k|uhd))(?![\\p{L}\\p{N}])"), QRegularExpression::CaseInsensitiveOption);
    const auto m = re.match(n);
    return !m.hasMatch() ? 0 : m.captured(1).isEmpty() ? 2160 : m.captured(1).toInt();
}

bool commonCodec(const QString& codec)
{
    static const QStringList common = {q("h264"), q("avc"), q("vp8"), q("vp9")};
    return common.contains(codec.toLower());
}
bool isHdr(const jelly::Stream& v) { return v.range.startsWith(QLatin1String("HDR")) || v.range == QLatin1String("HLG"); }
bool easyVideo(const jelly::Stream& v)
{
    if (v.range.startsWith(QLatin1String("DOVI")) || isHdr(v)) return false;
    return commonCodec(v.codec) && (v.bits <= 8 || v.codec.startsWith(QLatin1String("vp"), Qt::CaseInsensitive));
}
bool easySound(const QString& codec)
{
    const QString c = codec.toLower();
    return !(c == QLatin1String("dts") || c == QLatin1String("dca") || c == QLatin1String("truehd") || c.startsWith(QLatin1String("pcm")) || c.startsWith(QLatin1String("wma")));
}

QJsonArray list(const QStringList& l) { return QJsonArray::fromStringList(l); }
QStringList list(const QJsonValue& v)
{
    QStringList l;
    for (const QJsonValue& x : v.toArray()) l << x.toString();
    return l;
}

QJsonObject toJson(const Version& v)
{
    QJsonObject o{{q("paths"), list(v.paths)}, {q("item"), v.item}, {q("container"), v.container}, {q("size"), v.size}, {q("rate"), v.bitRate}, {q("ticks"), v.ticks}, {q("added"), v.added.toString(Qt::ISODate)}};
    QJsonArray streams;
    for (const jelly::Stream& s : v.streams)
        streams << QJsonObject{{q("type"), s.type}, {q("codec"), s.codec}, {q("language"), s.language}, {q("title"), s.title}, {q("range"), s.range}, {q("width"), s.width}, {q("height"), s.height},
                               {q("channels"), s.channels}, {q("bits"), s.bits}, {q("rate"), s.bitRate}, {q("text"), s.text}, {q("external"), s.external}};
    o[q("streams")] = streams;
    if (v.isShow()) {
        o[q("folder")] = v.folder;
        QJsonArray l;
        for (const Episode& e : v.episodes) l << QJsonArray{e.season, e.first, e.last, e.path, double(e.size), e.linked, e.texts};
        o[q("episodes")] = l;
    }
    return o;
}
Version versionFrom(const QJsonObject& o)
{
    Version v;
    v.paths = list(o.value(q("paths")));
    v.item = o.value(q("item")).toString();
    v.container = o.value(q("container")).toString();
    v.size = o.value(q("size")).toInteger();
    v.bitRate = o.value(q("rate")).toInteger();
    v.ticks = o.value(q("ticks")).toInteger();
    v.added = QDateTime::fromString(o.value(q("added")).toString(), Qt::ISODate);
    v.folder = o.value(q("folder")).toString();
    for (const QJsonValue& x : o.value(q("episodes")).toArray()) {
        const QJsonArray e = x.toArray();
        v.episodes << Episode{e.at(0).toInt(), e.at(1).toInt(), e.at(2).toInt(), e.at(3).toString(), e.at(4).toInteger(), e.at(5).toBool(), e.at(6).toBool()};
    }
    for (const QJsonValue& x : o.value(q("streams")).toArray()) {
        const QJsonObject s = x.toObject();
        jelly::Stream t;
        t.type = s.value(q("type")).toString();
        t.codec = s.value(q("codec")).toString();
        t.language = s.value(q("language")).toString();
        t.title = s.value(q("title")).toString();
        t.range = s.value(q("range")).toString();
        t.width = s.value(q("width")).toInt();
        t.height = s.value(q("height")).toInt();
        t.channels = s.value(q("channels")).toInt();
        t.bits = s.value(q("bits")).toInt();
        t.bitRate = s.value(q("rate")).toInteger();
        t.text = s.value(q("text")).toBool();
        t.external = s.value(q("external")).toBool();
        v.streams << t;
    }
    return v;
}

}  // namespace

bool isVideoName(const QString& file) { return isVideo(ending(file)); }
bool isBesideName(const QString& file)
{
    const QString e = ending(file), base = baseOf(file).toString().toLower();
    return isStray(e, file) || e == QLatin1String("xml") || e == QLatin1String("bif") || (base == QLatin1String("theme") && !isVideo(e));
}
bool isSubtitleName(const QString& file)
{
    static const QSet<QString> all{q("srt"), q("sub"), q("idx"), q("ass"), q("ssa"), q("vtt"), q("smi")};
    return all.contains(ending(file));
}
QString bareName(const QString& file) { return baseOf(file).toString(); }

// ---------------------------------------------------------------------------------------------------------------
// The kinds

const QList<Kind>& kinds()
{
    static const QList<Kind> all = {Kind::Names, Kind::Facts, Kind::Episodes, Kind::Twice, Kind::LeftOver, Kind::Subtitles, Kind::Heavy};
    return all;
}

QString key(Kind k)
{
    static const char* const names[] = {"names", "facts", "episodes", "twice", "leftover", "subtitles", "heavy"};
    return q(names[int(k)]);
}

QString title(Kind k)
{
    static const char* const names[] = {"Names Jellyfin Can't Match", "No Poster or Description", "Missing Episodes", "Duplicates", "Left-Over Files", "Missing Subtitles", "Has to Be Converted"};
    return q(names[int(k)]);
}

QString guessText(Guess g) { return g == Guess::Sure ? q("Sure") : g == Guess::Likely ? q("Likely") : q("Needs a Match"); }

// ---------------------------------------------------------------------------------------------------------------
// The files of the server

QString listCommand(const QStringList& folders)
{
    QStringList outer;                        // one inside of another one is in its list already
    for (const QString& f : folders)
        if (!outer.contains(f) && std::none_of(folders.cbegin(), folders.cend(), [&f](const QString& o) { return o != f && f.startsWith(o + QLatin1Char('/')); })) outer << f;
    QString all;
    for (const QString& f : std::as_const(outer)) all += QLatin1Char(' ') + shellQuote(f);
    return QStringLiteral(
               "LC_ALL=C; export LC_ALL; k_s=0; printf 'T\\t%s\\0' \"$(date +%s)\"; for k_f in") + all + QStringLiteral("; do if [ -d \"$k_f/\" ]; then "
               "find \"$k_f/\" -mindepth 1 \\( -type d \\( -name '.Trash*' -o -name 'lost+found' -o -name '@eaDir' -o -name '#recycle' -o -name '$RECYCLE.BIN' -o -name 'System Volume Information' \\) -prune \\) "
               "-o \\( -type d ! \\( -readable -executable \\) -printf 'x\\t%s\\t%T@\\t%n:%D:%i\\t%p\\0' -prune \\) -o -printf '%y\\t%s\\t%T@\\t%n:%D:%i\\t%p\\0' 2>/dev/null || k_s=1; "
               "[ -r \"$k_f/\" ] && [ -x \"$k_f/\" ] || k_s=1; else printf 'M\\t%s\\0' \"$k_f\"; fi; done; printf 'E\\t%s\\0' \"$k_s\"");
}

Listing parseListing(const QByteArray& output)
{
    Listing l;
    l.files.reserve(output.count('\0'));
    qsizetype at = 0;
    while (at < output.size()) {
        qsizetype end = output.indexOf('\0', at);
        if (end < 0) break;                                // cut off in the middle: that one isn't whole
        const QByteArrayView line = QByteArrayView(output).sliced(at, end - at);
        at = end + 1;
        const qsizetype a = line.indexOf('\t');
        if (a != 1) continue;
        const char type = line.at(0);
        const QByteArrayView rest = line.sliced(2);
        if (type == 'T') {
            l.now = rest.toLongLong();
        } else if (type == 'M') {
            l.missing << QString::fromUtf8(rest);
        } else if (type == 'E') {
            l.whole = true;
            l.gaps = l.gaps || rest.trimmed() != "0";
        } else {
            const qsizetype b = rest.indexOf('\t'), c = b < 0 ? -1 : rest.indexOf('\t', b + 1), d = c < 0 ? -1 : rest.indexOf('\t', c + 1);
            if (d < 0) continue;
            File f;
            f.type = type == 'f' || type == 'd' || type == 'l' || type == 'x' ? type : 'o';
            f.size = type == 'd' || type == 'x' ? 0 : rest.first(b).toLongLong();
            const QByteArrayView time = rest.sliced(b + 1, c - b - 1);
            const qsizetype dot = time.indexOf('.');
            f.modified = (dot < 0 ? time : time.first(dot)).toLongLong();
            const QByteArrayView id = rest.sliced(c + 1, d - c - 1);
            if (type == 'f' && !id.startsWith("1:")) f.same = id.toByteArray();
            if (const qsizetype k = id.indexOf(':'); type == 'f' && k > 0 && !id.endsWith(":0")) f.node = id.sliced(k + 1).toByteArray();
            f.path = QString::fromUtf8(rest.sliced(d + 1));
            l.gaps = l.gaps || type == 'x';
            l.files << f;
        }
    }
    return l;
}

bool isPlain(const QString& path)
{
    for (const QChar c : path)
        if (c == QLatin1Char('\n') || c == QLatin1Char('\r') || c == QLatin1Char('\t') || c == QChar::ReplacementCharacter) return false;
    return path.startsWith(QLatin1Char('/'));
}

QString guessKind(const QString& folder)
{
    const QString n = nameOf(folder).toString().toLower();
    static const QRegularExpression tv(q("(?:^|[^a-z])(?:tv|shows?|series|serien|anime|episodes)(?:$|[^a-z])")), films(q("(?:movies?|films?|filme|kino|cinema)")), other(q("(?:music|musik|photos?|pictures|books?|audiobooks?|comics|podcasts?)"));
    if (tv.match(n).hasMatch()) return q("tvshows");
    if (films.match(n).hasMatch()) return q("movies");
    return other.match(n).hasMatch() ? q("other") : q("?");
}

// ---------------------------------------------------------------------------------------------------------------
// What Jellyfin has

const jelly::Stream* Version::video() const
{
    for (const jelly::Stream& s : streams)
        if (s.type == QLatin1String("Video")) return &s;
    return nullptr;
}
const jelly::Stream* Version::sound() const
{
    for (const jelly::Stream& s : streams)
        if (s.type == QLatin1String("Audio")) return &s;
    return nullptr;
}

Media parseMedia(const QJsonObject& o)
{
    Media m;
    m.item = jelly::parseItem(o);
    m.missing = o.value(q("LocationType")).toString() == QLatin1String("Virtual");
    if (m.missing) return m;
    for (const QJsonValue& x : o.value(q("MediaSources")).toArray()) {
        const QJsonObject s = x.toObject();
        Version v;
        v.item = s.value(q("Id")).toString();
        v.paths = {s.value(q("Path")).toString()};
        v.container = s.value(q("Container")).toString();
        v.size = s.value(q("Size")).toInteger();
        v.bitRate = s.value(q("Bitrate")).toInteger();
        v.ticks = s.value(q("RunTimeTicks")).toInteger();
        v.added = m.item.added;
        for (const QJsonValue& t : s.value(q("MediaStreams")).toArray()) v.streams << jelly::parseStream(t.toObject());
        if (!v.path().isEmpty()) m.versions << v;
    }
    if (m.versions.isEmpty() && !m.item.path.isEmpty() && m.item.type != QLatin1String("Series")) {
        Version v;
        v.item = m.item.id;
        v.paths = {m.item.path};
        v.container = m.item.container;
        v.size = m.item.size;
        v.ticks = m.item.ticks;
        v.added = m.item.added;
        v.streams = m.item.streams;
        m.versions << v;
    }
    return m;
}

// ---------------------------------------------------------------------------------------------------------------
// The findings

QList<Finding> look(const Input& in) { return Look(in).run(); }

QStringList versionNames(const QList<Version>& all)
{
    QStringList plain, sized;
    if (!all.isEmpty() && all.first().isShow()) {             // (their folders' names are long, and often the same)
        static const QStringList names{q("the First One"), q("the Second One"), q("the Third One")};
        for (int i = 0; i < all.size(); ++i) plain << (i < names.size() ? names.at(i) : QStringLiteral("Number %1").arg(i + 1));
        return plain;
    }
    for (const Version& v : all) {
        const QString t = versionText(v);
        plain << (t.isEmpty() ? QStringLiteral("File %1").arg(plain.size() + 1) : t);
    }
    for (int i = 0; i < plain.size(); ++i) sized << (plain.count(plain.at(i)) > 1 ? QStringLiteral("%1 (%2)").arg(plain.at(i), fmt::size(all.at(i).size)) : plain.at(i));
    const auto alike = [](QStringList l) { return l.removeDuplicates() > 0; };
    if (!alike(plain)) return plain;
    if (!alike(sized)) return sized;
    for (int i = 0; i < plain.size(); ++i) plain[i] = QStringLiteral("File %1").arg(i + 1);
    return plain;
}

QString versionText(const Version& v)
{
    const int h = lines(v);
    QStringList l;
    if (h > 0) l << (h == 2160 ? q("4K") : QStringLiteral("%1p").arg(h >= 1080 || h == 720 ? h : h > 480 ? 576 : 480));
    const QString n = baseOf(nameOf(v.path())).toString();
    static const QRegularExpression flat(q("(?<![\\p{L}\\p{N}])(?:3d|h-?sbs|sbs|h-?ou|half-?sbs|half-?ou)(?![\\p{L}\\p{N}])"), QRegularExpression::CaseInsensitiveOption);
    if (flat.match(n).hasMatch()) l << q("3D");
    static const QList<QPair<QRegularExpression, QString>> cuts = [] {
        QList<QPair<QRegularExpression, QString>> c;
        for (const auto& [re, text] : QList<QPair<const char*, const char*>>{{"director'?s'?[ ._-]*cut", "Director's Cut"}, {"extended", "Extended"}, {"unrated", "Unrated"}, {"theatrical", "Theatrical"},
                                                                             {"final[ ._-]*cut", "Final Cut"}, {"remastered", "Remastered"}, {"restored", "Restored"}, {"coloriz?s?ed", "Colorized"}, {"imax", "IMAX"}})
            c << qMakePair(QRegularExpression(QStringLiteral("(?<![\\p{L}\\p{N}])%1(?![\\p{L}\\p{N}])").arg(q(re)), QRegularExpression::CaseInsensitiveOption), q(text));
        return c;
    }();
    for (const auto& [re, text] : cuts)
        if (re.match(n).hasMatch()) l << text;
    if (v.paths.size() > 1 && !v.isShow()) l << QStringLiteral("in %1 Parts").arg(v.paths.size());
    return l.join(QLatin1Char(' '));
}

QString numbersText(QList<int> n)
{
    std::sort(n.begin(), n.end());
    QStringList l;
    for (qsizetype i = 0; i < n.size();) {
        qsizetype k = i;
        while (k + 1 < n.size() && n.at(k + 1) == n.at(k) + 1) ++k;
        if (k - i >= 2) l << QStringLiteral("%1 to %2").arg(n.at(i)).arg(n.at(k));
        else
            for (qsizetype j = i; j <= k; ++j) l << QString::number(n.at(j));
        i = k + 1;
    }
    if (l.size() < 2) return l.join(QString());
    const QString last = l.takeLast();
    return l.join(q(", ")) + q(" and ") + last;
}

QList<int> numbersIn(const QString& text)
{
    QList<int> l;
    static const QRegularExpression re(q("(\\d+)(?: to (\\d+))?"));
    for (auto i = re.globalMatch(text); i.hasNext();) {
        const auto m = i.next();
        const int from = m.captured(1).toInt(), to = m.captured(2).isEmpty() ? from : m.captured(2).toInt();
        for (int n = from; n <= to && l.size() < 10000; ++n) l << n;
    }
    return l;
}

QString gapText(const Finding& f)
{
    return QStringLiteral("%1, %2, %3 %4").arg(f.name, f.what, numbersIn(f.missing).size() == 1 ? q("Episode") : q("Episodes"), f.missing);
}

QString aroundText(const Finding& f)
{
    const QList<int> gone = numbersIn(f.missing);
    if (gone.size() != 1 || f.last <= 0) return f.why.endsWith(QLatin1Char('.')) ? f.why.chopped(1) : f.why;
    const int e = gone.first(), before = e - 1 >= 1 && e - 1 <= f.last ? e - 1 : 0, after = e + 1 <= f.last ? e + 1 : 0;
    if (before && after) return QStringLiteral("Episodes %1 and %2 are there, this one isn't").arg(before).arg(after);
    if (before || after) return QStringLiteral("Episode %1 is there, this one isn't").arg(qMax(before, after));
    return QStringLiteral("The season goes up to episode %1, this one isn't there").arg(f.last);
}

QString searchWords(const Finding& f, int episode)
{
    // As such files are named: small letters without signs. "Grey's Anatomy (2005)": "greys anatomy".
    QStringView title = f.name;
    titleYear(title, &title);
    QString plain;
    for (const QChar c : title.toString().normalized(QString::NormalizationForm_D)) {
        if (c.category() == QChar::Mark_NonSpacing || c == QLatin1Char('\'') || c == QChar(0x2019) || c == QLatin1Char('.')) continue;
        if (c == QLatin1Char('&')) plain += q(" and ");
        else plain += c.isLetterOrNumber() ? c.toLower() : QLatin1Char(' ');
    }
    const int season = f.what.section(QLatin1Char(' '), 1).toInt();
    plain = plain.normalized(QString::NormalizationForm_C).simplified() + QStringLiteral(" s%1").arg(season, 2, 10, QLatin1Char('0'));
    return episode > 0 ? plain + QStringLiteral("e%1").arg(episode, 2, 10, QLatin1Char('0')) : plain;
}

bool playsVideo(const jelly::Stream& v) { return easyVideo(v); }
bool playsSound(const QString& codec) { return easySound(codec); }

QStringList languagesOf(const Finding& f)
{
    if (f.kind != Kind::Subtitles || !f.what.startsWith(q("No "))) return {};
    QString s = f.what.mid(3);
    return s.replace(q(" or "), q(", ")).split(q(", "), Qt::SkipEmptyParts);
}

Finding without(const Finding& f, const QString& language)
{
    Finding r = f;
    QStringList l = languagesOf(f);
    l.removeAll(language);
    r.what = l.isEmpty() ? QString() : missingText(l);
    r.why = QStringLiteral("It has subtitles in %1.").arg(language);
    return r;
}

QString heavyText(const Version& v)
{
    if (const jelly::Stream* s = v.video(); s && !s->codec.isEmpty() && !easyVideo(*s)) {
        const QString codec = pictureCodec(*s, v.container);
        if (s->range.startsWith(QLatin1String("DOVI"))) return QStringLiteral("Video, %1 Dolby Vision").arg(codec);
        if (isHdr(*s)) return QStringLiteral("Video, %1 HDR").arg(codec);
        return s->bits > 8 ? QStringLiteral("Video, %1 %2-bit").arg(codec).arg(s->bits) : QStringLiteral("Video, %1").arg(codec);
    }
    const jelly::Stream* hard = nullptr;
    bool easy = false, sound = false;
    for (const jelly::Stream& s : v.streams) {
        if (s.type != QLatin1String("Audio")) continue;
        sound = true;
        if (playsSound(s.codec)) easy = true;              // another one that plays: Jellyfin takes that one
        else if (!hard) hard = &s;
    }
    if (sound && !easy && hard) {
        const QString channels = hard->channels == 8 ? q(" 7.1") : hard->channels == 6 ? q(" 5.1") : QString();
        const QString codec = hard->codec.compare(QLatin1String("truehd"), Qt::CaseInsensitive) == 0 ? q("TrueHD") : jelly::codecName(hard->codec);
        return QStringLiteral("Sound, %1%2").arg(codec, channels);
    }
    bool pictures = false, text = false;
    for (const jelly::Stream& s : v.streams) {
        if (s.type != QLatin1String("Subtitle")) continue;
        (s.text ? text : pictures) = true;
    }
    return pictures && !text ? q("Subtitles, pictures instead of text") : QString();
}

// ---------------------------------------------------------------------------------------------------------------
// Which devices play it as it is

QString deviceName(Device d) { return d == Device::Tv ? q("TV") : d == Device::Phone ? q("Phone") : q("Browser"); }

QString deviceTip(Device d)
{
    return d == Device::Tv      ? q("A 4K television of the last years, or a box or stick at one.")
           : d == Device::Phone ? q("A phone or tablet with Jellyfin's app.")
                                : q("Jellyfin in a browser, on any computer.");
}

QString pictureCodec(const jelly::Stream& s, const QString& container)
{
    return container.contains(QLatin1String("avi"), Qt::CaseInsensitive) && s.codec == QLatin1String("mpeg4") ? q("Xvid") : jelly::codecName(s.codec);
}

QString soundCodec(const QString& codec)
{
    static const QHash<QString, QString> h = {{q("ac3"), q("AC-3")}, {q("eac3"), q("E-AC-3")}, {q("truehd"), q("TrueHD")}, {q("mlp"), q("MLP")}, {q("wmapro"), q("WMA Pro")}, {q("wmalossless"), q("WMA Lossless")}, {q("wmav1"), q("WMA")}};
    const QString c = codec.toLower();
    if (c.startsWith(QLatin1String("pcm"))) return q("LPCM");
    return h.value(c, jelly::codecName(c));
}

namespace {

QString listed(QStringList l, const QString& last)     // "HEVC and TrueHD"
{
    if (l.size() < 2) return l.join(QString());
    const QString end = l.takeLast();
    return l.join(q(", ")) + last + end;
}

Fit yes(const QString& text = q("Yes")) { return {Fit::Yes, text, {}}; }
Fit no(const QString& what) { return {Fit::No, QStringLiteral("No %1").arg(what), what}; }

Fit picturePlays(Device d, const jelly::Stream& s, const QString& container)
{
    const QString c = s.codec.toLower(), name = pictureCodec(s, container);
    const bool hevc = c == QLatin1String("hevc") || c == QLatin1String("h265"), av1 = c == QLatin1String("av1");
    if (c.isEmpty()) return yes();
    if (d == Device::Browser) {
        if (easyVideo(s)) return yes();
        if (!commonCodec(c)) return no(name);
        return no(s.range.startsWith(QLatin1String("DOVI")) ? q("Dolby Vision") : isHdr(s) ? q("HDR") : QStringLiteral("%1-bit %2").arg(s.bits).arg(name));
    }
    const bool taken = commonCodec(c) || hevc || av1 || (d == Device::Tv && (c == QLatin1String("mpeg2video") || c == QLatin1String("vc1")));
    if (!taken) return no(name);
    if (s.range == QLatin1String("DOVI")) return no(q("Dolby Vision"));   // (the kind that has nothing else for a screen without it)
    if (s.bits > 8 && (c == QLatin1String("h264") || c == QLatin1String("avc"))) return no(QStringLiteral("%1-bit %2").arg(s.bits).arg(name));
    if (d == Device::Phone && (s.width > 2048 || s.height > 2048 || (s.width > 0 && qMin(s.width, s.height) > 1200))) {
        const QString text = QStringLiteral("%1 is too large").arg(jelly::pictureSize(s.width, s.height));
        return {Fit::No, text, text};
    }
    return yes();
}

bool soundPlays(Device d, const QString& codec)
{
    const QString c = codec.toLower();
    if (d == Device::Browser) return easySound(c) && c != QLatin1String("ac3") && c != QLatin1String("eac3");
    if (easySound(c)) return true;
    if (c.startsWith(QLatin1String("wma"))) return false;
    return d == Device::Tv || c != QLatin1String("truehd");
}

Fit soundFit(Device d, const Version& v)
{
    QList<const jelly::Stream*> all;                      // the one that is taken first, first
    for (const jelly::Stream& s : v.streams)
        if (s.type == QLatin1String("Audio")) all << &s;
    if (all.isEmpty()) return {};
    std::stable_partition(all.begin(), all.end(), [](const jelly::Stream* s) { return s->first; });
    if (soundPlays(d, all.first()->codec)) return yes();
    for (const jelly::Stream* s : std::as_const(all))
        if (soundPlays(d, s->codec)) return yes(QStringLiteral("%1 track").arg(soundCodec(s->codec)));
    QStringList names;
    for (const jelly::Stream* s : std::as_const(all))
        if (const QString n = soundCodec(s->codec); !names.contains(n)) names << n;
    return {Fit::No, QStringLiteral("No %1").arg(listed(names, q(" or "))), names.first()};
}

Fit subtitleFit(Device d, const Version& v)
{
    QStringList text, pictures;
    bool any = false, hasText = false;
    for (const jelly::Stream& s : v.streams) {
        if (s.type != QLatin1String("Subtitle")) continue;
        any = true;
        hasText = hasText || s.text;
        QStringList& to = s.text ? text : pictures;
        if (const QString n = jelly::language(s.language); !to.contains(n)) to << n;
    }
    if (!any) return {};
    pictures.removeIf([&text](const QString& n) { return text.contains(n); });
    if (d != Device::Browser || pictures.isEmpty()) return yes();
    // There is text as well: it plays, and only who turns these on has them put into the picture.
    const bool named = !pictures.contains(q("Unknown"));
    const QString said = !named ? q("Pictures have to be converted") : pictures.size() == 1 ? QStringLiteral("%1 has to be converted").arg(pictures.first())
                         : pictures.size() == 2 ? QStringLiteral("%1 have to be converted").arg(listed(pictures, q(" and "))) : QStringLiteral("%1 languages have to be converted").arg(pictures.size());
    return {hasText ? Fit::Note : Fit::No, said, hasText ? QString() : q("picture subtitles")};
}

}  // namespace

QList<Plays> playsOn(const Version& v)
{
    QList<Plays> l;
    if (!v.video() && !v.sound()) return l;
    for (const Device d : {Device::Tv, Device::Phone, Device::Browser}) {
        Plays p;
        p.device = d;
        if (const jelly::Stream* s = v.video()) p.picture = picturePlays(d, *s, v.container);
        p.sound = soundFit(d, v);
        p.subtitles = subtitleFit(d, v);
        l << p;
    }
    return l;
}

QString Plays::why() const
{
    QStringList what;
    const bool large = picture.how == Fit::No && picture.what == picture.text;   // a sentence of its own
    if (picture.how == Fit::No && !large) what << picture.what;
    if (sound.how == Fit::No) what << sound.what;
    if (subtitles.how == Fit::No) what << subtitles.what;
    if (!large) return what.isEmpty() ? QString() : q("no ") + listed(what, q(" or "));
    return what.isEmpty() ? picture.text : picture.text + q(", no ") + listed(what, q(" or "));
}

int playing(const QList<Plays>& all) { return int(std::count_if(all.cbegin(), all.cend(), [](const Plays& p) { return p.whole(); })); }

bool muchShorter(const Version& v, const QList<Version>& all)
{
    qint64 most = 0;
    for (const Version& x : all) most = qMax(most, x.ticks);
    return v.ticks > 0 && v.ticks < most / 4 * 3;
}

int keepFirst(const QList<Version>& v, Keep rule)
{
    int best = 0;
    const auto each = [](const Version& x) { return x.isShow() ? x.size / qMax(qsizetype(1), x.episodes.size()) : x.size; };     // (of a show: an episode)
    const auto better = [rule, &v, each](const Version& a, const Version& b) {  // a instead of b
        // Whatever the rule is: what isn't the whole film is never the one that stays.
        if (const bool sa = muchShorter(a, v), sb = muchShorter(b, v); sa != sb) return sb;
        if (rule == Keep::Smaller && each(a) != each(b)) return each(a) > 0 && (each(b) <= 0 || each(a) < each(b));
        if (rule == Keep::Newer && a.added != b.added) return a.added.isValid() && (!b.added.isValid() || a.added > b.added);
        if (rule == Keep::Plays && heavyText(a).isEmpty() != heavyText(b).isEmpty()) return heavyText(a).isEmpty();
        const int la = lines(a), lb = lines(b);
        if (la != lb) return la > lb;
        if (a.episodes.size() != b.episodes.size()) return a.episodes.size() > b.episodes.size();
        const qint64 ra = a.bitRate > 0 ? a.bitRate : a.size, rb = b.bitRate > 0 ? b.bitRate : b.size;
        return ra > rb;
    };
    for (int i = 1; i < v.size(); ++i)
        if (better(v.at(i), v.at(best))) best = i;
    return best;
}

qint64 couldGo(const QList<Version>& v, Keep rule)
{
    const int keep = v.isEmpty() ? 0 : keepFirst(v, rule);
    qint64 all = 0;
    Finding f;
    f.kind = Kind::Twice;
    f.versions = v;
    const bool show = isShow(f);
    for (int i = 0; i < v.size(); ++i)
        if (i != keep) all += show ? goingOf(f, i, others(f, keep)).size : v.at(i).size;
    return all;
}

// ---------------------------------------------------------------------------------------------------------------
// New names

QString newName(const Finding& f)
{
    const QString e = ending(nameOf(f.path));
    if (!f.match.isValid() || e.isEmpty()) return {};
    const QString suffix = f.path.right(e.size());         // as it is written
    return jellyfinPath(f.match, f.release, suffix, false).section(QLatin1Char('/'), 1);
}

Plan renamePlan(const QList<Finding>& wanted, const QList<File>& all)
{
    Plan p;
    QHash<QString, QStringList> in;                        // what is in a folder: names
    QSet<QString> there;
    for (const File& f : all) {
        there.insert(f.path);
        in[parentOf(f.path)] << nameOf(f.path).toString();
    }
    QSet<QString> made, sources, targets;
    for (const Finding& w : wanted) sources.insert(w.path);

    // A film split into parts keeps them apart.
    QHash<QString, int> times;
    for (const Finding& w : wanted) ++times[w.root + QLatin1Char('/') + newName(w)];

    struct Step {
        const Finding* of;
        QString to;                                        // its place afterwards
    };
    QHash<QString, QList<Step>> byFolder;                  // by the title's own folder now; with a slash at its end: it is in none
    QStringList order;
    for (const Finding& w : wanted) {
        const QString name = newName(w);
        if (w.root.isEmpty() || !w.path.startsWith(w.root + QLatin1Char('/'))) { p.problems.insert(w.path, q("It isn't in one of the folders looked through.")); continue; }
        if (!isPlain(w.path)) { p.problems.insert(w.path, q("Its name has a line break or a character that can't be read, so Packrat leaves it alone.")); continue; }
        if (!w.match.isValid()) { p.problems.insert(w.path, q("It needs a match first.")); continue; }
        if (name.isEmpty()) { p.problems.insert(w.path, q("It needs a season and an episode number first.")); continue; }
        QString to = w.root + QLatin1Char('/') + name;
        if (times.value(to) > 1) {
            const int part = partIn(baseOf(nameOf(w.path)));
            if (part > 0) to.insert(to.size() - ending(nameOf(to)).size() - 1, QStringLiteral("-part%1").arg(part));
        }
        const QString below = w.path.mid(w.root.size() + 1);
        const QString own = below.contains(QLatin1Char('/')) ? w.root + QLatin1Char('/') + below.section(QLatin1Char('/'), 0, 0) : QString();
        const QString k = own.isEmpty() ? w.root + QLatin1Char('/') : own;       // (loose in this folder: each has its own)
        if (!byFolder.contains(k)) order << k;
        byFolder[k] << Step{&w, to};
    }

    const auto isThere = [&](const QString& path) { return (there.contains(path) && !sources.contains(path)) || targets.contains(path); };
    const auto folder = [&](const QString& path, const QString& root) {       // made if it isn't there, with those around it
        QStringList need;
        for (QString f = path; f.size() > root.size() && !there.contains(f) && !made.contains(f); f = parentOf(f)) need.prepend(f);
        for (const QString& f : std::as_const(need)) {
            made.insert(f);
            p.folders << f;
        }
    };
    // The file, and what is beside it under the same name: its subtitles, its picture. at: where they go in this step.
    const auto move = [&](const Step& s, const QString& at, const QString& finalFolder) {
        const QString from = s.of->path, old = baseOf(nameOf(from)).toString(), now = baseOf(nameOf(s.to)).toString();
        const QString to = at + QLatin1Char('/') + nameOf(s.to).toString();
        if (isThere(s.to) || targets.contains(to)) { p.problems.insert(from, q("A file with the new name is there already.")); return false; }
        targets.insert(s.to);
        targets.insert(to);
        if (from != to) p.moves << Move{from, to, false};
        p.shown << Move{from, s.to, false};
        const QString dir = parentOf(from);
        for (const QString& n : in.value(dir)) {
            const QString one = dir + QLatin1Char('/') + n;
            if (one == from || sources.contains(one) || n.size() <= old.size() || !n.startsWith(old) || n.at(old.size()).isLetterOrNumber() || isVideo(ending(n)) || !isPlain(one)) continue;
            if (there.contains(one + q("/."))) continue;
            const QString its = now + n.mid(old.size());
            if (isThere(finalFolder + QLatin1Char('/') + its) || targets.contains(at + QLatin1Char('/') + its)) continue;
            targets.insert(finalFolder + QLatin1Char('/') + its);
            targets.insert(at + QLatin1Char('/') + its);
            if (one != at + QLatin1Char('/') + its) p.moves << Move{one, at + QLatin1Char('/') + its, false};
            p.shown << Move{one, finalFolder + QLatin1Char('/') + its, false};
        }
        return true;
    };

    for (const QString& k : std::as_const(order)) {
        const QList<Step>& steps = byFolder[k];
        const QString own = k.endsWith(QLatin1Char('/')) ? QString() : k;
        const QString root = steps.first().of->root;
        const auto titleOf = [&root](const Step& s) { return root + QLatin1Char('/') + s.to.mid(root.size() + 1).section(QLatin1Char('/'), 0, 0); };
        const QString title = titleOf(steps.first());
        bool one = !own.isEmpty(), others = false;
        for (const Step& s : steps) one = one && titleOf(s) == title;
        if (one && own != title) {                         // is everything in there this film or this show?
            for (const File& f : all)
                if (f.type != 'd' && f.path.startsWith(own + QLatin1Char('/')) && isVideo(ending(nameOf(f.path))) && !sources.contains(f.path) && !isExtraFile(baseOf(nameOf(f.path))) &&
                    !hasWord(nameOf(f.path), QLatin1StringView("sample")) && !isExtras(nameOf(parentOf(f.path)))) others = true;
        }
        const bool tv = steps.first().of->match.kind == Release::Episode;
        if (one && (own == title || (!others && !there.contains(title) && !targets.contains(title)))) {
            // The folder becomes the title's: everything else in it comes along.
            bool any = false;
            for (const Step& s : steps) {
                const QString below = parentOf(s.to).mid(title.size());         // "/Season 01"
                const QString at = own + below;
                if (!below.isEmpty()) folder(at, root);
                any = move(s, at, title + below) || any;
            }
            if (any && own != title) {
                p.moves << Move{own, title, true};
                targets.insert(title);
                ++p.foldersRenamed;
            }
            continue;
        }
        for (Step s : steps) {
            if (tv && others && !own.isEmpty()) s.to = own + s.to.mid(titleOf(s).size());                 // the show stays together in its folder
            const QString at = parentOf(s.to);
            if (isThere(s.to)) { p.problems.insert(s.of->path, q("A file with the new name is there already.")); continue; }
            folder(at, root);
            move(s, at, at);
        }
    }
    return p;
}

// ---------------------------------------------------------------------------------------------------------------
// Before something goes to the Trash

QString stillCommand(const QStringList& paths)
{
    QString all = QStringLiteral(
        "LC_ALL=C; export LC_ALL; printf 'NOW\\t%s\\n' \"$(date +%s)\"; k_n=0; "
        "k_is() { if [ -L \"$1\" ]; then printf '%s\\tl\\n' \"$k_n\"; elif [ -d \"$1\" ]; then k_d=$(find \"$1/\" \\( -type d ! \\( -readable -executable \\) -printf 'X 0 0\\n' -prune \\) -o -printf '%y %s %T@\\n' 2>/dev/null | "
        "awk '$1 == \"X\" { x = 1; next } $1 != \"d\" { n++; s += $2 } int($3) > m { m = int($3) } END { printf \"%.0f\\t%.0f\\t%.0f\\t%d\", n, s, m, x }'); printf '%s\\td\\t%s\\n' \"$k_n\" \"$k_d\"; "
        "elif [ -f \"$1\" ]; then printf '%s\\tf\\t%s\\n' \"$k_n\" \"$(stat -c '%s %Y %d:%i' -- \"$1\")\"; elif [ -e \"$1\" ]; then printf '%s\\to\\n' \"$k_n\"; else printf '%s\\t-\\n' \"$k_n\"; fi; k_n=$((k_n+1)); }; ");
    for (const QString& p : paths) all += QStringLiteral("k_is ") + shellQuote(p) + QStringLiteral("; ");
    return all + QStringLiteral("printf 'END\\n'");
}

QList<Seen> seenNow(int paths, const QByteArray& output, qint64* now)
{
    QList<Seen> l(paths);
    *now = 0;
    for (const QByteArray& line : output.split('\n')) {
        const QList<QByteArray> t = line.split('\t');
        if (t.value(0) == "NOW") {
            *now = t.value(1).toLongLong();
            continue;
        }
        bool number = false;
        const int i = t.value(0).toInt(&number);
        if (!number || i < 0 || i >= paths || t.value(1).size() != 1) continue;
        Seen s;
        s.type = t.at(1).at(0);
        if (s.type == 'd') {
            if (t.size() < 6) continue;
            s.count = t.at(2).toInt();
            s.size = t.at(3).toLongLong();
            s.modified = t.at(4).toLongLong();
            s.closed = t.at(5).trimmed() != "0";
        } else if (s.type == 'f') {
            const QList<QByteArray> x = t.value(2).split(' ');
            if (x.size() < 2) continue;
            s.size = x.at(0).toLongLong();
            s.modified = x.at(1).toLongLong();
            s.file = QString::fromLatin1(x.value(2).trimmed());
        }
        l[i] = s;
    }
    return l;
}

QHash<QString, QString> changedSince(const QList<Finding>& wanted, const QByteArray& output)
{
    QHash<QString, QString> stay;
    qint64 now = 0;
    const QList<Seen> seen = seenNow(int(wanted.size()), output, &now);
    for (int i = 0; i < wanted.size(); ++i) {
        const Finding& f = wanted.at(i);
        const Seen& s = seen.at(i);
        QString why;
        if (now <= 0 || s.type == '?') why = q("It couldn't be looked at again.");
        else if (s.type == '-') why = q("It isn't there any more.");
        else if (s.type != (f.isDir ? 'd' : 'f')) why = q("It isn't what it was at the check.");
        else if (s.closed) why = q("Not everything in it can be read.");
        else if (f.isDir && s.count != f.count) why = q("Something in it changed since the check.");
        else if (s.modified > now - kFresh) why = f.isDir ? q("Something in it changed a moment ago.") : q("It changed a moment ago: something may still be writing it.");
        else if (s.size != qMax(qint64(0), f.size) || s.modified != f.modified) why = f.isDir ? q("Something in it changed since the check.") : q("It changed since the check.");
        if (!why.isEmpty()) stay.insert(f.path, why);
    }
    return stay;
}

// ---------------------------------------------------------------------------------------------------------------
// What is kept

QJsonObject Finding::toJson() const
{
    QJsonObject o{{q("kind"), check::key(kind)}, {q("id"), id}, {q("name"), name}};
    const auto text = [&o](const char* k, const QString& v) { if (!v.isEmpty()) o.insert(q(k), v); };
    text("what", what);
    text("folder", folder);
    text("path", path);
    text("root", root);
    text("why", why);
    text("item", item);
    text("type", itemType);
    text("cannot", cannot);
    text("missing", missing);
    if (last > 0) o[q("last")] = last;
    if (!poster.isNull()) o.insert(q("poster"), QJsonObject{{q("item"), poster.item}, {q("kind"), poster.kind}, {q("tag"), poster.tag}});
    if (year > 0) o.insert(q("year"), year);
    if (isDir) o.insert(q("dir"), true);
    if (busy) o.insert(q("busy"), true);
    if (size >= 0) o.insert(q("size"), size);
    if (modified > 0) o.insert(q("modified"), modified);
    if (count != 1) o.insert(q("count"), count);
    if (!inside.isEmpty()) o.insert(q("inside"), list(inside));
    if (kind == Kind::Names) {
        o.insert(q("guess"), int(guess));
        o.insert(q("match"), match.toJson());
        o.insert(q("release"), QJsonObject{{q("kind"), int(release.kind)}, {q("title"), release.title}, {q("year"), release.year}, {q("season"), release.season}, {q("episode"), release.episode}, {q("last"), release.lastEpisode}});
    }
    QJsonArray v;
    for (const Version& one : versions) v << check::toJson(one);
    if (!v.isEmpty()) o.insert(q("versions"), v);
    return o;
}

Finding Finding::fromJson(const QJsonObject& o)
{
    Finding f;
    for (const Kind k : kinds())
        if (check::key(k) == o.value(q("kind")).toString()) f.kind = k;
    f.id = o.value(q("id")).toString();
    f.name = o.value(q("name")).toString();
    f.what = o.value(q("what")).toString();
    f.folder = o.value(q("folder")).toString();
    f.path = o.value(q("path")).toString();
    f.root = o.value(q("root")).toString();
    f.why = o.value(q("why")).toString();
    f.item = o.value(q("item")).toString();
    f.itemType = o.value(q("type")).toString();
    f.cannot = o.value(q("cannot")).toString();
    f.missing = o.value(q("missing")).toString();
    f.last = o.value(q("last")).toInt();
    const QJsonObject picture = o.value(q("poster")).toObject();
    f.poster = {picture.value(q("item")).toString(), picture.value(q("kind")).toString(), picture.value(q("tag")).toString()};
    f.year = o.value(q("year")).toInt();
    f.isDir = o.value(q("dir")).toBool();
    f.busy = o.value(q("busy")).toBool();
    f.size = o.value(q("size")).toInteger(-1);
    f.modified = o.value(q("modified")).toInteger();
    f.count = o.value(q("count")).toInt(1);
    f.inside = list(o.value(q("inside")));
    f.guess = Guess(qBound(0, o.value(q("guess")).toInt(2), 2));
    f.match = MediaMatch::fromJson(o.value(q("match")).toObject());
    const QJsonObject r = o.value(q("release")).toObject();
    f.release.kind = Release::Kind(qBound(0, r.value(q("kind")).toInt(), 2));
    f.release.title = r.value(q("title")).toString();
    f.release.year = r.value(q("year")).toInt();
    f.release.season = r.value(q("season")).toInt(-1);
    f.release.episode = r.value(q("episode")).toInt(-1);
    f.release.lastEpisode = r.value(q("last")).toInt(-1);
    for (const QJsonValue& v : o.value(q("versions")).toArray()) f.versions << versionFrom(v.toObject());
    return f;
}

QJsonObject Ignored::toJson() const
{
    return {{q("kind"), check::key(kind)}, {q("id"), id}, {q("name"), name}, {q("folder"), folder}, {q("what"), what}, {q("since"), since.toString(Qt::ISODate)}};
}
Ignored Ignored::fromJson(const QJsonObject& o)
{
    Ignored i;
    for (const Kind k : kinds())
        if (check::key(k) == o.value(q("kind")).toString()) i.kind = k;
    i.id = o.value(q("id")).toString();
    i.name = o.value(q("name")).toString();
    i.folder = o.value(q("folder")).toString();
    i.what = o.value(q("what")).toString();
    i.since = QDateTime::fromString(o.value(q("since")).toString(), Qt::ISODate);
    return i;
}

QString FilmFiles::title() const { return year > 0 ? QStringLiteral("%1 (%2)").arg(name).arg(year) : name; }

QJsonObject FilmFiles::toJson() const
{
    QJsonArray f;
    for (const File& one : files) f << QJsonArray{one.path, double(one.size), double(one.modified)};
    QJsonObject o{{q("item"), item}, {q("name"), name}, {q("year"), year}, {q("added"), added.toUTC().toString(Qt::ISODate)}, {q("files"), f}};
    if (items != QStringList{item}) o.insert(q("items"), list(items));
    return o;
}

FilmFiles FilmFiles::fromJson(const QJsonObject& o)
{
    FilmFiles f;
    f.item = o.value(q("item")).toString();
    f.name = o.value(q("name")).toString();
    f.year = o.value(q("year")).toInt();
    f.added = QDateTime::fromString(o.value(q("added")).toString(), Qt::ISODate);
    f.items = o.contains(q("items")) ? list(o.value(q("items"))) : QStringList{f.item};
    for (const QJsonValue& v : o.value(q("files")).toArray()) {
        const QJsonArray a = v.toArray();
        f.files << File{a.at(0).toString(), qint64(a.at(1).toDouble()), qint64(a.at(2).toDouble()), 'f', {}};
    }
    return f;
}

QList<FilmFiles> filmFiles(const Input& in)
{
    QList<FilmFiles> out;
    if (!in.hasFiles || !in.hasMedia) return out;
    QSet<QString> wanted;
    for (const Media& m : in.media)
        if (m.item.type == QLatin1String("Movie"))
            for (const Version& v : m.versions) wanted += QSet<QString>(v.paths.cbegin(), v.paths.cend());
    QHash<QString, const File*> there;
    for (const File& f : in.listing.files)
        if (f.type == 'f' && f.size > 0 && wanted.contains(f.path)) there.insert(f.path, &f);
    for (const Media& m : in.media) {
        if (m.item.type != QLatin1String("Movie") || m.missing || m.versions.isEmpty()) continue;
        FilmFiles f;
        f.item = jelly::plainId(m.item.id);
        f.name = m.item.name;
        f.year = m.item.year;
        f.added = m.item.added;
        f.items << f.item;
        bool all = !f.item.isEmpty();
        for (const Version& v : m.versions) {
            if (const QString id = jelly::plainId(v.item); !id.isEmpty() && !f.items.contains(id)) f.items << id;
            all = all && !v.paths.isEmpty();
            for (const QString& p : v.paths) {
                const File* x = there.value(p);
                all = all && x;
                if (x && std::none_of(f.files.cbegin(), f.files.cend(), [&p](const File& o) { return o.path == p; })) f.files << *x;
            }
        }
        if (all) out << f;
    }
    return out;
}

QList<File> copyFiles(const QList<Finding>& findings, const Listing& seen)
{
    QSet<QString> wanted, episodes;
    for (const Finding& f : findings)
        if (f.kind == Kind::Twice)
            for (const Version& v : f.versions) (v.isShow() ? episodes : wanted) += QSet<QString>(v.paths.cbegin(), v.paths.cend());
    QHash<QString, QList<const File*>> in;                      // the folders of the episodes
    for (const QString& p : std::as_const(episodes)) in.insert(p.left(p.lastIndexOf(QLatin1Char('/'))), {});
    for (const File& f : seen.files)
        if (const auto at = f.type == 'f' ? in.find(f.path.left(f.path.lastIndexOf(QLatin1Char('/')))) : in.end(); at != in.end()) *at << &f;
    for (const QList<const File*>& folder : std::as_const(in))
        for (const QString& p : besideOf(episodes, folder)) wanted.insert(p);
    wanted += episodes;
    QList<File> out;
    for (const File& f : seen.files)
        if (f.type == 'f' && f.size > 0 && wanted.contains(f.path)) out << f;
    return out;
}

QJsonObject Report::toJson() const
{
    QJsonArray f, d, c;
    for (const File& one : copies) c << QJsonArray{one.path, double(one.size), double(one.modified)};
    QJsonArray w;
    for (const FilmFiles& one : whole) w << one.toJson();
    for (const Finding& one : findings) f << one.toJson();
    for (const Folder& one : folders) d << QJsonObject{{q("path"), one.path}, {q("kind"), one.kind}, {q("name"), one.name}};
    return {{q("server"), server}, {q("at"), at.toString(Qt::ISODate)}, {q("files"), files}, {q("media"), media}, {q("no_files"), noFiles}, {q("no_media"), noMedia}, {q("where"), where}, {q("notes"), list(notes)},
            {q("films"), films}, {q("shows"), shows}, {q("file_count"), fileCount}, {q("folders"), d}, {q("findings"), f},
            {q("has_films"), hasFilms}, {q("whole"), w}, {q("copies"), c}};
}
Report Report::fromJson(const QJsonObject& o)
{
    Report r;
    r.server = o.value(q("server")).toString();
    r.at = QDateTime::fromString(o.value(q("at")).toString(), Qt::ISODate);
    r.files = o.value(q("files")).toBool();
    r.media = o.value(q("media")).toBool();
    r.noFiles = o.value(q("no_files")).toString();
    r.noMedia = o.value(q("no_media")).toString();
    r.where = o.value(q("where")).toString();
    r.notes = list(o.value(q("notes")));
    r.films = o.value(q("films")).toInt();
    r.shows = o.value(q("shows")).toInt();
    r.fileCount = o.value(q("file_count")).toInt();
    for (const QJsonValue& v : o.value(q("folders")).toArray()) {
        const QJsonObject d = v.toObject();
        r.folders << Folder{d.value(q("path")).toString(), d.value(q("kind")).toString(), d.value(q("name")).toString()};
    }
    for (const QJsonValue& v : o.value(q("findings")).toArray()) r.findings << Finding::fromJson(v.toObject());
    r.hasFilms = o.value(q("has_films")).toBool();
    for (const QJsonValue& v : o.value(q("whole")).toArray()) r.whole << FilmFiles::fromJson(v.toObject());
    for (const QJsonValue& v : o.value(q("copies")).toArray()) {
        const QJsonArray a = v.toArray();
        r.copies << File{a.at(0).toString(), qint64(a.at(1).toDouble()), qint64(a.at(2).toDouble()), 'f', {}};
    }
    return r;
}

bool couldLook(Kind k, const Report& r)
{
    switch (k) {
    case Kind::Names:
    case Kind::LeftOver: return r.files;
    case Kind::Facts:
    case Kind::Subtitles:
    case Kind::Heavy: return r.media;
    case Kind::Episodes:
    case Kind::Twice: break;
    }
    return r.files || r.media;
}

QString notLooked(Kind k, const Report& r)
{
    if (couldLook(k, r)) return {};
    return k == Kind::Names || k == Kind::LeftOver ? q("The server's files are needed for this.") : k == Kind::Episodes || k == Kind::Twice ? q("The server's files or Jellyfin are needed for this.") : q("Only Jellyfin knows this.");
}

}  // namespace core::check
