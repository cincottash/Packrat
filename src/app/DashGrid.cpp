#include "DashGrid.h"

#include "Cards.h"
#include "HeldCard.h"
#include "MenuHelp.h"
#include "Page.h"
#include "LayoutWatch.h"
#include "SidePanels.h"

#include <QAbstractScrollArea>
#include <QApplication>
#include <QComboBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <climits>
#include <utility>

using namespace core::grid;

namespace {

const QString kNoCards = QStringLiteral("-");

}  // namespace

DashGrid::DashGrid(Settings& s, const QString& key, QWidget* parent) : QWidget(parent), m_s(s), m_key(key), m_locked(s.lockCards)
{
    connect(this, &DashGrid::changed, LayoutWatch::it(), &LayoutWatch::changed);
    m_slide.setStartValue(0.0);
    m_slide.setEndValue(1.0);
    m_slide.setEasingCurve(QEasingCurve::OutCubic);
    connect(&m_slide, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        const double t = v.toDouble();
        for (auto it = m_way.cbegin(); it != m_way.cend(); ++it) {
            QFrame* f = card(it.key());
            if (!f || it.key() == m_held) continue;
            const QRect a = it.value().first, b = it.value().second;
            const auto mid = [t](int x, int y) { return qRound(x + (y - x) * t); };
            f->setGeometry(mid(a.x(), b.x()), mid(a.y(), b.y()), mid(a.width(), b.width()), mid(a.height(), b.height()));
        }
    });
    m_scrollTimer.setInterval(30);
    connect(&m_scrollTimer, &QTimer::timeout, this, &DashGrid::scroll);
}

DashGrid::~DashGrid()
{
    if (!m_held.isEmpty()) releaseMouse();
    delete m_hand;                                        // (it is the window's)
}

void DashGrid::add(const Kind& k) { m_kinds << k; }

void DashGrid::setRowHeights(double least, double most, int folded)
{
    m_rowLeast = least;
    m_rowMost = most;
    m_foldedRows = folded;
}

void DashGrid::setFine(int columns, int narrow)
{
    m_all = m_columns = columns;
    m_narrow = narrow;
    m_edges = true;
    setMouseTracking(true);
}

const DashGrid::Kind* DashGrid::kind(const QString& id) const
{
    for (const Kind& k : m_kinds)
        if (k.id == id) return &k;
    return nullptr;
}

// ---------------------------------------------------------------------------------------------------------------
// The layout, in the settings

QStringList& DashGrid::kept() { return m_s.boardCards[m_key + (m_columns == m_all ? QStringLiteral("/grid") : QStringLiteral("/narrow"))]; }

void DashGrid::start()
{
    m_started = true;
    m_columns = testAttribute(Qt::WA_Resized) ? fitting() : m_all;
    // The cards of the wide layout are the ones there are; a narrow window only places them in its own way.
    const QStringList text = m_s.boardCards[m_key + QStringLiteral("/grid")];
    Layout wide;
    if (text.isEmpty()) {
        for (const Kind& k : std::as_const(m_kinds))
            if (k.atStart) wide << Cell{k.id, k.usual.x(), k.usual.y(), k.usual.width(), k.usual.height()};
    } else {
        for (const Cell& c : fromText(text, m_all))
            if (kind(c.id)) wide << c;                   // (a card of another version of the app)
    }
    m_layout = wide;
    if (m_columns != m_all) {
        const Layout own = fromText(m_s.boardCards[m_key + QStringLiteral("/narrow")], m_columns);
        if (text.isEmpty())
            for (Cell& c : wide)
                if (const Kind* k = kind(c.id); k && k->low > 0) c.h = k->low;
        Layout all = narrowed(wide, m_all, m_columns);
        for (Cell& c : all)
            if (const int i = indexOf(own, c.id); i >= 0) c = own.at(i);
        m_layout = tidy(all, m_columns);
    }
    m_folding.clear();
    for (auto it = m_cards.cbegin(); it != m_cards.cend(); ++it)
        if (indexOf(m_layout, it.key()) < 0) it->frame->hide();
    for (const Cell& c : std::as_const(m_layout)) {
        make(c.id);
        updateCard(c.id);
    }
    arrange(false);
}

void DashGrid::closeUp()
{
    const Layout l = closed(m_now, m_columns);
    if (l == m_now) return;
    m_now = l;
    for (Cell& c : m_layout)                              // (a folded card keeps the height it has unfolded)
        if (const int i = indexOf(m_now, c.id); i >= 0) {
            c.x = m_now.at(i).x;
            c.y = m_now.at(i).y;
        }
}

void DashGrid::arrange(bool slide, bool close)
{
    Layout l = m_layout;
    if (m_locked && !m_away.isEmpty()) {   // Lock Cards holds what is seen: a card with nothing to show leaves no hole
        l.removeIf([this](const Cell& c) { return isAway(c.id); });
        for (Cell& c : l) c.fixed = isCardLocked(c.id);
        l = tidy(l, m_columns);
    }
    m_now = tidy(asShown(withLocks(l)), m_columns);
    if (close) closeUp();
    shape();
    for (const Cell& c : std::as_const(m_layout)) {
        QFrame* f = card(c.id);
        const int i = indexOf(m_now, c.id);
        if (i >= 0 && f->isHidden()) f->setGeometry(place(m_now.at(i)));   // it appears at its place, and doesn't slide there
        f->setVisible(i >= 0);
    }
    take(m_now, slide);
}

void DashGrid::setAway(const QString& id, bool away)
{
    if (away == m_away.contains(id)) return;
    if (away) m_away.insert(id);
    else m_away.remove(id);
    if (!m_started || m_customizing || !isShown(id)) return;
    for (const Cell& c : std::as_const(m_layout))
        if (!m_cards.contains(c.id)) return;   // a card being filled says so: once all are there, they are placed
    if (!m_held.isEmpty()) m_later = true;
    else arrange(true);
}

int DashGrid::fitting() const
{
    // The list of cards beside it, while customizing, makes it narrower: the cards stay as they are then.
    if (m_customizing) return m_columns;
    return width() < m_narrow ? m_all / 2 : m_all;
}

void DashGrid::keep()
{
    kept() = m_layout.isEmpty() ? QStringList{kNoCards} : toText(m_layout);
    emit changed();
}

void DashGrid::showEvent(QShowEvent* e)
{
    QWidget::showEvent(e);
    emit LayoutWatch::it()->changed();
}

bool DashGrid::isUsual() const
{
    for (const auto& [name, list] : m_s.boardCards)
        if (name.startsWith(m_key + QLatin1Char('/')) && !list.isEmpty()) return false;
    for (const QStringList* l : {&m_s.foldedCards, &m_s.lockedCards})
        for (const QString& one : *l)
            if (one.startsWith(m_key + QLatin1Char('/'))) return false;
    return true;
}

void DashGrid::reset()
{
    if (!m_held.isEmpty()) release(true);
    if (!isUsual()) remember();
    forget();
    start();
    for (const Kind& k : std::as_const(m_kinds)) {
        emit shownChanged(k.id);
        if (!k.parts.isEmpty()) emit partsChanged(k.id);
    }
    emit changed();
}

