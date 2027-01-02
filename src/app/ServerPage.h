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
#include "GoSource.h"
#include "MediaProbe.h"
#include "Page.h"
#include "Player.h"
#include "Settings.h"
#include "core/FolderHistory.h"
#include "core/MediaFolders.h"
#include "core/RemoteOps.h"
#include "core/ServerFacts.h"
#include "core/Ssh.h"

#include <QPersistentModelIndex>
#include <QElapsedTimer>
#include <QListWidget>
#include <QSet>
#include <QTimer>
#include <atomic>
#include <functional>
#include <memory>

class ChosenBar;
class ElideLabel;
class FileJobs;
class FileTabs;
class JobsStrip;
struct Clash;
class Notice;
class PathBar;
class PopMenu;
class QActionGroup;
class QBoxLayout;
class QVBoxLayout;
class QFrame;
class QLabel;
class ActivityLog;
class QPushButton;
class QToolButton;
class QSplitter;
class QStackedWidget;
class RenameInList;
class RenameKeys;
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
    enum Role { PlaceRole = Qt::UserRole, IconRole, CountRole, HeadingRole, UsedRole, HereRole, AboveRole };   // UsedRole: a drive, 0 to 1; HereRole: the folder shown
    explicit PlacesList(QWidget* parent = nullptr);
    void forgetTarget() { m_target = nullptr; }               // before the rows go (clear() deletes them)
    std::function<void(const QMimeData*, Qt::DropAction, const QString& place)> onDrop;
    // Folders dropped on the free space or a heading: pinned (as in Dolphin's Places).
    std::function<void(const QStringList& folders)> onPin;
    std::function<void()> onNotTrash;                         // files of this PC held over the Trash for a moment, or dropped there
    std::function<bool()> takesDrops;                         // false: folders can be pinned, but nothing moved or copied to a place

protected:
    void mousePressEvent(QMouseEvent* e) override;            // a right-click opens the menu and chooses nothing
    void keyPressEvent(QKeyEvent* e) override;                // Enter opens
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dragMoveEvent(QDragMoveEvent* e) override;
    void dragLeaveEvent(QDragLeaveEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    void setTarget(QListWidgetItem* it);
    QListWidgetItem* m_target = nullptr;                      // under a drag
    QTimer m_notTrash;
    bool m_overTrash = false;                                 // files of this PC are, and it was said
    friend class PlacesDelegate;
};

class ServerPage : public Page, public GoSource {
    Q_OBJECT
public:
    explicit ServerPage(Settings& s, QWidget* parent = nullptr);
    ~ServerPage() override;

    QString key() const override { return QStringLiteral("server"); }
    bool leadTo(const fixes::Place& p) override;              // (FixPlaces.cpp)
    QString title() const override { return QStringLiteral("Files"); }
    void setPlayer(Player* p) override { m_player = p; }
    QMenu* toolsMenu() override { return m_menu; }
    void goEntries(QList<GoEntry>& to) const override;        // Go to Anything (GoSources.cpp)
    QString statusText() const override;
    QString statusTone() const override;
    void applyLook() override;
    void setActivityShown(bool shown) override;
    bool activityShown() const override;
    void resetView() override;
    bool ownLayoutIsUsual() const override;                   // the widths of Places and the details
    std::function<void()> resetOwnLayout() override;
    void usualWidths();
    void setCardsLocked(bool locked) override;
    bool hasCards() const override { return true; }           // Places and the details: their padlocks, and Lock Cards
    void unitsChanged() override;
    void focusSearch() override;
    void takeKeyboard() override;
    void selectAll() override;
    std::optional<Unfinished> unfinished() override;
    void stopForQuit() override;
    void saveState() override;
    QList<Doing> doing() const override;
    void log(const QString& text, bool detailed = false) override;

