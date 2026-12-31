// The list of everything the app is doing, without its windows: what runs, waits, failed and is done, in which order it is
// shown, how far all of it is together, and the file that keeps what has ended. The app's own (one for all pages) is Jobs
// (src/app/Jobs.h); a page reports to that one.
#pragma once

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>
#include <QTime>

namespace core::jobs {

enum class State { Running, Paused, Waiting, Failed, Done };

struct Job {
    QString id;                    // its own in the whole app, and the same as long as it is the same work: "transfer", "sync/3f2a"
    QString page;                  // whose it is: the page's key(), "transfer"
    QString icon;                  // FileIcons.h: "up", "download", "refresh"
    QString title;                 // "Bonanza, Season 2"
    QString detail;                // running: "21 of 33 files to Media Server"; waiting: what for; failed: a sentence; done: what came of it
    State state = State::Running;
    double share = -1;             // how far: 0 to 1; below 0: not known
    qint64 left = -1;              // seconds; below 0: not known. Shown behind the detail
    QDateTime at;                  // waiting: when it starts by itself, if it does. Ended: when that was
    QString telling;               // what is told when it ends, where the job has a choice of its own: "always", "failed", "never"; empty: as in the settings
    QString server, place;         // where it is to be seen, also after the next start: a server's name and a path there, or a folder of this PC
    // Set by the list:
    QDateTime since;               // when it began to run
    int took = 0;                  // ended: how long it was at work, in seconds
    bool seen = false;             // failed: the list was open since
    qint64 number = 0;             // in the order they came
    bool ended() const { return state == State::Failed || state == State::Done; }
};

// All of it in a few numbers, for the button in the window's header and the icon beside the clock.
struct Overall {
    int running = 0, paused = 0, waiting = 0, failed = 0, unseen = 0, doneToday = 0;
    double share = -1;             // of those that run (or else of the paused ones); below 0: none of them knows
    qint64 left = -1;              // the longest of theirs
};

class Book {
public:
    static constexpr int kMostKept = 200;

    // A new job, or what it is now. False: nothing changed. One that failed and is at work again leaves the failed ones.
    bool set(Job job, const QDateTime& now);
    bool remove(const QString& id);                          // without a word about how it ended
    const Job* find(const QString& id) const;                // one that hasn't ended, or a failed or finished one by its id in the list
    const Job* numbered(qint64 number) const;                // a row of the list: several finished ones can have the same id
    bool removeNumbered(qint64 number);
    const QList<Job>& all() const { return m_jobs; }

    QList<Job> active() const;                               // running and paused, in the order they came: none moves while it runs
    QList<Job> waiting() const;                              // those that wait for something, then by their time
    QList<Job> failed(const QDate& today) const;             // the latest first: not seen yet, or of today
    QList<Job> done(const QDate& today) const;               // the latest first: of today
    Overall overall(const QDate& today) const;

    bool markSeen();                                         // the failed ones were looked at. True: there were some
    bool markSeen(qint64 number);                            // only this one
    bool clearDone();                                        // from the list and from the file

    QByteArray toJson() const;                               // what has ended, at most kMostKept
    bool fromJson(const QByteArray& json);                   // false: this isn't one of its files
private:
    void trim();
    QList<Job> m_jobs;
    qint64 m_last = 0;
};

// What the user is told while the window isn't in front (Settings > Notifications).
// Look: files that need a look; App: said by the app about itself. Alert: Health and Alerts, which has its own rules for what
// is told; Urgent: one of those that can't wait until the morning.
enum class Kind { Failed, Done, Look, App, Alert, Urgent };
struct Telling {
    QString failed = QStringLiteral("always");               // always, never
    QString done = QStringLiteral("5");                      // always, never, or after so many minutes of work: "1", "5", "30"
    QString look = QStringLiteral("always");                 // always, never
    QString quiet = QStringLiteral("22-7");                  // "" or "from-to" in whole hours
};
bool isQuiet(const QString& hours, const QTime& now);        // inside of "22-7"
bool shouldTell(const Telling& t, Kind kind, int tookSeconds, const QTime& now, bool windowInFront);

QString hourText(int hour);                                  // "10 PM", or "22:00" where the system writes it so
QString quietText(const QString& hours);                     // "From 10 PM to 7 AM"; "Never" without any
QString startText(const QDateTime& at, const QDateTime& now);   // "Tonight at 3:00 AM", "Today at 6:15 PM", "Friday at 3:00 AM"
// What a job is called that works on these files (relative paths with "/"): "Bonanza, Season 2", "Movies, 12 files", "Faust (1926)".
QString titleOf(const QStringList& files);
QString commonFolder(const QStringList& files);               // of all of them: "Shows/Bonanza/Season 2"; empty: none
QString leftText(qint64 seconds);                            // "12 min left"
QString countText(const Overall& o);                         // "3 running, 3 waiting"; "Nothing to do"
QString detailText(const Job& j, const QDateTime& now);      // the line under the title, whole

}  // namespace core::jobs
