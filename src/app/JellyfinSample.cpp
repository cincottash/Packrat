#include "JellyfinSample.h"

#include <QCryptographicHash>
#include <QPainter>
#include <QSvgRenderer>
#include <QTimeZone>

#include <algorithm>

using namespace core::jelly;

namespace jellyfinsample {

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }
QString when(const QDateTime& t) { return t.toUTC().toString(Qt::ISODate).chopped(1) + QStringLiteral(".0000000Z"); }
double minutes(double m) { return m * 60 * double(kTicks); }
QString made(const QString& from) { return QString::fromLatin1(QCryptographicHash::hash(from.toUtf8(), QCryptographicHash::Md5).toHex()); }   // an id or a key of this name

struct Film {
    const char *id, *name;
    int year;
    const char *art, *colors;                                     // "a b c d"
    int length;                                                   // minutes
    const char *genre, *imdb;
    double rating;
    int share;                                                    // watched so far, in percent; 100: played
    bool favorite;
    const char *codec, *sound;
    const char* about;
};

const Film kFilms[] = {
    {"general", "The General", 1926, "train", "#c98a4b #f2d8a7 #3d2a20 #1d1512", 78, "Comedy", "tt0017925", 8.1, 34, true, "hevc", "aac", "In the American Civil War, a train driver goes after the spies who stole his engine."},
    {"metropolis", "Metropolis", 1927, "city", "#1e2a4a #8a93b8 #d8b04c #e9d48a", 148, "Science Fiction", "tt0017136", 8.3, 42, false, "h264", "dts", "In a city of the future, the son of its master falls in love with a prophet of the workers below."},
    {"nosferatu", "Nosferatu", 1922, "moon", "#20304a #e8e2c8 #0f1a2a #0a1018", 94, "Horror", "tt0013442", 7.8, 100, true, "h264", "ac3", "A count from the mountains buys a house in a small German town, and the plague comes with him."},
    {"moon", "A Trip to the Moon", 1902, "rocket", "#243b55 #e6d9b8 #b9a77d #d86f4c", 13, "Science Fiction", "tt0000417", 8.1, 0, false, "h264", "aac", "Six scholars are shot to the moon in a shell."},
    {"bunny", "Big Buck Bunny", 2008, "rabbit", "#7cc0e8 #6aa84f #d9d4cc #2b2b2b", 10, "Animation", "tt1254207", 6.4, 0, false, "h264", "ac3", "A giant rabbit has had enough of three bullies."},
    {"phantom", "The Phantom of the Opera", 1925, "mask", "#4a1522 #efe6d8", 93, "Horror", "tt0016220", 7.5, 0, false, "h264", "aac", "A masked composer under the Paris opera wants to make a singer a star."},
    {"pirate", "The Black Pirate", 1926, "sea", "#e0a458 #1f5a73 #3b2418", 94, "Adventure", "tt0016654", 7.0, 78, false, "h264", "aac", "A nobleman joins the pirates who killed his father."},
    {"goldrush", "The Gold Rush", 1925, "mountain", "#9fb6cc #f4f7fa #5d728a #2c3b4d", 95, "Comedy", "tt0015864", 8.1, 0, true, "h264", "aac", "A lone prospector looks for gold, food and love in the snow of the Klondike."},
    {"safety", "Safety Last!", 1923, "clock", "#d9c7a3 #f8f1df #5a4a32 #8f3b2f", 74, "Comedy", "tt0014429", 8.0, 100, false, "h264", "aac", "To make his fortune, a shop clerk climbs the outside of a tall building."},
    {"sherlock", "Sherlock Jr.", 1924, "city", "#3a2f45 #a18fb5 #c96f5a #f0c987", 45, "Comedy", "tt0015324", 8.2, 0, false, "h264", "aac", "A projectionist who would like to be a detective dreams himself into the film he shows."},
    {"caligari", "The Cabinet of Dr. Caligari", 1920, "castle", "#2b1d2f #c9a227 #6f4a7a #14090f", 76, "Horror", "tt0010323", 8.0, 0, false, "h264", "aac", "A sleepwalker does what a fairground doctor tells him to."},
    {"kid", "The Kid", 1921, "sun", "#b9845a #f3d9a4 #6e4a34 #3a261c", 68, "Comedy", "tt0012349", 8.2, 0, false, "h264", "aac", "A tramp brings up a child that somebody left behind."},
    {"lostworld", "The Lost World", 1925, "mountain", "#d7a15e #f0dcae #5f7a4a #2f3f28", 100, "Adventure", "tt0016039", 7.0, 0, false, "h264", "aac", "An expedition finds a plateau where dinosaurs still live."},
    {"wings", "Wings", 1927, "plane", "#86aac4 #eef3f6 #4a5f6e #8c3a2b", 144, "Drama", "tt0018578", 7.5, 0, false, "hevc", "truehd", "Two pilots of the First World War love the same woman."},
    {"sunrise", "Sunrise", 1927, "sun", "#28405f #f2b35e #17283e #0d1826", 94, "Drama", "tt0018455", 8.1, 0, false, "h264", "aac", "A farmer is tempted to leave his wife for a woman from the city."},
    {"livingdead", "Night of the Living Dead", 1968, "moon", "#2a2f2a #cfd3bd #151a14 #0b0e0a", 96, "Horror", "tt0063350", 7.8, 0, false, "h264", "aac", "Seven people hide in a farmhouse while the dead walk outside."},
    {"faust", "Faust", 1926, "castle", "#3b1b12 #e0703a #7d2f1b #1a0b07", 107, "Drama", "tt0016847", 8.0, 0, false, "h264", "aac", "An old scholar sells his soul to save his town from the plague."},
    {"sintel", "Sintel", 2010, "mountain", "#5b6f8f #dfe7ef #8a5a3a #33261f", 15, "Animation", "tt1727587", 7.4, 100, false, "h264", "ac3", "A girl looks for the baby dragon that was taken from her."},
    {"steamboat", "Steamboat Bill, Jr.", 1928, "sea", "#b8c4b0 #4b6f74 #7a3f2c", 70, "Comedy", "tt0019421", 7.8, 0, false, "h264", "aac", "The son of a river captain has to prove himself in a storm."},
    {"thief", "The Thief of Bagdad", 1924, "castle", "#2a3566 #e6c15a #7f5aa0 #131a38", 149, "Adventure", "tt0015400", 7.7, 0, false, "h264", "aac", "A thief falls in love with the caliph's daughter and sets out for a treasure."},
    {"tears", "Tears of Steel", 2012, "city", "#22333b #7fa6b0 #d9803f #e8d8b8", 12, "Science Fiction", "tt2285752", 5.5, 0, false, "h264", "ac3", "A group of fighters and scientists try to make up for an old wrong."},
};

struct Show {
    const char *id, *name;
    int year;
    const char *art, *colors, *genre, *imdb;
    double rating;
    const char* status;
    int seasons, episodes, watched;                               // so many in each season; so many were watched
    const char* about;
};
const Show kShows[] = {
    {"early", "Early Films", 1902, "rocket", "#2b3a5a #efe3c4 #b7a16f #d8754f", "Documentary", "tt9000001", 7.9, "Ended", 1, 6, 3, "The first films with a story, in good copies."},
    {"silent", "Silent Classics", 1920, "moon", "#33254a #e9ddf2 #1b1230 #0f0a1c", "Drama", "tt9000002", 8.2, "Continuing", 2, 8, 8, "One silent film a week, with music."},
    {"open", "Open Movies", 2008, "rabbit", "#96cfae #4f8f5f #e6ded2 #2b2b2b", "Animation", "tt9000003", 7.6, "Continuing", 1, 10, 6, "Short films that anybody may copy."},
    {"bonanza", "Bonanza", 1959, "mountain", "#d99b5c #f4dfb7 #7b4a2c #3a2115", "Western", "tt0052451", 7.3, "Ended", 1, 12, 0, "The Cartwrights and their ranch in Nevada."},
    {"beyond", "One Step Beyond", 1959, "castle", "#1c2430 #aebccf #4a5a72 #0b1016", "Mystery", "tt9000004", 7.8, "Ended", 1, 9, 9, "Stories of what nobody could explain."},
    {"annie", "Annie Oakley", 1954, "sun", "#c7743b #f7dca0 #7c3f22 #3f1f12", "Western", "tt0046580", 6.9, "Ended", 1, 8, 0, "The best shot in the West keeps the peace in Diablo."},
};
const char* const kEpisodes[] = {"The Beginning", "On the Train", "The Impossible Voyage", "A Trip to the Moon", "The Conquest of the Pole", "The Merry Frolics", "Big Buck Bunny", "The Last Reel", "In the Snow", "The Lighthouse", "A New Friend", "The Way Home"};

struct Album {
    const char *id, *name, *artist;
    int year;
    const char *art, *colors;
    const char* songs[6];
};
const Album kAlbums[] = {
    {"goldberg", "Goldberg Variations", "Kimiko Ishizaka", 2012, "sun", "#22304a #e6c98f #15203a #0c1426", {"Aria", "Variation 1", "Variation 2", "Variation 3", "Variation 4", "Aria da Capo"}},
    {"rags", "Piano Rags", "Scott Joplin", 1916, "clock", "#7d2f2f #f1e3c6 #3c1717 #d8a24a", {"Maple Leaf Rag", "The Entertainer", "Pineapple Rag", "Solace", "Bethena", "Magnetic Rag"}},
    {"planets", "The Planets", "Gustav Holst", 1918, "rocket", "#0f1c33 #d9c8a0 #8b7a55 #c8553d", {"Mars", "Venus", "Mercury", "Jupiter", "Saturn", "Neptune"}},
    {"peer", "Peer Gynt", "Edvard Grieg", 1888, "mountain", "#8fb3a8 #f3f6ee #4e6f66 #24363a", {"Morning Mood", "The Death of Åse", "Anitra's Dance", "In the Hall of the Mountain King", "Arabian Dance", "Solveig's Song"}},
    {"seasons", "The Four Seasons", "Antonio Vivaldi", 1725, "sun", "#7da06a #f5efc9 #45653a #22331d", {"Spring", "Summer", "Autumn", "Winter", "Largo", "Presto"}},
};

struct Human {
    const char *id, *name, *role, *kind, *film;
};
const Human kPeople[] = {
    {"p1", "Buster Keaton", "Johnnie Gray", "Actor", "general sherlock steamboat"}, {"p2", "Marion Mack", "Annabelle Lee", "Actor", "general"}, {"p3", "Glen Cavender", "Captain Anderson", "Actor", "general"},
    {"p1", "Buster Keaton", "", "Director", "general sherlock"},                     {"p4", "Clyde Bruckman", "", "Director", "general"},           {"p5", "Brigitte Helm", "Maria", "Actor", "metropolis"},
    {"p6", "Fritz Lang", "", "Director", "metropolis"},                              {"p7", "Max Schreck", "Graf Orlok", "Actor", "nosferatu"},      {"p8", "F. W. Murnau", "", "Director", "nosferatu sunrise faust"},
};