    const core::SshProfile* currentProfile() const;
    // How a folder is opened: Go (a new place: Back can return), Back or Forward (along the history), Same (another
    // tab's folder: no step of the history), Again (what is shown, read again in the background: what is chosen, typed
    // or scrolled to stays, and so does the keyboard).
    enum class Nav { Go, Back, Forward, Same, Again };
    static inline const QString kTrashPlace = QStringLiteral("trash:");   // the Trash among the folders gone through
    void openFolder(const QString& path, Nav nav = Nav::Go);
    QString folder() const { return m_path; }
    bool isConnected() const;
    void back();                                              // the folder before (M4, Alt+Left)
    void forward();                                           // the one after, after Back (M5, Alt+Right)
    bool canGoBack() const { return m_history.canGoBack() || (!m_foundBehind.isEmpty() && m_foundBehind == m_path); }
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
    void newTab(const QString& path = {}, bool behind = false);   // "" : the folder shown again
    void closeTab(int i);
    void closeOtherTabs(int i);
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
    // from: the folder Back goes to ("": the one shown now, and the Trash becomes a stop on the way, as a folder is)
    void openTrash(const QString& from = {}, core::FolderHistory::Step step = core::FolderHistory::Step::Go);
    void restoreSelection();                                  // in the Trash
    void restore(const QList<core::remote::TrashItem>& items, bool beside);
    void emptyTrash();                                        // asks first
    void undo();                                              // Ctrl+Z
    QString undoText() const;                                 // what Undo would undo ("" when nothing)
    void showProperties();                                    // Alt+Enter
    void renameSelection();                                   // F2: one right in the list, or several at once in a window
    void showMediaInfo();                                     // Media Info…: the film or the sound file that is chosen
    void newFolder();
    void newTextFile();
    void compressSelection(core::remote::ArchiveKind kind);
    void extractSelection(bool intoOwnFolder);
    void searchBelow(const QString& text, const QString& in = {}, bool again = false);   // Enter in the search box; in: "": here
    void setShowHidden(bool on);                              // Ctrl+H
    void pinFolder(const QString& path, bool pin);
    QList<core::RemoteEntry> selectedEntries() const;
    bool busy() const;                                        // jobs run or wait
    FileJobs* jobs() const { return m_jobs; }
    JobsStrip* jobsStrip() const { return m_strip; }
    void serversEdited();                                     // another page changed a server's settings (Network)
    void addServer() { addServerOver(nullptr); }              // the window with a new server's settings
    void addServerOver(QWidget* over);                        // over: the window it opens from
    void editServerAt(const QString& name, fixes::At field, QWidget* over = nullptr);   // over: the window it opens from
    void setWorkAt(std::function<QStringList(const QString& server)> f) { m_workAt = std::move(f); }   // what other pages are doing there: "Transfer"
    void removeServer(const QString& which = {}, QWidget* over = nullptr);              // after a question; empty: the one shown here
    void chooseServer(const QString& name);                                             // the one in use, on every page
    // Jellyfin's libraries, whose folders a server's settings suggest.
    void setLibraries(std::function<QList<core::mediafolders::Library>()> f) { m_libraries = std::move(f); }   // the field has the keyboard
    void editServer(const QString& name = {}) { editServerAt(name, fixes::At::Nowhere); }   //                // empty: the one shown here
    // A file or a folder by the name Jellyfin has for it: in Docker that is its container's. Connects first, if need be.
    void showJellyfinPath(const QString& path);
    void showFileOf(const QString& server, const QString& path);   // the same on that server (Media Inspection)
    // Show in Files on another page: the folder that this is in, with it chosen. Connects first where that is needed.
    void showPath(const QString& server, const QString& path);
    // This server, and this folder of it (empty: the one it opens with). Connects first where that is needed.
    void goTo(const QString& server, const QString& folder = {});
    // Why these mustn't be moved now (a job of this page works on them), as a sentence; empty: they may.
    QString whyHeld(const QString& server, const QStringList& paths) const;
    // --screenshot --server-sample: the file manager as if connected, with made-up folders (README pictures; nothing
    // is connected and no command works).
    void showSampleForScreenshot();
    // Tests: a conflict answer given ahead (Replace, KeepBoth, Skip), so no question box opens.
    enum class Conflict { Ask, Replace, KeepBoth, Skip, Cancel };
    void setConflictAnswerForTests(Conflict c) { m_testConflict = c; }
    Thumbs* thumbs() const { return m_thumbs; }
    MediaProbe* media() const { return m_media; }             // tests
    RenameInList* renaming() const { return m_rename; }       // tests

signals:
    void serversChanged();                                    // added, changed or removed (Transfer and Console list them)
    void openConsole(const core::SshProfile& p, const QString& folder);
    void guideWanted(const QString& topic);                   // the guide's page about connecting a server
    void convertWanted(const QString& server, const QString& path);   // Media Info: Media Inspection asks and does it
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
    void fillServerMenu(PopMenu* m);
    void addToPhone();
    QString wayText() const;
    std::function<QList<core::mediafolders::Library>()> m_libraries;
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
    void setEmptyText(const QString& text, bool shown, const QString& link = {});
    void selectNames(const QStringList& names, bool scroll);
    void chooseFirst();
    void tabMenu(int i, const QPoint& at);
    void markHere(QListWidgetItem* here);                     // the place that is shown; nullptr: none
    void rememberClosed(int i);
    QStringList tabsOf(const QString& server, int* shown) const;
    void showText(const core::RemoteEntry& e);
    QString viewFor(const QString& folder) const;             // the view kept for a folder ("" : none)
    FileView usualView() const;                               // for a folder without one