void DashGrid::forget()
{
    const QString mine = m_key + QLatin1Char('/');
    for (auto& [name, list] : m_s.boardCards)
        if (name.startsWith(mine)) list.clear();
    for (QStringList* l : {&m_s.foldedCards, &m_s.lockedCards}) l->removeIf([&mine](const QString& one) { return one.startsWith(mine); });
}

DashGrid::Step DashGrid::step() const
{
    const QString mine = m_key + QLatin1Char('/');
    Step s;
    for (const auto& [name, list] : m_s.boardCards)
        if (name.startsWith(mine) && !list.isEmpty()) s.boards.emplace(name, list);
    for (const auto& [from, to] : {std::pair(&m_s.foldedCards, &s.folded), std::pair(&m_s.lockedCards, &s.locked)})
        for (const QString& one : *from)
            if (one.startsWith(mine)) *to << one;
    return s;
}

void DashGrid::remember()
{
    const Step s = step();
    if (!m_steps.isEmpty() && m_steps.last() == s) return;
    m_steps << s;
    if (m_steps.size() > 60) m_steps.removeFirst();
}

void DashGrid::undo()
{
    if (!m_held.isEmpty()) release(true);
    if (m_steps.isEmpty()) return;
    const Step s = m_steps.takeLast();
    forget();
    for (const auto& [name, list] : s.boards) m_s.boardCards[name] = list;
    m_s.foldedCards << s.folded;
    m_s.lockedCards << s.locked;
    start();
    for (const Kind& k : std::as_const(m_kinds)) {
        emit shownChanged(k.id);
        if (!k.parts.isEmpty()) emit partsChanged(k.id);
    }
    emit changed();
}

Layout DashGrid::withLocks(Layout l) const
{
    for (Cell& c : l) c.fixed = m_locked || isCardLocked(c.id);   // Lock Cards: also where a card folds, the others stay
    return l;
}

Layout DashGrid::asShown(Layout l) const
{
    l.removeIf([this](const Cell& c) { return isAway(c.id); });
    for (Cell& c : l)
        if (isFolded(c.id)) c.h = qMin(c.h, m_foldedRows);
    return l;
}

// ---------------------------------------------------------------------------------------------------------------
// The cards

void DashGrid::make(const QString& id)
{
    if (m_cards.contains(id)) return;
    const Kind* k = kind(id);
    Card c;
    c.frame = new QFrame(this);
    c.frame->setObjectName(QStringLiteral("card"));
    c.frame->setProperty("dash", id);
    c.head = new QWidget(c.frame);
    auto* h = new QHBoxLayout(c.head);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(4);
    auto* title = new CardTitle(k->plain ? QString() : k->name.toUpper());
    title->cut = Qt::ElideRight;
    c.title = title;
    c.title->setObjectName(QStringLiteral("cardTitle"));
    h->addWidget(c.title, k->beside ? 0 : 1);
    if (k->beside) {
        c.beside = k->beside();
        h->addSpacing(8);
        h->addWidget(c.beside, 1);
    }
    if (k->linked) {
        c.link = new QToolButton;
        c.link->setObjectName(QStringLiteral("link"));
        c.link->setText(k->link);
        c.link->setCursor(Qt::PointingHandCursor);
        c.link->setProperty("wanted", !k->link.isEmpty());
        h->addWidget(c.link);
        connect(c.link, &QToolButton::clicked, this, [run = k->linked] { run(); });
    }
    c.show = cardlock::fold();
    c.show->setText(k->folds ? QStringLiteral("Hide") : QStringLiteral("Show"));
    h->addWidget(c.show);
    c.more = cardlock::dots();
    c.more->setToolTip(QStringLiteral("What it shows, folding, locking and removing"));
    if (k->plain) {
        h->addWidget(c.more);
    } else {                                              // over the title's end: it comes with the pointer, and the title stays as it is
        c.more->setParent(c.head);
        c.more->setProperty("over", true);
        c.more->setFixedSize(34, 20);
        c.head->setFixedHeight(k->control ? 28 : 22);
    }
    c.lock = cardlock::make();
    h->addWidget(c.lock);
    c.body = new QWidget(c.frame);
    auto* b = new QVBoxLayout(c.body);
    b->setContentsMargins(0, 0, 0, 0);
    b->setSpacing(6);
    if (!k->plain) {
        auto* v = new QVBoxLayout(c.frame);
        v->setContentsMargins(14, k->control ? 7 : 10, 12, 12);   // (the titles of cards side by side are on one line)
        v->setSpacing(6);
        v->addWidget(c.head);
        v->addWidget(c.body, 1);
    } else {
        auto* v = new QVBoxLayout(c.frame);
        v->setContentsMargins(14, 11, 14, 11);
        v->addWidget(c.body, 1);
        c.head->setAttribute(Qt::WA_StyledBackground);
        c.head->raise();
    }
    c.grip = new CardGrip(c.frame, c.head, c.body, !k->plain);
    c.corner = new CardCorner(c.frame);
    m_cards.insert(id, c);
    k->fill(b);
    c.frame->installEventFilter(this);
    c.corner->installEventFilter(this);
    c.corner->setProperty("dash", id);
    if (k->opens) {
        c.title->setProperty("dash", id);
        c.title->installEventFilter(this);
        c.title->setMouseTracking(true);
    }
    connect(c.show, &QToolButton::clicked, this, [this, id] { setFolded(id, !isFolded(id)); });
    connect(c.lock, &QAbstractButton::clicked, this, [this, id] { setCardLocked(id, !isCardLocked(id)); });
    connect(c.more, &QToolButton::clicked, this, [this, id] {
        QMenu* m = menuFor(id, this);
        m->setAttribute(Qt::WA_DeleteOnClose);
        const QToolButton* b = m_cards.value(id).more;
        m->popup(b->mapToGlobal(QPoint(0, b->height() + 2)));
    });
}

void DashGrid::setTitle(const QString& id, const QString& text, bool asTyped)
{
    const QString t = asTyped ? text : text.toUpper();
    if (m_cards.contains(id) && m_cards.value(id).title->text() != t) m_cards.value(id).title->setText(t);
}

void DashGrid::setLink(const QString& id, const QString& text, const QString& whyNot)
{
    QToolButton* b = m_cards.value(id).link;
    if (!b) return;
    b->setText(text);
    b->setProperty("wanted", !text.isEmpty());
    b->setEnabled(whyNot.isEmpty());
    b->setToolTip(whyNot);
    updateCard(id);
}

// The dots beside the padlock (or the link, or Show). While the user customizes they are always there, and the title is
// shortened before them.
void DashGrid::placeDots(const QString& id)
{
    const Card c = m_cards.value(id);
    if (kind(id)->plain) return;
    c.more->setVisible(c.frame->underMouse() || m_held == id || m_customizing);
    const int room = m_customizing ? 26 : 0;
    if (c.title->contentsMargins().right() != room) c.title->setContentsMargins(0, 0, room, 0);
    c.head->layout()->activate();
    int right = c.head->width();
    for (const QWidget* w : QList<QWidget*>{c.lock, c.show, c.link})
        if (w && !w->isHidden()) right = qMin(right, w->x() - 4);
    if (kind(id)->control && c.beside && !c.beside->isHidden())
        if (const auto* box = c.beside->findChild<QComboBox*>()) right = qMin(right, c.beside->x() + box->x() - 4);
    c.more->move(right - c.more->width(), (c.head->height() - c.more->height()) / 2);
    c.more->raise();
}

