// One page of the window (YouTube, Staging, ...), shown when its entry in the sidebar is chosen. The window around
// it (MainWindow) has the menus, the theme and the sidebar; each page has its cards and its own bottom bar, whose
// buttons act on that page only.
#pragma once

#include <QList>
#include <QString>
#include <QWidget>

class QMenu;
class QPlainTextEdit;

class Page : public QWidget {
    Q_OBJECT
public:
    using QWidget::QWidget;
    // Programs and network requests the page started are detached and stopped first: QWidget deletes its children
    // before QObject disconnects them, so one that ended during that would call back into a half-deleted page.
    ~Page() override;
    virtual QString key() const = 0;               // saved and used in settings keys: "youtube", "staging"
    virtual QString title() const = 0;             // shown: "YouTube"
    virtual QMenu* toolsMenu() { return nullptr; } // Tools > <title>
    virtual void addViewItems(QMenu*) {}           // the page's own View options
    virtual QString badge() const { return {}; }   // the sidebar's count beside the title
    virtual QString statusText() const { return QStringLiteral("● Ready"); }
    virtual QString statusTone() const { return QStringLiteral("ok"); }   // ok, warn, err, idle
    virtual void applyLook() {}                    // after a theme change
    static void followEnd(QPlainTextEdit* log);    // an Activity list at its newest line stays there while its size changes
    virtual void setCardsLocked(bool locked);      // Lock Cards: every card of the page, on its tabs too
    // The width the page needs for its cards (-1: it has none), at least or with the names in its lists whole.
    virtual int cardsNeed(bool good) const;
    virtual bool hasCards() const;
    virtual void setActivityShown(bool) {}
    virtual bool activityShown() const { return true; }
    virtual void resetView() {}                    // its part of View > Reset View Options
    virtual void unitsChanged();                   // View > Units changed (core::fmt has them): sizes and speeds again
    virtual void focusSearch() {}
    virtual void selectAll() {}
    virtual bool canClose() { return true; }       // false: something would be lost; the page has asked
    virtual void saveState() {}                    // before the app closes
    // What the page is doing right now, for the Overview page: a download, a copy ...
    struct Doing {
        QString what, name;                        // "Torrent", "Night of the Living Dead"
        double share = -1;                         // how far: 0 to 1; below 0: not known
        double speed = 0;                          // bytes a second; 0: not known
    };
    virtual QList<Doing> doing() const { return {}; }
    virtual void log(const QString& text, bool detailed = false) = 0;

signals:
    void badgeChanged();
    void statusChanged();
    void activityToggled(bool shown);              // its Activity card was folded or unfolded
};