const char* art(const QString& name)
{
    static const QHash<QString, const char*> h = {
        {q("moon"), R"(<rect width="120" height="180" fill="A"/><circle cx="78" cy="52" r="26" fill="B"/><path d="M0 132q30-26 60-8t60-12v68H0z" fill="C"/><path d="M34 128v-34l8-10 8 10v34z" fill="D"/>)"},
        {q("train"), R"(<rect width="120" height="180" fill="A"/><path d="M0 60h120v14H0z" fill="B" opacity=".5"/><path d="M12 84h62v34H12zM74 96h30v22H74zM88 78h9v18h-9z" fill="C"/><circle cx="30" cy="124" r="11" fill="D"/><circle cx="60" cy="124" r="11" fill="D"/><circle cx="92" cy="124" r="8" fill="D"/><path d="M0 137h120" stroke="D" stroke-width="3"/>)"},
        {q("city"), R"(<rect width="120" height="180" fill="A"/><path d="M50 26h20v120H50zM22 66h20v80H22zM78 54h22v92H78z" fill="B"/><path d="M0 104l120-24v12L0 116z" fill="C"/><path d="M60 10l4 16h-8z" fill="D"/><path d="M0 146h120v34H0z" fill="D" opacity=".55"/>)"},
        {q("rabbit"), R"(<rect width="120" height="180" fill="A"/><path d="M0 130q60-34 120 0v50H0z" fill="B"/><ellipse cx="60" cy="106" rx="24" ry="28" fill="C"/><path d="M46 84q-12-40 2-44 10 6 8 42zM74 84q12-40-2-44-10 6-8 42z" fill="C"/><circle cx="52" cy="102" r="3" fill="D"/><circle cx="68" cy="102" r="3" fill="D"/>)"},
        {q("rocket"), R"(<rect width="120" height="180" fill="A"/><circle cx="60" cy="78" r="42" fill="B"/><circle cx="46" cy="66" r="7" fill="C"/><circle cx="76" cy="88" r="10" fill="C"/><path d="M74 44l18-22 6 6-18 22z" fill="D"/><path d="M0 150h120v30H0z" fill="C"/>)"},
        {q("mask"), R"(<rect width="120" height="180" fill="A"/><path d="M28 60q32-22 64 0 0 62-32 78Q28 122 28 60z" fill="B"/><path d="M38 78q9-8 18 0-9 8-18 0zM64 78q9-8 18 0-9 8-18 0z" fill="A"/><path d="M46 112q14 8 28 0" stroke="A" stroke-width="4" fill="none"/>)"},
        {q("sea"), R"(<rect width="120" height="180" fill="A"/><path d="M0 112q15-9 30 0t30 0 30 0 30 0v68H0z" fill="B"/><path d="M24 104h72l-12 18H36zM58 40h4v64h-4zM62 46l26 46H62zM58 56v40H32z" fill="C"/>)"},
        {q("mountain"), R"(<rect width="120" height="180" fill="A"/><path d="M0 142l38-66 24 40 18-28 40 54v38H0z" fill="C"/><path d="M38 76l13 22-9 5-7-6-10 1zM80 88l12 16-8 3-6-4-6 2z" fill="B"/><path d="M0 150q60-14 120 0v30H0z" fill="D"/>)"},
        {q("clock"), R"(<rect width="120" height="180" fill="A"/><circle cx="60" cy="80" r="42" fill="C"/><circle cx="60" cy="80" r="35" fill="B"/><path d="M60 80V54M60 80l18 12" stroke="C" stroke-width="5" stroke-linecap="round" fill="none"/><circle cx="60" cy="80" r="4" fill="D"/><path d="M56 122h8v58h-8z" fill="C"/>)"},
        {q("plane"), R"(<rect width="120" height="180" fill="A"/><path d="M0 122q22-16 44-4 18-16 40-2 20-10 36 4v60H0z" fill="B"/><path d="M28 62h64v7H28zM28 84h64v7H28zM56 52h8v48h-8z" fill="C"/><circle cx="60" cy="76" r="9" fill="D"/><path d="M52 100h16l-3 12h-10z" fill="C"/>)"},
        {q("sun"), R"(<rect width="120" height="180" fill="A"/><circle cx="60" cy="92" r="30" fill="B"/><path d="M0 104h120v76H0z" fill="C"/><path d="M34 116h52M42 128h36M50 140h20" stroke="B" stroke-width="4" stroke-linecap="round"/><path d="M0 160h120v20H0z" fill="D"/>)"},
        {q("castle"), R"(<rect width="120" height="180" fill="A"/><path d="M26 70l10-22 10 22v72H26zM50 56l10-28 10 28v86H50zM74 78l10-20 10 20v64H74z" fill="C"/><path d="M34 84h4v10h-4zM58 72h4v12h-4zM82 92h4v10h-4z" fill="B"/><path d="M0 138q60-16 120 0v42H0z" fill="D"/>)"},
        {q("face"), R"(<rect width="120" height="180" fill="A"/><circle cx="60" cy="74" r="28" fill="B"/><path d="M12 180q0-62 48-62t48 62z" fill="C"/><path d="M32 70q4-34 28-34t28 34q-28-18-56 0z" fill="D"/>)"},
    };
    return h.value(name);
}

// Which drawing an item has: its art and its colors.
QPair<QString, QString> drawn(const QString& id)
{
    for (const Film& f : kFilms)
        if (id == QLatin1String(f.id)) return {q(f.art), q(f.colors)};
    for (const Show& s : kShows)
        if (id == QLatin1String(s.id) || id.startsWith(QLatin1String(s.id) + QLatin1Char('-'))) {
            // Each episode has a drawing of its own.
            const int n = id.section(QLatin1Char('-'), 2).toInt();
            if (n == 0) return {q(s.art), q(s.colors)};
            const Film& f = kFilms[(n * 3 + s.year) % std::size(kFilms)];
            return {q(f.art), q(f.colors)};
        }
    for (const Album& a : kAlbums)
        if (id == QLatin1String(a.id)) return {q(a.art), q(a.colors)};
    static const char* const tints[] = {"#4d6278 #e3c6a4 #27384a #3a2a20", "#7a5148 #efd3b6 #3c2a2a #6b4a2c", "#50694f #e8cfae #2c3d2d #2a2320", "#6a5a80 #edd2b8 #382f4c #1f1a18"};
    for (const Human& h : kPeople)
        if (id == QLatin1String(h.id)) return {q("face"), q(tints[(id.at(1).digitValue()) % 4])};
    return {};
}

QJsonObject own(int share, double ticks, bool favorite, int unplayed = 0)
{
    QJsonObject o{{q("IsFavorite"), favorite}, {q("Played"), share >= 100}, {q("PlaybackPositionTicks"), share > 0 && share < 100 ? qRound64(ticks * share / 100) : 0}, {q("PlayCount"), share > 0 ? 1 : 0}};
    if (unplayed) o[q("UnplayedItemCount")] = unplayed;
    return o;
}

QJsonArray media(const QString& path, const char* codec, const char* sound, double ticks, bool large)
{
    const bool hevc = !qstrcmp(codec, "hevc");
    const qint64 rate = hevc ? 24000000 : large ? 9000000 : 4200000;
    const int channels = !qstrcmp(sound, "aac") && !hevc ? 2 : 6;
    return {QJsonObject{{q("Id"), q("source")}, {q("Path"), path}, {q("Container"), q("mkv")}, {q("Size"), qRound64(double(rate) / 8 * ticks / double(kTicks))}, {q("Bitrate"), rate},
                        {q("MediaStreams"), QJsonArray{QJsonObject{{q("Type"), q("Video")}, {q("Codec"), q(codec)}, {q("Width"), hevc ? 2880 : large ? 1440 : 960}, {q("Height"), hevc ? 2160 : large ? 1080 : 720}, {q("BitDepth"), hevc ? 10 : 8}, {q("VideoRange"), q("SDR")}, {q("BitRate"), rate}, {q("IsDefault"), true}},
                                                        QJsonObject{{q("Type"), q("Audio")}, {q("Codec"), q(sound)}, {q("Language"), q("eng")}, {q("Channels"), channels}, {q("IsDefault"), true}},
                                                        QJsonObject{{q("Type"), q("Subtitle")}, {q("Codec"), q("subrip")}, {q("Language"), q("eng")}, {q("IsTextSubtitleStream"), true}},
                                                        QJsonObject{{q("Type"), q("Subtitle")}, {q("Codec"), q("subrip")}, {q("Language"), q("spa")}, {q("IsTextSubtitleStream"), true}, {q("IsExternal"), true}}}}}};
}

QString first(const JellyfinClient::Query& query, const char* key)
{
    for (const auto& p : query)
        if (p.first == QLatin1String(key)) return p.second;
    return {};
}

QJsonObject daily(int hour, int minute = 0) { return {{q("Type"), q("DailyTrigger")}, {q("TimeOfDayTicks"), (hour * 60 + minute) * 60 * double(kTicks)}}; }
QJsonObject interval(int hours) { return {{q("Type"), q("IntervalTrigger")}, {q("IntervalTicks"), hours * 3600 * double(kTicks)}}; }

}  // namespace