// A card without a title of its own: its dots and padlock at the top right; folded, its name beside them.
void DashGrid::placeHead(const QString& id)
{
    const Card c = m_cards.value(id);
    const int w = isFolded(id) ? c.frame->width() - 24 : c.head->sizeHint().width();
    const bool low = c.frame->height() < 72;               // two lines of text: over the first one
    c.head->setGeometry(c.frame->width() - w - 10, low ? 4 : 7, w, low ? 22 : 24);
}

void DashGrid::updateCard(const QString& id)
{
    const Card c = m_cards.value(id);
    if (!c.frame) return;
    const Kind* k = kind(id);
    const bool folded = isFolded(id), free = canMove(id), over = c.frame->underMouse() || m_held == id;
    cardlock::show(c.lock, isCardLocked(id), m_locked);
    c.show->setVisible(folded || k->folds);
    if (k->folds) {
        c.show->setText(folded ? QStringLiteral("Show") : QStringLiteral("Hide"));
        c.show->setToolTip(folded ? QStringLiteral("Shows what is in this card again.") : QStringLiteral("Folds this card up to its title."));
    }
    if (c.beside) c.beside->setVisible(!folded);
    if (c.link) c.link->setVisible(!folded && c.link->property("wanted").toBool());
    c.body->setVisible(!folded);
    if (k->plain) c.more->setVisible(over || m_customizing);
    placeDots(id);
    c.corner->setVisible(free && !folded && (over || m_customizing));
    c.corner->raise();
    if (k->plain) {
        c.title->setText(folded ? k->name.toUpper() : QString());
        c.head->setVisible(folded || over || m_customizing || isCardLocked(id));
        placeHead(id);
        c.head->raise();
    }
    const QString held = free ? QStringLiteral("Drag this card from here to another place.")
                              : m_locked ? QStringLiteral("Lock Cards is on: every card stays where it is.") : QStringLiteral("Locked in place: its padlock unlocks it.");
    const bool cut = c.title->fontMetrics().horizontalAdvance(c.title->text()) > c.title->contentsRect().width();
    c.title->setToolTip((cut && !k->plain ? k->name + QLatin1Char('\n') : QString()) + (k->opens ? QStringLiteral("A click opens the page %1.\n%2").arg(k->page, held) : held));
    c.grip->setFree(free, held);
    c.grip->setShown(over);
    showTitleHand(id, c.title->mapFromGlobal(QCursor::pos()));
}

// The words of a title that opens a page are a link; beside them its row takes hold of the card.
bool DashGrid::onWords(const QString& id, const QPoint& inTitle) const
{
    const QLabel* t = m_cards.value(id).title;
    return kind(id)->opens && t->rect().contains(inTitle) && inTitle.x() <= t->contentsRect().left() + t->fontMetrics().horizontalAdvance(t->text()) + 4;
}

void DashGrid::showTitleHand(const QString& id, const QPoint& inTitle)
{
    m_cards.value(id).title->setCursor(onWords(id, inTitle) ? Qt::PointingHandCursor : canMove(id) ? Qt::OpenHandCursor : Qt::ArrowCursor);
}

bool DashGrid::isShown(const QString& id) const { return indexOf(m_layout, id) >= 0; }

void DashGrid::setShown(const QString& id, bool shown)
{
    const Kind* k = kind(id);
    if (!k || shown == isShown(id)) return;
    m_gaps |= m_locked;
    if (!m_held.isEmpty()) release(true);
    remember();
    if (shown) {
        Cell c{id, k->usual.x(), k->usual.y(), k->usual.width(), k->usual.height()};
        if (m_columns != m_all) c.w = qMin(m_columns, qMax(k->least.width(), (c.w + 1) / 2));
        make(id);
        m_layout = added(withLocks(m_layout), c, m_columns);
        updateCard(id);
    } else {
        m_layout = removed(withLocks(m_layout), id, m_columns);
        if (QFrame* f = card(id)) f->hide();
    }
    if (m_columns != m_all) {                          // the wide layout has the same cards
        QStringList& wide = m_s.boardCards[m_key + QStringLiteral("/grid")];
        Layout l;
        if (wide.isEmpty()) {
            for (const Kind& one : std::as_const(m_kinds))
                if (one.atStart) l << Cell{one.id, one.usual.x(), one.usual.y(), one.usual.width(), one.usual.height()};
        } else {
            l = fromText(wide, m_all);
        }
        l = shown ? added(withLocks(l), {id, 0, 0, k->usual.width(), k->usual.height()}, m_all) : removed(withLocks(l), id, m_all);
        wide = l.isEmpty() ? QStringList{kNoCards} : toText(l);
    }
    arrange(true, true);
    keep();
    emit shownChanged(id);
}

bool DashGrid::partShown(const QString& id, const QString& part) const
{
    const auto it = m_s.boardCards.find(m_key + QStringLiteral("/parts"));
    const Kind* k = kind(id);
    const bool usual = !k || !k->partsOff.contains(part);
    return it != m_s.boardCards.end() && it->second.contains(id + QLatin1Char(':') + part) ? !usual : usual;
}

void DashGrid::setPartShown(const QString& id, const QString& part, bool shown)
{
    if (shown == partShown(id, part)) return;
    remember();
    QStringList& changedParts = m_s.boardCards[m_key + QStringLiteral("/parts")];   // the ones that aren't as at the start
    const QString name = id + QLatin1Char(':') + part;
    if (!changedParts.removeAll(name)) changedParts << name;
    emit partsChanged(id);
    emit changed();
}

bool DashGrid::isFolded(const QString& id) const { return m_s.foldedCards.contains(key(id)); }

void DashGrid::openFor(const QWidget* inside)
{
    for (auto it = m_cards.cbegin(); it != m_cards.cend(); ++it)
        if (it->body && it->body->isAncestorOf(inside)) {
            const QString id = it.key();
            if (!isShown(id)) setShown(id, true);
            if (isFolded(id)) setFolded(id, false);
            return;
        }
}

void DashGrid::setFolded(const QString& id, bool folded)
{
    if (folded == isFolded(id)) return;
    m_gaps |= m_locked;
    remember();
    m_s.foldedCards.removeAll(key(id));
    if (folded) m_s.foldedCards << key(id);
    updateCard(id);
    if (folded) {
        Folding f{m_layout, {}, kept()};
        arrange(true, true);
        if (m_layout != f.before) {
            f.after = m_layout;
            m_folding.insert(id, f);
            keep();
            return;
        }
    } else if (const Folding f = m_folding.take(id); !f.after.isEmpty() && f.after == m_layout) {   // nothing was changed since: as it was
        m_layout = f.before;
        kept() = f.text;
        arrange(true);
    } else {
        settle();
        return;
    }
    emit changed();
}

