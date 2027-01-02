// One page of the window (YouTube, Staging, ...), shown when its entry in the sidebar is chosen. The window around
// it (MainWindow) has the menus, the theme and the sidebar; each page has its cards and its own bottom bar, whose
// buttons act on that page only.
#pragma once

#include "Fixes.h"

#include <QList>
#include <QString>
#include <QWidget>

#include <functional>
#include <optional>
#include <utility>

class Player;
class QMenu;

class Page : public QWidget, public fixes::Holder {
    Q_OBJECT
public:
    using QWidget::QWidget;
    // Programs and network requests the page started are detached and stopped first: QWidget deletes its children
    // before QObject disconnects them, so one that ended during that would call back into a half-deleted page.
    ~Page() override;
    virtual QString key() const = 0;               // saved and used in settings keys: "youtube", "staging"
    virtual QString title() const = 0;             // shown: "YouTube"
    virtual QMenu* toolsMenu() { return nullptr; } // Tools > <title>
    // A page that has whole pages in its tabs (Storage Analyzer): all of them, the one whose menu holds the others' first; the one
    // that is open; and by its key one of them is opened (false: it has none of that name). All others are their only part.
    virtual QList<Page*> parts() const { return {}; }
    virtual Page* partSeen() const { return const_cast<Page*>(this); }
    virtual bool showPart(const QString&) { return false; }
    virtual void addViewItems(QMenu*) {}           // the page's own View options
    virtual QString badge() const { return {}; }   // the sidebar's count beside the title
    virtual QString statusText() const { return QStringLiteral("● Ready"); }
    virtual QString statusTone() const { return QStringLiteral("ok"); }   // ok, busy (at work: downloading, connecting ...), warn, err, idle
    virtual void applyLook() {}                    // after a theme change
    virtual void setCardsLocked(bool locked);      // Lock Cards: every card of the page, on its tabs too
    // The width the page needs for its cards (-1: it has none), at least or with the names in its lists whole.
    virtual int cardsNeed(bool good) const;
    virtual bool hasCards() const;
    virtual void setActivityShown(bool) {}
    virtual bool activityShown() const { return true; }
    virtual void resetView() {}                    // its part of View > Reset View Options
    // Reset Layout: the cards and panels that are seen now, as they were at first. Gives what puts them back (Undo).
    std::function<void()> resetLayout();
    QString whyNoReset() const;                    // why there is nothing to do, as a sentence; empty: there is
    virtual void unitsChanged();                   // View > Units changed (core::fmt has them): sizes and speeds again
    virtual void focusSearch() {}
    virtual void setPlayer(Player*) {}             // the window's: for pages with films
    virtual void showFilm() {}                     // the film that plays is this page's: where it is seen
    virtual void takeKeyboard() {}                 // opened by a click in the sidebar or by its shortcut: what is typed goes to it
    virtual void openedAgain() {}                  // its name in the sidebar clicked while it is open: back to its first view
    virtual void selectAll() {}
    // What would be cut short or lost if the app closed now. Asked once for all pages together; only then stopForQuit().
    struct Unfinished {
        QString question;                          // "Stop the transfer and quit?"
        QString what;                              // "The next run carries on where it stopped."
        QString yes = QStringLiteral("Stop and Quit");
    };
    virtual std::optional<Unfinished> unfinished() { return std::nullopt; }
    virtual void stopForQuit() {}
    virtual void saveState() {}                    // before the app closes
    // What the page is doing right now, for the Overview page: a download, a copy ...
    struct Doing {
        QString what, name;                        // "Torrent", "Night of the Living Dead"
        double share = -1;                         // how far: 0 to 1; below 0: not known
        double speed = 0;                          // bytes a second; 0: not known
    };
    virtual QList<Doing> doing() const { return {}; }
    virtual void log(const QString& text, bool detailed = false) = 0;
    // Where something is put right that is on this page (Fixes.h): shown, with the keyboard in the field.
    bool leadTo(const fixes::Place&) override { return false; }
    virtual QString serverInUse() const { return {}; }   // the one it works with, if it has one of its own
    virtual QStringList serversAtWork() const;     // those that doing() is about
    // What came of a click, in a bubble above the page's bottom bar (Bubble.h): tone "ok" (with a tick), "warn" or none; with a
    // link, if there is something to do about it ("Undo", "Show in Folder"). It isn't written into Activity.
    void tell(const QString& text, const QString& tone = {}, const QString& action = {}, std::function<void()> run = {});
    // What didn't work: in the bubble, in red, and in red in Activity (or whatever the page's log() writes to).
    // If it can be put right somewhere (Fixes.h), a click on it opens that place.
    void fail(const QString& text) { failAt(text, {}); }
    void failAt(const QString& text, const fixes::Place& place);      // the place is sure, whatever the text says
    void untell();                                 // what was told isn't true any more

signals:
    void badgeChanged();
    void statusChanged();
    void partOpened();                             // another one of its parts()
    void settingsWanted(int page);                 // the Settings window, at this page of it
    void activityToggled(bool shown);              // its Activity card was folded or unfolded

protected:
    void reveal(QWidget* field);                   // its card unfolded, the page scrolled to it, and the keyboard in it
    virtual bool ownLayoutIsUsual() const { return true; }                   // what isn't a card or a panel: widths beside them
    virtual std::function<void()> resetOwnLayout() { return {}; }
    // The color of the line log() writes now: "err" while fail() writes it. A page's log() hands it to its ActivityLog.
    QString takeTone() { return std::exchange(m_tone, QString()); }

private:
    fixes::Place placeFor(const QString& text, fixes::Place given) const;
    QString m_tone;
};
