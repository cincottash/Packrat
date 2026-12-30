#include "JellyfinPosters.h"

#include "DashParts.h"
#include "FileIcons.h"
#include "PageTable.h"

#include <QAbstractListModel>
#include <QApplication>
#include <QContextMenuEvent>
#include <QHelpEvent>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QStyleOption>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QToolTip>
#include <QVariantAnimation>

#include <cmath>

using namespace core::jelly;

class Posters::Model : public QAbstractListModel {
public:
    using QAbstractListModel::QAbstractListModel;
    QList<Item> all;

    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : int(all.size()); }
    QVariant data(const QModelIndex& i, int role) const override
    {
        if (!i.isValid() || (role != Qt::DisplayRole && role != Qt::AccessibleTextRole)) return {};
        return fullName(all.at(i.row()));
    }
    void set(const QList<Item>& l)
    {
        beginResetModel();
        all = l;
        endResetModel();
    }
    void add(const QList<Item>& l)
    {
        if (l.isEmpty()) return;
        beginInsertRows({}, int(all.size()), int(all.size() + l.size()) - 1);
        all += l;
        endInsertRows();
    }
    void change(int row, const Item& i)
    {
        all[row] = i;
        emit dataChanged(index(row), index(row));
    }
};

namespace {

constexpr int kGap = 12, kLine = 6;                          // between two pictures; between a picture and its text

QFont smaller(QFont f)
{
    f.setPointSizeF(f.pointSizeF() > 0 ? f.pointSizeF() * 0.88 : 9);
    return f;
}
QFont strong(QFont f)
{
    f.setWeight(QFont::DemiBold);
    return f;
}

}  // namespace

