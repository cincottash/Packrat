// Everything the app is doing, of all pages together: the button in the window's header and its list, the icon beside the
// clock, and what is told when something ends. One for the app: Jobs::it(). How a page reports its work:
//
//     Jobs::Job j;
//     j.id = "backup/" + name;              // its own, and the same as long as it is the same work
//     j.page = key();                       // whose it is; a click opens this page
//     j.icon = "save"; j.title = "Backup of Media Server"; j.detail = "3 of 9 folders, 41 MB/s"; j.share = 0.31; j.left = 420;
//     j.pause = [this] { pause(); };        // only what the page can really do. Also: resume, stop, start (Start Now), again
//     j.stop = [this] { stop(); };          // (Try Again), show (instead of opening the page)
//     Jobs::it()->set(this, j);             // at the start, and at every step: as often as you like, it is shown 5 times a second at most
//     Jobs::it()->done(j.id, "9 folders, 18.2 GB", "Media Server is backed up");      // or failed(j.id, "The disk is full."), or drop(j.id)
//
// Something that waits: j.state = Jobs::State::Waiting, with the true reason in j.detail, or j.at = the time it starts by itself.
// A page with a changing number of them (torrents, channels) gives all it has at once: all(this, "torrents/", list).
// Nothing here starts, pauses or stops anything by itself: it only calls the page's functions, and none of a page that is gone.
#pragma once

#include "Fixes.h"
#include "core/JobBook.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>

#include <functional>

struct Settings;

class Jobs : public QObject {
    Q_OBJECT
public:
    using State = core::jobs::State;
    using Do = std::function<void()>;
    struct Job : core::jobs::Job {
        Do pause, resume;                      // resume counts while it is paused
        Do stop;                               // running: stops it; waiting: takes it out of the line
        Do start;                              // waiting: Start Now
        Do again;                              // failed: Try Again
        Do show;                               // else: its page, or server and place
        QString stopTip;                       // what stopping means, where "Stop" doesn't say it: "Stop. The next run carries on."
    };

    static Jobs* it();

    // ---- for the pages
    void set(QObject* page, const Job& job);
    // How it ended. headline: what a notification says in bold ("Bonanza, Season 2 has arrived"); without one it is made of the title.
    void done(const QString& id, const QString& detail = {}, const QString& headline = {});
    // One that can be put right somewhere (Fixes.h): its row and its notification open that place, the one given or the one the
    // sentence has. Else they open the page, as ever.
    void failed(const QString& id, const QString& sentence, const QString& headline = {}, const fixes::Place& place = {});
    void drop(const QString& id);              // stopped by the user, or not worth a word
    // All jobs whose id begins with group, as they are now: those of them that aren't in the list any more are dropped.
    void all(QObject* page, const QString& group, const QList<Job>& now);
    // Files that need a look before anything can go on with them ("3 files have no match"). Told only while the window isn't in front.
    // show: what a click on it does, if that isn't to open the page.
    void look(const QString& page, const QString& headline, const QString& text, Do show = {});
    // Something began without anybody there: "Bonanza S04E01 is being downloaded". Told like what is done, however short it took.
    void begun(const QString& page, const QString& headline, const QString& text);
    // Health and Alerts (Alerts.h): the same way out, with the same quiet hours. urgent: also in these. show: a click on it.
    void alert(const QString& headline, const QString& text, bool urgent, Do show);

    // ---- for the window
    const core::jobs::Book& book() const { return m_book; }
    core::jobs::Overall overall() const;
    enum Action { Pause, Resume, Stop, Start, Again, Show };
    bool can(qint64 number, Action a) const;
    void run(qint64 number, Action a);         // what the page gave for it; nothing if the page is gone
    QString stopTip(qint64 number) const;
    fixes::Place placeOf(qint64 number) const;  // where a failed one is put right
    // Everything that runs and can be paused. What came of it, as a sentence: also what goes on because it can't be.
    QString pauseAll(bool onlyWhatGoesOn = false);
    QString resumeAll();
    bool canPauseAny() const;
    bool canResumeAny() const;
    void dismiss(qint64 number);               // out of the list: one that failed or is done
    void clearDone();
    void seen();                               // the list was looked at
    bool isSeen(qint64 number) const;

    // What has ended is kept in this file (jobs.json in the app data folder). Without one, only until the app ends.
    void setFile(const QString& path);
    QString file() const { return m_file; }
    void save();                               // now, if something changed
    void setSettings(const Settings* s) { m_s = s; }   // what is told
    void setInFront(std::function<bool()> f) { m_inFront = std::move(f); }
    void setClock(std::function<QDateTime()> f) { m_clock = std::move(f); }   // tests
    QDateTime now() const { return m_clock ? m_clock() : QDateTime::currentDateTime(); }
    void forget();                             // tests: as at the start

    static constexpr int kEvery = 200;         // ms between two changed()

signals:
    void changed();                            // something is different: at most every kEvery ms
    void wanted(const QString& page, const QString& server, const QString& place);   // a job is to be seen: its page, and where
    void listWanted();                         // the list itself (a notification about several)
    void windowWanted();                       // a notification was clicked: the window comes to the front first
    void optionsChanged();                     // Settings > Notifications

private:
    explicit Jobs(QObject* parent = nullptr);
    struct Hands {
        QPointer<QObject> page;
        Job job;                               // its functions
        fixes::Place place;                    // given when it failed
    };
    const Hands* hands(const core::jobs::Job& j) const;
    fixes::Place placeOf(const core::jobs::Job& j) const;
    void touch(bool ended = false);
    void end(const QString& id, State how, const QString& detail, const QString& headline);
    void tell(core::jobs::Kind kind, const core::jobs::Job& job, const QString& headline, Do show = {});
    void sayNow();
    struct Said {
        core::jobs::Kind kind;
        core::jobs::Job job;
        QString headline;
        Do show;                               // instead of the job's page
    };

    core::jobs::Book m_book;
    QHash<QString, Hands> m_hands;             // by the job's id
    QTimer m_tick, m_saveSoon, m_saySoon;
    bool m_due = false;
    QString m_file;
    bool m_unsaved = false;
    const Settings* m_s = nullptr;
    std::function<bool()> m_inFront;
    std::function<QDateTime()> m_clock;
    QList<Said> m_said;                        // several that end at once are told in one notification
    // What a job failed with the last time. The same again (every 15 minutes, while a server is off) isn't told again, and
    // stays seen if it was.
    struct Before {
        QString sentence;
        bool seen = false;
        bool quiet = false;                    // it wasn't told: it was in the quiet hours
    };
    QHash<QString, Before> m_before;
};
