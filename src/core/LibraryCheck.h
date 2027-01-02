// Media Inspection: what needs attention in the media folders of a server. The list of its files and what Jellyfin has of them
// go in, findings come out: names Jellyfin can't match, films it knows nothing about, gaps in a season, duplicates,
// left-over files, missing subtitles, files that have to be converted. Nothing here changes anything, and there is no
// network and no window: the commands are only put together and their answers read. (What is there twice: Duplicates.h)
#pragma once

#include "Jellyfin.h"
#include "ReleaseName.h"
#include "RemoteOps.h"
#include "Staging.h"

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>

namespace core::check {

enum class Kind { Names, Facts, Episodes, Twice, LeftOver, Subtitles, Heavy };
const QList<Kind>& kinds();                   // in the order they are shown
QString key(Kind k);                          // "names": in the settings, and the card's name
QString title(Kind k);                        // "Names Jellyfin Can't Match"

// A file or a half download that was changed so lately is still being written, as far as anyone can tell.
inline constexpr qint64 kFresh = 10 * 60;     // seconds

// ---- the files of the server ----
struct File {
    QString path;
    qint64 size = 0, modified = 0;            // seconds since 1970
    char type = 'f';                          // f: file, d: folder, l: link, x: a folder that can't be read, o: something else
    QByteArray same;                          // of a file that has more than one name: alike for all of them
    QByteArray node = {};                     // which file it is on its drive: also alike when two paths lead to one folder
    const QByteArray& which() const { return node.isEmpty() ? same : node; }
};
struct Listing {
    QList<File> files;
    qint64 now = 0;                           // the server's clock
    QStringList missing;                      // folders that aren't there
    bool whole = false;                       // it came to its end
    bool gaps = false;                        // some of it couldn't be read
};
QString listCommand(const QStringList& folders);   // only reads; everything ends with a zero byte, so that any name comes through
Listing parseListing(const QByteArray& output);
bool isPlain(const QString& path);            // no line break and no broken letters in it: a command can be sure of it

bool isVideoName(const QString& file);        // by its ending
bool isBesideName(const QString& file);       // what only goes with a film or a show: its picture, its text, its subtitles
bool isSubtitleName(const QString& file);
QString bareName(const QString& file);        // without its ending

// ---- what Jellyfin has ----
struct Episode {                              // a file of a show: "S03E04", "S03E04-E05"
    int season = 0, first = 0, last = 0;      // season 0: the specials
    QString path;
    qint64 size = 0;
    bool linked = false;                      // the same file is in another copy of the show, under a second name
    bool texts = false;                       // its subtitles lie beside it, as files of their own
};
struct Version {                              // one file of a film (or its parts, one after the other); or one folder of a show
    QStringList paths;                        // on the server; as Jellyfin has them where that isn't known
    QString folder;                           // of a show: its own one, and every episode in it; else empty
    QList<Episode> episodes;
    QString item;                             // Jellyfin's id of this version
    QString container;
    qint64 size = 0, bitRate = 0, ticks = 0;
    QDateTime added;
    QList<jelly::Stream> streams;
    QString path() const { return paths.value(0); }
    bool isShow() const { return !folder.isEmpty(); }
    const jelly::Stream* video() const;       // (of a show: of one of its episodes)
    const jelly::Stream* sound() const;       // the first one
};
struct Media {
    jelly::Item item;                         // a movie, a show or an episode
    QList<Version> versions;
    bool missing = false;                     // Jellyfin knows of this episode, but there is no file
};
Media parseMedia(const QJsonObject& o);

// ---- the findings ----
struct Folder {                               // one that is looked through
    QString path;                             // on the server
    QString kind;                             // Jellyfin's word: "movies", "tvshows"; empty: both; "?": not known
    QString name;                             // "Movies"
};
QString guessKind(const QString& folder);     // by its name: "/media/TV Shows" is "tvshows"

enum class Guess { Sure, Likely, NeedsMatch };
struct Finding {
    Kind kind = Kind::LeftOver;
    QString id;                               // what Ignore remembers it by
    QString name;                             // "the_general_1926_final.mkv", "Dragnet", "Metropolis"
    int year = 0;
    QString what;                             // "Sample", "No Poster", "Season 3", "Video, HEVC 10-bit"
    QString folder;                           // as it is shown: "Movies/Detour (1945)"
    QString path;                             // on the server; empty: only Jellyfin knows it
    QString root;                             // the folder looked through that it is in
    QString why;                              // in a sentence, for its tip
    bool isDir = false;
    qint64 size = -1, modified = 0;           // -1: none to show
    int count = 1;                            // missing episodes; the files in a folder
    QString item, itemType;                   // Jellyfin's, to look it up or open it
    jelly::Picture poster;
    // left-over files
    bool busy = false;                        // it changed a moment ago
    QString cannot;                           // why it can't go to the Trash; empty: it can
    QStringList inside;                       // what is in the folder, a few names
    // names
    Guess guess = Guess::NeedsMatch;
    Release release;                          // what the name says
    MediaMatch match;
    // missing episodes, duplicates
    QString missing;                          // "2 and 7"
    int last = 0;                             // the last episode of that season that is there; 0: not known
    QList<Version> versions;