World::World(const QDateTime& t) : now(t)
{
    const auto ago = [this](int minutes) { return when(now.addSecs(-60LL * minutes)); };

    // ---- the media ----
    int n = 0;
    for (const Film& f : kFilms) {
        const double ticks = minutes(f.length);
        const QString folder = QStringLiteral("/media/Media_24/Movies/%1 (%2)").arg(q(f.name).remove(QLatin1Char('!'))).arg(f.year);
        QJsonArray people;
        for (const Human& h : kPeople)
            if (q(h.film).split(QLatin1Char(' ')).contains(q(f.id))) people << QJsonObject{{q("Id"), q(h.id)}, {q("Name"), q(h.name)}, {q("Role"), q(h.role)}, {q("Type"), q(h.kind)}, {q("PrimaryImageTag"), q("t")}};
        items << QJsonObject{{q("Id"), q(f.id)}, {q("Type"), q("Movie")}, {q("Name"), q(f.name)}, {q("ProductionYear"), f.year}, {q("PremiereDate"), QStringLiteral("%1-06-0%2T00:00:00.0000000Z").arg(f.year).arg(1 + n % 9)},
                             {q("RunTimeTicks"), ticks}, {q("CommunityRating"), f.rating}, {q("OfficialRating"), f.year > 1950 ? q("PG") : q("NR")}, {q("Overview"), q(f.about)}, {q("Genres"), QJsonArray{q(f.genre)}},
                             {q("Path"), folder + QStringLiteral("/%1 (%2).mkv").arg(q(f.name).remove(QLatin1Char('!'))).arg(f.year)}, {q("Container"), q("mkv")}, {q("ProviderIds"), QJsonObject{{q("Imdb"), q(f.imdb)}}},
                             // (the first ones came lately, the others over the months before)
                             {q("DateCreated"), ago(60 * 20 * (n + 1) + 60 * 24 * 19 * qMax(0, n - 6))}, {q("ImageTags"), QJsonObject{{q("Primary"), q("t")}, {q("Thumb"), q("t")}}}, {q("PrimaryImageAspectRatio"), 2.0 / 3}, {q("ParentId"), q("movies")},
                             {q("UserData"), own(f.share, ticks, f.favorite)}, {q("People"), people}, {q("MediaSources"), media(folder + q("/film.mkv"), f.codec, f.sound, ticks, true)}};
        ++n;
    }
    for (const Show& s : kShows) {
        const QString folder = QStringLiteral("/media/Media_10/Shows/%1 (%2)").arg(q(s.name)).arg(s.year);
        const int all = s.seasons * s.episodes, left = all - s.watched;
        items << QJsonObject{{q("Id"), q(s.id)}, {q("Type"), q("Series")}, {q("Name"), q(s.name)}, {q("IsFolder"), true}, {q("ProductionYear"), s.year}, {q("PremiereDate"), QStringLiteral("%1-09-12T00:00:00.0000000Z").arg(s.year)}, {q("CommunityRating"), s.rating},
                             {q("OfficialRating"), q("TV-PG")}, {q("Overview"), q(s.about)}, {q("Genres"), QJsonArray{q(s.genre)}}, {q("Status"), q(s.status)}, {q("Path"), folder}, {q("ProviderIds"), QJsonObject{{q("Imdb"), q(s.imdb)}}}, {q("ChildCount"), s.seasons},
                             {q("RecursiveItemCount"), all}, {q("DateCreated"), ago(60 * 30 * (n + 1))}, {q("ImageTags"), QJsonObject{{q("Primary"), q("t")}, {q("Thumb"), q("t")}}}, {q("PrimaryImageAspectRatio"), 2.0 / 3}, {q("ParentId"), q("shows")},
                             {q("UserData"), own(left == 0 ? 100 : 0, 0, s.watched == 8, left)}};
        ++n;
        for (int k = 1; k <= s.seasons; ++k) {
            const QString season = QStringLiteral("%1-%2").arg(q(s.id)).arg(k);
            const int seen = qBound(0, s.watched - (k - 1) * s.episodes, s.episodes);
            items << QJsonObject{{q("Id"), season}, {q("Type"), q("Season")}, {q("Name"), QStringLiteral("Season %1").arg(k)}, {q("IsFolder"), true}, {q("IndexNumber"), k}, {q("SeriesId"), q(s.id)}, {q("SeriesName"), q(s.name)}, {q("SeriesPrimaryImageTag"), q("t")},
                                 {q("ImageTags"), QJsonObject{{q("Primary"), q("t")}}}, {q("ParentId"), q(s.id)}, {q("ChildCount"), s.episodes}, {q("Path"), folder + QStringLiteral("/Season %1").arg(k, 2, 10, QLatin1Char('0'))}, {q("UserData"), own(seen == s.episodes ? 100 : 0, 0, false, s.episodes - seen)}};
            for (int e = 1; e <= s.episodes; ++e) {
                const double ticks = minutes(24 + (e * 7) % 25);
                const bool played = e <= seen;
                const QString path = folder + QStringLiteral("/Season %1/%2 - S%1E%3.mkv").arg(k, 2, 10, QLatin1Char('0')).arg(q(s.name)).arg(e, 2, 10, QLatin1Char('0'));
                items << QJsonObject{{q("Id"), QStringLiteral("%1-%2").arg(season).arg(e)}, {q("Type"), q("Episode")}, {q("Name"), q(kEpisodes[(e - 1) % 12])}, {q("IndexNumber"), e}, {q("ParentIndexNumber"), k}, {q("SeriesId"), q(s.id)}, {q("SeriesName"), q(s.name)}, {q("SeasonId"), season},
                                     {q("SeriesPrimaryImageTag"), q("t")}, {q("ImageTags"), QJsonObject{{q("Primary"), q("t")}}}, {q("ParentId"), season}, {q("RunTimeTicks"), ticks}, {q("ProductionYear"), s.year}, {q("PremiereDate"), QStringLiteral("%1-10-%2T00:00:00.0000000Z").arg(s.year).arg(e, 2, 10, QLatin1Char('0'))},
                                     {q("DateCreated"), ago(300 + e * 3 + k * 40)}, {q("Path"), path}, {q("Overview"), q("What happens next is told without a word.")}, {q("ProviderIds"), QJsonObject{{q("Imdb"), q("tt9000100")}}}, {q("UserData"), own(played ? 100 : 0, ticks, false)}, {q("MediaSources"), media(path, "h264", "aac", ticks, false)}};
            }
        }
    }
    for (const Album& a : kAlbums) {
        const QString artist = q("artist-") + q(a.id), folder = QStringLiteral("/media/Media_10/Music/%1/%2").arg(q(a.artist), q(a.name));
        items << QJsonObject{{q("Id"), q(a.id)}, {q("Type"), q("MusicAlbum")}, {q("Name"), q(a.name)}, {q("IsFolder"), true}, {q("AlbumArtist"), q(a.artist)}, {q("ProductionYear"), a.year}, {q("RunTimeTicks"), minutes(23)}, {q("Genres"), QJsonArray{q("Classical")}}, {q("Path"), folder},
                             {q("ImageTags"), QJsonObject{{q("Primary"), q("t")}}}, {q("PrimaryImageAspectRatio"), 1}, {q("ParentId"), q("music")}, {q("DateCreated"), ago(60 * 50 * (n + 1))}, {q("ArtistId"), artist}, {q("UserData"), own(0, 0, !qstrcmp(a.id, "planets"))}, {q("ChildCount"), 6}};
        items << QJsonObject{{q("Id"), artist}, {q("Type"), q("MusicArtist")}, {q("Name"), q(a.artist)}, {q("IsFolder"), true}, {q("ParentId"), q("music")}, {q("DateCreated"), ago(60 * 60 * (n + 1))}, {q("UserData"), own(0, 0, false)}};
        for (int k = 0; k < 6; ++k)
            items << QJsonObject{{q("Id"), QStringLiteral("%1-song-%2").arg(q(a.id)).arg(k + 1)}, {q("Type"), q("Audio")}, {q("Name"), q(a.songs[k])}, {q("Album"), q(a.name)}, {q("AlbumId"), q(a.id)}, {q("AlbumPrimaryImageTag"), q("t")}, {q("AlbumArtist"), q(a.artist)}, {q("IndexNumber"), k + 1},
                                 {q("RunTimeTicks"), minutes(2.6 + 0.7 * k)}, {q("ParentId"), q(a.id)}, {q("Path"), QStringLiteral("%1/%2 %3.flac").arg(folder).arg(k + 1, 2, 10, QLatin1Char('0')).arg(q(a.songs[k]))}, {q("ArtistId"), artist}, {q("UserData"), own(0, 0, false)},
                                 {q("MediaSources"), QJsonArray{QJsonObject{{q("Id"), q("source")}, {q("Container"), q("flac")}, {q("Size"), 31000000 + k * 900000}, {q("Bitrate"), 940000}, {q("MediaStreams"), QJsonArray{QJsonObject{{q("Type"), q("Audio")}, {q("Codec"), q("flac")}, {q("Channels"), 2}}}}}}}};
        ++n;
    }
    QStringList known;
    for (const Human& h : kPeople) {
        if (known.contains(q(h.id))) continue;
        known << q(h.id);
        items << QJsonObject{{q("Id"), q(h.id)}, {q("Type"), q("Person")}, {q("Name"), q(h.name)}, {q("ImageTags"), QJsonObject{{q("Primary"), q("t")}}}, {q("UserData"), own(0, 0, false)}};
    }
    items << QJsonObject{{q("Id"), q("keaton")}, {q("Type"), q("BoxSet")}, {q("Name"), q("Buster Keaton")}, {q("IsFolder"), true}, {q("ProductionYear"), 1924}, {q("Overview"), q("His best films, one after the other.")}, {q("ParentId"), q("collections")}, {q("Holds"), QJsonArray{q("sherlock"), q("general"), q("steamboat")}},
                         {q("ImageTags"), QJsonObject{}}, {q("DateCreated"), ago(9000)}, {q("UserData"), own(0, 0, false)}};
    items << QJsonObject{{q("Id"), q("evening")}, {q("Type"), q("Playlist")}, {q("Name"), q("Movie Night")}, {q("IsFolder"), true}, {q("ParentId"), q("playlists")}, {q("Holds"), QJsonArray{q("nosferatu"), q("caligari"), q("livingdead")}}, {q("DateCreated"), ago(9500)}, {q("UserData"), own(0, 0, false)}};

    // ---- the server ----
    const auto view = [](const char* id, const char* name, const char* kind) {
        return QJsonObject{{q("Id"), q(id)}, {q("Name"), q(name)}, {q("Type"), q("CollectionFolder")}, {q("IsFolder"), true}, {q("CollectionType"), q(kind)}};
    };
    plain[q("/UserViews")] = QJsonObject{{q("Items"), QJsonArray{view("movies", "Movies", "movies"), view("shows", "Shows", "tvshows"), view("music", "Music", "music")}}, {q("TotalRecordCount"), 3}};
    const QJsonObject info{{q("Id"), q("sample")}, {q("ServerName"), q("Media Server")}, {q("Version"), q("10.11.0")}, {q("LocalAddress"), q("http://192.168.1.20:8096")}, {q("OperatingSystem"), QString()}, {q("ProgramDataPath"), q("/config")}, {q("StartupWizardCompleted"), true}, {q("HasPendingRestart"), false}, {q("CanSelfRestart"), true}};
    plain[q("/System/Info")] = info;
    plain[q("/System/Info/Public")] = info;
    plain[q("/Items/Counts")] = QJsonObject{{q("MovieCount"), 1204}, {q("SeriesCount"), 86}, {q("EpisodeCount"), 4310}, {q("AlbumCount"), 312}, {q("SongCount"), 3904}, {q("BoxSetCount"), 41}};

    const auto options = [](bool watch, bool trickplay) {
        return QJsonObject{{q("Enabled"), true}, {q("EnableRealtimeMonitor"), watch}, {q("PreferredMetadataLanguage"), QString()}, {q("MetadataCountryCode"), QString()}, {q("AutomaticRefreshIntervalDays"), 0}, {q("SaveLocalMetadata"), false},
                           {q("EnableTrickplayImageExtraction"), trickplay}, {q("EnableChapterImageExtraction"), false}, {q("EnableEmbeddedTitles"), false}, {q("AutomaticallyAddToCollection"), watch}};
    };
    const auto library = [&](const char* id, const char* name, const char* kind, const char* folder, double progress) {
        QJsonObject o{{q("ItemId"), q(id)}, {q("Name"), q(name)}, {q("CollectionType"), q(kind)}, {q("Locations"), QJsonArray{q(folder)}}, {q("LibraryOptions"), options(true, !qstrcmp(id, "movies"))}, {q("RefreshStatus"), progress >= 0 ? q("Active") : q("Idle")}};
        if (progress >= 0) o[q("RefreshProgress")] = progress;
        return o;
    };
    plain[q("/Library/VirtualFolders")] = QJsonArray{library("movies", "Movies", "movies", "/media/Media_24/Movies", 42), library("shows", "Shows", "tvshows", "/media/Media_10/Shows", -1), library("music", "Music", "music", "/media/Media_10/Music", -1)};

    const auto user = [&](const char* name, bool admin, bool off, const QJsonArray& libraries, int seen) {
        return QJsonObject{{q("Id"), q(name)}, {q("Name"), q(name)}, {q("HasPassword"), true}, {q("LastActivityDate"), ago(seen)}, {q("LastLoginDate"), ago(seen)}, {q("Configuration"), QJsonObject{{q("PlayDefaultAudioTrack"), true}}},
                           {q("Policy"), QJsonObject{{q("IsAdministrator"), admin}, {q("IsDisabled"), off}, {q("IsHidden"), true}, {q("EnableRemoteAccess"), !off}, {q("EnableContentDownloading"), admin}, {q("EnableContentDeletion"), false}, {q("EnableVideoPlaybackTranscoding"), true},
                                                     {q("EnableAudioPlaybackTranscoding"), true}, {q("EnablePlaybackRemuxing"), true}, {q("EnableAllFolders"), admin}, {q("EnabledFolders"), libraries}, {q("RemoteClientBitrateLimit"), admin ? 0 : 20000000}, {q("MaxActiveSessions"), 0},
                                                     {q("AuthenticationProviderId"), q("Default")}, {q("PasswordResetProviderId"), q("Default")}}}};
    };
    plain[q("/Users")] = QJsonArray{user("sam", true, false, {}, 0), user("kim", false, false, {q("movies"), q("shows")}, 62), user("guest", false, true, {q("movies")}, 60 * 24 * 21)};

    const auto device = [&](const char* id, const char* name, const char* app, const char* version, const char* who, int seen) {
        return QJsonObject{{q("Id"), q(id)}, {q("Name"), q(name)}, {q("AppName"), q(app)}, {q("AppVersion"), q(version)}, {q("LastUserName"), q(who)}, {q("LastUserId"), q(who)}, {q("DateLastActivity"), ago(seen)}};
    };
    plain[q("/Devices")] = QJsonObject{{q("Items"), QJsonArray{device("tv", "Living Room TV", "Jellyfin Android TV", "0.18.2", "sam", 0), device("phone", "Phone", "Jellyfin Android", "2.7.1", "kim", 0), device("tablet", "Kitchen Tablet", "Jellyfin Web", "10.11.0", "kim", 62),
                                                                    device("bedroom", "Bedroom TV", "Jellyfin for Roku", "3.0.8", "sam", 60 * 26)}}};
    const auto playing = [&](const QString& id, int atSeconds) {
        QJsonObject o = item(id);
        const QJsonArray sources = o.value(q("MediaSources")).toArray();
        o[q("MediaStreams")] = sources.first().toObject().value(q("MediaStreams"));
        o[q("Bitrate")] = sources.first().toObject().value(q("Bitrate"));
        return qMakePair(o, QJsonObject{{q("PositionTicks"), atSeconds * double(kTicks)}, {q("IsPaused"), false}, {q("PlayMethod"), q("DirectPlay")}, {q("CanSeek"), true}});
    };
    const auto session = [&](const char* id, const char* who, const char* name, const char* app, const char* version, const char* address, int seen) {
        return QJsonObject{{q("Id"), q(id)}, {q("UserId"), q(who)}, {q("UserName"), q(who)}, {q("Client"), q(app)}, {q("ApplicationVersion"), q(version)}, {q("DeviceName"), q(name)}, {q("DeviceId"), q(id).section(QLatin1Char('-'), 1)}, {q("RemoteEndPoint"), q(address)},
                           {q("LastActivityDate"), ago(seen)}, {q("SupportsRemoteControl"), true}, {q("SupportedCommands"), QJsonArray{q("DisplayMessage"), q("SetVolume")}}, {q("PlayableMediaTypes"), QJsonArray{q("Audio"), q("Video")}}, {q("IsActive"), true}};
    };
    QJsonObject a = session("a-tv", "sam", "Living Room TV", "Jellyfin Android TV", "0.18.2", "192.168.1.31", 0), b = session("b-phone", "kim", "Phone", "Jellyfin Android", "2.7.1", "192.168.1.44", 0), c = session("c-tablet", "kim", "Kitchen Tablet", "Jellyfin Web", "10.11.0", "192.168.1.45", 7);
    auto p = playing(q("general"), 26 * 60 + 10);
    a[q("NowPlayingItem")] = p.first;
    a[q("PlayState")] = p.second;
    p = playing(q("metropolis"), 3764);
    p.second[q("PlayMethod")] = q("Transcode");
    b[q("NowPlayingItem")] = p.first;
    b[q("PlayState")] = p.second;
    b[q("TranscodingInfo")] = QJsonObject{{q("IsVideoDirect"), true}, {q("IsAudioDirect"), false}, {q("AudioCodec"), q("aac")}, {q("VideoCodec"), q("h264")}, {q("Bitrate"), 9100000}, {q("CompletionPercentage"), 61.0}, {q("TranscodeReasons"), QJsonArray{q("AudioCodecNotSupported")}}, {q("HardwareAccelerationType"), q("none")}};
    plain[q("/Sessions")] = QJsonArray{a, b, c};

    const auto event = [&](int id, const char* text, const char* type, const char* who, const char* what, const char* level, int minutes, const char* more = "") {
        return QJsonObject{{q("Id"), id}, {q("Name"), q(text)}, {q("ShortOverview"), q(more)}, {q("Type"), q(type)}, {q("UserId"), q(who)}, {q("ItemId"), q(what)}, {q("Severity"), q(level)}, {q("Date"), ago(minutes)}};
    };
    const QJsonArray events{event(212, "sam is playing The General on Living Room TV", "VideoPlayback", "sam", "general", "Information", 26), event(211, "kim is playing Metropolis on Phone", "VideoPlayback", "kim", "metropolis", "Information", 63),
                            event(210, "kim is online from Kitchen Tablet", "SessionStarted", "kim", "", "Information", 70, "Jellyfin Web"), event(209, "Failed login try from guest", "AuthenticationFailed", "", "", "Warning", 185, "IP address: 192.168.1.60"),
                            event(208, "Clean Transcode Directory completed", "TaskCompleted", "", "", "Information", 240, "Run time: 2 seconds"), event(207, "On the Train was added to Bonanza", "ItemAdded", "", "bonanza-1-2", "Information", 300),
                            event(206, "sam has finished playing Safety Last! on Living Room TV", "VideoPlaybackStopped", "sam", "safety", "Information", 1300), event(205, "Download missing subtitles failed", "TaskFailed", "", "", "Error", 1500, "The service didn't answer."),
                            event(204, "sam has disconnected from Bedroom TV", "SessionEnded", "sam", "", "Information", 1560), event(203, "TMDb was updated to 10.11.0", "PluginUpdated", "", "", "Information", 4200)};
    plain[q("/System/ActivityLog/Entries")] = QJsonObject{{q("Items"), events}, {q("TotalRecordCount"), 212}};

    const auto task = [&](const char* id, const char* key, const char* name, const char* group, const char* about, const QJsonArray& triggers, int ended, int seconds, const char* how = "Completed") {
        QJsonObject o{{q("Id"), q(id)}, {q("Key"), q(key)}, {q("Name"), q(name)}, {q("Category"), q(group)}, {q("Description"), q(about)}, {q("State"), q("Idle")}, {q("Triggers"), triggers}, {q("IsHidden"), false}};
        if (ended >= 0) o[q("LastExecutionResult")] = QJsonObject{{q("Status"), q(how)}, {q("StartTimeUtc"), when(now.addSecs(-60LL * ended - seconds))}, {q("EndTimeUtc"), ago(ended)}, {q("ErrorMessage"), !qstrcmp(how, "Failed") ? q("The service didn't answer.") : QString()}};
        return o;
    };
    QJsonObject scan = task("scan", "RefreshLibrary", "Scan Media Library", "Library", "Looks for new and changed files in every library.", {interval(12)}, 130, 212);
    scan[q("State")] = q("Running");
    scan[q("CurrentProgressPercentage")] = 42.0;
    plain[q("/ScheduledTasks")] = QJsonArray{scan, task("chapters", "RefreshChapterImages", "Extract Chapter Images", "Library", "Makes a picture for each chapter of the videos.", {daily(2)}, 60 * 13, 340),
                                             task("trickplay", "RefreshTrickplayImages", "Generate Trickplay Images", "Library", "Makes the pictures that are shown over the time bar.", {daily(3)}, 60 * 12, 2400), task("people", "RefreshPeople", "Refresh People", "Library", "Fetches the facts and pictures of actors and directors.", {interval(168)}, 60 * 60, 65),
                                             task("subtitles", "DownloadSubtitles", "Download Missing Subtitles", "Library", "Looks for subtitles on the internet.", {interval(24)}, 1500, 8, "Failed"), task("cache", "DeleteCacheFiles", "Clean Cache Directory", "Maintenance", "Deletes what the server doesn't need any more.", {interval(24)}, 500, 3),
                                             task("logs", "CleanLogFiles", "Clean Log Directory", "Maintenance", "Deletes logs that are older than a few days.", {interval(24)}, 500, 1), task("transcodes", "DeleteTranscodeFiles", "Clean Transcode Directory", "Maintenance", "Deletes converted video that is older than a day.", {QJsonObject{{q("Type"), q("StartupTrigger")}}, interval(24)}, 240, 2),
                                             task("database", "OptimizeDatabaseTask", "Optimize Database", "Maintenance", "Makes the database smaller and faster.", {interval(24)}, 700, 11), task("plugins", "PluginUpdates", "Update Plugins", "Application", "Fetches newer versions of plugins that update automatically.", {QJsonObject{{q("Type"), q("StartupTrigger")}}, interval(24)}, 700, 4)};

    const auto plugin = [](const char* id, const char* name, const char* version, const char* status, const char* about, bool removable) {
        return QJsonObject{{q("Id"), q(id)}, {q("Name"), q(name)}, {q("Version"), q(version)}, {q("Status"), q(status)}, {q("Description"), q(about)}, {q("CanUninstall"), removable}};
    };
    plain[q("/Plugins")] = QJsonArray{plugin("tmdb", "TMDb", "10.11.0.0", "Active", "Facts and pictures from The Movie Database.", false), plugin("omdb", "OMDb", "10.11.0.0", "Active", "Facts from the Open Movie Database.", false), plugin("musicbrainz", "MusicBrainz", "10.11.0.0", "Active", "Facts about albums and artists.", false),
                                      plugin("subtitles", "Open Subtitles", "20.0.0.0", "Active", "Fetches subtitles from opensubtitles.com.", true), plugin("reports", "Reports", "18.0.0.0", "Disabled", "Lists of what is in the libraries.", true)};
    const auto package = [this](const char* id, const char* name, const char* group, const char* about, const char* version) {
        QJsonArray versions;
        for (int k = 0; k < 2; ++k)
            versions << QJsonObject{{q("version"), k ? QStringLiteral("%1.0.0.0").arg(q(version).section(QLatin1Char('.'), 0, 0).toInt() - 1) : q(version)}, {q("targetAbi"), q("10.11.0.0")}, {q("changelog"), q("Smaller fixes.")}, {q("repositoryName"), q("Jellyfin Stable")}, {q("repositoryUrl"), q("https://repo.jellyfin.org/files/plugin/manifest.json")}, {q("timestamp"), when(now.addDays(-20 - 200 * k))}};
        return QJsonObject{{q("guid"), q(id)}, {q("name"), q(name)}, {q("category"), q(group)}, {q("overview"), q(about)}, {q("description"), q(about)}, {q("owner"), q("jellyfin")}, {q("versions"), versions}};
    };
    plain[q("/Packages")] = QJsonArray{package("anidb", "AniDB", "Anime", "Facts about anime from AniDB.", "11.0.0.0"), package("bookshelf", "Bookshelf", "Books", "Facts about books and comics.", "13.0.0.0"), package("fanart", "Fanart", "Metadata", "Posters and backdrops from fanart.tv.", "13.0.0.0"),
                                       package("ldap", "LDAP Authentication", "Authentication", "Users sign in with the accounts of a directory.", "21.0.0.0"), package("subtitles", "Open Subtitles", "Subtitles", "Fetches subtitles from opensubtitles.com.", "21.0.0.0"), package("reports", "Reports", "General", "Lists of what is in the libraries.", "18.0.0.0"),
                                       package("trakt", "Trakt", "General", "Keeps what you watched on trakt.tv.", "27.0.0.0"), package("webhook", "Webhook", "Notifications", "Tells other programs what happens here.", "18.0.0.0")};
    plain[q("/Repositories")] = QJsonArray{QJsonObject{{q("Name"), q("Jellyfin Stable")}, {q("Url"), q("https://repo.jellyfin.org/files/plugin/manifest.json")}, {q("Enabled"), true}}};
    plain[q("/Auth/Keys")] = QJsonObject{{q("Items"), QJsonArray{QJsonObject{{q("AccessToken"), made(q("sonarr"))}, {q("AppName"), q("Sonarr")}, {q("DateCreated"), ago(60 * 24 * 90)}}, QJsonObject{{q("AccessToken"), made(q("radarr"))}, {q("AppName"), q("Radarr")}, {q("DateCreated"), ago(60 * 24 * 88)}}}}};

    QJsonArray logs;
    for (int k = 0; k < 4; ++k) logs << QJsonObject{{q("Name"), QStringLiteral("log_%1.log").arg(now.addDays(-k).toString(q("yyyyMMdd")))}, {q("Size"), k ? 1800000 - k * 240000 : 412000}, {q("DateModified"), ago(k * 1440 + 1)}};
    logs << QJsonObject{{q("Name"), QStringLiteral("FFmpeg.Remux-%1.log").arg(now.toString(q("yyyy-MM-dd")))}, {q("Size"), 38000}, {q("DateModified"), ago(63)}};
    plain[q("/System/Logs")] = logs;
    const auto backup = [&](int days, bool all) {
        return QJsonObject{{q("Path"), QStringLiteral("/config/data/backups/jellyfin-backup-%1.zip").arg(now.addDays(-days).toString(q("yyyyMMddHHmmss")))}, {q("ServerVersion"), q("10.11.0")}, {q("DateCreated"), when(now.addDays(-days))}, {q("Options"), QJsonObject{{q("Database"), true}, {q("Metadata"), all}, {q("Subtitles"), all}, {q("Trickplay"), false}}}};
    };
    plain[q("/Backup")] = QJsonArray{backup(9, false), backup(38, true)};
    const auto folder = [](const char* path, double used, double free, const char* device) { return QJsonObject{{q("Path"), q(path)}, {q("UsedSpace"), used * 1e9}, {q("FreeSpace"), free * 1e9}, {q("DeviceId"), q(device)}, {q("StorageType"), q("Fixed")}}; };
    plain[q("/System/Info/Storage")] = QJsonObject{{q("ProgramDataFolder"), folder("/config", 121, 127, "system")}, {q("CacheFolder"), folder("/cache", 121, 127, "system")}, {q("TranscodingTempFolder"), folder("/cache/transcodes", 121, 127, "system")}, {q("LogFolder"), folder("/config/log", 121, 127, "system")},
                                                   {q("Libraries"), QJsonArray{QJsonObject{{q("Name"), q("Movies")}, {q("Folders"), QJsonArray{folder("/media/Media_24/Movies", 14800, 7100, "b")}}}, QJsonObject{{q("Name"), q("Shows")}, {q("Folders"), QJsonArray{folder("/media/Media_10/Shows", 6300, 2700, "a")}}},
                                                                               QJsonObject{{q("Name"), q("Music")}, {q("Folders"), QJsonArray{folder("/media/Media_10/Music", 6300, 2700, "a")}}}}}};

    plain[q("/System/Configuration")] = QJsonObject{{q("ServerName"), q("Media Server")}, {q("UICulture"), q("en-US")}, {q("PreferredMetadataLanguage"), q("en")}, {q("MetadataCountryCode"), q("US")}, {q("QuickConnectAvailable"), true}, {q("LogFileRetentionDays"), 3}, {q("ActivityLogRetentionDays"), 30},
                                                   {q("EnableGroupingMoviesIntoCollections"), false}, {q("EnableGroupingShowsIntoCollections"), false}, {q("DisplaySpecialsWithinSeasons"), true}, {q("EnableFolderView"), false}, {q("LibraryMonitorDelay"), 60}, {q("LibraryScanFanoutConcurrency"), 0}, {q("ParallelImageEncodingLimit"), 0},
                                                   {q("CachePath"), QString()}, {q("MetadataPath"), QString()}, {q("EnableSlowResponseWarning"), true}, {q("EnableMetrics"), false}, {q("CorsHosts"), QJsonArray{q("*")}}, {q("MinResumePct"), 5}, {q("MaxResumePct"), 90}, {q("MinResumeDurationSeconds"), 300}, {q("RemoteClientBitrateLimit"), 0},
                                                   {q("IsStartupWizardCompleted"), true},
                                                   {q("TrickplayOptions"), QJsonObject{{q("EnableHwAcceleration"), false}, {q("EnableHwEncoding"), false}, {q("EnableKeyFrameOnlyExtraction"), false}, {q("ScanBehavior"), q("NonBlocking")}, {q("ProcessPriority"), q("BelowNormal")}, {q("Interval"), 10000}, {q("WidthResolutions"), QJsonArray{320}}, {q("JpegQuality"), 90}, {q("ProcessThreads"), 1}}}};
    plain[q("/System/Configuration/encoding")] = QJsonObject{{q("HardwareAccelerationType"), q("nvenc")}, {q("HardwareDecodingCodecs"), QJsonArray{q("h264"), q("hevc"), q("vc1"), q("mpeg2video")}}, {q("EnableDecodingColorDepth10Hevc"), true}, {q("EnableHardwareEncoding"), true}, {q("AllowHevcEncoding"), false}, {q("AllowAv1Encoding"), false},
                                                            {q("EncoderPreset"), q("auto")}, {q("H264Crf"), 23}, {q("H265Crf"), 28}, {q("EncodingThreadCount"), -1}, {q("EnableTonemapping"), true}, {q("TonemappingAlgorithm"), q("bt2390")}, {q("DeinterlaceMethod"), q("yadif")}, {q("EnableThrottling"), false}, {q("ThrottleDelaySeconds"), 180},
                                                            {q("EnableSegmentDeletion"), false}, {q("SegmentKeepSeconds"), 720}, {q("TranscodingTempPath"), QString()}, {q("VaapiDevice"), q("/dev/dri/renderD128")}};
    plain[q("/System/Configuration/network")] = QJsonObject{{q("BaseUrl"), QString()}, {q("EnableHttps"), false}, {q("RequireHttps"), false}, {q("CertificatePath"), QString()}, {q("CertificatePassword"), QString()}, {q("InternalHttpPort"), 8096}, {q("InternalHttpsPort"), 8920}, {q("PublicHttpPort"), 8096}, {q("PublicHttpsPort"), 8920},
                                                           {q("AutoDiscovery"), true}, {q("EnableIPv4"), true}, {q("EnableIPv6"), false}, {q("EnableRemoteAccess"), true}, {q("LocalNetworkSubnets"), QJsonArray{}}, {q("LocalNetworkAddresses"), QJsonArray{}}, {q("KnownProxies"), QJsonArray{q("172.18.0.0/16")}}, {q("IgnoreVirtualInterfaces"), true},
                                                           {q("RemoteIPFilter"), QJsonArray{}}, {q("IsRemoteIPFilterBlacklist"), false}, {q("PublishedServerUriBySubnet"), QJsonArray{}}, {q("VirtualInterfaceNames"), QJsonArray{q("veth")}}};
    plain[q("/System/Configuration/branding")] = QJsonObject{{q("LoginDisclaimer"), QString()}, {q("CustomCss"), QString()}, {q("SplashscreenEnabled"), true}};

    const auto two = [](std::initializer_list<QPair<const char*, const char*>> l, const char* name, const char* code) {
        QJsonArray all;
        for (const auto& [n, k] : l) all << QJsonObject{{q(name), q(n)}, {q(code), q(k)}};
        return all;
    };
    plain[q("/Localization/Cultures")] = two({{"Dutch", "nl"}, {"English", "en"}, {"French", "fr"}, {"German", "de"}, {"Italian", "it"}, {"Japanese", "ja"}, {"Portuguese", "pt"}, {"Spanish", "es"}}, "DisplayName", "TwoLetterISOLanguageName");
    plain[q("/Localization/Countries")] = two({{"Canada", "CA"}, {"France", "FR"}, {"Germany", "DE"}, {"Japan", "JP"}, {"Spain", "ES"}, {"United Kingdom", "GB"}, {"United States", "US"}}, "DisplayName", "TwoLetterISORegionName");
    plain[q("/Localization/Options")] = two({{"Deutsch", "de"}, {"English", "en-US"}, {"English (United Kingdom)", "en-GB"}, {"Español", "es"}, {"Français", "fr"}}, "Name", "Value");
    QJsonArray ages;
    for (const auto& [name, age] : std::initializer_list<QPair<const char*, int>>{{"G", 0}, {"TV-G", 0}, {"PG", 10}, {"TV-PG", 10}, {"PG-13", 13}, {"TV-14", 14}, {"R", 17}, {"TV-MA", 17}, {"NC-17", 18}})
        ages << QJsonObject{{q("Name"), q(name)}, {q("Value"), age}, {q("RatingScore"), QJsonObject{{q("score"), age}}}};
    plain[q("/Localization/ParentalRatings")] = ages;
    plain[q("/Environment/Drives")] = QJsonArray{QJsonObject{{q("Name"), q("/")}, {q("Path"), q("/")}, {q("Type"), q("Directory")}}};
    watch();
    dress();
}

