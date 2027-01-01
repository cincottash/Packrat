#include "CardMover.h"

#include "Cards.h"
#include "HeldCard.h"

#include <QAbstractScrollArea>
#include <QApplication>
#include <QFrame>
#include <QKeyEvent>
#include <QLabel>
#include <QLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPropertyAnimation>
#include <QScrollBar>
#include <QVBoxLayout>
#include <QVariantAnimation>

#include <algorithm>

namespace {

constexpr int kReach = 40;                   // so near the bottom of a column, the pointer can't go much further
constexpr int kFar = 40;                     // moved so far, the card has left the place it was picked up at

// Where the card lands. (Until 2026-12-30 the card itself, faint, as in Biblioglot; in another column it was cut off, and
// under the card in the hand two texts were read at once. The dashed place is the dashboards' too.)
class Place : public QFrame {
public:
    Place()
    {
        setObjectName(QStringLiteral("dropSpot"));
        hide();
    }

    // It asks for the room this card asks for: the column gives it the height the card will have there.
    void standFor(QWidget* card)
    {
        m_card = card;
        if (!card) return;
        setSizePolicy(card->sizePolicy());
        setMinimumSize(card->minimumSize());
        setMaximumSize(card->maximumSize());
        updateGeometry();
    }
    QSize sizeHint() const override { return m_card ? m_card->sizeHint() : QFrame::sizeHint(); }
    QSize minimumSizeHint() const override { return m_card ? m_card->minimumSizeHint() : QFrame::minimumSizeHint(); }
    bool hasHeightForWidth() const override { return m_card && m_card->hasHeightForWidth(); }
    int heightForWidth(int w) const override { return m_card ? m_card->heightForWidth(w) : -1; }

private:
    QPointer<QWidget> m_card;

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        cardlock::paintPlace(p, rect(), palette());
    }
};

// A picture of a card, on its way to its place.
class Picture : public QWidget {
public:
    Picture(QWidget* parent, const QPixmap& picture) : QWidget(parent), m_picture(picture) { setAttribute(Qt::WA_TransparentForMouseEvents); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::SmoothPixmapTransform, size() != m_picture.deviceIndependentSize().toSize());
        p.drawPixmap(rect(), m_picture);
    }

private:
    QPixmap m_picture;
};

}  // namespace

CardMover::CardMover(QObject* parent) : QObject(parent)
{
    m_spot = new Place;
    // A mouse can report its position a thousand times a second: only the newest counts, handled about 60 times
    // a second (at once when 16 ms have passed, otherwise by this timer).
    m_moveTimer.setSingleShot(true);
    m_moveTimer.setInterval(16);
    connect(&m_moveTimer, &QTimer::timeout, this, &CardMover::handlePending);
    m_lastHandled.start();
    // A column with a scroll bar scrolls while the card is held near its top or bottom edge (as in Mandelscape).
    m_scrollTimer.setInterval(30);
    connect(&m_scrollTimer, &QTimer::timeout, this, &CardMover::autoScroll);
}

void CardMover::addColumn(const QString& name, QVBoxLayout* layout, QWidget* widget, QWidget* area)
{
    m_columns.append({name, layout, widget, area});
}

void CardMover::addCard(const QString& column, QFrame* card, const QString& title, QWidget* titleRow)
{
    m_cards.insert(card, {column, title, titleRow, false});
    m_built << card;
    card->installEventFilter(this);
    showDraggable(card);
}

// ---------------------------------------------------------------------------------------------------------------
// Locks

bool CardMover::movable(QFrame* card) const { return !m_locked && m_cards.contains(card) && !m_cards.value(card).fixed && !m_cards.value(card).still; }

void CardMover::showDraggable(QFrame* card)
{
    const Card& c = m_cards[card];
    // Only Hide / Show fold a card (the user, 2026-12-20: "you should only be able to collapse it by actually clicking
    // the hide and show buttons"); the title row only drags.
    QString tip;
    if (movable(card))
        tip = QStringLiteral("Drag this card from here to another place: left, right, above or below the others.");
    else if (!m_locked)
        tip = QStringLiteral("Locked in place: its padlock unlocks it.");
    else
        tip = QStringLiteral("Lock Cards is on: every card stays where it is.");
    for (QLabel* l : c.titleRow->findChildren<QLabel*>()) {
        l->setCursor(movable(card) ? Qt::OpenHandCursor : Qt::ArrowCursor);
        l->setToolTip(tip);
    }
    if (CardGrip* g = CardGrip::of(card)) g->setFree(movable(card), tip);
}

