#include "JellyDetails.h"

#include "Format.h"

#include <QDate>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QRegularExpression>

#include <algorithm>

#include <zlib.h>

namespace core::jelly::details {

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }
bool is(const QString& type, const char* what) { return type == QLatin1String(what); }

QStringList texts(const QJsonValue& v)
{
    QStringList l;
    for (const QJsonValue& x : v.toArray())
        if (!x.toString().isEmpty()) l << x.toString();
    return l;
}

QString shortened(const QString& s)
{
    const QString one = s.simplified();
    return one.size() > 90 ? one.left(88).trimmed() + q("…") : one;
}

const QString kNoText = q("No Text"), kUnknown = q("Language Unknown");

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Which titles, and what of them

bool offered(const QString& type)
{
    for (const char* t : {"Movie", "Video", "MusicVideo", "Series", "Season", "Episode", "MusicAlbum", "BoxSet"})
        if (is(type, t)) return true;
    return false;
}

bool takesCollections(const QString& type) { return offered(type) && !is(type, "Season") && !is(type, "Episode") && !is(type, "BoxSet"); }
bool isFolder(const QString& type) { return is(type, "Series") || is(type, "Season") || is(type, "MusicAlbum") || is(type, "BoxSet"); }

QStringList pictureKinds(const QString& type)
{
    if (is(type, "Episode")) return {q("Primary")};
    if (is(type, "Season") || is(type, "MusicAlbum")) return {q("Primary"), q("Backdrop")};
    return {q("Primary"), q("Backdrop"), q("Logo")};
}

QString pictureName(const QString& kind, const QString& type)
{
    if (is(kind, "Backdrop")) return q("Backdrop");
    if (is(kind, "Logo")) return q("Logo");
    return is(type, "MusicAlbum") ? q("Cover") : is(type, "Episode") || is(type, "Video") ? q("Picture") : q("Poster");
}

Shape shapeOf(const QString& kind, const QString& type)
{
    if (is(kind, "Backdrop")) return Wide;
    if (is(kind, "Logo")) return Free;
    return is(type, "MusicAlbum") ? Square : is(type, "Episode") || is(type, "Video") ? Wide : Tall;
}

QString kindWord(const QString& type)
{
    static const QHash<QString, QString> words{{q("Movie"), q("film")}, {q("Video"), q("video")}, {q("MusicVideo"), q("music video")}, {q("Series"), q("show")}, {q("Season"), q("season")},
                                               {q("Episode"), q("episode")}, {q("MusicAlbum"), q("album")}, {q("BoxSet"), q("collection")}};
    return words.value(type, q("title"));
}

// ---------------------------------------------------------------------------------------------------------------
// The facts

int factsOf(const QString& type)
{
    if (is(type, "Episode")) return Title | Year | Overview | Tags;
    if (is(type, "Season")) return Title | Overview | Tags;
    if (is(type, "MusicAlbum")) return Title | Sorting | Year | Overview | Tags;
    if (is(type, "BoxSet")) return Title | Sorting | Overview | Tags;
    return Title | Original | Sorting | Year | Overview | Tags;
}

Facts factsIn(const QJsonObject& o)
{
    Facts f;
    f.title = o.value(q("Name")).toString();
    f.original = o.value(q("OriginalTitle")).toString();
    f.sorting = o.value(q("ForcedSortName")).toString();
    f.overview = o.value(q("Overview")).toString();
    f.year = o.value(q("ProductionYear")).toInt();
    f.tags = texts(o.value(q("Tags")));
    return f;
}

Facts tidy(Facts f)
{
    f.title = f.title.trimmed();
    f.original = f.original.trimmed();
    f.sorting = f.sorting.trimmed();
    f.overview = f.overview.trimmed();
    QStringList tags;
    for (const QString& t : std::as_const(f.tags))
        if (const QString one = t.simplified(); !one.isEmpty() && !tags.contains(one, Qt::CaseInsensitive)) tags << one;
    f.tags = tags;
    return f;
}

