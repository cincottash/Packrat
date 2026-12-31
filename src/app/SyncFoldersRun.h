// Sync Folders at work, on a connection's own thread: both folders are looked at and compared, then what was chosen is
// done, one file after the other. A file is copied beside its place first, checked, given its time, and only then takes
// its name; what it replaces is in the Trash by then. Nothing here talks to the window: progress goes out by tell().
#pragma once

#include "core/Ssh.h"
#include "core/SyncPlan.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <atomic>
#include <functional>
#include <memory>

namespace syncrun {

struct Job {
    core::sync::Folders of;                     // names and folders of the pair
    core::sync::Rules rules;
    QStringList unfinished;                     // paths on the PC a program is still downloading
    QString stateFile;                          // what was the same last time
};

constexpr qint64 PerFile = 32 * 1024;           // what a file counts besides its bytes: thousands of small ones move the bar too

struct Progress {
    enum Phase { Listing, Checking, Copying } phase = Listing;
    int files = 0, allFiles = 0;
    qint64 bytes = 0, allBytes = 0;
    QString path;                               // the file it's at
    bool toServer = false;
    bool away = false;                          // the connection broke, and it's being made again

    qint64 sent() const { return qMax<qint64>(0, bytes - files * PerFile); }
};

// Between the window and the work: Stop, Pause and how far it is.
class Control {
public:
    std::atomic_bool stop{false}, pause{false};
    std::function<void(const Progress&)> tell;  // called on the worker's thread, ten times a second at most
    // false: stop. Waits here while it's paused.
    bool go();
    void say(const Progress& p, bool now = false);

private:
    QElapsedTimer m_last;
};

struct Compared {
    bool ok = false;
    bool stopped = false;
    QString why;                                // a sentence: nothing can run, and this is why
    core::sync::Rules rules;                    // with the clocks' difference in it
    core::sync::Listing pc, server;
    QStringList drives;                         // folders in the server's one that are drives of their own now
    core::sync::State last;
    core::sync::Plan plan;
    QDateTime at;
    int looked = 0;                             // files whose contents were compared
};
// Looks only: changes nothing on either side, and works with a server that's Read Only.
Compared compare(core::SshSession& s, const Job& j, Control& c);

struct Choice {
    core::sync::Row row;
    core::sync::Do action = core::sync::Do::Skip;
};
struct Report {
    enum How { Done, Beside, Later, Failed };   // Beside: done, and an older one stayed there with a date in its name
    struct File {
        QString path;
        core::sync::Do action = core::sync::Do::Skip;
        How how = Done;
        QString text;                           // "Copied to the server. The older one is in the server's Trash."
    };
    QList<File> files;
    QString halted;                             // a sentence: it ended early, and this is why
    bool stopped = false;
    core::sync::State state;                    // what's remembered now (saved already)
    QDateTime began, ended;
    qint64 bytes = 0;
    int left = 0;                               // files it didn't come to
    int count(How h) const;
    int done() const { return count(Done) + count(Beside); }
};
// again: connects once more after the connection broke.
Report run(core::SshSession& s, const Job& j, const Compared& what, const QList<Choice>& choices, Control& c,
           const std::function<bool(core::SshSession&)>& again = {});

core::sync::State readState(const Job& j);
bool saveState(const Job& j, const core::sync::State& s);
// Nothing had to be done: both sides are as they should be, and that is what the next look compares with.
bool remember(const Job& j, const Compared& c);

// "The older one" in words: what happens to a file, for the report and for tips.
QString serversTrash(const QString& server);    // "the Trash on Media Server"
QString pcTrash();                              // "the Recycle Bin", "the Trash"

}  // namespace syncrun
