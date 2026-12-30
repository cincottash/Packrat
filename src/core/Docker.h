// Docker on a server: what it says about its containers, Compose stacks, images, volumes and networks, and the commands
// that change them. Shell commands to run over SSH and their output read back; no GUI, no network here. The commands use
// the server's own `docker` program, so nothing has to be opened or installed there.
//
// What removes something always names exactly what it removes (never Docker's "everything that's unused"), and a volume,
// which holds a program's data, is only ever removed by itself.
#pragma once

#include "Tailscale.h"        // ts::Chip
#include "TailscaleWords.h"   // ts::Ask

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

namespace core::docker {

struct Port {
    QString address;                 // "0.0.0.0", "::", "127.0.0.1"
    int outside = 0, inside = 0;     // 8096 on the server, 80 in the container
    QString kind;                    // "tcp", "udp"
};
struct Mount {
    QString from, to;                // a folder of the server or a volume's name; the folder in the container
    bool volume = false, readOnly = false;
};
enum class Newer { No, Online, Here };   // a newer image: in its registry; downloaded already, the container still runs the old one

struct Container {
    QString id, name, image, imageId;
    QString state;                   // running, exited, paused, restarting, created, dead, removing
    QString health;                  // healthy, unhealthy, starting; empty: it has no check
    QString error;                   // why it couldn't start, in Docker's words
    int code = 0;                    // what it ended with
    bool outOfMemory = false;
    QDateTime created, started, finished;
    QString restart;                 // no, always, unless-stopped, on-failure
    int restarts = 0;
    QString stack, service, folder;  // made by Compose: the project, the service in its file, the project's folder
    QStringList files;               // ... and its files
    bool filesGone = false;          // ... which can't be read there (any more): nothing here can make it again
    QString networkOf;               // its network is another container's: that one's id
    QList<Port> ports;               // the published ones, each once
    QList<Mount> mounts;
    QList<QPair<QString, QString>> networks;   // name, address in it
    Newer newer = Newer::No;

    bool running() const { return state == QLatin1String("running"); }
    bool alive() const { return running() || state == QLatin1String("paused") || state == QLatin1String("restarting"); }
    bool failed() const;             // it ended with an error of its own (not because somebody stopped it)
    bool unhealthy() const { return running() && health == QLatin1String("unhealthy"); }   // (one that's off isn't checked)
    bool needsAttention() const;
    bool madeByCompose() const { return !stack.isEmpty() && !service.isEmpty() && !files.isEmpty(); }
    bool canBeMadeAgain() const { return madeByCompose() && !filesGone; }                  // by starting its stack
    bool carriesTailscale() const;   // it is the server's Tailscale: stopping it may cut the connection
    QString shortId() const { return id.left(12); }
};

struct Stack {
    QString name, folder;
    QStringList files, services;
    int running = 0, total = 0;      // its containers
    bool needsAttention = false;
    Newer newer = Newer::No;
    bool nameKnown = true;           // false: only its file was found, Compose names it when it starts
    bool filesGone = false;          // its files can't be read there (any more)
    QString file() const { return files.value(0); }
    bool hasFile() const { return !files.isEmpty() && !filesGone; }
    bool down() const { return total == 0; }      // only its file is there
};

struct Image {
    QString id;
    QStringList tags, digests;       // "nginx:1.27", "nginx@sha256:..."
    qint64 size = 0;
    QDateTime created;
    QStringList usedBy;              // containers, by name
    QString name() const;            // its first tag, or "Untagged, 1a2b3c4d5e6f"
};

struct Volume {
    QString name, driver, folder, stack;
    QDateTime created;
    QStringList usedBy;
    qint64 size = -1;                // -1: not measured
    bool nameless() const;           // made by Docker itself: a name of 64 letters and digits
    QString shownName() const;
};

struct Network {
    QString id, name, driver, subnet, stack;
    bool internal = false;           // no way out to the internet
    QStringList usedBy;
    bool builtIn() const { return name == QLatin1String("bridge") || name == QLatin1String("host") || name == QLatin1String("none"); }
};

// How `docker` is started there.
struct Cli {
    bool sudo = false;               // this user may use it only through sudo (which asks for no password)
    QString compose;                 // the Compose version; empty: there is none
    bool oldCompose = false;         // "docker-compose", a program of its own
};

struct Host {
    bool asked = false;              // Docker was asked at least once
    QString problem;                 // why there is nothing to see, in plain words
    QString version;                 // "29.1.3"
    Cli cli;
    QList<Container> containers;     // running ones first, then by name
    QList<Stack> stacks;
    QList<Image> images;
    QList<Volume> volumes;
    QList<Network> networks;

