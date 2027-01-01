// The jobs a server runs by itself, for the page that lists them (app/SchedulerPage.h): what the user's own crontab holds beside
// Packrat's lines, read without changing a byte of it, and what the system runs.
// - A line that is switched off is a comment with kOff before it. Switched on again it is, byte for byte, what it was.
// - A change takes the table as it was read and gives the whole new one; cron::writeCommand() writes that in one step, and not
//   at all if the server has another table by then. Every other line stays as it is, whatever is in it.
// - A job of Packrat's own is a file on the server (what it runs, and in its first lines how), called by the script "run".
// No window and no network here.
#pragma once

#include "CronTable.h"

#include <QByteArray>
#include <QDate>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <QTimeZone>

namespace core::cron {

enum class From { Packrat, Crontab, System };

struct Job {
    QString key;                          // what it is known by: Packrat's id, "line/1a2b3c4d/0", "system/..."
    From from = From::Packrat;
    QString name;
    QString when;                         // five fields, "@reboot"; or as it is written, if that can't be read
    When time;                            // isValid(): it runs at these times
    bool atStart = false;                 // @reboot
    QString says;                         // the time in words of its own, where it has no fields (a timer of systemd)
    QString command;
    bool on = true;
    QString problem;                      // why it can't be read: nothing about it can be changed
    int line = -1;                        // its place in the table
    QByteArray raw;                       // that line, with its end
    QByteArray zone;                      // CRON_TZ over it

    QString id;                           // Packrat's: its file, its runs. Of another line: what its runs by hand are kept under
    QByteArray comment;                   // Packrat's: the line over it
    QString file;                         // ... what is in its file on the server
    bool after = false;                   // still running at its next time: started when that has ended, instead of left out
    QDate once;                           // for this one day
    bool done = false;                    // ... and that has been

    QString where, user;                  // the system's: "/etc/cron.d/certbot", "root"
    qint64 next = 0, last = 0;            // ... as systemd says it; 0: it doesn't

    bool isOwn() const { return from == From::Packrat; }
    bool isLine() const { return from == From::Crontab; }
    bool operator==(const Job& o) const;
};

extern const char kOff[];                 // "# Packrat switched this off: "

// Packrat's jobs and every other line that runs something, in the table's order. Comments, settings (PATH=, MAILTO=) and
// empty lines aren't jobs.
QList<Job> jobsIn(const QByteArray& table);
// What its file on the server says is put into a job of Packrat's.
void give(Job* j, const QString& file);

// The whole table with one line changed; null: the line isn't there any more as it was read.
QByteArray switched(const QByteArray& table, const Job& j, bool on);
QByteArray rewritten(const QByteArray& table, const Job& j, const QString& when, const QString& command);   // a line that isn't Packrat's
QByteArray lineFor(const Job& j, const QString& when, const QString& command);                              // ... that line alone, without its end
QByteArray taken(const QByteArray& table, const Job& j, QByteArray* lines = nullptr);   // without it; lines: what goes
bool canRewrite(const Job& j);            // its command isn't UTF-8: only its time can be changed here
int otherLines(const QByteArray& table, const Job& j);   // how many lines that say something stay as they are
int otherLines(const QByteArray& table, const QString& id);

// ---- The file of a job ----

struct Content {
    QString command;                      // one line, or several: then the first that fails ends the job
    bool after = false;
    QDate once;
};
QString fileOf(const Content& c);
Content contentOf(const QString& file);
QString oneLine(const QString& command);  // several lines as one, for the comment over its line and for a list
QString commandProblem(const QString& command);   // why it can't be a job's; empty: it can
QString forCheck(const QString& command);         // as one line for checkCommand()

// ---- Times ----

QString shortWords(const Job& j);         // "Every 5 Minutes", "Daily, 1:00 AM", "1st of the Month, 4:30 AM"
QString titleWords(const Job& j);         // "Every Day at 3:00 AM"
QString ordinal(int day);                 // "1st"
QDateTime nextOf(const Job& j, const QDateTime& now, const QTimeZone& server);   // invalid: it doesn't come
QList<QDateTime> nextRuns(const Job& j, const QDateTime& now, const QTimeZone& server, int n);
QTimeZone zoneFor(const Job& j, const QTimeZone& server);
QString shortMoment(const QDateTime& t, const QDateTime& now);   // "Today, 2:55 PM", "Saturday, 2:00 AM", "Dec 26, 2:00 AM"
QString longMoment(const QDateTime& t, const QDateTime& now);    // "Tomorrow at 3:00 AM", "January 5 at 3:00 AM"
qint64 usually(const QList<Run>& runs);   // how many seconds it takes, the middle one of its runs; -1: not known
const Run* lastRun(const QList<Run>& runs);       // the newest that has ended and wasn't left out; nullptr: none
bool failed(const QList<Run>& runs);      // that one

// ---- On the server ----

QString filesCommand(const QStringList& ids);     // what is in their files, and which have had their one day
struct Files {
    QHash<QString, QString> text;
    QHash<QString, QDate> ran;
};
Files parseFiles(const QByteArray& out);
QString systemCommand();                  // /etc/crontab, /etc/cron.d, /etc/cron.daily and its like, systemd's timers
QList<Job> parseSystem(const QByteArray& out);
QString calendarFields(const QString& calendar);  // systemd's "*-*-* 06,18:00:00" as five fields; empty: it can't be said so

QString startCommand(const QString& id);          // now, as the schedule would, and without waiting for its end
QString startLineCommand(const QByteArray& table, const Job& j);   // a line of the crontab, as cron would; how it goes is kept as for a job
QString placeCommand(const QString& id, const QString& file);      // only its file and the script, for a try: the table isn't touched
QString dropCommand(const QString& id);           // ... gone again, with its runs
QString stopCommand(const QString& id);           // what runs of it now

// ---- Examples ----

struct Example {
    QString name, command, note;          // note: what has to be changed or made first, as a sentence
    QString first;                        // a line that has to be run once before
    QString when;
};
QList<Example> examples(const QString& mediaFolder);

}  // namespace core::cron