int differing(const Facts& a, const Facts& b)
{
    // (a line end is one, whether it came as \n or as \r\n)
    const auto plain = [](QString s) { return s.replace(QLatin1String("\r\n"), QLatin1String("\n")).trimmed(); };
    return (plain(a.title) != plain(b.title) ? Title : 0) | (plain(a.original) != plain(b.original) ? Original : 0) | (plain(a.sorting) != plain(b.sorting) ? Sorting : 0) | (a.year != b.year ? Year : 0)
           | (plain(a.overview) != plain(b.overview) ? Overview : 0) | (a.tags != b.tags ? Tags : 0);
}

void take(Facts& into, const Facts& from, int which)
{
    if (which & Title) into.title = from.title;
    if (which & Original) into.original = from.original;
    if (which & Sorting) into.sorting = from.sorting;
    if (which & Year) into.year = from.year;
    if (which & Overview) into.overview = from.overview;
    if (which & Tags) into.tags = from.tags;
}

QString label(Fact f)
{
    switch (f) {
    case Title: return q("Title");
    case Original: return q("Original Title");
    case Sorting: return q("Sorting Title");
    case Year: return q("Year");
    case Overview: return q("Overview");
    case Tags: return q("Tags");
    }
    return {};
}

QString word(Fact f) { return label(f).toLower(); }

QString valueText(const Facts& f, Fact which)
{
    const auto quoted = [](const QString& s) { return s.trimmed().isEmpty() ? q("Nothing") : QStringLiteral("“%1”").arg(shortened(s)); };
    switch (which) {
    case Title: return quoted(f.title);
    case Original: return quoted(f.original);
    case Sorting: return f.sorting.trimmed().isEmpty() ? q("By Its Title") : quoted(f.sorting);
    case Year: return f.year > 0 ? QString::number(f.year) : q("Nothing");
    case Overview: return quoted(f.overview);
    case Tags: return f.tags.isEmpty() ? q("Nothing") : f.tags.join(q(", "));
    }
    return {};
}

QString problem(const Facts& f) { return f.title.trimmed().isEmpty() ? q("A title is needed: Jellyfin shows it everywhere.") : QString(); }

QString yearProblem(const QString& typed)
{
    static const QRegularExpression four(q("^\\d{4}$"));
    const int y = typed.trimmed().toInt(), last = QDate::currentDate().year() + 10;
    if (!four.match(typed.trimmed()).hasMatch()) return q("A year has four digits, such as 1927.");
    return y < 1000 || y > last ? QStringLiteral("Type a year from 1000 to %1.").arg(last) : QString();
}

QJsonObject with(QJsonObject o, const Facts& to, int which)
{
    // (nothing is told as null: an empty text would stand in the .nfo file)
    const auto text = [](const QString& s) { return s.trimmed().isEmpty() ? QJsonValue() : QJsonValue(s); };
    if (which & Title) o[q("Name")] = to.title;
    if (which & Original) o[q("OriginalTitle")] = text(to.original);
    if (which & Sorting) o[q("ForcedSortName")] = text(to.sorting);
    if (which & Year) o[q("ProductionYear")] = to.year > 0 ? QJsonValue(to.year) : QJsonValue();
    if (which & Overview) o[q("Overview")] = text(to.overview);
    if (which & Tags) o[q("Tags")] = QJsonArray::fromStringList(to.tags);
    return o;
}

Locks locksIn(const QJsonObject& item) { return {texts(item.value(q("LockedFields"))), item.value(q("LockData")).toBool()}; }

int lockable(int which) { return which & (Title | Overview | Tags); }

Locks locksFor(Locks now, const QString& type, int changed)
{
    if (now.whole) return now;                        // nothing about it changes any more, whatever comes
    const auto add = [&now](const char* field) { if (!now.fields.contains(q(field))) now.fields << q(field); };
    if (changed & Title) add("Name");
    if (changed & Overview) add("Overview");
    if (changed & Tags) add("Tags");
    if ((changed & ~lockable(changed)) && !isFolder(type)) now.whole = true;
    return now;
}