namespace posters {

void noPicture(QPainter* p, const QRectF& pic, const Item& i, const QPalette& pal)
{
    const double size = qBound(20.0, qMin(pic.width(), pic.height()) / 3, 52.0);
    const char* icon = i.type == QLatin1String("Series") || i.type == QLatin1String("Season") || i.type == QLatin1String("Episode") ? "tv"
                       : i.type.startsWith(QLatin1String("Music")) || i.type == QLatin1String("Audio") ? "music" : i.type == QLatin1String("Person") || i.type == QLatin1String("MusicArtist") ? "person" : i.folder ? "folder" : "video";
    icons::paint(p, QString::fromLatin1(icon), QRectF(pic.center().x() - size / 2, pic.center().y() - size / 2, size, size), dash::tone(pal, QStringLiteral("muted")));
}

void marks(QPainter* p, const QRectF& pic, const Item& i, const QPalette& pal)
{
    if (i.favorite) {
        const QRectF r(pic.left() + 6, pic.top() + 6, 20, 20);
        p->setPen(Qt::NoPen);
        p->setBrush(QColor(0, 0, 0, 165));
        p->drawEllipse(r);
        QPolygonF star;
        for (int k = 0; k < 10; ++k) {
            const double a = -M_PI / 2 + k * M_PI / 5, far = k % 2 ? 2.7 : 6.3;
            star << r.center() + QPointF(std::cos(a) * far, std::sin(a) * far + 0.4);
        }
        p->setBrush(QColor(255, 205, 72));
        p->drawPolygon(star);
    }
    if (i.played) {
        const QRectF r(pic.right() - 25, pic.top() + 6, 19, 19);
        const QColor green = dash::tone(pal, QStringLiteral("ok"));
        p->setPen(Qt::NoPen);
        p->setBrush(green);
        p->drawEllipse(r);
        p->setBrush(Qt::NoBrush);
        p->setPen(QPen(qGray(green.rgb()) > 125 ? QColor(8, 26, 14) : QColor(Qt::white), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p->drawPolyline(QPolygonF{r.center() + QPointF(-4, 0.5), r.center() + QPointF(-1, 3.5), r.center() + QPointF(4.5, -3)});
    }
}

}  // namespace posters

namespace {

class PosterDelegate : public QStyledItemDelegate {
public:
    explicit PosterDelegate(Posters* p) : QStyledItemDelegate(p), m_v(p) {}
    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override { return m_v->gridSize(); }

    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& index) const override
    {
        const QList<Item> all = m_v->items();
        if (index.row() >= all.size()) return;
        const Item& i = all.at(index.row());
        const QPalette pal = m_v->palette();
        const QRect pic = m_v->pictureOf(o.rect);
        const bool over = m_v->hovered() == index.row(), chosen = !m_v->chosen().isEmpty() && m_v->chosen() == i.id;
        p->save();
        p->setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        const qreal dpr = p->device()->devicePixelRatioF();
        const QPixmap pm = m_v->client().picture(m_v->shape() == Posters::Wide ? i.wide : i.poster, (QSizeF(pic.size()) * dpr).toSize());
        QPainterPath shape;
        shape.addRoundedRect(pic, 6, 6);
        p->fillPath(shape, dash::thin(pal, 0.09));
        if (!pm.isNull()) {
            // The whole of the frame is filled, and what is too much of the picture cut off evenly.
            const double s = qMax(double(pic.width()) / pm.width(), double(pic.height()) / pm.height());
            QBrush b(pm);
            b.setTransform(QTransform::fromTranslate(pic.x() + (pic.width() - pm.width() * s) / 2, pic.y() + (pic.height() - pm.height() * s) / 2).scale(s, s));
            p->fillPath(shape, b);
        } else if (over) {
            p->fillPath(shape, dash::thin(pal, 0.09));           // (a dark veil would make it look like the card behind it)
        }
        const bool plays = i.plays() || i.type == QLatin1String("Series");
        if (pm.isNull() && !(over && plays)) posters::noPicture(p, pic, i, pal);
        const QColor accent = pal.color(QPalette::Highlight), onAccent = pal.color(QPalette::HighlightedText);
        if (over) {
            if (!pm.isNull()) p->fillPath(shape, QColor(0, 0, 0, 96));
            if (plays) {
                const QRect r = m_v->playOf(pic);
                p->setPen(Qt::NoPen);
                p->setBrush(r.contains(m_v->pointer()) ? accent : QColor(0, 0, 0, 150));
                p->drawEllipse(r);
                const QColor ink = r.contains(m_v->pointer()) ? onAccent : QColor(Qt::white);
                QPainterPath play;
                const QPointF c = QRectF(r).center();
                const double u = r.width() / 40.0;
                play.moveTo(c + QPointF(-5 * u, -8 * u));
                play.lineTo(c + QPointF(9 * u, 0));
                play.lineTo(c + QPointF(-5 * u, 8 * u));
                play.closeSubpath();
                p->fillPath(play, ink);
            }
            const QRect d = m_v->dotsOf(pic);
            p->setPen(Qt::NoPen);
            p->setBrush(d.contains(m_v->pointer()) ? accent : QColor(0, 0, 0, 150));
            p->drawEllipse(d);
            p->setBrush(d.contains(m_v->pointer()) ? onAccent : QColor(Qt::white));
            for (int k = -1; k <= 1; ++k) p->drawEllipse(QPointF(QRectF(d).center().x() + k * 5, QRectF(d).center().y()), 1.5, 1.5);
        }
        if (const double done = share(i); done >= 0 && !i.played) {
            const QRectF bar(pic.left() + 8, pic.bottom() - 10, pic.width() - 16, 4);
            p->setPen(Qt::NoPen);
            p->setBrush(QColor(0, 0, 0, 130));
            p->drawRoundedRect(bar.adjusted(-1, -1, 1, 1), 3, 3);
            p->setBrush(accent);
            p->drawRoundedRect(QRectF(bar.x(), bar.y(), qMax(4.0, bar.width() * done), bar.height()), 2, 2);
        }
        posters::marks(p, pic, i, pal);
        if (!i.played && i.unplayed > 0 && i.folder) {
            const QString n = QString::number(i.unplayed);
            const QFont f = strong(smaller(o.font));
            const QFontMetrics fm(f);
            const QRectF r(pic.right() - 5 - qMax(20, fm.horizontalAdvance(n) + 12), pic.top() + 6, qMax(20, fm.horizontalAdvance(n) + 12), 19);
            p->setPen(Qt::NoPen);
            p->setBrush(accent);
            p->drawRoundedRect(r, 9.5, 9.5);
            p->setPen(onAccent);
            p->setFont(f);
            p->drawText(r, Qt::AlignCenter, n);
        }
        const bool keys = m_v->hasFocus() && m_v->currentIndex() == index && m_v->property("keys").toBool();
        if (keys || chosen) {
            p->setPen(QPen(accent, 2));
            p->setBrush(Qt::NoBrush);
            p->drawRoundedRect(QRectF(pic).adjusted(1, 1, -1, -1), 6, 6);
        }
        const auto [first, second] = m_v->linesOf(i);
        const QFont bold = strong(o.font), small = smaller(o.font);
        const QFontMetrics fm(bold), sm(small);
        const QRect one(pic.left(), pic.bottom() + kLine, pic.width(), fm.height()), two(pic.left(), one.bottom() + 1, pic.width(), sm.height());
        p->setFont(bold);
        p->setPen(dash::tone(pal, QString()));
        p->drawText(one, Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(first, Qt::ElideRight, one.width()));
        p->setFont(small);
        p->setPen(dash::tone(pal, QStringLiteral("muted")));
        p->drawText(two, Qt::AlignLeft | Qt::AlignVCenter, sm.elidedText(second, Qt::ElideRight, two.width()));
        p->restore();
    }

private:
    Posters* m_v;
};

}  // namespace

Posters::Posters(JellyfinClient& c, Shape shape, Way way, QWidget* parent) : QListView(parent), m_c(c), m_shape(shape), m_way(way), m_model(new Model(this))
{
    setObjectName(QStringLiteral("posters"));
    setFrameShape(QFrame::NoFrame);
    setModel(m_model);
    setItemDelegate(new PosterDelegate(this));
    setFlow(LeftToRight);
    setWrapping(way == Grid);
    setResizeMode(Adjust);
    setUniformItemSizes(true);
    setMovement(Static);
    setSelectionMode(NoSelection);
    setEditTriggers(NoEditTriggers);
    setVerticalScrollMode(ScrollPerPixel);
    setHorizontalScrollMode(ScrollPerPixel);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    if (way == Row) setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setMouseTracking(true);
    viewport()->setMouseTracking(true);
    m_empty = new pagetable::EmptyText(this);
    connect(&c, &JellyfinClient::pictureReady, viewport(), qOverload<>(&QWidget::update));
    if (way == Grid) {
        connect(verticalScrollBar(), &QScrollBar::valueChanged, this, &Posters::askMore);
        connect(verticalScrollBar(), &QScrollBar::rangeChanged, this, &Posters::askMore);
        return;
    }
    const auto arrow = [this](const char* icon, int way2, const QString& tip) {
        auto* b = new QToolButton(this);
        b->setObjectName(QStringLiteral("posterArrow"));
        b->setProperty("drawing", QString::fromLatin1(icon));      // ("icon" is the button's own)
        b->setIconSize(QSize(18, 18));
        b->setFixedSize(34, 34);
        b->setCursor(Qt::PointingHandCursor);
        b->setFocusPolicy(Qt::NoFocus);
        b->setToolTip(tip);
        b->hide();
        connect(b, &QToolButton::clicked, this, [this, way2] { slide(way2); });
        return b;
    };
    m_left = arrow("back", -1, QStringLiteral("Back"));
    m_right = arrow("forward", 1, QStringLiteral("More of them"));
    m_slide = new QVariantAnimation(this);
    m_slide->setDuration(260);
    m_slide->setEasingCurve(QEasingCurve::InOutCubic);
    connect(m_slide, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) { horizontalScrollBar()->setValue(v.toInt()); });
    connect(horizontalScrollBar(), &QScrollBar::valueChanged, this, [this] {
        placeArrows();
        askMore();
        if (m_at.x() >= 0) setHover(indexAt(m_at).row());     // another one is under the pointer now
    });
    connect(horizontalScrollBar(), &QScrollBar::rangeChanged, this, &Posters::placeArrows);
}