void CardMover::setLocked(bool locked)
{
    m_locked = locked;
    for (QFrame* f : std::as_const(m_built)) showDraggable(f);
}

void CardMover::setStill(const QString& title)
{
    QFrame* f = cardByTitle(title);
    if (!f) return;
    m_cards[f].still = true;
    showDraggable(f);
}

void CardMover::setCardLocked(const QString& title, bool locked)
{
    QFrame* f = cardByTitle(title);
    if (!f) return;
    m_cards[f].fixed = locked;
    showDraggable(f);
}

bool CardMover::cardLocked(const QString& title) const
{
    QFrame* f = cardByTitle(title);
    return f && m_cards.value(f).fixed;
}

bool CardMover::canMove(const QString& title) const
{
    QFrame* f = cardByTitle(title);
    return f && movable(f);
}

// ---------------------------------------------------------------------------------------------------------------
// Columns and orders

int CardMover::columnIndex(const QString& name) const
{
    for (int i = 0; i < m_columns.size(); ++i)
        if (m_columns.at(i).name == name) return i;
    return -1;
}

int CardMover::columnOf(const QWidget* w) const
{
    for (int i = 0; i < m_columns.size(); ++i)
        if (m_columns.at(i).layout->indexOf(const_cast<QWidget*>(w)) >= 0) return i;
    return -1;
}

QList<QFrame*> CardMover::columnCards(int column) const
{
    QList<QFrame*> out;
    if (column < 0 || column >= m_columns.size()) return out;
    const QVBoxLayout* layout = m_columns.at(column).layout;
    for (int i = 0; i < layout->count(); ++i)
        if (auto* f = qobject_cast<QFrame*>(layout->itemAt(i)->widget()))
            if (m_cards.contains(f)) out << f;
    return out;
}

QFrame* CardMover::cardByTitle(const QString& title) const
{
    for (QFrame* f : m_built)
        if (m_cards.value(f).title == title) return f;
    return nullptr;
}

QStringList CardMover::order(const QString& column) const
{
    QStringList t;
    for (QFrame* f : columnCards(columnIndex(column))) t << m_cards.value(f).title;
    return t;
}

QString CardMover::columnOf(const QString& title) const
{
    const int c = columnOf(cardByTitle(title));
    return c >= 0 ? m_columns.at(c).name : QString();
}

bool CardMover::hasCards(const QString& column) const
{
    for (QFrame* f : columnCards(columnIndex(column)))
        if (!f->isHidden() || m_slides.contains(f)) return true;   // (a sliding card is hidden behind its picture)
    return false;
}

QString CardMover::heldCard() const { return m_dragging ? m_cards.value(m_dragging).title : QString(); }

QString CardMover::spotColumn() const
{
    return m_dragging && m_at.column >= 0 ? m_columns.at(m_at.column).name : QString();
}

// The cards of a column in this order, from the top (the stretch and anything after the cards stay below them). A
// card from another column is taken out of that one.
void CardMover::place(int column, const QList<QWidget*>& seq)
{
    const Column& col = m_columns.at(column);
    for (int i = 0; i < seq.size(); ++i) {
        QWidget* w = seq.at(i);
        if (col.layout->indexOf(w) == i) continue;
        int stretch = 0;
        if (const int from = columnOf(w); from >= 0) {
            QVBoxLayout* l = m_columns.at(from).layout;
            stretch = l->stretch(l->indexOf(w));
            l->removeWidget(w);
        }
        if (w->parentWidget() != col.widget) {
            const bool wasHidden = w->isHidden();
            w->setParent(col.widget);   // a widget given a new parent is hidden: shown again unless it was before
            if (!wasHidden) w->show();
        }
        col.layout->insertWidget(i, w, stretch);
    }
}