void DashGrid::settle()
{
    const Layout was = m_layout;
    arrange(true, true);
    if (m_layout != was) keep();
    else emit changed();
}

bool DashGrid::isCardLocked(const QString& id) const { return m_s.lockedCards.contains(key(id)); }
bool DashGrid::canMove(const QString& id) const { return !m_locked && !isCardLocked(id); }

void DashGrid::setCardLocked(const QString& id, bool locked)
{
    if (locked == isCardLocked(id)) return;
    remember();
    m_s.lockedCards.removeAll(key(id));
    if (locked) m_s.lockedCards << key(id);
    // It stays where it is seen now: with a folded card above, that isn't where the kept layout has it.
    for (Cell& c : m_layout)
        if (const int i = indexOf(m_now, c.id); i >= 0) {
            c.x = m_now.at(i).x;
            c.y = m_now.at(i).y;
        }
    updateCard(id);
    if (m_edges) update();
    arrange(true, true);
    keep();
}

void DashGrid::setLocked(bool locked)
{
    if (!m_held.isEmpty()) release(true);
    const bool other = locked != m_locked;
    m_locked = locked;
    for (const Cell& c : std::as_const(m_layout)) updateCard(c.id);
    if (m_edges) update();                                // the bars between the cards are there only while they can be dragged
    if (!other || locked || !m_started) return;
    if (!std::exchange(m_gaps, false)) return arrange(true);
    const Layout was = m_layout;                          // the gap of a card that was folded or taken away meanwhile closes now
    arrange(true, true);
    if (m_layout == was) return;
    remember();
    keep();
}

void DashGrid::setCustomizing(bool on)
{
    const bool other = on != m_customizing && !m_away.isEmpty();
    m_customizing = on;
    for (const Cell& c : std::as_const(m_layout)) updateCard(c.id);
    if (!on && m_started && fitting() != m_columns) start();
    else if (other && m_started) arrange(true);
}

void DashGrid::addParts(QMenu* m, const QString& id)
{
    const Kind* k = kind(id);
    if (!k) return;
    for (const auto& [part, text] : k->parts) {
        QAction* a = m->addAction(QString(text).replace(QLatin1Char('&'), QLatin1String("&&")));   // (a drive's name can have one)
        a->setCheckable(true);
        a->setChecked(partShown(id, part));
        connect(a, &QAction::toggled, this, [this, id, part](bool on) { setPartShown(id, part, on); });
    }
}

QMenu* DashGrid::partsMenu(const QString& id, QWidget* parent)
{
    auto* m = new menus::StayOpenMenu(parent);
    addParts(m, id);
    return m;
}

void DashGrid::setParts(const QString& id, const QList<QPair<QString, QString>>& parts)
{
    for (Kind& k : m_kinds) {
        if (k.id != id || k.parts == parts) continue;
        k.parts = parts;
        emit partsKnown(id);
    }
}

void DashGrid::setUsual(const QString& id, const QRect& cells)
{
    for (Kind& k : m_kinds) {
        if (k.id != id || k.usual == cells) continue;
        k.usual = cells;
        if (m_started && m_held.isEmpty() && isUsual()) start();
    }
}

QMenu* DashGrid::menuFor(const QString& id, QWidget* parent)
{
    auto* m = new QMenu(parent);
    m->setToolTipsVisible(true);
    const Kind* k = kind(id);
    if (!k) return m;
    if (k->opens) {
        m->addAction(QStringLiteral("Open %1").arg(k->page), this, [run = k->opens] { run(); });
        m->addSeparator();
    }
    if (!k->parts.isEmpty()) {
        QMenu* what = partsMenu(id, m);
        what->setTitle(QStringLiteral("What It Shows"));
        m->addMenu(what);
        m->addSeparator();
    }
    const bool folded = isFolded(id), own = isCardLocked(id);
    m->addAction(folded ? QStringLiteral("Show Contents") : QStringLiteral("Hide Contents"), this, [this, id, folded] { setFolded(id, !folded); });
    QAction* lock = m->addAction(own ? QStringLiteral("Unlock Card") : QStringLiteral("Lock Card"), this, [this, id, own] { setCardLocked(id, !own); });
    lock->setEnabled(!m_locked);
    if (m_locked) lock->setToolTip(QStringLiteral("Lock Cards is on: every card stays where it is."));
    cardsnap::addTo(m, m_s);
    m->addSeparator();
    QAction* gone = m->addAction(QStringLiteral("Remove Card"), this, [this, id] { setShown(id, false); });
    gone->setToolTip(m_locked ? QStringLiteral("Lock Cards is on: every card stays where it is.") : QStringLiteral("Customize has it in its list, to add it again."));
    gone->setEnabled(!m_locked);
    return m;
}

// ---------------------------------------------------------------------------------------------------------------
// Places

void DashGrid::shape()
{
    if (!m_held.isEmpty()) return;
    const int n = m_windowRows > 0 ? m_windowRows : rows(m_now), room = view() ? view()->height() : height();
    // The rows get as high as fills the window, within what looks right.
    const double fitted = n > 0 ? double(room + kGap) / n - kGap : m_rowLeast;
    const double most = m_widens ? m_rowMost * qBound(1.0, width() / 1550.0, 1.5) : m_rowMost;   // (wide cards that stay low look empty)
    m_rowHeight = qBound(m_rowLeast, fitted, most);
    grow();
}

void DashGrid::grow()
{
    int n = rows(m_now);
    if (!m_held.isEmpty()) n += 2;                        // room to drop it below everything
    const int need = n > 0 ? qRound(n * (m_rowHeight + kGap) - kGap) : 0;
    if (minimumHeight() != need) setMinimumHeight(need);
}

// Under a folded card the next one begins right below it, however high the rows are, and ends where it did.
QRect DashGrid::place(const Cell& c) const
{
    QRect r = cellRect(c);
    int top = -1;
    for (const Cell& o : std::as_const(m_now)) {
        if (o.id == c.id || o.y + o.h != c.y || o.x >= c.x + c.w || c.x >= o.x + o.w) continue;
        if (!isFolded(o.id)) return r;
        top = qMax(top, place(o).bottom() + 1 + kGap);
    }
    if (top < 0 || top >= r.top()) return r;
    if (isFolded(c.id)) r.moveTop(top);
    else r.setTop(top);
    return r;
}

QRect DashGrid::cellRect(const Cell& c) const
{
    // Edges from the whole width, so that the last card ends where the page does.
    const double column = double(width() + kGap) / m_columns, row = m_rowHeight + kGap;
    const int left = qRound(c.x * column), right = qRound((c.x + c.w) * column) - kGap;
    const int top = qRound(c.y * row), bottom = qRound((c.y + c.h) * row) - kGap;
    // A folded card is a line, however high the rows are.
    return QRect(left, top, right - left, isFolded(c.id) ? qMin(bottom - top, 46) : bottom - top);
}

QPoint DashGrid::cellAt(const QPointF& topLeft) const
{
    return QPoint(qRound(topLeft.x() * m_columns / (width() + kGap)), qRound(topLeft.y() / (m_rowHeight + kGap)));
}

