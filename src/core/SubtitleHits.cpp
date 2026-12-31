#include "SubtitleHits.h"

#include "ReleaseName.h"

#include <QHash>
#include <QJsonObject>
#include <QJsonValue>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#include <QStringConverter>
#include <QStringDecoder>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <tuple>

namespace core::subtitles {

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }

// What a release name says about where the film is from: two with the same source run alike.
struct Signs {
    QString source;                           // "bluray", "web", "dvd", "tv", "cinema"
    QString group;                            // who made it: "nikt0"
    QSet<QString> cuts;                       // "extended", "directors"
};

QString withoutEnding(const QString& name)
{
    static const QRegularExpression ending(q("\\.(mkv|mp4|m4v|avi|mov|wmv|ts|m2ts|webm|mpg|mpeg|srt|ass|ssa|sub|idx|vtt|zip)$"), QRegularExpression::CaseInsensitiveOption);
    QString s = name;
    return s.remove(ending);
}

Signs signsOf(const QString& name)
{
    static const QHash<QString, QString> sources = {
        {q("bluray"), q("bluray")}, {q("bdrip"), q("bluray")}, {q("brrip"), q("bluray")}, {q("bdremux"), q("bluray")}, {q("bdmux"), q("bluray")}, {q("uhdrip"), q("bluray")},
        {q("web"), q("web")}, {q("webdl"), q("web")}, {q("webrip"), q("web")}, {q("webcap"), q("web")}, {q("amzn"), q("web")}, {q("nf"), q("web")}, {q("dsnp"), q("web")}, {q("hmax"), q("web")}, {q("atvp"), q("web")},
        {q("dvd"), q("dvd")}, {q("dvdrip"), q("dvd")}, {q("dvd5"), q("dvd")}, {q("dvd9"), q("dvd")}, {q("ntsc"), q("dvd")},
        {q("hdtv"), q("tv")}, {q("pdtv"), q("tv")}, {q("dsr"), q("tv")}, {q("tvrip"), q("tv")}, {q("satrip"), q("tv")}, {q("dvbrip"), q("tv")}, {q("hdtvrip"), q("tv")},
        {q("cam"), q("cinema")}, {q("hdcam"), q("cinema")}, {q("camrip"), q("cinema")}, {q("telesync"), q("cinema")}, {q("hdts"), q("cinema")}, {q("dvdscr"), q("cinema")}, {q("screener"), q("cinema")}};
    static const QHash<QString, QString> cuts = {{q("extended"), q("extended")}, {q("unrated"), q("uncut")}, {q("uncut"), q("uncut")}, {q("theatrical"), q("theatrical")}, {q("directors"), q("directors")}, {q("redux"), q("redux")}, {q("fancut"), q("fan")}, {q("fanedit"), q("fan")}};
    static const QRegularExpression blu(q("blu[-. _]ray"), QRegularExpression::CaseInsensitiveOption), dl(q("web[-. _](dl|rip)"), QRegularExpression::CaseInsensitiveOption),
        director(q("director['’]?s?[-. _]cut"), QRegularExpression::CaseInsensitiveOption), other(q("[^\\p{L}\\p{N}]+")),
        tech(q("(?<![A-Za-z0-9])(2160p|1080[pi]|720p|576[pi]|480[pi]|x26[45]|h[. ]?26[45]|hevc|xvid|divx|av1|10bit)(?![A-Za-z0-9])"), QRegularExpression::CaseInsensitiveOption),
        maker(q("-[ ]?\\[?([A-Za-z0-9]{2,15})(?:[. ][A-Za-z]{2,3})?\\]?$"));
    QString s = withoutEnding(name);
    s.replace(blu, q("bluray"));
    s.replace(dl, q("webdl"));
    s.replace(director, q("directors"));
    Signs r;
    // Only behind the year or the episode: "The Web (1947)" is no download from the web.
    static const QRegularExpression title(q("^.*?(?<![0-9])(?:(?:19|20)[0-9]{2}(?![0-9])|S[0-9]{1,2}[ .]?E[0-9]{1,3})"), QRegularExpression::CaseInsensitiveOption);
    const auto t = title.match(s);
    const QString rest = t.hasMatch() ? s.mid(t.capturedEnd()) : s;
    for (const QString& w : rest.toLower().split(other, Qt::SkipEmptyParts)) {
        if (r.source.isEmpty()) r.source = sources.value(w);
        if (const QString c = cuts.value(w); !c.isEmpty()) r.cuts.insert(c);
    }
    if (!r.source.isEmpty() || rest.contains(tech)) {
        const auto m = maker.match(rest);
        static const QSet<QString> none = {q("dl"), q("rip"), q("hd"), q("en"), q("eng"), q("english"), q("sdh"), q("srt"), q("sub"), q("subs"), q("forced"), q("hi")};
        if (m.hasMatch() && !none.contains(m.captured(1).toLower()) && !m.captured(1).contains(tech)) r.group = m.captured(1).toLower();
    }
    return r;
}

