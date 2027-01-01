// Media Inspection: a card for each kind of thing in the media folders that needs attention, with how many there are and what
// can be done about them. Show opens a kind's list, Compare the two files of a film. A check only reads; everything else is
// shown first, exactly as it will be done, and then done after a click (LibraryChecker).
#pragma once

#include "LibraryChecker.h"
#include "core/Duplicates.h"
#include "GoSource.h"
#include "Page.h"
#include "core/Convert.h"

#include <QAction>
#include <QHash>
#include <QMenu>
#include <QPointer>
#include <QShowEvent>
#include <QTimer>

#include <functional>
#include <optional>
#include <utility>

class Dashboard;
class ConvertJobs;
class ElideLabel;
class Notice;
class PathCombo;
class Player;
class QComboBox;
class QFrame;
class QHBoxLayout;
class QLabel;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QToolButton;
class SshConnection;
namespace dash {
class Number;
}
namespace librarycheck {
class CardText;
class CompareView;
class ConvertStrip;
class FindingsList;
class PartsLine;
class TicksCombo;
}

class LibraryCheckPage : public Page, public GoSource {
    Q_OBJECT
public:
    explicit LibraryCheckPage(Settings& s, QWidget* parent = nullptr);
    ~LibraryCheckPage() override;

    QString key() const override { return QStringLiteral("librarycheck"); }
    // By the "When" of the settings; last: the last check, not valid: there was none.
    static bool isDue(const Settings& s, const QDateTime& last, const QDateTime& now);
    QString serverInUse() const override;
    QString title() const override { return QStringLiteral("Media Inspection"); }
    QMenu* toolsMenu() override { return m_menu; }
    void goEntries(QList<GoEntry>& to) const override;        // Go to Anything (GoSources.cpp)
    QString badge() const override;
    QString statusText() const override;
    QString statusTone() const override;
    void applyLook() override;
    void setCardsLocked(bool locked) override;
    void resetView() override;
    void unitsChanged() override;
    void setPlayer(Player* p) override;
    void convertFile(const QString& server, const QString& path);          // a film of the Files page
    void focusSearch() override;
    void takeKeyboard() override;
    void openedAgain() override;
    void selectAll() override;
    std::optional<Unfinished> unfinished() override;
    void stopForQuit() override;
    void saveState() override;
    QList<Doing> doing() const override;
    void log(const QString& text, bool detailed = false) override;

    void setJellyfin(JellyfinClient* c);
    void setInUse(std::function<bool(const QString& server)> f) { m_inUse = std::move(f); }   // connected there on another page
    void serversChanged();
    bool isConnected() const { return m_connectedHere; }
    const core::SshProfile* server() const;

    enum Place { Cards, List, Compare };
    Place place() const { return m_place; }
    void openCards();                          // Back
    void openList(int list);                   // a core::check::Kind, or librarycheck::kIgnored
    void openCompare(QString id = {});
    void checkNow();                           // connects first, if need be
    void doMain();                             // the blue button: what it does depends on the place

    // Storage Cleanup works on the same server, over the same connection, with what was found here.
    void useServer(const QString& name);
    // on: the page that asks for the key and the password, if that isn't this one
    void connectHere(bool quiet, QWidget* on) { m_askOn = on; connectNow(quiet); m_askOn = nullptr; }
    void showWay(Notice* n, const QString& what, std::function<void()> guide);   // how it stands with the connection, and the button that leads on
    bool isConnecting() const { return m_connecting; }
    bool connectsByItself() const { return !m_asksSecret && !m_firstTime && m_error.isEmpty() && server() && (m_s.checkConnects || (m_inUse && m_inUse(server()->name))); }
    LibraryChecker* checker() const { return m_checker; }
    ConvertJobs* conversions() const { return m_converts; }     // what is converted on the server
    librarycheck::ConvertStrip* strip() const { return m_strip; }
    SshConnection* connection() const { return m_conn; }
    Dashboard* board() const { return m_cards; }
    Dashboard* listBoard() const { return m_listBoard; }
    librarycheck::FindingsList* list() const { return m_place == List ? m_lists.value(m_list) : nullptr; }
    librarycheck::CompareView* compare() const { return m_compare; }
    // place: "" the cards, "leftover" ... a list, "compare", "rename" and "trash" the previews
    void showSampleForScreenshot(const QString& place);

signals:
    void connectionChanged();
    void serverEdited();
    void serversWanted();
    void serverEditWanted(const QString& name);
    void guideWanted(const QString& topic);
    void fileWanted(const QString& server, const QString& path);       // Show in Files
    void itemWanted(const core::jelly::Item& item);                     // Open in Jellyfin
    void playWanted(const core::jelly::Item& item);
    void pageWanted(const QString& key);
    void torrentsWanted(const QString& words);                          // the Torrents page, with these written into its search
    void pluginsWanted();                                               // the Jellyfin page's list of plugins

protected:
    void showEvent(QShowEvent* e) override;

private:
    using Findings = QList<core::check::Finding>;
    struct Card {
        dash::Number* number = nullptr;
        librarycheck::CardText* text = nullptr;
        QPushButton *main = nullptr, *show = nullptr;
        QWidget* one = nullptr;                                         // Missing Episodes: the first of them, with its picture
        QLabel* icon = nullptr;
        ElideLabel *name = nullptr, *about = nullptr;
    };
    void addCard(int list, const QRect& usual);
    void addChoices(const QRect& usual);
    void showCard(int list);
    void fillLibraries();
    void fillLanguages();
    void showAll();
    void showTop();
    void showBanner();
    void showBottom();
    void showPlace();
    void fillList();
    void cardMain(int list);
    void listMenu(const QPoint& at);