QJsonObject World::item(const QString& id) const
{
    for (const QJsonObject& o : items)
        if (plainId(o.value(q("Id")).toString()) == plainId(id)) return o;
    return {};
}

// Four weeks of two users: what they watched and when, the starts and stops of it, and how often in all.
// What Pictures and Details shows of a film: tags, other pictures, the collections it is in.
void World::dress()
{
    for (QJsonObject& o : items) {
        if (o.value(q("Id")) != QLatin1String("metropolis")) continue;
        o[q("OriginalTitle")] = q("Metropolis");
        o[q("SortName")] = q("metropolis");
        o[q("Tags")] = QJsonArray{q("Silent"), q("Restored")};
        o[q("LockedFields")] = QJsonArray();
        o[q("LockData")] = false;
        o[q("BackdropImageTags")] = QJsonArray{q("t")};
        QJsonObject tags = o.value(q("ImageTags")).toObject();
        tags[q("Logo")] = q("t");
        o[q("ImageTags")] = tags;
    }
    const auto set = [this](const char* id, const char* name, int many, const QStringList& first) {
        QJsonArray holds = QJsonArray::fromStringList(first);
        for (const Film& f : kFilms)
            if (holds.size() < many && f.id != QLatin1String("metropolis") && !first.contains(q(f.id))) holds << q(f.id);
        sets << QJsonObject{{q("Id"), q(id)}, {q("Type"), q("BoxSet")}, {q("Name"), q(name)}, {q("IsFolder"), true}, {q("Holds"), holds}, {q("ChildCount"), many}};
    };
    set("set-lang", "Fritz Lang", 4, {q("metropolis"), q("lang-1"), q("lang-2"), q("lang-3")});
    set("set-classics", "Silent Classics", 18, {q("metropolis")});
    set("set-science", "Science Fiction", 9, {q("moon"), q("tears")});
    set("set-together", "Seen Together", 12, {});
}

