// A page's cards: made with a title, a padlock and a Hide/Show link, folded by a click on the title row, dragged to
// another place in their column or into the other one (CardMover), with the folds, the order, each card's column and
// its lock kept in the settings under the page's key.
//
// The columns' widths follow the cards (the user, 2026-12-28, after a start where Activity alone had the wide column
// and the list of videos the narrow one: "it always opens with everything formatted correctly for the screen"): the
// column with the page's main card, wherever that is, takes the page's width; the other one, the side column, has a
// width of its own, changed by a drag on the edge between them (PanelEdge). Neither gets narrower than its cards
// need; in a page too narrow even for that, a column scrolls sideways, so nothing is out of reach.
#pragma once

#include "CardSnap.h"
#include "Settings.h"

#include <QHash>
#include <QLabel>
#include <QList>
#include <QObject>
#include <QSize>
#include <QStringList>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <memory>

class QAbstractButton;
class QFrame;
class QMenu;
class QPainter;
class QToolButton;
class CardMover;
class PanelEdge;

// The cards of a column, one under the other: each as high as its texts and fields need, those with a list (a stretch)
// as low as their list may get, and the height left over shared out between the lists by their stretch. (QVBoxLayout
// gives Activity as much as the page's list in a low window, and in a still lower one it takes the missing height from
// the largest cards, whatever is in them, and cuts lines of text off.)
class CardStack : public QVBoxLayout {
public:
    using QVBoxLayout::QVBoxLayout;
    int minimumHeightForWidth(int w) const override;
    void setGeometry(const QRect& r) override;
    // A card whose corner was dragged keeps the height it was given (its property "cardHeight"), if that is enough for it.
    int leastHeight(const QWidget* card) const;             // how low it can get, at the column's width
    int usualHeight(const QWidget* card) const;             // what it would have without a height of its own

private:
    QList<int> leastHeights(int w, const QWidget* without = nullptr) const;   // of each item; a hidden one's: -1. without: as if this card had no height of its own
    QList<int> heights(const QRect& in, const QWidget* without = nullptr) const;
};

// A column of cards inside its scroll area. It scrolls only when the window is lower than what the cards need at
// least: before that the lists in them get lower. (QScrollArea asks a widget with wrapped texts for the height it would
// like instead, and scrolled windows in which everything fits.)
class CardColumn : public QWidget {
public:
    using QWidget::QWidget;
    int heightForWidth(int w) const override { return layout() ? layout()->totalMinimumHeightForWidth(w) : QWidget::heightForWidth(w); }
};

// A card's title: shortened in a card too narrow for it (a container's or a machine's name), without a say in how narrow
// that is.
class CardTitle : public QLabel {
public:
    // (The small capitals stand 1 px lower than centered: on the line of the larger "Hide" at the other end.)
    explicit CardTitle(const QString& text = {}, QWidget* parent = nullptr) : QLabel(text, parent) { setContentsMargins(0, 2, 0, 0); }
    Qt::TextElideMode cut = Qt::ElideMiddle;   // where it is shortened
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* e) override;
};

// Where a card is taken hold of: along its top, where the pointer is a hand, and nowhere else (the user, 2026-12-30: "I
// could only grab the card from the hand icon at the top"). It lies under the card's title row, or over the upper edge of a
// card without one, which then shows its dots with the pointer. A folded card is all title row.
class CardGrip : public QWidget {
    Q_OBJECT
public:
    CardGrip(QFrame* card, QWidget* head, QWidget* body, bool titled = true);
    void setFree(bool free, const QString& tip);              // it can be dragged now; what the tip says about it
    void setShown(bool on);                                   // its dots: the pointer is on the card
    bool holds(const QPointF& global) const;                  // this point of the screen is on it
    static CardGrip* of(const QFrame* card);

protected:
    bool eventFilter(QObject* o, QEvent* e) override;
    void paintEvent(QPaintEvent* e) override;

private:
    void place();
    QFrame* m_card;
    QWidget *m_head, *m_body;
    bool m_titled, m_free = false, m_shown = false;
};