QList<Item> Posters::items() const { return m_model->all; }

void Posters::setShape(Shape s)
{
    if (m_shape == s) return;
    m_shape = s;
    fit();
}

void Posters::setItems(const Items& all)
{
    // The same ones again (a look every now and then): nothing moves.
    bool same = all.items.size() == m_model->all.size() && !all.items.isEmpty();
    for (int i = 0; same && i < all.items.size(); ++i) same = all.items.at(i).id == m_model->all.at(i).id;
    m_total = all.total;
    m_asked = -1;
    if (same) {
        for (int i = 0; i < all.items.size(); ++i) m_model->change(i, all.items.at(i));
    } else {
        m_hover = m_pressed = -1;
        m_model->set(all.items);
        scrollToTop();
        if (m_way == Row) horizontalScrollBar()->setValue(0);
    }
    setEmpty(m_empty->property("say").toString());
    fit();
    placeArrows();
    QTimer::singleShot(0, this, &Posters::askMore);
}

void Posters::addItems(const Items& more)
{
    m_total = more.total;
    m_asked = -1;
    m_model->add(more.items);
    if (more.items.isEmpty()) m_total = int(m_model->all.size());
    QTimer::singleShot(0, this, &Posters::askMore);
}

void Posters::change(const Item& item)
{
    for (int i = 0; i < m_model->all.size(); ++i)
        if (m_model->all.at(i).id == item.id) m_model->change(i, item);
}

