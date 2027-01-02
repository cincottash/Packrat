#include "Cards.h"

#include "CardMover.h"
#include "FileIcons.h"
#include "LayoutWatch.h"
#include "Page.h"
#include "PanelEdge.h"
#include "ScrollArea.h"
#include "Themes.h"

#include <QAbstractButton>
#include <QAbstractScrollArea>
#include <QBoxLayout>
#include <QEvent>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QScrollArea>
#include <QScrollBar>
#include <QSvgRenderer>
#include <QToolButton>
#include <QVBoxLayout>

#include <utility>

namespace {

// A card's padlock, at the end of its title row (the user, 2026-12-20: lock individual cards, as Mandelscape and Red
// Dawn lock them all). Open and muted while the card can be dragged, shut and in the accent color while it is locked
// on its own, shut and greyed while Lock Cards keeps every card still. Drawn as Biblioglot draws its padlocks
// (Icons.cpp, "lock" and "unlock"), in the theme's colors from the palette, so a theme change repaints it.
class CardLock : public QAbstractButton {
public:
    explicit CardLock(QWidget* parent = nullptr) : QAbstractButton(parent)
    {
        setObjectName(QStringLiteral("cardLock"));
        setCheckable(true);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::NoFocus);
        setAttribute(Qt::WA_Hover);   // repainted when the pointer comes and goes
        setFixedSize(20, 20);
    }
    bool all = false;                 // Lock Cards is on

protected:
    void paintEvent(QPaintEvent*) override
    {
        const bool shut = isChecked() || all;
        QColor c = palette().color(QPalette::PlaceholderText);   // the theme's muted text
        if ((isChecked() && !all) || (isEnabled() && underMouse())) c = palette().color(QPalette::Highlight);   // its accent
        const QString shape = shut ? QStringLiteral("<rect x='5' y='11' width='14' height='9.5' rx='2'/><path d='M8 11V8a4 4 0 018 0v3'/>")
                                   : QStringLiteral("<rect x='5' y='11' width='14' height='9.5' rx='2'/><path d='M8 11V8a4 4 0 017.6-1.7'/>");
        const QString svg = QStringLiteral("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' fill='none' stroke='%1' "
                                           "stroke-width='2' stroke-linecap='round' stroke-linejoin='round'>%2</svg>")
                                .arg(c.name(), shape);
        QSvgRenderer r(svg.toUtf8());
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (!isEnabled()) p.setOpacity(0.7);
        const qreal s = 16;
        r.render(&p, QRectF((width() - s) / 2.0, (height() - s) / 2.0, s, s));
    }
};

// Three dots, painted: as a letter they are too faint in most fonts.
class Dots : public QToolButton {
public:
    Dots()
    {
        setObjectName(QStringLiteral("cardMore"));
        setAutoRaise(true);
        setFixedSize(22, 20);
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover);
        setAccessibleName(QStringLiteral("More"));
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        const bool over = underMouse() || isDown();
        if (property("over").toBool()) {                       // it lies over the end of the title: which fades away under it
            const themes::Theme* t = themes::now();
            QColor card = t ? QColor(t->c(QStringLiteral("card"))) : palette().color(QPalette::Window), none = card;
            none.setAlpha(0);
            QLinearGradient fade(0, 0, 14, 0);
            fade.setColorAt(0, none);
            fade.setColorAt(1, card);
            p.fillRect(rect(), fade);
            p.translate(width() - 22, 0);
        }
        const QRect box(0, 0, 22, height());
        if (over) {
            QColor back = palette().color(QPalette::WindowText);
            back.setAlphaF(0.12f);
            p.setBrush(back);
            p.drawRoundedRect(box, 4, 4);
        }
        p.setBrush(palette().color(over ? QPalette::WindowText : QPalette::PlaceholderText));
        for (const double x : {-5.0, 0.0, 5.0}) p.drawEllipse(QPointF(box.width() / 2.0 + x, height() / 2.0), 1.6, 1.6);
    }
};

// The word and a drawn arrow: up where a click folds the card, down where it opens it. (As letters the arrows were crooked,
// and showed the opposite.) As wide for both words, so that the padlock beside it stays where it is.
class Fold : public QToolButton {
public:
    Fold()
    {
        setObjectName(QStringLiteral("link"));
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover);
        setText(QStringLiteral("Hide"));
    }
    QSize sizeHint() const override
    {
        ensurePolished();
        const QFontMetrics fm(font());
        return QSize(qMax(fm.horizontalAdvance(QStringLiteral("Hide")), fm.horizontalAdvance(QStringLiteral("Show"))) + 23, 20);
    }
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        const QColor c = palette().color(!isEnabled() ? QPalette::PlaceholderText : underMouse() ? QPalette::WindowText : QPalette::Highlight);
        p.setPen(c);
        p.drawText(QRect(0, 0, width() - 18, height()), Qt::AlignRight | Qt::AlignVCenter, text());
        icons::paint(&p, text() == QLatin1String("Hide") ? QStringLiteral("fold") : QStringLiteral("down"), QRectF(width() - 15, height() / 2.0 - 5.5, 12, 12), c);
        if (!hasFocus() || !window()->testAttribute(Qt::WA_KeyboardFocusChange)) return;   // reached with the keyboard
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(palette().color(QPalette::Highlight), 1.5));
        p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 4, 4);
    }
};

constexpr int kSideLeast = 260;   // the side column: at least (or what its cards need) ...
constexpr int kSideUsual = 328;   // ... by itself at least this in a small window, so that all pages have it alike
constexpr int kSideMost = 900;    // ... and at most (and the main column keeps kMainLeast, or what its cards need)
constexpr int kMainLeast = 560;   // the page's list with all of its columns
constexpr int kMainGood = 720;    // ... and with its names whole, as a rule

int gapOf(QWidget* panel)
{
    QWidget* parent = panel ? panel->parentWidget() : nullptr;
    auto* box = parent ? qobject_cast<QBoxLayout*>(parent->layout()) : nullptr;
    return qMax(6, box ? box->spacing() : 12);
}

}  // namespace