void CardMover::applyOrders(const QHash<QString, QStringList>& orders)
{
    if (m_dragging) return;
    settle();
    // Where each card goes: its usual column if that column's list names it, else the first list that does.
    QHash<QFrame*, int> where;
    for (QFrame* f : std::as_const(m_built)) {
        const Card& c = m_cards[f];
        int target = -1;
        const int home = columnIndex(c.home);
        if (home >= 0 && orders.value(c.home).contains(c.title)) target = home;
        for (int i = 0; i < m_columns.size() && target < 0; ++i)
            if (orders.value(m_columns.at(i).name).contains(c.title)) target = i;
        where.insert(f, target);
    }
    for (int col = 0; col < m_columns.size(); ++col) {
        QList<QWidget*> seq;
        for (const QString& t : orders.value(m_columns.at(col).name)) {
            QFrame* f = cardByTitle(t);
            if (f && where.value(f) == col && !seq.contains(f)) seq << f;
        }
        // Cards no list names: their usual column, at their usual place.
        int i = 0;
        for (QFrame* f : std::as_const(m_built)) {
            if (m_cards[f].home != m_columns.at(col).name) continue;
            if (where.value(f) < 0) seq.insert(qMin(i, int(seq.size())), f);
            ++i;
        }
        place(col, seq);
    }
    for (const Column& c : std::as_const(m_columns)) c.layout->activate();
}

void CardMover::applyOrder(const QString& column, const QStringList& titles)
{
    QHash<QString, QStringList> all;
    for (const Column& c : std::as_const(m_columns)) all.insert(c.name, c.name == column ? titles : order(c.name));
    applyOrders(all);
}

// ---------------------------------------------------------------------------------------------------------------
// The mouse

bool CardMover::eventFilter(QObject* watched, QEvent* e)
{
    const QEvent::Type t = e->type();
    if (m_dragging && (t == QEvent::KeyPress || t == QEvent::ShortcutOverride) && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape) {
        if (t == QEvent::ShortcutOverride) e->accept();     // no command of the window that has the same key
        else cancel();
        return true;
    }
    if (watched == m_grabber) {   // during a drag it has the mouse
        if (!m_pressCard || !m_dragging) return false;
        auto* me = static_cast<QMouseEvent*>(e);
        if (t == QEvent::MouseMove) {
            if (!(me->buttons() & Qt::LeftButton)) release(me->globalPosition());   // a release was missed
            else pointerMoved(me->globalPosition());
            return true;
        }
        if (t == QEvent::MouseButtonRelease && me->button() == Qt::LeftButton) {
            release(me->globalPosition());
            return true;
        }
        return t == QEvent::MouseButtonPress || t == QEvent::MouseButtonDblClick;
    }
    auto* card = qobject_cast<QFrame*>(watched);
    if (!card || !m_cards.contains(card)) return false;
    if (t == QEvent::MouseButtonPress) {
        auto* me = static_cast<QMouseEvent*>(e);
        // A press that reaches the card: buttons, fields and lists keep their own. It counts along the card's top only.
        if (me->button() == Qt::LeftButton && !m_dragging) {
            const CardGrip* g = CardGrip::of(card);
            m_pressCard = !g || g->holds(me->globalPosition()) ? card : nullptr;
            m_pressAt = me->globalPosition();
            return true;
        }
    } else if (t == QEvent::MouseMove && m_pressCard == card) {
        pointerMoved(static_cast<QMouseEvent*>(e)->globalPosition());
        return true;
    } else if (t == QEvent::MouseButtonRelease && m_pressCard == card) {
        release(static_cast<QMouseEvent*>(e)->globalPosition());
        return true;
    }
    return false;
}

void CardMover::pointerMoved(const QPointF& global)
{
    m_pending = global;
    m_hasPending = true;
    if (m_lastHandled.elapsed() >= 16) {
        m_moveTimer.stop();
        handlePending();
    } else if (!m_moveTimer.isActive()) {
        m_moveTimer.start();
    }
}

