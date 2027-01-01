// From download to Jellyfin: how far each file is on its way, and what comes next. Four steps, each by hand or by itself:
//
//   Downloaded   it is really complete          (the staging folder is watched)
//   Named        the source folder has it        (hard link or copy; the download itself is never touched)
//   Sent         the server has it              (never over another file)
//   Seen         Jellyfin shows it
//
// This is the logic without anything that acts: it is told what was seen and what came of the work, with the time from
// outside, and says what is to be done now (plan). src/app/WayRunner.h does it. A file that can't go on stops alone and says
// why; what heals by itself (a server that is away) is tried again. Everything is kept in one small file (toJson), and any
// moment is a good one to be closed at: what was being done is looked at again, never taken for done.
#pragma once

#include "Imdb.h"
#include "ReleaseName.h"

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace core::way {

enum Step { Downloaded, Named, Sent, Seen, StepCount };
QString stepName(int step);                          // "Downloaded", "Named", "Sent", "Seen"

// Rest: nothing is being done with it: it waits for its turn, for a time or for a click.
enum class State { Rest, Busy, Look, Done };
// ... as the list shows it.
enum class Shown { Empty, Waits, Click, Busy, Look, Done };

// Why a file needs a look, or is tried again later.
enum class Trouble {
    None,
    CutOff,                                          // half a download that nothing goes on with
    NoMatch, NotSure, SameName, NotNamed,            // Named
    TakenOut,                                        // it isn't in the source folder any more
    Different,                                       // the server has another file of this name
    Room, Away, SignIn, ReadOnly, Cut, NotSent,      // Sent
    NotSeen,                                         // Seen
    Method,                                          // Sent: not with the method of the Transfer page (rsync can't sign in)
    Target                                           // Sent: it can go to several target folders, and nobody has said to which
};
bool heals(Trouble t);                               // it is tried again by itself, also while it needs a look

// Is there only one film or show it can be? why: a sentence, where it isn't sure.
struct Sureness {
    bool sure = false;
    Trouble trouble = Trouble::None;
    QString why;
};
// fits: what IMDb's list has under this name (ImdbIndex::find with a limit of a few), the best first.
Sureness sureness(const Release& r, const QString& fileName, const QList<ImdbTitle>& fits, bool listThere);

// A file in the staging folder, as it was seen now.
struct Found {
    QString path;                                    // in the folder, with "/", without a half download's ending
    qint64 bytes = 0;
    QDateTime modified;
    bool half = false;                               // not complete, that much is known
    bool complete = false;                           // its torrent says so: no need to wait
    bool held = false;                               // another program has it open for writing
    bool cutOff = false;                             // half: nothing downloads the rest
    bool live = false;                               // half: it is being downloaded right now
    double share = -1;                               // of the download: 0 to 1
    double speed = 0;
    qint64 left = -1;                                // seconds
    QString pausedBy;                                // "qBittorrent": it is paused there
};

struct Match {
    enum Is { ToAdd, Added, WasSent };               // Added: the source folder has it. WasSent: it went to a server, says Transfer
    Is is = ToAdd;
    bool sure = false;
    Trouble trouble = Trouble::None;
    QString why;
    QString title;                                   // "Faust (1926)", "Bonanza S04E02"
    QString target;                                  // in the source folder, with "/"
    QStringList files;                               // target and its subtitles
    QString ready;                                   // the source folder
    QString to;                                      // WasSent: "Media Server:/Media_10/Movies/..."
};

struct File {
    QString key;
    QString folder, path;                            // the staging folder, and Found::path
    qint64 bytes = 0;
    QDateTime modified;
    qint64 number = 0;                               // in the order they came
    int step = Downloaded;                           // StepCount: it has arrived
    State state = State::Rest;
    Trouble trouble = Trouble::None;
    QString why;                                     // a sentence for the list
    QDateTime since;                                 // of what the list says now
    QDateTime next;                                  // not before this time
    int tries = 0;
    bool asked = false;                              // a click started this step, though it is by hand
    bool leftOut = false;
    bool before = false;                             // it was in the folder before the first look
    bool sure = false;                               // it has a match
    QString title, target, ready;
    QStringList files;
    QString to;                                      // where it is on the server
    QDateTime sentAt, scannedAt;
    QString item;                                    // Jellyfin's
    bool poster = false, words = false;
    QDateTime gone;                                  // not in the staging folder since
    // Not kept:
    double share = -1, speed = 0;
    qint64 left = -1;
    bool checking = false;                           // Downloaded: it is all there, and is watched until it stands still
    bool held = false;
    QString pausedBy;

    QString name() const { return path.section(QLatin1Char('/'), -1); }
    bool arrived() const { return step >= StepCount; }
};

// What the next steps depend on, besides the files. A hold says why nothing goes on there now ("Media Server is set to Read
// Only."); empty: it can.
struct World {
    bool naming = false, sending = false, asking = false;   // one of these is at work now
    QString nameHold, sendHold, seeHold;
    QString server = QStringLiteral("the server");
};

struct Todo {
    QStringList name;                                // make these names now
    QString send;                                    // send this one now
    QStringList scan;                                // Jellyfin is to look for these: one request for all
    QStringList ask;                                 // is it there now?
    bool nothing() const { return name.isEmpty() && send.isEmpty() && scan.isEmpty() && ask.isEmpty(); }
};

struct Counts {
    int look = 0, onWay = 0, arrivedToday = 0, leftOut = 0, before = 0, arrived = 0;
};

class Book {
public:
    static constexpr int kStill = 60;                // seconds that size and time have to stand still
    static constexpr int kGone = 90;                 // seconds until a file that isn't there is believed to be gone
    static constexpr int kTries = 3;
    static constexpr int kGather = 600;              // seconds a sent file waits for the others, before Jellyfin is asked

    // ---- how it goes
    bool byItself(int step) const { return step >= 0 && step < StepCount && m_self[step]; }
    void setByItself(int step, bool on, const QDateTime& now);
    bool anyByItself() const;
    bool explained(int step) const { return m_explained[step]; }   // what By Itself means was said once
    void setExplained(int step) { m_explained[step] = true; }
    QString hours() const { return m_hours; }        // when files are sent: "" (at any time) or "22-7"
    void setHours(const QString& h) { m_hours = h; }
    bool paused() const { return m_paused; }
    void setPaused(bool on) { m_paused = on; }

    // ---- the staging folder. A folder that couldn't be read is not looked at at all. takeNew: also files that aren't in the
    // list yet. The first look into a folder: what lies there was there before. Returns whether something changed.
    bool look(const QString& folder, const QList<Found>& found, const QDateTime& now, bool takeNew = true);
    bool knows(const QString& folder) const;         // it was looked at before
    QString folder() const { return m_folder; }
    void setFolder(const QString& folder) { m_folder = folder; }
    void setFolders(const QStringList& all);         // the staging folders there are now, when they are several
    // Files about to be sent: why it isn't known where to (a sentence), or empty. They wait for the person, and go on when it is.
    void askTargets(const std::function<QString(const File&)>& why, const QDateTime& now);
    bool settling() const;                           // files are watched until they stand still: look again soon
    // Files that were found complete, as they were then: they needn't be tested again.
    QHash<QString, QPair<qint64, QDateTime>> known() const;

    // ---- what came of the work
    QStringList toMatch() const;                     // what are these?
    void matched(const QString& key, const Match& m, const QDateTime& now);
    void unmatch(const QStringList& keys, const QDateTime& now);   // Choose Match…: what was said before counts no longer
    void naming(const QStringList& keys, const QDateTime& now);
    void named(const QString& key, const QDateTime& now);
    void notNamed(const QString& key, const QString& why, const QDateTime& now);   // empty: stopped
    void sending(const QString& key, const QDateTime& now);
    void progress(const QString& key, double share, double speed, qint64 left);
    void sent(const QString& key, const QString& to, const QDateTime& now);
    void notSent(const QString& key, Trouble t, const QString& why, const QDateTime& now);   // None: stopped, goes on later
    void serverBack(const QDateTime& now);           // it answered again: what waited for it goes on
    void methodChanged(const QDateTime& now);        // files are sent another way now
    void scanned(const QStringList& keys, const QDateTime& now);
    void seen(const QString& key, const QString& item, bool poster, bool words, const QDateTime& now);
    void notSeen(const QString& key, bool stillLooking, const QDateTime& now, const QString& why = {});   // stillLooking: its scan goes on
    void askAgain();                                 // something changed in Jellyfin: those that wait for it are looked for now

    // ---- clicks
    void ask(const QStringList& keys, const QDateTime& now);        // the next step of these now; Try Again
    void leaveOut(const QStringList& keys, const QDateTime& now);
    void putBack(const QStringList& keys, const QDateTime& now);    // left out, or there before
    void forget(const QStringList& keys);                           // tests

    // ---- what to do now
    Todo plan(const World& w, const QDateTime& now) const;
    bool goes(const File& f) const { return !f.leftOut && !f.before && !f.arrived() && (byItself(f.step) || f.asked); }

    // ---- to be seen
    const File* find(const QString& key) const;
    QList<const File*> all() const;                  // what needs a look, what is being worked on, what waits, what has arrived
    Counts counts(const QDateTime& now) const;
    Shown shown(const File& f, int step) const;      // one of the four circles
    QString nowText(const File& f, const World& w, const QDateTime& now) const;
    // The details: what it does or why it stopped, and what that means for the file.
    QString headText(const File& f, const World& w, const QDateTime& now) const;
    QString moreText(const File& f, const World& w, const QDateTime& now) const;
    static QString countText(const Counts& c);       // "3 need a look, 3 on their way, 1 arrived today"
    int startsWith(int step) const;                  // how many files go on at once when this step goes by itself
    qint64 changes() const { return m_changes; }     // another number: a file is somewhere else, or something else is said of it

    static QString keyOf(const QString& folder, const QString& path);

    QByteArray toJson() const;
    bool fromJson(const QByteArray& json);           // false: this isn't one of its files, and nothing was changed
    bool isEmpty() const { return m_files.isEmpty(); }

private:
    struct Still {
        qint64 bytes = -1;
        QDateTime modified, since;
    };
    void enter(File& f, int step, const QDateTime& now);
    void look(File& f, Trouble t, const QString& why, const QDateTime& now);
    void again(File& f, const QDateTime& now);       // from the start: it is another file now
    bool here(const File& f) const;                  // of the folder that is used now, or already past it
    void setTarget(File& f, const Match& m);
    const File* rival(const File& f, const QString& target) const;   // another one that gets this name, or has it
    bool sendsNow(const File& f, const World& w, const QDateTime& now) const;
    static bool due(const QDateTime& at, const QDateTime& now);

    bool m_self[StepCount] = {}, m_explained[StepCount] = {};
    QString m_hours;
    bool m_paused = false;
    QString m_folder;
    QStringList m_used;                              // all that are used now, folded
    QHash<QString, QDateTime> m_folders;             // that were looked at -> since
    QHash<QString, File> m_files;
    QMultiHash<QString, QString> m_targets;          // target -> the keys of the files that get it
    QHash<QString, Still> m_still;                   // not kept: after a start it is watched anew
    qint64 m_last = 0, m_changes = 0;
    QDateTime m_away;                                // the server didn't answer: not before this time
};

}  // namespace core::way