void DashGrid::take(const Layout& l, bool slide)
{
    m_now = l;
    m_slide.stop();
    m_way.clear();
    for (const Cell& c : l) {
        QFrame* f = card(c.id);
        if (!f) continue;
        const QRect to = place(c);
        if (c.id == m_held || c.id == m_landing) {
            m_spot = to;
            continue;
        }
        if (f->geometry() == to) continue;
        if (slide && m_slideMs > 0 && isVisible()) m_way.insert(c.id, {f->geometry(), to});
        else f->setGeometry(to);
    }
    if (!m_way.isEmpty()) {
        m_slide.setDuration(m_slideMs);
        m_slide.start();
    }
    update();
}

void DashGrid::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    if (!m_started || m_makingWay) return;
    land();
    if (!m_held.isEmpty()) {
        if (e->size().width() == e->oldSize().width()) return;    // (room added below, for the drop)
        if (fitting() == m_columns) {                             // a scroll bar came or went: the card stays in the hand
            take(m_now, false);
            return;
        }
        release(true);
    }
    if (fitting() != m_columns) {
        start();
        return;
    }
    shape();
    take(m_now, false);
}

void DashGrid::hideEvent(QHideEvent* e)
{
    QWidget::hideEvent(e);
    m_edgeHeld = false;
    m_lines.show({});
    if (!m_held.isEmpty()) release(true);                 // another page: nothing stays in the hand over it
    land();
}

void DashGrid::paintEvent(QPaintEvent* e)
{
    QWidget::paintEvent(e);
    QPainter p(this);
    if (m_held.isEmpty() && m_landing.isEmpty()) {       // where an edge can be dragged: a short bar in its middle
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        QColor bars = palette().color(QPalette::WindowText);     // as pale as a scroll bar
        bars.setAlphaF(0.32f);
        for (const Edge& edge : edges()) {
            p.setBrush(edge == m_edge ? palette().color(QPalette::Highlight) : bars);
            QRectF bar(0, 0, edge.upright ? 5 : qMin(50, edge.rect.width() / 2), edge.upright ? qMin(50, edge.rect.height() / 2) : 5);
            bar.moveCenter(QRectF(edge.rect).center());
            p.drawRoundedRect(bar, 2.5, 2.5);
        }
        return;
    }
    cardlock::paintPlace(p, m_spot, palette(), !m_corner);
}

// ---------------------------------------------------------------------------------------------------------------
// The edges between the cards (setFine)

QList<DashGrid::Edge> DashGrid::edges() const
{
    QList<Edge> out;
    if (!m_edges || m_locked || !m_held.isEmpty()) return out;
    for (const bool upright : {true, false}) {
        QList<QPair<int, Edge>> found;                   // where in the grid
        for (const Cell& a : m_now)
            for (const Cell& b : m_now) {
                const int at = upright ? a.x + a.w : a.y + a.h;
                if (at != (upright ? b.x : b.y) || a.id == b.id) continue;
                if (upright ? a.y >= b.y + b.h || b.y >= a.y + a.h : a.x >= b.x + b.w || b.x >= a.x + a.w) continue;
                const QRect one = place(a), two = place(b);
                Edge e{upright, {a.id}, {b.id}, {}};
                e.rect = upright ? QRect(QPoint(one.right() + 1, qMax(one.top(), two.top())), QPoint(two.left() - 1, qMin(one.bottom(), two.bottom())))
                                 : QRect(QPoint(qMax(one.left(), two.left()), one.bottom() + 1), QPoint(qMin(one.right(), two.right()), two.top() - 1));
                for (qsizetype i = found.size() - 1; i >= 0; --i) {   // the same edge as another one's: they move together
                    const Edge& o = found.at(i).second;
                    if (found.at(i).first != at || (!o.before.contains(a.id) && !o.after.contains(b.id))) continue;
                    e.before = o.before + e.before;
                    e.after = o.after + e.after;
                    e.rect |= o.rect;
                    found.removeAt(i);
                }
                e.before.removeDuplicates();
                e.after.removeDuplicates();
                found << qMakePair(at, e);
            }
        for (const auto& [at, e] : std::as_const(found)) {
            const QStringList all = e.before + e.after;
            if (std::all_of(all.begin(), all.end(), [this](const QString& id) { return canMove(id) && !isFolded(id); })) out << e;
        }
    }
    return out;
}

void DashGrid::mousePressEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton) return QWidget::mousePressEvent(e);
    m_edge = {};
    for (const Edge& one : edges())
        if (one.rect.contains(e->position().toPoint())) m_edge = one;
    if (m_edge.before.isEmpty()) return QWidget::mousePressEvent(e);
    land();
    m_edgeHeld = true;
    m_before = m_now;
    m_pressAt = e->globalPosition();
}

void DashGrid::mouseMoveEvent(QMouseEvent* e)
{
    if (!m_edgeHeld) {
        Edge under;
        if (!(e->buttons() & Qt::LeftButton))
            for (const Edge& one : edges())
                if (one.rect.contains(e->position().toPoint())) under = one;
        if (under == m_edge) return;
        m_edge = under;
        if (under.before.isEmpty()) unsetCursor();
        else setCursor(under.upright ? Qt::SplitHCursor : Qt::SplitVCursor);
        setToolTip(under.before.isEmpty() ? QString() : QStringLiteral("Drag to share the room between the cards another way."));
        update();
        return;
    }
    const bool up = m_edge.upright;
    const QPointF way = e->globalPosition() - m_pressAt;
    m_alt = e->modifiers() & Qt::AltModifier;
    int by = qRound((up ? way.x() : way.y()) / pitch(up));
    const Cell& first = m_before.at(indexOf(m_before, m_edge.before.first()));
    const int from = up ? first.x + first.w : first.y + first.h;
    if (const QList<int> to = snaps() ? borders(up, from + (up ? way.x() : way.y()) / pitch(up), m_before, m_edge.before + m_edge.after) : QList<int>(); !to.isEmpty())
        by = to.first() - from;
    const auto size = [up](const Cell& c) { return up ? c.w : c.h; };
    const auto least = [this, up](const QString& id) {
        const QSize s = kind(id)->least;
        return !up ? s.height() : m_columns == m_all ? s.width() : (s.width() + 1) / 2;
    };
    for (const Cell& c : std::as_const(m_before)) {      // none smaller than it can get
        if (m_edge.before.contains(c.id)) by = qMax(by, qMin(0, least(c.id) - size(c)));
        if (m_edge.after.contains(c.id)) by = qMin(by, qMax(0, size(c) - least(c.id)));
    }
    Layout l;
    for (;; by -= by > 0 ? 1 : -1) {
        l = m_before;
        for (Cell& c : l) {
            if (m_edge.before.contains(c.id)) (up ? c.w : c.h) += by;
            if (!m_edge.after.contains(c.id)) continue;
            (up ? c.x : c.y) += by;
            (up ? c.w : c.h) -= by;
        }
        const bool fits = std::none_of(l.cbegin(), l.cend(), [&l](const Cell& a) { return std::any_of(l.cbegin(), l.cend(), [&a](const Cell& b) { return a.id != b.id && a.meets(b); }); });
        if (fits || !by) break;
    }
    m_lines.show(snaps() ? linesAt(up, from + by, l, m_edge.before + m_edge.after, true) : QList<QRect>());
    if (l == m_now) return;
    take(l, false);
    for (const Edge& one : edges())
        if (one.upright == up && one.before == m_edge.before) m_edge.rect = one.rect;
}

