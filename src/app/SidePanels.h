// The panels beside the Files page's folder (Places, the details) and the Jellyfin page's menu, moved as the other pages'
// cards are: dragged by the strip at their top to the other side, and kept there with the strip's padlock or with Lock Cards. (The user,
// 2026-12-29: "I should be able to move the right hand side or the left to whatever format I want".) The strip's dots and
// padlock come with the pointer, so the page stays quiet without it.
#pragma once

#include "CardSnap.h"
#include "HeldCard.h"
#include "Settings.h"

#include <QHash>
#include <QObject>
#include <QPoint>
#include <QPointer>

#include <functional>

class QMenu;
class QSplitter;
class QWidget;
class SideStrip;

class SidePanels : public QObject {
    Q_OBJECT
public:
    // The copy that follows the pointer is drawn on the page. key: the settings' name for them.
    SidePanels(Settings& s, const QString& key, QWidget* page);
    // A panel in a splitter of two. Gives its strip, which the caller puts at the panel's top. more: what else its menu has.
    QWidget* add(const QString& id, const QString& name, QWidget* panel, QSplitter* split, std::function<void(QMenu*)> more = {});
    void start();                                          // all are added: to the sides they were left at

    bool onRight(const QString& id) const;
    void setOnRight(const QString& id, bool right);
    bool isUsual() const;                                  // every panel is at its first side
    void reset();
    bool isSeen() const;                                   // on the page that is shown
    struct Kept {                                          // for Undo
        QStringList right, locked;
        bool operator==(const Kept&) const = default;
    };
    Kept kept() const;
    Kept usual() const;                                    // as reset() leaves them
    void take(const Kept& k);
    void setLocked(bool all);                              // Lock Cards
    void setPanelLocked(const QString& id, bool locked);   // its own padlock
    bool isPanelLocked(const QString& id) const;
    bool canMove(const QString& id) const { return !m_all && !isPanelLocked(id); }
    bool dragging() const { return m_ghost; }
    // A card of the page beside is held over a panel, past its middle: the panel goes to the other side, so that the card can
    // take its place there. True: one did.
    bool makeWay(const QPoint& global);
    bool isOver(const QPoint& global) const;               // this point is over a panel
    void takeBack();                                       // the card was put back: so are they
    void settleWay() { m_gaveWay.clear(); }                // the card was let go: they stay
    QMenu* menuFor(const QString& id, QWidget* parent);    // the strip's right click and its three dots
    QWidget* strip(const QString& id) const;               // tests
    QStringList ids() const { return m_panels.keys(); }
    QWidget* panel(const QString& id) const { return m_panels.value(id).widget; }
    bool locksShown = false;                               // the padlocks are there without the pointer, as on the cards beside them

signals:
    void changed();                                        // a side or a lock: to be kept
    void moved();                                          // a panel is at its other side now

private:
    friend class SideStrip;
    struct Panel {
        QString name;
        QWidget* widget = nullptr;
        QSplitter* split = nullptr;
        SideStrip* strip = nullptr;
        CardCorner* corner = nullptr;                      // at the side where the page is
        bool usuallyRight = false;
        std::function<void(QMenu*)> more;
    };
    QString lockKey(const QString& id) const { return m_key + QLatin1Char('/') + id; }
    void place(const Panel& p, bool right);
    void update(const QString& id);
    void drag(const QString& id, const QPoint& from, const QPoint& now);   // global
    void drop(const QString& id, const QPoint& now);
    void endDrag();
    bool sideAt(const Panel& p, const QPoint& global) const;

    Settings& m_s;
    QString m_key;
    QWidget* m_page;
    QHash<QString, Panel> m_panels;
    bool m_all = false;
    QList<int> m_sizes;                                    // before its corner was dragged
    QPoint m_cornerAt;
    QPointer<HeldCard> m_ghost;
    QPointer<QWidget> m_spot;
    QHash<QString, bool> m_gaveWay;                        // the side they were on
};
