// The Console page (System > Console): SSH terminals to the servers, one tab each, as in a terminal app. A session
// runs on its own thread; the window never waits on the network.
#pragma once

#include "GoSource.h"
#include "Page.h"
#include "Settings.h"
#include "core/Ssh.h"

#include <QTimer>

class FileTabs;
class Notice;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class TerminalWidget;

class ConsolePage : public Page, public GoSource {
    Q_OBJECT
public:
    explicit ConsolePage(Settings& s, QWidget* parent = nullptr);
    ~ConsolePage() override;

    QString key() const override { return QStringLiteral("console"); }
    QString title() const override { return QStringLiteral("Console"); }
    QMenu* toolsMenu() override { return m_menu; }
    void goEntries(QList<GoEntry>& to) const override;        // Go to Anything (GoSources.cpp)
    QString badge() const override;
    QString statusText() const override;
    QString statusTone() const override;
    void applyLook() override;
    bool activityShown() const override { return false; }
    void focusSearch() override;
    bool eventFilter(QObject* o, QEvent* e) override;
    void takeKeyboard() override;     // to the terminal of the tab shown
    void log(const QString& text, bool detailed = false) override;

    void serversChanged();
    void openSession(const core::SshProfile& p, const QString& folder = QString());
    // A session that runs this and ends with it: a shell inside a container.
    void openCommand(const core::SshProfile& p, const QString& title, const QString& command);
    // A session with this typed in after its prompt, for the user to press Enter (the guide's commands).
    void openTyped(const core::SshProfile& p, const QString& text);
    int sessionCount() const;         // tabs, ended ones too

signals:
    void serversWanted();             // to add one
    void guideWanted(const QString& page);

private:
    void showEmpty();
    void showLock();                  // the line that says what Read Only doesn't cover, at a session on such a server
    struct First {                    // what a session starts with
        QString folder, command, typed;
    };
    void openTab(const core::SshProfile& p, const QString& title, const First& first);
    int running() const;              // sessions that haven't ended
    // It has ended, or didn't come about: said there and shown on the tab; Enter connects again.
    void ended(TerminalWidget* term, const QString& why, const core::SshProfile& p, const QString& secret, bool accept, First first);
    void start(TerminalWidget* term, const core::SshProfile& p, const QString& secret, bool accept, const First& first, int round, bool keep = false);
    void closeTab(int index, bool ask = true);
    void showTab(int index);
    void tabMenu(int index, const QPoint& at);
    void setTextSize(int points);
    void find(int step);              // TerminalScreen::find in the tab shown
    void showFind();                  // the search field: whether there is something to search

    Settings& m_s;
    QMenu* m_menu = nullptr;
    QComboBox* m_servers = nullptr;
    QPushButton* m_openBtn = nullptr;
    FileTabs* m_bar = nullptr;        // the sessions, as the folders in Files
    QStackedWidget* m_tabs = nullptr; // their terminals, in the same order
    Notice* m_empty = nullptr;
    QLabel *m_note = nullptr, *m_found = nullptr;
    QLineEdit* m_find = nullptr;
    QWidget* m_lock = nullptr;
    QLabel* m_padlock = nullptr;
    QTimer m_saveTimer;               // the wheel changes the size many times a second: written once
};