void World::watch()
{
    struct Line {
        int days, at;                                             // so many days ago, at this time of day (100 * h + min)
        const char *who, *what;
        int left = 0;                                             // left after so many minutes; 0: watched to its end
    };
    static const Line lines[] = {
        {0, 26, "sam", "general", -1},          {0, 63, "kim", "metropolis", -1},       // (still running: minutes ago)
        {1, 2042, "kim", "bonanza-1-12"},       {1, 1305, "sam", "nosferatu"},          {2, 2130, "sam", "beyond-1-9"},         {2, 2015, "kim", "sherlock", 21},       {3, 2105, "sam", "caligari"},
        {3, 1930, "kim", "bonanza-1-11"},       {4, 2040, "sam", "safety"},             {4, 1815, "kim", "bonanza-1-10"},       {5, 2110, "sam", "beyond-1-8"},         {5, 1500, "kim", "nosferatu"},
        {5, 1700, "kim", "sherlock"},           {6, 2200, "sam", "pirate", 73},         {7, 1945, "kim", "bonanza-1-9"},        {8, 2030, "sam", "silent-1-8"},         {8, 2145, "kim", "bonanza-1-8"},
        {9, 2100, "kim", "annie-1-7"},          {10, 2330, "sam", "general"},           {11, 1400, "sam", "safety"},            {11, 1630, "kim", "nosferatu"},         {12, 2020, "sam", "beyond-1-7"},
        {12, 2110, "sam", "beyond-1-6"},        {13, 1905, "kim", "bonanza-1-7"},       {14, 2015, "sam", "silent-1-7"},        {15, 2050, "kim", "annie-1-6"},         {15, 2135, "kim", "annie-1-5"},
        {16, 2120, "sam", "open-1-6"},          {17, 2000, "sam", "livingdead"},        {17, 2145, "kim", "sherlock"},          {18, 1310, "kim", "bonanza-1-6"},       {18, 1540, "sam", "general"},
        {19, 2045, "sam", "beyond-1-5"},        {20, 2130, "kim", "bonanza-1-5"},       {22, 1950, "sam", "sintel"},            {22, 2015, "sam", "silent-1-6"},        {23, 2035, "kim", "safety"},
        {24, 2100, "sam", "caligari"},          {24, 1515, "kim", "metropolis", 62},    {25, 1430, "sam", "general"},           {25, 2010, "kim", "annie-1-4"},         {26, 2140, "sam", "beyond-1-4"},
        {27, 2005, "kim", "bonanza-1-4"},       {28, 2115, "sam", "safety"},            {29, 1900, "kim", "nosferatu"},
    };
    QList<QPair<QDateTime, QJsonObject>> all;
    int id = 5000;
    const auto event = [&](const QDateTime& at, const char* who, const QJsonObject& what, bool stop) {
        const QString series = what.value(q("SeriesName")).toString(), name = (series.isEmpty() ? QString() : series + q(" - ")) + what.value(q("Name")).toString();
        all << qMakePair(at, QJsonObject{{q("Id"), --id}, {q("Name"), QStringLiteral("%1 %2 %3 on %4").arg(q(who), stop ? q("has finished playing") : q("is playing"), name, !qstrcmp(who, "sam") ? q("Living Room TV") : q("Phone"))},
                                         {q("Type"), stop ? q("VideoPlaybackStopped") : q("VideoPlayback")}, {q("UserId"), q(who)}, {q("ItemId"), what.value(q("Id"))}, {q("Severity"), q("Information")}, {q("Date"), when(at)}});
    };
    const auto mark = [&](const char* who, const QString& what, int times, bool done, double at, const QDateTime& last) {
        QJsonObject& o = seen[q(who) + QLatin1Char('/') + what];
        const bool known = !o.isEmpty();
        o[q("PlayCount")] = o.value(q("PlayCount")).toInt() + times;
        if (known && o.contains(q("LastPlayedDate"))) return;     // (the latest one is told first)
        o[q("Played")] = done;
        o[q("PlaybackPositionTicks")] = at;
        if (last.isValid()) o[q("LastPlayedDate")] = when(last);
    };
    for (const Line& l : lines) {
        const QJsonObject o = item(q(l.what));
        const double long_ = o.value(q("RunTimeTicks")).toDouble();
        const QDateTime from = l.left < 0 ? now.addSecs(-60LL * l.at) : QDateTime(now.toLocalTime().date().addDays(-l.days), QTime(l.at / 100, l.at % 100)).toUTC();
        event(from, l.who, o, false);
        if (l.left >= 0) event(from.addMSecs(qint64((l.left ? minutes(l.left) : long_) / 10000) + 95000), l.who, o, true);
        mark(l.who, q(l.what), 1, l.left == 0, l.left > 0 ? minutes(l.left - 1) : l.left < 0 ? minutes(l.at) : 0, from);
    }
    // What was watched before that: Jellyfin only knows how often.
    const auto earlier = [&](const char* who, const QString& what, int times) { mark(who, what, times, true, 0, {}); };
    earlier("sam", q("general"), 2);
    earlier("sam", q("safety"), 1);
    earlier("kim", q("general"), 1);
    earlier("sam", q("sintel"), 1);
    earlier("kim", q("sintel"), 1);
    for (int e = 1; e <= 12; ++e) {
        if (e <= 9) earlier("sam", QStringLiteral("beyond-1-%1").arg(e), 1);
        if (e <= 4) earlier("kim", QStringLiteral("beyond-1-%1").arg(e), 1);
        if (e <= 8) earlier("sam", QStringLiteral("silent-1-%1").arg(e), 1);
        if (e <= 6) earlier("kim", QStringLiteral("silent-1-%1").arg(e), 1);
        if (e <= 6) earlier("sam", QStringLiteral("open-1-%1").arg(e), 1);
        if (e <= 3) earlier("sam", QStringLiteral("early-1-%1").arg(e), 1);
        if (e <= 7) earlier("kim", QStringLiteral("annie-1-%1").arg(e), 1);
        if (e <= 2) earlier("sam", QStringLiteral("bonanza-1-%1").arg(e), 1);
        earlier("kim", QStringLiteral("bonanza-1-%1").arg(e), 1);
    }
    all << qMakePair(now.addDays(-30), QJsonObject{{q("Id"), 1}, {q("Name"), q("sam is online from Living Room TV")}, {q("Type"), q("SessionStarted")}, {q("UserId"), q("sam")}, {q("Severity"), q("Information")}, {q("Date"), when(now.addDays(-30))}});
    std::sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (const auto& [at, o] : std::as_const(all)) watched << o;
}

