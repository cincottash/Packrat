// A dashboard of cards on a grid (Overview, and the VPN page): each card is dragged by its top (CardGrip)
// to another place, made larger or smaller at its corner, folded, locked with its padlock (or all of them with Lock
// Cards), taken away and added again. The others slide aside while one is held. The layout is kept in the settings
// under the grid's key; in a narrow window the cards are placed in half as many columns, with a layout of its own.
#pragma once

#include "CardSnap.h"
#include "Settings.h"
#include "core/GridLayout.h"

#include <QFrame>
#include <QHash>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QVariantAnimation>

#include <functional>
#include <map>

class QAbstractButton;
class QLabel;
class QMenu;
class QToolButton;
class QVBoxLayout;
class CardGrip;
class HeldCard;
class SidePanels;

class DashGrid : public QWidget {
    Q_OBJECT
public:
    static constexpr int kColumns = 12;                  // (setFine(): more)
    static constexpr int kGap = gaps::kCards;

    struct Kind {
        QString id;                                      // in the settings: "drives"
        QString name;                                    // "Drives"
        QString group = {};                              // in the list of cards: "Server"
        QRect usual;                                     // its cells in the layout at the start
        bool atStart = true;                             // among the cards at the start
        QSize least = QSize(2, 2);                       // cells
        std::function<void(QVBoxLayout*)> fill;          // puts its content in, when it is first shown
        QList<QPair<QString, QString>> parts = {};       // What It Shows: name in the settings, text
        QStringList partsOff = {};                       // ... not shown until ticked
        QString tip = {};                                // in the list of cards
        bool plain = false;                              // no title of its own: the padlock comes with the pointer
        QString link = {};                               // at the right of its title: "See All"
        std::function<void()> linked = {};               // ... clicked
        std::function<void()> opens = {};                // the page it is about: a click on its title, and the first line of its menu
        QString page = {};                               // ... "Tailscale"
        int low = 0;                                     // its rows at the start in a narrow window, where the next card is below it; 0: as in a wide one
        bool folds = false;                              // "Hide" is always there, beside its padlock
        std::function<QWidget*()> beside = {};           // what stands beside its title (a line of text)
        bool control = false;                            // ... with a drop-down at its end: the title's row is as high as one
    };

    DashGrid(Settings& s, const QString& key, QWidget* parent = nullptr);
    ~DashGrid() override;
    void add(const Kind& k);
    void setWidens(bool on) { m_widens = on; }               // in a wide window the rows may get higher too, up to half as much again
    void setRowHeights(double least, double most, int folded = 1);   // of small cards; folded: how many rows a folded card has
    // So many rows are as high as the window, whatever the cards do: a card that is moved keeps its size, and with more rows the page
    // gets longer. Without it all rows together fill the window, and get lower when there are more of them.
    void setWindowRows(int n) { m_windowRows = n; }
    // Before the first add(): so many columns, whose cells are a few pixels (the cards then have any size), and half of them
    // below that width. The edges between the cards can be dragged: what one side gets the other one gives.
    void setFine(int columns, int narrow);
    void start();                                        // after the last add(): the kept layout, or the usual one

    const QList<Kind>& kinds() const { return m_kinds; }
    bool isShown(const QString& id) const;
    void setShown(const QString& id, bool shown);        // ticked in the list of cards
    bool partShown(const QString& id, const QString& part) const;
    void setPartShown(const QString& id, const QString& part, bool shown);
    void setAway(const QString& id, bool away);          // it has nothing to show now: it isn't there until it has. Customize shows it.
    bool isAway(const QString& id) const { return !m_customizing && m_away.contains(id); }
    bool isFolded(const QString& id) const;
    void setFolded(const QString& id, bool folded);
    void openFor(const QWidget* inside);                 // the card this is in: shown, and not folded
    bool isCardLocked(const QString& id) const;
    void setCardLocked(const QString& id, bool locked);
    void setLocked(bool locked);                         // Lock Cards
    bool canMove(const QString& id) const;
    void setCustomizing(bool on);                        // the corners are there without the pointer
    bool isUsual() const;                                // nothing was changed
    void reset();                                        // View > Reset View Options, Reset Layout
    bool isLocked() const { return m_locked; }           // Lock Cards
    bool canUndo() const { return !m_steps.isEmpty(); }
    qsizetype steps() const { return m_steps.size(); }   // that undo() can take back
    void undo();                                         // the last change of the cards: also a Reset Layout
    QMenu* menuFor(const QString& id, QWidget* parent);  // a card's right click and its three dots
    QMenu* partsMenu(const QString& id, QWidget* parent);   // What It Shows
    void setUsual(const QString& id, const QRect& cells);   // another place at the start; moved there only while nothing was changed
    void setParts(const QString& id, const QList<QPair<QString, QString>>& parts);   // known only now: the drives there are

