// The Console page (System > Console): SSH terminals to the servers, one tab each, as in a terminal app. A session
// runs on its own thread; the window never waits on the network.
#pragma once

#include "Page.h"
#include "Settings.h"
#include "core/Ssh.h"

class Notice;
class QComboBox;
class QLabel;
class QPushButton;
class QTabWidget;
class TerminalWidget;

class ConsolePage : public Page {
    Q_OBJECT
public:
    explicit ConsolePage(Settings& s, QWidget* parent = nullptr);
    ~ConsolePage() override;

    QString key() const override { return QStringLiteral("console"); }
    QString title() const override { return QStringLiteral("Console"); }
    QMenu* toolsMenu() override { return m_menu; }
    QString badge() const override;
    QString statusText() const override;
    QString statusTone() const override;
    void applyLook() override;
    bool activityShown() const override { return false; }
    void focusSearch() override {}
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
    struct First {                    // what a session starts with
        QString folder, command, typed;
    };
    void openTab(const core::SshProfile& p, const QString& title, const First& first);
    int running() const;              // sessions that haven't ended
    // It has ended, or didn't come about: said there and shown on the tab; Enter connects again.
    void ended(TerminalWidget* term, const QString& why, const core::SshProfile& p, const QString& secret, bool accept, First first);
    void start(TerminalWidget* term, const core::SshProfile& p, const QString& secret, bool accept, const First& first, int round, bool keep = false);
    void closeTab(int index);

    Settings& m_s;
    QMenu* m_menu = nullptr;
    QComboBox* m_servers = nullptr;
    QPushButton* m_openBtn = nullptr;
    QTabWidget* m_tabs = nullptr;
    Notice* m_empty = nullptr;
    QLabel* m_note = nullptr;
};