QSize CardTitle::minimumSizeHint() const { return QSize(qMin(60, QLabel::minimumSizeHint().width()), QLabel::minimumSizeHint().height()); }

void CardTitle::paintEvent(QPaintEvent* e)
{
    const QString shown = fontMetrics().elidedText(text(), cut, contentsRect().width());
    if (shown == text()) {
        QLabel::paintEvent(e);
        return;
    }
    // A title that is a few pixels too long stands closer together, a little smaller: better than without its end. (Not a
    // name in the title, as of a film or a job: these would be of a new size with every choice.)
    for (const double size : {1.0, 0.94, 0.88}) {
        if (cut != Qt::ElideRight) break;
        QFont f = font();
        f.setLetterSpacing(QFont::AbsoluteSpacing, 0);
        f.setPointSizeF(f.pointSizeF() * size);
        if (QFontMetricsF(f).horizontalAdvance(text()) > contentsRect().width()) continue;
        QPainter p(this);
        p.setFont(f);
        p.setPen(palette().color(foregroundRole()));
        p.drawText(contentsRect(), int(alignment()), text());
        return;
    }
    QPainter p(this);
    p.setPen(palette().color(foregroundRole()));
    p.drawText(contentsRect(), int(alignment()), shown);
}

void cardlock::paintPlace(QPainter& p, const QRect& r, const QPalette& pal, bool words)
{
    p.setRenderHint(QPainter::Antialiasing);
    const QColor accent = pal.color(QPalette::Highlight);
    QColor in = accent;
    in.setAlphaF(0.10f);
    p.setPen(QPen(accent, 1.5, Qt::DashLine));
    p.setBrush(in);
    p.drawRoundedRect(QRectF(r).adjusted(1, 1, -1, -1), 8, 8);
    p.setPen(pal.color(QPalette::WindowText));
    if (words && r.height() >= 24) p.drawText(r, Qt::AlignCenter, QStringLiteral("Lands Here"));
}

QAbstractButton* cardlock::make() { return new CardLock; }
QToolButton* cardlock::dots() { return new Dots; }
QToolButton* cardlock::fold() { return new Fold; }

// ---------------------------------------------------------------------------------------------------------------
// Where a card is taken hold of

CardGrip::CardGrip(QFrame* card, QWidget* head, QWidget* body, bool titled) : QWidget(card), m_card(card), m_head(head), m_body(body), m_titled(titled)
{
    setObjectName(QStringLiteral("cardGrip"));
    for (QObject* o : {static_cast<QObject*>(card), static_cast<QObject*>(head), static_cast<QObject*>(body)}) o->installEventFilter(this);
    if (titled) lower();                                      // (the row's own buttons and words lie on it)
    else stackUnder(head);
    place();
}

CardGrip* CardGrip::of(const QFrame* card) { return card ? card->findChild<CardGrip*>(QString(), Qt::FindDirectChildrenOnly) : nullptr; }

void CardGrip::place()
{
    const int high = m_body->isHidden() ? m_card->height() : m_titled ? m_head->geometry().bottom() + 4 : 14;
    setGeometry(0, 0, m_card->width(), qMin(high, m_card->height()));
}

void CardGrip::setFree(bool free, const QString& tip)
{
    m_free = free;
    for (QWidget* w : {static_cast<QWidget*>(this), m_head}) {
        w->setCursor(free ? Qt::OpenHandCursor : Qt::ArrowCursor);
        w->setToolTip(tip);
    }
    update();
}

void CardGrip::setShown(bool on)
{
    if (std::exchange(m_shown, on) != on) update();
}

bool CardGrip::holds(const QPointF& global) const { return rect().contains(mapFromGlobal(global).toPoint()); }

bool CardGrip::eventFilter(QObject* o, QEvent* e)
{
    switch (e->type()) {
    case QEvent::Resize:
    case QEvent::Move:
    case QEvent::ShowToParent:
    case QEvent::HideToParent:
        place();
        break;
    default:
        break;
    }
    return QWidget::eventFilter(o, e);
}

void CardGrip::paintEvent(QPaintEvent*)
{
    if (m_titled || !m_free || !m_shown || m_body->isHidden()) return;
    QPainter p(this);                                         // two rows of dots in the middle, as on the panels beside a page
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(palette().color(QPalette::PlaceholderText));
    for (const double x : {-10.0, -5.0, 0.0, 5.0, 10.0})
        for (const double y : {-2.5, 2.5}) p.drawEllipse(QPointF(width() / 2.0 + x, 7 + y), 1.2, 1.2);
}

void cardlock::show(QAbstractButton* button, bool own, bool all)
{
    auto* lock = static_cast<CardLock*>(button);
    lock->all = all;
    lock->setChecked(own);
    lock->setEnabled(!all);   // Lock Cards wins while it is on; each card's own lock comes back after
    if (all) {
        lock->setToolTip(QStringLiteral("Lock Cards is on: every card stays where it is (View > Lock Cards, or the box at "
                                        "the top of the window)."));
        lock->setAccessibleName(QStringLiteral("Card Locked"));
    } else if (own) {
        lock->setToolTip(QStringLiteral("Locked in place: this card can't be dragged, and the other cards move around it. "
                                        "Click to unlock it."));
        lock->setAccessibleName(QStringLiteral("Unlock Card"));
    } else {
        lock->setToolTip(QStringLiteral("Lock this card in place: it can't be dragged, and the other cards move around it."));
        lock->setAccessibleName(QStringLiteral("Lock Card"));
    }
    lock->update();
}

QList<int> CardStack::leastHeights(int w, const QWidget* without) const
{
    QList<int> all;
    for (int i = 0; i < count(); ++i) {
        const QLayoutItem* item = itemAt(i);
        const bool byWidth = item->hasHeightForWidth();
        if (item->isEmpty()) all << -1;
        else if (stretch(i) > 0) all << (byWidth ? item->minimumHeightForWidth(w) : item->minimumSize().height());
        else all << (byWidth ? item->heightForWidth(w) : item->sizeHint().height());
        if (const QWidget* card = itemAt(i)->widget(); card && card != without && all.last() >= 0) all.last() = qMax(all.last(), card->property("cardHeight").toInt());
    }
    return all;
}

