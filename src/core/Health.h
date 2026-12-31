// Health and Alerts without its window: what is watched and by which rules, what one look at a server finds, and the book
// of what is open and what has been. Nothing here asks a server or shows a message; the watching itself is Alerts
// (src/app/Alerts.h).
#pragma once

#include "ServerFacts.h"
#include "Smart.h"

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

namespace core::health {

// ---- the rules
enum class Kind { DriveFull, DriveFails, Container, Service, Server, Jellyfin, Heat, Updates, SignIns, Backup };
constexpr int kKinds = 10;
struct Step {
    int value = 0;                              // %, minutes, days, °C, or how many
    QString text;                               // "Over 90%", "After 2 Minutes"
};
struct RuleInfo {
    Kind kind;
    QString id, name;                           // "full" (settings.ini), "Drive Almost Full"
    QList<Step> steps;
    int value = 0;                              // as it is at first
    bool on = true, notify = true;
};
const QList<RuleInfo>& rules();                 // in the order they are shown
const RuleInfo& info(Kind k);

struct Rule {
    bool on = true;
    int value = 0;
    bool notify = true;                         // "Window and Notification", or "Only in the Window"
    bool operator==(const Rule&) const = default;
};
class Rules {
public:
    Rules();                                    // as they are at first
    static Rules from(const QStringList& saved);          // "full=on,90,notify"; what isn't readable stays as at first
    QStringList saved() const;                  // only the ones that are different
    const Rule& of(Kind k) const { return m_rules[int(k)]; }
    void set(Kind k, const Rule& r) { m_rules[int(k)] = r; }
private:
    Rule m_rules[kKinds];
};

// ---- one look at a server
struct Stopped {                                // a container that doesn't run
    QString name, state;                        // exited, dead, restarting
    QDateTime started, finished;
    int code = 0;
    bool outOfMemory = false;
    QString restart, error;
    bool failed() const;                        // it ended by itself, with an error
};
struct Look {
    bool ok = false;
    facts::Facts facts;
    QList<facts::Temperature> temperatures;
    QDateTime there;                            // the server's clock
    QList<Stopped> stopped;
    bool logDenied = false;                     // this user name may not read the server's log
    bool signInsAsked = false;
    int signIns = 0;                            // failed in the last hour
    QString signInsFrom;                        // most of them from this address
};
QString lookCommand(bool signIns);              // one small script that only reads
Look parseLook(const QString& output);

// ---- what is wrong
struct Finding {
    QString key;                                // the same as long as it is the same thing: "full|Media Server|/srv/media"
    Kind kind = Kind::DriveFull;
    QString server, thing;                      // the saved server's name; a mounted folder, a container, a service, a drive's id
    QString title;                              // "Media Drive is 92% full"
    QString past;                               // in the history: "Media Drive over 90%"
    QString text;                               // one sentence; {when}: its time, as it is said today
    QDateTime since;                            // when it began, if the server knows; else when it was found
    bool err = false;                           // red instead of yellow
    bool bad = false;                           // ... and so is the state at the top of the window
    bool urgent = false;                        // told at night too
    qint64 weight = 0;                          // grows when it gets worse: it is told again
};
// What has to be known from the looks before.
struct Memory {
    QSet<QString> running;                      // containers that ran while Packrat was watching
    QHash<QString, QDateTime> meant;            // stopped with Packrat's own Stop, and when: no alert
    QDateTime updatesSince;                     // security updates wait since then
    void note(const Look& l, const QDateTime& now);
    QJsonObject toJson() const;
    static Memory fromJson(const QJsonObject& o);
};
// open: the alerts that are open now. A drive at 90% stays one until it is under 88%, so nothing comes and goes at the edge.
QList<Finding> findings(const QString& server, const Look& l, const Memory& m, const Rules& r, const QSet<QString>& open, const QDateTime& now);
QList<Finding> driveFindings(const QString& server, const QList<smart::Disk>& now, const QList<smart::Disk>& before, const Rules& r, const QSet<QString>& open);
Finding noAnswer(const QString& server);        // the server itself
Finding noJellyfin(const QString& server);
QList<Finding> backupFindings(const QString& server, const QDateTime& last, const Rules& r, const QDateTime& now);

// ---- the book
enum class End { Open, Over, Away, Rule, Unwatched };     // Away: it was over when Packrat looked again after a break
struct Entry {
    qint64 number = 0;
    QString key;
    Kind kind = Kind::DriveFull;
    QString server, title, text;
    QDateTime began, ended;
    End end = End::Open;
    bool err = false;
};
struct Alert {
    Finding f;
    QDateTime began;
    QString source;
    bool hidden = false;                        // until it happens again
    int times = 1;                              // it came again so often, shortly after it was over
    qint64 entry = 0;                           // its line in the history
    QDateTime gone;                             // over since then, but kept for a while: it came and went too often
};
class Book {
public:
    static constexpr int kMostKept = 500;
    static constexpr int kAgain = 30 * 60;      // seconds: back within that time, it is the same one
    static constexpr int kOften = 3;            // so often: it stays open until it's quiet for that long
    static constexpr int kBreak = 10 * 60;      // seconds without a look: nobody knows when it was over

