// The Transfer page (Library > Transfer): send a folder (the Ready folder, by default) to the server's media folder,
// with rsync (through WSL on Windows; as when it's run by hand) or with the app's own SFTP, with Preview (a dry run), progress,
// and Stop. Sent files can be taken out of the Ready folder (they're hard links: the downloads stay).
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
class QRadioButton;
class QScrollArea;
class QSortFilterProxyModel;
class QStandardItem;
class QStandardItemModel;
class Cards;
class ListTable;
class PathField;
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

    QString source() const;                 // the folder sent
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

    // The same server and folder, method and options for whoever sends some files of the Ready folder by itself (WaySender).
    struct Goal {
        QString problem;                    // why nothing can be sent there, as this page says it
        bool folder = false;                // of this computer, or a mounted one
        QString root;                       // where the files go
        QString name;                       // "Media Server", or the folder
        core::SshProfile server;
        bool rsync = false, takeOut = false;
        QString placeOf(const QString& relative) const;   // as SentFiles keeps it
    };
    Goal goal() const;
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
    enum class At { Page, From, Server, Folder };   // where the reason belongs: at the button, or right under a field
    QString problem(bool complete, At* at = nullptr) const;   // why nothing can be sent now; complete: also what takes a look at the disks
    QString goalProblem(bool complete, const QString& from, const QString& to, const QStringList& files, At* at = nullptr) const;   // the server's and the folders' part of it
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
    QString trashName() const;              // "the server's Trash", "the Recycle Bin"
    QString takenTip() const;
    static QString namesTaken(int n, bool before = false);
    void findRoute(bool dryRun);
    void startSftp();
    void onRsyncOutput();
    void markSent(const QString& relative);
    void fileMenu(const QPoint& pos);       // the file list's right-click menu
    void showSummary();                     // "3 files, 1.2 GB, in D:\…"
    void done(bool ok, const QString& message, bool dryRun);
    bool takesOut() const;                  // Take Sent Files Out is ticked
    void keepSent(const QString& from);     // remembers what has arrived, and takes away the folders this has emptied
    void saySpeed(qint64 done, double speed, qint64 left);   // the line under the progress bar; left: seconds, -1: not known
    void reportJob(qint64 left = -1);       // the run, in the window's list of jobs
    QString jobId() const { return QStringLiteral("transfer/") + (m_runFrom + QLatin1Char('>') + m_runTo).left(300); }
    void idle();                            // PROGRESS speaks of no transfer any more
    const core::SshProfile* server() const;
    bool withRsync() const;
    QString readyFolder() const;            // the Staging page's
    QString usualOnServer() const;          // the folder on the server while none is typed
    static QString usualFor(const QList<core::MediaFolder>& folders, const QStringList& tops);
    QString placeOf(const QString& relative) const;   // where a file goes, as SentFiles keeps it
    QString placeName() const;              // "/srv/media on Media Server"
    QString landsText(bool going = false) const;              // "Films land in /srv/media/Movies, shows in /srv/media/TV."
    QStringList tops(bool going = false) const;               // the folders at the top of what is in the list
    QRect fieldAt(const QWidget* field, const QWidget* button) const;   // a folder's field with its name and its button
    bool overSendTo(const QPoint& at) const;
    void markKnown(bool onlyWaiting = false);                       // the files that went there before
    void markHalves();                      // ... and those that are still being downloaded: they are never sent
    QString halfStatus(int row, bool own, QString* why);
    QStringList halves() const;
    int waiting() const;                    // how many files aren't known to be there
    QString target() const;                 // the folder sent to, on the server or here
    void saveSettingsSoon();
    // The files' rows, by their place in the model (the folder's order), whatever order the list shows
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
    QString m_runFrom, m_runTo;             // the running transfer's folders, whatever is chosen meanwhile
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
    QStringList m_tops;                     // the folders at the top of the folder sent, with what is left out of the list
    QStackedWidget* m_progressPages = nullptr;   // nothing is sent, or how far it is
    QLabel* m_idleTitle = nullptr;
    QLabel* m_idleLine = nullptr;
    QSet<QString> m_whole;                  // files that aren't half (path, size, time): not looked at again
    QStringList m_halves;                   // of the running transfer: the files that aren't complete
    QSet<QString> m_again;                  // of the running transfer: the files that are written once more
    QStringList m_only;                     // ... then rsync is only for these; empty: it looks at all of them
    qint64 m_goal = 0;                      // ... and how much it sends altogether
    QString m_fromBad;                      // what is wrong with it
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
    PathField* m_from = nullptr;
    QPushButton* m_fromBrowse = nullptr;
    QFrame* m_filesCard = nullptr;
    QRadioButton* m_toServer = nullptr;
    QRadioButton* m_toFolder = nullptr;
    QComboBox* m_serverCombo = nullptr;
    QPushButton* m_addServer = nullptr;     // instead of it while there is none
    PathField* m_onServer = nullptr;     // the folder on the server
    QLineEdit* m_to = nullptr;           // the folder on this computer, or a mounted one
    QLabel *m_fromLine = nullptr, *m_serverLine = nullptr, *m_folderLine = nullptr;   // red, right under their fields
    QLabel *m_serverLands = nullptr, *m_folderLands = nullptr;
    QLabel* m_onServerName = nullptr;
    QList<QWidget*> m_fields;               // greyed while files are being sent
    QWidget *m_serverPart = nullptr, *m_folderPart = nullptr;
    QPushButton* m_toBrowse = nullptr;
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