QByteArray World::log(const QString& name) const
{
    if (name.startsWith(QLatin1String("FFmpeg"))) return "ffmpeg version 7.1.2-Jellyfin\nInput #0, matroska,webm, from 'file:/media/Media_24/Movies/Metropolis (1927)/Metropolis (1927).mkv':\n  Duration: 02:28:00.00, bitrate: 9000 kb/s\nStream #0:1 -> #0:1 (dts (dca) -> aac (libfdk_aac))\n";
    QByteArray l;
    const auto line = [&](int minutes, const char* level, const char* text) { l += '[' + now.addSecs(-60LL * minutes).toString(q("yyyy-MM-dd HH:mm:ss.zzz")).toLatin1() + " +00:00] [" + level + "] " + text + '\n'; };
    line(640, "INF", "[1] Main: Jellyfin version: \"10.11.0\"");
    line(640, "INF", "[1] Main: Operating system: Linux");
    line(639, "INF", "[1] Emby.Server.Implementations.ApplicationHost: Running startup tasks");
    line(639, "INF", "[1] Main: Startup complete 0:00:04.2170412");
    line(240, "INF", "[31] Emby.Server.Implementations.ScheduledTasks.TaskManager: Clean Transcode Directory Completed after 0 minute(s) and 2 seconds");
    line(185, "WRN", "[44] Jellyfin.Server.Implementations.Users.UserManager: Authentication request for guest has been denied (IP: 192.168.1.60).");
    line(120, "ERR", "[52] MediaBrowser.Providers.Subtitles.SubtitleManager: Error downloading subtitles from Open Subtitles");
    l += "System.Net.Http.HttpRequestException: The service didn't answer.\n   at MediaBrowser.Providers.Subtitles.SubtitleManager.SearchSubtitles(SubtitleSearchRequest request)\n";
    line(63, "INF", "[18] Jellyfin.Api.Helpers.TranscodingJobHelper: Starting FFmpeg for Metropolis (1927)");
    line(26, "INF", "[18] Emby.Server.Implementations.Session.SessionManager: Playback started: The General, by sam");
    line(5, "INF", "[27] Emby.Server.Implementations.ScheduledTasks.TaskManager: Executing Scan Media Library");
    return l;
}

