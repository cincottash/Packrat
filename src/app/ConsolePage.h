// The Console page (System > Console): SSH terminals to the servers, one tab each, as in a terminal app. A session
// runs on its own thread; the window never waits on the network.
#pragma once

#include "GoSource.h"
#include "Page.h"
#include "Settings.h"
#include "core/Ssh.h"

#include <QTimer>

class CardBoard;
class CommandHost;
class CommandsCard;
class FileTabs;
class Notice;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QStackedLayout;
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
    // SAVED COMMANDS: runs one in the session, or only types it in. One that asks first is only ever typed in.
    void runSaved(const QString& id, bool onlyType = false);
    CommandsCard* commands() const { return m_commands; }
    CommandHost* host() const { return m_host; }
    void showSampleForScreenshot();

protected:
    void showEvent(QShowEvent* e) override;

signals:
    void serversWanted();             // to add one
    void guideWanted(const QString& page);

private:
    void showEmpty();
    void showLock();                  // the line that says what Read Only doesn't cover, at a session on such a server
    struct First {                    // what a session starts with
        QString folder, command, typed;
        QString saved = {};           // the name of the saved command that is typed in, checked once more at the prompt
        bool run = false;             // ... with Enter after it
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

    QString serverNow() const;        // of the session shown, else the one chosen above
    TerminalWidget* sessionNow(const QString& server) const;                  // the one shown, if it is on that server and goes on
    void put(const QString& server, const QString& name, const QString& line, bool run);
    void type(TerminalWidget* term, const QString& name, const QString& line, bool run);
    void typedShown();                // the line at the bottom, for the tab shown
    void watchTyped(TerminalWidget* term);   // ... until Enter is pressed there
    void schedule(const QString& id);
    void takeOff(const QString& id, bool remove);                              // out of the server's schedule, and out of the list
    void showOutput(const QString& id);
    void showSigns();                 // how the schedules are, in the list
    void tellRuns(const QString& server);
    void commandsChanged();           // to be saved

    Settings& m_s;
    CardBoard* m_board = nullptr;
    CommandsCard* m_commands = nullptr;
    CommandHost* m_host = nullptr;
    QStackedLayout* m_foot = nullptr; // what the keys do, or what is typed in
    QLabel* m_typed = nullptr;
    QTimer m_lookTimer;               // at the schedules, while the page is seen
    qint64 m_looked = 0;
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
