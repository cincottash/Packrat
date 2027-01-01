// The Docker page (System > Docker): the containers, Compose stacks, images, volumes and networks of one of the user's
// servers. It works over SSH with the server's own `docker` program, so nothing has to be opened or installed there.
#pragma once

#include "DockerHost.h"
#include "GoSource.h"
#include "Page.h"
#include "Settings.h"

#include <QTimer>

#include <functional>

class ComposeEditor;
class ContainersTab;
class DockerTab;
class ElideLabel;
class FactsLine;
class Notice;
class PathCombo;
class QFrame;
class QLabel;
class QPushButton;
class QStackedWidget;
class QTabBar;
class StacksTab;

class DockerPage : public Page, public GoSource {
    Q_OBJECT
public:
    enum Tab { Containers, Stacks, Images, Volumes, Networks, TabCount };

    explicit DockerPage(Settings& s, QWidget* parent = nullptr);
    ~DockerPage() override;

    QString key() const override { return QStringLiteral("docker"); }
    QString serverInUse() const override;
    QString title() const override { return QStringLiteral("Docker"); }
    QMenu* toolsMenu() override { return m_menu; }
    void goEntries(QList<GoEntry>& to) const override;        // Go to Anything (GoSources.cpp)
    QString badge() const override;                                   // how many containers need attention
    QString statusText() const override;
    bool isConnected() const;
    QString statusTone() const override;
    bool activityShown() const override { return false; }
    void applyLook() override;
    void resetView() override;
    void saveState() override;
    QList<Doing> doing() const override;
    void reportJobs();                                     // downloads, updates and cleaning up, in the window's list of jobs
    void focusSearch() override;
    void unitsChanged() override;
    std::optional<Unfinished> unfinished() override;
    void log(const QString& text, bool detailed = false) override;    // the line at the bottom

    void serversChanged();
    void connectNow(bool quiet = false);      // quiet: with what's saved, asking nothing (the page opened again)
    void disconnectNow();
    void refreshAll();
    void cleanUp();
    void showTab(int tab);
    DockerHost& docker() { return *m_docker; }
    DockerTab* tab(int i) const { return m_tabs.value(i); }
    void showSampleForScreenshot(int tab);    // a made-up server

    // Is another page connected to that server already? Then this one connects by itself, too.
    void setInUse(std::function<bool(const QString& server)> f) { m_inUse = std::move(f); }

signals:
    void serverEdited();
    void serversWanted();                     // to add one
    void serverEditWanted(const QString& name);
    void guideWanted(const QString& page);
    void openConsole(const core::SshProfile& server, const QString& folder);
    void openInside(const core::SshProfile& server, const QString& container, const QString& command);

protected:
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    const core::SshProfile* server() const;   // the chosen one
    void connected(bool ok, const QString& error, const core::SshProfile& p);
    void editFile(const core::docker::Stack& s);
    void newStack();
    void openEditor(ComposeEditor* e);
    void showAll();                           // the top, the notice or the tabs, the bottom
    void showBottom();
    void say(const QString& text, bool problem);
    void saveSettingsSoon();
    QStringList knownStacks(const QString& server) const;
    void keepStacks();

    Settings& m_s;
    SshConnection* m_conn;
    DockerHost* m_docker;
    QMenu* m_menu;
    bool m_connecting = false, m_connectedHere = false, m_firstTime = false, m_asksSecret = false, m_signedIn = false, m_sample = false, m_checkedHere = false, m_refreshing = false;
    std::function<bool(const QString&)> m_inUse;
    QString m_error;                          // why it couldn't connect
    QLabel *m_dot, *m_state;
    FactsLine* m_facts;
    PathCombo* m_servers;
    QPushButton *m_connect, *m_disconnect;
    QFrame* m_banner;
    QLabel* m_bannerText;
    Notice* m_notice;
    QWidget* m_work;
    QTabBar* m_bar;
    QStackedWidget* m_stack;
    QList<DockerTab*> m_tabs;
    ContainersTab* m_containers;
    StacksTab* m_stacks;
    ElideLabel* m_bottom;
    QPushButton *m_stop, *m_clean, *m_check, *m_refresh;
    void sayWrong(const QString& text);
    static constexpr int kWrongStays = 10000; // ms
    QTimer m_wrongGoes;
    QString m_wrong;                          // what didn't work: in the bottom line for a moment, or until something else is done
    QTimer m_again, m_loadTimer, m_lost, m_saveTimer;
};
