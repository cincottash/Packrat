// Jellyfin's answers, read and put into words: what is in the library, who is watching, and what its admin panel shows.
// No network and no window here.
#pragma once

#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace core::jelly {

constexpr qint64 kTicks = 10000000;           // Jellyfin's ticks in a second

struct Picture {                              // one of an item's pictures
    QString item, kind, tag;                  // its id; "Primary", "Thumb", "Backdrop"; changes when the picture does
    bool isNull() const { return item.isEmpty(); }
    bool operator==(const Picture&) const = default;
};

struct Stream {
    QString type;                             // "Video", "Audio", "Subtitle"
    QString codec, language, title, range;    // "hevc", "eng", "SDR"
    int width = 0, height = 0, channels = 0, bits = 0;
    qint64 bitRate = 0;
    double frames = 0;                        // pictures a second
    bool text = false;                        // a subtitle that isn't pictures
    bool external = false, forced = false, first = false;
    int index = -1;                           // Jellyfin's number for it: the file's own streams first
    QString address;                          // where the server has these subtitles as a file: "/Videos/..."
};

struct Person {
    QString id, name, role;                   // role: "Johnnie Gray", or what they did: "Director"
    Picture picture;
};

struct Item {
    QString id, type, name;                   // "Movie", "Series", "Season", "Episode", "MusicAlbum", "Audio", "BoxSet"...
    QString series, seriesId, seasonId, album, albumId, artist;
    int year = 0, season = -1, episode = -1, episodeEnd = -1;
    qint64 ticks = 0, at = 0;                 // how long it is; where it was stopped
    bool folder = false, played = false, favorite = false;
    bool empty = false;                       // a collection that nothing is in: Jellyfin calls it watched, which means nothing
    int unplayed = 0, children = 0;
    double rating = 0;                        // of 10
    QString age;                              // "PG-13"
    QString overview, path, container, status;   // status: "Continuing", "Ended"
    QString collection;                       // a library's kind: "movies", "tvshows", "music"
    qint64 size = 0, bitRate = 0;
    QStringList genres, directors, cast, studios;
    QList<Person> people;
    QHash<QString, QString> ids;              // "Imdb" -> "tt0017925"
    QList<Stream> streams;
    Picture poster, wide;
    double posterShape = 0;                   // width / height; 0: not known
    QDateTime added, premiered, lastPlayed;
    bool plays() const;                       // a file of its own: a movie, an episode, a song
};
struct Items {
    QList<Item> items;
    int total = 0;
};

struct Session {
    QString id, user, userId, client, version, device, deviceId, address;
    QDateTime active;
    bool on = false;                          // it plays something: item
    Item item;
    qint64 at = 0;
    bool paused = false;
    QString method;                           // "DirectPlay", "DirectStream", "Transcode"
    QStringList reasons;                      // why it is converted
    bool videoAsIs = true, soundAsIs = true;
    QString toVideo, toSound, card;           // into which; the graphics card's way ("nvenc"), empty: the processor
    double converted = -1;                    // how much of it so far: 0 to 1
    qint64 bitRate = 0;
    bool control = false;                     // can be told to pause, stop, play
    bool message = false;                     // shows a message
    bool playsVideo = false;
};

struct User {
    QString id, name;
    bool admin = false, off = false, hidden = false, password = false;
    bool everyLibrary = true;
    QStringList libraries;                    // their ids
    QDateTime seen;
    QJsonObject all;                          // as it came, with its Policy and Configuration
};

struct Library {
    QString id, name, kind;                   // "movies", "tvshows"...; empty: mixed
    QStringList folders;
    double progress = -1;                     // of its scan: 0 to 1
    QJsonObject options;
};

struct Task {
    QString id, key, name, about, group;
    bool running = false, stopping = false;
    double progress = -1;
    QString ended;                            // "Completed", "Failed", "Cancelled", "Aborted"; empty: never ran
    QString error;
    QDateTime from, to;
    QJsonArray triggers;
};