int CardStack::leastHeight(const QWidget* card) const
{
    for (int i = 0; i < count(); ++i)
        if (itemAt(i)->widget() == card) return leastHeights(geometry().marginsRemoved(contentsMargins()).width(), card).at(i);
    return 0;
}

int CardStack::usualHeight(const QWidget* card) const
{
    // In the column as it is seen: one that is longer because of this card isn't what it would have.
    QRect in = geometry();
    if (const QWidget* seen = parentWidget() ? parentWidget()->parentWidget() : nullptr) in.setHeight(seen->height());
    for (int i = 0; i < count(); ++i)
        if (itemAt(i)->widget() == card) return heights(in.marginsRemoved(contentsMargins()), card).at(i);
    return 0;
}

int CardStack::minimumHeightForWidth(int w) const
{
    const QMargins m = contentsMargins();
    int sum = 0;
    for (int h : leastHeights(w - m.left() - m.right()))
        if (h >= 0) sum += h + (sum > 0 ? spacing() : 0);
    return sum + m.top() + m.bottom();
}

QList<int> CardStack::heights(const QRect& in, const QWidget* without) const
{
    QList<int> out = leastHeights(in.width(), without);
    const QList<int> least = out;
    const auto share = [this, without](int i) {              // (a card with a height of its own takes no part in what is left)
        const QWidget* card = itemAt(i)->widget();
        return card && card != without && card->property("cardHeight").toInt() > 0 ? 0 : stretch(i);
    };
    int spare = in.height() + spacing(), weights = 0;
    for (int i = 0; i < count(); ++i) {
        if (least.at(i) < 0) continue;
        spare -= least.at(i) + spacing();
        weights += share(i);
    }
    spare = qMax(0, spare);
    for (int i = 0; i < count(); ++i) {
        const int weight = least.at(i) < 0 ? 0 : share(i);
        if (weight <= 0) continue;
        const int more = spare * weight / weights;        // of what's left each time: the last list ends at the bottom
        weights -= weight;
        spare -= more;
        out[i] += more;
    }
    return out;
}

void CardStack::setGeometry(const QRect& r)
{
    QLayout::setGeometry(r);
    const QRect in = r.marginsRemoved(contentsMargins());
    const QList<int> all = heights(in);
    int y = in.top();
    for (int i = 0; i < count(); ++i) {
        if (all.at(i) < 0) continue;
        itemAt(i)->setGeometry(QRect(in.left(), y, in.width(), all.at(i)));
        y += all.at(i) + spacing();
    }
}

Cards::Cards(Settings& s, const QString& pageKey, QObject* parent) : QObject(parent), m_s(s), m_page(pageKey)
{
    m_fitSoon.setSingleShot(true);
    m_fitSoon.setInterval(0);
    connect(&m_fitSoon, &QTimer::timeout, this, &Cards::fit);
    connect(this, &Cards::changed, LayoutWatch::it(), &LayoutWatch::changed);
}

namespace {
// A head with a drop-down in it is higher than the others: it begins higher up, so that its title stands level with the title
// of the card beside it.
class HeadRow : public QWidget {
protected:
    bool event(QEvent* e) override
    {
        const bool done = QWidget::event(e);
        if (e->type() == QEvent::LayoutRequest || e->type() == QEvent::Show) level();
        return done;
    }

private:
    void level()
    {
        QLayout* card = parentWidget() ? parentWidget()->layout() : nullptr;
        const QWidget* plain = findChild<QToolButton*>(QString(), Qt::FindDirectChildrenOnly);     // Hide: as high as a head without anything else
        if (isHidden() || !card || !layout() || !plain) return;      // (hidden: a card without a head)
        const int top = 10 - qBound(0, (layout()->sizeHint().height() - plain->sizeHint().height()) / 2, 6);
        QMargins m = card->contentsMargins();
        if (m.top() == top) return;
        m.setTop(top);
        card->setContentsMargins(m);
    }
};
}  // namespace

QFrame* Cards::make(const QString& title, QVBoxLayout** body, QLabel** titleLabel)
{
    auto* frame = new QFrame;
    frame->setObjectName(QStringLiteral("card"));
    auto* lay = new QVBoxLayout(frame);
    lay->setContentsMargins(14, 10, 14, 12);
    lay->setSpacing(8);
    // The title row: a drag from it moves the card (CardMover); only Hide / Show fold it.
    auto* headRow = new HeadRow;
    auto* head = new QHBoxLayout(headRow);
    head->setContentsMargins(0, 0, 0, 0);
    auto* t = new CardTitle(title);
    t->setObjectName(QStringLiteral("cardTitle"));
    head->addWidget(t, 1);
    QToolButton* toggle = cardlock::fold();
    head->addWidget(toggle);
    auto* lock = new CardLock;
    head->addWidget(lock);
    lay->addWidget(headRow);
    auto* b = new QWidget;
    auto* bl = new QVBoxLayout(b);
    bl->setContentsMargins(0, 0, 0, 0);
    bl->setSpacing(8);
    lay->addWidget(b, 1);
    new CardGrip(frame, headRow, b);
    *body = bl;
    if (titleLabel) *titleLabel = t;
    auto* mark = new CardCorner(frame);
    m_cards.insert(title, {frame, b, toggle, headRow, lock, mark});
    mark->pressed = [this, title](const QPoint& at) { sizeFrom(title, at); };
    mark->moving = [this](const QPoint& at, bool alt) { sizeTo(at, alt); };
    mark->done = [this](bool back) { sizeDone(back); };
    mark->reset = [this, title] {
        const QStringList was = heightsKept();
        setKeptHeight(title, 0);
        if (corner(title)->ways() & Qt::Horizontal && m_edge) m_edge->reset();
        if (was != heightsKept()) emit changed();
    };
    frame->installEventFilter(this);
    connect(toggle, &QToolButton::clicked, this, [this, title] { setOpen(title, !isOpen(title)); });
    connect(lock, &QAbstractButton::clicked, this, [this, title] { setCardLocked(title, !isCardLocked(title)); });
    frame->setContextMenuPolicy(Qt::CustomContextMenu);      // its title and its empty parts; lists and fields have menus of their own
    connect(frame, &QWidget::customContextMenuRequested, this, [this, title, frame](const QPoint& at) {
        QMenu* m = menuFor(title, frame);
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->popup(frame->mapToGlobal(at));
    });
    updateLock(title);
    return frame;
}

