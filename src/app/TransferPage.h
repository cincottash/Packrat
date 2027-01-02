// The Transfer page (Library > Transfer): send a folder (the source folder, by default) to the server's media folder,
// with rsync (through WSL on Windows; as when it's run by hand) or with the app's own SFTP, with Preview (a dry run), progress,
// and Stop. Sent files can be taken out of the source folder (they're hard links: the downloads stay).
// Its second tab, Sync Folders, keeps pairs of folders the same (SyncFolders).
#pragma once

#include "GoSource.h"
#include "Page.h"
#include "Settings.h"
#include "core/Rsync.h"
#include "core/Ssh.h"

#include <QElapsedTimer>
#include <QProcess>
#include <QSet>
#include <QTimer>
#include <atomic>
#include <functional>
#include <memory>

class QCheckBox;
class QComboBox;
class QLabel;
class QStackedWidget;
class QLineEdit;
class ActivityLog;
class QFrame;
class QProgressBar;
class QPushButton;
class QScrollArea;
class QSortFilterProxyModel;
class QStandardItem;
class QStandardItemModel;
class Cards;
class ListTable;
class FlowView;
class SshConnection;
class SyncFolders;
class QTabBar;
class Tools;
namespace pagetable { class EmptyText; }

class TransferPage : public Page, public GoSource {
    Q_OBJECT
public:
    void setTools(Tools* t) { m_tools = t; }                  // ffmpeg's ffprobe, for Media Info…
    explicit TransferPage(Settings& s, QWidget* parent = nullptr);
    ~TransferPage() override;

    QString key() const override { return QStringLiteral("transfer"); }
    bool leadTo(const fixes::Place& p) override;              // (FixPlaces.cpp)
    QString serverInUse() const override;
    QStringList serversAtWork() const override;
    QString title() const override { return QStringLiteral("Transfer"); }
    QMenu* toolsMenu() override { return m_menu; }
    void goEntries(QList<GoEntry>& to) const override;        // Go to Anything (GoSources.cpp)
    QString badge() const override;
    QString statusText() const override;
    QString statusTone() const override;
    void setActivityShown(bool shown) override;
    bool activityShown() const override;
    void resetView() override;
    void unitsChanged() override;
    void applyLook() override;
    void selectAll() override;
    std::optional<Unfinished> unfinished() override;
    void stopForQuit() override;
    void saveState() override;
    QList<Doing> doing() const override;
    void log(const QString& text, bool detailed = false) override;

    QStringList sources() const;            // the source folders, whose files are sent
    FlowView* flow() const { return m_flow; }   // the card Folders
    void serversChanged();                  // the Files page's servers changed
    void listFiles();                       // Refresh: the folder is read again, files left out are listed again too
    void look();                            // the same by itself: what is there already keeps its status
    void sendAgain();                       // the chosen files are written once more by the next run, also over what is there
    void dropped(const QPoint& at, const QStringList& paths);   // files or a folder let go over the page
    void start(bool dryRun, bool ask = true);
    void stop();
    void leaveOutSelected();                // Remove from the List: the chosen files aren't sent (until Refresh)
    bool running() const { return m_running; }
    enum Tab { SendFiles, SyncTab };
    void showTab(int tab);
    SyncFolders* sync() const { return m_sync; }
    static bool wslAvailable();

