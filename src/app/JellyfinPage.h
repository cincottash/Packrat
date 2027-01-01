// The Jellyfin page (System > Jellyfin): the user's media server, signed in to from here. At the left Jellyfin's own menu
// (Home, the libraries and, for administrators, its admin panel); beside it the chosen place, made of cards
// (JellyfinPlaces). Until somebody signs in there are two cards instead: Sign In, and the servers that were found.
//
// Nothing is asked of a server before the page is shown for the first time, or a card of the Overview page about it.
#pragma once

#include "JellyfinClient.h"
#include "GoSource.h"
#include "Page.h"
#include "Player.h"

#include <QElapsedTimer>
#include <QTimer>

class Dashboard;
class JellyActions;
class JellyPlace;
class QCheckBox;
class QFrame;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QShortcut;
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
    void askName(bool address);                                   // the keyboard goes to what is missing: the address, the name or the password
    void press(bool quick);                                       // Sign In, or Use Quick Connect
    QPushButton* signInButton() const { return m_in; }
    QPushButton* quickButton() const { return m_quick; }
    QPushButton* cancelButton() const { return m_cancel; }        // while the code waits
    QPushButton* lookButton() const { return m_look; }
    QString lookResult() const;                                   // tests: what is said beside it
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
    QWidget *m_form = nullptr, *m_waiting = nullptr;              // the fields; the code, in their place
    QPushButton *m_in = nullptr, *m_quick = nullptr, *m_look = nullptr, *m_cancel = nullptr;
    QLabel *m_said = nullptr, *m_code = nullptr, *m_none = nullptr, *m_result = nullptr;
    QVBoxLayout* m_rows = nullptr;
    QStringList m_shown;
    int m_had = 0;                                                // servers known before the network was asked
    bool m_busy = false, m_looked = false, m_asks = false;        // m_asks: the user has pressed Look on the Network
    bool m_waits = false;                                         // for the code to be typed somewhere else
};

class JellyfinPage : public Page, public GoSource {
    Q_OBJECT
public:
    explicit JellyfinPage(Settings& s, QWidget* parent = nullptr);
    ~JellyfinPage() override;

    QString key() const override { return QStringLiteral("jellyfin"); }
    bool leadTo(const fixes::Place& p) override;              // (FixPlaces.cpp)
    QString title() const override { return QStringLiteral("Jellyfin"); }
    QMenu* toolsMenu() override { return m_menu; }
    void goEntries(QList<GoEntry>& to) const override;        // Go to Anything (GoSources.cpp)
    QString goMissing() const override;
    void goOpened() override;
    QString statusText() const override;
    QString statusTone() const override;
    bool hasCards() const override { return true; }               // also before the first of them is made
    bool activityShown() const override { return false; }
    void setCardsLocked(bool locked) override;
    void applyLook() override;
    void resetView() override;
    bool ownLayoutIsUsual() const override;                   // its menu's width
    std::function<void()> resetOwnLayout() override;
    void focusSearch() override;
    std::optional<Unfinished> unfinished() override;
    void saveState() override;
    void log(const QString& text, bool detailed = false) override;
    void setPlayer(Player* p) override;
    void showFilm() override;
    Player& player();                                             // the window's; its own while there is no window

    JellyfinClient& client() const { return *m_c; }
    JellyActions& actions() const { return *m_do; }
    JellySignIn* signIn() const { return m_signIn; }
    void go(const QString& place);                                // "home", "library/<id>", "search/<text>", "dashboard", "users/<id>"...
    void open(const core::jelly::Item& i);                        // its own page: a movie, a show, an album ...
    void openDetails(const core::jelly::Item& i);                 // Pictures and Details of it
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
        core::jelly::Item item;                                   // of "item", "player" and "details"
    };
    JellyPlace* made(const QString& kind);                        // made now if it wasn't yet; null: there is none
    void to(const Stop& s);                                       // a new stop on the way
    void showStop();
    void showPath();
    void routed(const core::jelly::Item& i);
    void showState();
    void showHead();
    void showFoot();
    void showMenu();
    void say(const QString& text, bool problem);
    void saveSettingsSoon();
    void saveDetails();                                           // Ctrl+S
    void undoLast();                                              // Ctrl+Z: on Pictures and Details its own, else a collection that was deleted
    QString undoWhat(QString* whyNot = nullptr) const;            // "Deleting Silent Nights"
    void setGone(const QString& id);                              // a collection was deleted: its page is left, and Back never leads there
    core::jelly::Item openTitle() const;                          // whose page, or whose Pictures and Details, is open; empty: none
    void signOut();
    void signedOut();
    bool mayLeave();                                              // asks when Pictures and Details has changes that aren't saved
    void chooseLibrary();                                         // in the menu: the one that is shown, or that a title was opened from
    bool m_stays = false;                       // "Cancel" in the question whether to leave: the menu still has to mark this place
    void keepWidth();
    void scanAll();
    void askRestart();
    QMenu* moreMenu();

    Settings& m_s;
    void playHere(const QList<core::jelly::Item>& items, double at);
    void filmChanged();
    QPointer<Player> m_player;
    JellyfinClient* m_c;
    JellyActions* m_do;
    QMenu* m_menu;
    QFrame *m_top, *m_side;
    QPointer<QFrame> m_foot;                                      // the shown place's own row at the bottom
    QLabel *m_dot, *m_name, *m_about, *m_noticeText;
    QLineEdit* m_search;
    QPushButton *m_restart, *m_now, *m_browser, *m_customize, *m_again, *m_elsewhere;
    QToolButton *m_more, *m_back;
    QWidget* m_path;                                              // the way back, over the page of one title
    QHBoxLayout* m_crumbs;
    QList<QShortcut*> m_backKeys;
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
    QTimer m_saveTimer, m_tick, m_typed;
    std::function<void()> m_undo;                                 // of the collection that was deleted last
    QString m_undoWhat;
    QElapsedTimer m_sessionsAsked, m_countsAsked;
    // The films and shows by name, for Go to Anything.
    struct GoFilm {
        QString id, name, title, path;                            // title: with its year
        int year = 0;
        bool show = false;
    };
    void askGoFilms(int from);
    QList<GoFilm> m_goFilms, m_goComing;
    QElapsedTimer m_goAsked;
    bool m_sample = false;
};