void Cards::addToHead(const QString& title, QWidget* button)
{
    const Card c = m_cards.value(title);
    if (!c.head) return;
    auto* l = static_cast<QHBoxLayout*>(c.head->layout());
    l->insertWidget(l->indexOf(c.toggle), button);
}

QFrame* Cards::makePlain(const QString& title, QVBoxLayout** body)
{
    QFrame* f = make(title, body);
    f->setObjectName(QStringLiteral("plainCard"));
    f->setContextMenuPolicy(Qt::DefaultContextMenu);
    f->layout()->setContentsMargins(0, 0, 0, 0);
    m_cards[title].plain = true;
    m_cards[title].head->hide();
    CardGrip::of(f)->hide();
    return f;
}

QFrame* Cards::makeTop(const QString& title, QWidget* content, QBoxLayout* above)
{
    QVBoxLayout* body = nullptr;
    QFrame* f = make(title, &body);
    body->addWidget(content);
    auto* place = new QVBoxLayout;
    gaps::page(place);
    place->setContentsMargins(gaps::kCards, gaps::kCards, gaps::kCards, 0);
    place->addWidget(f);
    above->addLayout(place);
    f->setProperty("top", true);                            // (its place is its own: nothing to drag it to)
    m_topPlace = place;
    if (!isOpen(title)) setOpen(title, false, false);
    return f;
}

QMenu* Cards::menuFor(const QString& title, QWidget* parent)
{
    auto* m = new QMenu(parent);
    m->setToolTipsVisible(true);
    const bool open = isOpen(title), own = isCardLocked(title), all = m_mover && m_mover->locked();
    m->addAction(open ? QStringLiteral("Hide Contents") : QStringLiteral("Show Contents"), this, [this, title, open] { setOpen(title, !open); });
    QAction* lock = m->addAction(own ? QStringLiteral("Unlock Card") : QStringLiteral("Lock Card"), this, [this, title, own] { setCardLocked(title, !own); });
    lock->setEnabled(!all);
    if (all) lock->setToolTip(QStringLiteral("Lock Cards is on: every card stays where it is."));
    m->addSeparator();
    cardsnap::addTo(m, m_s);
    return m;
}

bool Cards::isOpen(const QString& title) const { return !m_s.foldedCards.contains(key(title)); }

void Cards::setOpen(const QString& title, bool open, bool save)
{
    if (!m_cards.contains(title)) return;
    const Card& c = m_cards[title];
    c.body->setVisible(open);
    c.toggle->setText(open ? QStringLiteral("Hide") : QStringLiteral("Show"));
    c.frame->setSizePolicy(QSizePolicy::Preferred, open ? QSizePolicy::Preferred : QSizePolicy::Maximum);
    m_s.foldedCards.removeAll(key(title));
    if (!open) m_s.foldedCards << key(title);
    updateStretch();
    updateCorner(title);
    emit toggled(title, open);
    if (save) emit changed();
}

void Cards::openFor(const QWidget* inside)
{
    for (auto it = m_cards.cbegin(); it != m_cards.cend(); ++it)
        if (it->body && it->body->isAncestorOf(inside)) {
            if (const QString title = it.key(); !it->plain && !isOpen(title)) setOpen(title, true);
            return;
        }
}