QString sourceText(const QString& s)
{
    return s == QLatin1String("bluray") ? q("a Blu-ray") : s == QLatin1String("web") ? q("a streaming service") : s == QLatin1String("dvd") ? q("a DVD") : s == QLatin1String("tv") ? q("television") : q("a cinema");
}

QString number(double rate) { return QLocale().toString(rate, 'g', 5); }

// The beginning of a file as text: what looks at it needs only its numbers and signs.
QString startOf(const QByteArray& data)
{
    const QByteArray some = data.first(qMin(data.size(), qsizetype(200000)));
    const auto mark = QStringConverter::encodingForData(some);               // (some are written with two bytes for each letter)
    if (!mark || *mark == QStringConverter::Utf8) return QString::fromLatin1(some);
    QStringDecoder d(*mark);
    return d(some);
}

struct Name {
    const char *name, *three, *two;
};
const QList<Name>& names()
{
    static const QList<Name> l = {{"English", "eng", "en"}, {"German", "ger", "de"}, {"French", "fre", "fr"}, {"Spanish", "spa", "es"}, {"Italian", "ita", "it"}, {"Portuguese", "por", "pt"}, {"Dutch", "dut", "nl"},
                                  {"Polish", "pol", "pl"}, {"Chinese", "chi", "zh"}, {"Japanese", "jpn", "ja"}, {"Arabic", "ara", "ar"}, {"Czech", "cze", "cs"}, {"Danish", "dan", "da"}, {"Finnish", "fin", "fi"},
                                  {"Greek", "gre", "el"}, {"Hebrew", "heb", "he"}, {"Hindi", "hin", "hi"}, {"Hungarian", "hun", "hu"}, {"Korean", "kor", "ko"}, {"Norwegian", "nor", "no"}, {"Romanian", "rum", "ro"},
                                  {"Russian", "rus", "ru"}, {"Swedish", "swe", "sv"}, {"Turkish", "tur", "tr"}, {"Ukrainian", "ukr", "uk"}};
    return l;
}

}  // namespace

void rate(Hit& h, const Film& f)
{
    const auto say = [&h](int dots, const char* fits, const QString& why) {
        h.dots = dots;
        h.fits = q(fits);
        h.why = why;
    };
    if (h.same) return say(5, "Same File", q("They were made for this very file."));
    const Release r = parseRelease(h.name);
    if (f.episode >= 0 && r.kind == Release::Episode && (r.season != f.season || f.episode < r.episode || f.episode > qMax(r.episode, r.lastEpisode)))
        return say(1, "Other Episode", QStringLiteral("Their name says season %1, episode %2.").arg(r.season).arg(r.episode));
    if (f.episode < 0 && f.year > 0 && r.year > 0 && qAbs(r.year - f.year) > 1) return say(1, "Other Film", QStringLiteral("Their name says %1, and this film is from %2.").arg(r.year).arg(f.year));
    const bool known = f.rate > 0 && h.rate > 0, alike = known && std::abs(f.rate - h.rate) < 0.015;
    if (known && !alike) return say(1, "Other Length", QStringLiteral("They were made for a film with %1 pictures a second, and this one has %2: they drift away from what is said.").arg(number(h.rate), number(f.rate)));
    const Signs a = signsOf(f.file), b = signsOf(h.name);
    if (a.cuts != b.cuts) return say(1, "Other Version", b.cuts.isEmpty() ? q("This film is a longer or shorter version, and their name doesn't say so.") : q("Their name says that they are for a longer or shorter version of the film."));
    if (!a.group.isEmpty() && a.group == b.group && (a.source.isEmpty() || b.source.isEmpty() || a.source == b.source)) return say(4, "Same Version", QStringLiteral("They were made for a file by the same people, “%1”.").arg(a.group));
    if (alike && !a.source.isEmpty() && a.source == b.source) return say(4, "Same Version", QStringLiteral("Both are from %1 and equally long.").arg(sourceText(a.source)));
    if (alike) return say(3, "Same Length", QStringLiteral("They run as fast as this film, with %1 pictures a second. They may begin a little too early or too late.").arg(number(f.rate)));
    say(2, "Not Known", known ? QString() : q("Jellyfin doesn't say how long the film is that they were made for."));
}

