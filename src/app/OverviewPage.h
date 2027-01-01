// The Overview page (System > Overview): how the user's server is doing and what is going on, as a dashboard of cards the
// user chooses, places and sizes (Dashboard). It asks the server over SSH, with commands that only read (ServerFacts);
// what this app does itself (downloads, torrents, transfers), the VPN, Tailscale and Jellyfin come from their pages.
// Its second tab is Health and Alerts (HealthView), which shows what the watching knows (Alerts).
#pragma once

#include "GoSource.h"
#include "Page.h"
#include "Settings.h"
#include "core/ServerFacts.h"

#include <QElapsedTimer>
#include <QPair>
#include <QPointer>
#include <QTimer>

#include <functional>

class Dashboard;
class HealthView;
class Notice;
class PathCombo;
class QFrame;
class QLabel;
class QPushButton;
class QStackedWidget;
class QTabBar;
class QVBoxLayout;
class SshConnection;

namespace dash {
class Number;
class Rows;
}

class OverviewPage : public Page, public GoSource {
    Q_OBJECT
public:
    explicit OverviewPage(Settings& s, QWidget* parent = nullptr);
    ~OverviewPage() override;

    QString key() const override { return QStringLiteral("overview"); }
    QString serverInUse() const override;
    QString title() const override { return QStringLiteral("Overview"); }
    QMenu* toolsMenu() override { return m_menu; }
    QString statusText() const override;
    QString statusTone() const override;
    QString badge() const override;           // open alerts
    bool activityShown() const override { return false; }
    void resetView() override;
    void unitsChanged() override;
    void log(const QString& text, bool detailed = false) override;

    // The app's other pages: what they are doing (Page::doing) is shown here.
    void setPages(const QList<Page*>& pages);
    struct Side {                             // the VPN, Tailscale: what their pages know
        bool known = false, on = false, busy = false;
        QString state, detail;                // "Connected", "USA - New York"
    };
    void setVpn(std::function<Side()> f) { m_vpn = std::move(f); }
    void setTailscale(std::function<Side()> f) { m_tailscale = std::move(f); }
    struct Watcher {
        QString title, who, detail;           // "The General", "sam on Living Room TV", "26:10 of 1:18:00"
        double share = -1;
        bool paused = false;
    };
    struct Jellyfin {
        bool known = false;                   // signed in and answering
        QString hint;                         // else what to do about it
        QString version, libraries;           // "10.11.0", "1,204 movies, 86 shows"
        QList<Watcher> watching;
    };
    void setJellyfin(std::function<Jellyfin()> f) { m_jellyfin = std::move(f); }

    void serversChanged();
    void connectNow(bool quiet = false);      // quiet: with what's saved, asking nothing (the page opened)
    void disconnectNow();
    void refresh();
    bool isConnected() const { return m_connectedHere; }
    Dashboard* board() const { return m_board; }
    HealthView* health() const { return m_health; }
    enum Tab { DashboardTab, HealthTab };
    void showTab(Tab t);
    void goEntries(QList<GoEntry>& to) const override;        // Go to Anything (GoSources.cpp)
    Tab tab() const;
    const core::facts::Facts& facts() const { return m_facts; }
    void showAll();
    void showSampleForScreenshot();           // a made-up server
    // Tests: these instead of the server's answers.
    void take(const core::facts::Facts& f);
    void take(const core::facts::Sample& s);

signals:
    void serverEdited();
    void serversWanted();                     // to add one
    void serverEditWanted(const QString& name);
    void guideWanted(const QString& page);
    void pageWanted(const QString& key);
    void consoleWanted(const QString& command);   // typed there, not run
    void consoleOnWanted(const QString& server, const QString& command);
    void spaceWanted(const QString& server, const QString& folder, const QString& title);     // Storage Analyzer, of this drive
    void vpnWanted(bool on);
    void lookWanted();                        // the VPN's and Tailscale's pages look again
    void watchingWanted();                    // Jellyfin's page asks who is watching, if it's time to

protected:
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    const core::SshProfile* server() const;
    void connected(bool ok, const QString& error, const core::SshProfile& p);
    void addCards();
    void askFacts();
    void askSample();
    void failedMenu();                        // why a service stopped, and starting it again
    void showHead();
    void showCards();
    void alertsChanged();
    void lookAtServer();
    QPair<QString, QString> watchText() const;
    void fitDrives();
    int m_driveRows = 0;                                 // more rows than the two at the start
    void showParts(const QString& id);
    void saveSettingsSoon();
    dash::Rows* rowsCard(QVBoxLayout* into, int look, const QString& empty = {});

    Settings& m_s;
    SshConnection* m_conn;
    QMenu* m_menu;
    QList<QPointer<Page>> m_pages;
    std::function<Side()> m_vpn, m_tailscale;
    std::function<Jellyfin()> m_jellyfin;
    bool m_firstTime = false, m_asksSecret = false, m_signedIn = false, m_connecting = false, m_connectedHere = false, m_sample = false, m_askedFacts = false, m_askedSample = false;
    QString m_error;
    core::facts::Facts m_facts;
    core::facts::Meter m_meter;
    QElapsedTimer m_lastSample, m_lastFacts;
    bool m_refreshing = false;                // asked for by hand: what comes of it is said

    QLabel *m_dot, *m_name, *m_about;
    QPushButton *m_restart, *m_updates, *m_failed;   // what the server needs; a click leads on
    PathCombo* m_servers;
    QPushButton *m_customize, *m_refresh;
    QFrame* m_banner;
    QLabel* m_bannerText;
    Notice* m_notice;
    Dashboard* m_board;
    QTabBar* m_tabs;
    QStackedWidget* m_stack;
    HealthView* m_health;
    QString m_told;                           // the state and the number that were shown last

    // Each card's parts; null until the card is shown for the first time.
    dash::Rows *m_drives = nullptr, *m_hardware = nullptr, *m_busiest = nullptr, *m_largest = nullptr, *m_heatRows = nullptr, *m_now = nullptr, *m_transfers = nullptr,
               *m_torrents = nullptr, *m_watching = nullptr, *m_people = nullptr, *m_connections = nullptr, *m_containers = nullptr, *m_jellyfinRows = nullptr, *m_tailscaleRows = nullptr,
               *m_updateRows = nullptr, *m_vpnRows = nullptr;
    dash::Number *m_cpu = nullptr, *m_memory = nullptr, *m_heat = nullptr, *m_speed = nullptr, *m_in = nullptr, *m_out = nullptr, *m_up = nullptr, *m_updateNumber = nullptr, *m_vpnState = nullptr;
    QPushButton *m_vpnButton = nullptr, *m_updateButton = nullptr;

    QTimer m_factsTimer, m_sampleTimer, m_ownTimer, m_lost, m_saveTimer;
};
