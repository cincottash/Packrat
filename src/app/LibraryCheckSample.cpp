#include "LibraryCheckSample.h"

#include "JellyfinSample.h"
#include "core/Duplicates.h"

#include <QDateTime>
#include <QJsonObject>
#include <QLatin1String>

using namespace core::check;

namespace librarychecksample {

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }
const QString kMovies = QStringLiteral("/srv/media/Movies"), kShows = QStringLiteral("/srv/media/TV"), kMoreShows = QStringLiteral("/srv/media2/TV"), kDownloads = QStringLiteral("/srv/media/Downloads");
constexpr double kMB = 1024.0 * 1024, kGB = 1024 * kMB;

QDateTime checkedAt() { return QDateTime(QDate::currentDate(), QTime(9, 14)); }
qint64 ago(double days) { return checkedAt().addSecs(-qint64(days * 86400)).toSecsSinceEpoch(); }

Finding finding(Kind k, const QString& root, const QString& in, const QString& name, const QString& what, double size, double days)
{
    Finding f;
    f.kind = k;
    f.root = root;
    f.path = root + (in.isEmpty() ? QString() : QLatin1Char('/') + in) + QLatin1Char('/') + name;
    f.id = key(k) + QLatin1Char(':') + f.path;
    f.name = name;
    f.what = what;
    f.folder = root.section(QLatin1Char('/'), -1) + (in.isEmpty() ? QString() : QLatin1Char('/') + in);
    f.size = size < 0 ? -1 : qint64(size);
    f.modified = ago(days);
    return f;
}

// A film, as Jellyfin knows it.
Finding film(Kind k, const QString& name, int year, const QString& what, double size = -1)
{
    Finding f = finding(k, kMovies, QStringLiteral("%1 (%2)").arg(name).arg(year), QStringLiteral("%1 (%2).mkv").arg(name).arg(year), what, size, 40);
    f.item = f.id;
    f.itemType = q("Movie");
    f.year = year;
    f.name = name;
    f.poster = jellyfinsample::item(name).poster;
    return f;
}

core::jelly::Stream video(const char* codec, int width, int height, double mbit, int bits)
{
    core::jelly::Stream s;
    s.type = q("Video");
    s.codec = q(codec);
    s.width = width;
    s.height = height;
    s.bitRate = qint64(mbit * 1e6);
    s.bits = bits;
    return s;
}
core::jelly::Stream sound(const char* codec, int channels)
{
    core::jelly::Stream s;
    s.type = q("Audio");
    s.codec = q(codec);
    s.channels = channels;
    return s;
}
core::jelly::Stream subtitle(const char* language)
{
    core::jelly::Stream s;
    s.type = q("Subtitle");
    s.codec = q("subrip");
    s.language = q(language);
    s.text = true;
    return s;
}

Version version(const QString& film, const char* name, double size, int seconds, const QDate& added, const QList<core::jelly::Stream>& streams)
{
    Version v;
    v.paths = {QStringLiteral("%1/%2/%2 - %3.mkv").arg(kMovies, film, q(name))};
    v.item = film + q(name);
    v.container = q("mkv");
    v.size = qint64(size * kGB);
    v.ticks = qint64(seconds) * 10000000;
    v.added = QDateTime(added, QTime(20, 0));
    v.streams = streams;
    return v;
}

Finding twice(const QString& name, int year, const QList<Version>& versions)
{
    Finding f = film(Kind::Twice, name, year, q("4K, 1080p"));
    f.versions = versions;
    f.count = int(versions.size());
    f.what = versionText(versions.at(0)) + q(", ") + versionText(versions.at(1));
    f.size = couldGo(versions, Keep::Better);
    return f;
}

// A show on two drives: each copy with its seasons, and how many episodes each season has.
Version copy(const QString& folder, const QList<std::pair<int, int>>& seasons, double size, const QDate& added, const QList<core::jelly::Stream>& streams)
{
    Version v;
    v.folder = folder;
    v.item = folder;
    v.added = QDateTime(added, QTime(20, 0));
    v.streams = streams;
    int all = 0;
    for (const auto& [season, episodes] : seasons) all += episodes;
    const QString name = folder.section(QLatin1Char('/'), -1).section(q(" ("), 0, 0);
    for (const auto& [season, episodes] : seasons)
        for (int n = 1; n <= episodes; ++n)
            v.episodes << Episode{season, n, n, QStringLiteral("%1/Season %2/%3 S%2E%4.mkv").arg(folder).arg(season, 2, 10, QLatin1Char('0')).arg(name).arg(n, 2, 10, QLatin1Char('0')), qint64(size * kGB / all)};
    return v;
}
Finding show(const QString& name, int year, const QString& what, const QList<Version>& versions)
{
    Finding f = film(Kind::Twice, name, year, what);
    f.itemType = q("Series");
    f.root = kShows;
    f.versions = versions;
    f.id = key(Kind::Twice) + q(":show:") + name;
    settle(f);
    return f;
}