QJsonObject withLocks(QJsonObject o, const Locks& to)
{
    if (to == locksIn(o)) return o;
    o[q("LockedFields")] = QJsonArray::fromStringList(to.fields);
    o[q("LockData")] = to.whole;
    return o;
}

QString lockNote(const Locks& now, const QString& type, int changed)
{
    const QString kind = kindWord(type);
    if (now.whole) return QStringLiteral("All facts of this %1 are locked in Jellyfin already.").arg(kind);
    QStringList words;
    for (const Fact f : kFacts)
        if ((changed & ~lockable(changed)) & f) words << word(f);
    if (words.isEmpty()) return {};
    const QString what = list(words);
    if (isFolder(type)) return QStringLiteral("Jellyfin can't lock the %1 of a whole %2: it may change when Jellyfin replaces all facts.").arg(what, kind);
    return QStringLiteral("Jellyfin can't lock the %1 alone: all facts of this %2 will be locked.").arg(what, kind);
}

// ---------------------------------------------------------------------------------------------------------------
// Somebody else was faster

QStringList backdropsOf(const QJsonObject& item) { return texts(item.value(q("BackdropImageTags"))); }

QString tagOf(const QJsonObject& item, const QString& kind)
{
    if (is(kind, "Backdrop")) return backdropsOf(item).value(0);
    return item.value(q("ImageTags")).toObject().value(kind).toString();
}

Differs differs(const QJsonObject& shown, const QJsonObject& now, const QStringList& kinds, int facts, bool backdrops)
{
    Differs d;
    d.facts = differing(factsIn(shown), factsIn(now)) & facts;
    for (const QString& k : kinds)
        if (tagOf(shown, k) != tagOf(now, k) || (backdrops && is(k, "Backdrop") && backdropsOf(shown) != backdropsOf(now))) d.pictures << k;
    return d;
}

// ---------------------------------------------------------------------------------------------------------------
// Pictures that Jellyfin found

QList<Found> parseFound(const QJsonDocument& d)
{
    QList<Found> l;
    QStringList had;
    for (const QJsonValue& v : d.object().value(q("Images")).toArray()) {
        const QJsonObject o = v.toObject();
        Found f;
        f.provider = o.value(q("ProviderName")).toString();
        f.url = o.value(q("Url")).toString();
        f.thumb = o.value(q("ThumbnailUrl")).toString();
        f.language = o.value(q("Language")).toString();
        f.width = o.value(q("Width")).toInt();
        f.height = o.value(q("Height")).toInt();
        f.votes = o.value(q("VoteCount")).toInt();
        f.rating = o.value(q("CommunityRating")).toDouble();
        const QString scheme = QUrl(f.url).scheme().toLower();
        if ((scheme != QLatin1String("https") && scheme != QLatin1String("http") && scheme != QLatin1String("sample")) || had.contains(f.url)) continue;
        had << f.url;
        l << f;
    }
    return l;
}

QStringList parseProviders(const QJsonDocument& d, const QString& kind)
{
    QStringList l;
    for (const QJsonValue& v : d.array()) {
        const QJsonObject o = v.toObject();
        if (texts(o.value(q("SupportedImages"))).contains(kind) && !l.contains(o.value(q("Name")).toString())) l << o.value(q("Name")).toString();
    }
    return l;
}

QString sourceName(const QString& provider)
{
    static const QHash<QString, QString> names{{q("themoviedb"), q("TMDb")}, {q("the open movie database"), q("OMDb")}, {q("thetvdb"), q("TheTVDB")}, {q("fanart"), q("Fanart.tv")}, {q("theaudiodb"), q("TheAudioDB")}};
    return names.value(provider.toLower(), provider);
}

