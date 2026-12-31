#include "SpaceSample.h"

#include <QDateTime>

#include <cmath>

namespace spacesample {

namespace {

constexpr double kGB = 1073741824.0;

struct Film {
    const char* name;
    double size;             // GB; 0: one of the others
    const char* ending;
    double second = 0;       // the 1080p one beside a 4K one
};

// The big ones first, as in the list of the biggest files.
const Film kFilms[] = {
    {"Metropolis (1927)", 88.0, "mkv", 8.6}, {"The Gold Rush (1925)", 66.2, "mkv"}, {"Steamboat Bill, Jr. (1928)", 61.9, "iso"}, {"His Girl Friday (1940)", 59.0, "mkv", 13.4},
    {"Carnival of Souls (1962)", 58.3, "mp4"}, {"Charade (1963)", 56.9, "mkv", 30.8}, {"The Kid (1921)", 52.7, "mkv"}, {"Big Buck Bunny (2008)", 48.8, "mkv"},
    {"The Stranger (1946)", 45.1, "iso"}, {"Tears of Steel (2012)", 42.6, "mp4"}, {"Night of the Living Dead (1968)", 41.4, "mkv", 39.6}, {"Sintel (2010)", 39.4, "mkv"},
    {"A Trip to the Moon (1902)", 36.0, "avi"}, {"Battleship Potemkin (1925)", 33.8, "mkv"}, {"Man With a Movie Camera (1929)", 31.5, "mp4"},
    {"The General (1926)", 0, "mkv"}, {"Nosferatu (1922)", 0, "mkv"}, {"The Cabinet of Dr. Caligari (1920)", 0, "iso"}, {"Safety Last! (1923)", 0, "mkv"}, {"Sherlock Jr. (1924)", 0, "mkv"},
    {"The Phantom of the Opera (1925)", 0, "avi"}, {"The Lost World (1925)", 0, "mkv"}, {"D.O.A. (1950)", 0, "mkv"}, {"Detour (1945)", 0, "mkv"}, {"Scarlet Street (1945)", 0, "mp4"},
    {"The Hitch-Hiker (1953)", 0, "mkv"}, {"House on Haunted Hill (1959)", 0, "mkv"}, {"The Last Man on Earth (1964)", 0, "avi"}, {"My Man Godfrey (1936)", 0, "mkv"}, {"Faust (1926)", 0, "mp4"},
    {"Wings (1927)", 0, "iso"}, {"Sunrise (1927)", 0, "mkv"}, {"Seven Chances (1925)", 0, "mkv"}, {"Our Hospitality (1923)", 0, "mkv"}, {"The Navigator (1924)", 0, "mkv"},
    {"Go West (1925)", 0, "mp4"}, {"Three Ages (1923)", 0, "mkv"}, {"The Freshman (1925)", 0, "mkv"}, {"Girl Shy (1924)", 0, "mkv"}, {"Speedy (1928)", 0, "avi"},
    {"The Circus (1928)", 0, "mkv"}, {"A Woman of Paris (1923)", 0, "mkv"}, {"The Pilgrim (1923)", 0, "mkv"}, {"Greed (1924)", 0, "mp4"}, {"The Big Parade (1925)", 0, "mkv"},
    {"Ben-Hur (1925)", 0, "mkv"}, {"The Thief of Bagdad (1924)", 0, "mkv"}, {"Robin Hood (1922)", 0, "mkv"}, {"The Mark of Zorro (1920)", 0, "mp4"}, {"The Black Pirate (1926)", 0, "mkv"},
    {"Haxan (1922)", 0, "mkv"}, {"The Golem (1920)", 0, "avi"}, {"Destiny (1921)", 0, "mkv"}, {"Dr. Mabuse the Gambler (1922)", 0, "mkv"}, {"Die Nibelungen (1924)", 0, "mkv"},
    {"Woman in the Moon (1929)", 0, "mp4"}, {"Pandora's Box (1929)", 0, "mkv"}, {"Diary of a Lost Girl (1929)", 0, "mkv"}, {"Strike (1925)", 0, "mkv"}, {"October (1928)", 0, "mp4"},
    {"Mother (1926)", 0, "mkv"}, {"Earth (1930)", 0, "mkv"}, {"The Passion of Joan of Arc (1928)", 0, "mkv"}, {"Napoleon (1927)", 0, "mkv"}, {"The Little Shop of Horrors (1960)", 0, "mp4"},
    {"A Bucket of Blood (1959)", 0, "avi"}, {"The Terror (1963)", 0, "mkv"}, {"Dementia 13 (1963)", 0, "mkv"}, {"The Bat (1959)", 0, "mkv"}, {"The Brain That Wouldn't Die (1962)", 0, "mp4"},
    {"Plan 9 from Outer Space (1957)", 0, "mkv"}, {"Teenagers from Outer Space (1959)", 0, "mkv"}, {"The Killer Shrews (1959)", 0, "mkv"}, {"Gulliver's Travels (1939)", 0, "mp4"}, {"Meet John Doe (1941)", 0, "mkv"},
    {"Penny Serenade (1941)", 0, "mkv"}, {"Father's Little Dividend (1951)", 0, "mkv"}, {"Royal Wedding (1951)", 0, "mp4"}, {"Beat the Devil (1953)", 0, "mkv"}, {"The Man with the Golden Arm (1955)", 0, "mkv"},
    {"Suddenly (1954)", 0, "avi"}, {"Impact (1949)", 0, "mkv"}, {"Quicksand (1950)", 0, "mp4"}, {"The Red House (1947)", 0, "iso"}, {"Santa Fe Trail (1940)", 0, "mkv"}, {"One-Eyed Jacks (1961)", 0, "mkv"},
};

class Disk {
public:
    QByteArray out;
    void folder(const QByteArray& path) { put(path, 'd', 4096); }
    void file(const QByteArray& path, double gb) { put(path, 'f', qint64(gb * kGB)); }
    // The same in every picture, and still not all alike.
    double some()
    {
        m_seed = m_seed * 1103515245u + 12345u;
        return ((m_seed >> 16) & 0x7fff) / 32768.0;
    }
    // Together `gb` in that many files, whose sizes differ by about a fifth.
    template <class F>
    void files(int count, double gb, F path)
    {
        std::vector<double> parts;
        double all = 0;
        for (int i = 0; i < count; ++i) all += parts.emplace_back(0.86 + 0.28 * some());
        for (int i = 0; i < count; ++i) file(path(i), gb * parts[size_t(i)] / all);
    }
    qint64 day = 0;          // the next files are from about so many days ago; -1: from just now

private:
    void put(const QByteArray& path, char kind, qint64 bytes)
    {
        static const qint64 now = QDateTime(QDate(2026, 12, 29), QTime(20, 0)).toSecsSinceEpoch();
        const qint64 at = day < 0 ? now : now - (day + qint64(some() * 6)) * 86400;
        out += QByteArray::number(bytes) + '\t' + QByteArray::number((bytes + 4095) / 4096 * 8) + '\t' + QByteArray::number(at) + ".0\t" + kind + "\t1\t1:1\t" + path + '\0';
    }
    quint32 m_seed = 20261229;
};

QByteArray two(int n) { return QByteArray::number(n).rightJustified(2, '0'); }

}  // namespace

core::space::Tree tree()
{
    const QByteArray top = "/srv/media";
    Disk d;
    d.folder(top);

    const QByteArray movies = top + "/Movies";
    d.folder(movies);
    double named = 0;
    int others = 0;
    for (const Film& f : kFilms) {
        named += f.size + f.second;
        others += f.size == 0;
    }
    double left = 1.92 * 1024 - named;
    int k = 0;
    for (const Film& f : kFilms) {
        const QByteArray name = f.name, in = movies + '/' + name;
        d.day = 3 + qint64(d.some() * 660);
        d.folder(in);
        double size = f.size;
        if (size == 0) {     // from 23 GB down
            const double usual = left / (others - k);
            size = std::min(23.0 - 0.02 * k, usual * 1.12);
            left -= size;
            ++k;
        }
        d.file(in + '/' + name + (f.second > 0 ? " - 4K." : ".") + f.ending, size);
        if (f.second > 0) d.file(in + '/' + name + " - 1080p.mkv", f.second);
        d.file(in + '/' + name + ".en.srt", 0.00006);
        d.file(in + "/poster.jpg", 0.0006);
        d.file(in + "/movie.nfo", 0.000004);
    }

    const QByteArray tv = top + "/TV";
    d.folder(tv);
    struct Show {
        const char *name, *ending;
        QList<QPair<int, double>> seasons;   // episodes, GB
    };
    const Show shows[] = {{"Bonanza (1959)", "mkv", {{33, 113}, {33, 102}, {33, 96.5}}},   {"One Step Beyond (1959)", "mp4", {{24, 38}, {38, 58}, {35, 52}}},
                          {"The Lucy Show (1962)", "mkv", {{30, 61}, {30, 60}}},            {"Dragnet (1951)", "avi", {{14, 28}, {17, 34}, {17, 34}}},
                          {"The Cisco Kid (1950)", "mp4", {{30, 62}}},                     {"The Lone Ranger (1949)", "mp4", {{26, 44}}},
                          {"The Beverly Hillbillies (1962)", "mp4", {{24, 35}}},           {"Flash Gordon (1954)", "mkv", {{13, 32}}},
                          {"Sherlock Holmes (1954)", "mkv", {{15, 20}}}};
    for (const Show& s : shows) {
        const QByteArray in = tv + '/' + s.name;
        d.day = 4 + qint64(d.some() * 20);
        d.folder(in);
        for (int n = 1; n <= s.seasons.size(); ++n) {
            const QByteArray season = in + "/Season " + two(n);
            d.folder(season);
            d.files(s.seasons.at(n - 1).first, s.seasons.at(n - 1).second, [&](int i) { return season + '/' + s.name + " - S" + two(n) + 'E' + two(i + 1) + '.' + s.ending; });
        }
    }

    const QByteArray down = top + "/Downloads";
    d.day = 1;
    d.folder(down);
    d.folder(down + "/incomplete");
    d.folder(down + "/complete");
    d.file(down + "/silent-films-disc-1.iso", 46.2);
    d.file(down + "/silent-films-disc-2.iso", 41.8);
    d.file(down + "/film-posters.zip", 24.5);
    d.file(down + "/radio-plays.zip", 6.5);
    d.files(5, 28.2, [&](int i) { return down + "/incomplete/newsreel-" + two(i + 1) + ".mkv.part"; });
    d.file(down + "/complete/The General (1926) 2160p.mkv", 20.6);
    d.file(down + "/complete/Nosferatu (1922) 2160p.mkv", 16.4);
    d.file(down + "/complete/Faust (1926) 1080p.mp4", 12.4);

    const QByteArray music = top + "/Music";
    d.folder(music);
    const char* const artists[] = {"Bessie Smith", "Louis Armstrong", "Jelly Roll Morton", "King Oliver", "Scott Joplin", "Ma Rainey", "Bix Beiderbecke",
                                   "Sidney Bechet", "Mamie Smith", "Original Dixieland Jazz Band", "Enrico Caruso", "Eubie Blake", "James P. Johnson"};
    int flac = 853, mp3 = 110, albums = 65;
    for (const char* a : artists) {
        d.day = 30 + qint64(d.some() * 900);
        d.folder(music + '/' + a);
        for (int n = 1; n <= 5; ++n, --albums) {
            const QByteArray album = music + '/' + a + "/Volume " + QByteArray::number(n);
            d.folder(album);
            const int tracks = flac / albums, small = mp3 / albums;
            flac -= tracks;
            mp3 -= small;
            d.files(tracks, tracks * 97.5 / 853, [&](int i) { return album + '/' + two(i + 1) + " Side " + two(i + 1) + ".flac"; });
            d.files(small, small * 2.5 / 110, [&](int i) { return album + "/Bonus " + two(i + 1) + ".mp3"; });
        }
    }

    const QByteArray backups = top + "/Backups";
    d.day = 4;
    d.folder(backups);
    d.file(backups + "/server-2026-12.tar.zst", 38.0);
    d.day = 28;
    d.file(backups + "/server-2026-11.tar.zst", 34.0);

    const QByteArray trash = top + "/.Trash-1000", in = trash + "/files";
    d.day = 6;
    d.folder(trash);
    d.folder(in);
    d.folder(trash + "/info");
    for (const auto& [count, gb, ending] : {std::tuple(18, 46.0, "mkv"), std::tuple(10, 27.0, "mp4"), std::tuple(8, 14.0, "avi")})
        for (int i = 0; i < count; ++i) d.file(in + "/recording-" + two(i + 1) + '.' + ending, gb * std::pow(0.82, i) * 0.18 / (1 - std::pow(0.82, count)));
    d.file(in + "/holiday.wmv", 2.1);
    d.day = -1;                 // the newest
    d.file(down + "/incomplete/newsreel-06.mkv.part", 0.4);

    core::space::Reader r({QString::fromLatin1(top)});
    r.feed(d.out);
    core::space::Tree t = r.finish({});
    core::space::About a;
    a.server = QStringLiteral("Media Server");
    a.place = QString::fromLatin1(top);
    a.title = QStringLiteral("Media");
    a.when = QDateTime::currentMSecsSinceEpoch() - 3 * 60000;
    a.seconds = 4;
    a.total = qint64(3.627 * 1024 * kGB);
    a.free = qint64(412 * kGB);
    t.setAbout(a);
    return t;
}

}  // namespace spacesample
