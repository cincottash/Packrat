// The Network screen: which way the server is reached (home or Tailscale, with how long each takes), Tailscale on this
// phone and on the server, DuckDNS, and Nginx Proxy Manager.
#pragma once

#include "PhoneServer.h"

#include "core/Services.h"

#include <QNetworkAccessManager>
#include <QTimer>
#include <QVariantList>

class PhoneNetwork : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("App.network")
    Q_PROPERTY(QString way READ way WRITE setWay NOTIFY routesChanged)           // auto, address, tailscale
    Q_PROPERTY(QVariantList routes READ routes NOTIFY routesChanged)
    Q_PROPERTY(bool hasTailscaleAddress READ hasTailscaleAddress NOTIFY routesChanged)   // the server, in this app

    Q_PROPERTY(bool tailscaleInstalled READ tailscaleInstalled NOTIFY tailscaleChanged)
    Q_PROPERTY(bool tailscaleOn READ tailscaleOn NOTIFY tailscaleChanged)
    Q_PROPERTY(bool tailscaleBusy READ tailscaleBusy NOTIFY tailscaleChanged)
    Q_PROPERTY(QString tailscaleText READ tailscaleText NOTIFY tailscaleChanged)
    Q_PROPERTY(QString serverCommand READ serverCommand NOTIFY tailscaleChanged)        // what brings Tailscale on there; empty: nothing to do
    Q_PROPERTY(QString serverTailscale READ serverTailscale NOTIFY tailscaleChanged)    // what the server says about its own
    Q_PROPERTY(QString offer READ offer NOTIFY tailscaleChanged)                 // the server's Tailscale name, not used yet

    Q_PROPERTY(QString duckDomain READ duckDomain WRITE setDuckDomain NOTIFY duckChanged)
    Q_PROPERTY(bool duckHasToken READ duckHasToken NOTIFY duckChanged)
    Q_PROPERTY(QString duckText READ duckText NOTIFY duckChanged)
    Q_PROPERTY(int duckState READ duckState NOTIFY duckChanged)                  // 1: right, -1: wrong, 0: not known
    Q_PROPERTY(bool duckBusy READ duckBusy NOTIFY duckChanged)

    Q_PROPERTY(QString npmUrl READ npmUrl NOTIFY npmChanged)
    Q_PROPERTY(QString npmEmail READ npmEmail NOTIFY npmChanged)
    Q_PROPERTY(bool npmHasPassword READ npmHasPassword NOTIFY npmChanged)
    Q_PROPERTY(QString npmText READ npmText NOTIFY npmChanged)
    Q_PROPERTY(QVariantList npmHosts READ npmHosts NOTIFY npmChanged)
    Q_PROPERTY(bool npmBusy READ npmBusy NOTIFY npmChanged)
public:
    PhoneNetwork(PhoneStore& store, PhoneServer& server, QObject* parent = nullptr);

    QString way() const { return m_server.profile().through; }
    void setWay(const QString& w);
    QVariantList routes() const;
    bool hasTailscaleAddress() const { return !m_server.profile().tailscaleHost.isEmpty(); }

    bool tailscaleInstalled() const { return m_installed; }
    bool tailscaleOn() const { return !m_address.isEmpty(); }
    bool tailscaleBusy() const { return m_wanted >= 0; }
    QString tailscaleText() const;
    QString serverTailscale() const { return m_serverText; }
    QString serverCommand() const { return m_serverCommand; }
    QString offer() const;
    QString address() const { return m_address; }             // this phone's in Tailscale's network
    QString serverIp() const { return m_serverIp; }           // the server's there, as it says itself; empty: not asked, or it has none

    QString duckDomain() const { return m_store.text(QStringLiteral("duck_domain")); }
    void setDuckDomain(const QString& d);
    bool duckHasToken() const { return !m_store.secret(QStringLiteral("duckdns-token")).isEmpty(); }
    QString duckText() const { return m_duckText; }
    int duckState() const { return m_duckState; }
    bool duckBusy() const { return m_duckBusy; }

    QString npmUrl() const { return m_store.text(QStringLiteral("npm_url")); }
    QString npmEmail() const { return m_store.text(QStringLiteral("npm_email")); }
    bool npmHasPassword() const { return !m_store.secret(QStringLiteral("npm-password")).isEmpty(); }
    QString npmText() const { return m_npmText; }
    QVariantList npmHosts() const { return m_npmHosts; }
    bool npmBusy() const { return m_npmBusy; }

    // The address in this phone's Tailscale network, from its network interfaces; empty: Tailscale is off. *otherVpn: another
    // VPN is on (Android runs one at a time).
    static QString phoneTailscaleAddress(bool* otherVpn);

    Q_INVOKABLE void measure();                               // how long each address takes to answer
    Q_INVOKABLE void look();                                  // Tailscale here and on the server
    void lookHere();
    void lookAtServer();
    Q_INVOKABLE void turnTailscale(bool on);
    Q_INVOKABLE void openTailscale();
    Q_INVOKABLE void useOffer();                              // the server's Tailscale name becomes its second address
    Q_INVOKABLE void duckCheck();
    Q_INVOKABLE void duckUpdate(const QString& newToken);     // empty: the one kept
    Q_INVOKABLE void npmLoad(const QString& url, const QString& email, const QString& newPassword);

signals:
    void routesChanged();
    void tailscaleChanged();
    void duckChanged();
    void npmChanged();
    void serverStatus(const core::TailscaleStatus& s);        // what the server's Tailscale says
    void said(const QString& text);

private:
    struct Route {
        QString host;
        bool tailscale = false;
        int ms = -2;                                          // -2: not measured, -1: no answer
    };
    void setDuck(const QString& text, int state, bool busy);
    void duckPublicAddress(std::function<void(const QString&)> then);
    void setNpm(const QString& text, bool busy);

    PhoneStore& m_store;
    PhoneServer& m_server;
    QNetworkAccessManager m_net;
    QList<Route> m_routes;
    int m_round = 0;
    bool m_installed = false, m_otherVpn = false;
    QString m_address;                                        // this phone's in Tailscale's network
    int m_wanted = -1;                                        // on (1) or off (0) was asked for and isn't so yet
    int m_waits = 0;
    QTimer m_watch;
    QString m_about;                                          // the server these three are about
    QString m_serverText, m_serverCommand, m_serverName, m_serverIp;
    QString m_duckText, m_npmText;
    int m_duckState = 0;
    bool m_duckBusy = false, m_npmBusy = false;
    QVariantList m_npmHosts;
};
