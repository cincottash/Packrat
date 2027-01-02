// The window: a sidebar of pages grouped as Sources (YouTube, Torrents), Library (Staging, Transfer, Server) and
// System (Console, Network); the page shown; the menus (File, Edit, View, Go, Tools, Settings, Help), the themes,
// Window Opacity, the units and the header with the page's status. A right-click on a command in a menu changes its
// keyboard shortcut there (Shortcuts).
#pragma once

#include "Fixes.h"
#include "Settings.h"

#include <QHash>
#include <QKeySequence>
#include <QMainWindow>
#include <QMenu>
#include <QPointer>
#include <QTimer>

#include <functional>
#include <memory>

class JobsButton;
class JobsView;
class QAction;
class QActionGroup;
class QCheckBox;
class QLabel;
class QListWidget;
class QListWidgetItem;
class QMenu;
class QSlider;
class FilmPage;
class Player;
class QStackedWidget;
class QToolButton;
class QVariantAnimation;
class GoBox;
class GoWindow;
class IconButton;
class Page;
class PanelEdge;
class Shortcuts;
namespace themes { struct Theme; }
class StagingPage;
class YouTubePage;
struct Command;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    // more: the other pages (Server, Transfer, Console...), placed in the sidebar by their key.
    MainWindow(Settings& s, YouTubePage* youtube, StagingPage* staging, const QList<Page*>& more = {}, QWidget* parent = nullptr);
    ~MainWindow() override;
    void goTo(const fixes::Place& place);      // where something is put right (Fixes.h): a window, or a page and its field
    Player* player() const { return m_player; }
    void showFilm(const QString& key);                    // the film that plays, on the page it belongs to

    YouTubePage* youtube() const { return m_youtube; }
    StagingPage* staging() const { return m_staging; }
    void showPage(const QString& key);
    QString currentPage() const;
    void log(const QString& text);             // a line in the Activity log of the page shown
    void trouble(const QString& text);         // the same in red, and as a message over the page
    void changeDataFolder();
    static constexpr int kSidebarWidth = 200;   // the sidebar's usual width (double-click on its edge: back to it)
    void setSidebarWidth(int px, bool save);   // kept (save) or only shown while its edge is dragged
    void setSidebarShown(bool shown, bool slide);   // folded away or back (kept); slide: over 180 ms
    bool sidebarShown() const { return !m_s.sidebarHidden && !m_sidebarNoRoom; }
    static QRect firstGeometry(const QRect& screen);   // the window at the first start, on a screen with this free room
    PanelEdge* sidebarEdge() const { return m_sidebarEdge; }
    Shortcuts* shortcuts() const { return m_shortcuts; }
    GoBox* go() const { return m_go; }        // Go to Anything (Ctrl+K)
    JobsButton* jobsButton() const { return m_jobsBtn; }
    JobsView* jobsView() const { return m_jobsView; }

    // Closing the window leaves the app beside the clock, if the user wants that (Settings > Notifications) and there is such a place.
    bool staysBesideTheClock() const;
    bool isAway() const { return m_away; }     // it is there now
    void comeBack();                           // the window, in front
    void quit();                               // really: asks about what isn't finished, as closing the window does

    // A command's shortcut, changed as the Settings window's Keyboard Shortcuts page does it: an error to show
    // (keys another command uses), or empty when done.
    QString changeShortcut(const QString& id, const QKeySequence& keys);
    // Tests: not interactive, a right-click on a command makes its shortcut menu without opening it
    // (shortcutMenuMade()), and Change Shortcut… takes the keys from setShortcutForTests() instead of a window.
    void setInteractive(bool on) { m_interactive = on; }
    void setShortcutForTests(const QKeySequence& keys) { m_testShortcut = keys; }
    QMenu* shortcutMenuMade() const { return m_shortcutMenuMade; }
    QString lastShortcutError() const { return m_lastShortcutError; }

