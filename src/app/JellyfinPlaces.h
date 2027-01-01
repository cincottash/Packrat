// The places of the Jellyfin page (Home, a library, Dashboard, Users ...): each is a dashboard of its own, whose cards are
// dragged, sized, folded, locked, taken away and added like the Overview's. And what can be done with a movie, a show or
// an album wherever it is shown: play it, mark it, look at its file, choose what it is.
#pragma once

#include "JellyfinClient.h"
#include "JellyfinParts.h"

#include <QElapsedTimer>
#include <QHash>
#include <QPointer>
#include <QWidget>

#include <functional>
#include <memory>

class AskDialog;
class Dashboard;
class QFrame;
class QMenu;

class JellyActions : public QObject {
    Q_OBJECT
public:
    JellyActions(JellyfinClient& c, Settings& s, QWidget* page);

    struct Target {
        QString id, name, whyNot;                                 // "here", "vlc", "browser" or a device's session
    };
    QList<Target> targets() const;                                // where something can be played now
    QString usual() const;                                        // where Play plays: as in Settings, if it can
    void play(const core::jelly::Item& i, const QString& where = {}, bool fromStart = false);
    QMenu* menuFor(const core::jelly::Item& i);
    void addTargets(QMenu* m, const core::jelly::Item& i);        // for this once, and where it can be changed for good
    void addElsewhere(QMenu* m, const core::jelly::Item& i);      // all but here: the film leaves this program
    std::function<QString()> whyNotHere;                          // empty: it can be played in this program
    void addOthers(QMenu* m, const core::jelly::Item& i);         // Fix Match, Refresh, Open in Browser
    void setPlayed(const core::jelly::Item& i, bool on);
    void setFavorite(const core::jelly::Item& i, bool on);
    void refresh(const core::jelly::Item& i);
    void fixMatch(const core::jelly::Item& i);
    void showInFiles(const core::jelly::Item& i);
    void deleteSet(const core::jelly::Item& i);                   // asks first, and offers Undo. Only a collection: its films stay
    QString readOnly() const;                                     // why nothing may be changed there: its server is Read Only
    QString whyNotEdit() const;                                   // why Pictures and Details can't be opened; empty: it can
    void openInBrowser(const QString& id);
    static bool canMatch(const core::jelly::Item& i);
    static QString playerName();                                  // VLC or mpv on this computer; empty: neither
    static QString player(bool* mpv = nullptr);                   // ... the program
    // Starts a program; tests and pictures set their own.
    std::function<bool(const QString& program, const QStringList& arguments)> run;
    std::function<void(const QUrl& url)> browse;

signals:
    void said(const QString& text, bool problem);
    void changed(const core::jelly::Item& item);                  // watched, a favorite
    void renewed(const QString& id);                              // another match, or looked up again
    void undoable(const QString& text, const QString& what, std::function<void()> undo);   // what: "Deleting Silent Nights"
    void setsChanged();                                           // a collection was made, changed or deleted
    void setGone(const QString& id);                              // this one was deleted: its page goes too
    void openWanted(const core::jelly::Item& item);
    void detailsWanted(const core::jelly::Item& item);            // Pictures and Details of it
    void fileWanted(const QString& path);
    void playHere(const QList<core::jelly::Item>& items, double at);   // seconds
    void leftHere(bool gone);                                     // it goes on elsewhere; false: only its page was opened there
    void defaultWanted();                                         // Settings > Playing

private:
    void start(const QList<core::jelly::Item>& items, const QString& where, qint64 at);
    void inPlayer(const QList<core::jelly::Item>& items, qint64 at);
    struct KeptSet;                                               // a collection that was deleted, for Undo
    void keepPictures(std::shared_ptr<KeptSet> k, QStringList kinds, JellyfinClient::Done then);
    void bringBackSet(std::shared_ptr<KeptSet> k);
    void fillSet(std::shared_ptr<KeptSet> k, const QString& id, QStringList ids);
    void dressSet(std::shared_ptr<KeptSet> k, const QString& id);
    void picturesBack(std::shared_ptr<KeptSet> k, const QString& id, int from);
    JellyfinClient& m_c;
    Settings& m_s;
    QWidget* m_page;
};

class JellyPlace : public QWidget {
    Q_OBJECT
public:
    struct Need {
        JellyfinClient::Part part;
        int every = 0;                                            // seconds while the place is shown; 0: when it's opened
    };
    // key: of its dashboard in the settings.
    JellyPlace(JellyfinClient& c, Settings& s, JellyActions& a, const QString& key, const QList<Need>& needs);
    Dashboard* board() const { return m_board; }
    virtual void open(const QString&) {}                          // which library, which text
    virtual void look();                                          // asks for everything it shows again
    virtual void refill() {}                                      // shows what the client knows now
    virtual bool focusSearch() { return false; }                  // false: it has none of its own
    virtual bool isBusy() const { return false; }                 // something typed here isn't saved yet
    virtual QFrame* foot() const { return nullptr; }              // its row at the bottom of the page, shown with it
    void tick();                                                  // every second while it's shown

signals:
    void settingsChanged();
    void said(const QString& text, bool problem);
    void placeWanted(const QString& place);                       // "users", "library/<id>"
    void titleChanged(const QString& text);

protected:
    void start();                                                 // after the last card was added
    JellyfinClient::Done told(const QString& good);               // says how a change went
    AskDialog* sure(const QString& title, const QString& text, const QString& yes, std::function<void(JellyfinClient::Done)> work, bool danger = true);
    AskDialog* ask(const QString& title, const QString& yes, bool danger = false);   // empty, to be filled
    jellyparts::List* list(QVBoxLayout* into, const jellyparts::List::Shape& shape);
    void askAgain(JellyfinClient::Part p);                        // now, and its next turn counts from now
    void reveal(const QString& card);                             // in a narrow window, where it is under the list: scrolled to it

    JellyfinClient& m_c;
    Settings& m_s;
    JellyActions& m_do;
    Dashboard* m_board;

private:
    QList<Need> m_needs;
    QHash<int, QElapsedTimer> m_asked;
};