QJsonArray World::select(const JellyfinClient::Query& query, int* total) const
{
    const QStringList types = first(query, "includeItemTypes").split(QLatin1Char(','), Qt::SkipEmptyParts);
    const QString parent = first(query, "parentId"), text = first(query, "searchTerm"), genre = first(query, "genreIds"), person = first(query, "personIds"), artist = first(query, "albumArtistIds") + first(query, "artistIds"), only = first(query, "isFavorite"), played = first(query, "isPlayed"), filters = first(query, "filters");
    const bool deep = first(query, "recursive") == QLatin1String("true");
    const auto under = [this](QJsonObject o, const QString& id) {
        for (int k = 0; k < 5 && !o.isEmpty(); ++k) {
            const QString up = o.value(q("ParentId")).toString();
            if (up == id) return true;
            o = item(up);
        }
        return false;
    };
    const QJsonArray holds = parent.isEmpty() ? QJsonArray() : item(parent).value(q("Holds")).toArray();
    QList<QJsonObject> l;
    const QString who = first(query, "enableUserData") == QLatin1String("true") ? first(query, "userId") : QString(), ids = first(query, "ids");
    const QStringList chosen = ids.split(QLatin1Char(','), Qt::SkipEmptyParts);
    for (QJsonObject o : items) {
        if (!who.isEmpty()) o[q("UserData")] = seen.value(who + QLatin1Char('/') + o.value(q("Id")).toString(), own(0, 0, false));
        if (!chosen.isEmpty()) {
            if (chosen.contains(o.value(q("Id")).toString())) l << o;
            continue;
        }
        const QJsonObject mine = o.value(q("UserData")).toObject();
        if (!types.isEmpty() && !types.contains(o.value(q("Type")).toString())) continue;
        if (types.isEmpty() && holds.isEmpty() && parent.isEmpty() && text.isEmpty()) continue;
        if (!holds.isEmpty() ? !holds.contains(o.value(q("Id"))) : !parent.isEmpty() && !(deep ? under(o, parent) : o.value(q("ParentId")).toString() == parent)) continue;
        if (!text.isEmpty() && !o.value(q("Name")).toString().contains(text, Qt::CaseInsensitive)) continue;
        if (!genre.isEmpty() && !o.value(q("Genres")).toArray().contains(genre)) continue;
        if (!artist.isEmpty() && o.value(q("ArtistId")).toString() != artist) continue;
        if (only == QLatin1String("true") && !mine.value(q("IsFavorite")).toBool()) continue;
        if (!played.isEmpty() && mine.value(q("Played")).toBool() != (played == QLatin1String("true"))) continue;
        if (filters == QLatin1String("IsResumable") && mine.value(q("PlaybackPositionTicks")).toDouble() <= 0) continue;
        if (!person.isEmpty()) {
            bool in = false;
            for (const QJsonValue& v : o.value(q("People")).toArray()) in = in || v.toObject().value(q("Id")).toString() == person;
            if (!in) continue;
        }
        l << o;
    }
    const QString by = first(query, "sortBy").section(QLatin1Char(','), 0, 0);
    static const QHash<QString, QString> keys = {{q("DateCreated"), q("DateCreated")}, {q("PremiereDate"), q("PremiereDate")}, {q("CommunityRating"), q("CommunityRating")}, {q("Runtime"), q("RunTimeTicks")}, {q("ProductionYear"), q("ProductionYear")}, {q("AlbumArtist"), q("AlbumArtist")}, {q("SortName"), q("Name")}, {q("IsFolder"), q("Name")}};
    if (const QString key = keys.value(by); !key.isEmpty()) {
        const auto name = [](const QJsonObject& o) { return o.value(q("Name")).toString().remove(QRegularExpression(q("^(The|A) "))); };
        std::stable_sort(l.begin(), l.end(), [&](const QJsonObject& a, const QJsonObject& b) {
            if (key == QLatin1String("Name")) return name(a).compare(name(b), Qt::CaseInsensitive) < 0;
            const QJsonValue x = a.value(key), y = b.value(key);
            return x.isDouble() || y.isDouble() ? x.toDouble() < y.toDouble() : x.toString() < y.toString();
        });
    }
    if (by == QLatin1String("PlayCount")) std::stable_sort(l.begin(), l.end(), [](const QJsonObject& a, const QJsonObject& b) { return a.value(q("UserData")).toObject().value(q("PlayCount")).toInt() < b.value(q("UserData")).toObject().value(q("PlayCount")).toInt(); });
    if (first(query, "sortOrder") == QLatin1String("Descending")) std::reverse(l.begin(), l.end());
    *total = int(l.size());
    const int from = first(query, "startIndex").toInt(), most = first(query, "limit").isEmpty() ? int(l.size()) : first(query, "limit").toInt();
    QJsonArray some;
    for (const QJsonObject& o : l.mid(from, most)) some << o;
    return some;
}

QByteArray World::answer(const QString& path, const JellyfinClient::Query& query) const
{
    const auto bytes = [](const QJsonValue& v) { return v.isArray() ? QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact) : QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact); };
    const auto list = [&](const QJsonArray& l, int total = -1) { return bytes(QJsonObject{{q("Items"), l}, {q("TotalRecordCount"), total < 0 ? int(l.size()) : total}, {q("StartIndex"), 0}}); };
    if (path == QLatin1String("/System/ActivityLog/Entries") && first(query, "limit") == QLatin1String("1000")) {
        const int from = first(query, "startIndex").toInt();
        QJsonArray l;
        for (int k = from; k < qMin(from + 1000, int(watched.size())); ++k) l << watched.at(k);
        return list(l, int(watched.size()));
    }
    if (plain.contains(path)) return bytes(plain.value(path));
    const int most = first(query, "limit").isEmpty() ? 1000 : first(query, "limit").toInt();
    int total = 0;
    if (path == QLatin1String("/Items") && first(query, "includeItemTypes") == QLatin1String("BoxSet") && first(query, "limit") == QLatin1String("2000")) {
        QJsonArray l;
        for (const QJsonObject& o : sets) l << o;
        return list(l);
    }
    if (path == QLatin1String("/Items")) {
        for (const QJsonObject& o : sets) {
            if (first(query, "parentId") != o.value(q("Id")).toString()) continue;
            QJsonArray l;
            for (const QJsonValue& id : o.value(q("Holds")).toArray()) l << (item(id.toString()).isEmpty() ? QJsonObject{{q("Id"), id}, {q("Type"), q("Movie")}, {q("Name"), id}} : item(id.toString()));
            return list(l);
        }
        const QJsonArray l = select(query, &total);
        return list(l, total);
    }
    if (path == QLatin1String("/Items/Latest")) {
        const QString parent = first(query, "parentId");
        const JellyfinClient::Query all{{q("parentId"), parent}, {q("recursive"), q("true")}, {q("includeItemTypes"), parent == QLatin1String("movies") ? q("Movie") : parent == QLatin1String("music") ? q("MusicAlbum") : q("Series")}, {q("limit"), QString::number(most)}};
        return bytes(select(all, &total));
    }
    if (path == QLatin1String("/UserItems/Resume")) return list(select({{q("recursive"), q("true")}, {q("includeItemTypes"), q("Movie,Episode")}, {q("filters"), q("IsResumable")}, {q("limit"), QString::number(most)}}, &total));
    if (path == QLatin1String("/Shows/NextUp")) {
        QJsonArray l;
        QStringList had;
        const QString one = first(query, "seriesId");
        for (const QJsonObject& o : items) {
            const QString of = o.value(q("SeriesId")).toString();
            if (o.value(q("Type")) != QLatin1String("Episode") || had.contains(of) || (!one.isEmpty() && of != one) || o.value(q("UserData")).toObject().value(q("Played")).toBool()) continue;
            had << of;
            // (a show that nobody began isn't in Next Up of all shows)
            bool begun = !one.isEmpty();
            for (const QJsonObject& e : items) begun = begun || (e.value(q("SeriesId")).toString() == of && e.value(q("Type")) == QLatin1String("Episode") && e.value(q("UserData")).toObject().value(q("Played")).toBool());
            if (begun && l.size() < most) l << o;
        }
        return list(l);
    }
    if (path == QLatin1String("/Items/Filters2")) {
        QJsonArray l;
        QStringList had;
        for (const QJsonObject& o : items) {
            const QString g = o.value(q("Genres")).toArray().first().toString();
            if (o.value(q("ParentId")).toString() != first(query, "parentId") || g.isEmpty() || had.contains(g)) continue;
            had << g;
            l << QJsonObject{{q("Name"), g}, {q("Id"), g}};
        }
        return bytes(QJsonObject{{q("Genres"), l}});
    }
    if (path == QLatin1String("/Persons")) return list(select({{q("includeItemTypes"), q("Person")}, {q("searchTerm"), first(query, "searchTerm")}, {q("recursive"), q("true")}}, &total));
    if (path == QLatin1String("/System/Logs/Log")) return log(first(query, "name"));
    if (path == QLatin1String("/Users/Me")) {
        for (const QJsonValue& v : plain.value(q("/Users")).toArray())
            if (v.toObject().value(q("Id")) == QLatin1String("sam")) return bytes(v);
        return {};
    }
    if (path == QLatin1String("/Environment/DirectoryContents")) {
        static const QHash<QString, QStringList> tree = {{q("/"), {q("config"), q("cache"), q("media")}}, {q("/media"), {q("Media_10"), q("Media_24")}}, {q("/media/Media_10"), {q("Shows"), q("Music"), q("Home Videos")}}, {q("/media/Media_24"), {q("Movies"), q("Documentaries")}}};
        const QString at = first(query, "path");
        QJsonArray l;
        for (const QString& n : tree.value(at)) l << QJsonObject{{q("Name"), n}, {q("Path"), (at == QLatin1String("/") ? QString() : at) + QLatin1Char('/') + n}, {q("Type"), q("Directory")}};
        return bytes(l);
    }
    const QStringList parts = path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    const QString of = parts.value(1), what = parts.value(2);
    if (parts.value(0) == QLatin1String("Users") && parts.size() == 2) {
        for (const QJsonValue& v : plain.value(q("/Users")).toArray())
            if (v.toObject().value(q("Id")).toString() == of) return bytes(v);
        return {};
    }
    if (parts.value(0) == QLatin1String("Items") && parts.size() == 2) {
        const QJsonObject o = item(of);
        return o.isEmpty() ? QByteArray() : bytes(o);
    }
    if (parts.value(0) == QLatin1String("Items") && what == QLatin1String("RemoteImages")) {
        const QJsonObject o = item(of);
        if (o.isEmpty()) return {};
        const QString kind = first(query, "type");
        if (parts.value(3) == QLatin1String("Providers"))
            return bytes(QJsonArray{QJsonObject{{q("Name"), q("TheMovieDb")}, {q("SupportedImages"), QJsonArray{q("Primary"), q("Backdrop"), q("Logo")}}}, QJsonObject{{q("Name"), q("The Open Movie Database")}, {q("SupportedImages"), QJsonArray{q("Primary")}}}});
        struct Look {
            const char* language;
            int width, height;
        };
        static const Look looks[] = {{"de", 2000, 3000}, {"en", 2000, 3000}, {"en", 1400, 2100}, {"en", 1000, 1500}, {"fr", 1000, 1500}, {"de", 680, 1000}, {"", 2000, 3000}};
        QJsonArray l;
        const int many = kind == QLatin1String("Primary") ? 23 : kind == QLatin1String("Backdrop") ? 10 : 2;
        for (int k = 0; k < many; ++k) {
            const Look& x = looks[k % std::size(looks)];
            const bool tall = kind == QLatin1String("Primary"), logo = kind == QLatin1String("Logo");
            QJsonObject one{{q("ProviderName"), k == 3 && tall ? q("The Open Movie Database") : q("TheMovieDb")}, {q("Url"), QStringLiteral("sample:%1/%2/%3").arg(kind, of).arg(k)}, {q("Type"), kind},
                            {q("Width"), tall ? x.width : logo ? 800 : k % 2 ? 1920 : 3840}, {q("Height"), tall ? x.height : logo ? 310 : k % 2 ? 1080 : 2160}, {q("CommunityRating"), 8.0 - 0.2 * k}, {q("VoteCount"), 40}};
            if (const QString language = logo ? q("en") : tall ? q(x.language) : QString(); !language.isEmpty()) one[q("Language")] = language;
            l << one;
        }
        return bytes(QJsonObject{{q("Images"), l}, {q("TotalRecordCount"), l.size()}, {q("Providers"), QJsonArray{q("TheMovieDb"), q("The Open Movie Database")}}});
    }
    if (parts.value(0) == QLatin1String("Items") && what == QLatin1String("Images") && parts.size() == 3) {
        const QJsonObject o = item(of), tags = o.value(q("ImageTags")).toObject();
        const bool tall = o.value(q("PrimaryImageAspectRatio")).toDouble() < 0.9;
        QJsonArray l;
        if (tags.contains(q("Primary"))) l << QJsonObject{{q("ImageType"), q("Primary")}, {q("ImageTag"), tags.value(q("Primary"))}, {q("Width"), 1000}, {q("Height"), tall ? 1500 : 1000}};
        if (tags.contains(q("Logo"))) l << QJsonObject{{q("ImageType"), q("Logo")}, {q("ImageTag"), tags.value(q("Logo"))}, {q("Width"), 800}, {q("Height"), 310}};
        int n = 0;
        for (const QJsonValue& t : o.value(q("BackdropImageTags")).toArray()) l << QJsonObject{{q("ImageType"), q("Backdrop")}, {q("ImageIndex"), n++}, {q("ImageTag"), t}, {q("Width"), 1920}, {q("Height"), 1080}};
        return bytes(l);
    }
    if (parts.value(0) == QLatin1String("Items") && what == QLatin1String("Similar")) {
        const QJsonObject o = item(of);
        QJsonArray near, far;                                     // the same genre first
        for (const QJsonObject& x : items)
            if (x.value(q("Type")) == o.value(q("Type")) && x != o) (x.value(q("Genres")) == o.value(q("Genres")) ? near : far) << x;
        for (const QJsonValue& v : std::as_const(far)) near << v;
        while (near.size() > qMin(most, 12)) near.removeLast();
        return list(near);
    }
    if (parts.value(0) == QLatin1String("Shows") && (what == QLatin1String("Seasons") || what == QLatin1String("Episodes"))) {
        const bool seasons = what == QLatin1String("Seasons");
        const QString season = first(query, "seasonId");
        QJsonArray l;
        for (const QJsonObject& x : items)
            if (x.value(q("SeriesId")).toString() == of && x.value(q("Type")) == (seasons ? QLatin1String("Season") : QLatin1String("Episode")) && (seasons || season.isEmpty() || x.value(q("SeasonId")).toString() == season) && l.size() < most) l << x;
        return list(l);
    }
    if (parts.value(0) == QLatin1String("Playlists") && what == QLatin1String("Items")) {
        QJsonArray l;
        for (const QJsonValue& id : item(of).value(q("Holds")).toArray()) l << item(id.toString());
        return list(l);
    }
    return {};
}

