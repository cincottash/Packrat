// The Torrents page (Sources > Torrents): the torrents of the chosen engine, qBittorrent (through its Web UI) or the
// app's own (libtorrent): progress, speeds, pause, resume, remove (keeping the files unless asked), add a magnet
// link or a .torrent file, and open a finished one's folder on the Staging page.
#pragma once

#include "GoSource.h"
#include "Page.h"
#include "QuietStart.h"
#include "Settings.h"
#include "core/Services.h"
#include "core/TorrentSearch.h"

#include <QAbstractTableModel>
#include <QHash>
#include <QSet>
#include <QSortFilterProxyModel>
#include <QTimer>
#include <functional>

class QAction;
class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class ActivityLog;
class QPushButton;
class JellyfinClient;
class QScrollArea;
class QStackedWidget;
class QTabBar;
class QTableView;
class AutoDownloads;
class AutoTab;
class Notice;
class BuiltinTorrents;
class DropZone;
class LimitCombo;
class ListTable;
class Cards;
class QbtClient;
class QVBoxLayout;
class SteadyLines;
class TorrentEngine;
class TorrentSearcher;
namespace pagetable {
class EmptyText;
}

class TorrentModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column { Name, Size, Progress, Down, Up, Eta, State, Ratio, ColumnCount };
    enum Role { SortRole = Qt::UserRole + 1, ProgressRole, FilterRole };
    using QAbstractTableModel::QAbstractTableModel;
    void setTorrents(const QList<core::QbtTorrent>& t);   // rows come and go one by one: what is chosen stays chosen
    // The size a search result or a magnet link gave, shown until the torrent's own details are there.
    void knowSize(const QString& hash, qint64 bytes);
    const core::QbtTorrent* at(int row) const { return row >= 0 && row < m_list.size() ? &m_list.at(row) : nullptr; }
    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QVariant headerData(int section, Qt::Orientation o, int role) const override;

private:
    qint64 sizeOf(const core::QbtTorrent& t) const { return t.size > 0 ? t.size : m_sizes.value(t.hash, 0); }
    QString tipOf(const core::QbtTorrent& t, int column) const;
    QList<core::QbtTorrent> m_list;
    QHash<QString, qint64> m_sizes;
};

// The Search card's results (qBittorrent's search plugins).
class SearchModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column { Name, Size, Seeds, Leech, Site, Published, ColumnCount };
    enum Role { SortRole = Qt::UserRole + 1 };
    using QAbstractTableModel::QAbstractTableModel;
    void clear();
    void add(const QList<core::search::Result>& r);
    const core::search::Result* at(int row) const { return row >= 0 && row < m_list.size() ? &m_list.at(row) : nullptr; }
    int sites() const;
    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QVariant headerData(int section, Qt::Orientation o, int role) const override;

private:
    QList<core::search::Result> m_list;
};

class TorrentsPage : public Page, public GoSource {
    Q_OBJECT
public:
    explicit TorrentsPage(Settings& s, QWidget* parent = nullptr);
    ~TorrentsPage() override;

    QString key() const override { return QStringLiteral("torrents"); }
    bool leadTo(const fixes::Place& p) override;              // (FixPlaces.cpp)
    QString title() const override { return QStringLiteral("Torrents"); }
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
    void saveState() override;
    QList<Doing> doing() const override;
    void reportJobs();                      // those that move, in the window's list of jobs
    void log(const QString& text, bool detailed = false) override;