void DashGrid::mouseReleaseEvent(QMouseEvent* e)
{
    if (!m_edgeHeld || e->button() != Qt::LeftButton) return QWidget::mouseReleaseEvent(e);
    m_edgeHeld = false;
    m_lines.show({});
    if (m_now != m_before) {
        remember();
        for (Cell& c : m_layout)
            if (const int i = indexOf(m_now, c.id); i >= 0) {
                const int h = isFolded(c.id) ? c.h : m_now.at(i).h;
                c = m_now.at(i);
                c.h = h;
            }
        keep();
    }
    leaveEvent(nullptr);
}

void DashGrid::leaveEvent(QEvent* e)
{
    if (e) QWidget::leaveEvent(e);
    if (m_edgeHeld || m_edge.before.isEmpty()) return;
    m_edge = {};
    unsetCursor();
    setToolTip({});
    update();
}

// ---------------------------------------------------------------------------------------------------------------
// The mouse

bool DashGrid::eventFilter(QObject* o, QEvent* e)
{
    const QEvent::Type t = e->type();
    if (o == qApp || !m_held.isEmpty()) {
        if (t == QEvent::KeyPress && !m_held.isEmpty() && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape) {
            release(true);
            return true;
        }
        // Alt: snapping the other way round for now. (Not passed on: the menu bar would open when it is let go.)
        if ((t == QEvent::KeyPress || t == QEvent::KeyRelease || t == QEvent::ShortcutOverride) && !m_held.isEmpty() && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Alt) {
            if (t != QEvent::ShortcutOverride && m_alt != (t == QEvent::KeyPress)) {
                m_alt = t == QEvent::KeyPress;
                move(m_last);
            }
            return true;
        }
        // While a card is held the mouse is the grid's (the widget that was pressed gets the moves until then).
        // (Not taken from the window itself: Qt would never learn that the button is up, and the card would get every move after.)
        if (o->isWidgetType() && (t == QEvent::MouseMove || t == QEvent::MouseButtonRelease)) {
            auto* me = static_cast<QMouseEvent*>(e);
            m_alt = me->modifiers() & Qt::AltModifier;
            if (t == QEvent::MouseMove) move(me->globalPosition());
            else if (me->button() == Qt::LeftButton) release(false);
            return true;
        }
        if (o == qApp) return false;
    }
    const QString id = o->property("dash").toString();
    if (id.isEmpty()) return QWidget::eventFilter(o, e);
    const bool corner = o == m_cards.value(id).corner;
    if (t == QEvent::Resize && !corner && o == m_cards.value(id).frame) {
        const Card& c = m_cards[id];
        c.corner->place();
        if (kind(id)->plain) placeHead(id);
        else QTimer::singleShot(0, this, [this, id] { if (m_cards.contains(id)) placeDots(id); });   // (its head is laid out after this)
    } else if (t == QEvent::Enter || t == QEvent::Leave) {
        if (!corner) updateCard(id);
        if (t == QEvent::Enter) leaveEvent(nullptr);     // from the gap into a card: no Leave comes for the grid itself
    } else if (t == QEvent::ContextMenu && !corner) {
        QMenu* m = menuFor(id, this);
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->popup(static_cast<QContextMenuEvent*>(e)->globalPos());
        return true;
    } else if (t == QEvent::MouseButtonPress && static_cast<QMouseEvent*>(e)->button() == Qt::LeftButton) {
        m_pressed = id;
        m_corner = corner;
        m_pressAt = static_cast<QMouseEvent*>(e)->globalPosition();
        m_onGrip = corner || m_cards.value(id).grip->holds(m_pressAt);
        return true;
    } else if (t == QEvent::MouseMove && o == m_cards.value(id).title && !static_cast<QMouseEvent*>(e)->buttons()) {
        showTitleHand(id, static_cast<QMouseEvent*>(e)->position().toPoint());
    } else if (t == QEvent::MouseMove && m_pressed == id && (static_cast<QMouseEvent*>(e)->buttons() & Qt::LeftButton)) {
        const QPointF at = static_cast<QMouseEvent*>(e)->globalPosition();
        m_alt = static_cast<QMouseEvent*>(e)->modifiers() & Qt::AltModifier;
        if ((at - m_pressAt).manhattanLength() >= (m_corner ? 3 : QApplication::startDragDistance()) && m_onGrip && canMove(id)) press(id, at, m_corner);
        return true;
    } else if (t == QEvent::MouseButtonRelease) {
        // Not a click: somebody tried to drag a locked card.
        const bool click = m_pressed == id && !corner && !isFolded(id) && static_cast<QMouseEvent*>(e)->button() == Qt::LeftButton
                           && (static_cast<QMouseEvent*>(e)->globalPosition() - m_pressAt).manhattanLength() < QApplication::startDragDistance();
        m_pressed.clear();
        if (click && o == m_cards.value(id).title && onWords(id, static_cast<QMouseEvent*>(e)->position().toPoint())) kind(id)->opens();
        else if (click) emit cardClicked(id);
        return !corner;
    }
    return QWidget::eventFilter(o, e);
}

void DashGrid::land()
{
    if (m_landing.isEmpty()) return;
    const QString id = std::exchange(m_landing, {});
    if (QFrame* f = card(id)) f->setGeometry(m_spot);
    if (m_hand) {
        m_hand->hide();
        m_hand->deleteLater();
        m_hand = nullptr;
    }
    updateCard(id);
    update();
}

void DashGrid::press(const QString& id, const QPointF& global, bool corner)
{
    land();
    if (m_slide.state() == QAbstractAnimation::Running) {   // everything at its place first
        m_slide.stop();
        for (auto it = m_way.cbegin(); it != m_way.cend(); ++it) card(it.key())->setGeometry(it.value().second);
        m_way.clear();
    }
    keepBar(true);                                        // (before it is held: a bar that still had to come or go does so now)
    QFrame* f = card(id);
    m_held = id;
    m_corner = corner;
    m_before = m_asked = m_now;
    m_startRect = f->geometry();
    m_startCells = cellRect(m_now.at(indexOf(m_now, id)));
    m_spot = m_startRect;
    m_out = m_tooSmall = false;
    if (!corner) {
        // What is in the hand is a picture, over the whole window; the card itself waits out of sight (not hidden: the
        // cursor stays in its field, and what asks whether it is shown gets the right answer).
        m_hand = new HeldCard(window(), f->grab(), f->size(), f->mapFromGlobal(m_pressAt.toPoint()), false);
        m_hand->put(window()->mapFromGlobal(global));
        m_hand->show();
        m_hand->raise();
        f->move(-20000, -20000);
        m_beside = nullptr;
        for (const QWidget* w = parentWidget(); w && !m_beside; w = w->parentWidget()) m_beside = w->findChild<SidePanels*>(Qt::FindDirectChildrenOnly);
    }
    f->setProperty("held", true);
    f->style()->unpolish(f);
    f->style()->polish(f);
    f->raise();
    updateCard(id);
    grow();
    if (m_held.isEmpty()) return;
    grabMouse(corner ? Qt::SizeFDiagCursor : Qt::ClosedHandCursor);
    installEventFilter(this);                             // the grid's own moves now
    qApp->installEventFilter(this);
    m_scrollTimer.start();
    emit heldChanged(true);
    move(global);
    update();
}

