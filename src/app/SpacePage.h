// Storage Analyzer (Tools): a drive, a folder or a whole server read with one `find`, shown as WizTree does: the folders with
// their sums, the file types, a map of all blocks, and the biggest files. A scan starts only with the Scan button; until then
// the last one is shown, with its age (kept in the app's data folder). Nothing on the server is changed but by Move to Trash.
#pragma once

#include "GoSource.h"
#include "Page.h"
#include "Settings.h"
#include "SpaceMap.h"
#include "core/RemoteOps.h"
#include "core/ServerFacts.h"
#include "core/SpaceTree.h"

#include <QElapsedTimer>
#include <QTimer>

#include <functional>
#include <memory>
#include <optional>

class Dashboard;
class ElideLabel;
class ListTable;
class Notice;
class PathCombo;
class QCheckBox;
class QComboBox;
class QFrame;
class QLabel;
class QPushButton;
class QStackedWidget;
class QTabBar;
class QToolButton;
class SearchBox;
class SpaceBar;
class SpaceHead;
class SshConnection;
namespace pagetable {
class EmptyText;
}
namespace spacelist {
class TreeModel;
class TypesModel;
class FilesModel;
}  // namespace spacelist

class SpacePage : public Page, public GoSource {
    Q_OBJECT
public:
    explicit SpacePage(Settings& s, QWidget* parent = nullptr);
    ~SpacePage() override;

    QString key() const override { return QStringLiteral("space"); }
    QString serverInUse() const override;
    QString title() const override { return QStringLiteral("Storage Analyzer"); }
    QMenu* toolsMenu() override { return m_menu; }
    void goEntries(QList<GoEntry>& to) const override;        // Go to Anything (GoSources.cpp)
    QString statusText() const override;
    QString statusTone() const override;
    bool activityShown() const override { return false; }
    void applyLook() override;
    void setCardsLocked(bool locked) override;
    void resetView() override;
    void saveState() override;
    void unitsChanged() override;
    void focusSearch() override;
    void takeKeyboard() override;
    void selectAll() override;
    QList<Doing> doing() const override;
    void reportJob();                       // the scan, in the window's list of jobs
    std::optional<Unfinished> unfinished() override;
    void stopForQuit() override;
    void log(const QString& text, bool detailed = false) override;

    void serversChanged();
    void connectNow(bool quiet = false);
    void scan();                                                  // only ever called by the button and the menu
    void stopScan();
    void showTab(int tab);                                        // 0: Tree View, 1: File View
    int tab() const;                                              // of these two, also while another tab of StoragePage is open
    QTabBar* takeTabs() const { return m_bar; }                   // for the strip at the top of StoragePage, which adds its own
    void goInto(quint32 folder);
    void goUp();
    void moveToTrash(const std::vector<quint32>& nodes);          // asks first
    void showProperties(const std::vector<quint32>& nodes);
    std::vector<quint32> chosen() const;                          // what the commands act on: the ticked files, or the chosen rows
    // Why these can't be moved to the Trash now, as a sentence; empty: they can.
    QString whyNoTrash(const std::vector<quint32>& nodes) const;
    void showSampleForScreenshot(int tab);                        // a made-up drive of films

    void setInUse(std::function<bool(const QString& server)> f) { m_inUse = std::move(f); }
    // Something else works on these files right now (the Files page): what, as a sentence.
    void setHeld(std::function<QString(const QString& server, const QStringList& paths)> f) { m_held = std::move(f); }

