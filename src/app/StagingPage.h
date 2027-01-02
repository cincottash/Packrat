// The Staging page (Library > Staging): the videos in qBittorrent's download folder, what each one is (read from its
// name, matched on IMDb), and the name Jellyfin's standard naming gives it. "Add to Source Folder" makes those names
// in a separate source folder (hard links where possible, else copies); the downloaded files are never changed, so they
// can go on seeding. What gets another name later (another match, another way of naming) is renamed there, never made a
// second time. Every run can be undone.
#pragma once

#include "GoSource.h"
#include "Page.h"
#include "Player.h"
#include "Settings.h"
#include "core/Staging.h"
#include "core/Way.h"

#include <QAbstractTableModel>
#include <QColor>
#include <QElapsedTimer>
#include <QHash>
#include <QSet>
#include <QJsonObject>
#include <QSortFilterProxyModel>
#include <QTimer>
#include <atomic>
#include <memory>

class QCheckBox;
class QComboBox;
class QFrame;
class QLabel;
class FlowView;
class QLineEdit;
class QNetworkAccessManager;
class ActivityLog;
class QProgressBar;
class QPushButton;
class QScrollArea;
class QTableView;
class QVBoxLayout;
class Cards;
class ListTable;
class QStackedWidget;
class QTabBar;
class Tools;
class WayRunner;
class WayView;
namespace pagetable { class EmptyText; }

struct StagingRow {
    enum Source { NoMatch, FromImdb, FromName, ByHand };
    // Rename: it is in the source folder under the name it had before. Subtitles: the video is there, some of its subtitles
    // aren't. Failed: the last run couldn't make it. Sent: it went to the server and isn't in the source folder any more.
    // Half: it is still being downloaded, or a part of it is missing: it can't be added.
    // NoSource: no source folder takes it.
    enum State { NeedsMatch, Ready, AlreadyThere, Clash, LeftOut, Rename, Subtitles, Failed, Sent, Half, NoSource };
    core::StagedFile file;
    core::MediaMatch match;
    Source source = NoMatch;
    bool included = true;
    QString from;             // the staging folder it lies in
    QString full;             // "Movies/Charade (1963)/Charade (1963).mkv" (empty: can't be named yet)
    QString root;             // the source folder it goes to (empty: none takes it)
    QString target;           // inside that one
    State state = NeedsMatch;
    QString before;           // the file made from it earlier under another name (absolute)
    QString why;              // Failed: the reason; Sent: when
    bool cutOff = false;      // Half: nothing downloads the rest of it now
    core::way::Sureness sure; // is it certain what this is? (On the Way to Jellyfin goes on by itself only then)
    bool toAdd() const { return state == Ready || state == Rename || state == Subtitles || state == Failed; }
};

class StagingModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column { File, Match, NewName, State, ColumnCount };
    enum Role { SortRole = Qt::UserRole + 1, StateRole };
    using QAbstractTableModel::QAbstractTableModel;
    void setRows(const QList<StagingRow>& rows);
    QList<StagingRow>& rows() { return m_rows; }
    const StagingRow* at(int row) const { return row >= 0 && row < m_rows.size() ? &m_rows.at(row) : nullptr; }
    void changed();                        // the rows' targets or states changed
    void setColors(const QColor& ok, const QColor& err, const QColor& muted, const QColor& warn);

    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    bool setData(const QModelIndex& index, const QVariant& value, int role) override;
    QVariant headerData(int section, Qt::Orientation o, int role) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;

signals:
    void includedChanged();

private:
    QList<StagingRow> m_rows;
    QColor m_ok, m_err, m_muted, m_warn;
};

class StagingFilter : public QSortFilterProxyModel {
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;
    void setShow(const QString& show);     // all, needs, ready, done, clash, sent, out
    void setText(const QString& text);

protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override;

private:
    void refilter();
    QString m_show = QStringLiteral("all");
    QString m_text;
};

class StagingPage : public Page, public GoSource {
    Q_OBJECT
public:
    void setTools(Tools* t) { m_tools = t; }                  // ffmpeg's ffprobe, for Media Info…
    explicit StagingPage(Settings& s, QWidget* parent = nullptr);
    ~StagingPage() override;

    QString key() const override { return QStringLiteral("staging"); }
    bool leadTo(const fixes::Place& p) override;              // (FixPlaces.cpp)
    QString title() const override { return QStringLiteral("Staging"); }
    void setPlayer(Player* p) override { m_player = p; }
    void play(const QString& path);                       // a video of the list: here, or in VLC (Settings > Playing)
    QMenu* toolsMenu() override { return m_menu; }
    void goEntries(QList<GoEntry>& to) const override;        // Go to Anything (GoSources.cpp)
    QString badge() const override;
    QString statusText() const override;
    QString statusTone() const override;
    void applyLook() override;
    void setActivityShown(bool shown) override;
    bool activityShown() const override;
    void resetView() override;
    void unitsChanged() override;
    void focusSearch() override;
    void selectAll() override;
    std::optional<Unfinished> unfinished() override;
    void stopForQuit() override;
    void saveState() override;
    QList<Doing> doing() const override;
    QStringList serversAtWork() const override;
    void log(const QString& text, bool detailed = false) override;