void CardMover::release(const QPointF& global)
{
    m_moveTimer.stop();
    m_pending = global;
    m_hasPending = true;
    QFrame* pressed = m_pressCard;
    if (!m_dragging && pressed) {
        // A click: no drag began, nothing happens (only Hide / Show fold a card).
        const bool moved = (global - m_pressAt).manhattanLength() >= QApplication::startDragDistance();
        m_pressCard = nullptr;
        m_hasPending = false;
        if (!moved || !movable(pressed)) return;
        m_pressCard = pressed;   // a quick drag that hasn't started yet: start it now
        m_hasPending = true;
    }
    handlePending();
    m_pressCard = nullptr;
    if (m_dragging) finish();
}

void CardMover::cancel()
{
    m_moveTimer.stop();
    m_hasPending = false;
    m_pressCard = nullptr;
    if (!m_dragging) return;
    putSpot(m_origin);
    m_refused.clear();
    finish();
}

void CardMover::handlePending()
{
    if (!m_hasPending || !m_pressCard) return;
    const QPointF pos = m_pending;
    m_hasPending = false;
    m_lastHandled.restart();
    if (!m_dragging) {
        if (!movable(m_pressCard)) return;
        if ((pos - m_pressAt).manhattanLength() < QApplication::startDragDistance()) return;
        start(m_pressCard, m_pressAt);
        if (!m_dragging) return;
    }
    track(pos);
}

// ---------------------------------------------------------------------------------------------------------------
// The drag

void CardMover::start(QFrame* card, const QPointF& pressGlobal)
{
    const int column = columnOf(card);
    if (column < 0) return;
    settle();
    // Each column's plan. A locked card may move up when a card above it leaves, but no card is put above it: that would push
    // it down.
    m_plans.clear();
    m_origin = {column, 0, false};
    for (int c = 0; c < m_columns.size(); ++c) {
        Plan p;
        bool above = false;                                // the dragged card was above the ones that follow
        for (QFrame* f : columnCards(c)) {
            if (f == card) {
                m_origin.slot = int(p.cards.size());
                above = true;
                continue;
            }
            p.cards << f;
            if (!above && m_cards.value(f).fixed) p.least = int(p.cards.size());
        }
        m_plans << p;
    }
    m_others = -1;
    if (m_plans.size() == 2 && anyShown(m_plans.at(0)) != anyShown(m_plans.at(1))) m_others = anyShown(m_plans.at(0)) ? 0 : 1;
    const QWidget* area = m_columns.at(column).area;
    m_ownSide = QRect(area->mapToGlobal(QPoint(0, 0)), area->size());
    // Picked up at the page's edge (where the titles are): that edge counts once the pointer has been elsewhere, or goes
    // further out. (Otherwise every card moved up or down by its title would land at the left.)
    const QRect all = page();
    const int edge = all.width() / 6;
    m_shut = m_others != column ? 0 : pressGlobal.x() < all.left() + edge ? -1 : pressGlobal.x() > all.right() - edge ? 1 : 0;
    const Column& col = m_columns.at(column);
    m_dragging = card;
    m_at = m_origin;
    QWidget* window = card->window();
    auto* held = new HeldCard(window, card->grab(), card->size(), card->mapFromGlobal(pressGlobal.toPoint()), true);
    m_ghost = held;
    // The place it lands takes the card's place.
    const int at = col.layout->indexOf(card);
    m_originStretch = col.layout->stretch(at);
    m_spot->setParent(col.widget);
    static_cast<Place*>(m_spot)->standFor(card);
    m_spot->setProperty("cardHeight", card->property("cardHeight"));
    col.layout->removeWidget(card);
    col.layout->insertWidget(at, m_spot, m_originStretch);
    // No scroll bar comes or goes while a card is held: the cards would get another width under the hand.
    m_bars.clear();
    for (const Column& c : std::as_const(m_columns))
        if (auto* scroll = qobject_cast<QAbstractScrollArea*>(c.area)) {
            m_bars.append({scroll, scroll->verticalScrollBarPolicy()});
            scroll->setVerticalScrollBarPolicy(scroll->verticalScrollBar()->isVisible() ? Qt::ScrollBarAlwaysOn : Qt::ScrollBarAlwaysOff);
        }
    m_spot->show();
    if (!m_grabber || m_grabber->parentWidget() != window) {
        delete m_grabber;
        m_grabber = new QWidget(window);
        m_grabber->setObjectName(QStringLiteral("cardGrabber"));
        m_grabber->setFixedSize(1, 1);
        m_grabber->setMouseTracking(true);   // moves without the button too: they show that a release was missed
        m_grabber->installEventFilter(this);
    }
    m_grabber->move(0, 0);
    m_grabber->show();
    m_grabber->raise();
    m_grabber->grabMouse();   // before the card hides: from now on every move and the release come here
    card->hide();
    col.layout->activate();
    held->put(window->mapFromGlobal(pressGlobal));
    held->start(m_slideMs);
    held->show();
    held->raise();
    QApplication::setOverrideCursor(Qt::ClosedHandCursor);
    qApp->installEventFilter(this);          // Escape
    m_scrollTimer.start();
    emit started();
}

