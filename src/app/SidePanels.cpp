#include "SidePanels.h"

#include "Cards.h"
#include "DashGrid.h"
#include "LayoutWatch.h"
#include "MenuHelp.h"

#include <QApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QSplitter>
#include <QToolButton>

#include <algorithm>
#include <utility>

// The strip at a panel's top: it is dragged by it. Its grip, dots and padlock are there while the pointer is over the panel.
class SideStrip : public QWidget {
public:
    SideStrip(SidePanels* all, const QString& id, QWidget* panel) : m_all(all), m_id(id), m_panel(panel)
    {
        setObjectName(QStringLiteral("sideStrip"));
        setFixedHeight(20);
        auto* h = new QHBoxLayout(this);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(4);
        h->addStretch(1);
        m_more = cardlock::dots();
        m_more->setToolTip(QStringLiteral("Moving and locking"));
        h->addWidget(m_more);
        m_lock = cardlock::make();
        h->addWidget(m_lock);
        panel->installEventFilter(this);
        connect(m_lock, &QAbstractButton::clicked, all, [all, id] { all->setPanelLocked(id, !all->isPanelLocked(id)); });
        connect(m_more, &QToolButton::clicked, this, [this] { openMenu(m_more->mapToGlobal(QPoint(0, m_more->height() + 2))); });
    }
    void show(const QString& name, bool own, bool all)
    {
        cardlock::show(m_lock, own, all);
        if (!all) m_lock->setToolTip(own ? QStringLiteral("Locked at this side. Click to unlock it.") : QStringLiteral("Lock this panel at its side."));
        m_own = own;
        setCursor(own || all ? Qt::ArrowCursor : Qt::OpenHandCursor);
        setToolTip(all ? QStringLiteral("Lock Cards is on: every panel stays where it is.")
                   : own ? QStringLiteral("Locked in place: its padlock unlocks it.") : QStringLiteral("Drag %1 to the other side.").arg(name));
        hovered(m_over);
    }
    bool over() const { return m_over; }

protected:
    bool eventFilter(QObject* o, QEvent* e) override
    {
        if (o == m_panel && (e->type() == QEvent::Enter || e->type() == QEvent::Leave)) hovered(e->type() == QEvent::Enter);
        return QWidget::eventFilter(o, e);
    }
    void paintEvent(QPaintEvent*) override
    {
        if (!m_over || !m_all->canMove(m_id)) return;
        QPainter p(this);                                  // the grip: two rows of dots in the middle
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(palette().color(QPalette::PlaceholderText));
        for (const double x : {-10.0, -5.0, 0.0, 5.0, 10.0})
            for (const double y : {-2.5, 2.5}) p.drawEllipse(QPointF(width() / 2.0 + x, height() / 2.0 + y), 1.2, 1.2);
    }
    void mousePressEvent(QMouseEvent* e) override
    {
        if (e->button() != Qt::LeftButton) return QWidget::mousePressEvent(e);
        m_pressed = m_all->canMove(m_id);
        m_from = e->globalPosition().toPoint();
    }
    void mouseMoveEvent(QMouseEvent* e) override
    {
        if (!m_pressed || !(e->buttons() & Qt::LeftButton)) return;
        const QPoint now = e->globalPosition().toPoint();
        if (!m_all->dragging() && (now - m_from).manhattanLength() < QApplication::startDragDistance()) return;
        m_all->drag(m_id, m_from, now);
    }
    void mouseReleaseEvent(QMouseEvent* e) override
    {
        if (e->button() != Qt::LeftButton || !std::exchange(m_pressed, false)) return;
        if (m_all->dragging()) m_all->drop(m_id, e->globalPosition().toPoint());
    }
    void contextMenuEvent(QContextMenuEvent* e) override { openMenu(e->globalPos()); }
    void hideEvent(QHideEvent* e) override
    {
        m_pressed = false;
        m_over = false;
        m_all->endDrag();
        QWidget::hideEvent(e);
    }

private:
    void openMenu(const QPoint& at)
    {
        QMenu* m = m_all->menuFor(m_id, this);
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->popup(at);
    }
    void hovered(bool on)
    {
        m_over = on;
        m_more->setVisible(on);
        m_lock->setVisible(on || m_own || m_all->locksShown);
        update();
    }

    SidePanels* m_all;
    QString m_id;
    QWidget* m_panel;
    QToolButton* m_more;
    QAbstractButton* m_lock;
    QPoint m_from;
    bool m_pressed = false, m_over = false, m_own = false;
};

namespace {

// Where the panel will be when it's let go.
class Spot : public QWidget {
public:
    using QWidget::QWidget;

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(palette().color(QPalette::Window));     // (what is under it doesn't shine through the words)
        p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 8, 8);
        cardlock::paintPlace(p, rect(), palette(), true);  // as for a card
    }
};

}  // namespace