QString sources(const QStringList& providers)
{
    QStringList l;
    for (const QString& p : providers)
        if (const QString n = sourceName(p); !n.isEmpty() && !l.contains(n)) l << n;
    return list(l);
}

QString languageText(const Found& f)
{
    const QString code = f.language.trimmed().toLower();
    // (TMDb and Fanart.tv leave it out, or say 00 or xx, when nothing is written on a picture; the others just don't say)
    if (code.isEmpty() || code == QLatin1String("00") || code == QLatin1String("xx") || code == QLatin1String("zxx")) {
        const QString from = sourceName(f.provider);
        return !code.isEmpty() || from == QLatin1String("TMDb") || from == QLatin1String("Fanart.tv") ? kNoText : kUnknown;
    }
    return language(code);
}

QStringList languagesIn(const QList<Found>& l)
{
    QStringList all;
    for (const Found& f : l)
        if (const QString t = languageText(f); !all.contains(t)) all << t;
    const auto place = [](const QString& t) { return t == kUnknown ? 2 : t == kNoText ? 1 : 0; };
    std::sort(all.begin(), all.end(), [&place](const QString& a, const QString& b) { return place(a) != place(b) ? place(a) < place(b) : a.localeAwareCompare(b) < 0; });
    return all;
}

QList<Found> chosen(const QList<Found>& all, const QString& language, Order order)
{
    QList<Found> l;
    for (const Found& f : all)
        if (language.isEmpty() || languageText(f) == language) l << f;
    // Best: by its rating, where a single vote doesn't count as much as fifty; those without one stay as Jellyfin has them.
    const auto worth = [](const Found& f) { return f.votes > 0 ? f.rating * f.votes / (f.votes + 3.0) : f.rating * 0.25; };
    std::stable_sort(l.begin(), l.end(), [&](const Found& a, const Found& b) {
        return order == LargestFirst ? qint64(a.width) * a.height > qint64(b.width) * b.height : worth(a) > worth(b);
    });
    return l;
}

QString sizeText(int width, int height) { return width > 0 && height > 0 ? QStringLiteral("%1 × %2").arg(width).arg(height) : q("Size Unknown"); }

QString smallAddress(const Found& f, const QString& kind)
{
    if (!f.thumb.isEmpty() && f.thumb != f.url) {
        const QString scheme = QUrl(f.thumb).scheme().toLower();
        if (scheme == QLatin1String("https") || scheme == QLatin1String("http")) return f.thumb;
    }
    static const QRegularExpression tmdb(q("^(https?://image\\.tmdb\\.org/t/p/)original(/.+)$"), QRegularExpression::CaseInsensitiveOption);
    const auto m = tmdb.match(f.url);
    if (!m.hasMatch()) return f.url;
    // (logos are often SVG drawings there: a small one is a PNG)
    QString rest = m.captured(2);
    if (rest.endsWith(QLatin1String(".svg"), Qt::CaseInsensitive)) rest = rest.chopped(4) + q(".png");
    return m.captured(1) + (is(kind, "Backdrop") ? q("w780") : is(kind, "Logo") ? q("w500") : q("w342")) + rest;
}

// ---------------------------------------------------------------------------------------------------------------
// A picture of one's own