Finding named(const char* file, const QString& root, const QString& in, const char* title, int year, double gb)
{
    Finding f = finding(Kind::Names, root, in, q(file), QString(), gb * kGB, 60);
    f.release = core::parseRelease(f.name);
    f.what = q("Title and Year");
    f.why = q("Its name doesn't have the title and the year where Jellyfin looks for them.");
    if (title) {
        f.match = {f.release.kind == core::Release::Episode ? core::Release::Episode : core::Release::Movie, {}, q(title), year};
        f.guess = Guess::Sure;
    } else {
        f.what = q("No Title");
        f.why = q("Its name doesn't say which film it is.");
    }
    return f;
}

}  // namespace

Report report()
{
    Report r;
    r.server = q("Media Server");
    r.at = checkedAt();
    r.files = r.media = true;
    r.films = 86;
    r.shows = 9;
    r.fileCount = 1214;
    r.folders = {{kMovies, q("movies"), q("Movies")}, {kShows, q("tvshows"), q("TV")}, {kMoreShows, q("tvshows"), q("TV")}, {kDownloads, q("?"), q("Downloads")}};
    QList<Finding>& l = r.findings;

    l << named("nosferatu.1922.restored.x264-GRP.mkv", kMovies, {}, "Nosferatu", 1922, 6.4) << named("the_general_1926_final.mkv", kMovies, {}, "The General", 1926, 4.1)
      << named("bonanza 1x03.mkv", kShows, q("Bonanza"), "Bonanza", 1959, 1.2) << named("caligari_1920.avi", kMovies, {}, "The Cabinet of Dr. Caligari", 1920, 0.7)
      << named("phantom.opera.1925.WEBRip.mp4", kMovies, {}, "The Phantom of the Opera", 1925, 2.3) << named("SHERLOCK_JR_1080p.mp4", kMovies, {}, "Sherlock Jr.", 1924, 1.9)
      << named("reel_02.avi", kMovies, {}, nullptr, 0, 0.4) << named("old film from the attic.mkv", kMovies, {}, nullptr, 0, 3.6);

    l << film(Kind::Facts, q("Detour"), 1945, q("No Poster")) << film(Kind::Facts, q("The Stranger"), 1946, q("No Poster or Description")) << film(Kind::Facts, q("Scarlet Street"), 1945, q("No Poster"))
      << film(Kind::Facts, q("Suddenly"), 1954, q("No Description")) << film(Kind::Facts, q("The Hitch-Hiker"), 1953, q("No Poster or Description"));

    struct Gap {
        const char *show, *season, *missing;
        int count, last;
    };
    for (const Gap& g : {Gap{"Dragnet (1951)", "Season 3", "2", 1, 24}, Gap{"The Lucy Show (1962)", "Season 2", "4 to 9", 6, 28}, Gap{"One Step Beyond (1959)", "Season 1", "12, 13 and 17", 3, 22}, Gap{"Bonanza (1959)", "Season 2", "7", 1, 34}}) {
        Finding f = finding(Kind::Episodes, kShows, q(g.show), q(g.season), q(g.season), -1, 90);
        f.name = q(g.show).section(q(" ("), 0, 0);
        f.missing = q(g.missing);
        f.count = g.count;
        f.last = g.last;
        f.why = QStringLiteral("%1 has %2 episodes, up to episode %3.").arg(f.what).arg(g.last - g.count).arg(g.last);
        f.itemType = q("Series");
        f.item = f.id;
        l << f;
    }

    using S = QList<core::jelly::Stream>;
    const QDate today = QDate::currentDate();
    const int year = today.year() - (today < QDate(today.year(), 12, 12) ? 1 : 0);       // (none of them was added in the future)
    const QDate december(year, 12, 12), march(year, 3, 3);
    l << twice(q("Metropolis"), 1927, {version(q("Metropolis (1927)"), "4K", 88.0, 8889, december, S{video("hevc", 3840, 2160, 79, 8), sound("flac", 2), subtitle("eng"), subtitle("ger"), subtitle("fre")}),
                                       version(q("Metropolis (1927)"), "1080p", 8.4, 8884, march, S{video("h264", 1920, 1080, 7.6, 8), sound("aac", 2), subtitle("eng")})})
      << twice(q("Charade"), 1963, {version(q("Charade (1963)"), "4K", 56.9, 6802, december, S{video("hevc", 3840, 2160, 62, 10), sound("truehd", 8), subtitle("eng")}),
                                    version(q("Charade (1963)"), "1080p", 31.2, 6799, march, S{video("h264", 1920, 1080, 34, 8), sound("ac3", 6), subtitle("eng")})})
      << twice(q("Night of the Living Dead"), 1968, {version(q("Night of the Living Dead (1968)"), "4K", 41.4, 5790, december, S{video("hevc", 3840, 2160, 58, 8), sound("aac", 1), subtitle("eng")}),
                                                     version(q("Night of the Living Dead (1968)"), "1080p", 39.6, 5788, march, S{video("h264", 1920, 1080, 55, 8), sound("flac", 1)})})
      << twice(q("His Girl Friday"), 1940, {version(q("His Girl Friday (1940)"), "1080p", 24.8, 5520, december, S{video("h264", 1920, 1080, 35, 8), sound("aac", 1), subtitle("eng")}),
                                            version(q("His Girl Friday (1940)"), "720p", 15.6, 5516, march, S{video("h264", 1280, 720, 23, 8), sound("aac", 1)})})
      << show(q("Bonanza"), 1959, q("Season 1, 2 Twice"), {copy(kShows + q("/Bonanza (1959)"), {{1, 32}, {2, 34}, {3, 34}, {4, 34}}, 96.2, march, S{video("h264", 1920, 1080, 6.8, 8), sound("ac3", 2), subtitle("eng"), subtitle("ger")}),
                                                           copy(kMoreShows + q("/Bonanza (1959) [imdbid-tt0052451]"), {{1, 32}, {2, 34}, {5, 33}}, 41.7, december, S{video("h264", 1280, 720, 3.1, 8), sound("aac", 2), subtitle("eng")})})
      << show(q("Dragnet"), 1951, q("Season 1-3 Twice"), {copy(kShows + q("/Dragnet (1951)"), {{1, 14}, {2, 38}, {3, 23}}, 28.4, march, S{video("h264", 960, 720, 3.4, 8), sound("aac", 1)}),
                                                          copy(kMoreShows + q("/Dragnet (1951)"), {{1, 14}, {2, 38}, {3, 23}, {4, 40}}, 35.9, december, S{video("h264", 960, 720, 2.9, 8), sound("aac", 1)})});

    struct Left {
        const char *name, *what;
        const QString& root;
        const char* in;
        double size, days;
    };
    const Left left[] = {
        {"Extras", "Empty Folder", kMovies, "Detour (1945)", -1, 303}, {"New Folder", "Empty Folder", kMovies, "", -1, 42}, {"Season 04", "Empty Folder", kShows, "The Lucy Show (1962)", -1, 82},
        {"Subs", "Empty Folder", kMovies, "D.O.A. (1950)", -1, 303}, {"Subs", "Empty Folder", kMovies, "The Stranger (1946)", -1, 303}, {"temp", "Empty Folder", kDownloads, "", -1, 131},
        {"Battleship Potemkin (1925).mkv.part", "Half Download", kDownloads, "", 9.1 * kGB, 21}, {"Faust (1926).mkv.part", "Half Download", kDownloads, "", 7.4 * kGB, 26},
        {"The Gold Rush (1925).mkv.part", "Half Download", kDownloads, "", 5.2 * kGB, 30}, {"dragnet.s03e07.mkv.part", "Half Download", kDownloads, "", 3.1 * kGB, 48},
        {"one.step.beyond.s01e12.mkv.part", "Half Download", kDownloads, "", 2.2 * kGB, 48}, {"The Stranger (1946) - 4K.mkv.part", "Half Download", kDownloads, "", 1.6 * kGB, 0},
        {"charade-sample.mkv", "Sample", kMovies, "Charade (1963)", 412 * kMB, 82}, {"sample.mkv", "Sample", kMovies, "His Girl Friday (1940)", 388 * kMB, 149},
        {"sample.mkv", "Sample", kMovies, "Scarlet Street (1945)", 340 * kMB, 149}, {"doa-sample.mkv", "Sample", kMovies, "D.O.A. (1950)", 310 * kMB, 160},
        {"sample.mp4", "Sample", kMovies, "The Kid (1921)", 305 * kMB, 171}, {"metropolis.sample.mkv", "Sample", kMovies, "Metropolis (1927)", 290 * kMB, 18},
        {"sample.mkv", "Sample", kMovies, "Nosferatu (1922)", 280 * kMB, 190}, {"faust-sample.mkv", "Sample", kMovies, "Faust (1926)", 265 * kMB, 26},
        {"sample.avi", "Sample", kMovies, "The Lost World (1925)", 240 * kMB, 202}, {"sample.mkv", "Sample", kMovies, "Sunrise (1927)", 215 * kMB, 210}, {"wings-sample.mkv", "Sample", kMovies, "Wings (1927)", 231 * kMB, 230}};
    for (const Left& o : left) {
        Finding f = finding(Kind::LeftOver, o.root, q(o.in), q(o.name), q(o.what), o.size, o.days);
        f.isDir = f.what == q("Empty Folder");
        f.count = f.isDir ? 0 : 1;
        if (o.days == 0) {
            f.modified = QDateTime::currentSecsSinceEpoch() - 120;
            f.busy = true;
            f.cannot = q("It changed a few minutes ago, so something may still be writing it.");
        }
        l << f;
    }

    struct Old {
        const char* name;
        int year;
        double gb;
    };
    for (const Old& o : {Old{"Battleship Potemkin", 1925, 7.9}, Old{"Faust", 1926, 9.4}, Old{"Sunrise", 1927, 8.3}, Old{"The Golem", 1920, 2.6}, Old{"Vampyr", 1932, 6.1}, Old{"Man With a Movie Camera", 1929, 4.7}, Old{"Pandora's Box", 1929, 11.2}, Old{"Strike", 1925, 3.8}, Old{"Diary of a Lost Girl", 1929, 5.5}})
        l << film(Kind::Subtitles, q(o.name), o.year, q("No English"), o.gb * kGB);

    l << film(Kind::Heavy, q("Metropolis"), 1927, q("Video, HEVC 10-bit"), 88.0 * kGB) << film(Kind::Heavy, q("Charade"), 1963, q("Sound, TrueHD 7.1"), 56.9 * kGB)
      << film(Kind::Heavy, q("Night of the Living Dead"), 1968, q("Subtitles, pictures instead of text"), 41.4 * kGB) << film(Kind::Heavy, q("D.O.A."), 1950, q("Video, VC-1"), 22.4 * kGB)
      << film(Kind::Heavy, q("Detour"), 1945, q("Sound, DTS-HD"), 18.3 * kGB) << film(Kind::Heavy, q("The Lost World"), 1925, q("Video, WMV"), 2.1 * kGB) << film(Kind::Heavy, q("House on Haunted Hill"), 1959, q("Video, Xvid"), 1.4 * kGB);
    for (qsizetype i = l.size() - 2; i < l.size(); ++i) l[i].path = l.at(i).path.chopped(3) + (i == l.size() - 1 ? q("avi") : q("wmv"));
    return r;
}