void Posters::setEmpty(const QString& text)
{
    m_empty->setProperty("say", text);
    pagetable::setEmpty(m_empty, this, text, m_model->all.isEmpty() && !text.isEmpty());
}

void Posters::setPosterWidth(int px)
{
    px = qBound(kLeast, px, kMost);
    if (px == m_width) return;
    m_width = px;
    fit();
}

void Posters::setChosen(const QString& id)
{
    if (m_chosen == id) return;
    m_chosen = id;
    viewport()->update();
}

void Posters::reveal(const QString& id)
{
    for (int row = 0; row < m_model->all.size(); ++row) {
        if (m_model->all.at(row).id != id) continue;
        if (m_way == Grid) return scrollTo(m_model->index(row), EnsureVisible);
        // In the middle of the row, with what comes before and after it at its sides (once the row has its places).
        QTimer::singleShot(0, this, [this, id] {
            for (int k = 0; k < m_model->all.size(); ++k)
                if (m_model->all.at(k).id == id) horizontalScrollBar()->setValue(k * gridSize().width() - (viewport()->width() - gridSize().width()) / 2);
        });
        return;
    }
}

QPair<QString, QString> Posters::linesOf(const Item& i) const
{
    if (words) return words(i);
    return {heading(i), under(i)};
}

int Posters::textHeight() const { return kLine + QFontMetrics(strong(font())).height() + QFontMetrics(smaller(font())).height() + 2; }

// The list lays its rows out as if its scroll bar were there (else they would jump when it comes), and with the width that
// the style tells for one: with any other number a poster too many was counted, and a wide strip stayed empty.
int Posters::rowWidth() const
{
    QStyleOption o;
    o.initFrom(this);
    const int frame = style()->styleHint(QStyle::SH_ScrollView_FrameOnlyAroundContents) ? style()->pixelMetric(QStyle::PM_DefaultFrameWidth, &o) * 2 : 0;
    return maximumViewportSize().width() - (verticalScrollBarPolicy() == Qt::ScrollBarAsNeeded ? style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, verticalScrollBar()) + frame : 0);
}

void Posters::fit()
{
    const QSize room(m_way == Grid ? rowWidth() : viewport()->width(), viewport()->height());
    QSize cell;
    if (m_way == Row) {
        const int h = qBound(54, room.height() - textHeight() - 4, 460);
        m_picture = QSize(qRound(h * ratio()), h);
        cell = QSize(m_picture.width() + kGap, qMax(1, room.height() - 1));
    } else {
        const double want = m_width * (m_shape == Wide ? 1.9 : m_shape == Square ? 1.12 : 1.0) + kGap;
        const int columns = qMax(1, qRound((room.width() + kGap) / want));
        const int w = qMax(40, (room.width() + kGap - 2) / columns);
        m_picture = QSize(w - kGap, qRound((w - kGap) / ratio()));
        cell = QSize(qMax(1, (room.width() - 1) / columns), m_picture.height() + textHeight() + 14);
        m_picture.setWidth(qMin(m_picture.width(), cell.width() - 4));
    }
    if (cell != gridSize()) {
        setGridSize(cell);
        scheduleDelayedItemsLayout();
    }
    viewport()->update();
}

// It starts where its card's title does (so the ring of the chosen one is drawn on it, not around it).
QRect Posters::pictureOf(const QRect& cell) const { return QRect(cell.topLeft() + QPoint(0, 3), m_picture); }

QRect Posters::playOf(const QRect& picture) const
{
    const int d = qBound(30, qMin(picture.width(), picture.height()) / 3, 48);
    return QRect(picture.center().x() - d / 2, picture.center().y() - d / 2, d, d);
}

QRect Posters::dotsOf(const QRect& picture) const { return QRect(picture.right() - 31, picture.bottom() - 31, 26, 26); }

void Posters::askMore()
{
    const int have = int(m_model->all.size());
    if (have == 0 || have >= m_total || m_asked == have) return;
    const QScrollBar* b = m_way == Grid ? verticalScrollBar() : horizontalScrollBar();
    if (b->value() + b->pageStep() * 2 < b->maximum() + b->pageStep()) return;
    m_asked = have;
    emit moreWanted(have);
}