    // For the tests
    core::space::TreePtr tree() const { return m_tree; }
    bool isScanning() const { return m_scanning; }
    bool isBusy() const { return m_scanning || m_connecting || m_moving || m_loading || m_changing; }
    void setAnswer(std::optional<bool> yes) { m_answer = yes; }   // to its questions; none: it asks
    QString lastQuestion() const { return m_question; }
    SpaceMap* map() const { return m_map; }
    Dashboard* board(int tab) const { return tab ? m_fileBoard : m_treeBoard; }
    QMenu* menuFor(const std::vector<quint32>& nodes);            // the right-click menu
    void choosePlace(const QString& place, const QString& title);
    void showDrive(const QString& server, const QString& folder, const QString& title);     // chosen, not scanned (Health and Alerts)
    static QString keptFolder();

signals:
    void serverEdited();
    void serversWanted();
    void serverEditWanted(const QString& name);
    void guideWanted(const QString& page);
    void filesWanted(const QString& server, const QString& path);   // Show in Files

protected:
    void showEvent(QShowEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    struct Place {
        QString path, title;                                      // kWhole: the whole server
    };
    const core::SshProfile* server() const;
    Place place() const;
    void makeTop();
    void makeBoards();
    void makeMenu();
    void connected(bool ok, const QString& error, const core::SshProfile& p);
    void withConnection(std::function<void()> then);              // now, or once it is there
    bool waits() const { return m_connecting && (!m_quiet || m_then); }   // for the connection; not while it is only made by itself
    void lookAtDrives();
    void fillPlaces();
    void chooseFolder();
    void loadKept();                                              // the last scan of what is chosen
    void keep();                                                  // ... written, by another thread
    struct Scan;
    void scanned(const Scan& r);
    void setTree(const core::space::TreePtr& t, bool same);       // same: only something gone or back
    void change(const std::vector<quint32>& nodes, bool gone);
    void choose(quint32 node, QObject* from);
    void showHead();
    void showTop();                                               // the button, the age, the room on the drive
    void fitTop();
    void showAll();
    void showBottom();
    void findFiles();                                             // the File View's list, for its filter
    void undoTrash(const QList<core::remote::TrashItem>& items, const std::vector<quint32>& nodes, const QString& what);
    QString placeOnServer() const;                                // "Media_10 on Media Server"
    QString nameOf(quint32 node) const;
    QString named(const std::vector<quint32>& nodes) const;       // "Metropolis (1927)", "3 items"
    bool commandKey(class QKeyEvent* e, bool tryOnly);
    void run(const QString& what);                                // one of the menu's commands, by its name
    QString home() const;
    void saveSettingsSoon();

    Settings& m_s;
    SshConnection* m_conn;
    QMenu* m_menu;
    std::function<bool(const QString&)> m_inUse;
    std::function<QString(const QString&, const QStringList&)> m_held;
    bool m_connecting = false, m_quiet = false, m_open = false, m_firstTime = false, m_asksSecret = false, m_signedIn = false, m_sample = false;
    QString m_error;
    std::function<void()> m_then;                                 // once it is connected

    core::space::TreePtr m_tree;
    SpaceColors m_colors;
    QList<core::facts::Drive> m_drives;                           // of the connected server
    QString m_drivesOf;
    bool m_scanning = false, m_loading = false, m_moving = false, m_changing = false;
    QString m_doing;                                              // "Moving Metropolis (1927) to the Trash"
    std::shared_ptr<std::atomic_bool> m_stopScan;
    std::shared_ptr<std::atomic<qint64>> m_found;                 // files counted so far
    QElapsedTimer m_since;
    quint64 m_loadNumber = 0, m_findNumber = 0;
    quint32 m_chosen = core::space::kNone;
    bool m_choosing = false;
    std::optional<bool> m_answer;
    QString m_question;

    PathCombo *m_servers, *m_places;
    QPushButton* m_scan;
    ElideLabel* m_age;
    QToolButton* m_closed;                                        // "3 folders couldn't be read"
    QLabel *m_used, *m_free, *m_total;
    SpaceBar* m_room;
    Notice* m_notice;
    QWidget* m_work;
    QTabBar* m_bar;
    QStackedWidget* m_stack;
    Dashboard *m_treeBoard, *m_fileBoard;
    ListTable *m_folders, *m_types, *m_files;
    spacelist::TreeModel* m_folderRows;
    spacelist::TypesModel* m_typeRows;
    spacelist::FilesModel* m_fileRows;
    SpaceMap* m_map;
    SpaceHead *m_mapHead, *m_filesHead;
    QCheckBox* m_tickAll;
    SearchBox* m_filter;
    QComboBox* m_only;
    pagetable::EmptyText* m_noFiles;
    core::space::Biggest m_biggest;
    QFrame* m_bottomBar;
    ElideLabel* m_bottom;
    QPushButton *m_show, *m_trash;
    QTimer m_tick, m_ageTimer, m_findTimer, m_saveTimer;
};