protected:
    void closeEvent(QCloseEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    bool eventFilter(QObject* watched, QEvent* e) override;

private:
    friend class GoWindow;                     // what the window has for Go to Anything
    void buildGo(QMenu* menu);
    void buildMenus();
    void buildUnitsMenu(QMenu* view);
    void unitsChanged();
    QWidget* buildHeader();
    QWidget* buildSidebar();
    int sidebarWidth() const;                  // its own width (less in a narrow window), also while it's folded away
    int usualSidebarWidth() const;
    int sidebarMost() const;
    void showSidebarWidth(int px);
    void setSidebarRoom(int px);
    void placeSidebar(bool slide);
    void updateSidebarButton();                // its icon, and its tooltip: what it does now, and its keys
    void fitSidebar();                         // folded away while the window is too narrow for it and the page
    void fitLeast();                           // the window's least width
    int pagesNeed(bool good = false) const;   // the widest page's width with nothing cut off (good: and names whole)
    void addPage(Page* page, QListWidgetItem* item);
    void pageChanged();
    void updateHeader();
    void updateBadges();

    QAction* addThemeAction(QMenu* menu, const QString& text, const QString& key);
    void applyTheme();
    void previewTheme(const QString& key);
    void showThemePreview(const themes::Theme& t);
    void endThemePreview();
    void applyOpacity();
    bool followsOpacity(const QWidget* w) const;
    void resetView();
    void resetLayout();
    void showReset();                        // whether there is something for it to do
    void about();
    void saveSettingsSoon();
    void buildTray();                        // the icon beside the clock and its menu
    void updateTray();
    void goAway();

    QMenu* shortcutMenu(Command* c, QWidget* parent);   // the small menu of a right-clicked command
    void askShortcut(Command* c);

    Settings& m_s;
    YouTubePage* m_youtube;
    StagingPage* m_staging;
    QList<Page*> m_pages;
    QHash<Page*, QListWidgetItem*> m_items;
    QHash<Page*, QAction*> m_toolsMenus;     // Tools > <page>: enabled only while the page is shown
    Shortcuts* m_shortcuts = nullptr;

    QListWidget* m_sidebar = nullptr;
    bool m_sidebarChanged = false;           // the page was changed by the click on the sidebar that is still going on
    QStackedWidget* m_stack = nullptr;
    Player* m_player;
    FilmPage* m_film = nullptr;                           // made with the first film of Files or Staging
    QLabel* m_pageTitle = nullptr;
    QLabel* m_pill = nullptr;
    QLabel* m_samplePill = nullptr;
    JobsButton* m_jobsBtn = nullptr;         // everything all pages are doing (Jobs)
    JobsView* m_jobsView = nullptr;
    QAction* m_jobsAct = nullptr;
    QMenu* m_trayMenu = nullptr;
    QAction* m_trayPause = nullptr;
    std::function<void()> m_trayHead;        // its first line, as it is now
    bool m_away = false, m_quits = false;
    QList<QPointer<QWidget>> m_awayToo;      // other windows that were open, for when it comes back
    QToolButton* m_notKept = nullptr;

    QMenu* m_viewMenu = nullptr;
    QActionGroup* m_themeGroup = nullptr;
    QActionGroup* m_dataUnitGroup = nullptr;
    QActionGroup* m_speedUnitGroup = nullptr;
    QActionGroup* m_averageGroup = nullptr;
    QAction* m_showLogAct = nullptr;
    QAction* m_detailedAct = nullptr;
    QAction* m_topAct = nullptr;
    QAction* m_lockAct = nullptr;
    QAction* m_snapAct = nullptr;            // Snap Cards to Each Other
    QAction* m_resetAct = nullptr;
    QToolButton* m_resetBtn = nullptr;       // Reset Layout, beside it: the cards of the page shown
    QTimer m_resetSoon;
    QCheckBox* m_lockBox = nullptr;          // Lock Cards in plain sight, in the header (the same as m_lockAct)
    QAction* m_sidebarAct = nullptr;
    IconButton* m_sidebarBtn = nullptr;      // in the header, at the left: folds the sidebar away and back
    QWidget* m_sidebarHolder = nullptr;      // the sidebar's place in the window (a SidebarHolder)
    QPointer<QVariantAnimation> m_sidebarSlide;
    PanelEdge* m_sidebarEdge = nullptr;
    QTimer m_fitSidebarSoon;
    bool m_sidebarNoRoom = false;           // folded away by fitSidebar() (not the user's choice, so not kept)
    int m_least = 0;                         // the narrowest it may get (Linux: set as its limit only near that)
    bool m_sidebarAnyway = false;            // brought back in a window too narrow for it: stays
    QSlider* m_opacitySlider = nullptr;
    QLabel* m_opacityValue = nullptr;
    QHash<QString, QAction*> m_goActions;
    GoBox* m_go = nullptr;
    std::unique_ptr<GoWindow> m_goWindow;
    QAction *m_goAct = nullptr, *m_goToo = nullptr;   // m_goToo: Ctrl+Shift+K, for where Ctrl+K is the terminal's
    IconButton* m_goBtn = nullptr;            // in the header, beside the sidebar's

    QTimer m_saveTimer;
    QTimer m_themePreviewTimer;
    QString m_themePreviewing;
    QString m_themeUsed;                         // the key of the one the whole app has
    QList<QWidget*> m_previewParts;              // what shows the theme pointed at now; empty: no preview
    QWidget* m_header = nullptr;
    QHash<int, bool> m_effectsDefault;

    QPointer<QMenu> m_shortcutMenuMade;      // by the last right-click on a command
    bool m_interactive = true;
    QKeySequence m_testShortcut;
    QString m_lastShortcutError;
};
