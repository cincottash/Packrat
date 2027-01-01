#include "CardSnap.h"

#include "LayoutWatch.h"
#include "Settings.h"

#include <QAction>
#include <QApplication>
#include <QBoxLayout>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>

#include <cmath>
#include <utility>

void gaps::page(QBoxLayout* l)
{
    l->setContentsMargins(kCards, kCards, kCards, kCards);
    l->setSpacing(kCards);
}

// ---------------------------------------------------------------------------------------------------------------
// The switch

bool cardsnap::on(const Settings& s, bool alt) { return s.snapCards != alt; }

void cardsnap::set(Settings& s, bool on)
{
    if (s.snapCards == on) return;
    s.snapCards = on;
    emit LayoutWatch::it()->snapping(on);
}

QString cardsnap::name() { return QStringLiteral("Snap Cards to Each Other"); }

QString cardsnap::tip()
{
    return QStringLiteral("While a card is sized or moved, it jumps to the edges and sizes of the cards near it.\nHolding Alt does the opposite for that moment.");
}

QAction* cardsnap::addTo(QMenu* m, Settings& s)
{
    QAction* a = m->addAction(name());
    a->setCheckable(true);
    a->setChecked(s.snapCards);
    a->setToolTip(tip());
    QObject::connect(a, &QAction::toggled, a, [&s](bool on) { set(s, on); });
    return a;
}

std::optional<int> cardsnap::nearest(double at, const QList<int>& to, double reach)
{
    std::optional<int> best;
    for (int one : to)
        if (std::abs(one - at) <= reach && (!best || std::abs(one - at) < std::abs(*best - at))) best = one;
    return best;
}

// ---------------------------------------------------------------------------------------------------------------
// The corner

CardCorner::CardCorner(QWidget* card) : QWidget(card)
{
    setObjectName(QStringLiteral("cardCorner"));
    setFixedSize(20, 20);
    setAttribute(Qt::WA_Hover);
    say();
    hide();
}

CardCorner* CardCorner::of(const QWidget* card)
{
    for (QObject* o : card->children())
        if (auto* c = dynamic_cast<CardCorner*>(o)) return c;
    return nullptr;
}

void CardCorner::setWays(Qt::Orientations ways)
{
    m_ways = ways;
    say();
}

void CardCorner::setWhat(const QString& what)
{
    m_what = what;
    say();
}

void CardCorner::setAtLeft(bool left)
{
    if (left == m_left) return;
    m_left = left;
    say();
    place();
    update();
}

void CardCorner::say()
{
    const bool wide = m_ways & Qt::Horizontal, high = m_ways & Qt::Vertical;
    setCursor(wide && high ? (m_left ? Qt::SizeBDiagCursor : Qt::SizeFDiagCursor) : wide ? Qt::SizeHorCursor : Qt::SizeVerCursor);
    QString text = QStringLiteral("Drag to make the %1 %2.").arg(m_what, wide && high ? QStringLiteral("larger or smaller") : wide ? QStringLiteral("wider or narrower")
                                                                                                                                 : QStringLiteral("higher or lower"));
    if (reset) text += QStringLiteral(" A double-click brings its usual size back.");
    if (m_what == QLatin1String("card")) text += QStringLiteral("\nHolding Alt switches snapping to other cards on or off for that moment.");
    setToolTip(text);
}

void CardCorner::place()
{
    const QWidget* card = parentWidget();
    move(m_left ? 2 : card->width() - width() - 2, card->height() - height() - 2);
    raise();
}

void CardCorner::follow(std::function<bool()> can)
{
    m_can = std::move(can);
    parentWidget()->installEventFilter(this);
}

void CardCorner::look()
{
    if (m_held) return;
    const bool shown = m_can && m_can() && parentWidget()->underMouse();
    if (shown) {
        setWays(m_ways);                                 // (what its tooltip says)
        place();
    }
    setVisible(shown);
}