QList<Hit> parseHits(const QJsonArray& a, const Film& f)
{
    QList<Hit> l;
    QSet<QString> have;
    for (const QJsonValue& v : a) {
        const QJsonObject o = v.toObject();
        const auto text = [&o](const char* key) { return o.value(QLatin1String(key)).toString().simplified(); };
        const auto yes = [&o](const char* key) { return o.value(QLatin1String(key)).toBool(); };
        Hit h;
        h.id = o.value(QLatin1String("Id")).toString();
        if (h.id.isEmpty() || have.contains(h.id)) continue;
        have.insert(h.id);
        h.name = text("Name");
        h.by = text("ProviderName");
        h.format = text("Format").toLower();
        h.about = text("Comment");
        h.same = yes("IsHashMatch");
        h.rate = qMax(0.0, o.value(QLatin1String("FrameRate")).toDouble());
        h.downloads = o.value(QLatin1String("DownloadCount")).toInt(-1);
        h.sounds = yes("HearingImpaired");
        h.forced = yes("Forced");
        h.machine = yes("AiTranslated") || yes("MachineTranslated");
        if (h.name.isEmpty()) h.name = h.by.isEmpty() ? q("Without a Name") : h.by;
        rate(h, f);
        l << h;
    }
    // A film's file with a tidy name doesn't say where it is from. Subtitles made for this very file do: the others are
    // compared with their name then.
    const auto same = std::find_if(l.cbegin(), l.cend(), [](const Hit& h) { return h.same; });
    if (same != l.cend() && signsOf(f.file).source.isEmpty() && signsOf(f.file).group.isEmpty()) {
        Film as = f;
        as.file = same->name;
        for (Hit& h : l) rate(h, as);
    }
    std::stable_sort(l.begin(), l.end(), [](const Hit& a, const Hit& b) {
        const auto key = [](const Hit& h) { return std::make_tuple(-h.dots, h.machine, h.forced, -h.downloads); };
        return key(a) < key(b);
    });
    return l;
}

int sure(const QList<Hit>& l)
{
    for (int i = 0; i < l.size(); ++i)
        if (l.at(i).dots >= 4 && !l.at(i).machine && !l.at(i).forced) return i;
    return -1;
}

QString kindText(const Hit& h) { return h.forced ? q("Only Foreign Parts") : h.machine ? q("By a Machine") : h.sounds ? q("With Sounds") : q("Normal"); }

bool hasWords(const Hit& h, const QString& words)
{
    static const QRegularExpression other(q("[^\\p{L}\\p{N}]+"));
    const QString name = h.name.toCaseFolded();
    const QStringList l = words.toCaseFolded().split(other, Qt::SkipEmptyParts);
    return std::all_of(l.cbegin(), l.cend(), [&name](const QString& w) { return name.contains(w); });
}

QStringList languages()
{
    QStringList l;
    for (const Name& n : names()) l << QLatin1String(n.name);
    return l;
}

QString code(const QString& language)
{
    for (const Name& n : names())
        if (language == QLatin1String(n.name)) return QLatin1String(n.three);
    return {};
}

QString shortCode(const QString& language)
{
    for (const Name& n : names())
        if (language == QLatin1String(n.name)) return QLatin1String(n.two);
    return {};
}

QString formatOf(const Hit& h)
{
    static const QSet<QString> known = {q("srt"), q("ass"), q("ssa"), q("vtt"), q("sub"), q("smi")};
    return known.contains(h.format) ? h.format : h.format == QLatin1String("webvtt") ? q("vtt") : q("srt");
}

QString fileName(const QString& film, const QString& language, const Hit& h, int number)
{
    const qsizetype dot = film.lastIndexOf(QLatin1Char('.'));
    QStringList l{dot > 0 && film.size() - dot <= 6 ? film.left(dot) : film, shortCode(language)};
    if (h.forced) l << q("forced");
    if (h.sounds) l << q("sdh");
    if (number > 1) l << QString::number(number);
    l << formatOf(h);
    l.removeAll(QString());
    return l.join(QLatin1Char('.'));
}

bool isSubtitles(const QByteArray& data, const QString& format)
{
    if (data.trimmed().isEmpty()) return false;
    const QString text = startOf(data);
    static const QRegularExpression times(q("\\d{1,2}:\\d{2}(?::\\d{2})?[.,]\\d{1,3}\\s*-->\\s*(?:\\d{1,2}:)?\\d{1,2}:\\d{2}")), frames(q("^\\s*\\{\\d+\\}\\{\\d+\\}"), QRegularExpression::MultilineOption);
    if (format == QLatin1String("ass") || format == QLatin1String("ssa")) return text.contains(q("Dialogue:"));
    if (format == QLatin1String("smi")) return text.contains(q("<SAMI"), Qt::CaseInsensitive);
    if (format == QLatin1String("sub")) return text.contains(frames) || text.contains(times);
    return text.contains(times);
}

double tryAt(const QByteArray& data)
{
    static const QRegularExpression start(q("(?:(\\d{1,2}):)?(\\d{1,2}):(\\d{2})[.,](\\d{1,3})\\s*(?:-->|,\\s*\\d{1,2}:\\d{2}:)"));
    double last = 0;
    for (auto it = start.globalMatch(startOf(data)); it.hasNext();) {
        const auto m = it.next();
        last = m.captured(1).toInt() * 3600 + m.captured(2).toInt() * 60 + m.captured(3).toInt() + (q("0.") + m.captured(4)).toDouble();
        if (last > 180) break;
    }
    return qMax(0.0, last - 3);
}

}  // namespace core::subtitles
