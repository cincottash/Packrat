// The VPN page (System > VPN): one VPN at a time, chosen at the top. ExpressVPN and Windscribe have a page laid out as
// ExpressVPN's own app is (VpnView); the user's own WireGuard, OpenVPN and Windows VPNs are in a list (OwnVpnView). Each
// is made when it is shown for the first time, and nothing is asked of a VPN's tool before the page is opened. One VPN at a
// time: when another one is on, Connect offers to switch.
#pragma once

#include "GoSource.h"
#include "Page.h"
#include "Settings.h"
#include "core/Vpn.h"

#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>

#include <functional>

class Dashboard;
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

class VpnPage : public Page, public GoSource {
    Q_OBJECT
public:
    explicit VpnPage(Settings& s, QWidget* parent = nullptr);
    ~VpnPage() override;

    QString key() const override { return QStringLiteral("vpn"); }
    bool leadTo(const fixes::Place& p) override;              // (FixPlaces.cpp)
    QString title() const override { return QStringLiteral("VPN"); }
    QMenu* toolsMenu() override { return m_menu; }
    void goEntries(QList<GoEntry>& to) const override;        // Go to Anything (GoSources.cpp)
    QString statusText() const override;
    QString statusTone() const override;
    bool hasCards() const override { return true; }        // also before the first of them is made
    void setActivityShown(bool shown) override;            // the Activity card among the VPN's others, or the one beside the list
    bool activityShown() const override;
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
    void power(bool on);                                   // connects it; or disconnects the one that is on
    void addVpn(const QStringList& files = {});            // the window with the ways to add one; files: dropped on the page, filled in
    Dashboard* board();                                    // the cards that are shown
    QString addFile(const QString& file);                  // a WireGuard or OpenVPN file; empty, or why not
    struct Now {                                           // for the Overview page
        bool known = false, on = false, busy = false;
        QString name, state, place;                        // place: also the user's own VPN that is on, or on its way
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
    QString current() const;                               // the one that counts: the chosen one, unless it's off and another one is on
    struct Other {                                         // a VPN that is on beside another
        QString name;
        std::function<void()> off;
        std::function<bool()> isOff;
    };
    QList<Other> others(const QString& which, const QString& ownKey = {}) const;
    QList<Other> more() const;                             // two at once: those beside the one that counts
    static QString namesOf(const QList<Other>& all);       // "ExpressVPN", "ExpressVPN and Cabin"
    void oneAtATime(const QString& which, const QString& ownKey, const QString& name, std::function<void()> go);
    void switchFrom(const QList<Other>& on, const QString& name, std::function<void()> go);
    void showChosen();
    void showTop();
    void showWeek();
    void heard(const QString& which, const QString& text, bool detailed, bool bad);   // from a VPN's client
    void saveSettingsSoon();
    void keepLine(const QString& text, const QString& tone = {});

    Settings& m_s;
    ExpressVpn* m_express;
    Windscribe* m_windscribe;
    OwnVpns* m_own;
    QMenu* m_menu;
    QComboBox* m_which;
    QLabel* m_pill;                                        // more than one is on
    QPushButton* m_othersOff;                              // ... and this ends the others
    QPushButton* m_customize;
    QStackedWidget* m_stack;
    VpnView *m_expressView = nullptr, *m_windscribeView = nullptr;
    OwnVpnView* m_ownView = nullptr;
    QTimer m_saveTimer, m_countTimer;
    QPointer<QTimer> m_switch;                             // waits until the VPN before is off
    QString m_switchTo, m_switchFrom;                      // "express", "windscribe", "own"; and the names of those that go
    QElapsedTimer m_counted, m_saved;
    QStringList m_lines;                                   // what happened, for the Activity card
    bool m_sample = false;
};
