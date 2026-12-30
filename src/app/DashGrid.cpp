#include "DashGrid.h"

#include "Cards.h"

#include <QAbstractScrollArea>
#include <QApplication>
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

#include <utility>

using namespace core::grid;

namespace {

constexpr int kNarrow = 820;             // below it half as many columns
const QString kNoCards = QStringLiteral("-");

// The corner a card is made larger or smaller at.
class Corner : public QWidget {
public:
    explicit Corner(QWidget* parent) : QWidget(parent)
    {
        setFixedSize(20, 20);
        setCursor(Qt::SizeFDiagCursor);
        setToolTip(QStringLiteral("Drag to make the card larger or smaller"));
        setAttribute(Qt::WA_Hover);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(palette().color(underMouse() ? QPalette::Highlight : QPalette::PlaceholderText), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const QPointF line[3] = {QPointF(14, 4.5), QPointF(14, 14), QPointF(4.5, 14)};
        p.drawPolyline(line, 3);
    }
};

}  // namespace

DashGrid::DashGrid(Settings& s, const QString& key, QWidget* parent) : QWidget(parent), m_s(s), m_key(key), m_locked(s.lockCards)
{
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
}

void DashGrid::add(const Kind& k) { m_kinds << k; }

void DashGrid::setRowHeights(double least, double most, int folded)
{
    m_rowLeast = least;
    m_rowMost = most;
    m_foldedRows = folded;
}

const DashGrid::Kind* DashGrid::kind(const QString& id) const
{
    for (const Kind& k : m_kinds)
        if (k.id == id) return &k;
    return nullptr;
}

// ---------------------------------------------------------------------------------------------------------------
// The layout, in the settings

QStringList& DashGrid::kept() { return m_s.boardCards[m_key + (m_columns == kColumns ? QStringLiteral("/grid") : QStringLiteral("/narrow"))]; }

void DashGrid::start()
{
    m_started = true;
    m_columns = testAttribute(Qt::WA_Resized) ? fitting() : kColumns;
    // The cards of the wide layout are the ones there are; a narrow window only places them in its own way.
    const QStringList text = m_s.boardCards[m_key + QStringLiteral("/grid")];
    Layout wide;
    if (text.isEmpty()) {
        for (const Kind& k : std::as_const(m_kinds))
            if (k.atStart) wide << Cell{k.id, k.usual.x(), k.usual.y(), k.usual.width(), k.usual.height()};
    } else {
        for (const Cell& c : fromText(text, kColumns))
            if (kind(c.id)) wide << c;                   // (a card of another version of the app)
    }
    m_layout = wide;
    if (m_columns != kColumns) {
        const Layout own = fromText(m_s.boardCards[m_key + QStringLiteral("/narrow")], m_columns);
        Layout all = narrowed(wide, kColumns, m_columns);
        for (Cell& c : all)
            if (const int i = indexOf(own, c.id); i >= 0) c = own.at(i);
        m_layout = tidy(all, m_columns);
    }
    for (auto it = m_cards.cbegin(); it != m_cards.cend(); ++it)
        if (indexOf(m_layout, it.key()) < 0) it->frame->hide();
    for (const Cell& c : std::as_const(m_layout)) {
        make(c.id);
        updateCard(c.id);
    }
    arrange(false);
}

void DashGrid::arrange(bool slide)
{
    m_now = tidy(asShown(withLocks(m_layout)), m_columns);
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
    if (!m_held.isEmpty()) m_later = true;
    else arrange(true);
}

int DashGrid::fitting() const
{
    // The list of cards beside it, while customizing, makes it narrower: the cards stay as they are then.
    if (m_customizing) return m_columns;
    return width() < kNarrow ? kColumns / 2 : kColumns;
}

void DashGrid::keep()
{
    kept() = m_layout.isEmpty() ? QStringList{kNoCards} : toText(m_layout);
    emit changed();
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
    const QString mine = m_key + QLatin1Char('/');
    for (auto& [name, list] : m_s.boardCards)
        if (name.startsWith(mine)) list.clear();
    for (QStringList* l : {&m_s.foldedCards, &m_s.lockedCards}) l->removeIf([&mine](const QString& one) { return one.startsWith(mine); });
    start();
    for (const Kind& k : std::as_const(m_kinds)) {
        emit shownChanged(k.id);
        if (!k.parts.isEmpty()) emit partsChanged(k.id);
    }
    emit changed();
}

Layout DashGrid::withLocks(Layout l) const
{
    for (Cell& c : l) c.fixed = isCardLocked(c.id);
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
    h->addWidget(c.title, 1);
    if (k->linked) {
        c.link = new QToolButton;
        c.link->setObjectName(QStringLiteral("link"));
        c.link->setText(k->link);
        c.link->setCursor(Qt::PointingHandCursor);
        c.link->setProperty("wanted", !k->link.isEmpty());
        h->addWidget(c.link);
        connect(c.link, &QToolButton::clicked, this, [run = k->linked] { run(); });
    }
    c.show = new QToolButton;
    c.show->setObjectName(QStringLiteral("link"));
    c.show->setText(QStringLiteral("Show ▴"));
    c.show->setCursor(Qt::PointingHandCursor);
    h->addWidget(c.show);
    c.more = cardlock::dots();
    c.more->setToolTip(QStringLiteral("What it shows, folding, locking and removing"));
    h->addWidget(c.more);
    c.lock = cardlock::make();
    h->addWidget(c.lock);
    c.body = new QWidget(c.frame);
    auto* b = new QVBoxLayout(c.body);
    b->setContentsMargins(0, 0, 0, 0);
    b->setSpacing(6);
    if (!k->plain) {
        auto* v = new QVBoxLayout(c.frame);
        v->setContentsMargins(14, 10, 12, 12);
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
    c.corner = new Corner(c.frame);
    m_cards.insert(id, c);
    k->fill(b);
    c.frame->installEventFilter(this);
    c.corner->installEventFilter(this);
    c.corner->setProperty("dash", id);
    connect(c.show, &QToolButton::clicked, this, [this, id] { setFolded(id, false); });
    connect(c.lock, &QAbstractButton::clicked, this, [this, id] { setCardLocked(id, !isCardLocked(id)); });
    connect(c.more, &QToolButton::clicked, this, [this, id] {
        QMenu* m = menuFor(id, this);
        m->setAttribute(Qt::WA_DeleteOnClose);
        const QToolButton* b = m_cards.value(id).more;
        m->popup(b->mapToGlobal(QPoint(0, b->height() + 2)));
    });
}

void DashGrid::setTitle(const QString& id, const QString& text)
{
    if (m_cards.contains(id) && m_cards.value(id).title->text() != text.toUpper()) m_cards.value(id).title->setText(text.toUpper());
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
    c.show->setVisible(folded);
    if (c.link) c.link->setVisible(!folded && c.link->property("wanted").toBool());
    c.body->setVisible(!folded);
    c.more->setVisible(over || m_customizing);
    c.corner->setVisible(free && !folded && (over || m_customizing));
    c.corner->raise();
    if (k->plain) {
        c.title->setText(folded ? k->name.toUpper() : QString());
        c.head->setVisible(folded || over || m_customizing || isCardLocked(id));
        placeHead(id);
        c.head->raise();
    }
    c.title->setCursor(free ? Qt::OpenHandCursor : Qt::ArrowCursor);
    c.title->setToolTip(free ? QStringLiteral("Drag this card (by its title or any empty part) to another place.")
                             : m_locked ? QStringLiteral("Lock Cards is on: every card stays where it is.") : QStringLiteral("Locked in place: its padlock unlocks it."));
}

bool DashGrid::isShown(const QString& id) const { return indexOf(m_layout, id) >= 0; }

void DashGrid::setShown(const QString& id, bool shown)
{
    const Kind* k = kind(id);
    if (!k || shown == isShown(id)) return;
    if (!m_held.isEmpty()) release(true);
    if (shown) {
        Cell c{id, k->usual.x(), k->usual.y(), k->usual.width(), k->usual.height()};
        if (m_columns != kColumns) c.w = qMin(m_columns, qMax(k->least.width(), (c.w + 1) / 2));
        make(id);
        m_layout = added(withLocks(m_layout), c, m_columns);
        updateCard(id);
    } else {
        m_layout = removed(withLocks(m_layout), id, m_columns);
        if (QFrame* f = card(id)) f->hide();
    }
    if (m_columns != kColumns) {                          // the wide layout has the same cards
        QStringList& wide = m_s.boardCards[m_key + QStringLiteral("/grid")];
        Layout l;
        if (wide.isEmpty()) {
            for (const Kind& one : std::as_const(m_kinds))
                if (one.atStart) l << Cell{one.id, one.usual.x(), one.usual.y(), one.usual.width(), one.usual.height()};
        } else {
            l = fromText(wide, kColumns);
        }
        l = shown ? added(withLocks(l), {id, 0, 0, k->usual.width(), k->usual.height()}, kColumns) : removed(withLocks(l), id, kColumns);
        wide = l.isEmpty() ? QStringList{kNoCards} : toText(l);
    }
    arrange(true);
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
    QStringList& changedParts = m_s.boardCards[m_key + QStringLiteral("/parts")];   // the ones that aren't as at the start
    const QString name = id + QLatin1Char(':') + part;
    if (!changedParts.removeAll(name)) changedParts << name;
    emit partsChanged(id);
    emit changed();
}

bool DashGrid::isFolded(const QString& id) const { return m_s.foldedCards.contains(key(id)); }

void DashGrid::setFolded(const QString& id, bool folded)
{
    if (folded == isFolded(id)) return;
    m_s.foldedCards.removeAll(key(id));
    if (folded) m_s.foldedCards << key(id);
    updateCard(id);
    arrange(true);
    emit changed();
}

bool DashGrid::isCardLocked(const QString& id) const { return m_s.lockedCards.contains(key(id)); }
bool DashGrid::canMove(const QString& id) const { return !m_locked && !isCardLocked(id); }

void DashGrid::setCardLocked(const QString& id, bool locked)
{
    if (locked == isCardLocked(id)) return;
    m_s.lockedCards.removeAll(key(id));
    if (locked) m_s.lockedCards << key(id);
    // It stays where it is seen now: with a folded card above, that isn't where the kept layout has it.
    for (Cell& c : m_layout)
        if (const int i = indexOf(m_now, c.id); i >= 0) {
            c.x = m_now.at(i).x;
            c.y = m_now.at(i).y;
        }
    updateCard(id);
    arrange(true);
    keep();
}

void DashGrid::setLocked(bool locked)
{
    if (!m_held.isEmpty()) release(true);
    m_locked = locked;
    for (const Cell& c : std::as_const(m_layout)) updateCard(c.id);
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
    auto* m = new QMenu(parent);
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

QMenu* DashGrid::menuFor(const QString& id, QWidget* parent)
{
    auto* m = new QMenu(parent);
    m->setToolTipsVisible(true);
    const Kind* k = kind(id);
    if (!k) return m;
    if (!k->parts.isEmpty()) {
        addParts(m->addMenu(QStringLiteral("What It Shows")), id);
        m->addSeparator();
    }
    const bool folded = isFolded(id), own = isCardLocked(id);
    m->addAction(folded ? QStringLiteral("Show Contents") : QStringLiteral("Hide Contents"), this, [this, id, folded] { setFolded(id, !folded); });
    QAction* lock = m->addAction(own ? QStringLiteral("Unlock Card") : QStringLiteral("Lock Card"), this, [this, id, own] { setCardLocked(id, !own); });
    lock->setEnabled(!m_locked);
    if (m_locked) lock->setToolTip(QStringLiteral("Lock Cards is on: every card stays where it is."));
    m->addSeparator();
    QAction* gone = m->addAction(QStringLiteral("Remove Card"), this, [this, id] { setShown(id, false); });
    gone->setToolTip(QStringLiteral("Customize has it in its list, to add it again."));
    return m;
}

// ---------------------------------------------------------------------------------------------------------------
// Places

void DashGrid::shape()
{
    if (!m_held.isEmpty()) return;
    const int n = rows(m_now), room = view() ? view()->height() : height();
    // The rows get as high as fills the window, within what looks right.
    const double fitted = n > 0 ? double(room + kGap) / n - kGap : m_rowLeast;
    m_rowHeight = qBound(m_rowLeast, fitted, m_rowMost);
    grow();
}

void DashGrid::grow()
{
    int n = rows(m_now);
    if (!m_held.isEmpty()) n += 2;                        // room to drop it below everything
    const int need = n > 0 ? qRound(n * (m_rowHeight + kGap) - kGap) : 0;
    if (minimumHeight() != need) setMinimumHeight(need);
}

QRect DashGrid::place(const Cell& c) const
{
    // Edges from the whole width, so that the last card ends where the page does.
    const double column = double(width() + kGap) / m_columns, row = m_rowHeight + kGap;
    const int left = qRound(c.x * column), right = qRound((c.x + c.w) * column) - kGap;
    const int top = qRound(c.y * row), bottom = qRound((c.y + c.h) * row) - kGap;
    return QRect(left, top, right - left, bottom - top);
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
        if (c.id == m_held) {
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
    if (!m_started) return;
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

void DashGrid::paintEvent(QPaintEvent* e)
{
    QWidget::paintEvent(e);
    if (m_held.isEmpty()) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(palette().color(QPalette::PlaceholderText), 1.5, Qt::DashLine));
    p.setBrush(palette().color(QPalette::Base));
    p.drawRoundedRect(QRectF(m_spot).adjusted(1, 1, -1, -1), 8, 8);
    if (!m_corner) p.drawText(m_spot.adjusted(10, 6, -10, -6), Qt::AlignCenter | Qt::TextWordWrap, QStringLiteral("%1 lands here").arg(kind(m_held)->name));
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
        // While a card is held the mouse is the grid's (the widget that was pressed gets the moves until then).
        if (o != qApp && (t == QEvent::MouseMove || t == QEvent::MouseButtonRelease)) {
            auto* me = static_cast<QMouseEvent*>(e);
            if (t == QEvent::MouseMove) move(me->globalPosition());
            else if (me->button() == Qt::LeftButton) release(false);
            return true;
        }
        if (o == qApp) return false;
    }
    const QString id = o->property("dash").toString();
    if (id.isEmpty()) return QWidget::eventFilter(o, e);
    const bool corner = o == m_cards.value(id).corner;
    if (t == QEvent::Resize && !corner) {
        const Card& c = m_cards[id];
        c.corner->move(c.frame->width() - c.corner->width() - 2, c.frame->height() - c.corner->height() - 2);
        if (kind(id)->plain) placeHead(id);
    } else if (t == QEvent::Enter || t == QEvent::Leave) {
        if (!corner) updateCard(id);
    } else if (t == QEvent::ContextMenu && !corner) {
        QMenu* m = menuFor(id, this);
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->popup(static_cast<QContextMenuEvent*>(e)->globalPos());
        return true;
    } else if (t == QEvent::MouseButtonPress && static_cast<QMouseEvent*>(e)->button() == Qt::LeftButton) {
        m_pressed = id;
        m_corner = corner;
        m_pressAt = static_cast<QMouseEvent*>(e)->globalPosition();
        return true;
    } else if (t == QEvent::MouseMove && m_pressed == id && (static_cast<QMouseEvent*>(e)->buttons() & Qt::LeftButton)) {
        const QPointF at = static_cast<QMouseEvent*>(e)->globalPosition();
        if ((at - m_pressAt).manhattanLength() >= (m_corner ? 3 : QApplication::startDragDistance()) && canMove(id)) press(id, at, m_corner);
        return true;
    } else if (t == QEvent::MouseButtonRelease) {
        // Not a click: somebody tried to drag a locked card.
        const bool click = m_pressed == id && !corner && !isFolded(id) && static_cast<QMouseEvent*>(e)->button() == Qt::LeftButton
                           && (static_cast<QMouseEvent*>(e)->globalPosition() - m_pressAt).manhattanLength() < QApplication::startDragDistance();
        m_pressed.clear();
        if (click) emit cardClicked(id);
        return !corner;
    }
    return QWidget::eventFilter(o, e);
}

void DashGrid::press(const QString& id, const QPointF& global, bool corner)
{
    if (m_slide.state() == QAbstractAnimation::Running) {   // everything at its place first
        m_slide.stop();
        for (auto it = m_way.cbegin(); it != m_way.cend(); ++it) card(it.key())->setGeometry(it.value().second);
        m_way.clear();
    }
    keepBar(true);                                        // (before it is held: a bar that still had to come or go does so now)
    QFrame* f = card(id);
    m_held = id;
    m_corner = corner;
    m_before = m_now;
    m_startRect = f->geometry();
    m_spot = m_startRect;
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
    move(global);
    update();
}

void DashGrid::move(const QPointF& global)
{
    m_last = global;
    QFrame* f = card(m_held);
    if (!f) return;
    const QPointF by = QPointF(mapFromGlobal(global.toPoint()) - mapFromGlobal(m_pressAt.toPoint()));
    Layout l;
    if (m_corner) {
        const QSize least = kind(m_held)->least;
        const int i = indexOf(m_before, m_held);
        const double column = double(width() + kGap) / m_columns, row = m_rowHeight + kGap;
        const int most = width() - m_startRect.left();
        const int w = qBound(60, int(m_startRect.width() + by.x()), most), h = qMax(int(m_rowLeast), int(m_startRect.height() + by.y()));
        f->resize(w, h);
        const int lw = m_columns == kColumns ? least.width() : (least.width() + 1) / 2;
        l = resized(m_before, m_held, qBound(lw, qRound((w + kGap) / column), m_columns - m_before.at(i).x), qBound(least.height(), qRound((h + kGap) / row), 40), m_columns);
    } else {
        // Near the page's edges at most: a part of it can always be seen.
        QPointF at = m_startRect.topLeft() + by;
        at.setX(qBound(-m_startRect.width() / 2.0, at.x(), width() - m_startRect.width() / 2.0));
        at.setY(qMax(-20.0, at.y()));
        f->move(at.toPoint());
        const QPoint cell = cellAt(at);
        // Outside the page: back where it came from.
        const QWidget* v = view();
        const bool out = v && !v->rect().adjusted(-40, -60, 40, 60).contains(v->mapFromGlobal(global.toPoint()));
        l = out ? m_before : moved(m_before, m_held, cell.x(), cell.y(), m_columns);
    }
    if (l == m_now) return;
    take(l, true);
    grow();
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
    if (back) m_now = m_before;
    const bool other = m_now != m_before;
    if (other) {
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
    if (other) keep();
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