    void connectNow(bool quiet, std::function<void(bool ok)> then = {});
    void connected(bool ok, const QString& error, const core::SshProfile& p);
    void disconnectNow();
    void whenConnected(std::function<void()> go);                       // else: why not
    void noteLost(const QString& error);
    void checkIfDue();
    void startCheck();

    QString whyNot() const;                                             // nothing can be changed there: read only, busy
    Findings chosen() const;                                            // ticked in the list; none: the marked rows
    void trash(Findings l);
    void rename(const Findings& l);
    void showRenames(const Findings& l, const QList<core::check::File>& files);
    void lookUp(const Findings& l);
    void keepOne();
    QList<LibraryChecker::Copies> copiesOf(const Findings& rows) const; // rows of Duplicates, by title
    void copiesAway(QList<LibraryChecker::Copies> l);                   // looks at the server, shows everything that would go, then moves it
    void showCopies(const QList<LibraryChecker::Copies>& l, const core::check::Removal& bare, const core::check::Removal& also);
    void convert(Findings l);
    void askStop(core::convert::State s);
    void tellConverts();                                                 // the list of jobs
    void convertsEnded(const QList<core::convert::State>& l, bool away);
    void undoConvert(const QList<core::convert::State>& l);
    void searchTorrents(const core::check::Finding& f, QWidget* from);
    QString noJellyfin() const;                                         // why it can't be asked now
    QString noSearch() const;                                           // why Jellyfin can't look for subtitles
    void findSubtitles(Findings l);
    void undoSubtitles(const LibraryChecker::Outcome& o);
    void ignore(const Findings& l);
    void stopIgnoring(const Findings& l);
    void chooseMatch(core::check::Finding f);                           // (a copy: the list is filled again meanwhile)
    void openItem(const core::check::Finding& f);
    void openMain(core::check::Finding f);                              // double-click
    void showStayed(const LibraryChecker::Outcome& o, const QString& title, const QString& about);
    void told(const LibraryChecker::Outcome& o, const QString& text, const QString& what = {}, std::function<void()> undo = {});
    void offerUndo(const QString& what, std::function<void()> undo);    // in the menu too, until the next check
    void undo();
    void undoTrash(const LibraryChecker::Outcome& o);
    void undoRename(const LibraryChecker::Outcome& o);

    void saveSettingsSoon();

    Settings& m_s;
    SshConnection* m_conn;
    LibraryChecker* m_checker;
    ConvertJobs* m_converts;
    QPointer<JellyfinClient> m_jelly;
    QPointer<Player> m_player;                                          // the window's
    std::function<bool(const QString&)> m_inUse;
    QMenu* m_menu;
    QTimer m_saveTimer, m_dueTimer;

    bool m_connecting = false, m_connectedHere = false, m_firstTime = false, m_asksSecret = false, m_sample = false;
    bool m_quiet = false;                                               // a check by itself: it doesn't say how it went
    QString m_error;                                                    // why it couldn't be connected
    void sayWrong(const QString& text);
    static constexpr int kWrongStays = 10000;                           // ms
    QTimer m_wrongGoes;
    QString m_wrong;                                                    // why the last check came to nothing
    std::function<void(bool)> m_then;
    QPointer<QWidget> m_askOn;
    std::function<void()> m_undo;
    QString m_undoWhat;                                                 // "Move to Trash"
    bool m_asChecked = false;                                           // nothing was changed here since the check

    Place m_place = Cards;
    int m_list = 0;
    bool m_fromCards = true;                                            // Compare was opened from its card: Back goes there

    QFrame* m_top;
    QHBoxLayout *m_topRow, *m_wayRow;
    QLabel *m_dot, *m_state;
    librarycheck::PartsLine* m_facts;
    QPushButton* m_done;                                                // ends Customize
    PathCombo* m_servers;
    librarycheck::ConvertStrip* m_strip;
    QStringList m_taken;                                                // the files that are being converted, as the list shows them
    QFrame* m_banner;
    QLabel* m_bannerText;
    QPushButton* m_bannerButton;
    QString m_bannerDoes;
    QWidget* m_way;
    QToolButton* m_back;
    QToolButton* m_wayHome;
    QLabel *m_wayArrow, *m_wayText;
    Notice* m_notice;
    QStackedWidget* m_stack;
    Dashboard *m_cards, *m_listBoard;
    QStackedWidget* m_listStack = nullptr;
    librarycheck::CompareView* m_compare;
    QHash<int, Card> m_card;
    QHash<int, librarycheck::FindingsList*> m_lists;
    QComboBox *m_lookIn = nullptr, *m_when = nullptr;
    librarycheck::TicksCombo* m_languages = nullptr;
    QList<QAction*> m_languageTicks;
    QAction* m_foreign = nullptr;

    ElideLabel* m_bottom;
    QProgressBar* m_progress;
    QPushButton *m_stop, *m_files, *m_second, *m_main;
};
