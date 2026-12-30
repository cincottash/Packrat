// The Files page (Library > Files): the chosen server's folders as a file manager over SSH. Two looks of one page (the
// user, 2026-12-29: "I want both A and B"): with tabs and a row of commands, or, with the Command Row off, quiet: the
// folder's name large, its posters, and a bar that floats up when something is chosen. The folder shows as Details,
// List, icons and posters in four sizes, Columns or Gallery (FileViews.h); Ctrl and the mouse wheel step through the
// sizes, and each folder keeps the view chosen in it.
//
// Around it: Places (home, Trash, every drive of the server with its free space, pinned and recent folders), a path of
// folders to click, Back / Forward / Up, a search box that filters as you type (Enter searches the folders
// below), a pane with the chosen item's picture and facts. Cut / copy / paste / duplicate, drag and drop inside the
// server and with Windows, the Trash (with Restore), bulk rename, archives, Properties and Undo run on the server
// itself (core/RemoteOps), so copying a folder never goes through this PC.
#pragma once

#include "FileViews.h"
#include "Page.h"
#include "Settings.h"
#include "core/FolderHistory.h"
#include "core/RemoteOps.h"
#include "core/ServerFacts.h"
#include "core/Ssh.h"

#include <QElapsedTimer>
#include <QListWidget>
#include <QSet>
#include <QTimer>
#include <atomic>
#include <functional>
#include <memory>

class ChosenBar;
class ElideLabel;
class FileTabs;
class Notice;
class PathBar;
class QActionGroup;
class QBoxLayout;
class QVBoxLayout;
class QFrame;
class QLabel;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QSplitter;
class QStackedWidget;
class RemotePreview;
class SearchBox;
class ServerButton;
class SidePanels;
class SshConnection;
class Thumbs;
class ToolIcon;

// Places (as Dolphin's): Home and Trash, the server's drives with how full they are, then the folders pinned and the
// ones opened lately. Items dragged onto a place are moved there (onto the Trash: to the Trash).
class PlacesList : public QListWidget {
    Q_OBJECT
public:
    enum Role { PlaceRole = Qt::UserRole, IconRole, CountRole, HeadingRole, UsedRole };   // UsedRole: a drive, 0 to 1
    explicit PlacesList(QWidget* parent = nullptr);
    void forgetTarget() { m_target = nullptr; }               // before the rows go (clear() deletes them)
    std::function<void(const QMimeData*, Qt::DropAction, const QString& place)> onDrop;
    // Folders dropped on the free space or a heading: pinned (as in Dolphin's Places).
    std::function<void(const QStringList& folders)> onPin;

protected:
    void mousePressEvent(QMouseEvent* e) override;            // a right-click opens the menu and chooses nothing
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dragMoveEvent(QDragMoveEvent* e) override;
    void dragLeaveEvent(QDragLeaveEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    void setTarget(QListWidgetItem* it);
    QListWidgetItem* m_target = nullptr;                      // under a drag
    friend class PlacesDelegate;
};

class ServerPage : public Page {
    Q_OBJECT
public:
    explicit ServerPage(Settings& s, QWidget* parent = nullptr);
    ~ServerPage() override;

    QString key() const override { return QStringLiteral("server"); }
    QString title() const override { return QStringLiteral("Files"); }
    QMenu* toolsMenu() override { return m_menu; }
    QString statusText() const override;
    QString statusTone() const override;
    void applyLook() override;
    void setActivityShown(bool shown) override;
    bool activityShown() const override;
    void resetView() override;
    void setCardsLocked(bool locked) override;
    bool hasCards() const override { return true; }           // Places and the details: their padlocks, and Lock Cards
    void unitsChanged() override;
    void focusSearch() override;
    void selectAll() override;
    bool canClose() override;
    void saveState() override;
    QList<Doing> doing() const override;
    void log(const QString& text, bool detailed = false) override;