Kind kindOf(const QByteArray& b)
{
    const auto at = [&b](qsizetype i) { return i < b.size() ? int(uchar(b.at(i))) : 0; };
    const auto two = [&at](qsizetype i) { return at(i) << 8 | at(i + 1); };
    const auto twoBack = [&at](qsizetype i) { return at(i + 1) << 8 | at(i); };
    if (b.startsWith("\x89PNG\r\n\x1a\n")) return {q("image/png"), q("PNG"), QSize(two(16) << 16 | two(18), two(20) << 16 | two(22))};
    if (at(0) == 0xFF && at(1) == 0xD8 && at(2) == 0xFF) {
        Kind k{q("image/jpeg"), q("JPG"), {}};
        // Its size is in the part that begins with SOF: the parts before it are stepped over.
        for (qsizetype i = 2; i + 9 < b.size();) {
            if (at(i) != 0xFF) break;
            const int what = at(i + 1);
            if (what == 0xFF) {                       // (filled up)
                ++i;
                continue;
            }
            if (what >= 0xC0 && what <= 0xCF && what != 0xC4 && what != 0xC8 && what != 0xCC) {
                k.size = QSize(two(i + 7), two(i + 5));
                break;
            }
            if (what == 0xD8 || what == 0x01 || (what >= 0xD0 && what <= 0xD7)) i += 2;
            else i += 2 + qMax(2, two(i + 2));
        }
        return k;
    }
    if (b.startsWith("RIFF") && b.mid(8, 4) == "WEBP") {
        Kind k{q("image/webp"), q("WebP"), {}};
        const QByteArray how = b.mid(12, 4);
        if (how == "VP8X") k.size = QSize(1 + (at(24) | at(25) << 8 | at(26) << 16), 1 + (at(27) | at(28) << 8 | at(29) << 16));
        else if (how == "VP8L") k.size = QSize(1 + (twoBack(21) & 0x3FFF), 1 + ((twoBack(22) >> 6 | at(24) << 10) & 0x3FFF));
        else if (how == "VP8 ") k.size = QSize(twoBack(26) & 0x3FFF, twoBack(28) & 0x3FFF);
        return k;
    }
    return {};
}

bool isWhole(const QByteArray& b)
{
    const auto at = [&b](qsizetype i) { return i < b.size() ? quint32(uchar(b.at(i))) : 0u; };
    const auto four = [&at](qsizetype i) { return at(i) << 24 | at(i + 1) << 16 | at(i + 2) << 8 | at(i + 3); };
    const auto fourBack = [&at](qsizetype i) { return at(i + 3) << 24 | at(i + 2) << 16 | at(i + 1) << 8 | at(i); };
    const QString kind = kindOf(b).name;
    if (kind == QLatin1String("PNG")) {
        // Its parts one after the other, each with a checksum, to the one that says that it is the last.
        for (qsizetype i = 8; i + 12 <= b.size();) {
            const quint32 length = four(i);
            if (length > quint32(b.size()) || i + 12 + qsizetype(length) > b.size()) return false;
            if (quint32(crc32(0, reinterpret_cast<const Bytef*>(b.constData() + i + 4), uInt(length + 4))) != four(i + 8 + length)) return false;
            if (b.mid(i + 4, 4) == "IEND") return true;
            i += 12 + qsizetype(length);
        }
        return false;
    }
    if (kind == QLatin1String("JPG")) {
        bool lines = false;                           // the picture itself has begun
        for (qsizetype i = 2; i + 1 < b.size();) {
            if (at(i) != 0xFF) {
                // (between the marks lies the picture itself, where FF is always followed by 00 or by a mark for starting anew)
                i = b.indexOf('\xFF', i);
                if (i < 0) return false;
                continue;
            }
            const quint32 what = at(i + 1);
            if (what == 0xFF) ++i;                    // (filled up)
            else if (what == 0xD9) return lines;      // the end
            else if (what == 0x00 || what == 0x01 || (what >= 0xD0 && what <= 0xD8)) i += 2;
            else {
                if (i + 4 > b.size()) return false;
                lines = lines || what == 0xDA;
                i += 2 + qMax<qsizetype>(2, at(i + 2) << 8 | at(i + 3));
            }
        }
        return false;
    }
    if (kind == QLatin1String("WebP")) {
        const qsizetype end = 8 + qsizetype(fourBack(4));
        bool lines = false;
        if (end > b.size()) return false;
        for (qsizetype i = 12; i + 8 <= end;) {
            const QByteArray name = b.mid(i, 4);
            const qsizetype next = i + 8 + qsizetype(fourBack(i + 4));
            if (next > end) return false;
            lines = lines || name == "VP8 " || name == "VP8L" || name == "ANMF";
            i = next + (next & 1);
        }
        return lines;
    }
    return false;
}

