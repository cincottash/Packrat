// What every card that can be sized has in common, on a dashboard (DashGrid), in two columns (Cards) and beside a page
// (SidePanels): the mark in its corner, the one gap between cards, and how cards line up with each other while one is sized
// or moved (View > Snap Cards to Each Other).
#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QWidget>

#include <functional>
#include <optional>

class QAction;
class QBoxLayout;
class QMenu;
struct Settings;

namespace gaps {
inline constexpr int kCards = 12;                       // between two cards, under a page's top card, and around a page
void page(QBoxLayout* l);                               // a page's own layout: its margins, and the gap under its top card
}  // namespace gaps

namespace cardsnap {
inline constexpr int kReach = 10;                       // so near an edge jumps (in pixels at 100%)
bool on(const Settings& s, bool alt);                   // Alt held while dragging: the opposite for that moment
void set(Settings& s, bool on);                         // the one switch behind all three places; LayoutWatch tells them
QString name();                                         // "Snap Cards to Each Other"
QString tip();
QAction* addTo(QMenu* m, Settings& s);                  // in a card's menu
// The nearest of these within reach; none: nothing to jump to.
std::optional<int> nearest(double at, const QList<int>& to, double reach = kReach);
}  // namespace cardsnap

// The mark in the corner where a card is made larger or smaller. It comes with the pointer on the card; a card that is locked,
// folded or can't be sized has none.
class CardCorner : public QWidget {
public:
    explicit CardCorner(QWidget* card);
    static CardCorner* of(const QWidget* card);
    void setWays(Qt::Orientations ways);                 // what a drag changes: the pointer and the tooltip say so
    Qt::Orientations ways() const { return m_ways; }
    void setWhat(const QString& what);                   // for the tooltip: "card" (the usual), "panel"
    void setAtLeft(bool left);                           // at the card's left: what it divides is there
    void place();                                        // in the card's corner, over what it shows
    void follow(std::function<bool()> can);              // it comes and goes with the pointer without anybody's help, while it can be dragged
    void look();                                         // ... whether it can be dragged may be another answer now

    // A drag by the corner (not used by DashGrid, which takes the mouse itself). Global points; alt: that key is held.
    std::function<void(const QPoint&)> pressed;
    std::function<void(const QPoint&, bool alt)> moving;
    std::function<void(bool back)> done;                 // back: Escape, or the page went away
    std::function<void()> reset;                         // a double-click

protected:
    void paintEvent(QPaintEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;    // while it is dragged: Escape, and Alt without a move

private:
    void end(bool back);
    std::function<bool()> m_can;
    void say();
    Qt::Orientations m_ways = Qt::Horizontal | Qt::Vertical;
    QString m_what = QStringLiteral("card");
    bool m_left = false, m_held = false;
    QPoint m_last;
};

// The thin lines, in the theme's accent color, along what a card lines up with.
class SnapLines {
public:
    explicit SnapLines(QWidget* on) : m_on(on) {}
    ~SnapLines();
    void show(const QList<QRect>& lines);                // in that widget; none: gone
    QList<QRect> shown() const;

private:
    QPointer<QWidget> m_on;
    QList<QPointer<QWidget>> m_lines;
};
