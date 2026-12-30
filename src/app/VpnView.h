// One VPN's page, laid out as ExpressVPN's own app is: a rail at the left (VPN, Locations, Speed Test, Protection, Account,
// Settings), the large button with "Protected" at the top, and cards. Every part of the rail is a dashboard of its own:
// its cards are dragged, sized, folded, locked, taken away and added like the Overview's. Windscribe has the same page
// with the parts its tool has.
#pragma once

#include "Settings.h"
#include "VpnClients.h"

#include <QHash>
#include <QWidget>

class Dashboard;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QRadioButton;
class QStackedWidget;
class QToolButton;
class QVBoxLayout;

namespace dash {
class Number;
class Rows;
}
namespace vpnparts {
class DataCard;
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
    void setDays(const QList<qint64>& seconds, const QStringList& names, int today);   // how long it was on this week
    void refresh();                                        // shows the client's state
    void power();                                          // the large button
    vpnparts::Hero* hero() const { return m_hero; }
    vpnparts::PlaceList* list() const { return m_list; }
    vpnparts::WorldMap* map() const { return m_map; }
    void focusSearch();
    void setLines(const QStringList& lines);               // the Activity card

signals:
    void settingsChanged();
    void tabChanged();
    void customizingChanged(bool on);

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
    void act();                                            // the button under the state: Start, Sign In ...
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

    // Null until their card is shown for the first time.
    vpnparts::Hero* m_hero = nullptr;
    vpnparts::PlaceCard *m_place = nullptr, *m_smart = nullptr, *m_recent = nullptr, *m_address = nullptr, *m_protocol = nullptr;
    vpnparts::WeekCard* m_week = nullptr;
    vpnparts::DataCard* m_data = nullptr;
    vpnparts::SwitchLine* m_lock = nullptr;
    vpnparts::WorldMap *m_map = nullptr, *m_bigMap = nullptr;
    QLineEdit* m_search = nullptr;
    QToolButton* m_only = nullptr;
    vpnparts::PlaceList *m_list = nullptr, *m_recentList = nullptr;
    dash::Number *m_down = nullptr, *m_up = nullptr;
    dash::Rows *m_measured = nullptr, *m_past = nullptr;
    QLabel* m_testing = nullptr;
    QPushButton* m_test = nullptr;
    QHash<QString, QList<vpnparts::SwitchLine*>> m_options;
    QListWidget* m_apps = nullptr;
    QPushButton* m_removeApp = nullptr;
    QLabel *m_accountText = nullptr, *m_accountNote = nullptr;
    QWidget* m_signIn = nullptr;
    QLineEdit *m_code = nullptr, *m_user = nullptr, *m_password = nullptr, *m_second = nullptr;
    QPushButton *m_signInButton = nullptr, *m_signOut = nullptr;
    dash::Rows* m_about = nullptr;
    QHash<QString, QRadioButton*> m_protocols;
    QWidget* m_again = nullptr;
    QPlainTextEdit* m_log = nullptr;
    QStringList m_lines;
    QList<qint64> m_days;
    QStringList m_dayNames;
    int m_today = 0;
};
