// One VPN's page, laid out as ExpressVPN's own app is: a rail at the left (VPN, Locations, Speed Test, Protection, Account,
// Settings), the large button with "Protected" at the top, and cards. Every part of the rail is a dashboard of its own:
// its cards are dragged, sized, folded, locked, taken away and added like the Overview's. Windscribe has the same page
// with the parts its tool has.
#pragma once

#include "Settings.h"
#include "VpnClients.h"

#include <QHash>
#include <QWidget>

#include <functional>

class Dashboard;
class ListTable;
class Notice;
class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QStandardItemModel;
class ActivityLog;
class QPushButton;
class QRadioButton;
class QStackedWidget;
class QVBoxLayout;

namespace dash {
class Rows;
}
namespace pagetable {
class EmptyText;
}
namespace vpnparts {
class DataCard;
class Figures;
class Hero;
class PlaceCard;
class PlaceList;
class RailButton;
class SwitchLine;
class WeekCard;
class WorldMap;
}

class VpnView : public QWidget {
    Q_OBJECT
public:
    VpnView(Settings& s, VpnClient* client, QWidget* parent = nullptr);

    VpnClient* client() const { return m_c; }
    Dashboard* board() const;                              // the one that is shown
    QList<Dashboard*> boards() const { return m_boards; }
    void showTab(const QString& id);                       // vpn, locations, speed, protection, account, settings
    QString tab() const { return m_tab; }
    QStringList tabs() const { return m_tabs; }
    bool hasCards() const;                                 // the part that is shown has its cards, not the words why not
    void setDays(const QList<qint64>& seconds, const QStringList& names, int today);   // how long it was on this week
    void refresh();                                        // shows the client's state
    void power();                                          // the large button
    // Every way to connect comes through here (a location, a card): what has to be done first is shown and said instead.
    void connectTo(const QString& id);
    // Other VPNs that are on ("ExpressVPN"): said at the top. leaving: they are being disconnected, and this one is next.
    void setOthers(const QString& names, bool leaving);
    // Asked before this one connects; it runs what it is given, or doesn't. With nothing given: the user gave it up.
    void setGate(std::function<void(std::function<void()>)> gate) { m_gate = std::move(gate); }
    vpnparts::Hero* hero() const { return m_hero; }
    vpnparts::PlaceList* list() const { return m_list; }
    vpnparts::WorldMap* map() const { return m_map; }
    void focusSearch();
    void setLines(const QStringList& lines);               // the Activity card
    void addLine(const QStringList& all, const QString& text, const QString& tone);   // one more: all of them, and the last one with its color

signals:
    void settingsChanged();
    void tabChanged();
    void customizingChanged(bool on);
    void told(const QString& text, const QString& tone, const QString& action, std::function<void()> run);   // Page::tell

protected:
    void resizeEvent(QResizeEvent* e) override;

private:
    Dashboard* addTab(const QString& id, const QString& icon, const QString& name, QWidget* above = nullptr);
    void addMain();
    void addLocations();
    void addSpeed();
    void addProtection();
    void addAccount();
    void addSettings();
    vpnparts::SwitchLine* option(QVBoxLayout* into, const QString& setting, const QString& title, const QString& note);
    vpnparts::SwitchLine* lockLine(QVBoxLayout* into);
    void act();                                            // the button under the state: Start, Sign In ...
    void pass(std::function<void()> go);                   // through the gate
    void tell(const QString& text, const QString& tone = {}, const QString& action = {}, std::function<void()> run = {}) { emit told(text, tone, action, std::move(run)); }
    void select(const QString& id);                        // without connecting
    void forgetPlace(const QString& id);                   // out of the locations used last
    void signIn();
    void wrong(const QString& text, QLineEdit* field);     // at the sign-in: said anew each time, and the cursor is in the field
    void removeTests(const QStringList& which);
    void showPlaces();
    void showAccount();
    void showSpeed();
    void rememberPlace(const QString& id);
    QStringList recent() const;
    bool express() const { return m_c->key() == QLatin1String("express"); }
    QString key(const QString& tab) const;

    Settings& m_s;
    VpnClient* m_c;
    QStringList m_tabs;
    QString m_tab;
    QStackedWidget* m_stack;
    QVBoxLayout* m_rail;
    QHash<QString, vpnparts::RailButton*> m_railButtons;
    QList<Dashboard*> m_boards;
    QList<QVBoxLayout*> m_margins;                         // around each dashboard: wide in a wide window
    QHash<QString, QPair<QStackedWidget*, Notice*>> m_missing;   // in place of a part's cards while the VPN isn't installed

    // Null until their card is shown for the first time.
    vpnparts::Hero* m_hero = nullptr;
    vpnparts::PlaceCard *m_place = nullptr, *m_smart = nullptr, *m_recent = nullptr, *m_address = nullptr, *m_protocol = nullptr;
    vpnparts::WeekCard* m_week = nullptr;
    vpnparts::DataCard* m_data = nullptr;
    QList<vpnparts::SwitchLine*> m_locks;                  // no internet without the VPN: on the first part, and in Windscribe's settings
    vpnparts::WorldMap *m_map = nullptr, *m_bigMap = nullptr;
    QStackedWidget* m_places = nullptr;                    // the list with its search field, or why there is none
    Notice* m_noPlaces = nullptr;
    QLineEdit* m_search = nullptr;
    QPushButton* m_only = nullptr;
    vpnparts::PlaceList *m_list = nullptr, *m_recentList = nullptr;
    vpnparts::Figures* m_figures = nullptr;
    ListTable* m_past = nullptr;
    QStandardItemModel* m_pastModel = nullptr;
    pagetable::EmptyText *m_noTests = nullptr, *m_noApps = nullptr;
    QLabel* m_testing = nullptr;
    QPushButton* m_test = nullptr;
    QHash<QString, QList<vpnparts::SwitchLine*>> m_options;
    QListWidget* m_apps = nullptr;
    QPushButton* m_removeApp = nullptr;
    QLabel *m_accountText = nullptr, *m_accountNote = nullptr, *m_wrong = nullptr;
    QWidget* m_signIn = nullptr;
    QFormLayout* m_form = nullptr;
    QComboBox* m_way = nullptr;                            // the activation code, or email and password
    QLineEdit *m_code = nullptr, *m_user = nullptr, *m_password = nullptr, *m_second = nullptr;
    QPushButton *m_signInButton = nullptr, *m_signOut = nullptr, *m_openApp = nullptr;
    dash::Rows* m_about = nullptr;
    QHash<QString, QRadioButton*> m_protocols;
    QWidget* m_again = nullptr;
    ActivityLog* m_log = nullptr;
    QStringList m_lines;
    std::function<void(std::function<void()>)> m_gate;
    QString m_others;
    bool m_leaving = false;
    bool m_tried = false;                                  // a sign-in is on its way
    QList<qint64> m_days;
    QStringList m_dayNames;
    int m_today = 0;
};