struct Device {
    QString id, name, app, version, user, userId;
    QDateTime seen;
};
struct Event {                                // of the activity log
    qint64 id = 0;
    QString text, more, type, userId, item, level;   // level: "Information", "Warning", "Error"
    QDateTime at;
};
struct Plugin {
    QString id, name, version, about, status;   // "Active", "Restart", "Disabled", "Malfunctioned"...
    bool canRemove = false;
};
struct Package {                              // one of the catalog
    QString id, name, about, more, owner, group;
    struct Version {
        QString version, needs, changes, repository, url;   // needs: the oldest Jellyfin; url: its repository's
        QDateTime at;
    };
    QList<Version> versions;                  // the newest first
};
struct Repository {
    QString name, url;
    bool on = true;
};
struct Key {
    QString key, app;
    QDateTime made;
};
struct LogFile {
    QString name;
    qint64 size = 0;
    QDateTime changed;
};
struct Backup {
    QString path, version;
    QDateTime made;
    QStringList holds;                        // "Database", "Metadata"...
};
struct Drive {                                // one that Jellyfin keeps something on
    QStringList holds;                        // "Jellyfin's own files", "Movies"
    QStringList folders;
    qint64 used = 0, free = 0;
    double share() const { return used + free > 0 ? double(used) / double(used + free) : -1; }
};
struct Info {
    QString id, name, version, system, package, address;   // package: "jellyfin/jellyfin" or the like
    bool wizardDone = true, restartNeeded = false, updateAvailable = false, canRestart = false, stopping = false;
    bool isJellyfin() const { return !version.isEmpty(); }
};
struct Counts {
    int movies = 0, shows = 0, episodes = 0, albums = 0, songs = 0, books = 0, musicVideos = 0, collections = 0;
};
struct Match {                                // what a film may be, by a name search
    QString name, about, from;                // from: "TheMovieDb"
    int year = 0;
    QJsonObject all;                          // as it came: goes back to the server when it is the one
};

// ---- reading ----
Item parseItem(const QJsonObject& o);
Stream parseStream(const QJsonObject& s);     // one of its "MediaStreams"
Items parseItems(const QJsonDocument& d);     // {"Items": [...], "TotalRecordCount": n} or a plain list
Session parseSession(const QJsonObject& o);
QList<Session> parseSessions(const QJsonDocument& d);   // those that play something first, then by last use
User parseUser(const QJsonObject& o);
QList<User> parseUsers(const QJsonDocument& d);
QList<Library> parseLibraries(const QJsonDocument& d);
QList<Task> parseTasks(const QJsonDocument& d);
QList<Device> parseDevices(const QJsonDocument& d);
QList<Event> parseEvents(const QJsonDocument& d);
QList<Plugin> parsePlugins(const QJsonDocument& d);
QList<Package> parsePackages(const QJsonDocument& d);
QList<Repository> parseRepositories(const QJsonDocument& d);
QList<Key> parseKeys(const QJsonDocument& d);
QList<LogFile> parseLogs(const QJsonDocument& d);
QList<Backup> parseBackups(const QJsonDocument& d);
QList<Drive> parseStorage(const QJsonDocument& d);
Info parseInfo(const QJsonObject& o);
Counts parseCounts(const QJsonObject& o);
QList<Match> parseMatches(const QJsonDocument& d);
QDateTime parseDate(const QString& text);     // not valid: never ("0001-01-01...")