// A card's padlock, also for the cards of a dashboard (DashGrid). own: this card is locked; all: Lock Cards is on.
namespace cardlock {
QAbstractButton* make();
void show(QAbstractButton* lock, bool own, bool all);
QToolButton* dots();                                       // the three dots beside it, which open the card's menu
QToolButton* fold();                                       // "Hide" or "Show" (its text), with an arrow to where the card goes
void paintPlace(QPainter& p, const QRect& r, const QPalette& pal, bool words = true);   // where a card in the hand lands
}  // namespace cardlock

class Cards : public QObject {
    Q_OBJECT
public:
    static constexpr int kLeftWidth = 360;   // the side column's usual width (double-click on the edge: back to it)

    Cards(Settings& s, const QString& pageKey, QObject* parent);
    // titleLabel: the title's label, for a page that changes the text (the title stays the card's name).
    QFrame* make(const QString& title, QVBoxLayout** body, QLabel** titleLabel = nullptr);
    // The page's main part as a card that is none to look at (the terminals of the Console): no title, no frame, not dragged,
    // not folded; the other cards go to its left or right, above it or under it.
    QFrame* makePlain(const QString& title, QVBoxLayout** body);
    void setOpen(const QString& title, bool open, bool save = true);
    bool isOpen(const QString& title) const;
    void openFor(const QWidget* inside);                           // the card this is in, if it is folded

    // After the cards are in their columns (each column: cards, then one stretch). tall: the cards that take the
    // spare height while open (the first five parts of it, Activity one, each other one two), in whichever column they
    // are; the first one is the page's main card, whose column takes the page's width.
    // orders: where each column's order is kept. leftArea: the left column's scroll area.
    void setup(QVBoxLayout* left, QWidget* leftWidget, QWidget* leftArea, const QStringList& leftTitles, QStringList* leftOrder,
               QVBoxLayout* right, QWidget* rightWidget, const QStringList& rightTitles, QStringList* rightOrder,
               const QStringList& tall);
    void setLocked(bool locked);                                   // Lock Cards: every card
    void setCardLocked(const QString& title, bool locked, bool save = true);   // its padlock: this card alone
    bool isCardLocked(const QString& title) const;                 // its own lock (not Lock Cards)
    void resetView();                                              // folds, locks, columns, the side column's width
    bool isUsual() const;                                          // none of it was changed
    bool isSeen() const;                                           // on the page or the tab that is shown
    struct Kept {                                                  // for Undo
        QStringList folded, locked, left, right, heights;
        int side = 0, main = 0;                                    // the side column's widths, by where the main card is
    };
    Kept kept() const;
    void take(const Kept& k);

