// Sync Folders: what has to happen so that a folder on the PC and one on the server hold the same files. Two lists of
// files, what was the same after the last sync and the pair's rules go in; what to do with each file comes out. Nothing
// is read, copied or moved here, so every case can be tried.
// The rule above all others: no contents are ever lost. What a file replaces goes to the Trash first, and a file is only
// moved there because it's missing on the other side when the pair's rules say so.
#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <optional>

namespace core::sync {

enum class Side { Pc, Server };
inline Side other(Side s) { return s == Side::Pc ? Side::Server : Side::Pc; }

enum class Direction { Both, ToServer, ToPc };
enum class Deletions { Never, Trash };          // Trash: what was deleted on one side goes to the Trash of the other
enum class Conflict { Newer, Ask, Both };       // a file that changed on both sides since the last sync

struct File {
    qint64 size = 0;
    qint64 time = 0;                            // last changed, in seconds since 1970 (UTC), by its own side's clock
    bool operator==(const File&) const = default;
};
using Files = QMap<QString, File>;              // by the path inside the folder: "Artist/Song.flac"

// Why a file or folder is left alone. All of them are found before anything runs, and named.
enum class Odd {
    Link,           // a symbolic link (or a junction): what's behind it belongs to another place
    Special,        // a pipe, a socket, a device
    Closed,         // a folder that can't be looked into: what it holds isn't known
    NoDrive,        // a folder that was a drive of its own, and isn't now: what it holds isn't known either
    SameName,       // names that differ only in upper and lower case, or in how an accent is stored
    WindowsName,    // a name Windows can't have
    LongPath,       // more than Windows takes
    LongName,       // more than the server takes
    BadLetters,     // a name on the server that isn't text
    FileAndFolder,  // a file on one side, a folder on the other
    Unfinished,     // a program is still downloading it
    Aside           // an older version that was kept beside, because its side has no Trash
};

struct Listing {
    Files files;
    QSet<QString> folders;                      // every folder below it, the empty ones too
    QMap<QString, Odd> odd;                     // Link, Special, Closed, BadLetters, Unfinished
    Files halves;                               // copies of the app's own that were cut off: never compared
};

// What a file was on both sides after the last sync. The contents were the same; the times may differ.
struct Known {
    File pc, server;
    bool operator==(const Known&) const = default;
};
struct State {
    QMap<QString, Known> files;
    QDateTime when;                             // of the last sync; not valid: there was none
    QString serverMount, pcMount;               // the drives the folders were on
    QStringList serverDrives;                   // folders in the server's folder that were drives of their own
    QMap<QString, Known> alike;                 // looked into and found the same, though their times differ
    QStringList aside;                          // older versions kept beside (Odd::Aside)
};

struct Rules {
    Direction direction = Direction::Both;
    Deletions deletions = Deletions::Never;
    Conflict conflict = Conflict::Newer;
    // Only what the other side doesn't have is copied. Nothing that's there on either side is ever changed, replaced or
    // moved to the Trash, whatever else the rules say: a file that differs is listed and left alone.
    bool newOnly = false;
    qint64 clock = 0;                           // how many seconds the server's clock is ahead of the PC's
    int pcRoot = 0;                             // the length of the PC folder's own path
    bool windows = true;                        // the PC folder is on Windows
};

enum class Group { NewOnPc, NewOnServer, OneSide, BothSides, Deleted };
enum class Do {
    Skip,
    Ask,            // the user has to choose; until then it's a Skip
    ToServer,       // the server gets the PC's
    ToPc,           // the PC gets the server's
    KeepBoth,       // the older one gets its date in its name
    TrashServer,    // it was deleted on the PC: the server's goes to the Trash
    TrashPc
};
inline bool deletes(Do d) { return d == Do::TrashServer || d == Do::TrashPc; }

struct Row {
    QString path;
    std::optional<File> pc, server;             // as they are now
    std::optional<Known> known;                 // as they were
    Group group = Group::NewOnPc;
    Do action = Do::Skip;                       // what the rules say
    QString dated;                              // the name the older one gets with KeepBoth (its whole path)
    const std::optional<File>& on(Side s) const { return s == Side::Pc ? pc : server; }
};

struct Left {
    Odd why;
    QStringList paths;                          // the file or folder; for SameName every spelling
    int files = 0;                              // how many files it comes to
};

struct Plan {
    QList<Row> rows;                            // what differs, by group and then by name
    QMap<QString, Known> same;                  // what is the same now
    QMap<QString, Known> known;                 // of the others: what they were, remembered until something is done
    QList<Left> left;
    int files = 0;                              // how many different files there are, those left alone not counted
};

// Files that have the same size on both sides but may differ inside: only a look at the contents tells.
struct ServerListing;
// The drives in the server's folder that files were on after the last sync and that aren't mounted now: what was on them
// isn't deleted, it only can't be seen. They are left alone (NoDrive) and stay known.
void missDrives(ServerListing* now, State* last);
QString drivesCommand();                        // in the folder: a "D<folder>" for each drive in it, as listCommand has them
QStringList toCheck(const Listing& pc, const Listing& server, const State& last, const Rules& r);
// sameInside: the paths from toCheck() whose contents are the same. One that couldn't be read isn't in it.
Plan plan(const Listing& pc, const Listing& server, const State& last, const Rules& r, const QSet<QString>& sameInside = {});

// What the rules say about one row, and everything that may be chosen for it instead (in the order a click goes).
Do decide(const Row& row, const Rules& r);
QList<Do> choices(const Row& row, const Rules& r);

// One thing after the other. Each leaves a way back: nothing here removes or writes over a file.
struct Step {
    enum Kind {
        Copy,       // from the other side to `side`: beside the target, then given its name ...
        Trash,      // to the Trash of `side`
        Rename      // to `to`, on `side`
    } kind = Copy;
    Side side = Side::Pc;                       // the side that changes
    QString path;
    QString to;                                 // Rename: the new path
    bool trashFirst = false;                    // Copy: ... and what's there goes to the Trash before that
    bool operator==(const Step&) const = default;
};
QList<Step> steps(const Row& row, Do action, const Rules& r);

// What is remembered after a sync. done: every file something was done with; without a value it's gone on both sides.
State after(const Plan& p, const QMap<QString, std::optional<Known>>& done, const QDateTime& when);

// What a list of rows comes to.
struct Totals {
    int toServer = 0, toPc = 0;                 // files copied
    qint64 bytesToServer = 0, bytesToPc = 0;
    int deleted = 0;                            // moved to the Trash because they are missing on the other side
    int replaced = 0;                           // moved to the Trash because a newer one takes their place
    int ask = 0;
    int trashed() const { return deleted + replaced; }
    int all = 0;                                // rows with something to do
    void add(const Row& row, Do action, const Rules& r);
};
Totals totals(const Plan& p, const Rules& r);

// ---- Reasons to stop before anything runs ----
// A side without a single file that had some after the last sync: a drive that isn't there looks like that.
// (Where only new files are sent, an empty side they come from is no reason: somebody cleared it, and that changes nothing.)
std::optional<Side> suddenlyEmpty(const Listing& pc, const Listing& server, const State& last, const Rules& r = {});
// Too much for a run nobody watches: more than 20 files to the Trash, or more than a tenth of the folder. (One file
// may go in a folder of fewer than ten.)
inline constexpr int MostUnwatched = 20;
bool tooManyForUnwatched(const Totals& t, int filesInFolder);

// Pairs whose folders are inside each other, or the same: what one of them does, the other would undo.
struct Folders {
    QString id, name, pc, server, serverFolder;
};
struct Overlap {
    QString other;                              // the other pair's name
    Side side = Side::Pc;
    QString folder;                             // the other pair's folder there
};
std::optional<Overlap> overlap(const Folders& one, const QList<Folders>& all, bool windows);

// ---- Names ----
// Files that are never synced and never named: what Windows, macOS and programs leave behind, and half downloads.
bool isSkipped(const QString& name, bool folder);
bool isOurHalf(const QString& name);            // ".packrat-1a2b3c4d...": a copy that isn't finished
QString halfName(const QString& path);          // the name its copy has until it's whole
bool windowsCanName(const QString& name);       // one name, not a path
QString datedPath(const QString& path, const QDateTime& when, int number = 1);   // "a/List.m3u" -> "a/List (2026-12-29).m3u"

// ---- The state, kept as a file ----
QByteArray toJson(const State& s, const Folders& of);
// Only the state of these very folders: after a change of either one, nothing is known. Not readable: nothing is known.
State fromJson(const QByteArray& data, const Folders& of);

// The list of files a server prints for listCommand(): files, folders, links. *ok is false when it isn't complete.
QString listCommand(const QString& folder);
struct ServerListing {
    bool ok = false;
    bool missing = false;                       // the folder isn't there
    Listing list;
    qint64 clock = 0;                           // the server's time when the listing began
    QString mount;                              // the drive the folder is on
    QStringList drives;                         // folders in it that are drives of their own
    QString why;                                // the server's words when it isn't complete
};
ServerListing parseList(const QByteArray& out);

}  // namespace core::sync