    struct Event {
        enum What { Opened, Worse } what = Opened;
        Finding f;
    };
    // Everything one source found now ("look|Media Server"): what is new and lasts long enough is opened, what isn't found
    // any more is over. What comes back is worth a notification, if its rule wants one.
    QList<Event> look(const QString& source, const QList<Finding>& found, const Rules& rules, const QDateTime& now, End how = End::Over);
    void slept();                               // the PC slept, or had no network: what wasn't long enough yet begins again
    void drop(const QString& source, End how, const QDateTime& now);     // nobody looks there any more
    void rename(const QString& from, const QString& to);                  // a server got another name
    bool hide(const QString& key, bool on = true);                        // false: it was so already
    int hidden() const;

    QList<Alert> open() const;                  // not the hidden ones; the worst first, then the newest
    const Alert* find(const QString& key) const;
    QSet<QString> keys() const;                 // hidden ones too
    QList<Finding> waiting(const QString& source) const;                  // found, but not for long enough yet
    const QList<Entry>& history() const { return m_history; }             // the newest first
    bool remove(qint64 number);
    bool clear();                               // what is over
    void add(Entry e);                          // the sample
    void addOpen(const Finding& f, const QDateTime& began, const QString& source);

    QJsonObject toJson() const;
    void fromJson(const QJsonObject& o);

private:
    struct Pending {
        QDateTime first;
        int looks = 0;
        Finding f;
        QString source;
    };
    Entry* entry(qint64 number);
    void close(Alert& a, End how, const QDateTime& at);
    void trim();
    QHash<QString, Alert> m_open;
    QHash<QString, Pending> m_pending;
    QHash<QString, QPair<qint64, int>> m_recent;           // over a moment ago: its line, and how often it came
    QHash<QString, QDateTime> m_last;                      // each source's last look
    QList<Entry> m_history;
    qint64 m_number = 0;
};

// ---- in words
QString whenText(const QDateTime& t, const QDateTime& now);        // "Today, 3:00 AM", "December 28"
QString atText(const QDateTime& t, const QDateTime& now);          // "Today at 2:14 AM"
QString endText(const Entry& e);                                   // "Not yet", "After 6 min"
QString spanText(qint64 seconds);                                  // "6 min", "3 hours", "12 days"
QString agoText(const QDateTime& t, const QDateTime& now);         // "just now", "1 minute ago"
QString textOf(const Alert& a, const QDateTime& now);              // the sentence under the title
QString wordsOf(const QString& text, const QDateTime& when, const QDateTime& now);     // {when} filled in
int watched(const Look& l);                                        // how many things one server's look is about

}  // namespace core::health
