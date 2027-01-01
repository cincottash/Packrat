// Who watched what, and when: read from Jellyfin's activity log (each start and each stop is a line in it) and from what it
// remembers of each user (how often, how far, when last). No network and no window here.
#pragma once

#include "Jellyfin.h"

#include <QByteArray>
#include <QDate>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <QTimeZone>

#include <functional>

namespace core::watch {

// ---- the activity log ----
struct Entry {                                // a film or an episode was started or stopped
    qint64 id = 0;
    bool stop = false;
    QString user, item, text;                 // text: "sam is playing His Girl Friday on Living Room TV", in the server's language
    QDateTime at;                             // UTC, with the milliseconds
};
struct LogPage {
    QList<Entry> entries;                     // music is left out
    int read = 0, total = 0;                  // lines in this page, in all
    QDateTime oldest;                         // of any kind
    bool ok = false;
};
LogPage parseLog(const QByteArray& body);

enum End { NotKnown, Finished, Left };
struct Viewing {
    QString user, item, device;
    QString who, what;                        // as the log calls them (a film that isn't there any more has no other name)
    QDateTime from, to;                       // UTC; to not valid: nobody wrote down when it ended
    bool running = false;
    End end = NotKnown;
    qint64 at = 0;                            // Left: where, in ticks
    qint64 ms() const { return to.isValid() ? qMax<qint64>(0, from.msecsTo(to)) : 0; }
};
struct Playing {                              // what a device plays right now
    QString user, item;
};
struct Facts {                                // what the log itself doesn't say
    std::function<qint64(const QString& item)> ticks;         // how long it is; 0: not known
    std::function<QString(const QString& item)> title;        // as the log writes it
    QStringList devices;                                      // their names
    QList<Playing> now;
    bool nowKnown = false;                                    // now says all there is
    QDateTime at;                                             // now
};
// Starts and stops made into viewings, the newest first. A stop without its start is left out: nobody knows since when. A
// start without a stop is still running, or has no known end.
QList<Viewing> viewings(QList<Entry> log, const Facts& facts);
qint64 longest(qint64 ticks);                 // seconds one viewing can take: the film's length and some pauses
QString deviceIn(const QString& text, const QString& title, const QStringList& devices);   // empty: not known
struct Words {
    QString who, what, device;
};
Words wordsIn(const QString& text);           // of a server that writes English; otherwise empty

// ---- what Jellyfin remembers ----
struct Seen {                                 // one user and one film
    int times = 0;                            // how often it was started
    bool done = false;                        // it has the watched mark
    qint64 at = 0;                            // where it was stopped; 0: at its end, or not begun
    QDateTime last;                           // when it was started last
    bool any() const { return times > 0 || done || at > 0; }
};
struct ItemPage {
    QList<jelly::Item> items;
    QHash<QString, Seen> seen;                // by the item's id: only those that were
    int read = 0, total = 0;
    int lastTimes = 0;                        // of the last one in the page: sorted by it, the ones after have fewer
    bool ok = false;
};
ItemPage parsePage(const QByteArray& body);
struct Person {
    QString id, name;
    QHash<QString, Seen> seen;
};

struct All {                                  // everything that was read
    QString me;                               // the user who is signed in
    QList<Person> people;
    QHash<QString, jelly::Item> items;        // films, and the episodes that somebody played
    QStringList films;                        // all of them
    QHash<QString, qint64> sizes;             // of the films nobody has watched
    QList<Viewing> viewings;                  // the newest first
    QDateTime since;                          // the oldest line of the log
    QDateTime at;                             // when it was read
    int broken = 0;                           // viewings without a known end
    QStringList unread;                       // the names of users the server didn't tell of
    QString person(const QString& id) const;  // empty: not there any more
};
// "Finished" and "Left at 1:02:09" are known only of the last time somebody watched something.
void settle(QList<Viewing>& all, const QList<Person>& people);

// ---- who has which color ----
constexpr int kColors = 8;                    // more users than that share the last lane: "Others"
struct Lanes {
    struct Lane {
        QString name;
        QStringList users;
    };
    QList<Lane> lanes;
    bool others = false;                      // the last lane is several users
    int of(const QString& user) const;        // -1: watched nothing
};
Lanes lanes(const All& all);                  // everybody who watched something: the user who is signed in, then by name

// ---- the cards ----
enum Range { Start, Weeks4, Weeks12, Months12 };   // Start: as far back as Jellyfin counts
QDate firstDay(Range r, const QDate& today);  // not valid: Start
struct Bar {
    QDate from, to;
    QList<qint64> each;                       // milliseconds, by lane
    bool kept = true;                         // the log goes back that far
    qint64 all() const;
};
struct Chart {
    struct Group {                            // under the bars
        QString text;                         // "Dec 3 to 9", "Oct 9", "Dec"
        qint64 all = 0;
        int bars = 1;
    };
    QList<Bar> bars;
    QList<Group> groups;
    QList<qint64> each;                       // by lane
    qint64 all = 0;
};
// The hours of each day (or week, or month) by the clock of that time zone: a film that runs over midnight is in both days.
Chart chart(const QList<Viewing>& v, const Lanes& l, Range r, const QDate& today, const QTimeZone& zone, const QDate& since);
struct Scale {
    double step = 1;                          // hours or minutes; three of them are the axis
    bool minutes = false;
    double top() const { return step * 3 * (minutes ? 60000.0 : 3600000.0); }   // milliseconds
};
Scale scale(qint64 most);

struct Top {
    QString id, name;                         // a film; a show's id
    QList<int> each;                          // by lane
    int all = 0;
};
struct Most {
    QList<Top> films, shows;                  // the most watched first
};
Most most(const All& all, const Lanes& l, Range r, const QDate& today, const QTimeZone& zone);
// The films nobody has started, the largest first. months: added at least that long ago; 0: whenever.
QStringList never(const All& all, int months, const QDate& today, const QTimeZone& zone);
QStringList neverOpened(const All& all);      // all of them, in no order: their sizes are still to be asked for

// ---- in words ----
QString title(const jelly::Item& i);          // "His Girl Friday (1940)", "One Step Beyond S02E03"
QString logTitle(const jelly::Item& i);       // "One Step Beyond - The Bride Possessed": as the log writes it
QString nameOf(const All& all, const Viewing& v);
QString whoOf(const All& all, const Viewing& v);
QString hours(qint64 ms);                     // "30.5 h", "11 h", "25 min"
QString hoursLong(qint64 ms);                 // "50 hours", "1.5 hours", "25 minutes"
QString dayText(const QDate& d, const QDate& today, bool full = false);   // "Dec 29"; full: "December 29"; another year has it
QString whenText(const QDateTime& t, const QDateTime& now, const QTimeZone& zone);   // "Today, 5:10 PM", "Dec 29, 8:42 PM"
QString spanText(const QDate& from, const QDate& to);         // "Dec 3 to 9", "Nov 26 to Dec 2"

// ---- as a table for a spreadsheet ----
QByteArray csv(const QList<QStringList>& rows, QChar separator);   // UTF-8 with its mark, lines end as Windows ends them
QList<QStringList> viewingTable(const All& all, const QTimeZone& zone, const QString& user = {});   // user: only that one's
QList<QStringList> hoursTable(const Chart& c, const Lanes& l);
QList<QStringList> mostTable(const Most& m, const Lanes& l);
QList<QStringList> neverTable(const All& all, const QStringList& films, const QTimeZone& zone);

}  // namespace core::watch