void Cards::setup(QVBoxLayout* left, QWidget* leftWidget, QWidget* leftArea, const QStringList& leftTitles, QStringList* leftOrder,
                  QVBoxLayout* right, QWidget* rightWidget, const QStringList& rightTitles, QStringList* rightOrder,
                  const QStringList& tall)
{
    m_left = left;
    m_right = right;
    m_leftWidget = leftWidget;
    m_leftArea = leftArea;
    m_rightWidget = rightWidget;
    m_leftOrder = leftOrder;
    m_rightOrder = rightOrder;
    m_usualLeft = leftTitles;
    m_usualRight = rightTitles;
    m_tall = tall;
    if (m_main.isEmpty()) m_main = tall.value(0);
    // The right column scrolls too, as the left one does (and both of Mandelscape's): with cards moved into it, it
    // can need more height than the window has, and would otherwise squeeze them or make the window taller than
    // the screen. While everything fits it looks and stretches as before.
    QWidget* rightArea = rightWidget;
    if (QWidget* holder = rightWidget->parentWidget(); holder && holder->layout() && holder->layout()->indexOf(rightWidget) >= 0) {
        auto* area = new ScrollArea;
        area->setObjectName(QStringLiteral("rightColumn"));
        area->setFrameShape(QFrame::NoFrame);
        area->setWidgetResizable(true);
        delete holder->layout()->replaceWidget(rightWidget, area);   // its place and its share of the width
        area->setWidget(rightWidget);
        rightArea = area;
    }
    m_rightArea = rightArea;
    // The card above both ends where they end, also while the right one has a scroll bar.
    if (auto* area = qobject_cast<QAbstractScrollArea*>(rightArea); area && m_topPlace) {
        const QScrollBar* bar = area->verticalScrollBar();
        connect(bar, &QScrollBar::rangeChanged, this, [this, bar](int least, int most) {
            m_topPlace->setContentsMargins(gaps::kCards, gaps::kCards, gaps::kCards + (most > least ? bar->sizeHint().width() : 0), 0);
        });
    }
    // Sideways only in a page too narrow for what the cards need (see fit()).
    if (auto* area = qobject_cast<QAbstractScrollArea*>(leftArea)) area->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_mover = new CardMover(this);
    m_mover->setMain(m_main);
    m_mover->addColumn(QStringLiteral("left"), left, leftWidget, leftArea);
    m_mover->addColumn(QStringLiteral("right"), right, rightWidget, rightArea);
    for (const QString& t : leftTitles) m_mover->addCard(QStringLiteral("left"), m_cards[t].frame, t, m_cards[t].head);
    for (const QString& t : rightTitles) m_mover->addCard(QStringLiteral("right"), m_cards[t].frame, t, m_cards[t].head);
    // Each list holds the cards of its column, so a card dragged into the other column is found there next time; a
    // card in neither list (new, or never moved) has its usual column and place.
    m_mover->applyOrders({{QStringLiteral("left"), *leftOrder}, {QStringLiteral("right"), *rightOrder}});
    for (auto it = m_cards.cbegin(); it != m_cards.cend(); ++it) m_mover->setCardLocked(it.key(), isCardLocked(it.key()));
    for (auto it = m_cards.cbegin(); it != m_cards.cend(); ++it)
        if (it->plain) m_mover->setStill(it.key());
    m_mover->setLocked(m_s.lockCards);
    for (auto it = m_cards.cbegin(); it != m_cards.cend(); ++it) updateLock(it.key());
    connect(m_mover, &CardMover::moved, this, [this] {
        *m_leftOrder = m_mover->order(QStringLiteral("left"));
        *m_rightOrder = m_mover->order(QStringLiteral("right"));
        updateStretch();
        fit();   // the main card may be in the other column now
        emit changed();
    });
    // An empty column isn't shown (the user, 2026-12-29: "whatever format I want": everything under one another is one
    // of them). While a card is held the columns are already as they will be when it is let go.
    for (const auto signal : {&CardMover::arranging, &CardMover::ended})
        connect(m_mover, signal, this, [this] {
            updateStretch();
            fit();
        });
    connect(m_mover, &CardMover::refused, this, [this](const QString& title) { sayLocked(title, QStringLiteral("this card can't change sides")); });
    for (auto it = m_cards.cbegin(); it != m_cards.cend(); ++it)
        if (!isOpen(it.key())) setOpen(it.key(), false, false);
    updateStretch();

    // The edge between the two columns: dragged, the columns get wider or narrower and the page follows at once; the
    // side column's width is kept per page. Double-click (or right-click, Reset Panel Width): the usual width.
    if (QWidget* parent = leftArea->parentWidget()) {
        m_edge = new PanelEdge(leftArea, gapOf(leftArea), 0, "leftColumnEdge");
        // A locked card keeps its width, so the edge stays where it is.
        const auto alt = [] { return bool(QGuiApplication::keyboardModifiers() & Qt::AltModifier); };
        m_edge->moving = [this, alt](int px) {
            bool snapped = false;
            if (lockedCard().isEmpty()) setLeftWidth(snapWidth(px, alt(), &snapped), false);
            else m_edgeRefused = true;
            m_lines->show(snapped ? QList<QRect>{columnLine()} : QList<QRect>());
        };
        m_edge->done = [this, alt](int px) {
            m_lines->show({});
            if (lockedCard().isEmpty()) setLeftWidth(snapWidth(px, alt()), true);
            else if (std::exchange(m_edgeRefused, false)) sayLocked(lockedCard(), QStringLiteral("the columns keep their widths"));
        };
        m_edge->reset = [this] {
            if (!lockedCard().isEmpty()) {
                if (m_s.panelWidth(widthKey(), 0) > 0) sayLocked(lockedCard(), QStringLiteral("the columns keep their widths"));
                return;
            }
            m_s.setPanelWidth(widthKey(), 0);
            m_asked = 0;   // (a double-click is a press first)
            fit();
            emit changed();
        };
        m_edge->setHeld(m_s.lockCards);
        m_lines = std::make_unique<SnapLines>(parent);
        parent->installEventFilter(this);
    }
    leftWidget->installEventFilter(this);
    rightWidget->installEventFilter(this);
    fit();
}

// The first card that is locked on its own and shown; empty: none.
QString Cards::lockedCard() const
{
    for (const QString& column : {QStringLiteral("left"), QStringLiteral("right")})
        for (const QString& t : m_mover ? m_mover->order(column) : QStringList())
            if (isCardLocked(t) && !m_cards.value(t).frame->isHidden()) return t;
    return {};
}

void Cards::sayLocked(const QString& title, const QString& so)
{
    QWidget* w = m_leftArea;
    while (w && !qobject_cast<Page*>(w)) w = w->parentWidget();
    auto* page = qobject_cast<Page*>(w);
    if (!page) return;
    const QString name = named(title);
    page->tell(QStringLiteral("%1 is locked in place, so %2.").arg(name, so), QStringLiteral("warn"),
               QStringLiteral("Unlock %1").arg(name), [this, title] { setCardLocked(title, false); });
}

// A card's name in a sentence: "Download Progress", from what its title shows.
QString Cards::named(const QString& title) const
{
    const Card c = m_cards.value(title);
    const QLabel* l = c.head ? c.head->findChild<QLabel*>(QStringLiteral("cardTitle")) : nullptr;
    const QString shown = (l ? l->text() : title).section(QStringLiteral(" · "), 0, 0).trimmed();
    if (shown != shown.toUpper()) return shown;
    static const QHash<QString, QString> own = {{"DNS", "DNS"}, {"DUCKDNS", "DuckDNS"}, {"IMDB", "IMDb"}, {"VPN", "VPN"}, {"VPNS", "VPNs"}, {"SSH", "SSH"}, {"TO", "to"}};
    QStringList words = shown.split(QLatin1Char(' '));
    for (QString& w : words) w = own.value(w, w.left(1) + w.mid(1).toLower());
    return words.join(QLatin1Char(' '));
}

void Cards::setMain(const QString& title)
{
    m_main = title;
    if (m_mover) m_mover->setMain(title);
}

void Cards::setCardShown(const QString& title, bool shown)
{
    if (!m_cards.contains(title)) return;
    if (m_mover) m_mover->settle();                          // nothing in the hand and nothing on its way: it would show again
    m_cards[title].frame->setVisible(shown);
    fit();
}