QList<Ignored> ignored()
{
    const QDateTime t = checkedAt();
    return {{Kind::LeftOver, q("a"), q("sample-reel.mkv"), q("Movies/The Lost World (1925)"), q("Sample"), t.addDays(-3)},
            {Kind::LeftOver, q("b"), q("Test Folder"), q("Movies"), q("Empty Folder"), t.addDays(-3)},
            {Kind::Names, q("c"), q("cinema-reel-02.mkv"), q("Movies"), q("No Title"), t.addDays(-12)},
            {Kind::Heavy, q("d"), q("The Kid"), q("Movies/The Kid (1921)"), q("Video, VC-1"), t.addDays(-40)}};
}

QList<File> files()
{
    QList<File> l;
    for (const QString& d : {kMovies, kShows, kDownloads, kShows + q("/Bonanza")}) l << File{d, 0, ago(60), 'd', {}};
    for (const Finding& f : report().findings)
        if (f.kind == Kind::Names) l << File{f.path, f.size, f.modified, 'f', {}};
    return l;
}

core::convert::Host host()
{
    core::convert::Host h;
    h.ok = h.pins = true;
    h.user = h.group = 1000;
    h.cores = 8;
    h.tool.kind = core::convert::Tool::Own;
    h.tool.folder = q("/usr/lib/jellyfin-ffmpeg");
    h.tool.h264 = h.tool.often = true;
    h.tool.tone = q("tonemapx");
    return h;
}