QRect CardMover::page() const
{
    QRect r;
    for (const Column& c : m_columns)
        if (c.area->isVisible()) r |= QRect(c.area->mapToGlobal(QPoint(0, 0)), c.area->size());
    return r;
}

bool CardMover::anyShown(const Plan& p) const
{
    const auto shown = [this](const QWidget* w) { return !w->isHidden() || m_slides.contains(const_cast<QWidget*>(w)); };
    return std::any_of(p.cards.cbegin(), p.cards.cend(), shown);
}

// The place among a column's cards for a pointer at this height: in front of the first one whose middle is below it, and
// never above a locked one (where the layout has it, not where it is in the middle of sliding). This doesn't flip back and forth: whichever
// side the place moves to, the pointer stays on the same side of the next card's middle. (Biblioglot counts the cards
// as they stack without the place; that fits its cards of fixed height, not a column whose list stretches, which got
// shorter while the place was in its column and put the card one place too low, 2026-12-20.)
int CardMover::slot(int plan, const QPoint& global) const
{
    const Plan& p = m_plans.at(plan);
    for (int i = 0; i < p.cards.size(); ++i) {
        QWidget* c = p.cards.at(i);
        const int in = columnOf(c);                        // (they may have changed sides)
        if (in < 0 || !(c->isVisible() || m_slides.contains(c))) continue;   // a sliding card is hidden behind its picture
        const Column& col = m_columns.at(in);
        const QRect at = col.layout->itemAt(col.layout->indexOf(c))->geometry();
        int middle = at.center().y();
        if (const int place = col.layout->indexOf(m_spot); place >= 0 && place < col.layout->indexOf(c)) {
            // The place above it pushes it down. A tall one pushes it out of sight, where the pointer can't follow: near the
            // bottom of the column its middle counts as it is without the place (which is where it goes then: no flipping).
            const int bottom = col.widget->mapFromGlobal(col.area->mapToGlobal(QPoint(0, col.area->height()))).y() - kReach;
            const int pushed = m_spot->height() + col.layout->spacing();
            middle = qMin(middle, qMax(middle - pushed, bottom));
        }
        if (col.widget->mapFromGlobal(global).y() < middle) return qMax(i, p.least);
    }
    return int(p.cards.size());
}

// A locked card keeps its column, and that keeps its side and its width: nothing is taken that would change them (columns
// that change sides, the wide card in the other column, a column that comes or goes).
QString CardMover::heldBy(const Spot& s) const
{
    if (s.column == m_origin.column && !s.turned) return {};
    if (m_others < 0 && m_cards.value(m_dragging).title != m_main) return {};
    for (const Plan& p : m_plans)
        for (QWidget* w : p.cards) {
            const Card card = m_cards.value(static_cast<QFrame*>(w));
            if (card.fixed && (!w->isHidden() || m_slides.contains(w))) return card.title;
        }
    return {};
}

CardMover::Spot CardMover::spotAt(const QPoint& g)
{
    const Spot s = wantedAt(g);
    m_refused = heldBy(s);
    return m_refused.isEmpty() ? s : m_origin;
}

