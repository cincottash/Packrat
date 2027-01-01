// The Settings window (the Settings menu). Changes apply at once; OK keeps them, Cancel (and Escape, and the close
// button) puts back what this window changed since it opened. Reset to Defaults… puts this window's options back
// to their defaults (Cancel still undoes that too).
#pragma once

#include "Settings.h"

#include <QDialog>
#include <functional>

class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QStackedWidget;
class QTableWidget;
class QTreeWidget;
class Net;
class Notice;
class Shortcuts;
class Tools;

class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    // In the order of the list at the left. From FolderPage to ToolsPage: the parts of YouTube.
    enum Page { ServersPage, FolderPage, NewChannelsPage, DownloadsPage, SignInPage, ToolsPage, JellyfinPage, PlayingPage, NotificationsPage, ShortcutsPage, PageCount };
    static QString pageName(Page p);         // "Downloads", as in the list
    static bool isYouTubes(Page p) { return p >= FolderPage && p <= ToolsPage; }
    // What the Servers page has done: by the Files page, in windows of its own, at once (Cancel here doesn't undo it).
    struct ServerWork {
        std::function<void(QWidget* over)> add;
        std::function<void(const QString& name, QWidget* over)> edit, remove;
        std::function<void(const QString& name)> use;
    };
    void setServerWork(const ServerWork& w);
    // tools and net may be nullptr (the sample engine, pictures): their buttons are then disabled. shortcuts: the
    // menu commands' keys (nullptr: the Keyboard Shortcuts page says they're changed in the main window).
    SettingsDialog(Settings& s, bool sample, std::function<void()> changed, Tools* tools, Net* net, QWidget* parent = nullptr,
                   Shortcuts* shortcuts = nullptr);
    void showPage(Page p);
    Page page() const;
    void showOption(const QString& name);    // with the keyboard on it: "Check for New Videos"
    // Every page of this window (no name) and every option on it, as it is now (Go to Anything).
    struct Option {
        int page = 0;
        QString pageName, name, value;       // "YouTube, Downloads", "Check for New Videos", "Every Day"
    };
    static QList<Option> options(const Settings& s);
    QString jellyfinKey() const { return m_key; }
    bool keyChanged() const { return m_key != m_keyAtStart; }
    // Every option of this window back to its default (keyboard shortcuts too); asks first when ask is true.
    void resetToDefaults(bool ask = true);
    QString message() const;                 // the line above the buttons (what Reset did, a shortcut problem)

    void accept() override;
    void reject() override;

private:
    QWidget* serversPage();
    void fillServers();
    void updateServerButtons();
    QString chosenServer() const;
    QWidget* folderPage();
    QWidget* newChannelsPage();
    QWidget* downloadsPage();
    QWidget* playingPage();
    QWidget* jellyfinPage();
    QWidget* signInPage();
    QWidget* toolsPage();
    QWidget* notificationsPage();
    QWidget* shortcutsPage();
    void fillShortcuts();
    void filterShortcuts();
    void rebuildPages();                     // after a reset: the controls show the values again
    void showMessage(const QString& text, bool problem = false);
    void changed();

    Settings& m_s;
    const Settings m_snapshot;
    bool m_sample;
    std::function<void()> m_changed;
    QListWidget* m_list = nullptr;           // the pages, at the left
    QStackedWidget* m_pages = nullptr;       // in the order of Page
    ServerWork m_work;
    QTableWidget* m_servers = nullptr;
    QPushButton *m_addServer = nullptr, *m_editServer = nullptr, *m_removeServer = nullptr, *m_useServer = nullptr;
    Tools* m_tools = nullptr;
    Net* m_net = nullptr;
    Shortcuts* m_shortcuts = nullptr;
    QString m_key, m_keyAtStart;
    QCheckBox* m_autoUpdate = nullptr;
    QTreeWidget* m_keyList = nullptr;
    Notice* m_noKeys = nullptr;
    QLineEdit* m_keySearch = nullptr;
    QLineEdit *m_folder = nullptr, *m_address = nullptr;
    QLabel* m_message = nullptr;
};