    const Container* container(const QString& idOrName) const;
    const Stack* stack(const QString& name) const;
    const Image* image(const QString& idOrTag) const;
    const Volume* volume(const QString& name) const;
    const Network* network(const QString& idOrName) const;
    QList<const Container*> sharingNetworkOf(const Container& c) const;   // they go on only if they're restarted after it
    QList<const Container*> of(const Stack& s) const;
    // Running containers of other stacks, or made by hand, that reach the network through one of this stack: with that one.
    // ownToo: and those of the stack itself.
    QList<QPair<const Container*, const Container*>> followersOf(const Stack& s, bool ownToo = false) const;
    int running() const;
    QString summary() const;         // "4 of 5 containers running"
};

struct Load {                        // of one container, right now
    double cpu = 0;                  // percent of one processor core
    qint64 memory = 0, memoryLimit = 0;
    QString network, disk;           // "1.2 MB in, 340 KB out", "212 GB read, 3.1 GB written"
};

struct Sizes {                       // what takes room
    QHash<QString, qint64> volumes;  // by name
    qint64 cache = 0;                // left over from building images
    bool ok = false;
};

// ---- Looking ----
// known: stacks seen before (knownLine), so that one taken down can be started again, under the same name
QString lookCommand(const QStringList& known = {});
QString knownLine(const Stack& s);
Host parseLook(const QByteArray& output, const QString& user = QString());
QString loadCommand(const Cli& c);
QHash<QString, Load> parseLoad(const QByteArray& output);   // by the container's full id
QString sizesCommand(const Cli& c);
Sizes parseSizes(const QByteArray& output);
qint64 parseSize(const QString& text);                      // "58.5MB", "688KiB"; -1: not a size
void addSizes(Host& h, const Sizes& s);
// Which images have a newer version in their registry: asks for their description there (one request each), whose
// fingerprint tells; downloads nothing.
QStringList updatable(const Host& h);                       // the image names worth asking about
QString updatesCommand(const Cli& c, const QStringList& images);
struct Updates {
    QHash<QString, QString> digests;                        // image name -> its fingerprint in the registry
    QStringList unknown;                                    // the ones that couldn't be asked about
    QString problem;                                        // none could, and why
};
Updates parseUpdates(const QByteArray& output);
void addUpdates(Host& h, const Updates& u);

// ---- Changing ----
enum class Do { Start, Stop, Restart, Pause, Resume };
// One after the other. Start: the first one; the others, which reach the network through it, are restarted after it.
QString containerCommand(const Cli& c, Do what, const QStringList& ids);
QString removeCommand(const Cli& c, const Container& k);                       // its volumes stay; one that runs is stopped first
QString removeStoppedCommand(const Cli& c, const QString& id);                 // Docker refuses if it runs by now
QString renameCommand(const Cli& c, const QString& id, const QString& name);
QString restartPolicyCommand(const Cli& c, const QString& id, const QString& policy);
QString logCommand(const Cli& c, const QString& id, int lines, bool times);
QString insideCommand(const Cli& c, const QString& name);                      // for the console: a shell in the container
QString detailsCommand(const Cli& c, const QString& id);                       // everything Docker knows, as JSON
QString variablesCommand(const Cli& c, const QString& id);

enum class StackDo { Start, Stop, Restart, Update, TakeDown };
// service: Update only this one. followers: containers that reach the network through one of these (Host::followersOf).
// After a start, a restart or an update each of them is restarted, or made again if the one it goes through was.
using Followers = QList<QPair<const Container*, const Container*>>;
QString stackCommand(const Cli& c, const Stack& s, StackDo what, const QString& service = QString(), const Followers& followers = {});
QString stackLogCommand(const Cli& c, const Stack& s, int lines, bool times);
// Is this text a compose file that Docker understands? Nothing is started or written.
QString checkCommand(const Cli& c, const QString& folder, const QString& name, const QByteArray& text);

QString pullCommand(const Cli& c, const QString& image);
QString removeImageCommand(const Cli& c, const Image& i);
QString removeVolumeCommand(const Cli& c, const QString& name);
QString removeNetworkCommand(const Cli& c, const QString& name);
QString createVolumeCommand(const Cli& c, const QString& name);
QString createNetworkCommand(const Cli& c, const QString& name);
QString clearCacheCommand(const Cli& c);

// What Clean Up offers: stopped containers, images and networks nothing uses, and what's left over from building images.
// Never a volume. usual: safe to take without thinking about it, so it's ticked at first.
struct Leftover {
    enum Kind { StoppedContainer, UnusedImage, UnusedNetwork, BuildCache } kind;
    QString id, text, note;
    qint64 size = -1;                // -1: not known, or nothing to speak of
    bool usual = false;
    bool forGood = false;            // it can't be had again from here: note says so, and only a tick of its own takes it
};
QList<Leftover> leftovers(const Host& h, const Sizes& s);
QString leftoverText(Leftover::Kind k);                      // "Stopped Container"

// A stack of one's own: its folder and its file are made, never over one that is there.
QString newStackCommand(const QString& folder, const QByteArray& text);
// To start from: one program, named like the stack, on a port of the server that no container has.
QByteArray newStackText(const QString& name = QString(), int port = 8085);
int freePort(const Host& h, int from = 8085);

// What a failed command means, in plain words; Docker's own after them (once) where those tell more. h: so that it can say
// who has the name or the port that's taken.
QString errorText(const QString& output, const QString& user = QString(), const Host* h = nullptr);
// What is wrong with a compose file that Docker takes at first and refuses when it starts it: a restart that isn't one, and a
// name or a port that a container outside of this stack has already. Empty: nothing found.
QString fileWarning(const QString& text, const Host& h = {}, const QString& stack = QString());
// How far a long command is, from its output so far: "3 of 7 parts downloaded", "starting web".
QString progressText(const QByteArray& output);

// ---- Words ----
QString span(qint64 seconds);                                // "3 weeks", "1 minute"
QString stateWord(const Container& c);                       // "Running", "Ended With Error 1"
QString stateSince(const Container& c, const QDateTime& now = QDateTime::currentDateTime());  // "3 weeks", "4 days ago"
QString stateText(const Container& c, const QDateTime& now = QDateTime::currentDateTime());   // both: "Running, 3 weeks"
QString stateTone(const Container& c);                       // ok, warn, err, idle
QString stackText(const Stack& s);                           // "3 of 4 Running"
QString stackText(const Stack& s, const Host& h);            // the same, or why it is off: "Couldn't Start"
QString stackTone(const Stack& s, const Host& h);            // the one of its container that is worst off
QString networkText(const Network& n);                       // "Stack media", "Docker's usual one"
QString portsText(const Container& c);                       // "8096:80, 443"
QString restartText(const QString& policy);
struct Policy {
    QString key, text, info, said;                           // said: what's true once it's chosen, "%1 starts by itself..."
};
QList<Policy> policies();
QList<ts::Chip> chips(const Container& c);
QList<QPair<QString, QString>> facts(const Container& c, const Host& h, const QDateTime& now = QDateTime::currentDateTime());
// The addresses its web page may have, seen from the outside, the likeliest first.
QStringList webAddresses(const Container& c, const QString& host);
struct Variable {
    QString name, value;
    bool secret = false;                                     // a password or a token, by its name
};
QList<Variable> parseVariables(const QByteArray& json);
QString nameProblem(const QString& name);                    // of a container, volume or network; empty: fine
QString stackNameProblem(const QString& name);               // Compose is stricter
QString imageProblem(const QString& image);
QByteArray withoutColours(QByteArray log);                   // the colours some programs write into their logs
// A log with --timestamps (UTC, to the billionth of a second): this PC's time, with the day if not all of it is from today.
QString localTimes(const QString& log, const QDateTime& now = QDateTime::currentDateTime());

// ---- Questions before something stops or is taken away ----
// through: the app reaches the server through Tailscale right now
ts::Ask askStop(const Container& c, const Host& h, bool through);
ts::Ask askRestart(const Container& c, const Host& h, bool through);
ts::Ask askRemove(const Container& c, const Host& h, bool through);
ts::Ask askUpdate(const Container& c, const Host& h, bool through);
ts::Ask askStop(const Stack& s, const Host& h, bool through);
ts::Ask askRestart(const Stack& s, const Host& h, bool through);
ts::Ask askUpdate(const Stack& s, const Host& h, bool through);
ts::Ask askTakeDown(const Stack& s, const Host& h, bool through);
ts::Ask askRemove(const Image& i);
ts::Ask askRemove(const Volume& v);                          // its name has to be typed
ts::Ask askRemove(const Network& n);
// Why something can't be done, or nothing if it can.
QString whyNotUpdate(const Container& c, const Host& h);
QString whyNotRemove(const Image& i);
QString whyNotRemove(const Volume& v);
QString whyNotRemove(const Network& n);

}  // namespace core::docker