    QJsonObject toJson() const;
    static Finding fromJson(const QJsonObject& o);
};

// A film of Jellyfin's with all its files as the check saw them on the server, for Storage Cleanup. Only films whose files
// were all found there: nothing is said about the others.
struct FilmFiles {
    QString item, name;                       // Jellyfin's id, "Metropolis"
    int year = 0;
    QStringList items;                        // the ids of its versions too, each written alike (jelly::plainId)
    QDateTime added;
    QList<File> files;                        // of all versions
    QString title() const;                    // "Metropolis (1927)"
    QJsonObject toJson() const;
    static FilmFiles fromJson(const QJsonObject& o);
};

struct Input {
    bool hasFiles = false, hasMedia = false;  // which of the two there is
    Listing listing;
    QList<Folder> folders;
    QList<Media> media;                       // with paths as the server has them
    QStringList languages;                    // of the subtitles wanted: "English"; none: not looked at
    bool onlyForeign = false;                 // subtitles only where the sound is in another language
    std::function<MediaMatch(const Release&)> known;   // a title looked up in IMDb's list; empty: there is none
    const std::atomic_bool* stop = nullptr;
};
QList<Finding> look(const Input& in);
QList<FilmFiles> filmFiles(const Input& in);
// The files of titles that are there more than once, as the check saw them: known without Jellyfin too. With the subtitles,
// texts and pictures of a show's episodes.
QList<File> copyFiles(const QList<Finding>& findings, const Listing& seen);
QString guessText(Guess g);                   // "Sure", "Likely", "Needs a Match"

// "Metropolis (1927) - 4K.mkv": "4K"; the film's cut or 3D too: "1080p 3D", "4K Extended".
QString versionText(const Version& v);
QStringList versionNames(const QList<Version>& all);   // one for each, no two alike: "1080p (8.4 GB)" where both are 1080p, else "File 2"
QString numbersText(QList<int> numbers);      // "2 and 7", "1 to 4 and 9"
QList<int> numbersIn(const QString& text);    // and back

// ---- a gap in a season ----
QString gapText(const Finding& f);            // "Dragnet, Season 3, Episode 2"
QString aroundText(const Finding& f);         // "Episodes 1 and 3 are there, this one isn't"
// What to look for on the sites with torrents: "dragnet s03e02"; episode 0: the whole season, "dragnet s03".
QString searchWords(const Finding& f, int episode);
// Why most devices can't play it as it is: "Video, HEVC 10-bit". Empty: they can.
QString heavyText(const Version& v);
bool playsVideo(const jelly::Stream& s);      // most devices can
bool playsSound(const QString& codec);

// ---- subtitles that are missing ----
QStringList languagesOf(const Finding& f);    // "No English or German": both
Finding without(const Finding& f, const QString& language);   // there are some in it now; its text is empty when none is missing any more

// ---- which devices play a file as it is ----
// Three kinds of devices stand for all of them. What this check calls "most devices can play it" is the least of them, a
// browser; a television and a phone take more. So one that all three play is never among the findings above.
enum class Device { Tv, Phone, Browser };
struct Fit {
    enum How { None, Yes, Note, No } how = None;   // None: the file has no such part; Note: it plays, but for something
    QString text;                             // "Yes", "AC-3 track", "No HEVC", "4K is too large", "German has to be converted"
    QString what;                             // of a No: "HEVC", "TrueHD"
};
struct Plays {
    Device device = Device::Tv;
    Fit picture, sound, subtitles;
    bool whole() const { return picture.how != Fit::No && sound.how != Fit::No && subtitles.how != Fit::No; }
    QString why() const;                      // "4K is too large", "no HEVC or TrueHD"; empty: it plays as it is
};
QString deviceName(Device d);                 // "TV"
QString deviceTip(Device d);                  // which ones that stands for, in a sentence
QList<Plays> playsOn(const Version& v);       // one for each of them; empty: nothing is known of what is in it
int playing(const QList<Plays>& all);         // how many of them play it as it is
QString soundCodec(const QString& codec);     // "AC-3", "TrueHD", "LPCM": as short as they are known by
QString pictureCodec(const jelly::Stream& s, const QString& container);   // "HEVC", "Xvid"

enum class Keep { Better, Smaller, Newer, Plays };
// One of them runs less than three quarters of the longest: a download that broke off, a sample or a trailer.
bool muchShorter(const Version& v, const QList<Version>& all);
int keepFirst(const QList<Version>& v, Keep rule);   // which one is kept unless another is chosen
qint64 couldGo(const QList<Version>& v, Keep rule);  // the size of the others

// ---- new names ----
struct Move {
    QString from, to;
    bool isDir = false;
};
struct Plan {
    QList<Move> moves;                        // one after the other, as they have to be done
    QStringList folders;                      // to make before that, the outer ones first
    QList<Move> shown;                        // each file from its place now to where it is afterwards
    QHash<QString, QString> problems;         // path: why it isn't renamed
    int foldersRenamed = 0;
};
// The files of these findings (each with a valid match) get the names Jellyfin wants. all: everything there is in those
// folders: nothing is ever written over, a film's subtitles and pictures come along, a show isn't torn apart.
Plan renamePlan(const QList<Finding>& wanted, const QList<File>& all);
QString newName(const Finding& f);            // below its root: "Movies/..." without the first part; empty: it can't be told

// ---- before something goes to the Trash ----
// Is it still what the check saw? Prints what each one is now, the clock first.
QString stillCommand(const QStringList& paths);
struct Seen {
    char type = '?';                          // f: file, d: folder, l: link, -: not there, ?: not known
    qint64 size = 0, modified = 0;            // of a folder: of everything in it, the newest
    int count = 0;                            // the files in a folder
    bool closed = false;                      // something in it can't be read
    QString file;                             // which file it is on its drive: the same for two names of one file
};
QList<Seen> seenNow(int paths, const QByteArray& output, qint64* now);
QHash<QString, QString> changedSince(const QList<Finding>& wanted, const QByteArray& output);   // path: why it stays; missing: it can go

// ---- what is kept ----
struct Ignored {
    Kind kind = Kind::LeftOver;
    QString id, name, folder, what;
    QDateTime since;
    QJsonObject toJson() const;
    static Ignored fromJson(const QJsonObject& o);
};
struct Report {                               // the last check of one server
    QString server;
    QDateTime at;
    bool files = false, media = false;        // what was looked at
    QString noFiles, noMedia;                 // why not
    QString where;                            // only one library was looked at: its name
    QStringList notes;                        // "2 folders couldn't be read."
    int films = 0, shows = 0, fileCount = 0;
    QList<Folder> folders;
    QList<Finding> findings;
    bool hasFilms = false;                    // whole is known (a check of an earlier version didn't keep it)
    QList<FilmFiles> whole;                   // every film with its files
    QList<File> copies;                       // copyFiles()
    QJsonObject toJson() const;
    static Report fromJson(const QJsonObject& o);
};
bool couldLook(Kind k, const Report& r);      // whether that check had what it needs
QString notLooked(Kind k, const Report& r);   // why it couldn't: "Only Jellyfin knows this."

}  // namespace core::check