    // Tabs
    struct Tab {
        QString path;
        core::FolderHistory history;
        bool trash = false;
    };
    void showTab(int i);
    void dropOnPlace(const QMimeData* d, Qt::DropAction a, const QString& place);   // a folder, "home:" or "trash:"
    void keepTabs();                                          // into the settings
    void nameTab();                                           // the current tab, after the folder shown
    void resetTabs();

    // ServerFiles.cpp: the file manager's work
    struct Job {
        QString what;                                         // "Copying Movies to Documents": while it runs
        QString wrong;                                        // "Couldn't copy %1 to Documents."; the reason follows it
        QString items;                                        // what it is about: "Movies", "3 items"
        QString icon;
        QString command;                                      // run on the server (stoppable)
        QStringList reads, changes;                           // paths it works on (FileJobs)
        bool quick = false;
        QString place;                                        // the folder what comes of it is in
        int fine = 0;                                         // an exit code that is no error either: done looks at it
        // Looked at before it starts: why it can't be done ("": it can), and how many bytes it is about.
        std::function<QString(core::SshSession&, qint64* total)> before;
    };
    struct Result {
        int code = -1;
        QString out, why;                                     // why: a sentence
        bool stopped = false;
    };
    void runJob(const Job& job, std::function<void(const Result&)> done);
    bool blocked() const;                                     // a job runs on the page's own line: it has to wait
    struct Picked {                                           // what was chosen when a job began
        QString folder;
        QStringList names;
    };
    Picked picked() const;
    bool heldBack(const QStringList& paths, bool changes);    // a job is at work on them: said, and true
    bool staysPut(const QStringList& paths, const QString& verb);   // the own home folder or one of the system: said, and true
    void said(const QString& text, const QString& action = {}, std::function<void()> run = {});
    void changedOnServer(const QStringList& folders, const QStringList& now, const Picked& was);
    std::function<QStringList(const QString&)> m_workAt;
    bool leaveJobs(const QString& doWhat);                    // before disconnecting: asks when jobs run; false: stay
    QString jobsQuestion() const;
    QString jobsLeft() const;
    QString pathOf(const core::RemoteEntry& e) const;         // the entry's full path (search results hold a relative one)
    struct Before {                                           // looked up before a copy or an upload
        bool ok = false, sameDrive = false, small = false;
        bool trash = true;                                    // what is replaced there can go to a Trash
        QString why;
        QHash<QString, core::RemoteEntry> there;              // what is in the folder, by name
        QHash<QString, core::RemoteEntry> coming;             // the items, by path
        qint64 bytes = 0;
    };
    // names: what the items are called; when one is taken there, the drive's Trash is looked for too.
    void lookBefore(const QStringList& sources, const QStringList& names, const QString& destFolder, std::function<void(const Before&)> done);
    // begun: called when it starts (not when it was cancelled, or there was nothing to do).
    void transferItems(const QStringList& sources, const QString& destFolder, bool move, std::function<void()> begun = {});
    void uploadLocal(const QStringList& localPaths, const QString& destFolder);
    QString localStart(const QString& last) const;            // where a window for this PC's files opens
    void downloadTo(const QStringList& paths, const QSet<QString>& folders, const QString& localFolder,
                    std::function<void(const QStringList& localPaths, const QStringList& errors)> done, bool quiet = false, bool quick = false);
    QStringList downloadForDrag(const QStringList& paths, const QSet<QString>& folders);   // blocking: the drop on Windows waits for it
    void dropOnFolder(const QMimeData* data, Qt::DropAction action, const QString& folder);
    QList<Conflict> askConflicts(const QList<Clash>& clashes, const QString& folder, const QString& from, bool trash);   // empty: Cancel
    // What's wrong with a new name in that folder, for the window that asks for it.
    std::function<QString(const QString&)> takenHere(const QString& folder) const;
    bool renameTo(const QList<QPair<QString, QString>>& pairs, const Picked& was, std::function<void(bool ok)> done = {});
    void problem(const QString& text);                        // something didn't work: said over the list, and in Activity
    void reportJobs();                                        // the long ones, in the window's list of jobs
    static QString jobId(int id);
    void openTyped(const QString& text);                      // the address bar: a path, "~", a name in this folder
    QString typedPath(const QString& text) const;
    void suggestFolders(const QString& typedFolder);
    void nothingHere();                                       // the text of an empty folder, or of the empty Trash
    void listColumn(const QString& folder);                   // a folder beside the one shown (Columns)
    void nextColumn();
    void fillPlaces();
    void markPlace();                                         // the place shown is highlighted
    void openPlace(const QString& place);                     // a PlaceRole
    void placesMenu(const QPoint& pos);
    void rememberRecent(const QString& path);
    void updateStatusLine();
    void schedulePreview();
    void loadPreview();
    // What is inside the films, and the name typed in the list (ServerMedia.cpp)
    void buildMedia();
    void fitMediaColumns();                                   // which of the list's columns are there
    void columnsMenu(QMenu* m);
    void lookAtMedia();
    MediaProbe::File mediaFile(const core::RemoteEntry& e) const;
    void showInside();
    void giveSampleMedia();
    static QString playedLine(const core::RemoteEntry& e, double seconds);
    bool canShowMedia() const;                                // one film or sound file is chosen
    void buildRename();
    bool renameInList(const QString& path);
    void lookAtChosen();                                      // Gallery's picture, Columns' next column
    void showTrash(const QList<core::remote::TrashItem>& items, const QString& from);
    void trashPaths(const QStringList& paths);
    // To the Trash of the drive each item is on. What is on a drive without one stays there; then a question says how much
    // would have to be copied to the home folder's drive. moved: what is in the Trash now; called again after that copy.
    void toTrash(Job job, const QStringList& paths, std::function<void(const Result&, const QList<core::remote::TrashItem>& moved)> done);
    void askTrashCopy(const Job& job, const QStringList& stayed, const QString& why, std::function<void(const Result&, const QList<core::remote::TrashItem>& moved)> done);
    void deleteFromTrash(const QList<core::remote::TrashItem>& items);
    static QStringList trashFiles(const QList<core::remote::TrashItem>& items);
    struct FoundItems {                                       // a search's results, kept for Back
        QString folder, text;
        QList<core::RemoteEntry> entries;
        QStringList chosen;
        int scrolled = 0;
    };
    void showFound(const FoundItems& f, bool again);
    void keepFound(const QString& leavingFor);                // they are left for that folder: Back brings them
    void lookForAgain();
    void stopSearch();
    void setSearchText(const QString& text);                  // the box's text, without what typing it does
    void takeKeys();                                          // the list has the keyboard after a step to another folder
    void showAgain();                                         // what's shown now, looked up anew (after a job, F5)
    QStringList chosenPaths(QSet<QString>* folders = nullptr) const;   // full paths; read them before a dialog opens
    QString folderAt(QAbstractItemView* view, const QPoint& viewportPos) const;   // of a folder's row or a place ("": none)
    void countTrash();
    void emptyTrashFromPlaces();
    QString lockedWhy() const;                                // the server is read only: why nothing can be changed; empty: it can
    bool refused();                                           // said, and true, when it is
    void setReadOnly(bool on);                                // of the server shown; asks before it's turned off
    QList<core::remote::TrashItem> selectedTrash() const;
    core::SshProfile* editableProfile();