void CardCorner::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (m_left) {
        p.translate(width(), 0);
        p.scale(-1, 1);
    }
    p.setPen(QPen(palette().color(underMouse() || m_held ? QPalette::Highlight : QPalette::PlaceholderText), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const QPointF line[3] = {QPointF(16, 8.5), QPointF(16, 16), QPointF(8.5, 16)};   // (in the card's margin, not over what it shows)
    p.drawPolyline(line, 3);
}

void CardCorner::mousePressEvent(QMouseEvent* e)
{
    if (!moving || e->button() != Qt::LeftButton) return QWidget::mousePressEvent(e);
    m_held = true;
    m_last = e->globalPosition().toPoint();
    qApp->installEventFilter(this);
    if (pressed) pressed(m_last);
}

void CardCorner::mouseMoveEvent(QMouseEvent* e)
{
    if (!m_held) return QWidget::mouseMoveEvent(e);
    m_last = e->globalPosition().toPoint();
    moving(m_last, e->modifiers() & Qt::AltModifier);
}

void CardCorner::mouseReleaseEvent(QMouseEvent* e)
{
    if (!m_held || e->button() != Qt::LeftButton) return QWidget::mouseReleaseEvent(e);
    end(false);
}

void CardCorner::mouseDoubleClickEvent(QMouseEvent* e)
{
    if (!reset || e->button() != Qt::LeftButton) return QWidget::mouseDoubleClickEvent(e);
    reset();
}

void CardCorner::hideEvent(QHideEvent* e)
{
    QWidget::hideEvent(e);
    end(true);
}

void CardCorner::end(bool back)
{
    if (!std::exchange(m_held, false)) return;
    qApp->removeEventFilter(this);
    update();
    if (done) done(back);
    if (m_can && isVisible()) look();
}

bool CardCorner::eventFilter(QObject* o, QEvent* e)
{
    const QEvent::Type t = e->type();
    if (o == parentWidget() && m_can) {
        if (t == QEvent::Resize) place();
        else if (t == QEvent::Enter || t == QEvent::Leave) look();
    }
    if (m_held && (t == QEvent::KeyPress || t == QEvent::KeyRelease || t == QEvent::ShortcutOverride)) {
        const int key = static_cast<QKeyEvent*>(e)->key();
        if (key == Qt::Key_Escape) {
            if (t == QEvent::KeyPress) end(true);
            return true;
        }
        if (key == Qt::Key_Alt) {                        // (and not to the window: the menu bar would open when it is let go)
            if (t != QEvent::ShortcutOverride) moving(m_last, t == QEvent::KeyPress);
            return true;
        }
    }
    return QWidget::eventFilter(o, e);
}

// ---------------------------------------------------------------------------------------------------------------
// The lines

namespace {
class Line : public QWidget {
public:
    explicit Line(QWidget* on) : QWidget(on)
    {
        setObjectName(QStringLiteral("snapLine"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }

protected:
    void paintEvent(QPaintEvent*) override { QPainter(this).fillRect(rect(), palette().color(QPalette::Highlight)); }
};
}  // namespace

SnapLines::~SnapLines()
{
    for (const QPointer<QWidget>& l : std::as_const(m_lines)) delete l;
}

void SnapLines::show(const QList<QRect>& lines)
{
    if (!m_on) return;
    while (m_lines.size() < lines.size()) m_lines << new Line(m_on);
    for (qsizetype i = 0; i < m_lines.size(); ++i) {
        QWidget* l = m_lines.at(i);
        if (!l) continue;
        l->setVisible(i < lines.size());
        if (i >= lines.size()) continue;
        l->setGeometry(lines.at(i));
        l->raise();
    }
}

QList<QRect> SnapLines::shown() const
{
    QList<QRect> out;
    for (const QPointer<QWidget>& l : m_lines)
        if (l && !l->isHidden()) out << l->geometry();
    return out;
}
