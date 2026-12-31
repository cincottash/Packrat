// Converting a film on the server so that most devices play it as it is: what in it has to change (the rest is copied), and
// the commands that do it there with ffmpeg. No GUI and no network here: commands are put together, their answers read.
//
// A conversion runs by itself on the server and reaches its end when Packrat is closed or the connection breaks. Each has a
// folder of its own in ~/.cache/packrat/convert, with what it is about, how far it is and how it ended; one is converted at
// a time, the others wait there. The new file is written beside the old one under a hidden half name. Only when its length,
// its tracks and all of it have been checked does the old file go to the server's Trash, and the new one gets the name; and
// not while somebody watches the film. Whatever goes wrong before that takes away the half file and nothing else.
#pragma once

#include "LibraryCheck.h"
#include "RemoteOps.h"

#include <QByteArray>
#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace core::convert {

// ---- ffmpeg on the server ----
struct Tool {
    enum Kind { None, Own, Image };           // a program of the server; the one in the image of Jellyfin's container
    Kind kind = None;
    QString folder;                           // of ffmpeg and ffprobe: "/usr/lib/jellyfin-ffmpeg"
    QString docker;                           // Image: "docker" or "sudo -n docker"
    QString image, container;                 // its id; Jellyfin's container, if it runs
    bool h264 = false;                        // it can make H.264
    bool often = false;                       // it can be told how often it says how far it is
    QString tone;                             // how it turns HDR into normal colors: "tonemapx", "zscale"; empty: it can't
};
struct Host {
    bool ok = false;                          // it was asked
    int user = -1, group = -1, cores = 1;
    QList<int> cpus;                          // the processors this user's programs may use, by their numbers
    bool pins = false;                        // it can keep a program on some of them (taskset)
    bool rootless = false;                    // Docker belongs to the user: its root is the user
    QString packages;                         // "apt", "dnf": how something is installed there
    Tool tool;
    QString problem, advice;                  // why nothing can be converted there, and the command that would help
};
QString hostCommand();
Host parseHost(const QByteArray& output, const QString& server);

// ---- the file ----
struct Stream {
    int index = -1;
    QString type, codec, pixels, language, title, field, transfer;   // type: "video", "audio", "subtitle", "attachment"
    int width = 0, height = 0, channels = 0, bits = 0;
    double fps = 0;
    qint64 rate = 0;
    bool cover = false;                       // a picture that is no film
    int dolby = -1, dolbyBase = -1;           // Dolby Vision's profile, and what is under it (0: nothing that others can show)
};
struct Probe {
    bool there = false;                       // the file is there, and no link
    bool writable = false;                    // this user may make files beside it
    QString was;                              // its size, date and place on the drive: is it still the same one
    qint64 size = 0, free = -1;               // the room beside it; -1: not known
    QStringList taken;                        // names beside it that are in use: "mp4", "mkv" with this file's name
    QString container;                        // ffmpeg's word: "avi", "matroska,webm"
    double seconds = 0;
    qint64 rate = 0;
    QList<Stream> streams;
    QString error;                            // ffmpeg's, why it can't be read
};
QString probeCommand(const Host& h, const QString& path);
Probe parseProbe(const QByteArray& output);

// ---- what will be done ----
enum class Load { Quarter, Half, Whole };
QString loadText(Load l);                     // "Half the Processor"
int threads(Load l, int cores);

struct Fact {                                 // a row of the window: "Video", "Xvid", "H.264"
    QString name, now, after;
    bool good = false;                        // what comes out of it plays
    QString note;                             // what is lost with it, in a sentence
};
struct Plan {
    QString problem;                          // why it isn't converted, in a sentence; empty: it can be
    QList<Fact> facts;
    QString path, half, next;                 // the file, the new one while it is made, and its name afterwards
    QString was;                              // the file's size, date and place, as they have to be until the end
    QString kind;                             // "mp4", "matroska"
    QStringList before, streams;              // for ffmpeg: in front of the file, and which streams become what
    QString want;                             // how many pictures, sounds and subtitles come out: "1 2 0"
    qint64 about = 0, most = 0;               // how large it will be, and how large it can get
    double seconds = 0;
    bool video = false;                       // the picture is made anew: that takes long
};
Plan plan(const Probe& p, const QString& path, const Host& h, const QString& id);
QString codecsText(const Probe& p);           // "H.264, Dolby Digital": the picture and the first sound
// How fast it goes, tried on a few seconds from the middle; nothing is written.
QString trialCommand(const Host& h, const Plan& p, Load load);
double trialSpeed(const QByteArray& output);  // 12.0: twelve times as fast as it plays; 0: not known
QString timeText(double seconds);             // "About 18 min"

// ---- a conversion on the server ----
QString newId(const QDateTime& now, int number);   // by which they are in order
struct Job {
    QString id, title, path, half, next;      // title: "Detour (1945)"
    QString item, version, jellyfin;          // Jellyfin's ids of the film, of this file of it, and of itself
    double seconds = 0;
    qint64 size = 0, most = 0;
    QDateTime added;
    QJsonObject finding;                      // for Undo: as it stood in the list
};
enum class Step { Waiting, Converting, Checking, Ready, Exchanging, Done, Failed, Stopped };
struct State {
    Job job;
    Step step = Step::Waiting;
    bool alive = false;                       // something on the server works on it
    bool paused = false;
    bool watched = false;                     // Ready: somebody watches the film, so it waits
    bool blind = false;                       // Ready: the server can't tell whether somebody does, so it waits for a word
    bool seen = false;                        // Packrat has told how it ended
    double at = 0, speed = 0;                 // seconds of the film
    QString why, more;                        // Failed: a word, and ffmpeg's own words or a number
    qint64 newSize = 0;                       // Done
    QDateTime ended;
    remote::TrashItem old;                    // Done: where the old file is

    bool over() const { return step == Step::Done || step == Step::Failed || step == Step::Stopped; }
    double share() const;                     // 0 to 1; -1: not known
    qint64 left() const;                      // seconds; -1: not known
};
// Puts it behind those that wait there and starts it when its turn comes. One command for each: they are long.
QString addCommand(const Host& h, const Plan& p, const Job& j, Load load);
bool wasAdded(const QByteArray& output);
QString statusCommand();                      // only reads
struct Status {
    bool ok = false;                          // the answer is whole
    bool works = false;                       // somebody there sees to those that wait
    QList<State> jobs;                        // in their order
    bool stuck() const;                       // the server was restarted: goOnCommand() is needed
};
Status parseStatus(const QByteArray& output);
QString goOnCommand();                        // after a restart: those that wait go on, a half one is taken away
QString stopCommand(const QString& id);       // and takes its half file away
QString pauseCommand(const QString& id, bool on);
QString goCommand(const QString& id);         // nobody watches the film: the files may be exchanged
QString holdCommand(const QString& id);       // somebody does: look again in a few minutes
QString seenCommand(const QString& id);       // it was told how it ended
QString forgetCommand(const QString& id);     // one that has ended: its folder there goes
// Undo, first half: the new file to the Trash, if it is still the one that was made and the old name is free. Prints MOVED
// (its place in the Trash); else OTHER, or why it couldn't be moved. The old file comes back with remote::restoreCommand.
QString takeBackCommand(const State& s);

QString stepText(const State& s);             // "Converting", "Checking the new file"
QString failText(const State& s);             // in a sentence or two

}  // namespace core::convert