QString misfit(const QSize& s, Shape shape)
{
    if (s.width() < 1 || s.height() < 1) return {};
    if ((shape == Free ? qMax(s.width(), s.height()) : qMin(s.width(), s.height())) < 300) return q("Small");
    if (shape == Tall && s.width() > s.height()) return q("Wide");
    return shape == Wide && s.height() > s.width() ? q("Tall") : QString();
}

QString misfitText(const QSize& s, Shape shape)
{
    const QString what = misfit(s, shape);
    if (what == QLatin1String("Small")) return q("It is small: on a large screen it will look blurred.");
    if (what == QLatin1String("Wide")) return q("It is wider than high: only its middle is seen as a poster.");
    return what.isEmpty() ? QString() : q("It is higher than wide: only its middle is seen here.");
}

QString ownProblem(const QByteArray& b)
{
    if (b.isEmpty()) return q("This file is empty.");
    const Kind k = kindOf(b);
    if (k.type.isEmpty()) return q("That isn't a JPG, PNG or WebP picture. Jellyfin takes these three.");
    if (b.size() > kMostBytes) return QStringLiteral("This picture has %1. Jellyfin takes at most %2.").arg(core::fmt::size(b.size()), core::fmt::size(kMostBytes));
    if (!isWhole(b)) return q("This picture is damaged: only a part of it is there.");
    if (k.size.width() < 1 || k.size.height() < 1) return q("This picture is damaged: it doesn't say how large it is.");
    return {};
}

// ---------------------------------------------------------------------------------------------------------------
// Collections, and words

QString membersText(int count, const QStringList& types)
{
    const auto all = [&types](const char* t) { return !types.isEmpty() && std::all_of(types.begin(), types.end(), [t](const QString& x) { return is(x, t); }); };
    if (all("Movie")) return core::fmt::countOf(count, q("film"), q("films"));
    if (all("Series")) return core::fmt::countOf(count, q("show"), q("shows"));
    if (all("MusicAlbum")) return core::fmt::countOf(count, q("album"), q("albums"));
    return count == 0 ? q("Empty") : core::fmt::countOf(count, q("title"), q("titles"));
}

QJsonObject likeBefore(QJsonObject o, const QJsonObject& was)
{
    for (const char* key : {"Name", "OriginalTitle", "ForcedSortName", "Overview", "Tags", "Genres", "GenreItems", "Studios", "OfficialRating", "CustomRating", "CommunityRating", "CriticRating", "ProductionYear", "PremiereDate", "EndDate",
                            "ProviderIds", "DisplayOrder", "Taglines", "LockedFields", "LockData"}) {
        const QString k = q(key);
        if (was.contains(k)) o[k] = was.value(k);
    }
    return o;
}

QString list(const QStringList& words)
{
    if (words.size() < 2) return words.value(0);
    return QStringList(words.mid(0, words.size() - 1)).join(q(", ")) + q(" and ") + words.last();
}

QString capital(QString s)
{
    if (!s.isEmpty()) s[0] = s.at(0).toUpper();
    return s;
}

QString changedText(const QStringList& words)
{
    if (words.isEmpty()) return {};
    const bool many = words.size() > 1 || words.first() == QLatin1String("tags") || words.first() == QLatin1String("collections");
    return many ? capital(list(words)) + q(" are changed.") : QStringLiteral("The %1 is changed.").arg(words.first());
}

QString awayText(const QStringList& words)
{
    if (words.isEmpty()) return {};
    const auto counted = [](const QString& w) { return w.at(0).isDigit() || w.startsWith(QLatin1String("all ")); };
    QStringList l;
    for (const QString& w : words) l << (counted(w) ? w : QStringLiteral("the %1").arg(w));
    return capital(list(l)) + (l.size() > 1 || (counted(l.first()) && !l.first().startsWith(QLatin1String("1 "))) ? q(" go away.") : q(" goes away."));
}