    Settings& m_s;
    QPointer<Player> m_player;                            // the window's: films of the server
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
    FileJobs* m_jobs = nullptr;                               // the copies, uploads... that run or wait
    bool m_ready = false;                                     // built
    int m_searchJob = 0;
    FoundItems m_found;
    QString m_foundBehind;                                    // the folder that was opened from them
    bool m_quietSearch = false;
    bool m_wantKeys = false;
    int m_opening = 0;                                        // the listing that the user waits for (its number)
    bool m_changedMeanwhile = false;                          // a job changed the server while it was read: it may be a moment too old
    void opened();                                            // that listing is there (or failed)
    QStringList m_columnsLeft;                                // folders beside the one shown, still to be read
    QString m_columnNow;                                      // the one being read
    std::shared_ptr<std::atomic_bool> m_columnStop;
    int m_listSeq = 0;                                        // the listing asked for last: older ones aren't shown
    QStringList m_selectAfter;                                // chosen once the folder is there
    QString m_jellyfinPath;                                   // to be shown once the page is connected
    QString m_showPath;                                       // the same for showPath()
    QString m_goTo;                                           // the folder to open once it is connected
    QString m_statusLines;                                    // the server menu's: drive, Jellyfin, uptime
    int m_ping = -1;                                          // milliseconds for a question and its answer
    bool m_paneAsked = false;                                 // the details pane in a window too narrow for it by itself
    int m_wheel = 0;                                          // Ctrl+wheel: parts of a step
    FileView m_galleryFrom = FileView::Gallery;               // the view a picture was opened from; Gallery: none
    QStringList m_closedTabs;                                 // their folders, the last one last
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
        enum Kind { Rename, Move, Copy, Trash, Created, Restored, Rights } kind;
        QList<QPair<QString, QString>> pairs;                 // Rename, Move, Copy: (from, to)
        QStringList paths;                                    // Trash, Created, Restored, Rights
        QString text;                                         // "Move of 3 items"
        int replaced = 0;                                     // went into what was there already: those can't be undone
        QList<core::remote::TrashItem> trashed = {};          // where they are in the Trash (Move, Copy, Created: what was replaced)
        QString command = {};                                 // Rights: gives back the old ones; empty: too many, can't be undone
    };
    QList<UndoStep> m_undo;
    QString m_undoFor;                                        // the server the steps belong to
    Conflict m_testConflict = Conflict::Ask;
    bool m_sample = false;                                    // showSampleForScreenshot: shown as connected
    QTimer m_previewTimer;
    int m_previewSeq = 0;
    std::shared_ptr<std::atomic_int> m_previewNow = std::make_shared<std::atomic_int>(0);   // the item asked about: work for another one stops
    QString m_previewPath;                                    // the item in the details pane

    MediaProbe* m_media = nullptr;
    QTimer m_lookTimer;                                       // which films are in view
    bool m_hasMedia = false;                                  // some of the folder's files are films or music
    RenameInList* m_rename = nullptr;
    QTimer m_followTimer;
    QPersistentModelIndex m_renameRow;
    void withNewNames(const QString& folder, int reading, QList<core::RemoteEntry>* entries);
    struct NewName {
        QString name;
        int from = 0;                                         // the first reading that has it for sure; 0: not done on the server yet
    };
    QHash<QString, NewName> m_renaming;                       // typed in the list, by the old path
    int m_readings = 0;
    QPair<QString, QString> m_renameAgain;                    // the server refused this new name: path, name
    RenameKeys* m_renameKeys = nullptr;                       // in the bar below ...
    RenameKeys* m_renameKeysOver = nullptr;                   // ... and over the list, in the quiet look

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
    RemotePreview* m_preview = nullptr;
    RemoteModel* m_model = nullptr;
    RemoteSort* m_sort = nullptr;
    QLabel* m_emptyText = nullptr;
    QToolButton* m_emptyLink = nullptr;                       // under it: what to do about it

    // Below
    QFrame* m_activity = nullptr;
    ActivityLog* m_log = nullptr;
    QFrame* m_bar = nullptr;
    ElideLabel* m_summary = nullptr;
    JobsStrip* m_strip = nullptr;                             // the job that runs, and the list of all of them

    QAction* m_hiddenAct = nullptr;
    QAction* m_parentRowAct = nullptr;                        // "..": off, but for who wants it
    QAction* m_previewAct = nullptr;
    QAction* m_commandRowAct = nullptr;
    QAction* m_mediaInfoAct = nullptr;
    QAction* m_renameAct = nullptr;
    QAction* m_undoAct = nullptr;
    QAction* m_lockAct = nullptr;
    QList<QAction*> m_viewActs;                               // in the order of fileviews::all()
    QList<QAction*> m_fileActions;                            // need a connection (and no job running)
    QTimer m_saveTimer;
};