CardMover::Spot CardMover::wantedAt(const QPoint& g)
{
    const QRect all = page();
    // Outside the page: back where it came from. So it is for the only card of a page.
    if (!all.adjusted(-60, -40, 60, 40).contains(g) || (m_others < 0 && !anyShown(m_plans.at(0)))) return m_origin;
    if (m_others >= 0) {
        const int own = m_origin.column == m_others ? 0 : m_origin.column == 0 ? -1 : 1;   // the side it has to itself
        const int edge = all.width() / 6;
        int side = g.x() < all.left() + edge ? -1 : g.x() > all.right() - edge ? 1 : 0;
        if (side != m_shut || (g.x() - m_pressAt.x()) * m_shut >= kFar) m_shut = 0;
        if (m_shut) side = 0;
        if (own && !side && g.x() >= m_ownSide.left() && g.x() <= m_ownSide.right()) side = own;
        if (own && side == own) return m_origin;
        if (side) return {side < 0 ? 0 : 1, 0, (side < 0) == (m_others == 0)};
        return {m_others, slot(m_others, g), false};
    }
    int column = 0, best = INT_MAX;
    for (int c = 0; c < m_columns.size(); ++c) {
        const QWidget* area = m_columns.at(c).area;
        if (!area->isVisible()) continue;
        const int x = area->mapFromGlobal(g).x(), off = x < 0 ? -x : qMax(0, x - area->width());   // 0: over it
        if (off < best) {
            best = off;
            column = c;
        }
    }
    return {column, slot(column, g), false};
}

void CardMover::track(const QPointF& global)
{
    m_lastGlobal = global;
    if (m_ghost) static_cast<HeldCard*>(m_ghost.data())->put(m_ghost->parentWidget()->mapFromGlobal(global));
    putSpot(spotAt(global.toPoint()));
}

QHash<QWidget*, QPoint> CardMover::places() const
{
    QHash<QWidget*, QPoint> out;
    for (int c = 0; c < m_columns.size(); ++c)
        for (QFrame* f : columnCards(c)) {
            const auto it = m_slides.constFind(f);
            const QWidget* shown = it != m_slides.cend() && it->standIn ? it->standIn.data() : f;
            if (shown->isVisible()) out.insert(f, shown->mapToGlobal(QPoint(0, 0)));
        }
    return out;
}

void CardMover::putSpot(const Spot& s)
{
    if (s == m_at) return;
    const QHash<QWidget*, QPoint> before = places();
    m_at = s;
    m_columns.at(columnOf(m_spot)).layout->removeWidget(m_spot);
    // (The place asks for the same room as the card, so the column gives it the height the card will have there.)
    for (int c = 0; c < m_columns.size(); ++c) {
        const Plan& p = m_plans.at(s.turned ? 1 - c : c);
        QList<QWidget*> cards = p.cards;
        if (c == s.column) cards.insert(s.slot, m_spot);
        place(c, cards);
    }
    m_spot->show();
    emit arranging();                                      // the columns' widths, and who gets the spare height...
    layOut();                                              // ...every card gets its new place at once...
    slideFrom(before);                                     // ...and is slid there from where it was
}

void CardMover::layOut()
{
    const QWidget* both = m_columns.first().area->parentWidget();
    if (both && both->layout()) both->layout()->activate();
    for (const Column& c : std::as_const(m_columns)) {
        c.layout->activate();
        QCoreApplication::sendPostedEvents(c.widget, QEvent::LayoutRequest);   // its scroll area makes room for it
        c.layout->activate();
    }
}

void CardMover::slideFrom(const QHash<QWidget*, QPoint>& before)
{
    for (auto it = before.cbegin(); it != before.cend(); ++it) {
        QWidget* card = it.key();
        const int c = columnOf(card);
        if (c < 0) continue;
        const QVBoxLayout* l = m_columns.at(c).layout;
        const QRect now = l->itemAt(l->indexOf(card))->geometry();
        const QPoint was = m_columns.at(c).widget->mapFromGlobal(it.value());
        if (now.topLeft() != was) slide(card, QRect(was, now.size()), now);
        else endSlide(card);                               // (back at its place, maybe with another width)
    }
}

