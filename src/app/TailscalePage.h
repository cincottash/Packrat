// The Tailscale page (System > Tailscale): the user's whole Tailscale network, as Tailscale's website shows it: machines,
// services, DNS, users, access rules, the change log and the settings. Without a key it shows the machines this computer
// knows; with one (made on Tailscale's website once) everything, and it can change what the website can.
#pragma once

#include "GoSource.h"
#include "Page.h"
#include "Settings.h"
#include "Tailnet.h"

#include <QElapsedTimer>
#include <QTimer>

class MachinesTab;
class QFrame;
class QLabel;
class QPushButton;
class QStackedWidget;
class QTabBar;
class QToolButton;
class TailTab;

class TailscalePage : public Page, public GoSource {
    Q_OBJECT
public:
    enum Tab { Machines, Services, Dns, Users, Rules, Log, Options, TabCount };

    explicit TailscalePage(Settings& s, QWidget* parent = nullptr);
    ~TailscalePage() override;

    QString key() const override { return QStringLiteral("tailscale"); }
    bool leadTo(const fixes::Place& p) override;              // (FixPlaces.cpp)
    QString title() const override { return QStringLiteral("Tailscale"); }
    QMenu* toolsMenu() override { return m_menu; }
    void goEntries(QList<GoEntry>& to) const override;        // Go to Anything (GoSources.cpp)
    QString statusText() const override;
    QString statusTone() const override;
    bool activityShown() const override { return false; }
    void applyLook() override;
    void resetView() override;
    void saveState() override;
    void focusSearch() override;
    std::optional<Unfinished> unfinished() override;
    void log(const QString& text, bool detailed = false) override;    // the line at the bottom

    void refreshAll();
    void serversChanged();
    void lookForGuide();                                              // the guide is open: this computer's state, asked now and then
    bool keepsKey();                                                  // the user gave it a key (the page may not have been opened yet)
    void showStatus(const core::TailscaleStatus& s);                  // what this computer's Tailscale says
    void showTab(int tab);
    Tailnet& net() { return *m_net; }
    MachinesTab* machines() const { return m_machines; }
    TailTab* tab(int i) const { return m_tabs.value(i); }
    void connectWithKey();                                            // the dialog for the key
    void showSampleForScreenshot(int tab);                            // --tailscale-sample: a made-up network

signals:
    void serverEdited();
    void openConsole(const core::SshProfile& server, const QString& folder);

protected:
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;

private:
    void lookHere();                                                  // `tailscale status` and this computer's own settings
    void upDown(bool up);
    void startOrStop();                                               // Start Tailscale; while it starts: Stop Waiting
    void setPref(const QString& flag, const QString& done);           // `tailscale set <flag>`
    void fillMine();                                                  // the This Computer menu
    void showTop();
    void showBottom();
    void say(const QString& text, bool problem);                      // what a click came to: in a bubble; a problem in the bottom line too, until the next step
    void progress(const QString& text);                               // what goes on right now: in the bottom line
    void takeKeyAway();
    void saveSettingsSoon();

    Settings& m_s;
    Tailnet* m_net;
    QMenu* m_menu;
    QJsonObject m_prefs;                                              // `tailscale debug prefs`; empty: not known
    bool m_shownOnce = false;
    int m_keyKept = -1;                                               // keepsKey(): not looked yet
    QElapsedTimer m_guideLooked;
    bool m_sample = false;
    QLabel *m_dot, *m_state, *m_me;
    QPushButton* m_start;                                             // Start Tailscale; Stop Waiting while it starts
    bool m_startedHere = false;
    QPushButton *m_up, *m_down, *m_site;
    QPushButton *m_exit, *m_shields;                                  // states of this computer that are easily forgotten; a click ends them
    QToolButton* m_mine;
    QFrame* m_banner;
    QLabel* m_bannerText;
    QPushButton* m_bannerButton;
    QTabBar* m_bar;
    QStackedWidget* m_stack;
    QList<TailTab*> m_tabs;
    MachinesTab* m_machines;
    QLabel* m_read;
    QToolButton* m_keyButton;
    QPushButton* m_refresh;
    QString m_said;                                                   // shown in the bottom line for a while
    bool m_saidProblem = false;
    QTimer m_saidTimer, m_again, m_minute, m_saveTimer;
};