// ---- the arrows of a row ----
void Posters::placeArrows()
{
    if (!m_left) return;
    const QScrollBar* b = horizontalScrollBar();
    const bool over = underMouse() || m_left->underMouse() || m_right->underMouse();
    const int y = 3 + (m_picture.height() - m_left->height()) / 2;
    m_left->move(4, y);
    m_right->move(width() - m_right->width() - 4, y);
    // At the end the arrow under the pointer stays, greyed: gone, its next click would open the title below it.
    const auto show = [&](QToolButton* a, bool goes) {
        const QColor ink = goes ? palette().color(QPalette::WindowText) : dash::tone(palette(), QStringLiteral("muted"));
        const QString look = ink.name() + (goes ? QLatin1Char('+') : QLatin1Char('-'));
        if (a->property("look").toString() != look) {
            a->setProperty("look", look);
            a->setIcon(icons::icon(a->property("drawing").toString(), ink, 18));
            a->setCursor(goes ? Qt::PointingHandCursor : Qt::ArrowCursor);
            a->setToolTip(goes ? a == m_left ? QStringLiteral("Back") : QStringLiteral("More of them") : a == m_left ? QStringLiteral("This is the first one.") : QStringLiteral("This is the last one."));
        }
        a->setVisible(over && b->maximum() > 0 && (goes || a->underMouse()));
    };
    show(m_left, b->value() > 0);
    show(m_right, b->value() < b->maximum());
}

void Posters::slide(int direction)
{
    QScrollBar* b = horizontalScrollBar();
    m_slide->stop();
    const int step = qMax(gridSize().width(), viewport()->width() / gridSize().width() * gridSize().width());
    m_slide->setStartValue(b->value());
    m_slide->setEndValue(qBound(0, b->value() + direction * step, b->maximum()));
    m_slide->start();
}

// ---- the mouse and the keys ----
void Posters::setHover(int row)
{
    const bool in = row >= 0 && row < m_model->all.size() && pictureOf(visualRect(m_model->index(row))).adjusted(0, 0, 0, textHeight()).contains(m_at);
    const int now = in ? row : -1;
    viewport()->setCursor(now >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    if (now != m_hover || now >= 0) viewport()->update();
    m_hover = now;
}

void Posters::resizeEvent(QResizeEvent* e)
{
    QListView::resizeEvent(e);
    fit();
    placeArrows();
}

void Posters::wheelEvent(QWheelEvent* e)
{
    if (m_way == Grid) {
        if (e->modifiers() & Qt::ControlModifier) {
            const int was = m_width;
            setPosterWidth(m_width + (e->angleDelta().y() > 0 ? 18 : -18));
            if (m_width != was) emit posterWidthChanged(m_width);
            e->accept();
            return;
        }
        return QListView::wheelEvent(e);
    }
    // Over a row the wheel scrolls the page; with Shift, or a wheel that goes sideways, the row.
    const QPoint d = e->angleDelta();
    const int side = d.x() != 0 ? d.x() : (e->modifiers() & Qt::ShiftModifier) ? d.y() : 0;
    if (side == 0) {
        e->ignore();
        return;
    }
    horizontalScrollBar()->setValue(horizontalScrollBar()->value() - side);
    e->accept();
}

void Posters::mousePressEvent(QMouseEvent* e)
{
    m_at = m_pressAt = e->position().toPoint();
    setHover(indexAt(m_at).row());
    if (e->button() == Qt::LeftButton) {
        m_pressed = m_hover;
        setProperty("keys", false);
        if (m_pressed >= 0) {
            setCurrentIndex(m_model->index(m_pressed));
            setFocus(Qt::MouseFocusReason);
            e->accept();
            return;
        }
    }
    e->ignore();                                             // beside the pictures: the card is dragged by it; Back and Forward are the page's
}

void Posters::mouseMoveEvent(QMouseEvent* e)
{
    m_at = e->position().toPoint();
    setHover(indexAt(m_at).row());
    placeArrows();
    if (m_pressed < 0) e->ignore();
}

void Posters::mouseReleaseEvent(QMouseEvent* e)
{
    const int row = m_pressed;
    m_pressed = -1;
    m_at = e->position().toPoint();
    setHover(indexAt(m_at).row());
    if (e->button() != Qt::LeftButton || row < 0) {
        e->ignore();
        return;
    }
    if (row != m_hover || (m_at - m_pressAt).manhattanLength() > QApplication::startDragDistance() * 2) return;
    const Item item = m_model->all.at(row);
    const QRect pic = pictureOf(visualRect(m_model->index(row)));
    if (dotsOf(pic).contains(m_at)) return menu(row, viewport()->mapToGlobal(dotsOf(pic).bottomLeft()));
    if ((item.plays() || item.type == QLatin1String("Series")) && playOf(pic).contains(m_at)) emit playWanted(item);
    else emit opened(item);
}

void Posters::mouseDoubleClickEvent(QMouseEvent* e) { mousePressEvent(e); }      // (the first click has opened it)

void Posters::menu(int row, const QPoint& global)
{
    if (!menuFor || row < 0 || row >= m_model->all.size()) return;
    QMenu* m = menuFor(m_model->all.at(row));
    if (!m) return;
    m->setToolTipsVisible(true);
    m->setAttribute(Qt::WA_DeleteOnClose);
    m->popup(global);
}

void Posters::contextMenuEvent(QContextMenuEvent* e)
{
    const bool keys = e->reason() == QContextMenuEvent::Keyboard;
    const int row = keys ? currentIndex().row() : indexAt(viewport()->mapFromGlobal(e->globalPos())).row();
    if (row < 0) return e->ignore();
    menu(row, keys ? viewport()->mapToGlobal(visualRect(m_model->index(row)).center()) : e->globalPos());
    e->accept();
}

void Posters::keyPressEvent(QKeyEvent* e)
{
    setProperty("keys", true);
    const int row = currentIndex().row();
    if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter || e->key() == Qt::Key_Space) && row >= 0) {
        emit opened(m_model->all.at(row));
        e->accept();
        return;
    }
    if (m_way == Grid && (e->modifiers() & Qt::ControlModifier) && (e->key() == Qt::Key_Plus || e->key() == Qt::Key_Equal || e->key() == Qt::Key_Minus)) {
        const int was = m_width;
        setPosterWidth(m_width + (e->key() == Qt::Key_Minus ? -18 : 18));
        if (m_width != was) emit posterWidthChanged(m_width);
        return;
    }
    if (e->key() == Qt::Key_Backspace) return e->ignore();   // Back is the page's
    QListView::keyPressEvent(e);
    viewport()->update();
}

