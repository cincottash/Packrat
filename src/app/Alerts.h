// Health and Alerts: Packrat watches the servers while it runs. Every two minutes each of them is asked one small question
// that only reads (core/Health.h), over a quiet connection of its own: it never opens a window, asks for a password or
// trusts a new key. A server that would need one of these is left alone until the user has signed in to it. Nothing is
// installed on a server or left there.
//
// Once a day its drives are asked too (core/Smart.h). What is found goes into the book of alerts, and as a notification out
// through Jobs. One for the app: Alerts::it(); only main() starts it. A page that knows of backups tells it:
//     Alerts::it()->setLastBackup("Media Server", when);        // without a time: there is none any more
#pragma once

#include "core/Health.h"
#include "core/Smart.h"
#include "core/Ssh.h"

#include <QHash>
#include <QObject>
#include <QStringList>
#include <QTimer>

#include <functional>
#include <map>
#include <memory>

class SshConnection;
struct Settings;

class Alerts : public QObject {
    Q_OBJECT
public:
    enum class Reach { NotYet, Fine, Silent, NeedsYou, Slow };     // NeedsYou: a password, or its key was never trusted
    struct Server {
        core::SshProfile p;
        bool watched = false;
        Reach reach = Reach::NotYet;
        QString why;                                               // not Fine: what went wrong
        bool looking = false;
        QDateTime looked;                                          // the last look that worked
        core::health::Look look;                                   // ... and what it was
        core::health::Memory memory;
        core::smart::Answer drives;                                // the last answer about its drives
        QDateTime drivesAt, drivesTried;
        QDateTime backup;
        int round = 0;                                             // the one that is under way, if looking
    };
    // How a server is asked. The app's own way is SSH; tests have another one.
    struct Reply {
        enum What { Answered, Silent, NeedsYou, Failed } what = Silent;      // Failed: it's there, but the question got no answer
        QString text, why;
    };
    using Then = std::function<void(const Reply&)>;
    using Reader = std::function<void(const core::SshProfile& p, const QString& command, int seconds, Then then)>;

    static Alerts* it();
    ~Alerts() override;

    void setSettings(Settings* s);                                 // which servers, which rules
    void setFile(const QString& path);                             // alerts.json in the app data folder
    void start();                                                  // only main() does
    void stop();                                                   // the app closes: saved, every connection closed
    void serversChanged();                                         // one was added, edited or removed
    void optionsChanged();                                         // Settings: the watching was turned on or off
    void setReader(Reader r) { m_reader = std::move(r); }
    void setJellyfin(std::function<void(const QString& address, std::function<void(bool)>)> f) { m_askJellyfin = std::move(f); }
    void setNetwork(std::function<bool()> f) { m_network = std::move(f); }
    void setClock(std::function<QDateTime()> f) { m_clock = std::move(f); }
    void setSaver(std::function<void()> f) { m_saver = std::move(f); }       // the settings are written
    void tick();                                                   // by itself every 15 seconds
    void forget();                                                 // tests: as at the start
    void showSample(const QDateTime& now);                         // made-up servers and drives; nothing is asked (HealthSample.cpp)
    bool isSample() const { return m_sample; }

    // ---- for the page
    bool isOn() const;
    void setOn(bool on);
    const QList<Server>& servers() const { return m_servers; }
    const Server* server(const QString& name) const;
    int watchedServers() const;
    void setWatched(const QString& server, bool on);
    void lookNow();                                                // all of them, their drives too
    void lookAgain(const QString& server);                         // something was done about it: soon, not in 2 minutes
    bool isLooking() const;
    bool hasNetwork() const;                                       // false: nothing can be said about the servers now
    QDateTime lastLook() const;
    QDateTime now() const { return m_clock ? m_clock() : QDateTime::currentDateTime(); }
    int watchedThings() const;                                     // "11": servers, drives, containers ...
    QList<core::health::Alert> open() const { return m_book.open(); }
    const core::health::Book& book() const { return m_book; }
    bool hide(const QString& key, bool on = true);
    bool removeFromHistory(qint64 number);
    void clearHistory();
    core::health::Rules rules() const;
    void setRule(core::health::Kind k, const core::health::Rule& r);
    QString ruleWhy(core::health::Kind k) const;                   // why a rule can't say anything (yet); empty: it can
    QString jellyfinAddress() const;                               // empty: not known

    void meant(const QString& server, const QStringList& containers);        // the user stops these now
    void setLastBackup(const QString& server, const QDateTime& when);

    static constexpr int kEvery = 120;                             // seconds between two looks
    static constexpr int kTick = 15;
    static constexpr int kSleep = 60;                              // so long without a tick: the PC slept
    static constexpr int kDriveHour = 3;                           // the drives' day begins at 3 AM

signals:
    void changed();
    void looked(bool all, const QString& text);                    // Look Now is done: whether every server answered, and a sentence
    void shown();                                                  // a notification was clicked: the page is wanted

private:
    explicit Alerts(QObject* parent = nullptr);
    struct Line;
    Server* find(const QString& name);
    bool usual(const core::SshProfile& p) const;                   // watched without being asked for: its sign-in needs no question
    void round(bool byHand);
    void lookAt(Server& s, bool byHand);
    void took(const QString& name, int round, const Reply& r, bool drives);
    void tookDrives(const QString& name, int round, const Reply& r);
    void lookOver(Server& s);
    void askJellyfin();
    void finish();
    bool drivesDue(const Server& s) const;
    QString jellyfinServer() const;                                // the watched server Jellyfin runs on; empty: another computer
    void feed(const QString& source, const QList<core::health::Finding>& found, core::health::End how = core::health::End::Over);
    void judgeAgain();                                             // a rule was changed
    void dropServer(const QString& name, core::health::End how);
    void tell(const core::health::Finding& f);
    void overSsh(const core::SshProfile& p, const QString& command, int seconds, Then then);
    void cutLines();                                               // every connection is given up, whatever it waits for
    static void letGo(std::unique_ptr<Line> l);
    void touch(bool save = true);
    void save();

    Settings* m_s = nullptr;
    QList<Server> m_servers;
    core::health::Book m_book;
    std::map<QString, std::unique_ptr<Line>> m_lines;              // a connection for each server
    QTimer m_timer, m_saveSoon, m_changedSoon;
    QDateTime m_lastTick, m_next;
    bool m_started = false, m_sample = false, m_hasNetwork = true, m_byHand = false, m_thisByHand = false, m_starting = false, m_inRound = false, m_unsaved = false, m_jellyfinAsked = false;
    int m_round = 0;
    QString m_file;
    QStringList m_untold;                                          // the quiet hours kept these back
    Reader m_reader;
    std::function<void(const QString&, std::function<void(bool)>)> m_askJellyfin;
    std::function<bool()> m_network;
    std::function<QDateTime()> m_clock;
    std::function<void()> m_saver;
};