    QFrame* card(const QString& id) const { return m_cards.value(id).frame; }
    QAbstractButton* lockButton(const QString& id) const { return m_cards.value(id).lock; }
    QWidget* corner(const QString& id) const { return m_cards.value(id).corner; }
    core::grid::Layout layoutNow() const { return m_now; }
    int columns() const { return m_columns; }
    void setSlideMs(int ms) { m_slideMs = ms; }          // tests: 0
    void setTitle(const QString& id, const QString& text, bool asTyped = false);   // in capitals, as all titles are, or as it is
    QToolButton* link(const QString& id) const { return m_cards.value(id).link; }   // null: it has none, or wasn't shown yet
    void setLink(const QString& id, const QString& text, const QString& whyNot = {});   // empty: not there now; whyNot: greyed out
    QSize sizeHint() const override { return {600, 400}; }

signals:
    void changed();                                      // something to save
    void shownChanged(const QString& id);
    void partsChanged(const QString& id);                // one was ticked or unticked
    void partsKnown(const QString& id);                  // setParts()
    void cardClicked(const QString& id);                 // pressed and let go without dragging it, on no button of its own
    void heldChanged(bool held);                         // a card is dragged or sized; it was let go

protected:
    void showEvent(QShowEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void paintEvent(QPaintEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;

public:
    struct Edge {                                        // between cards that lie side by side, or over each other
        bool upright = false;
        QStringList before, after;                       // at its left (over it), at its right (below it)
        QRect rect;                                      // the gap
        bool operator==(const Edge&) const = default;
    };
    QList<Edge> edges() const;                           // the ones that can be dragged now
    QList<QRect> snapLines() const { return m_lines.shown(); }   // along what the held card lines up with

private:
    struct Card {
        QFrame* frame = nullptr;
        QWidget *head = nullptr, *body = nullptr;
        CardCorner* corner = nullptr;
        QLabel* title = nullptr;
        CardGrip* grip = nullptr;
        QToolButton *more = nullptr, *show = nullptr, *link = nullptr;
        QAbstractButton* lock = nullptr;
        QWidget* beside = nullptr;
    };
    struct Step {                                        // all there is of this grid in the settings
        std::map<QString, QStringList> boards;
        QStringList folded, locked;
        bool operator==(const Step&) const = default;
    };
    Step step() const;
    void remember();                                     // before a change
    void forget();                                       // everything of this grid, out of the settings
    const Kind* kind(const QString& id) const;
    QString key(const QString& id) const { return m_key + QLatin1Char('/') + id; }
    QStringList& kept();                                 // the layout in the settings, of this width
    void make(const QString& id);
    void take(const core::grid::Layout& l, bool slide);  // shows a layout
    core::grid::Layout withLocks(core::grid::Layout l) const;
    core::grid::Layout asShown(core::grid::Layout l) const;   // folded cards one row high
    void arrange(bool slide, bool close = false);        // shows the kept layout: without what is away, folded cards low; close: the user has just changed it
    void closeUp();                                      // no holes left where another card fits: also in the kept layout
    void settle();                                       // arrange() after a change by the user, and keeps what it gave
    void keep();
    void addParts(QMenu* m, const QString& id);
    int fitting() const;                                 // columns, for the width there is
    void shape();                                        // columns and row height for the room there is
    QRect place(const core::grid::Cell& c) const;
    QRect cellRect(const core::grid::Cell& c) const;     // ... if nothing were folded
    QPoint cellAt(const QPointF& topLeft) const;
    void updateCard(const QString& id);
    void placeHead(const QString& id);
    bool onWords(const QString& id, const QPoint& inTitle) const;
    void showTitleHand(const QString& id, const QPoint& inTitle);
    void placeDots(const QString& id);
    void pointerLeft(const QString& id);                 // after a drag: nothing stays lit up where the pointer isn't any more
    void press(const QString& id, const QPointF& global, bool corner);
    void move(const QPointF& global);
    void release(bool back);
    void scroll();
    void grow();
    void keepBar(bool keep);
    // Snapping, in cells: two cards that look lined up are, to the pixel. upright: lines from top to bottom (where a card
    // begins or ends from left to right).
    bool snaps() const { return cardsnap::on(m_s, m_alt); }
    double pitch(bool upright) const;                    // a cell with its gap, in pixels
    // Where other cards begin and end that is within reach of this place (in cells, the nearest first).
    QList<int> borders(bool upright, double at, const core::grid::Layout& l, const QStringList& without, const QList<int>& more = {}) const;
    // The lines along what one border of these cards has in common with others; none: nothing.
    QList<QRect> linesAt(bool upright, int cell, const core::grid::Layout& l, const QStringList& own, bool ends) const;
    QList<QRect> sameSize(bool upright, const core::grid::Layout& l, const QString& id) const;   // as wide (high) as a card beside it
    core::grid::Layout sizedTo(int w, int h) const;      // the held card with so many cells, and the others where they are then
    void land();                                         // the dragged card is at its place at once
    QWidget* view() const { return parentWidget(); }     // the scroll area's viewport

    Settings& m_s;
    QString m_key;
    QList<Kind> m_kinds;
    QHash<QString, Card> m_cards;
    core::grid::Layout m_layout;                         // as kept: a folded card with its own height
    core::grid::Layout m_now;                            // as shown
    int m_all = kColumns, m_narrow = 820;                // columns; below that width half as many
    int m_columns = kColumns;
    bool m_edges = false;
    Edge m_edge;                                         // under the pointer, or dragged
    bool m_edgeHeld = false;
    bool m_widens = false;
    double m_rowHeight = 52, m_rowLeast = 44, m_rowMost = 104;
    int m_windowRows = 0;
    int m_foldedRows = 1;
    bool m_locked = false, m_customizing = false, m_started = false;
    QSet<QString> m_away;
    bool m_gaps = false;                                 // a card was folded or taken away while Lock Cards was on
    bool m_later = false;                                // one went away or came while a card was held
    int m_slideMs = 180;
    QVariantAnimation m_slide;
    QHash<QString, QPair<QRect, QRect>> m_way;           // from, to

    QString m_pressed, m_held;                           // the card under the pressed button; dragged or resized
    QString m_landing;                                   // let go, on its way to its place
    QPointer<HeldCard> m_hand;                           // the picture of the dragged card, over the whole window
    QPointer<SidePanels> m_beside;                       // the panels beside this page: they make room for a card
    bool m_out = false;                                  // held outside the page
    bool m_makingWay = false;
    bool m_corner = false;
    bool m_onGrip = false;                               // the press was on the card's top, or its corner: it can be dragged
    QPointF m_pressAt, m_last;
    QRect m_startRect, m_startCells;
    bool m_tooSmall = false;                             // the corner is held where the card can't get smaller
    core::grid::Layout m_before, m_asked;                // the layout when it was picked up; the one the pointer asked for last
    QRect m_spot;                                        // where it lands
    SnapLines m_lines{this};
    bool m_alt = false;                                  // held while dragging: snapping the other way round
    QTimer m_scrollTimer;
    QList<Step> m_steps;                                 // before each change, the last one at the end
    struct Folding {                                     // a card was folded, and others went to where it made room
        core::grid::Layout before, after;
        QStringList text;                                // ... in the settings, before
    };
    QHash<QString, Folding> m_folding;                   // unfolded with nothing else changed, they go back
};
