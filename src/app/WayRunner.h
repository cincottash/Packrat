// Does what core::way says: watches the staging folder, has the Staging page make the names, sends one file after the other
// (WaySender), asks Jellyfin (WayJellyfin), tells the list of jobs, and keeps where every file is in way.json in the app data
// folder. As long as every step is by hand and nothing is on its way, it does nothing at all.
#pragma once

#include "TransferPage.h"
#include "WayJellyfin.h"
#include "WaySender.h"
#include "core/Staging.h"
#include "core/Way.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QFileSystemWatcher>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <atomic>
#include <functional>
#include <memory>

class StagingPage;
class TorrentsPage;
class JellyfinClient;
struct Settings;

class WayRunner : public QObject {
    Q_OBJECT
public:
    WayRunner(Settings& s, StagingPage* page);
    ~WayRunner() override;
    void setPages(TransferPage* transfer, TorrentsPage* torrents, JellyfinClient* jellyfin);

    const core::way::Book& book() const { return m_book; }
    core::way::World world() const;
    QDateTime now() const { return m_clock ? m_clock() : QDateTime::currentDateTime(); }
    TransferPage::Goal goal() const;                 // where the next file is sent
    TransferPage::Goal goalOf(const core::way::File& f) const;   // where this one is
    QStringList waitingForTarget() const;            // the files that wait for one
    void chooseTargets(const QStringList& keys, QWidget* over);  // "Where Should These Go?" for the shows and films of these
    QString folder() const;                          // the staging folder
    bool folderAway() const { return m_away; }       // it couldn't be read the last time
    bool isLooking() const { return m_looking; }
    bool takesIn() const { return m_book.byItself(core::way::Downloaded); }

    // ---- clicks
    void open();                                     // the tab was opened: what lies in the folder now was there before
    void refresh();                                  // Refresh: new files are taken in
    void setByItself(int step, bool on);
    QString whyNot(int step) const;                  // why a step can't go by itself, as a sentence; empty: it can
    void setExplained(int step);
    void setHours(const QString& hours);
    void setPaused(bool on);
    void ask(const QStringList& keys);               // the next step of these, now
    void scanLibrary();                              // all that wait for Jellyfin
    void signedIn();                                 // to the server: what waited for it goes on
    void leaveOut(const QStringList& keys);
    void putBack(const QStringList& keys);
    QString pathOf(const core::way::File& f) const;  // of the download
    bool jellyfinKnown() const { return m_jelly->known(); }
    QString jellyfinPage(const QString& item) const { return m_jelly->pageOf(item); }
    QStringList rowPaths(const QStringList& keys) const;   // ... as the Staging page lists them

    std::optional<Page::Unfinished> unfinished() const;
    void stopForQuit();
    void save();                                     // now

    // ---- tests, pictures
    void setClock(std::function<QDateTime()> f) { m_clock = std::move(f); }
    void showSample(const core::way::Book& b, const QString& server);   // a made-up way, and nothing is done
    bool isSample() const { return m_sample; }
    void step();                                     // what is to be done now (a timer asks every few seconds)

signals:
    void changed();                                  // at most a few times a second

private:
    struct Listing {
        QString folder;
        bool ok = false;
        QList<core::StagedName> files;
        QSet<QString> gaps, held;                    // by StagedName::name
        qint64 took = 0;
    };
    void lookSoon(int ms, bool takeNew);
    void look();
    void looked(const QList<Listing>& all, bool takeNew);
    QString itemKey(const core::way::File& f) const;   // the same for all files of a show in a source folder
    QString noTarget(const core::way::File& f) const;   // why it isn't known where it goes
    bool apply(bool takeNew);                        // the last listing with what the torrent programs say now
    void watch();                                    // when to look again
    void soon(int ms = 50);
    void matchSoon() { m_match.start(); }
    void takeMatches();
    void namesDone();
    void sent(const QString& key, const WaySender::End& e);
    void askJellyfin(const core::way::Todo& t);
    void touch();                                    // something changed: saved, shown and told
    void tell();                                     // the jobs, and what needs a look
    WayJellyfin::Wanted wanted(const QString& key) const;
    bool inUse() const;

    Settings& m_s;
    StagingPage* m_page;
    QPointer<TransferPage> m_transfer;
    QPointer<TorrentsPage> m_torrents;
    WayJellyfin* m_jelly;
    WaySender* m_sender;
    core::way::Book m_book;
    QString m_file;
    std::function<QDateTime()> m_clock;
    bool m_sample = false, m_keepsOld = false;
    QString m_sampleServer;

    QTimer m_tick, m_soon, m_match, m_save, m_show, m_look;
    QFileSystemWatcher m_watcher;
    QList<Listing> m_last;                           // one of each staging folder that is there
    bool m_looking = false, m_lookAgain = false, m_takeNew = false, m_takeNext = false, m_away = false, m_halves = false;
    std::shared_ptr<std::atomic_bool> m_stop;
    QElapsedTimer m_readAt;                          // the Staging page was asked to read its folder again

    QStringList m_naming;                            // these get their names now
    bool m_oneByOne = false;                         // all of them at once didn't go
    QString m_nameHold;
    QDateTime m_nameNext;
    bool m_asking = false;
    QString m_seeWhy;                                // the last question to Jellyfin didn't work
    QDateTime m_seeNext;
    QSet<QString> m_out;                             // un-ticked on the Files tab, as last seen
    QSet<QString> m_looks;                           // need a look, and it was said
    QHash<QString, QString> m_jobs;                  // under way -> their titles: said when they have arrived
};