void Posters::leaveEvent(QEvent* e)
{
    QListView::leaveEvent(e);
    m_at = QPoint(-1, -1);
    setHover(-1);
    placeArrows();
}

void Posters::enterEvent(QEnterEvent* e)
{
    QListView::enterEvent(e);
    placeArrows();
}

void Posters::changeEvent(QEvent* e)
{
    QListView::changeEvent(e);
    if (e->type() == QEvent::FontChange || e->type() == QEvent::StyleChange || e->type() == QEvent::PaletteChange) fit();
}

bool Posters::viewportEvent(QEvent* e)
{
    if (e->type() == QEvent::Leave) {                         // (onto an arrow too: that is a part of this list, but not of a picture)
        m_at = QPoint(-1, -1);
        setHover(-1);
    }
    if (e->type() == QEvent::ToolTip) {
        auto* h = static_cast<QHelpEvent*>(e);
        const int row = indexAt(h->pos()).row();
        if (row >= 0 && row < m_model->all.size() && row == m_hover) {
            const Item& i = m_model->all.at(row);
            const QRect pic = pictureOf(visualRect(m_model->index(row)));
            if (i.plays() && playOf(pic).contains(h->pos())) QToolTip::showText(h->globalPos(), QStringLiteral("Play"), viewport());
            else if (dotsOf(pic).contains(h->pos())) QToolTip::showText(h->globalPos(), QStringLiteral("Everything else that can be done with it"), viewport());
            else {
                // What isn't under the picture already: the facts, and a name that is cut there.
                const QString what = facts(i), name = fullName(i);
                const bool cut = QFontMetrics(strong(font())).horizontalAdvance(linesOf(i).first) > pic.width() || linesOf(i).first != name;
                QToolTip::showText(h->globalPos(), QStringList{cut || !what.isEmpty() ? name : QString(), what}.join(QLatin1Char('\n')).trimmed(), viewport());
            }
        } else {
            QToolTip::hideText();
        }
        return true;
    }
    return QListView::viewportEvent(e);
}