    const core::links::Links& links() const { return m_links; }   // staging, source and target folders (FolderFlow::of)
    QString stagingNames() const;                         // as a sentence says them: the folder, or "2 staging folders"
    QString sourceNames() const;                          // the same for the source folders
    QString sourceShown() const;                          // the one of the file that is selected, else the first
    QString stagingFolder() const;                        // the first one that is there
    QStringList stagingFolders() const { return m_links.staging; }
    bool anyStaging() const;
    FlowView* flow() const { return m_flow; }             // the card Folders
    // Read this folder (Torrents' Open in Staging); mark: the file or folder in it whose videos are then selected and in view.
    // Only these are ticked then: the others are set aside until Refresh, or until these are added.
    void showFolder(const QString& folder, const QString& mark = QString());
    void dropped(const QPoint& at, const QStringList& paths);   // files or folders let go over the page
    void takeIn(const QStringList& files, bool ask = true);     // copies them into the staging folder; they themselves stay
    void refresh();                                       // read the folder again (on a worker thread)
    bool busy() const { return m_scanning || m_working; }
    void addToReady(bool ask = true, const QList<int>& only = {});   // only: these rows (else all that are to be added)
    void undoLast(bool ask = true);
    void takeOut(const QList<int>& sourceRows);           // their files leave the source folder; the downloads stay
    void useAutomaticMatch(const QList<int>& sourceRows); // what was chosen by hand is forgotten
    void setMatchForTests(int row, const core::MediaMatch& m, bool wholeShow);
    void setImdbFolderForTests(const QString& dir) { m_imdbDir = dir; }
    StagingModel* model() const { return m_model; }

    // ---- The second tab, On the Way to Jellyfin, and what it needs of this page
    enum Tab { FilesTab, WayTab };
    void showTab(int tab);
    void showMediaInfo();                                    // of the video that is chosen
    bool onWay() const;
    WayRunner* way() const { return m_way; }
    WayView* wayView() const { return m_wayView; }
    void readAgain() { if (!busy()) read(true); }
    QStringList readyNames(const StagingRow& r) const;    // of the video and its subtitles, in the source folder, with "/"
    bool isAside(const QString& path) const { return m_aside.contains(path); }
    void setLeftOut(const QStringList& paths, bool out);
    // Adds these like Add to Source Folder, without a question, a bubble or a job of its own; readyDone() when it is over. Why
    // nothing began; empty and not busy(): there was nothing to do.
    QString addForWay(const QStringList& paths);
    void chooseMatchFor(const QStringList& paths) { chooseMatch(rowsOf(paths)); }
    static void showFile(const QString& path);            // its folder, with the file chosen in it
    QString folderTrouble() const;                        // why the source folders of what is to be added can't be used; empty: they can
    QString rootTrouble(const QString& root) const;

    // qBittorrent's download folders on this computer, read from its settings file (never written): the default
    // one first, then the others it remembers. Empty if qBittorrent isn't set up here.
    static QStringList qbittorrentFolders();

signals:
    void refreshed();                                     // a scan (and its matching) finished
    void readyDone();                                     // an Add to Source Folder run finished
    void readyChanged();                                  // what is in the source folder changed, or it is another folder now
    void pageWanted(const QString& key);                  // the next step: "transfer"
    void serversWanted();                                 // to add one

protected:
    bool eventFilter(QObject* watched, QEvent* e) override;
    void showEvent(QShowEvent* e) override;

private:
    QFrame* makeCard(const QString& title, QVBoxLayout** body);
    void setCardOpen(const QString& name, bool open, bool save = true);
    QWidget* buildLeft();
    QWidget* buildRight();
    QWidget* buildBottom();
    void buildMenu();

