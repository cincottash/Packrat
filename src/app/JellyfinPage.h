// The Jellyfin page (System > Jellyfin): the user's media server, signed in to from here. At the left Jellyfin's own menu
// (Home, the libraries and, for administrators, its admin panel); beside it the chosen place, made of cards
// (JellyfinPlaces). Until somebody signs in there are two cards instead: Sign In, and the servers that were found.
//
// Nothing is asked of a server before the page is shown for the first time, or a card of the Overview page about it.
#pragma once

#include "JellyfinClient.h"
#include "Page.h"

#include <QElapsedTimer>
#include <QTimer>

class Dashboard;
class JellyActions;
class JellyPlace;
class QCheckBox;
class QFrame;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSplitter;
class QStackedWidget;
class QToolButton;
class QVBoxLayout;
class SidePanels;

// The two cards for signing in.
class JellySignIn : public QWidget {
    Q_OBJECT
public:
    JellySignIn(JellyfinClient& c, Settings& s, QWidget* parent = nullptr);
    Dashboard* board() const { return m_board; }
    void opened();                                                // looks for servers, the first time
    void fill(const QString& server, const QString& name, const QString& password);   // pictures and tests
    void press(bool quick);                                       // Sign In, or Use Quick Connect
    QPushButton* signInButton() const { return m_in; }
    QPushButton* quickButton() const { return m_quick; }
    QString told() const;                                         // tests: what the card says under its buttons
    QString codeShown() const;

signals:
    void settingsChanged();

private:
    void makeForm(QVBoxLayout* l);
    void makeFound(QVBoxLayout* l);
    void showFound();
    void check();
    void busy(bool on, const QString& text = {});
    void say(const QString& text, const QString& tone);
    JellyfinClient& m_c;
    Settings& m_s;
    Dashboard* m_board;
    QLineEdit *m_server = nullptr, *m_name = nullptr, *m_password = nullptr;
    QCheckBox* m_stay = nullptr;
    QList<QWidget*> m_typed;                                      // the fields and their names
    QPushButton *m_in = nullptr, *m_quick = nullptr, *m_look = nullptr;
    QLabel *m_said = nullptr, *m_code = nullptr, *m_none = nullptr;
    QVBoxLayout* m_rows = nullptr;
    QStringList m_shown;
    bool m_busy = false, m_looked = false, m_waits = false;       // m_waits: for the code to be typed somewhere else
};

class JellyfinPage : public Page {
    Q_OBJECT
public:
    explicit JellyfinPage(Settings& s, QWidget* parent = nullptr);
    ~JellyfinPage() override;

    QString key() const override { return QStringLiteral("jellyfin"); }
    QString title() const override { return QStringLiteral("Jellyfin"); }
    QMenu* toolsMenu() override { return m_menu; }
    QString statusText() const override;
    QString statusTone() const override;
    bool hasCards() const override { return true; }               // also before the first of them is made
    bool activityShown() const override { return false; }
    void setCardsLocked(bool locked) override;
    void applyLook() override;
    void resetView() override;
    void focusSearch() override;
    bool canClose() override;
    void saveState() override;
    void log(const QString& text, bool detailed = false) override;

    JellyfinClient& client() const { return *m_c; }
    JellyActions& actions() const { return *m_do; }
    JellySignIn* signIn() const { return m_signIn; }
    void go(const QString& place);                                // "home", "library/<id>", "search/<text>", "dashboard", "users/<id>"...
    void open(const core::jelly::Item& i);                        // its own page: a movie, a show, an album ...
    void back();
    void forward();
    bool canGoBack() const { return m_at > 0; }
    bool canGoForward() const { return m_at + 1 < m_way.size(); }
    QString place() const;                                        // empty: nothing yet
    JellyPlace* shown() const;                                    // null while signing in
    void look();                                                  // asks for everything that is shown again
    void lookForOverview();                                       // who is watching, how much there is; not too often
    bool scanAfter(JellyfinClient::Done done);                    // after downloads; false: nobody is signed in who may
    SidePanels* sides() const { return m_sides; }
    void showSampleForScreenshot(const QString& place);           // "home", "dashboard", "sign-in", "item/<name>"...

signals:
    void fileWanted(const QString& path);                         // on the server, as Jellyfin sees it

protected:
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    struct Stop {
        QString place;
        core::jelly::Item item;                                   // of "item"
    };
    JellyPlace* made(const QString& kind);                        // made now if it wasn't yet; null: there is none
    void to(const Stop& s);                                       // a new stop on the way
    void showStop();
    void routed(const core::jelly::Item& i);
    void showState();
    void showHead();
    void showMenu();
    void say(const QString& text, bool problem);
    void saveSettingsSoon();
    void signedOut();
    void keepWidth();
    void scanAll();
    QMenu* moreMenu();

    Settings& m_s;
    JellyfinClient* m_c;
    JellyActions* m_do;
    QMenu* m_menu;
    QFrame *m_top, *m_side;
    QLabel *m_dot, *m_name, *m_about, *m_restart, *m_banner, *m_noticeText;
    QFrame* m_bannerCard;
    QLineEdit* m_search;
    QPushButton *m_browser, *m_customize, *m_again, *m_elsewhere;
    QToolButton* m_more;
    QStackedWidget *m_stack, *m_places;
    QWidget *m_body, *m_notice;
    QSplitter* m_split;
    SidePanels* m_sides;
    QListWidget* m_list;
    JellySignIn* m_signIn;
    QHash<QString, JellyPlace*> m_made;
    QList<Stop> m_way;
    int m_at = -1;
    QString m_homeOf, m_menuOf;                                   // the libraries Home and the menu were made for
    QTimer m_saveTimer, m_saidTimer, m_tick, m_typed;
    QElapsedTimer m_sessionsAsked, m_countsAsked;
    QString m_said;
    bool m_problem = false, m_sample = false;
};