    CardMover* mover() const { return m_mover; }
    PanelEdge* leftEdge() const { return m_edge; }                 // between the columns
    QStringList titles() const { return m_cards.keys(); }
    QFrame* frame(const QString& title) const { return m_cards.value(title).frame; }
    CardCorner* corner(const QString& title) const { return m_cards.value(title).corner; }
    int keptHeight(const QString& title) const;                    // dragged by its corner; 0: as high as it is without
    QList<QRect> snapLines() const { return m_lines ? m_lines->shown() : QList<QRect>(); }
    QAbstractButton* lockButton(const QString& title) const { return m_cards.value(title).lock; }
    // A card above both columns, as wide as the page: folded and locked like the others, and always up there. above: the
    // layout of the page's part, whose next widget is the one with the columns.
    QFrame* makeTop(const QString& title, QWidget* content, QBoxLayout* above);
    QMenu* menuFor(const QString& title, QWidget* parent);         // a right click on the card
    void addToHead(const QString& title, QWidget* button);        // left of Hide / Show, so it is there while the card is folded too
    int leftWidth() const;
    void setLeftWidth(int px, bool save);                          // kept (save) or only shown while dragging
    bool mainLeft() const;                                         // the main card is in the left column
    int neededWidth() const;                                       // the page's width with both columns whole
    int goodWidth() const;                                         // ... and with room for the names in the main list
    void setMain(const QString& title);          // whose column takes the page's width (else: the first tall one)
    void setEven(bool even) { m_even = even; }                     // both columns as wide until the edge is dragged
    void setCardShown(const QString& title, bool shown);           // by its page
    bool sideEmpty() const;                                        // no card in the side column: the main one has it all

signals:
    void changed();                 // something to save
    void toggled(const QString& title, bool open);
    void needChanged();             // neededWidth() or goodWidth() is another one

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    struct Card {
        QFrame* frame = nullptr;
        QWidget* body = nullptr;
        QToolButton* toggle = nullptr;
        QWidget* head = nullptr;
        QAbstractButton* lock = nullptr;
        CardCorner* corner = nullptr;
        bool plain = false;
    };
    // The corner of a card: its height, and in the left column the width of the columns too.
    void updateCorner(const QString& title);
    void sizeFrom(const QString& title, const QPoint& global);
    void sizeTo(const QPoint& global, bool alt);
    void sizeDone(bool back);
    void setKeptHeight(const QString& title, int px);              // (not saved yet)
    void applyHeight(const QString& title, QWidget* inColumn);
    CardStack* stackOf(const QString& title) const;
    int snapWidth(int px, bool alt, bool* snapped = nullptr) const;   // of the left column: its usual width, or both as wide
    QRect columnLine() const;
    struct Sizing {
        QString title;
        QPoint from;
        int height = 0, kept = 0, width = 0;
        Qt::Orientations ways;
        bool tooSmall = false;
        QStringList was;
    } m_sizing;
    std::unique_ptr<SnapLines> m_lines;
    QStringList& heightsKept() const { return m_s.boardCards[m_page + QStringLiteral("/heights")]; }
    QString key(const QString& title) const { return m_page + QLatin1Char('/') + title; }
    void updateStretch();
    void updateLock(const QString& title);
    void fit();                                                    // both columns' widths for the page's width
    void setSideWidth(int px);
    int usualSide() const;                                         // the side column while its edge hasn't been dragged
    int clampSide(int px) const;
    int widthFor(int side, int main) const;                        // the page's width with at least this for each column
    int leastOf(bool left) const;                                  // the width that column's cards need
    int columnsRoom() const;                                       // both columns' widths together; 0: not laid out yet
    QString named(const QString& title) const;
    QString lockedCard() const;
    void sayLocked(const QString& title, const QString& so);   // "... is locked in place, so ...", with a link that unlocks it
    bool m_edgeRefused = false;                                // the edge was dragged, and a locked card keeps the widths
    QString widthKey() const;

    Settings& m_s;
    QString m_page;
    QHash<QString, Card> m_cards;
    CardMover* m_mover = nullptr;
    PanelEdge* m_edge = nullptr;
    QVBoxLayout* m_left = nullptr;
    QVBoxLayout* m_right = nullptr;
    QWidget* m_leftWidget = nullptr;
    QWidget* m_leftArea = nullptr;
    QWidget* m_rightWidget = nullptr;
    QWidget* m_rightArea = nullptr;
    QStringList* m_leftOrder = nullptr;
    QStringList* m_rightOrder = nullptr;
    QStringList m_usualLeft, m_usualRight;
    QVBoxLayout* m_topPlace = nullptr;   // round the card above both columns (makeTop)
    QStringList m_tall;
    QString m_main;
    QTimer m_fitSoon;               // a card's content changed: it may need another width
    QSize m_need;                   // neededWidth() and goodWidth(), as last told
    int m_asked = 0;                // the side column's width while the edge is dragged (0: the kept one counts)
    bool m_even = false;
};
