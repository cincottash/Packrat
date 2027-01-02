// Sync Folders, the Transfer page's second tab: pairs of a folder on this PC and one on a server, and which files go where.
// A card for each pair with its folders and rules; Compare… lists what differs and runs what is chosen there; a pair can
// also run by itself while Packrat is open, and then stops and asks here when more than a little would go to the Trash.
#pragma once

#include "Page.h"
#include "Settings.h"
#include "SyncFoldersRun.h"

#include <QHash>
#include <QPointer>
#include <QTimer>
#include <QWidget>
#include <functional>
#include <memory>
#include <optional>

class CardBoard;
class ElideLabel;
class Notice;
class PairCard;
class QMenu;
class QPushButton;
class QScrollArea;
class QStackedWidget;
class SshConnection;
class SyncCompare;

class SyncFolders : public QWidget {
    Q_OBJECT
public:
    // What a pair does now.
    struct Now {
        enum Phase { Idle, Waiting, Connecting, Looking, Running } phase = Idle;
        bool paused = false;
        syncrun::Progress progress;
        double speed = 0;                   // bytes a second
        double pace = 0;                    // the same as the bar counts, for the time left
        QString problem;                    // a sentence, on its card until the next look
        bool bad = false;                   // it didn't work (red), or it only waits for the user
        bool ran = false;                   // what didn't work was the sync itself, not the look before it
        std::optional<syncrun::Report> report;   // of the last run
        bool byItself = false;              // nobody asked for the work going on
    };

    SyncFolders(Settings& s, Page* page);
    ~SyncFolders() override;

    void serversChanged();
    void addPair();                         // Add Pair…
    void editPair(const QString& id);
    fixes::Place placeFor(const SyncPair& p) const;   // where its problem is put right: the pair's window; Nowhere: it has none
    void removePair(const QString& id);     // asks; both folders stay as they are
    void store(const SyncPair& p);          // a new pair, or one with other folders
    void compare(const QStringList& ids);   // the Compare window for these pairs
    void compareAll();
    void showReport(const QString& id);

    // The work, one pair after the other. asking: the window its questions come over; without one nothing is asked.
    void look(const QString& id, QWidget* asking, std::function<void(const syncrun::Compared&)> done);
    void run(const QString& id, const syncrun::Compared& what, const QList<syncrun::Choice>& choices);
    void stop(const QString& id);
    void pause(const QString& id, bool on);
    void stopAll();
    bool busy() const { return m_task.has_value(); }
    bool running() const;                   // files are being copied

    const SyncPair* pair(const QString& id) const;
    const core::SshProfile* server(const SyncPair& p) const;
    Now now(const QString& id) const { return m_now.value(id); }
    QString problem(const SyncPair& p) const;       // why it can't be compared, before anything is tried; empty: it can
    QString whyNotAll() const;                      // why Compare All… can't be pressed; empty: it can
    int count() const { return int(m_s.syncPairs.size()); }
    QList<Page::Doing> doing() const;
    QStringList serversAtWork() const;
    QString statusText() const;             // for the window's header; empty: nothing goes on
    void applyLook();
    void resetView();
    void runDue(const QDateTime& now);      // the pairs whose time has come (a timer asks every 20 seconds)
    Settings& settings() { return m_s; }
    void showSample(int window);            // made-up pairs for a picture; 1: with the Compare window

signals:
    void changed();                         // something to save
    void stateChanged();                    // what it does, or how many pairs there are
    void serversWanted();                   // to add one
    void wanted();                          // its tab is to be seen

private:
    struct Task {
        QString id;
        bool runs = false;                  // else it looks
        QPointer<QWidget> asking;
        bool asks = false;                  // a question may come (over `asking`)
        bool byItself = false;
        bool fresh = false;                 // the line was made for it
        syncrun::Compared what;
        QList<syncrun::Choice> choices;
        std::function<void(const syncrun::Compared&)> done;
    };
    SyncPair* own(const QString& id);
    void rebuild();                         // the cards
    void show(const QString& id);           // what a card says
    QMenu* pairMenu(const QString& id, QWidget* card);   // a pair's commands
    void showBottom();
    void saveSoon() { emit changed(); }
    void add(const Task& t);
    void next();
    void work(const Task& t);
    void refused(const Task& t, const QString& why);
    void progress(const QString& id, const syncrun::Progress& g);
    void looked(const Task& t, const syncrun::Compared& c);
    void ran(const Task& t, const syncrun::Report& r);
    void ended();
    void took(const SyncPair& p, const syncrun::Compared& c);   // how it stands now
    syncrun::Job job(const SyncPair& p) const;
    void setProblem(const QString& id, const QString& text, bool bad);
    void plan(const QString& id);           // when it runs by itself next
    void runNow(const QString& id);         // the next run by itself, now
    void reportJobs();                      // what runs, waits and comes next, in the window's list of jobs

    Settings& m_s;
    Page* m_page;
    SshConnection* m_conn;
    QString m_connected;                    // the server the line goes to
    std::shared_ptr<syncrun::Control> m_control;
    std::optional<Task> m_task;
    QList<Task> m_waiting;
    QHash<QString, Now> m_now;
    QHash<QString, QDateTime> m_next;
    QHash<QString, QString> m_told;         // what a run by itself has said already
    QTimer m_clock, m_warm;
    QElapsedTimer m_since;                  // for the speed
    qint64 m_sinceBytes = 0, m_sinceSent = 0;
    bool m_sample = false;

    QStackedWidget* m_pages;
    Notice* m_notice;
    QScrollArea* m_area;
    CardBoard* m_board = nullptr;
    QHash<QString, PairCard*> m_cards;
    QWidget* m_bar;
    ElideLabel* m_summary;
    QPushButton *m_add, *m_all;
    QPointer<SyncCompare> m_compare;
};