SidePanels::SidePanels(Settings& s, const QString& key, QWidget* page) : QObject(page), m_s(s), m_key(key), m_page(page), m_all(s.lockCards)
{
    connect(this, &SidePanels::changed, LayoutWatch::it(), &LayoutWatch::changed);
}

QWidget* SidePanels::add(const QString& id, const QString& name, QWidget* panel, QSplitter* split, std::function<void(QMenu*)> more)
{
    auto* strip = new SideStrip(this, id, panel);
    // Its corner does what the edge beside it does: the splitter's own handle gets the mouse.
    auto* corner = new CardCorner(panel);
    corner->setWays(Qt::Horizontal);
    corner->setWhat(QStringLiteral("panel"));
    const auto send = [split](QEvent::Type t, const QPoint& at) {
        QWidget* handle = split->handle(1);
        QMouseEvent e(t, handle->mapFromGlobal(QPointF(at)), QPointF(at), t == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, t == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(handle, &e);
    };
    corner->pressed = [this, split, send](const QPoint& at) {
        m_sizes = split->sizes();
        m_cornerAt = at;
        send(QEvent::MouseButtonPress, at);
    };
    corner->moving = [this, send](const QPoint& at, bool) {
        m_cornerAt = at;
        send(QEvent::MouseMove, at);
    };
    corner->done = [this, split, send](bool back) {
        send(QEvent::MouseButtonRelease, m_cornerAt);
        if (back) split->setSizes(m_sizes);
    };
    corner->follow([this, id, split] { return canMove(id) && split->count() > 1; });
    m_panels.insert(id, {name, panel, split, strip, corner, false, std::move(more)});
    return strip;
}

void SidePanels::start()
{
    const QStringList moved = m_s.boardCards[m_key + QStringLiteral("/moved")];
    for (auto it = m_panels.begin(); it != m_panels.end(); ++it) {
        it->usuallyRight = it->split->indexOf(it->widget) == 1;
        if (moved.contains(it.key())) place(*it, !it->usuallyRight);
        update(it.key());
    }
}

bool SidePanels::onRight(const QString& id) const
{
    const Panel p = m_panels.value(id);
    return p.split && p.split->indexOf(p.widget) == 1;
}

void SidePanels::place(const Panel& p, bool right)
{
    QList<int> sizes = p.split->sizes();
    p.split->insertWidget(right ? 1 : 0, p.widget);
    std::reverse(sizes.begin(), sizes.end());
    p.split->setSizes(sizes);                              // each keeps its width
    p.corner->setAtLeft(right);
}

bool SidePanels::makeWay(const QPoint& global)
{
    for (auto it = m_panels.cbegin(); it != m_panels.cend(); ++it) {
        const QWidget* w = it->widget;
        if (!canMove(it.key()) || !w->isVisible()) continue;
        const QRect r(w->mapToGlobal(QPoint(0, 0)), w->size());
        const bool right = onRight(it.key());
        if (!r.contains(global) || (right ? global.x() < r.center().x() : global.x() > r.center().x())) continue;
        const QString id = it.key();                       // (the panels may be told of the move)
        if (!m_gaveWay.contains(id)) m_gaveWay.insert(id, right);
        setOnRight(id, !right);
        return true;
    }
    return false;
}

bool SidePanels::isOver(const QPoint& global) const
{
    for (const Panel& p : m_panels)
        if (p.widget->isVisible() && p.widget->rect().contains(p.widget->mapFromGlobal(global))) return true;
    return false;
}

void SidePanels::takeBack()
{
    const QHash<QString, bool> all = std::exchange(m_gaveWay, {});
    for (auto it = all.cbegin(); it != all.cend(); ++it) setOnRight(it.key(), it.value());
}

void SidePanels::setOnRight(const QString& id, bool right)
{
    if (!m_panels.contains(id) || onRight(id) == right) return;
    const Panel p = m_panels.value(id);
    place(p, right);
    QStringList& moved = m_s.boardCards[m_key + QStringLiteral("/moved")];
    moved.removeAll(id);
    if (right != p.usuallyRight) moved << id;
    emit this->moved();
    emit changed();
}

bool SidePanels::isUsual() const
{
    return std::all_of(m_panels.cbegin(), m_panels.cend(), [](const Panel& p) { return (p.split->indexOf(p.widget) == 1) == p.usuallyRight; });
}

void SidePanels::reset()
{
    for (auto it = m_panels.cbegin(); it != m_panels.cend(); ++it) {
        setOnRight(it.key(), it->usuallyRight);
        m_s.lockedCards.removeAll(lockKey(it.key()));
        update(it.key());
    }
}

bool SidePanels::isSeen() const
{
    return std::any_of(m_panels.cbegin(), m_panels.cend(), [](const Panel& p) { return p.split && p.split->isVisible(); });
}

SidePanels::Kept SidePanels::kept() const
{
    Kept k;
    for (auto it = m_panels.cbegin(); it != m_panels.cend(); ++it) {
        if (onRight(it.key())) k.right << it.key();
        if (isPanelLocked(it.key())) k.locked << it.key();
    }
    return k;
}

SidePanels::Kept SidePanels::usual() const
{
    Kept k;
    for (auto it = m_panels.cbegin(); it != m_panels.cend(); ++it)
        if (it->usuallyRight) k.right << it.key();
    return k;
}

void SidePanels::take(const Kept& k)
{
    for (auto it = m_panels.cbegin(); it != m_panels.cend(); ++it) {
        setOnRight(it.key(), k.right.contains(it.key()));
        setPanelLocked(it.key(), k.locked.contains(it.key()));
    }
}

bool SidePanels::isPanelLocked(const QString& id) const { return m_s.lockedCards.contains(lockKey(id)); }

void SidePanels::setLocked(bool all)
{
    if (all) endDrag();
    m_all = all;
    for (const QString& id : m_panels.keys()) update(id);
}

void SidePanels::setPanelLocked(const QString& id, bool locked)
{
    if (!m_panels.contains(id) || isPanelLocked(id) == locked) return;
    if (locked) m_s.lockedCards << lockKey(id);
    else m_s.lockedCards.removeAll(lockKey(id));
    update(id);
    emit changed();
}

void SidePanels::update(const QString& id)
{
    const Panel p = m_panels.value(id);
    p.strip->show(p.name, isPanelLocked(id), m_all);
    p.corner->setAtLeft(onRight(id));
    p.corner->look();
    if (QWidget* handle = p.split->count() > 1 ? p.split->handle(1) : nullptr) {      // locked: its width too
        handle->setEnabled(canMove(id));
        handle->setCursor(canMove(id) ? Qt::SplitHCursor : Qt::ArrowCursor);
    }
}

QWidget* SidePanels::strip(const QString& id) const { return m_panels.value(id).strip; }

QMenu* SidePanels::menuFor(const QString& id, QWidget* parent)
{
    auto* m = new QMenu(parent);
    m->setToolTipsVisible(true);
    const Panel p = m_panels.value(id);
    if (!p.strip) return m;
    const bool right = onRight(id), own = isPanelLocked(id);
    menus::setAvailable(m->addAction(right ? QStringLiteral("Move to the Left Side") : QStringLiteral("Move to the Right Side"), this, [this, id, right] { setOnRight(id, !right); }),
                        canMove(id), m_all ? QStringLiteral("Lock Cards is on: every panel stays where it is.") : QStringLiteral("It's locked: unlock it first."));
    menus::setAvailable(m->addAction(own ? QStringLiteral("Unlock Panel") : QStringLiteral("Lock Panel"), this, [this, id, own] { setPanelLocked(id, !own); }), !m_all,
                        QStringLiteral("Lock Cards is on: every panel stays where it is."));
    if (p.more) {
        m->addSeparator();
        p.more(m);
    }
    return m;
}

// ---------------------------------------------------------------------------------------------------------------
// Dragging

// Which side of the folder the pointer is at: right of the middle of what is beside the panel.
bool SidePanels::sideAt(const Panel& p, const QPoint& global) const
{
    const QWidget* other = p.split->widget(p.split->indexOf(p.widget) == 1 ? 0 : 1);
    return global.x() > other->mapToGlobal(QPoint(other->width() / 2, 0)).x();
}

void SidePanels::drag(const QString& id, const QPoint& from, const QPoint& now)
{
    const Panel p = m_panels.value(id);
    if (!m_ghost) {
        m_spot = new Spot(m_page);
        m_spot->setAttribute(Qt::WA_TransparentForMouseEvents);
        m_spot->setObjectName(QStringLiteral("sideSpot"));
        m_ghost = new HeldCard(m_page->window(), p.widget->grab(), p.widget->size(), from - p.widget->mapToGlobal(QPoint(0, 0)), false);
        p.strip->setCursor(Qt::ClosedHandCursor);
        m_spot->show();
        m_ghost->show();
    }
    m_ghost->put(m_page->window()->mapFromGlobal(QPointF(now)));
    const QRect all(p.split->mapTo(m_page, QPoint(0, 0)), p.split->size());
    const int w = p.widget->width();
    m_spot->setGeometry(sideAt(p, now) ? all.right() - w + 1 : all.left(), all.top(), w, all.height());
    m_spot->raise();
    m_ghost->raise();
}

void SidePanels::drop(const QString& id, const QPoint& now)
{
    const Panel p = m_panels.value(id);
    const bool inside = QRect(m_page->mapToGlobal(QPoint(0, 0)), m_page->size()).contains(now), right = sideAt(p, now);
    endDrag();
    if (inside) setOnRight(id, right);                     // let go outside the page: as it was
    update(id);
}

void SidePanels::endDrag()
{
    delete m_ghost;
    delete m_spot;
}