core::convert::Probe probe(const Finding& f)
{
    using core::convert::Stream;
    core::convert::Probe p;
    const QString name = f.path.section(QLatin1Char('/'), -1), end = name.section(QLatin1Char('.'), -1);
    p.there = p.writable = true;
    p.size = f.size;
    p.free = qint64(412 * kGB);
    p.was = QStringLiteral("%1 1700000000 66:%2").arg(f.size).arg(name.size());
    p.container = end == QLatin1String("avi") ? q("avi") : end == QLatin1String("wmv") ? q("asf") : q("matroska,webm");
    p.seconds = 75 * 60;
    const bool large = f.size > qint64(80 * kGB), small = f.size < qint64(5 * kGB);
    const auto add = [&p](const char* type, const char* codec) -> Stream& {
        Stream s;
        s.index = int(p.streams.size());
        s.type = q(type);
        s.codec = q(codec);
        p.streams << s;
        return p.streams.last();
    };
    Stream& v = add("video", f.what.contains(QLatin1String("HEVC")) ? "hevc" : f.what.contains(QLatin1String("VC-1")) ? "vc1" : f.what.contains(QLatin1String("WMV")) ? "wmv3" : f.what.contains(QLatin1String("Xvid")) ? "mpeg4" : "h264");
    v.width = large ? 3840 : small ? 640 : 1920;
    v.height = large ? 2160 : small ? 480 : 1080;
    v.bits = large ? 10 : 8;
    v.pixels = large ? q("yuv420p10le") : q("yuv420p");
    v.fps = 23.976;
    Stream& a = add("audio", f.what.contains(QLatin1String("TrueHD")) ? "truehd" : f.what.contains(QLatin1String("DTS")) ? "dts" : small ? "mp3" : "aac");
    a.channels = small ? 2 : f.what.contains(QLatin1String("7.1")) ? 8 : 6;
    a.rate = small ? 128000 : 640000;
    if (f.what.startsWith(QLatin1String("Subtitles"))) add("subtitle", "hdmv_pgs_subtitle").language = q("eng");
    return p;
}