    const core::SshProfile* currentProfile() const;
    // How a folder is opened: Go (a new place: Back can return), Back or Forward (along the history), Same (another
    // tab's folder: no step of the history).
    enum class Nav { Go, Back, Forward, Same };
    void openFolder(const QString& path, Nav nav = Nav::Go);
    QString folder() const { return m_path; }
    bool isConnected() const;
    void back();                                              // the folder before (M4, Alt+Left)
    void forward();                                           // the one after, after Back (M5, Alt+Right)
    bool canGoBack() const { return m_history.canGoBack(); }
    bool canGoForward() const { return m_history.canGoForward(); }

    // The look
    FileView fileView() const { return m_fileView; }
    void setFileView(FileView v, bool chosenHere = true);     // chosenHere: kept for this folder, and for new ones
    void stepView(int steps);                                 // Ctrl+wheel: up is larger
    void setCommandRow(bool on);                              // off: the quiet look
    bool commandRow() const;
    void setPreviewShown(bool on);                            // the details pane (Alt+P)
    void togglePreview();
    bool previewShown() const;                                // as chosen (a narrow window hides it all the same)

    // Tabs
    void newTab(const QString& path = {});                    // "" : the folder shown again
    void closeTab(int i);
    int tabCount() const { return int(m_tabs.size()); }
    int currentTab() const { return m_tab; }