void DashGrid::move(const QPointF& global)
{
    m_last = global;
    QFrame* f = card(m_held);
    if (!f) return;
    if (!m_corner && m_hand) {
        m_hand->put(m_hand->parentWidget()->mapFromGlobal(global));
        // Over the menu beside the page: it goes to the other side, and the page with its cards to this one.
        const QPoint was = mapToGlobal(QPoint(0, 0));
        m_makingWay = true;
        const bool made = m_beside && m_beside->makeWay(global.toPoint());
        m_makingWay = false;
        if (made) {
            m_hand->raise();
            m_pressAt += mapToGlobal(QPoint(0, 0)) - was;  // the grid is elsewhere now, the hand isn't
            take(m_now, false);
        }
    }
    const QPointF by = QPointF(mapFromGlobal(global.toPoint()) - mapFromGlobal(m_pressAt.toPoint()));
    Layout l;
    QList<QRect> lines;
    if (m_corner) {
        const QSize least = kind(m_held)->least;
        const int i = indexOf(m_before, m_held);
        const double column = pitch(true), row = pitch(false);
        const int most = width() - m_startRect.left();
        const int lw = m_columns == m_all ? least.width() : (least.width() + 1) / 2;
        // Not smaller than it can get: it would jump back when it is let go.
        int w = qBound(qMin(most, qRound(lw * column) - kGap), int(m_startRect.width() + by.x()), most);
        int h = qMax(qRound(least.height() * row) - kGap, int(m_startRect.height() + by.y()));
        m_tooSmall = m_startRect.width() + by.x() < w - 8 || m_startRect.height() + by.y() < h - 8;
        const int cells = h - m_startRect.height() + m_startCells.height();   // (one under a folded card is higher than its cells)
        const Cell& c = m_before.at(i);
        const int mostHigh = m_all > kColumns ? 400 : 40;
        int cw = qBound(lw, qRound((w + kGap) / column), m_columns - c.x), ch = qBound(least.height(), qRound((cells + kGap) / row), mostHigh);
        if (snaps()) {
            // To where others begin or end, or to the size of one beside it: the nearest that still holds with the others
            // where they are then (a card below goes down as this one gets higher).
            int held[2] = {-1, -1};                       // the border it is at
            for (const bool upright : {true, false}) {
                QList<int> sizes;
                for (const Cell& o : std::as_const(m_before))
                    if (o.id != m_held && o.x <= c.x + c.w && c.x <= o.x + o.w && o.y <= c.y + c.h && c.y <= o.y + o.h && !isFolded(o.id)) sizes << (upright ? c.x + o.w : c.y + o.h);
                const double at = upright ? c.x + (w + kGap) / column : c.y + (cells + kGap) / row;
                for (const int to : borders(upright, at, m_before, {m_held}, sizes)) {
                    const int n = to - (upright ? c.x : c.y);
                    if (n < (upright ? lw : least.height()) || n > (upright ? m_columns - c.x : mostHigh)) continue;
                    const Layout then = upright ? sizedTo(n, ch) : sizedTo(cw, n);
                    const bool line = !linesAt(upright, to, then, {m_held}, true).isEmpty() || !sameSize(upright, then, m_held).isEmpty();
                    if (!line && !(upright && to == m_columns)) continue;               // (the page's own edge needs no line)
                    (upright ? cw : ch) = n;
                    if (upright) w = qRound((c.x + n) * column) - kGap - m_startCells.left();
                    else h = qRound((c.y + n) * row) - kGap - m_startCells.top() + m_startRect.height() - m_startCells.height();
                    held[upright] = to;
                    break;
                }
            }
            const Layout then = sizedTo(cw, ch);
            for (const bool upright : {true, false}) {
                if (held[upright] < 0) continue;
                const QList<QRect> with = linesAt(upright, held[upright], then, {m_held}, true);
                lines << (with.isEmpty() ? sameSize(upright, then, m_held) : with);
            }
        }
        f->resize(w, h);
        l = resized(m_before, m_held, cw, ch, m_columns);
    } else {
        QPointF at = m_startRect.topLeft() + by;
        at.setX(qBound(-m_startRect.width() / 2.0, at.x(), width() - m_startRect.width() / 2.0));
        at.setY(qMax(-20.0, at.y()));
        const QPointF corner = at + m_startCells.topLeft() - m_startRect.topLeft();
        QPoint cell = cellAt(corner);
        // Outside the page: back where it came from.
        const QWidget* v = view();
        m_out = v && !v->rect().adjusted(-40, -60, 40, 60).contains(v->mapFromGlobal(global.toPoint())) && !(m_beside && m_beside->isOver(global.toPoint()));
        if (snaps()) {
            const Cell& c = m_before.at(indexOf(m_before, m_held));
            const double x = corner.x() / pitch(true), y = corner.y() / pitch(false);
            // Its left edge or its right one, the upper one or the lower one: the one that is nearer to another card's.
            const auto pulled = [this](bool upright, double from, int size, int otherwise) {
                const QList<int> first = borders(upright, from, m_before, {m_held}), last = borders(upright, from + size, m_before, {m_held});
                if (first.isEmpty() && last.isEmpty()) return otherwise;
                if (last.isEmpty() || (!first.isEmpty() && qAbs(first.first() - from) <= qAbs(last.first() - from - size))) return first.first();
                return last.first() - size;
            };
            const int held = pulled(true, x, c.w, -1);
            cell = QPoint(held >= 0 && held <= m_columns - c.w ? held : inLine(m_before, m_held, cell.x(), m_columns), qMax(0, pulled(false, y, c.h, cell.y())));
        }
        l = m_out ? m_before : moved(m_before, m_held, cell.x(), cell.y(), m_columns);
        if (snaps() && !m_out) {                          // what it is in line with where it lands
            const Layout then = l == m_before ? l : closed(l, m_columns, m_held);
            const Cell& c = then.at(indexOf(then, m_held));
            for (const bool upright : {true, false}) {
                QList<QRect> with = linesAt(upright, upright ? c.x : c.y, then, {m_held}, false);
                if (with.isEmpty() || (upright ? c.x : c.y) == 0) with << linesAt(upright, upright ? c.x + c.w : c.y + c.h, then, {m_held}, true);
                lines << with;
            }
        }
    }
    m_lines.show(lines);
    // The others go up to where there is room, already now: what is shown while it is held is what is there afterwards.
    if (l == m_asked) return;
    m_asked = l;
    if (l != m_before) l = closed(l, m_columns, m_held);
    if (l == m_now) return;
    take(l, true);
    grow();
}

