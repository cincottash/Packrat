// The VPN page (System > VPN): one VPN at a time, chosen at the top. ExpressVPN and Windscribe have a page laid out as
// ExpressVPN's own app is (VpnView); the user's own WireGuard, OpenVPN and Windows VPNs are in a list (OwnVpnView). Each
// is made when it is shown for the first time, and nothing is asked of a VPN's tool before that.
#pragma once

#include "Page.h"
#include "Settings.h"
#include "core/Vpn.h"

#include <QElapsedTimer>
#include <QTimer>

class ExpressVpn;
class OwnVpns;
class OwnVpnView;
class QComboBox;
class QLabel;
class QPushButton;
class QStackedWidget;
class VpnClient;
class VpnView;
class Windscribe;

class VpnPage : public Page {
    Q_OBJECT
public:
    explicit VpnPage(Settings& s, QWidget* parent = nullptr);
    ~VpnPage() override;

    QString key() const override { return QStringLiteral("vpn"); }
    QString title() const override { return QStringLiteral("VPN"); }
    QMenu* toolsMenu() override { return m_menu; }
    QString statusText() const override;
    QString statusTone() const override;
    bool hasCards() const override { return true; }        // also before the first of them is made
    bool activityShown() const override { return false; }
    void resetView() override;
    void saveState() override;
    void applyLook() override;
    void unitsChanged() override;
    void focusSearch() override;
    void log(const QString& text, bool detailed = false) override;

    QString chosen() const;                                // express, windscribe, own
    void choose(const QString& which);
    ExpressVpn& express() const { return *m_express; }
    Windscribe& windscribe() const { return *m_windscribe; }
    OwnVpns& own() const { return *m_own; }
    VpnView* view(const QString& which);                   // express or windscribe; made now if it wasn't yet
    OwnVpnView* ownView();
    void look();                                           // asks the chosen one how it is
    void power(bool on);                                   // connects or disconnects it
    void addVpn();
    QString addFile(const QString& file);                  // a WireGuard or OpenVPN file; empty, or why not
    struct Now {                                           // for the Overview page
        bool known = false, on = false, busy = false;
        QString name, state, place;
    };
    Now now() const;
    void count();                                          // the time it was on, since the last call
    void showSampleForScreenshot(const QString& which, const QString& tab, const QString& state);

signals:
    void vpnChanged();

protected:
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    VpnClient* client(const QString& which) const;         // nullptr: the user's own
    QString onNow(QString* name = nullptr) const;          // which one is connected; empty: none that is known of
    void showChosen();
    void showTop();
    void showWeek();
    void say(const QString& text);
    void saveSettingsSoon();
    void keepLine(const QString& text);

    Settings& m_s;
    ExpressVpn* m_express;
    Windscribe* m_windscribe;
    OwnVpns* m_own;
    QMenu* m_menu;
    QComboBox* m_which;
    QLabel *m_said, *m_pill;
    QPushButton* m_customize;
    QStackedWidget* m_stack;
    VpnView *m_expressView = nullptr, *m_windscribeView = nullptr;
    OwnVpnView* m_ownView = nullptr;
    QTimer m_saveTimer, m_saidTimer, m_countTimer;
    QElapsedTimer m_counted, m_saved;
    QStringList m_lines;                                   // what happened, for the Activity card
    bool m_sample = false;
};