    // The file manager's commands (menus, keys and tests).
    enum class View { Folder, Search, Trash };
    View view() const { return m_view; }
    void copySelection(bool cut);                             // Ctrl+C, Ctrl+X
    void paste(const QString& intoFolder = {});               // Ctrl+V (into the folder shown, or the one given)
    void duplicateSelection();                                // Ctrl+D
    void trashSelection();                                    // Delete
    void deleteSelectedForever();                             // Shift+Delete (asks first)
    void openTrash(const QString& from = {});                 // from: the folder Back goes to ("": the one shown now)
    void restoreSelection();                                  // in the Trash
    void emptyTrash();                                        // asks first
    void undo();                                              // Ctrl+Z
    QString undoText() const;                                 // what Undo would undo ("" when nothing)
    void showProperties();                                    // Alt+Enter
    void renameSelection();                                   // F2: one, or several at once
    void newFolder();
    void newTextFile();
    void compressSelection(core::remote::ArchiveKind kind);
    void extractSelection(bool intoOwnFolder);
    void searchBelow(const QString& text);                    // Enter in the search box
    void setShowHidden(bool on);                              // Ctrl+H
    void pinFolder(const QString& path, bool pin);
    QList<core::RemoteEntry> selectedEntries() const;
    bool busy() const { return m_transferring; }
    void serversEdited();                                     // another page changed a server's settings (Network)
    void addServer();                                         // the window with a new server's settings
    void editServer(const QString& name = {});                // empty: the one shown here
    // A file or a folder by the name Jellyfin has for it: in Docker that is its container's. Connects first, if need be.
    void showJellyfinPath(const QString& path);
    // --screenshot --server-sample: the file manager as if connected, with made-up folders (README pictures; nothing
    // is connected and no command works).
    void showSampleForScreenshot();
    // Tests: a conflict answer given ahead (Replace, KeepBoth, Skip), so no question box opens.
    enum class Conflict { Ask, Replace, KeepBoth, Skip, Cancel };
    void setConflictAnswerForTests(Conflict c) { m_testConflict = c; }
    Thumbs* thumbs() const { return m_thumbs; }

signals:
    void serversChanged();                                    // added, changed or removed (Transfer and Console list them)
    void openConsole(const core::SshProfile& p, const QString& folder);
    void guideWanted(const QString& topic);                   // the guide's page about connecting a server
    void listed();                                            // a folder's listing arrived (tests)
    void jobDone(bool ok);                                    // a copy, move, trash, archive... finished (tests)
    void previewReady();                                      // the details pane filled in (tests)

protected:
    // The mouse's back and forward buttons, anywhere on the page; Ctrl and the wheel over the folder.
    bool eventFilter(QObject* watched, QEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;

private:
    QWidget* buildTop();
    QWidget* buildLeft();
    QWidget* buildMiddle();
    QWidget* buildBottom();
    void buildHooks();
    void buildMenu();
    void arrange();                                           // the rows for the look chosen
    void fitPanes();                                          // a narrow page: without the details pane, then without Places
    void showSides();
    void showRightPage();                                     // the folder, or what to do first
    void refreshServerButtons();
    void fillServerMenu(QMenu* m);
    void addToPhone();
    QString wayText() const;
    void removeServer();
    void chooseServer(const QString& name);
    void connectCurrent();
    void disconnect();
    void refreshStatus();
    void up();
    void openChosen(bool inNewTab);
    void downloadSelected();
    void uploadFiles();
    void uploadFolder();
    void itemMenu(const QPoint& globalPos, bool onItem);
    void viewMenu(QMenu* m);                                  // Details, List, ... with the one in use ticked
    void sortMenu(QMenu* m);
    void moreMenu(const QPoint& globalPos);
    void newMenu(const QPoint& globalPos);
    void lookAtDrives();                                      // in the background; the list shows what changed
    void updateButtons();
    void saveSettingsSoon();
    QAbstractItemView* currentView() const;                   // the list or grid in use
    void sortBy(int column, Qt::SortOrder order);
    void shapeTiles();                                        // tiles for posters or for pictures
    void placeEmptyText();
    void setEmptyText(const QString& text, bool shown);
    void selectNames(const QStringList& names, bool scroll);
    QString viewFor(const QString& folder) const;             // the view kept for a folder ("" : none)
    FileView usualView() const;                               // for a folder without one

    // Tabs
    struct Tab {
        QString path;
        core::FolderHistory history;
        bool trash = false;
    };
    void showTab(int i);
    void keepTabs();                                          // into the settings
    void nameTab();                                           // the current tab, after the folder shown
    void resetTabs();

    // ServerFiles.cpp: the file manager's work
    struct Job {
        QString what;                                         // "Copying 3 items", for the log and the status line
        QString command;                                      // run on the server (stoppable)
    };
    void runJob(const Job& job, std::function<void(int code, const QString& out, const QString& err)> done);
    void workStarted(const QString& what, const QString& icon, bool known);   // known: how far it is can be told
    void workAt(qint64 done, qint64 total);
    void workEnded();
    std::function<void(qint64 done, qint64 total)> meter();   // for the connection's thread: tells the bar, not too often
    QString pathOf(const core::RemoteEntry& e) const;         // the entry's full path (search results hold a relative one)
    void transferItems(const QStringList& sources, const QString& destFolder, bool move);
    void uploadLocal(const QStringList& localPaths, const QString& destFolder);
    void downloadTo(const QStringList& paths, const QSet<QString>& folders, const QString& localFolder,
                    std::function<void(const QStringList& localPaths, const QStringList& errors)> done, bool quiet = false);
    QStringList downloadForDrag(const QStringList& paths, const QSet<QString>& folders);   // blocking: the drop on Windows waits for it
    void dropOnFolder(const QMimeData* data, Qt::DropAction action, const QString& folder);
    Conflict askConflict(int count, const QString& folder, bool canMerge);
    // What's wrong with a new name in that folder, for the window that asks for it.
    std::function<QString(const QString&)> takenHere(const QString& folder) const;
    void problem(const QString& text);                        // something didn't work: said over the list, and in Activity
    void sayOver(const QString& text, bool bad);
    void openTyped(const QString& text);                      // the address bar: a path, "~", a name in this folder
    QString typedPath(const QString& text) const;
    void suggestFolders(const QString& typedFolder);
    void nothingHere();                                       // the text of an empty folder, or of the empty Trash
    void listNames(const QString& folder, std::function<void(bool ok, const QStringList& names)> done);
    void listColumn(const QString& folder);                   // a folder beside the one shown (Columns)
    void fillPlaces();
    void markPlace();                                         // the place shown is highlighted
    void openPlace(const QString& place);                     // a PlaceRole
    void placesMenu(const QPoint& pos);
    void rememberRecent(const QString& path);
    void updateStatusLine();
    void schedulePreview();
    void loadPreview();
    void lookAtChosen();                                      // Gallery's picture, Columns' next column
    void showTrash(const QList<core::remote::TrashItem>& items, const QString& from);
    void trashPaths(const QStringList& paths);
    void showAgain();                                         // what's shown now, looked up anew (after a job, F5)
    QStringList chosenPaths(QSet<QString>* folders = nullptr) const;   // full paths; read them before a dialog opens
    QString folderAt(QAbstractItemView* view, const QPoint& viewportPos) const;   // of a folder's row or a place ("": none)
    void countTrash();
    void emptyTrashFromPlaces();
    QList<core::remote::TrashItem> selectedTrash() const;
    core::SshProfile* editableProfile();

    Settings& m_s;
    SshConnection* m_conn = nullptr;
    Thumbs* m_thumbs = nullptr;
    QMenu* m_menu = nullptr;
    QString m_path;                                           // the folder shown (the one searched, in a search)
    QString m_home;                                           // the server's home folder (after connecting)
    core::FolderHistory m_history;                            // the folders before and after this one
    View m_view = View::Folder;
    FileView m_fileView = FileView::Details;
    QString m_searchText;
    QList<core::remote::TrashItem> m_trashItems;              // the Trash view's rows, in the model's order
    int m_trashCount = -1;
    qint64 m_freeBytes = -1, m_diskTotal = -1;                // the drive the folder is on
    QList<core::facts::Drive> m_drives;                       // all of the server's
    QTimer m_driveTimer;                                      // looks again: one plugged in or filled up shows by itself
    bool m_drivesAsked = false;
    QStringList m_recentShown;                                // Recent as listed: a folder keeps its place while connected
    QString m_placeChosen;                                    // the place clicked last: highlighted, if the folder is still its
    bool m_connecting = false;
    bool m_transferring = false;                              // a job or a copy to or from the server runs
    int m_listSeq = 0;                                        // the listing asked for last: older ones aren't shown
    QStringList m_selectAfter;                                // chosen once the folder is there
    QString m_jellyfinPath;                                   // to be shown once the page is connected
    QString m_statusLines;                                    // the server menu's: drive, Jellyfin, uptime
    int m_ping = -1;                                          // milliseconds for a question and its answer
    bool m_paneAsked = false;                                 // the details pane in a window too narrow for it by itself
    int m_wheel = 0;                                          // Ctrl+wheel: parts of a step
    QString m_middle;                                         // the folder the middle button is down on

    QList<Tab> m_tabs;
    int m_tab = 0;
    bool m_tabChanging = false;

    struct Clip {
        QStringList paths;
        bool cut = false;
        QString server;
    } m_clip;
    QSet<QString> m_clipDirs;                                 // paths known to be folders (cut, copied or dragged)
    struct UndoStep {
        enum Kind { Rename, Move, Copy, Trash, Created } kind;
        QList<QPair<QString, QString>> pairs;                 // Rename, Move, Copy: (from, to)
        QStringList paths;                                    // Trash, Created
        QString text;                                         // "Move of 3 items"
    };
    QList<UndoStep> m_undo;
    QString m_undoFor;                                        // the server the steps belong to
    Conflict m_testConflict = Conflict::Ask;
    bool m_sample = false;                                    // showSampleForScreenshot: shown as connected
    QTimer m_previewTimer;
    int m_previewSeq = 0;
    std::shared_ptr<std::atomic_int> m_previewNow = std::make_shared<std::atomic_int>(0);   // the item asked about: work for another one stops
    QString m_previewPath;                                    // the item in the details pane
    QElapsedTimer m_workTime;
    qint64 m_workMark = 0, m_workMarkAt = 0;
    double m_workSpeed = 0;

    // The rows on top
    QWidget* m_top = nullptr;
    QFrame* m_tabRow = nullptr;
    QWidget* m_navRow = nullptr;
    QWidget* m_commandRow = nullptr;
    QWidget* m_titleRow = nullptr;                            // the quiet look's
    QBoxLayout* m_navLay = nullptr;
    QBoxLayout* m_commandLay = nullptr;
    QBoxLayout* m_titleLay = nullptr;
    QBoxLayout* m_titleText = nullptr;
    FileTabs* m_tabBar = nullptr;
    ServerButton* m_serverPill = nullptr;
    ServerButton* m_serverCard = nullptr;
    ToolIcon* m_backBtn = nullptr;
    ToolIcon* m_forwardBtn = nullptr;
    ToolIcon* m_upBtn = nullptr;
    ToolIcon* m_refreshBtn = nullptr;
    PathBar* m_pathBar = nullptr;
    SearchBox* m_filter = nullptr;
    ElideLabel* m_folderTitle = nullptr;
    ToolIcon* m_newBtn = nullptr;
    ToolIcon* m_uploadBtn = nullptr;
    ToolIcon* m_cutBtn = nullptr;
    ToolIcon* m_copyBtn = nullptr;
    ToolIcon* m_pasteBtn = nullptr;
    ToolIcon* m_renameBtn = nullptr;
    ToolIcon* m_downloadBtn = nullptr;
    ToolIcon* m_trashBtn = nullptr;
    ToolIcon* m_moreBtn = nullptr;
    QPushButton* m_restoreBtn = nullptr;                      // in the Trash
    QPushButton* m_emptyTrashBtn = nullptr;
    ToolIcon* m_sortBtn = nullptr;
    QFrame* m_viewSwitch = nullptr;
    QList<ToolIcon*> m_viewBtns;                              // list, grid, columns, gallery
    ToolIcon* m_detailsBtn = nullptr;
    ToolIcon* m_plusBtn = nullptr;                            // the quiet look's New and Upload
    ToolIcon* m_quietMoreBtn = nullptr;

    // The folder
    QSplitter* m_split = nullptr;                             // Places | the rest (or the other way round)
    QSplitter* m_inner = nullptr;                             // the folder | its details (likewise)
    SidePanels* m_sides = nullptr;                            // which side Places and the details are at, and their locks
    QWidget* m_left = nullptr;
    QVBoxLayout* m_leftLay = nullptr;
    PlacesList* m_places = nullptr;
    QStackedWidget* m_pages = nullptr;                        // the notice, the folder
    Notice* m_notice = nullptr;
    QString m_connectError;                // why the last connection didn't come about
    QString m_typed;                       // the folder being opened was typed as this
    QStackedWidget* m_views = nullptr;
    RemoteTable* m_table = nullptr;
    RemoteGrid* m_grid = nullptr;
    ColumnsView* m_columns = nullptr;
    GalleryView* m_gallery = nullptr;
    ChosenBar* m_chosen = nullptr;
    QLabel* m_toast = nullptr;                                // the quiet look has no status bar: what happened, for a moment
    RemotePreview* m_preview = nullptr;
    RemoteModel* m_model = nullptr;
    RemoteSort* m_sort = nullptr;
    QLabel* m_emptyText = nullptr;

    // Below
    QFrame* m_activity = nullptr;
    QPlainTextEdit* m_log = nullptr;
    QFrame* m_bar = nullptr;
    ElideLabel* m_summary = nullptr;
    ElideLabel* m_note = nullptr;
    QTimer m_noteTimer;
    QLabel* m_workIcon = nullptr;
    ElideLabel* m_workText = nullptr;
    QProgressBar* m_progress = nullptr;
    QLabel* m_workFacts = nullptr;
    ToolIcon* m_stopBtn = nullptr;

    QAction* m_hiddenAct = nullptr;
    QAction* m_previewAct = nullptr;
    QAction* m_commandRowAct = nullptr;
    QAction* m_undoAct = nullptr;
    QList<QAction*> m_viewActs;                               // in the order of fileviews::all()
    QList<QAction*> m_fileActions;                            // need a connection (and no job running)
    QTimer m_saveTimer;
};