// ---------------------------------------------------------------------------------------------------------------
// Snapping

double DashGrid::pitch(bool upright) const { return upright ? double(width() + kGap) / m_columns : m_rowHeight + kGap; }

QList<int> DashGrid::borders(bool upright, double at, const Layout& l, const QStringList& without, const QList<int>& more) const
{
    QList<int> out = more;
    if (upright) out << m_columns;
    for (const Cell& c : l) {
        if (without.contains(c.id)) continue;
        out << (upright ? c.x : c.y);
        if (upright || !isFolded(c.id)) out << (upright ? c.x + c.w : c.y + c.h);    // (a folded card is a line, and ends before its cells do)
    }
    const double reach = cardsnap::kReach / pitch(upright);
    out.removeIf([at, reach](int one) { return qAbs(one - at) > reach; });
    std::sort(out.begin(), out.end(), [at](int a, int b) { return qAbs(a - at) != qAbs(b - at) ? qAbs(a - at) < qAbs(b - at) : a < b; });
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

// ends: it is the right (the lower) border of these cards. Along the same edge of others the line runs right beside it; where
// others begin behind it, in the middle of the gap.
QList<QRect> DashGrid::linesAt(bool upright, int cell, const Layout& l, const QStringList& own, bool ends) const
{
    int from = INT_MAX, to = -1;
    bool same = false, others = false;
    for (const Cell& c : l) {
        const bool mine = own.contains(c.id), begins = (upright ? c.x : c.y) == cell, stops = (upright ? c.x + c.w : c.y + c.h) == cell && (upright || !isFolded(c.id));
        if (!begins && !stops) continue;
        if (!mine) {
            others = true;
            same = same || (ends ? stops : begins);
        }
        const QRect r = cellRect(c);
        from = qMin(from, upright ? r.top() : r.left());
        to = qMax(to, upright ? r.bottom() : r.right());
    }
    if (!others) return {};
    const int border = qRound(cell * pitch(upright));    // where the next card begins
    int at = !same ? border - kGap / 2 - 1 : ends ? border - kGap : border - 2;
    at = qBound(0, at, qMax(0, (upright ? width() : height()) - 2));
    return {upright ? QRect(at, from, 2, to - from + 1) : QRect(from, at, to - from + 1, 2)};
}

QList<QRect> DashGrid::sameSize(bool upright, const Layout& l, const QString& id) const
{
    const Cell& c = l.at(indexOf(l, id));
    for (const Cell& o : l) {
        if (o.id == id || (upright ? o.w != c.w : o.h != c.h) || isFolded(o.id)) continue;
        if (o.x > c.x + c.w || c.x > o.x + o.w || o.y > c.y + c.h || c.y > o.y + o.h) continue;
        QList<QRect> out;
        for (const Cell& one : {c, o}) {                  // along the side that is as long as the other card's
            const QRect r = cellRect(one);
            out << (upright ? QRect(r.left(), qMin(r.bottom() + 1, height() - 2), r.width(), 2) : QRect(qMin(r.right() + 1, width() - 2), r.top(), 2, r.height()));
        }
        return out;
    }
    return {};
}

Layout DashGrid::sizedTo(int w, int h) const
{
    const Layout l = resized(m_before, m_held, w, h, m_columns);
    return l == m_before ? l : closed(l, m_columns, m_held);
}

void DashGrid::release(bool back)
{
    if (m_held.isEmpty()) return;
    const QString id = m_held;
    m_scrollTimer.stop();
    releaseMouse();
    removeEventFilter(this);
    qApp->removeEventFilter(this);
    m_pressed.clear();
    m_held.clear();
    m_lines.show({});
    if (!m_corner) m_landing = id;
    if (back) m_now = m_before;
    if (m_beside) {
        m_makingWay = true;
        if (back || m_out) m_beside->takeBack();
        else m_beside->settleWay();
        m_makingWay = false;
        m_beside = nullptr;
    }
    const bool other = m_now != m_before;
    if (other) {
        remember();
        m_now = closed(m_now, m_columns, id);             // the others go up to where there is room
        // The kept layout: a folded card with the height it has unfolded.
        for (const Cell& c : std::as_const(m_now))
            if (const int i = indexOf(m_layout, c.id); i >= 0) {
                const int h = isFolded(c.id) ? m_layout.at(i).h : c.h;
                m_layout[i] = c;
                m_layout[i].h = h;
            }
    }
    QFrame* f = card(id);
    f->setProperty("held", false);
    f->style()->unpolish(f);
    f->style()->polish(f);
    if (std::exchange(m_later, false)) {
        arrange(true);
    } else {
        shape();
        take(m_now, true);
    }
    keepBar(false);
    updateCard(id);
    if (m_landing == id) {
        if (m_hand && m_slideMs > 0 && isVisible()) m_hand->flyTo(QRect(mapToGlobal(m_spot.topLeft()), m_spot.size()), m_slideMs, [this] { land(); });
        else land();
    }
    if (other) keep();
    pointerLeft(id);
    emit heldChanged(false);
    if (m_corner && m_tooSmall && !other && !back)
        for (QWidget* w = parentWidget(); w; w = w->parentWidget())
            if (auto* page = qobject_cast<Page*>(w)) {
                page->tell(QStringLiteral("%1 can't get any smaller.").arg(kind(id)->name));
                break;
            }
}

// While the mouse was the grid's, what was under the pointer before wasn't told that it left.
void DashGrid::pointerLeft(const QString& id)
{
    const Card c = m_cards.value(id);
    for (QWidget* w : QList<QWidget*>{c.corner, c.frame}) {
        if (!w->testAttribute(Qt::WA_UnderMouse) || w->rect().contains(w->mapFromGlobal(m_last.toPoint()))) continue;
        w->setAttribute(Qt::WA_UnderMouse, false);
        w->update();
    }
    updateCard(id);
}

// While a card is held the scroll bar stays as it is, there or not: the room added below would show it, and every card
// would change its width under the hand.
void DashGrid::keepBar(bool keep)
{
    auto* area = view() ? qobject_cast<QAbstractScrollArea*>(view()->parentWidget()) : nullptr;
    if (!area) return;
    area->setVerticalScrollBarPolicy(!keep ? Qt::ScrollBarAsNeeded : area->verticalScrollBar()->isVisible() ? Qt::ScrollBarAlwaysOn : Qt::ScrollBarAlwaysOff);
}

void DashGrid::scroll()
{
    auto* area = view() ? qobject_cast<QAbstractScrollArea*>(view()->parentWidget()) : nullptr;
    if (!area || m_held.isEmpty()) return;
    const int y = view()->mapFromGlobal(m_last.toPoint()).y();
    const int step = y < 36 ? -14 : y > view()->height() - 36 ? 14 : 0;
    if (!step) return;
    QScrollBar* bar = area->verticalScrollBar();
    const int was = bar->value();
    bar->setValue(was + step);
    if (bar->value() == was) return;
    m_pressAt -= QPointF(0, bar->value() - was);          // the pointer is over another part of the grid now
    move(m_last);
}
