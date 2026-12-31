// Cards that can be dragged to another place, in their own column or into the other one, as in Red Dawn and
// Mandelscape: a slightly see-through copy follows the pointer (a big card gets smaller in the hand), a dashed place
// shows where the card will land, and the other cards slide aside to make room. Letting go outside the page, or Escape,
// puts everything back.
//
// Which place: the one the pointer is over. When all the other cards are in one column there are four kinds of places,
// each reached in one go: at the left edge of the page beside them, at the right edge, above and below. (Before, the
// list and its details could only change sides by way of one column, and a page with one column opened a second one at a
// fixed side as soon as a card was picked up.)
//
// Locks: Lock Cards (setLocked) keeps every card still, as in Red Dawn and Mandelscape. A card locked on its own
// (setCardLocked; the user, 2026-12-20: "I want to be able to lock individual cards on the page. You can fix them in
// place while keeping some unlocked") can't be picked up, and no card is put above it: what is let go there lands under
// it. When a card above it leaves, it moves up.
//
// Traps it handles (Red Dawn, lessons-learned 14.1): once the dragged card is hidden it no longer gets the mouse on a
// real desktop, so a small widget on the window takes the mouse (grabMouse) before the card hides, and lets it go at
// the drop. (Not the outline: it changes column, and a widget given a new parent loses the grab.)
#pragma once

#include <QAbstractScrollArea>
#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QRect>
#include <QSizePolicy>
#include <QStringList>
#include <QTimer>

class QFrame;
class QPropertyAnimation;
class QVBoxLayout;
class QWidget;

class CardMover : public QObject {
    Q_OBJECT
public:
    explicit CardMover(QObject* parent = nullptr);

    // A column: its layout (cards first, then a stretch), the widget that holds it, and the area that counts as
    // "inside the column" (its scroll area, if it has one: it scrolls while a card is held near its top or bottom).
    void addColumn(const QString& name, QVBoxLayout* layout, QWidget* widget, QWidget* area);
    // A card of that column (its usual one); a click on its title row (without moving) folds or unfolds it.
    void addCard(const QString& column, QFrame* card, const QString& title, QWidget* titleRow);

    void setLocked(bool locked);                                // Lock Cards: no card can be picked up
    bool locked() const { return m_locked; }
    void setStill(const QString& title);
    void setCardLocked(const QString& title, bool locked);     // this card alone
    bool cardLocked(const QString& title) const;
    bool canMove(const QString& title) const;                  // neither lock is on
    void setMain(const QString& title) { m_main = title; }     // the card whose column is the wide one

    QStringList order(const QString& column) const;            // card titles, top to bottom
    QString columnOf(const QString& title) const;              // the column a card is in now
    // Every column's order at once (missing columns: empty lists). A card goes to the column whose list names it;
    // a card no list names goes to its usual column, at its usual place. Titles it doesn't know are skipped.
    void applyOrders(const QHash<QString, QStringList>& orders);
    // One column's order; the other columns keep theirs (applyOrders with their present orders).
    void applyOrder(const QString& column, const QStringList& titles);
    void setSlideMs(int ms) { m_slideMs = ms; }                // tests: 0, no sliding
    bool dragging() const { return m_dragging != nullptr; }
    bool hasCards(const QString& column) const;                // one that isn't hidden by its page
    QString heldCard() const;                                  // the dragged one's title
    QWidget* spot() const { return m_spot; }                   // the dashed place that stands for the dragged card
    QString spotColumn() const;                                // the column the dragged card would land in ("" without a drag)
    void cancel();                                             // the drag: everything back where it was
    void settle();                                             // ... and every card at its place, not on its way there

signals:
    void arranging();                                          // the cards change columns during a drag: widths, columns shown
    void moved();                                              // a card was let go in another place (any column)
    void started();                                            // a card was picked up
    void ended();                                              // ... and let go, moved or not
    // It was let go where it couldn't stay: the locked card of this title would have got another side or width.
    void refused(const QString& locked);

protected:
    bool eventFilter(QObject* watched, QEvent* e) override;

private:
    struct Card {
        QString home;              // its usual column
        QString title;
        QWidget* titleRow = nullptr;
        bool fixed = false;        // locked on its own
        bool still = false;        // has no title to take hold of: the others go around it
    };
    struct Column {
        QString name;
        QVBoxLayout* layout = nullptr;
        QWidget* widget = nullptr;
        QWidget* area = nullptr;
    };
    struct Plan {                  // a column during a drag
        QList<QWidget*> cards;     // from the top, without the dragged one
        int least = 0;             // the dragged one can't come above this place: a locked card is there
    };
    struct Spot {                  // where the dragged card would land
        int column = -1, slot = 0;
        bool turned = false;       // the other cards change sides: this one takes the side they are on
        bool operator==(const Spot&) const = default;
    };
    struct Slide {
        QPointer<QPropertyAnimation> anim;
        QPointer<QWidget> standIn;
        QSizePolicy policy;
    };

    int columnIndex(const QString& name) const;
    int columnOf(const QWidget* w) const;
    QList<QFrame*> columnCards(int column) const;
    QFrame* cardByTitle(const QString& title) const;
    bool movable(QFrame* card) const;
    void showDraggable(QFrame* card);
    void place(int column, const QList<QWidget*>& seq);       // the column's layout gets these, from the top
    void pointerMoved(const QPointF& global);
    void release(const QPointF& global);
    void handlePending();
    void start(QFrame* card, const QPointF& pressGlobal);
    int slot(int plan, const QPoint& global) const;
    Spot spotAt(const QPoint& global);
    Spot wantedAt(const QPoint& global);                       // without the locked cards
    QString heldBy(const Spot& s) const;                       // the locked card that stands against it
    QRect page() const;                                        // both columns together, on the screen
    bool anyShown(const Plan& p) const;
    void track(const QPointF& global);
    void putSpot(const Spot& s);
    void layOut();                                             // now, not with the next events
    QHash<QWidget*, QPoint> places() const;                    // on the screen, of the cards that are shown
    void slideFrom(const QHash<QWidget*, QPoint>& before);     // the cards that are at another place now
    void slide(QWidget* card, const QRect& from, const QRect& to);
    void endSlide(QWidget* card);
    void finish();
    void autoScroll();

    QList<Column> m_columns;
    QHash<QFrame*, Card> m_cards;
    QList<QFrame*> m_built;                    // the order the cards were added in
    QFrame* m_pressCard = nullptr;
    QPointF m_pressAt;
    QFrame* m_dragging = nullptr;
    bool m_locked = false;
    QString m_main;
    QString m_refused;                         // the locked card in the way of where the pointer is
    QList<Plan> m_plans;                       // one per column, made when the drag starts
    Spot m_origin, m_at;
    int m_originStretch = 0;
    int m_others = -1;                         // the column all the other cards are in; -1: both
    QRect m_ownSide;                           // the dragged card's own column, if it is alone in it (on the screen)
    int m_shut = 0;                            // the page's edge the card was picked up at (-1, 1): counts once it was left
    QPointF m_lastGlobal;
    QPointer<QWidget> m_ghost;
    QFrame* m_spot = nullptr;
    QList<QPair<QPointer<QAbstractScrollArea>, Qt::ScrollBarPolicy>> m_bars;   // as they were before the drag
    QPointer<QWidget> m_grabber;               // holds the mouse for the whole drag
    QHash<QWidget*, Slide> m_slides;
    QPointF m_pending;
    bool m_hasPending = false;
    QElapsedTimer m_lastHandled;
    QTimer m_moveTimer;
    QTimer m_scrollTimer;
    int m_slideMs = 180;                       // as Biblioglot's cards
};
