// A saved command on a server's schedule: the user's own crontab runs it, also while this PC is off. What is here:
// - the five fields of a cron line: read, said in words, and when they come next, with daylight saving as cron does it;
// - the table itself, byte for byte: the app's own lines are a comment with an id and the line under it; every other line
//   stays as it is, whatever is in it;
// - the shell scripts that read and write it. Writing gives the whole table in one step, and not at all if it is another one
//   than was read. The table as it was is kept beside the runs, the last five;
// - "run", the small script the lines call: one run at a time, in the surroundings of a login, and how the last ten went.
// Everything of it on the server is in ~/.local/share/packrat.
#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>
#include <QTimeZone>

namespace core::cron {

// ---- When ----

struct When {
    quint64 minutes = 0;                  // one bit for each
    quint32 hours = 0, days = 0, months = 0;
    quint32 weekdays = 0;                 // 0: Sunday
    bool anyDay = true, anyWeekday = true;   // begins with "*": then the other one alone decides
    bool byTheClock = false;              // the minute or the hour begins with "*": cron doesn't make up for a skipped hour
    QString fields;                       // "0 4 * * 0", one space between them
    QString problem;                      // why it can't be read, as a sentence
    bool isValid() const { return problem.isEmpty(); }
};
When parse(const QString& fields);
QString words(const When& w);             // "Every Sunday at 4:00 AM"
// The first time after `after`; invalid: it never comes (February 30).
QDateTime next(const When& w, const QDateTime& after, const QTimeZone& zone);

// What the drop-downs offer: "hour", "day", "weekdays", "0" to "6" (a day of the week), "month1", "month15"; else "other".
struct Choice {
    QString every = QStringLiteral("day");
    int hour = 4, minute = 0;
};
QString fieldsOf(const Choice& c);
Choice choiceOf(const QString& fields);
// Every time from `from` up to (not at) `to`, in seconds since 1970; `most` of them at most.
QList<qint64> between(const When& w, qint64 from, qint64 to, const QTimeZone& zone, int most = 5000);
QString clock(int hour, int minute);      // "4:00 AM", as this system writes it
bool dayFirst();                          // "27 December", as this system writes it
QString dayAndTime(const QDateTime& t);   // "Sunday, December 27 at 4:00 AM", in t's own time zone
QString took(qint64 seconds);             // "6 seconds", "2 min 5 s"

// ---- The table ----

QByteArray commentFor(const QString& id, const QString& name, const QString& line);   // "# Packrat 1a2b3c4d Free Up Space: docker image prune -f"
QByteArray callFor(const QString& id, const QString& when);                           // 0 4 * * 0 /bin/sh "$HOME/.local/share/packrat/run" 1a2b3c4d

QList<QByteArray> linesOf(const QByteArray& table);   // each with its "\n"; the last one may have none
QString ownerOf(const QByteArray& line);  // the id in a line of Packrat's, the comment or the call; empty: it isn't one

struct Entry {
    QString id;
    QByteArray comment, call;             // as they are in the table; one can be missing
};
QList<Entry> entries(const QByteArray& table);
// The table with these two lines: in place of the ones it has for the id, else at its end (before a line that would give
// them another time zone, shell or home).
QByteArray with(const QByteArray& table, const QString& id, const QByteArray& comment, const QByteArray& call);
QByteArray without(const QByteArray& table, const QString& id);
bool setsZone(const QByteArray& table);   // a CRON_TZ or TZ of its own

// ---- On the server ----

QByteArray runner();                      // the script "run"

// Reads the table and what is around it; its answer: the lines "KEY<tab>value", then "TABLE", then the table as it is.
// The exit code and what stands on the error channel are crontab's own.
QString lookCommand();
struct Look {
    bool ok = false;
    bool none = false;                    // the server has no crontab at all
    QString problem;                      // what crontab said against it
    bool running = true;                  // cron itself, as far as it can be seen
    QByteArray table;
    QString zone;                         // "Europe/Berlin"
    int offset = 0;                       // seconds east of UTC, now
    qint64 now = 0;                       // the server's clock
};
Look parseLook(const QByteArray& out, const QByteArray& err, int exitCode);
QTimeZone zoneOf(const Look& l);

struct Write {
    QByteArray before, after;             // the table: as it was read, as it should be
    QString id;                           // empty: only the table is written, no command's file changes
    QString line;                         // the command; empty: its file goes
    bool forget = false;                  // its runs go too
};
QString writeCommand(const Write& w);
constexpr int kNoFolder = 73, kNoTable = 74, kChanged = 75, kRefused = 76;   // its exit codes
QString writeProblem(int exitCode, const QByteArray& err);                   // as a sentence; empty: it worked
// These bytes as a word for printf, whatever they are ("printf 'a\012'").
QString printBytes(const QByteArray& bytes);

// Shell functions for the process whose number stands in ".now". After a restart of the server, or a kill -9, that file is
// still there, and the number may be any other program's: `ours PID ID` is true only when its command line names that run.
// kRunsLine is what the command line of a run has that wasn't started by the script "run" (CronJobs.h, startLineCommand).
inline constexpr char kRunsLine[] = "packrat/line";
QString oursFunction();

// The last runs of these commands, the newest first.
QString runsCommand(const QStringList& ids);
struct Run {
    qint64 start = 0, end = 0;            // seconds since 1970
    int code = 0;
    bool left = false;                    // left out: the one before was still running
    bool now = false;                     // still running ...
    bool cut = false;                     // ... or it was, when the server went off
    bool stopped = false;                 // ended by Stop
    QString output;                       // its last lines
    bool operator==(const Run&) const = default;
};
QHash<QString, QList<Run>> parseRuns(const QByteArray& out);
struct Result {
    QString tone, text;                   // "ok" "1.9 GB freed"; "warn" "Docker didn't run"; "accent": it runs now
};
Result resultOf(const Run& r);

// ---- Can it run there? ----

// Looks, without running anything, whether the line's commands are found the way the schedule runs them, and whether sudo
// would ask for a password.
QString checkCommand(const QString& line);
struct Check {
    QStringList missing;                  // commands that aren't found
    QString sudo;                         // the first one that needs a password
    bool ok() const { return missing.isEmpty() && sudo.isEmpty(); }
};
Check parseCheck(const QByteArray& out);
// Does sudo run this without a password? list: what `sudo -n -l` says; command: the whole line with its path.
bool freeOfPassword(const QString& list, const QString& command);

}  // namespace core::cron
