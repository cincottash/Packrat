// The Network page (System > Network): Tailscale (its tailscale command: this computer and the other machines), DuckDNS
// (update the address, and check where the name points) and Nginx Proxy Manager (its proxy hosts and their
// certificates). The VPN has a page of its own (VpnPage).
#pragma once

#include "Page.h"
#include "Settings.h"
#include "core/Services.h"

#include <QTimer>
#include <functional>
#include <memory>

class QLabel;
class QLineEdit;
class QNetworkAccessManager;
class ActivityLog;
class QPushButton;
class QToolButton;
class QScrollArea;
class QStandardItemModel;
class Cards;
class ListTable;

namespace pagetable {
class EmptyText;
}

class NetworkPage : public Page {
    Q_OBJECT
public:
    explicit NetworkPage(Settings& s, QWidget* parent = nullptr);
    ~NetworkPage() override;

    QString key() const override { return QStringLiteral("network"); }
    bool leadTo(const fixes::Place& p) override;              // (FixPlaces.cpp)
    QString title() const override { return QStringLiteral("Network"); }
    QMenu* toolsMenu() override { return m_menu; }
    QString statusText() const override;
    void applyLook() override;
    QString statusTone() const override;
    void setActivityShown(bool shown) override;
    bool activityShown() const override;
    void resetView() override;
    void saveState() override;
    void log(const QString& text, bool detailed = false) override;

    void refreshAll(bool wanted = false);
    void serversChanged();              // the Files page's servers changed
    void showTailscale(const core::TailscaleStatus& s);   // fills the card and the list
    static QString tailscaleTool();
    static void setTailscaleTool(const QString& path);    // tests: likewise; "-": as if it weren't installed

signals:
    void serverEdited();                // a server got its Tailscale address here

protected:
    void showEvent(QShowEvent* e) override;

private:
    QWidget* buildLeft();
    QWidget* buildRight();
    QWidget* buildBottom();
    void run(const QString& program, const QStringList& args, int timeoutMs,
             std::function<void(int code, QString out, QString err)> done);
    void tailscaleStatus();
    void tailscaleUpDown(bool up);
    void showTailscaleStart();          // Start Tailscale, or Stop Waiting while it starts
    void useForServer(const QString& server, const QString& machine, const QString& address);   // without an address: not through Tailscale
    void fillMachines(QMenu* m, const core::SshProfile& server);          // Use for Server: the machines it can be
    QList<core::TailscaleDevice> couldBeServers() const;                  // the others, without the phones
    void showServerLink();
    void sayTailscale(const QString& text, const QString& whyNot);
    void duckUpdate();
    void duckCheck();
    void npmLoad(bool asked);           // asked: by its button, so the field that is wrong gets the cursor
    void showHosts(const QList<core::ProxyHost>& list);
    std::shared_ptr<void> asking();     // something is being asked until the last copy of this is gone (for Refresh All)
    void showAsking();
    void alignForms();                  // the fields of the two forms begin at the same place
    void logError(const QString& text);                   // it is said beside its button already
    void saveSettingsSoon();

    Settings& m_s;
    Cards* m_cards = nullptr;
    QMenu* m_menu = nullptr;
    QNetworkAccessManager* m_net = nullptr;
    core::TailscaleStatus m_ts;
    bool m_shownOnce = false;

    QScrollArea* m_leftScroll = nullptr;
    QLabel* m_tsState = nullptr;
    QStringList m_tsLines;              // what it says when Tailscale answers, and the color of its dot
    QString m_tsTone;
    QPushButton* m_tsUp = nullptr;
    QPushButton* m_tsDown = nullptr;
    QPushButton* m_tsService = nullptr;
    QToolButton* m_tsUse = nullptr;
    QLabel* m_tsServer = nullptr;
    bool m_startedHere = false;         // Start Tailscale was clicked on this page: what came of it is said here
    ListTable* m_devices = nullptr;
    QStandardItemModel* m_deviceModel = nullptr;
    pagetable::EmptyText* m_devicesEmpty = nullptr;
    QLineEdit* m_duckDomains = nullptr;
    QLineEdit* m_duckToken = nullptr;
    QLabel* m_duckState = nullptr;
    int m_duckRun = 0;                  // only the last question's answer counts
    QLineEdit* m_npmUrl = nullptr;
    QLineEdit* m_npmEmail = nullptr;
    QLineEdit* m_npmPassword = nullptr;
    QLabel* m_npmState = nullptr;
    QPushButton* m_npmButton = nullptr;
    QList<QLabel*> m_formLabels;
    ListTable* m_hosts = nullptr;
    QStandardItemModel* m_hostModel = nullptr;
    pagetable::EmptyText* m_hostsEmpty = nullptr;
    QPushButton* m_refresh = nullptr;
    int m_asking = 0;
    bool m_refreshing = false, m_refreshWanted = false;   // wanted: by a click or F5, so its end is said
    std::shared_ptr<bool> m_here = std::make_shared<bool>(true);
    ActivityLog* m_log = nullptr;
    QTimer m_saveTimer;
};
