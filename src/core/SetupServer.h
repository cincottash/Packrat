// Server Config Backup's side on the server: which files make it what it is, reading them, and putting some of them back.
//
// Looking and reading change nothing there. Only putBack() writes, and only the files it is given: each one is sent whole
// into a file of its own, checked, written beside the old one, given the old one's owner and rights, and only then it takes
// its name. A file that was changed since it was looked at is refused. Nothing is ever deleted but such a half file.
#pragma once

#include "Docker.h"
#include "SetupBackup.h"
#include "Ssh.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

namespace core::backup {

// The way to a server, as far as this needs it. (Tests put a server of their own here, whose line breaks where they like.)
struct Reach {
    std::function<bool(const QString& command, QByteArray* out, int* code, QString* why)> look, change;
    std::function<bool(const QString& path, qint64 most, QByteArray* data, QString* why)> read;
    std::function<bool(const QString& path, const std::function<bool(const char*, qint64)>& take, QString* why)> stream;
    std::function<bool(const QString& path, const QByteArray& data, QString* why)> writeNew;
    std::function<bool()> lost, cancel;
    QString home, user;
};
Reach through(SshSession& s, const QString& home, const QString& user, const std::function<bool()>& cancel = {});

struct Wanted {
    QStringList parts, extra;                                // extra: files the user added, by their paths
    QList<File> known;                                       // those of an earlier backup: looked for as well, wherever they came from
    QStringList stacks;                                      // Docker's, known from before (docker::knownLine)
};

// What is there, before anything of it is read.
struct Spot : File {
    enum Way { Itself, AsRoot, Crontab, Not } way = Itself;  // Not: it's there, but can't be read
    qint64 there = 0;                                        // its size on the server
};
struct Survey {
    bool ok = false;
    QString why;                                             // the server didn't answer
    docker::Host docker;
    QList<Spot> spots;
    QStringList gone;                                        // of the known and added ones: not there
    bool hasNpm = false, hasJellyfin = false;
    QStringList jellyfins;                                   // its containers; empty: it runs without one

    QList<const Spot*> of(const QString& part) const;
};
Survey survey(const Reach& r, const Wanted& w);

struct Copy {
    File file;
    QByteArray bytes;                                        // as they go into the backup
    QByteArray whole;                                        // as they are there: only if a password was left out
    QByteArray sumThere;                                     // the SHA-256 of the file itself, in hex
};
struct Snapshot {
    Manifest manifest;                                       // of what was read; without a place in a backup yet
    QList<Copy> files;
    QList<Copy> keys;                                        // for "Passwords and Keys" only: Nginx Proxy Manager's
    docker::Host docker;
    const Copy* at(const QString& path) const;
};
// False (*why): the connection broke, or it was stopped. A file that can't be read is in manifest.missed, with the reason.
using Progress = std::function<void(const QString& what, double share)>;   // "12 of 41 files"; share below 0: not known
bool readFiles(const Reach& r, const Survey& s, const Wanted& w, Snapshot* out, QString* why, const Progress& progress = {});
constexpr qint64 kMostOfOne = 10 * 1024 * 1024;              // one file
constexpr qint64 kMostOfAll = 100 * 1024 * 1024;             // all of them
QString whyNot(const QString& name, qint64 size);            // a file that can't be added: a film, or too big

// Text of a config file and back: UTF-8, or byte by byte what isn't. Nothing: it isn't text.
struct Text {
    QString text;
    bool bom = false, latin = false;
    QByteArray bytes(const QString& other) const;
};
std::optional<Text> textOf(const QByteArray& bytes);

// The passwords' own part of a backup, before it is locked, and read again.
QByteArray packKeys(const Snapshot& s);
QHash<QString, QByteArray> unpackKeys(const QByteArray& packed);   // path -> the whole file
// ... written into a new folder on this PC, to read them there or to carry them to a new server. Gives the folder; empty: why.
QString saveKeys(const QByteArray& packed, const QString& folder, const QString& name, QString* why);

// Jellyfin's own backup, which it made in its own folder: read from there. path: as Jellyfin says it.
bool copyFromJellyfin(const Reach& r, const Survey& s, const QString& path, const std::function<bool(const char*, qint64)>& take, QString* why);

// ---- A whole backup, from the look at the server to the finished folder ----

struct Job {
    QString folder;                                          // the chosen one on this PC
    Manifest about;                                          // server, made, how
    Wanted wanted;
    Survey survey;                                           // not ok: it is looked at first
    QList<QPair<File, QByteArray>> more;                     // what doesn't come from the server's files: Packrat's own, Nginx Proxy Manager's answers
    QList<Missed> missed;                                    // of those
    QString jellyfin;                                        // the path of the backup Jellyfin made, as it says it
    QString password;                                        // for "Passwords and Keys"
};
struct Made {
    bool ok = false, stopped = false;
    QString why, folder;
    Manifest manifest;
};
Made make(const Reach& r, const Job& j, const Progress& progress = {});

// ---- Putting back ----

// What would become of one file, for the window that asks.
struct Row {
    Pair pair;
    bool possible = false;
    QString whyNot;
    QList<int> toType;                                       // of pair.then.left: those the server's file doesn't have any more
    // The file on the server, as it is now:
    QByteArray seen;                                         // its sum; empty: it isn't there
    bool hasPasswords = false;                               // a backup of it leaves something out
    secrettext::Values values;
};
// Changed, gone and new ones, the first two with what can be done. now: read with Wanted::known set to the backup's files.
QList<Row> rows(const Manifest& then, const Snapshot& now);
// The file as it will be written. typed: by the index in File::left. whole: from the passwords' part of the backup, if it was opened.
std::optional<QByteArray> contents(const Row& r, const QByteArray& inBackup, const QHash<int, QString>& typed, const QByteArray& whole, QString* why);

struct Put {
    File file;
    QByteArray bytes, seen;
    bool keepOld = false;                                    // the one it replaces stays beside it under another name
};
// A file that is replaced keeps its owner and rights, one that is put back gets those it had. The replaced one stays beside
// it if it has passwords: the backup that is made before a restore doesn't have those.
Put putOf(const Row& r, const QByteArray& bytes);
struct Outcome {
    enum Kind { Written, Changed, Failed, Lost } kind = Failed;
    QString why;
    QString old;                                             // where the one it replaced is now, if it was kept
};
Outcome putBack(const Reach& r, const Put& p, const QString& id, const QDateTime& now);
QString putCommand(const Put& p, const QString& stage, const QString& id, const QString& old);   // for the tests

// The Compose projects these files belong to, as far as they can be started: by what is there now, else by the backup.
QList<docker::Stack> stacksOf(const QStringList& paths, const Manifest& then, const docker::Host& now);
QString composeCheck(const docker::Cli& c, const docker::Stack& s);   // `config -q` on the files as they are there

// The whole of it: first a backup of how it is now. Without that one, or if one of the files isn't in it, nothing is written.
struct Restore {
    Job before;
    QList<Put> files;
    QList<docker::Stack> stacks;                             // of these files: checked, and started again if that is wanted
    bool start = false;
    QDateTime now;
    QString id;                                              // of its half files
};
struct Restored {
    Made before;
    QStringList written, kept, started;                      // paths; kept: where replaced ones with passwords are now; stacks
    QStringList problems;                                    // sentences
    QString details;                                         // what Docker said to it
    bool lost = false;
};
Restored restore(const Reach& r, const Restore& w, const Progress& progress = {});

}  // namespace core::backup