    // Where the files of a source folder go, with the method and the options, for whoever sends some of them by itself (WaySender).
    struct Goal {
        QString problem;                    // why nothing can be sent there, as this page says it
        bool folder = false;                // of this computer, or a mounted one
        QString root;                       // where the files go
        QString name;                       // "Media Server", or the folder
        core::SshProfile server;
        bool rsync = false, takeOut = false;
        core::links::Target to;
        QString placeOf(const QString& relative) const;   // as SentFiles keeps it
    };
    Goal goal(const core::links::Source& from, const core::links::Target& to) const;
    static core::rsync::Options toServer(const core::SshProfile& p, const QString& host, const QString& folder);   // the start of an rsync run
    // Files are sent from somewhere else in the app: why this page has to wait; empty: it doesn't.
    void setOther(std::function<QString()> why) { m_other = std::move(why); }

signals:
    void finished(bool ok);                 // a run (or a preview) ended (tests)
    void goalChanged();                     // another server, folder or method was chosen
    void serversWanted();                   // to add one

protected:
    bool eventFilter(QObject* watched, QEvent* e) override;
    void showEvent(QShowEvent* e) override;

private:
    QWidget* buildLeft();
    QWidget* buildRight();
    QWidget* buildBottom();
    void buildMenu();
    void updateButtons();
    QString problem(bool complete) const;   // why nothing can be sent now; complete: also what takes a look at the disks
    QString goalProblem(bool complete, const QString& from, const core::links::Target& to, const QStringList& files) const;   // the server's and the folders' part of it
    static QString methodProblem(bool rsync);
    std::function<QString()> m_other;
    void read(bool quiet);
    QString methodNote() const;             // under Method
    // rsync runs once or more: what isn't there yet (what is there stays, whatever it is); then the files of Send Again;
    // then, without sending anything, a look at what the ones it left alone are.
    enum class Pass { Preview, New, Again, Look };
    void startRsync(bool dryRun, const QString& host);
    void runRsync(Pass pass);
    void passDone();                        // it went well: the next one, or the end
    QStringList leftAlone() const;          // the files rsync hasn't named
    void sortOut(bool seen);                // ... and what is there under their names
    void putReplacedAway();                 // what Send Again replaced in a folder: to the Recycle Bin
    static QString trashName(bool server);  // "the server's Trash", "the Recycle Bin"
    static QString takenTip(bool server);
    static QString namesTaken(int n, bool before = false);
    void findRoute(bool dryRun);
    void startSftp();
    void onRsyncOutput();
    void markSent(const QString& relative);
    void fileMenu(const QPoint& pos);       // the file list's right-click menu
    void showSummary();                     // "3 files, 1.2 GB, in D:\…"
    void done(bool ok, const QString& message, bool dryRun);   // a part of the run is over
    void finish();                          // all of it
    bool takesOut() const;                  // Take Sent Files Out is ticked
    void keepSent();                        // remembers what has arrived, and takes away the folders this has emptied
    void saySpeed(qint64 done, double speed, qint64 left);   // the line under the progress bar; left: seconds, -1: not known
    void reportJob(qint64 left = -1);       // the run, in the window's list of jobs
    void idle();                            // PROGRESS speaks of no transfer any more
    bool withRsync() const;
    bool rsyncFor(const core::links::Target& t) const;
    QString placeName() const;              // "/srv/media on Media Server": of the part that is sent now

    // The files' rows, by their place in the model (the folders' order), whatever order the list shows.
    struct Row {
        QString source, rel;                // the source folder, and the file in it
        QString full, item;                 // "TV/Bonanza (1959)/Season 01/...", and what goes to one place together
        int choices = 0;                    // how many target folders take it
        std::optional<core::links::Target> to;   // the only one, or the chosen one
        QString name, place;                // what it is called there, and as SentFiles keeps it
        int leg = -1;                       // the part of the run that sends it
    };
    // A part of a run: one source folder's files to one target folder. Kept as it was when the run began, whatever is linked
    // meanwhile.
    struct Leg {
        QString source;                     // the source folder
        QString from;                       // ... or the folder Movies in it, for a target that only holds films
        core::links::Target to;
        core::SshProfile server;
        bool whole = false;                 // everything in it goes there
        qint64 size = 0;
    };
    struct Sum {
        bool ok = true, stopped = false, unseen = false;
        int sent = 0, there = 0, failed = 0, taken = 0, all = 0, unknown = 0;
        QStringList messages;
    };
    void linksChanged();
    void findTargets();
    void colorTargets();
    void targetChoices(QMenu* menu, const QList<int>& rows);
    void setTarget(const QList<int>& rows, const core::links::Target& t);
    bool askTargets(bool dryRun, const QString& note, bool* asked);
    QList<Leg> makeLegs();
    void startLeg();
    const Leg& leg() const { return m_legs.at(m_at); }
    bool inLeg(int row) const { return m_rows.at(row).leg == m_at; }
    static QString legText(const Leg& l);
    QString landsText(const Leg& l) const;
    QString placeOf(int row) const { return m_rows.at(row).place; }
    bool onServer(int row) const;
    QString fileOf(int row) const;
    qint64 sizeOf(int row) const;
    void markKnown(bool onlyWaiting = false);                       // the files that went there before
    void markHalves();                      // ... and those that are still being downloaded: they are never sent
    QString halfStatus(int row, bool own, QString* why);
    QStringList halves() const;
    int waiting() const;                    // how many files aren't known to be there
    void saveSettingsSoon();
    void setStatus(int row, const QString& text, const QString& tip = {});
    QString statusOf(int row) const;
    QString pathOf(int row) const;
    void updateEmptyText();