    void connectEngine();                  // sign in to qBittorrent, or start the built-in engine
    void disconnectEngine();
    void startIfChosen();                   // at the app's start: the chosen engine connects by itself
    void startQbt();                        // qBittorrent on this PC, in the background; connects once its Web UI answers
    // The names of those in all, but not in sel, that have files of t too: with t they aren't deleted.
    static QStringList sharingFiles(const core::QbtTorrent& t, const QList<core::QbtTorrent>& sel, const QList<core::QbtTorrent>& all);
    void setEngine(const QString& key);     // "qbittorrent" or "builtin"
    QString engineKey() const;
    bool isConnected() const { return m_connected; }
    const QList<core::QbtTorrent>& torrents() const { return m_last; }   // as they were at the last look
    TorrentModel* model() const { return m_model; }
    BuiltinTorrents* builtin() const { return m_lt; }
    void setBuiltinStateFolder(const QString& folder) { m_stateFolder = folder; }   // tests
    void setLoopbackOnly(bool on) { m_loopbackOnly = on; }                         // tests: no real network
    void refresh();
    // The Search card: qBittorrent's search plugins (through qBittorrent when it's the engine and connected, else run
    // here with Python), and a result added to the engine in use.
    void search(const QString& query);
    void fillSearch(const QString& words);  // only written into the field, with the keyboard in it: nothing is searched yet
    void stopSearch();
    void addSearchResult(int row);
    SearchModel* searchModel() const { return m_searchModel; }
    void showSearchSampleForScreenshot();   // --screenshot --search-sample: made-up results (README pictures)
    TorrentSearcher* searcher() const { return m_searcher; }
    // The second tab: feeds and rules (AutoTab.h). file: where they are kept, library_check.json is looked for beside it.
    enum Tab { ListTab, AutomaticTab };
    void showTab(int tab);
    AutoDownloads* automatic() const { return m_auto; }
    AutoTab* autoTab() const { return m_autoTab; }
    void startAutomatic(const QString& file, JellyfinClient* jellyfin);
    void showAutomaticSample();             // --sample and pictures: made-up feeds that nobody is asked for

signals:
    void openInStaging(const QString& folder, const QString& what);   // what: the torrent's file or folder in it
    void refreshed();                       // the list arrived (tests)
    void searchFinished(int total);         // tests

protected:
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    bool eventFilter(QObject* watched, QEvent* e) override;
    // .torrent files and magnet links dropped anywhere on the page are added.
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dragLeaveEvent(QDragLeaveEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    QWidget* buildLeft();
    QWidget* buildRight();
    QWidget* buildBottom();
    void buildMenu();
    QStringList selectedHashes() const;
    QList<core::QbtTorrent> selectedTorrents() const;
    void act(const QString& what);
    void removeSelected();
    void addLink();
    void addFile();
    void addTorrentFile(const QString& file);
    void added(const QString& name, bool ok, const QString& said);
    int m_together = 0, m_togetherOk = 0, m_togetherOthers = 0;   // several that were dropped: one message for all   // the answer to a link, a file and a search result
    void whenReady(const QString& what, std::function<void()> then); // at once, or (asked first) after the engine has started
    void selectTorrent(const QString& hash);
    bool has(const QString& hash) const;
    void mainThing();                       // a double-click or Enter on a torrent
    void portTyped();
    void showPort();
    void showStatus(const QString& text, bool bad = false);          // the line under Connect / Start Engine
    void logBad(const QString& text);       // what the page says in red already, in red in Activity too
    void evenLabels();                      // the fields of both engines begin at the same place
    void updateButtons();
    void updateEmptyText();
    // qBittorrent can't be reached: why, as far as it can be seen from here. The list's place says it, with what helps.
    enum class Away { No, Off, NoWebUi, NotInstalled, Elsewhere };
    void qbtAway(const QString& error, bool byItself);
    void qbtStarted(QuietStart::End end, const QString& why);
    void showAway();
    QString awayText() const;
    void updateSearchText();
    void saveSettingsSoon();
    void applyBuiltinOptions();
    void chooseSaveFolder();
    QString who() const;                    // "qBittorrent" or "The built-in engine", in messages

    Settings& m_s;
    Cards* m_cards = nullptr;
    QbtClient* m_qbt = nullptr;
    BuiltinTorrents* m_lt = nullptr;
    TorrentEngine* m_engine = nullptr;      // one of the two
    QString m_stateFolder;                  // the built-in engine's state; empty: <app data>/torrents
    bool m_loopbackOnly = false;
    QMenu* m_menu = nullptr;
    QAction* m_removeAct = nullptr;         // Remove…: the Tools menu's and the list's (Delete there)
    bool m_connected = false;
    bool m_connecting = false;
    Away m_away = Away::No;
    QString m_awayError;
    bool m_waited = false;                  // it was started from here, and its Web UI still doesn't answer
    QuietStart m_start;
    bool m_byItself = false;                // it connects at the app's start: nobody clicked, so nothing is red
    QList<std::function<void()>> m_afterConnect;
    QString m_defaultSave;
    QList<core::QbtTorrent> m_last;
    QHash<QString, qint64> m_moved;         // the torrents in the list of jobs, and when each of them moved last
    QSet<QString> m_pausedThere;            // paused from that list: they stay in it

    QScrollArea* m_leftScroll = nullptr;
    QComboBox* m_engineCombo = nullptr;
    QFormLayout* m_engineForm = nullptr;    // the fields of both engines; only the chosen one's show
    QLabel* m_qbtNote = nullptr;
    QLabel* m_ltNote = nullptr;
    QComboBox* m_connection = nullptr;      // any connection, or only through the VPN
    QLineEdit* m_port = nullptr;
    QLabel* m_portNote = nullptr;
    LimitCombo* m_downLimit = nullptr;
    LimitCombo* m_upLimit = nullptr;
    QLineEdit* m_url = nullptr;
    QLineEdit* m_user = nullptr;
    QLineEdit* m_password = nullptr;
    QPushButton* m_connectBtn = nullptr;
    QLabel* m_status = nullptr;
    QLineEdit* m_link = nullptr;
    QLabel* m_linkNote = nullptr;
    DropZone* m_drop = nullptr;
    QComboBox* m_saveTo = nullptr;
    QComboBox* m_filterCombo = nullptr;
    QLineEdit* m_search = nullptr;
    ListTable* m_table = nullptr;
    TorrentModel* m_model = nullptr;
    QSortFilterProxyModel* m_filter = nullptr;
    SteadyLines* m_summary = nullptr;
    pagetable::EmptyText* m_emptyText = nullptr;
    Notice* m_notice = nullptr;             // in the list's place while qBittorrent can't be reached
    ActivityLog* m_log = nullptr;
    QPushButton* m_pauseBtn = nullptr;
    QPushButton* m_resumeBtn = nullptr;
    QPushButton* m_removeBtn = nullptr;
    QPushButton* m_stagingBtn = nullptr;
    QTimer m_poll;
    QTimer m_saveTimer;

    // Search
    TorrentSearcher* m_searcher = nullptr;
    SearchModel* m_searchModel = nullptr;
    QSortFilterProxyModel* m_searchSort = nullptr;
    QLineEdit* m_query = nullptr;
    QComboBox* m_category = nullptr;
    QComboBox* m_plugin = nullptr;
    QPushButton* m_searchBtn = nullptr;
    ListTable* m_results = nullptr;
    SteadyLines* m_searchNote = nullptr;
    pagetable::EmptyText* m_noResults = nullptr;
    QString m_searched, m_searchProblem;    // the words last searched for, and why that didn't work
    bool m_pluginsAsked = false;            // the plugin list was asked for (first shown)
    void buildAutomatic();
    AutoDownloads* m_auto = nullptr;
    AutoTab* m_autoTab = nullptr;
    QTabBar* m_tabs = nullptr;
    QStackedWidget* m_stack = nullptr;
    void buildSearch(QVBoxLayout* body);
    void fillPlugins();
};