QJsonArray subtitles(const Finding& f)
{
    const QString name = f.name, dots = QString(f.name).remove(QLatin1Char('\'')).replace(QLatin1Char(' '), QLatin1Char('.')), year = QString::number(f.year);
    const auto one = [](const QString& name, double rate, int downloads, bool same = false, bool sounds = false, const char* how = "") {
        return QJsonObject{{q("Id"), name}, {q("Name"), name}, {q("ProviderName"), q("Open Subtitles")}, {q("Format"), q("srt")}, {q("FrameRate"), rate}, {q("DownloadCount"), downloads}, {q("IsHashMatch"), same}, {q("HearingImpaired"), sounds}, {q("Comment"), q(how)}};
    };
    if (f.name == QLatin1String("Vampyr") || f.name == QLatin1String("Diary of a Lost Girl")) return {};
    if (f.name == QLatin1String("Faust")) return {one(QStringLiteral("%1.%2.eng.srt").arg(dots.toLower(), year), 23.976, 1310), one(QStringLiteral("%1 %2 25fps.srt").arg(name, year), 25, 644)};
    return {one(QStringLiteral("%1.%2.Restored.1080p.BluRay.srt").arg(dots, year), 23.976, 4812, true, false, "With the texts of the restored version."), one(QStringLiteral("%1 (%2) 1080p BluRay.srt").arg(name, year), 23.976, 2377),
            one(QStringLiteral("%1.%2.1080p.BluRay.SDH.srt").arg(dots, year), 23.976, 1094, false, true), one(QStringLiteral("%1_%2_eng.srt").arg(name.toLower().replace(QLatin1Char(' '), QLatin1Char('_')), year), 23.976, 861),
            one(QStringLiteral("%1 %2 en.srt").arg(name, year), 25, 203)};
}

QList<core::convert::State> conversions()
{
    using core::convert::State;
    using core::convert::Step;
    QList<State> l;
    for (const Finding& f : report().findings) {
        if (f.kind != Kind::Heavy || f.name == QLatin1String("House on Haunted Hill") || f.what.startsWith(QLatin1String("Subtitles"))) continue;
        State s;
        s.job.id = QStringLiteral("20260102030405-00%1").arg(l.size());
        s.job.title = QStringLiteral("%1 (%2)").arg(f.name).arg(f.year);
        s.job.path = f.path;
        s.job.next = f.path;
        s.job.size = f.size;
        s.job.seconds = 4500;
        s.alive = l.isEmpty();
        s.step = l.isEmpty() ? Step::Converting : Step::Waiting;
        s.at = l.isEmpty() ? 1935 : -1;
        s.speed = l.isEmpty() ? 5.4 : 0;
        l << s;
        if (l.size() == 3) break;
    }
    return l;
}

}  // namespace librarychecksample