void Cards::updateStretch()
{
    for (QVBoxLayout* col : {m_left, m_right}) {
        if (!col) continue;
        bool anyTall = false;
        for (auto it = m_cards.cbegin(); it != m_cards.cend(); ++it) {
            // (while a card is held, the place where it lands stands for it)
            QWidget* const w = m_mover && m_mover->dragging() && m_mover->heldCard() == it.key() ? m_mover->spot() : it->frame;
            if (col->indexOf(w) < 0) continue;
            applyHeight(it.key(), w);
            const bool tall = m_tall.contains(it.key()) && isOpen(it.key());
            // The page's main list gets the most of the spare height, Activity the least.
            const int weight = m_tall.indexOf(it.key()) == 0 ? 5 : it.key() == QLatin1String("ACTIVITY") ? 1 : 2;
            col->setStretchFactor(w, tall ? weight : 0);
            anyTall = anyTall || tall;
        }
        col->setStretch(col->count() - 1, anyTall ? 0 : 1);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Locks

bool Cards::isCardLocked(const QString& title) const { return m_s.lockedCards.contains(key(title)); }

void Cards::setLocked(bool locked)
{
    if (m_mover) m_mover->setLocked(locked);
    if (m_edge) m_edge->setHeld(locked);
    for (auto it = m_cards.cbegin(); it != m_cards.cend(); ++it) updateLock(it.key());
}

void Cards::setCardLocked(const QString& title, bool locked, bool save)
{
    if (!m_cards.contains(title)) return;
    const bool was = isCardLocked(title);
    m_s.lockedCards.removeAll(key(title));
    if (locked) m_s.lockedCards << key(title);
    if (m_mover) m_mover->setCardLocked(title, locked);
    updateLock(title);
    if (save && was != locked) emit changed();
}

void Cards::updateLock(const QString& title)
{
    QAbstractButton* lock = m_cards.value(title).lock;
    if (lock) cardlock::show(lock, isCardLocked(title), m_mover ? m_mover->locked() : m_s.lockCards);
    updateCorner(title);
}

// ---------------------------------------------------------------------------------------------------------------
// A card's own size: its corner

int Cards::keptHeight(const QString& title) const
{
    const QString own = title + QLatin1Char('=');
    for (const QString& one : std::as_const(heightsKept()))
        if (one.startsWith(own)) return one.mid(own.size()).toInt();
    return 0;
}

CardStack* Cards::stackOf(const QString& title) const
{
    for (QVBoxLayout* col : {m_left, m_right})
        if (col && col->indexOf(m_cards.value(title).frame) >= 0) return dynamic_cast<CardStack*>(col);
    return nullptr;
}

void Cards::applyHeight(const QString& title, QWidget* inColumn)
{
    const Card c = m_cards.value(title);
    const int h = !c.plain && isOpen(title) ? keptHeight(title) : 0;
    if (inColumn->property("cardHeight").toInt() == h) return;
    inColumn->setProperty("cardHeight", h);
    inColumn->updateGeometry();
    // Fields stay together at the top of a card that is higher than they need; a list takes the room.
    const bool grows = c.body->layout()->expandingDirections() & Qt::Vertical;
    c.frame->layout()->setAlignment(c.body, h > 0 && !grows ? Qt::AlignTop : Qt::Alignment());
}

void Cards::setKeptHeight(const QString& title, int px)
{
    QStringList& all = heightsKept();
    const QString own = title + QLatin1Char('=');
    all.removeIf([&own](const QString& one) { return one.startsWith(own); });
    if (px > 0) all << own + QString::number(px);
    CardStack* stack = stackOf(title);
    if (!stack) return;
    applyHeight(title, m_cards.value(title).frame);
    stack->invalidate();
    stack->activate();
}

// Seen with the pointer on the card, as on a dashboard; a locked or a folded card, and one without a frame, has none.
void Cards::updateCorner(const QString& title)
{
    const Card c = m_cards.value(title);
    if (!c.corner || m_sizing.title == title) return;
    const bool can = m_mover && !c.plain && isOpen(title) && m_mover->canMove(title) && stackOf(title);
    if (can && c.frame->underMouse()) {
        const bool wide = m_mover->columnOf(title) == QLatin1String("left") && m_edge && !sideEmpty() && lockedCard().isEmpty();
        c.corner->setWays(wide ? Qt::Horizontal | Qt::Vertical : Qt::Orientations(Qt::Vertical));
        c.corner->place();
    }
    c.corner->setVisible(can && c.frame->underMouse());
}

void Cards::sizeFrom(const QString& title, const QPoint& global)
{
    if (m_mover) m_mover->settle();
    const Card c = m_cards.value(title);
    m_sizing = {title, global, c.frame->height(), keptHeight(title), leftWidth(), c.corner->ways(), false, heightsKept()};
}

void Cards::sizeTo(const QPoint& global, bool alt)
{
    const QString title = m_sizing.title;
    CardStack* stack = stackOf(title);
    if (!stack || !m_lines) return;
    const QWidget* page = m_leftArea->parentWidget();
    QFrame* f = m_cards.value(title).frame;
    QList<QRect> lines;
    const auto shownAt = [page](const QWidget* w) { return QRect(w->mapTo(page, QPoint(0, 0)), w->size()); };
    if (m_sizing.ways & Qt::Horizontal) {
        bool snapped = false;
        setLeftWidth(snapWidth(m_sizing.width + global.x() - m_sizing.from.x(), alt, &snapped), false);
        if (snapped) lines << columnLine();
    }
    const int least = stack->leastHeight(f), usual = stack->usualHeight(f);
    const int asked = m_sizing.height + global.y() - m_sizing.from.y();
    m_sizing.tooSmall = asked < least - 8;
    int h = qBound(least, asked, 4000);
    if (cardsnap::on(m_s, alt)) {
        const QRect mine = shownAt(f);
        QList<int> to{usual};
        QList<QRect> beside, all;
        for (auto it = m_cards.cbegin(); it != m_cards.cend(); ++it) {
            if (it.key() == title || it->plain || it->frame->isHidden() || !it->frame->isVisible()) continue;
            const QRect r = shownAt(it->frame);
            if (stackOf(it.key()) != stack) {
                beside << r;
                to << r.bottom() + 1 - mine.top() << r.top() - gaps::kCards - mine.top();
            }
            if (!isOpen(it.key())) continue;
            all << r;
            to << r.height();
        }
        to.removeIf([least](int one) { return one < least; });
        if (const auto at = cardsnap::nearest(asked, to)) {
            h = *at;
            const int end = mine.top() + h;              // where the gap below it begins
            bool found = false;
            for (const bool same : {true, false})         // it ends where others end; or where others begin under their gap
                for (const QRect& r : std::as_const(beside)) {
                    if (found && !same) break;
                    if (same ? r.bottom() + 1 != end : r.top() - gaps::kCards != end) continue;
                    found = true;
                    const int left = qMin(mine.left(), r.left()), right = qMax(mine.right(), r.right());
                    lines << QRect(left, qMin(same ? end : end + gaps::kCards / 2 - 1, page->height() - 2), right - left + 1, 2);
                }
            if (!found)
                for (const QRect& r : std::as_const(all)) {
                    if (r.height() != h) continue;
                    lines << QRect(mine.right() + 1, mine.top(), 2, h) << QRect(r.right() + 1, r.top(), 2, r.height());
                    break;
                }
        }
    }
    setKeptHeight(title, h == usual ? 0 : h);
    m_lines->show(lines);
}

void Cards::sizeDone(bool back)
{
    const Sizing was = std::exchange(m_sizing, {});
    if (was.title.isEmpty()) return;
    if (m_lines) m_lines->show({});
    const bool wide = was.ways & Qt::Horizontal;
    if (back) {
        setKeptHeight(was.title, was.kept);
        heightsKept() = was.was;
        m_asked = 0;
        if (wide) fit();
    } else {
        if (wide && m_asked > 0) setLeftWidth(leftWidth(), true);
        if (heightsKept() != was.was) emit changed();
        else if (was.tooSmall && leftWidth() == was.width)
            for (QWidget* w = m_leftArea; w; w = w->parentWidget())
                if (auto* page = qobject_cast<Page*>(w)) {
                    page->tell(QStringLiteral("%1 can't get any smaller.").arg(named(was.title)));
                    break;
                }
    }
    updateCorner(was.title);
}

int Cards::snapWidth(int px, bool alt, bool* snapped) const
{
    const int room = columnsRoom();
    if (!cardsnap::on(m_s, alt) || room <= 0) return px;
    const auto to = cardsnap::nearest(px, {mainLeft() ? room - usualSide() : usualSide(), room / 2});
    if (snapped) *snapped = to.has_value();
    return to.value_or(px);
}

QRect Cards::columnLine() const
{
    return QRect(m_leftArea->geometry().right() + gapOf(m_leftArea) / 2, m_leftArea->y(), 2, m_leftArea->height());
}

// ---------------------------------------------------------------------------------------------------------------
// The columns' widths

int Cards::leftWidth() const { return m_leftArea ? m_leftArea->width() : kLeftWidth; }

bool Cards::mainLeft() const
{
    if (!m_mover || m_main.isEmpty()) return false;
    return (m_mover->heldCard() == m_main ? m_mover->spotColumn() : m_mover->columnOf(m_main)) == QLatin1String("left");
}

// The side column's width is kept for the side it is on: what suits the settings' column needn't suit the other one.
QString Cards::widthKey() const { return mainLeft() ? m_page + QStringLiteral("/right") : m_page; }

int Cards::leastOf(bool left) const
{
    // What the cards in it need (their fields and buttons side by side), with the scroll bar.
    const QWidget* w = left ? m_leftWidget : m_rightWidget;
    const auto* area = qobject_cast<QAbstractScrollArea*>(left ? m_leftArea : m_rightArea);
    return (w ? w->minimumSizeHint().width() : 0) + (area ? area->verticalScrollBar()->sizeHint().width() : 0);
}

int Cards::columnsRoom() const
{
    const QWidget* parent = m_leftArea ? m_leftArea->parentWidget() : nullptr;
    if (!parent || !parent->isVisible() || !parent->layout()) return 0;
    const QMargins m = parent->layout()->contentsMargins();
    return parent->width() - m.left() - m.right() - gapOf(m_leftArea);
}

int Cards::widthFor(int side, int main) const
{
    const QWidget* parent = m_leftArea ? m_leftArea->parentWidget() : nullptr;
    const QMargins m = parent && parent->layout() ? parent->layout()->contentsMargins() : QMargins();
    const bool left = mainLeft();
    if (sideEmpty()) return m.left() + m.right() + qMax(main, leastOf(left));
    return m.left() + m.right() + gapOf(m_leftArea) + qMax(side, leastOf(!left)) + qMax(main, leastOf(left));
}

bool Cards::sideEmpty() const
{
    const QString side = mainLeft() ? QStringLiteral("right") : QStringLiteral("left");
    return m_mover && !m_main.isEmpty() && !m_mover->hasCards(side) && m_mover->spotColumn() != side;
}

int Cards::neededWidth() const { return widthFor(kSideLeast, kMainLeast); }

int Cards::goodWidth() const { return widthFor(kLeftWidth, kMainGood); }

// kLeftWidth, narrower (as far as its cards allow) before the names in the main list are shortened.
int Cards::usualSide() const
{
    const int room = columnsRoom();
    if (m_even && room > 0) return clampSide(qMin(room / 2, room - kMainGood));
    return clampSide(room > 0 ? qBound(kSideUsual, room - kMainGood, kLeftWidth) : kLeftWidth);
}

int Cards::clampSide(int px) const
{
    const bool left = mainLeft();
    const int least = qMax(kSideLeast, leastOf(!left));
    int most = kSideMost;
    if (const int room = columnsRoom(); room > 0) most = qMin(most, room - qMax(kMainLeast, leastOf(left)));
    return qBound(least, px, qMax(least, most));
}

void Cards::setSideWidth(int px)
{
    const bool left = mainLeft();
    QWidget* wide = left ? m_leftArea : m_rightArea;
    QWidget* side = left ? m_rightArea : m_leftArea;
    if (!wide || !side) return;
    if (side->minimumWidth() == px && side->maximumWidth() == px && wide->maximumWidth() == QWIDGETSIZE_MAX) return;
    wide->setMinimumWidth(0);
    wide->setMaximumWidth(QWIDGETSIZE_MAX);
    side->setFixedWidth(px);
    QWidget* parent = m_leftArea->parentWidget();
    if (auto* box = parent ? qobject_cast<QBoxLayout*>(parent->layout()) : nullptr) {
        box->setStretchFactor(wide, 1);
        box->setStretchFactor(side, 0);
        box->activate();
    }
}

void Cards::fit()
{
    if (!m_leftArea || !m_mover) return;
    const bool empty = sideEmpty();
    (mainLeft() ? m_leftArea : m_rightArea)->setVisible(true);
    (mainLeft() ? m_rightArea : m_leftArea)->setVisible(!empty);
    if (m_edge) m_edge->setOff(empty);
    const int asked = m_asked > 0 ? m_asked : m_s.panelWidth(widthKey(), 0);
    setSideWidth(asked > 0 ? clampSide(asked) : usualSide());
    if (m_mover->dragging()) return;                       // (the window isn't made wider under the hand)
    const QSize need(neededWidth(), goodWidth());
    if (need == m_need) return;
    m_need = need;
    emit needChanged();
}

bool Cards::eventFilter(QObject* o, QEvent* e)
{
    if (const QEvent::Type t = e->type(); o->objectName() == QLatin1String("card") || o->objectName() == QLatin1String("plainCard")) {
        if (t == QEvent::Enter || t == QEvent::Leave || t == QEvent::Resize)
            for (auto it = m_cards.cbegin(); it != m_cards.cend(); ++it)
                if (it->frame == o) {
                    if (t == QEvent::Resize) it->corner->place();
                    else updateCorner(it.key());
                }
        return QObject::eventFilter(o, e);
    }
    if (o == m_leftWidget || o == m_rightWidget) {
        if (e->type() == QEvent::LayoutRequest) m_fitSoon.start();
    } else if (e->type() == QEvent::Resize || e->type() == QEvent::Show) {   // the page's columns together
        fit();
        if (e->type() == QEvent::Show) {
            m_fitSoon.start();   // once they are visible
            emit LayoutWatch::it()->changed();
        }
    }
    return QObject::eventFilter(o, e);
}

void Cards::setLeftWidth(int px, bool save)
{
    if (!m_leftArea) return;
    const int room = columnsRoom();
    const int w = clampSide(mainLeft() && room > 0 ? room - px : px);
    m_asked = save ? 0 : w;
    setSideWidth(w);
    if (!save) return;
    const QString key = widthKey();
    const int keep = w == usualSide() ? 0 : w;   // the usual width isn't written down
    const int was = m_s.panelWidth(key, 0);
    m_s.setPanelWidth(key, keep);
    if (was != keep) emit changed();
}

void Cards::resetView()
{
    for (auto it = m_cards.cbegin(); it != m_cards.cend(); ++it) setOpen(it.key(), true, false);
    for (auto it = m_cards.cbegin(); it != m_cards.cend(); ++it) setCardLocked(it.key(), false, false);
    if (m_mover) m_mover->applyOrders({});   // every card back to its usual column and place
    if (m_leftOrder) m_leftOrder->clear();
    if (m_rightOrder) m_rightOrder->clear();
    for (const QString& k : {m_page, m_page + QStringLiteral("/right")}) m_s.setPanelWidth(k, 0);
    heightsKept().clear();
    m_asked = 0;
    fit();
    updateStretch();
}

bool Cards::isUsual() const
{
    for (auto it = m_cards.cbegin(); it != m_cards.cend(); ++it)
        if (!isOpen(it.key()) || isCardLocked(it.key())) return false;
    if (m_leftOrder && !m_leftOrder->isEmpty() && *m_leftOrder != m_usualLeft) return false;
    if (m_rightOrder && !m_rightOrder->isEmpty() && *m_rightOrder != m_usualRight) return false;
    return heightsKept().isEmpty() && m_s.panelWidth(m_page, 0) == 0 && m_s.panelWidth(m_page + QStringLiteral("/right"), 0) == 0;
}

bool Cards::isSeen() const { return m_leftArea && m_leftArea->parentWidget() && m_leftArea->parentWidget()->isVisible(); }

Cards::Kept Cards::kept() const
{
    Kept k;
    for (auto it = m_cards.cbegin(); it != m_cards.cend(); ++it) {
        if (!isOpen(it.key())) k.folded << it.key();
        if (isCardLocked(it.key())) k.locked << it.key();
    }
    if (m_mover) {
        k.left = m_mover->order(QStringLiteral("left"));
        k.right = m_mover->order(QStringLiteral("right"));
    }
    k.heights = heightsKept();
    k.side = m_s.panelWidth(m_page, 0);
    k.main = m_s.panelWidth(m_page + QStringLiteral("/right"), 0);
    return k;
}

void Cards::take(const Kept& k)
{
    for (auto it = m_cards.cbegin(); it != m_cards.cend(); ++it) setCardLocked(it.key(), false, false);   // (a locked one stays where it is)
    if (m_mover) m_mover->applyOrders({{QStringLiteral("left"), k.left}, {QStringLiteral("right"), k.right}});
    const bool usual = k.left == m_usualLeft && k.right == m_usualRight;     // (that isn't written down)
    if (m_leftOrder) *m_leftOrder = usual ? QStringList() : k.left;
    if (m_rightOrder) *m_rightOrder = usual ? QStringList() : k.right;
    for (auto it = m_cards.cbegin(); it != m_cards.cend(); ++it) {
        setOpen(it.key(), !k.folded.contains(it.key()), false);
        setCardLocked(it.key(), k.locked.contains(it.key()), false);
    }
    heightsKept() = k.heights;
    m_s.setPanelWidth(m_page, k.side);
    m_s.setPanelWidth(m_page + QStringLiteral("/right"), k.main);
    m_asked = 0;
    fit();
    updateStretch();
    emit changed();
}