    void read(bool quiet);
    void onScanned(int generation, const QList<StagingRow>& rows);
    void selectMarked();
    void goToRow(const QString& path);                    // this video, chosen and in view
    QString m_mark;                                       // what showFolder() was asked to select
    void tickAside();                                     // the ones set aside are ticked again
    QSet<QString> m_aside;                                // un-ticked while one torrent is looked at, not left out by hand
    enum class Taker { Nothing, Folders, Files };
    Taker takerAt(const QPoint& at) const;                // what is at this place for something dropped
    void useFolder(const QString& clean);                 // as a staging folder
    void linksChanged();
    QStringList rootsToAdd() const;
    static QString namesOf(const QStringList& folders);
    void takenIn(const core::ReadyResult& res, int files);
    void reportJob(double share, const QString& file);   // the files being copied or added, in the window's list of jobs
    void reportImdb(double share, const QString& detail);
    void halvesChanged();                                 // a torrent's file is complete now, or a new one has begun
    QSet<QString> m_wereHalf;                             // before that: the ones that are complete now are said once it is read
    bool m_readAgain = false;                             // ... while files were made: read once that is done
    bool m_copying = false;                               // m_working: files are copied into the staging folder
    void computeTargets();
    QString addRows(bool ask, const QList<int>& only, bool forWay);   // why nothing was added; empty: it began, or there was nothing to do
    void nameTabs();                                      // "On the Way to Jellyfin 6"
    bool wayTakesIn() const;                              // it watches the folder: what it finds is said there
    bool m_forWay = false;                                // the run going on was started by it
    QList<core::ReadyItem> itemsOf(const StagingRow& r) const;   // the video and its subtitles, with their names
    QString madeFrom(const QString& key) const;
    void learnMade();
    void runDone(const core::ReadyResult& res, const QList<core::ReadyItem>& items, const QStringList& keys);
    void renameInRuns(const QString& from, const QString& to);
    QHash<int, int> counts() const;                       // how many files are in each state
    QString nothingText(const QHash<int, int>& n) const;
    QStringList pathsOf(const QList<int>& sourceRows) const;
    QList<int> rowsOf(const QStringList& paths) const;
    int applyMatch(const QList<int>& sourceRows, const core::MediaMatch& m, bool wholeShow);   // how many files changed
    void setIncluded(const QList<int>& sourceRows, bool on);
    static void sayAt(QLabel* line, const QString& text); // the red line under a field
    void updateButtons();
    void updateMatchButton();
    void updateSummary();
    void updateImdbCard();
    void chooseMatch(const QList<int>& sourceRows);
    void rowMenu(const QPoint& pos);
    QList<int> selectedSourceRows() const;
    void downloadImdb();
    void buildImdb();
    void imdbFailed(const QString& why);
    QString imdbDb() const;
    void loadMemory();                                    // staging.json: matches chosen by hand, left-out files, runs
    void saveMemory();
    void saveSettingsSoon();

    Settings& m_s;
    QPointer<Player> m_player;                            // the window's
    QString m_imdbDir;
    StagingModel* m_model = nullptr;
    StagingFilter* m_filter = nullptr;
    ListTable* m_table = nullptr;
    QMenu* m_menu = nullptr;

    QScrollArea* m_leftScroll = nullptr;
    QVBoxLayout* m_leftCol = nullptr;
    QVBoxLayout* m_rightCol = nullptr;
    QWidget* m_rightWidget = nullptr;
    core::links::Links m_links;                           // in use now
    FlowView* m_flow = nullptr;
    QFrame *m_foldersCard = nullptr, *m_filesCard = nullptr;
    QCheckBox* m_idCheck = nullptr;
    QCheckBox* m_subsCheck = nullptr;
    QLabel* m_imdbStatus = nullptr;
    QPushButton* m_imdbBtn = nullptr;
    QLabel* m_imdbBad = nullptr;
    QString m_imdbError;                                  // what went wrong with the last download
    QComboBox* m_showCombo = nullptr;
    QLineEdit* m_search = nullptr;
    QPushButton* m_matchBtn = nullptr;
    QLabel* m_summary = nullptr;
    pagetable::EmptyText* m_emptyText = nullptr;
    ActivityLog* m_log = nullptr;
    QPushButton* m_refreshBtn = nullptr;
    QPushButton* m_addBtn = nullptr;
    QPushButton* m_stopBtn = nullptr;
    QPushButton* m_undoBtn = nullptr;
    QLabel* m_note = nullptr;
    QProgressBar* m_progress = nullptr;

    Cards* m_cards = nullptr;
    QTimer m_saveTimer;
    QTabBar* m_tabs = nullptr;
    QStackedWidget* m_stack = nullptr;
    WayRunner* m_way = nullptr;
    WayView* m_wayView = nullptr;

    // What's remembered between runs (staging.json in the app data folder)
    QHash<QString, core::MediaMatch> m_fileMatches;       // file path -> match chosen by hand
    QHash<QString, core::MediaMatch> m_showMatches;       // show key -> series chosen by hand
    QSet<QString> m_leftOut;                              // file paths left out
    QList<QJsonObject> m_runs;                            // the last runs: files and folders made
    QHash<QString, QString> m_made;                       // a file here ("video", "video|subtitle") -> what was made from it
    QHash<QString, QString> m_failed;                     // a file here -> why the last run couldn't make it (not kept)
    QPoint m_doubleAt;                                    // where the last double click was

    int m_generation = 0;
    bool m_scanning = false;
    bool m_quiet = false;                                 // ... by itself, when the page was opened
    bool m_learned = false;
    QElapsedTimer m_read;                                 // since the folder was read
    bool m_working = false;                               // Add to Source Folder running
    std::shared_ptr<std::atomic_bool> m_stop;
    QNetworkAccessManager* m_net = nullptr;
    bool m_imdbBusy = false;
    Tools* m_tools = nullptr;
};