namespace {

// A drawing in these colors: the part of it that is `box`.
QImage drawnIn(const char* drawing, const QString& colors, const QString& box, const QSize& size)
{
    QString svg = QString::fromUtf8(drawing);
    const QStringList c = colors.split(QLatin1Char(' '));
    for (int k = 0; k < c.size(); ++k) svg.replace(QStringLiteral("\"%1\"").arg(QChar(ushort('A' + k))), QStringLiteral("\"%1\"").arg(c.at(k)));
    QImage img(size, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::black);
    QSvgRenderer r(QStringLiteral("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"%1\">%2</svg>").arg(box, svg).toUtf8());
    QPainter paint(&img);
    paint.setRenderHint(QPainter::Antialiasing);
    r.render(&paint);
    return img;
}

// A title on a picture, as wide as fits into the box.
void titled(QImage& img, const QString& text, const QRectF& box, const QColor& ink, bool slanted)
{
    QPainter p(&img);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    QFont f(QStringLiteral("Georgia"));
    f.setStyleHint(QFont::Serif);
    f.setBold(true);
    f.setItalic(slanted);
    f.setPixelSize(100);
    const QFontMetricsF fm(f);
    f.setPixelSize(qBound(8, int(100 * qMin(box.width() / qMax(1.0, fm.horizontalAdvance(text)), box.height() / fm.height())), 400));
    p.setFont(f);
    p.setPen(ink);
    p.drawText(box, Qt::AlignCenter, text);
}

QImage logo(const QString& title, const QColor& ink, bool slanted)
{
    QImage img(800, 310, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    titled(img, title, QRectF(20, 20, 760, 270), ink, slanted);
    return img;
}

}  // namespace

QImage found(const QString& address)
{
    struct Look {
        const char *art, *colors;
        double at;                                                // where its title stands, from the top; 0: it has none
        const char* ink;
        bool slanted;
    };
    static const Look looks[] = {{"city", "#2a1712 #d98a3a #efd9a8 #7a3320", 0.905, "#f3d9a4", false}, {"face", "#c8b384 #e8dcbf #7a5a2a #a98430", 0.115, "#3b2814", false}, {"clock", "#111a20 #2f3d48 #c9a24a #e8dcbf", 0.115, "#efdfae", true},
                                 {"rocket", "#0f3a3e #d8e4d0 #2d7a76 #e0703f", 0.92, "#0f2f33", false}, {"sun", "#7a2020 #f2c04a #3a0f12 #1c0608", 0.17, "#f2c04a", false}, {"castle", "#d8d2c2 #1d1d1d #2c2c2c #111111", 0.895, "#efe9da", false},
                                 {"city", "#3a3e46 #aab2bf #e4e6ea #22252b", 0, "", false}};
    const QStringList parts = address.section(QLatin1Char(':'), 1).split(QLatin1Char('/'));
    const QString kind = parts.value(0), id = parts.value(1);
    const int n = parts.value(2).toInt();
    const Look& x = looks[qAbs(n) % std::size(looks)];
    static const World all;
    QString title = all.item(id).value(q("Name")).toString();
    if (title.isEmpty()) title = q("Film");
    if (kind == QLatin1String("Logo")) return logo(n % 2 ? title : title.toUpper(), n % 2 ? QColor(q("#c9a24a")) : QColor(q("#e4e6ea")), n % 2);
    const bool tall = kind == QLatin1String("Primary");
    // (the same seven again and again, in colors of their own)
    QString colors = q(x.colors);
    if (n >= int(std::size(looks))) {
        QStringList c = colors.split(QLatin1Char(' '));
        for (QString& one : c) {
            const QColor was(one);
            one = QColor::fromHsl((was.hslHue() + 360 + 47 * (n / int(std::size(looks)))) % 360, was.hslSaturation(), was.lightness()).name();
        }
        colors = c.join(QLatin1Char(' '));
    }
    QImage img = drawnIn(art(q(x.art)), colors, tall ? q("0 0 120 180") : q("0 38 120 67.5"), tall ? QSize(400, 600) : QSize(640, 360));
    if (tall && x.at > 0) titled(img, x.slanted ? title : title.toUpper(), QRectF(28, img.height() * x.at - 34, img.width() - 56, 68), QColor(q(x.ink)), x.slanted);
    return img;
}

QImage picture(const Picture& p)
{
    if (p.kind == QLatin1String("Logo")) return logo(World().item(p.item).value(q("Name")).toString().toUpper(), QColor(q("#d8b04c")), false);
    const auto [name, colors] = drawn(p.item);
    const char* drawing = art(name);
    if (!drawing) return {};
    // A poster is the whole drawing; a wide picture its middle, a cover the part around that.
    bool square = false;
    for (const Album& a : kAlbums) square = square || p.item == QLatin1String(a.id);
    const bool wide = p.kind != QLatin1String("Primary") || p.item.count(QLatin1Char('-')) == 2;
    const QString box = wide ? q("0 38 120 67.5") : square ? q("0 28 120 120") : q("0 0 120 180");
    return drawnIn(drawing, colors, box, wide ? QSize(960, 540) : square ? QSize(600, 600) : QSize(600, 900));
}

namespace {
JellyfinClient::Server server() { return {q("http://192.168.1.20:8096"), q("Media Server"), q("10.11.0"), q("sample"), true}; }
}  // namespace

void show(JellyfinClient& c)
{
    const auto w = std::make_shared<World>();
    c.showSample(server(), q("sam"), [w](const QString& path, const JellyfinClient::Query& query) { return w->answer(path, query); }, &picture);
}

void found(JellyfinClient& c) { c.showFoundSample({server()}); }

Item item(const QString& name)
{
    const World w;
    for (const QJsonObject& o : w.items)
        if (o.value(q("Name")).toString() == name) return parseItem(o);
    return {};
}

}  // namespace jellyfinsample