// ---- in words ----
QString length(qint64 ticks);                 // "1 h 18 min", "52 min", "40 s"
QString clock(qint64 ticks);                  // "1:18:00", "26:10"
QString left(const Item& i);                  // "52 min left"; empty: not begun, or its length isn't known
double share(const Item& i);                  // how far it was watched: 0 to 1; -1: not begun
QString heading(const Item& i);               // an episode's series, else its own name
QString under(const Item& i);                 // "1926", "Season 1, Episode 4", "1987 to 1994"
QString fullName(const Item& i);              // "Early Films, Season 1, Episode 4: A Trip to the Moon"
QString kindName(const Item& i);              // "Movie", "Show", "Season"...
QString facts(const Item& i);                 // "1 h 18 min · PG · ★ 8.1 · Comedy"
QString kindOfFile(const Item& i);            // "MP4": by its own ending; empty: not known
QString language(const QString& code);        // "eng": "English"; an unknown one as it is
QString videoText(const Item& i);             // "4K HEVC, HDR, 24 Mbit/s"
QString soundText(const Item& i);             // "English, AAC 5.1"
QString subtitleText(const Item& i);          // "English, Spanish"; "None"
QString codecName(const QString& codec);      // "hevc": "HEVC", "eac3": "Dolby Digital Plus"
QString pictureSize(int width, int height);   // "4K", "1080p": by the width, a wide film has fewer lines than its name says
QString rate(qint64 bitsPerSecond);           // "24 Mbit/s"
// What some devices can't play as it is: "HEVC video", "DTS sound". Empty: nearly everything plays it.
QStringList heavy(const Item& i);
struct Check {
    bool ok = false;
    QString text, tip;
    bool bad = false;                         // it can't work like this
};
QList<Check> checks(const Item& i);           // matched, poster and facts, plays without converting
QString countsText(const Counts& c, bool all = false);   // "1,204 movies, 86 shows"; all: with episodes and songs
QString libraryCount(const Library& l, const Counts& c, int sameKind);   // "1,204 movies"; empty when two libraries share it
QString libraryKind(const QString& kind);     // "tvshows": "Shows"
QString libraryIcon(const QString& kind);     // the app's icon for it
QList<QPair<QString, QString>> libraryKinds();   // name, Jellyfin's word: those a new library can have
QString how(const Session& s);                // "Plays directly", "Converting"
QString why(const Session& s);                // "Phone can't play its DTS sound", or what plays: "4K HEVC, 24 Mbit/s"
QString triggerText(const QJsonObject& trigger);   // "Every day at 2:00 AM"
// The task that runs next by the clock, and when: the server's own time of day.
QString nextTask(const QList<Task>& tasks, QString* at);
QString taskState(const Task& t, const QDateTime& now);   // "Ran 2 h ago for 4 min", "Failed 2 h ago"
QString ago(const QDateTime& t, const QDateTime& now);    // "now", "8 min ago", "yesterday", "3 weeks ago"
QString agoIn(const QDateTime& t, const QDateTime& now);  // the same in a sentence: "just now", "yesterday"
QString roleText(const User& u);              // "Administrator", "User"
// What was typed: why it can't be a name, empty when it can; "Movies 2" while there are Movies; "4:30 PM" as a time.
QString userNameProblem(const QString& name, const QStringList& others);
QString libraryNameProblem(const QString& name, const QStringList& others);
QString freeName(const QString& name, const QStringList& others);
QTime readTime(const QString& typed);
bool isAddress(const QString& text, bool range);   // "192.168.1.20"; range: "192.168.1.0/24" too
bool fits(const QString& needs, const QString& server);   // a plugin made for that version, on this one
// ---- what may be deleted ----
// Jellyfin's call for it deletes the FILES of a film, a show or a folder as well. So Packrat sends it for one thing only, a
// collection (JellyfinClient::deleteCollection), and only after looking at how Jellyfin describes it at that moment.
bool deletesTitles(const QByteArray& verb, const QString& path);     // would this call do it?
// Why this can't be deleted; empty: it can. item: Jellyfin's answer about it. members: the list of what is in it.
QString whyNotDelete(const QString& id, const QJsonObject& item, const QJsonObject& members);

QString librariesText(const User& u, const QList<Library>& all);   // "All", "Movies, Shows", "None"
QString pluginState(const QString& status);   // "Restart": "After a Restart"
QString tone(const QString& state);           // of a plugin's, an event's level: ok, warn, err, idle
QString plainId(const QString& id);           // two spellings of one id made alike

// ---- the address ----
// What may be meant by what was typed, the likeliest first: "192.168.1.20" is http://192.168.1.20:8096 at home, a name
// on the internet is https first (the password is sent there).
QStringList addresses(const QString& typed);
bool isHome(const QString& address);          // on this computer, the home network or Tailscale: needs no https
bool atLeast(const QString& version, int major, int minor);

// ---- its files on the server ----
// Jellyfin in Docker knows its folders by the container's names. This command asks Docker which folders of the server they
// are (it only reads): a line for each, "inside|outside".
QString mountsCommand();
QString onServer(const QString& path, const QString& mounts);   // empty: none of them holds it

}  // namespace core::jelly