// A picture of the card slides from `from` to `to`; the card itself waits at `to`, hidden (its room kept), and shows
// again when the picture arrives. Moving the live card would draw everything in it again at every step.
void CardMover::slide(QWidget* card, const QRect& from, const QRect& to)
{
    if (m_slideMs <= 0) return;
    if (auto it = m_slides.find(card); it != m_slides.end()) endSlide(card);   // its picture may have another size now
    Slide s;
    s.standIn = new Picture(card->parentWidget(), card->grab());
    s.standIn->setGeometry(from);
    s.standIn->show();
    s.standIn->raise();
    s.policy = card->sizePolicy();
    QSizePolicy keep = s.policy;
    keep.setRetainSizeWhenHidden(true);   // hidden, it keeps its room in the column
    card->setSizePolicy(keep);
    card->hide();
    s.anim = new QPropertyAnimation(s.standIn, "geometry", this);
    s.anim->setDuration(m_slideMs);
    s.anim->setEasingCurve(QEasingCurve::OutCubic);
    s.anim->setStartValue(from);
    s.anim->setEndValue(to);
    connect(s.anim, &QPropertyAnimation::finished, this, [this, card] { endSlide(card); });
    m_slides.insert(card, s);
    s.anim->start();
}

void CardMover::endSlide(QWidget* card)
{
    const auto it = m_slides.find(card);
    if (it == m_slides.end()) return;
    const Slide s = *it;
    m_slides.erase(it);
    if (s.anim) {
        s.anim->stop();
        s.anim->deleteLater();
    }
    card->setSizePolicy(s.policy);
    card->show();
    if (s.standIn) {
        s.standIn->hide();
        s.standIn->deleteLater();
    }
}

void CardMover::settle()
{
    if (m_dragging) cancel();
    const QList<QWidget*> sliding = m_slides.keys();
    for (QWidget* c : sliding) endSlide(c);
}

void CardMover::finish()
{
    // The card takes its place, sliding there from where it was in the hand.
    m_scrollTimer.stop();
    qApp->removeEventFilter(this);
    QFrame* card = m_dragging;
    m_dragging = nullptr;
    const Spot spot = m_at;
    const Column& col = m_columns.at(spot.column);
    QHash<QWidget*, QPoint> before = places();
    const QRect inHand = m_ghost ? static_cast<HeldCard*>(m_ghost.data())->card() : QRect(card->mapToGlobal(QPoint(0, 0)), card->size());
    if (m_grabber) {
        m_grabber->releaseMouse();
        m_grabber->hide();
    }
    const int at = col.layout->indexOf(m_spot);
    col.layout->removeWidget(m_spot);
    m_spot->hide();
    static_cast<Place*>(m_spot)->standFor(nullptr);
    for (const auto& [scroll, policy] : std::as_const(m_bars))
        if (scroll) scroll->setVerticalScrollBarPolicy(policy);
    m_bars.clear();
    if (card->parentWidget() != col.widget) card->setParent(col.widget);
    // Back in its own column it keeps its share of the spare height; elsewhere the owner shares it out again.
    col.layout->insertWidget(at, card, spot.column == m_origin.column ? m_originStretch : 0);
    card->show();
    QApplication::restoreOverrideCursor();
    const bool movedIt = spot != m_origin;
    m_at = {};
    m_plans.clear();
    const QString refusedBy = movedIt ? QString() : m_refused;
    m_refused.clear();
    if (movedIt) emit moved();
    emit ended();
    layOut();
    before.remove(card);
    slideFrom(before);
    slide(card, QRect(col.widget->mapFromGlobal(inHand.topLeft()), inHand.size()), col.layout->itemAt(col.layout->indexOf(card))->geometry());
    if (m_ghost) {
        m_ghost->hide();
        m_ghost->deleteLater();
    }
    if (!refusedBy.isEmpty()) emit refused(refusedBy);
}

void CardMover::autoScroll()
{
    if (!m_dragging) return;
    for (const Column& c : std::as_const(m_columns)) {
        auto* area = qobject_cast<QAbstractScrollArea*>(c.area);
        if (!area || !area->isVisible()) continue;
        const QPoint p = area->mapFromGlobal(m_lastGlobal.toPoint());
        if (p.x() < 0 || p.x() >= area->width()) continue;
        const int edge = 36;
        int step = 0;
        if (p.y() < edge) step = -14;
        else if (p.y() > area->height() - edge) step = 14;
        if (step == 0) continue;
        QScrollBar* bar = area->verticalScrollBar();
        const int was = bar->value();
        bar->setValue(was + step);
        if (bar->value() != was) track(m_lastGlobal);
    }
}