    void nameTabs();                        // "Sync Folders 3"

    Settings& m_s;
    QTabBar* m_tabs = nullptr;
    QStackedWidget* m_stack = nullptr;
    SyncFolders* m_sync = nullptr;
    Cards* m_cards = nullptr;
    QMenu* m_menu = nullptr;
    QProcess* m_proc = nullptr;
    SshConnection* m_conn = nullptr;
    std::shared_ptr<std::atomic_bool> m_stop;
    bool m_running = false;
    bool m_dryRun = false;
    bool m_takesOut = false;                // the running transfer takes the sent files out of the folder
    core::links::Links m_links;             // in use now
    QList<Row> m_rows;
    QList<Leg> m_legs;                      // the running transfer's parts, whatever is linked meanwhile
    int m_at = 0;                           // ... and the one that is sent now
    Sum m_sum;
    QString m_jobId;
    QStringList m_legFiles;                 // its files, by their names there
    QSet<QString> m_sentAlready;            // files that had arrived before this run
    bool m_unreached = false;               // the server of this part didn't answer, or didn't let it in
    qint64 m_base = 0, m_legMoved = 0;      // the sizes of the parts that are done; m_moved when this one began
    QStringList m_named;                    // what rsync has named: the files it sends
    bool m_rsyncNow = false;                // this run goes by rsync, not by the built-in copy
    Pass m_pass = Pass::New;
    QString m_host, m_replacedAs;
    qint64 m_passed = 0;                    // sent by the passes before this one
    QSet<QString> m_taken, m_otherDate, m_unseen;   // left alone: another file has the name; it only has another date; not known
    int m_replaced = 0;                     // files that went to the Trash or the Recycle Bin for Send Again
    QStringList m_keptBeside;               // ... and those that couldn't: they lie beside the new one
    qint64 m_sent = 0, m_moved = 0;         // of the running transfer: done, and really sent by it
    QElapsedTimer m_clock;
    QStackedWidget* m_progressPages = nullptr;   // nothing is sent, or how far it is
    QLabel* m_idleTitle = nullptr;
    QLabel* m_idleLine = nullptr;
    QSet<QString> m_whole;                  // files that aren't half (path, size, time): not looked at again
    QSet<QString> m_again;                  // of the running transfer: the files that are written once more
    QStringList m_only;                     // ... then rsync is only for these; empty: it looks at all of them
    qint64 m_goal = 0;                      // ... and how much it sends altogether
    int m_kept = 0;                         // files that were there already: they stay in the folder
    QByteArray m_buf;
    QStringList m_errors;
    QStringList m_wouldSend;
    QSet<QString> m_wereTaken;                                 // before this run: another file had their names there
    QSet<QString> m_told;                                      // what rsync said something about, there already or not
    QStringList m_leftOut;                  // taken out of the list: rsync leaves them out too
    qint64 m_total = 0;
    QString m_sending;                      // the file on its way, and how fast it all goes (doing())
    double m_speed = 0;

    QScrollArea* m_leftScroll = nullptr;
    FlowView* m_flow = nullptr;
    QFrame* m_foldersCard = nullptr;
    QFrame* m_filesCard = nullptr;
    QList<QWidget*> m_fields;               // greyed while files are being sent
    QComboBox* m_method = nullptr;
    QCheckBox* m_remove = nullptr;
    QLabel* m_methodNote = nullptr;
    ListTable* m_files = nullptr;
    QStandardItemModel* m_fileModel = nullptr;
    QSortFilterProxyModel* m_fileSort = nullptr;
    pagetable::EmptyText* m_emptyText = nullptr;
    QLabel* m_summary = nullptr;
    QLabel* m_current = nullptr;
    QProgressBar* m_bar = nullptr;
    QLabel* m_stats = nullptr;
    ActivityLog* m_log = nullptr;
    QPushButton* m_refreshBtn = nullptr;
    QPushButton* m_previewBtn = nullptr;
    QPushButton* m_startBtn = nullptr;
    QPushButton* m_stopBtn = nullptr;
    QLabel* m_note = nullptr;
    QTimer m_saveTimer;
    Tools* m_tools = nullptr;
};