QString awayWord(const QString& kind, const QString& type, int away, int all)
{
    const QString name = pictureName(kind, type).toLower();
    return all < 2 ? name : away >= all ? QStringLiteral("all %1 %2s").arg(all).arg(name) : QStringLiteral("%1 of %2 %3s").arg(away).arg(all).arg(name);
}

QString nameOf(const Item& i)
{
    return (is(i.type, "Season") || is(i.type, "Episode")) && !i.series.isEmpty() ? QStringLiteral("%1 of %2").arg(i.name, i.series) : i.name;
}

QString fileStays(const QString& type)
{
    if (is(type, "BoxSet")) return q("The films in it stay as they are.");
    if (isFolder(type)) return q("The files stay as they are.");
    return QStringLiteral("The %1 file stays as it is.").arg(is(type, "Movie") ? q("film") : q("video"));
}

Beside besideOf(const QList<Library>& all, const QString& path)
{
    Beside b;
    qsizetype best = 0;
    for (const Library& l : all)
        for (const QString& f : l.folders) {
            QString folder = f;
            while (folder.size() > 1 && (folder.endsWith(QLatin1Char('/')) || folder.endsWith(QLatin1Char('\\')))) folder.chop(1);
            if (folder.isEmpty() || folder.size() < best || !path.startsWith(folder) || (path.size() > folder.size() && folder != QLatin1String("/") && path.at(folder.size()) != QLatin1Char('/') && path.at(folder.size()) != QLatin1Char('\\'))) continue;
            best = folder.size();
            b.pictures = l.options.value(q("SaveLocalMetadata")).toBool();
            // (a library without a list of its own: Jellyfin writes them when it also writes the pictures there)
            const QJsonValue savers = l.options.value(q("MetadataSavers"));
            b.facts = savers.isArray() ? !savers.toArray().isEmpty() : b.pictures;
        }
    return b;
}

bool inLibrary(const QList<Library>& all, const QString& file)
{
    for (const Library& l : all) {
        if (l.kind == QLatin1String("boxsets")) continue;         // (Jellyfin's own folder)
        for (QString f : l.folders) {
            while (f.size() > 1 && (f.endsWith(QLatin1Char('/')) || f.endsWith(QLatin1Char('\\')))) f.chop(1);
            if (!f.isEmpty() && file.size() > f.size() && file.startsWith(f) && (f == QLatin1String("/") || file.at(f.size()) == QLatin1Char('/') || file.at(f.size()) == QLatin1Char('\\'))) return true;
        }
    }
    return false;
}

QString goneFilesText(const QStringList& files, const QString& type)
{
    QStringList names;
    for (const QString& f : files) names << f.mid(qMax(f.lastIndexOf(QLatin1Char('/')), f.lastIndexOf(QLatin1Char('\\'))) + 1);
    if (names.isEmpty()) return {};
    const QString where = isFolder(type) ? QStringLiteral("in the %1's folder").arg(kindWord(type)) : QStringLiteral("beside the %1").arg(kindWord(type));
    if (names.size() == 1) return QStringLiteral("Its file %1 %2 is deleted, too.").arg(names.first(), where);
    if (names.size() > 3) return QStringLiteral("Their %1 files %2 are deleted, too.").arg(names.size()).arg(where);
    return QStringLiteral("Their files %1 %2 are deleted, too.").arg(list(names), where);
}

QString besideText(const Beside& b, bool pictures, bool facts, const QString& type)
{
    const bool p = b.pictures && pictures, f = b.facts && facts;
    if (!p && !f) return {};
    const QString where = isFolder(type) ? q("into its folder") : QStringLiteral("beside the %1").arg(kindWord(type));
    return QStringLiteral("As its library is set, Jellyfin also writes %1 %2.").arg(p && f ? q("the picture and an .nfo file") : p ? q("the picture") : q("an .nfo file"), where);
}

}  // namespace core::jelly::details
