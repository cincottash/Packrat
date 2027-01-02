#include "BaseStyle.h"

#include "FileIcons.h"
#include "MenuHelp.h"
#include "Themes.h"

#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QCursor>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFocusEvent>
#include <QFontMetrics>
#include <QHeaderView>
#include <QHelpEvent>
#include <QInputDialog>
#include <QItemSelection>
#include <QKeyEvent>
#include <QLabel>
#include <QLayout>
#include <QMenuBar>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QAbstractButton>
#include <QFormLayout>
#include <QScrollBar>
#include <QAbstractScrollArea>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QProxyStyle>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QStyleFactory>
#include <QTabBar>
#include <QTableView>
#include <QTextLayout>
#include <QTimer>
#include <QToolTip>
#include <QTranslator>
#include <QTreeView>
#include <QWheelEvent>

#include <cmath>

namespace basestyle {

namespace {

// ---- Tooltips ----

QFont tipFont()
{
    QFont f = QToolTip::font();
    f.setPointSizeF(10);   // (the style sheet's)
    return f;
}

QStringList broken(const QString& line, const QFont& font, int width)
{
    QStringList out;
    QTextLayout l(line, font);
    QTextOption o;
    o.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    l.setTextOption(o);
    l.beginLayout();
    for (QTextLine t = l.createLine(); t.isValid(); t = l.createLine()) {
        t.setLineWidth(width);
        out << line.mid(t.textStart(), t.textLength()).trimmed();
    }
    l.endLayout();
    return out;
}

// What every window of the app gets.
class Events : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject* o, QEvent* e) override
    {
        if (!o->isWidgetType()) return false;
        auto* w = static_cast<QWidget*>(o);
        switch (e->type()) {
        case QEvent::ToolTip: return tip(w, e);
        case QEvent::Wheel:
            // Over a drop-down or a number the page goes on scrolling, and the value stays what it is.
            if (!qobject_cast<QComboBox*>(w) && !(qobject_cast<QAbstractSpinBox*>(w) && !w->hasFocus())) return false;
            e->ignore();                               // (its parent gets it next)
            return true;
        case QEvent::Show:
            if (auto* m = qobject_cast<QMenu*>(w)) keepInside(m);
            else if (w->inherits("QComboBoxPrivateContainer")) widen(w);
            else if (auto* l = qobject_cast<QLabel*>(w)) besideField(l);
            return false;
        case QEvent::Paint: return quiet(w);
        case QEvent::Enter:
        case QEvent::Leave:
            if (const auto* area = qobject_cast<QAbstractScrollArea*>(w)) area->verticalScrollBar()->update();
            return false;
        case QEvent::Hide:
            if (qobject_cast<QMenu*>(w)) QTimer::singleShot(0, this, &Events::letGo);
            return false;
        case QEvent::ShortcutOverride:
        case QEvent::KeyPress: return key(w, static_cast<QKeyEvent*>(e));
        case QEvent::FocusIn:
        case QEvent::FocusOut:
            if (auto* view = qobject_cast<QAbstractItemView*>(w)) {
                const Qt::FocusReason why = static_cast<QFocusEvent*>(e)->reason();
                reached(view, e->type() == QEvent::FocusIn && (why == Qt::TabFocusReason || why == Qt::BacktabFocusReason));
            }
            return false;
        default: return false;
        }
    }

private:
    static bool key(QWidget* w, QKeyEvent* k)
    {
        // Escape empties a search field, everywhere; pressed again it is the window's.
        if (k->key() == Qt::Key_Escape && k->modifiers() == Qt::NoModifier) {
            auto* field = qobject_cast<QLineEdit*>(w);
            if (!field || field->text().isEmpty() || field->isReadOnly() || !field->placeholderText().startsWith(QLatin1String("Search"))) return false;
            if (k->type() == QEvent::KeyPress) field->clear();
            k->accept();
            return true;
        }
        // Home and End go to the first and the last row, as in File Explorer. Qt's go to the first and last column, and
        // stopped at a list's heading, which can't be chosen.
        if (k->type() != QEvent::KeyPress || (k->key() != Qt::Key_Home && k->key() != Qt::Key_End)) return false;
        if (k->modifiers() & ~(Qt::ShiftModifier | Qt::KeypadModifier)) return false;
        auto* view = qobject_cast<QAbstractItemView*>(w);
        if (!view || !view->model() || (!qobject_cast<QTableView*>(w) && !qobject_cast<QListWidget*>(w))) return false;
        toEnd(view, k->key() == Qt::Key_Home, k->modifiers() & Qt::ShiftModifier);
        k->accept();
        return true;
    }
    static void toEnd(QAbstractItemView* view, bool first, bool extend)
    {
        const QAbstractItemModel* m = view->model();
        const QModelIndex now = view->currentIndex();
        const auto* table = qobject_cast<const QTableView*>(view);
        const auto* list = qobject_cast<const QListWidget*>(view);
        int column = now.isValid() ? now.column() : 0;
        while (table && table->isColumnHidden(column) && column + 1 < m->columnCount()) ++column;
        const int rows = m->rowCount();
        for (int n = 0; n < rows; ++n) {
            const int r = first ? n : rows - 1 - n;
            const QModelIndex at = m->index(r, column);
            if ((table && table->isRowHidden(r)) || (list && list->isRowHidden(r)) || !(m->flags(at) & Qt::ItemIsEnabled)) continue;
            if (extend && now.isValid() && view->selectionMode() == QAbstractItemView::ExtendedSelection) {
                const QItemSelection all(m->index(qMin(r, now.row()), column), m->index(qMax(r, now.row()), column));
                view->selectionModel()->select(all, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
                view->selectionModel()->setCurrentIndex(at, QItemSelectionModel::NoUpdate);
            } else {
                view->setCurrentIndex(at);
            }
            view->scrollTo(at);
            return;
        }
    }
    // A list's scroll bar right beside the page's own is only seen while the pointer is over the list: two of them next to
    // each other look like a mistake. Its room stays, so nothing moves.
    static bool quiet(QWidget* w)
    {
        const auto* bar = qobject_cast<QScrollBar*>(w);
        if (!bar || bar->orientation() != Qt::Vertical || bar->isSliderDown() || !bar->parentWidget()) return false;
        const auto* area = qobject_cast<QAbstractScrollArea*>(bar->parentWidget()->parentWidget());
        if (!area || area->verticalScrollBar() != bar || area->underMouse()) return false;
        for (const QWidget* p = area->parentWidget(); p; p = p->isWindow() ? nullptr : p->parentWidget()) {
            const auto* page = qobject_cast<const QScrollArea*>(p);
            if (!page || !page->verticalScrollBar()->isVisible()) continue;
            const int from = bar->mapTo(page, QPoint(bar->width(), 0)).x(), to = page->verticalScrollBar()->mapTo(page, QPoint()).x();
            if (to >= from && to - from < 64) return true;
        }
        return false;
    }
    // A form's label on the line of its field's text. Qt gives a label 7/4 of its own height and centers it in that: 1 px too
    // high beside our fields.
    static void besideField(QLabel* l)
    {
        if (l->wordWrap() || !l->parentWidget() || !l->parentWidget()->layout()) return;
        const QLayoutItem* field = fieldOf(l->parentWidget()->layout(), l);
        const int h = field ? firstHeight(field) : 0;
        if (h > l->sizeHint().height() && h <= 3 * l->sizeHint().height() && l->minimumHeight() < h) l->setMinimumHeight(h);
    }
    static const QLayoutItem* fieldOf(QLayout* in, QLabel* l)
    {
        if (auto* form = qobject_cast<QFormLayout*>(in)) {
            int row = -1;
            QFormLayout::ItemRole role = QFormLayout::FieldRole;
            form->getWidgetPosition(l, &row, &role);
            return row >= 0 && role == QFormLayout::LabelRole ? form->itemAt(row, QFormLayout::FieldRole) : nullptr;
        }
        for (int i = 0; i < in->count(); ++i)
            if (QLayout* one = in->itemAt(i)->layout())
                if (const QLayoutItem* found = fieldOf(one, l)) return found;
        return nullptr;
    }
    // Of a field, or of the first one in what stands there; 0: no field.
    static int firstHeight(const QLayoutItem* i)
    {
        auto* item = const_cast<QLayoutItem*>(i);
        if (QWidget* w = item->widget()) {
            if (qobject_cast<QLineEdit*>(w) || qobject_cast<QComboBox*>(w) || qobject_cast<QAbstractSpinBox*>(w) || qobject_cast<QAbstractButton*>(w)) return w->sizeHint().height();
            return w->layout() && w->layout()->contentsMargins().top() == 0 && w->layout()->count() ? firstHeight(w->layout()) : 0;
        }
        const QLayout* l = item->layout();
        return l && l->count() ? firstHeight(l->itemAt(0)) : 0;
    }
    // Reached with the Tab key, a list shows that the keys are its own now.
    static void reached(QAbstractItemView* view, bool on)
    {
        if (view->property("keys").toBool() == on) return;
        view->setProperty("keys", on);
        view->style()->unpolish(view);
        view->style()->polish(view);
        view->viewport()->update();
    }
    // A menu near the window's right edge opens to the left of its button: Windows moves it only at the screen's edge.
    static void keepInside(QMenu* m)
    {
        QWidget* from = m->parentWidget();
        const QWidget* win = from ? from->window() : QApplication::activeWindow();
        if (!win || qobject_cast<const QMenu*>(win)) return;
        for (const QObject* o : m->menuAction()->associatedObjects())
            if (const auto* over = qobject_cast<const QMenu*>(o); over && over->isVisible()) return;   // a menu's own submenu
        const QRect room(win->mapToGlobal(QPoint(0, 0)), win->size()), r = m->geometry();
        if (r.right() <= room.right() - 4 || r.left() > room.right()) return;
        int right = room.right() - 8;
        const auto edgeOf = [win](const QPoint& at) {
            const QWidget* b = win->childAt(win->mapFromGlobal(at));
            return b && b->inherits("QAbstractButton") ? b->mapToGlobal(QPoint(b->width() - 1, 0)).x() : -1;
        };
        for (const QPoint& at : {QPoint(r.left() + 6, r.top() - 6), QPoint(r.left() + 6, r.bottom() + 6)})
            if (const int x = edgeOf(at); x >= 0) right = x;
        if ((QCursor::pos() - r.topLeft()).manhattanLength() < 6) right = QCursor::pos().x();   // a right-click
        m->move(qMax(room.left(), right - r.width() + 1), r.top());
    }
    // The list of a drop-down is as wide as its longest entry (and inside the window), not as its box: what told the
    // entries apart was cut out of them.
    static void widen(QWidget* list)
    {
        auto* box = qobject_cast<QComboBox*>(list->parentWidget());
        QAbstractItemView* view = box ? box->view() : nullptr;
        if (!view || box->count() == 0) return;
        const int beside = list->width() - view->viewport()->width() + (box->count() > box->maxVisibleItems() ? 0 : 2);
        const QWidget* win = box->window();
        const QRect room(win->mapToGlobal(QPoint(0, 0)), win->size());
        const int need = qMin(view->sizeHintForColumn(0) + beside + 12, qMax(box->width(), room.width() - 40));
        if (need <= list->width()) return;
        QRect r = list->geometry();
        r.setWidth(need);
        if (r.right() > room.right() - 8) r.moveRight(qMax(room.right() - 8, r.left() + box->width()));
        list->setGeometry(r);
    }
    // While a menu is open its button doesn't hear the pointer leave, and stayed lit until it was passed again.
    void letGo()
    {
        if (QApplication::activePopupWidget()) return;
        const QPoint at = QCursor::pos();
        for (QWidget* w : QApplication::allWidgets()) {
            if (!w->testAttribute(Qt::WA_UnderMouse) || !w->isVisible() || w->rect().contains(w->mapFromGlobal(at))) continue;
            QEvent leave(QEvent::Leave);
            QApplication::sendEvent(w, &leave);
            w->update();
        }
    }
    // Qt breaks the lines of rich text only: a sentence of 200 letters was one line, wider than the window.
    static bool tip(QWidget* w, QEvent* e)
    {
        auto* h = static_cast<QHelpEvent*>(e);
        QRect rect;
        const QString tip = tipOf(w, h->pos(), &rect);
        if (tip.isEmpty()) return false;
        const QString lines = tipLines(tip);
        if (lines == tip) return false;   // short: as always
        QToolTip::showText(h->globalPos(), lines, w, rect, w->toolTipDuration());
        return true;
    }
    static QString tipOf(QWidget* w, const QPoint& at, QRect* rect)
    {
        if (auto* menu = qobject_cast<QMenu*>(w)) {
            QAction* a = menu->toolTipsVisible() ? menu->actionAt(at) : nullptr;
            if (a) *rect = menu->actionGeometry(a);
            return a ? a->toolTip() : QString();
        }
        if (auto* bar = qobject_cast<QTabBar*>(w))
            if (const int i = bar->tabAt(at); i >= 0) return bar->tabToolTip(i);
        if (auto* view = qobject_cast<QAbstractItemView*>(w->parentWidget()); view && view->viewport() == w && view->model()) {
            if (auto* head = qobject_cast<QHeaderView*>(view)) {
                const int i = head->logicalIndexAt(at);
                return i < 0 ? QString() : view->model()->headerData(i, head->orientation(), Qt::ToolTipRole).toString();
            }
            const QModelIndex i = view->indexAt(at);
            if (!i.isValid()) return QString();
            *rect = view->visualRect(i);
            return i.data(Qt::ToolTipRole).toString();
        }
        return w->toolTip();
    }
};

// ---- Windows that ask something ----

// Lines of text that wrap are laid out in the height the window has, and what doesn't fit is squeezed or cut: an error
// line under a form, the note of a finished setup (2026-12-30). The window grows with them instead.
class Grower : public QObject {
public:
    explicit Grower(QDialog* d) : QObject(d) { d->installEventFilter(this); }
    bool eventFilter(QObject* o, QEvent* e) override
    {
        if (e->type() == QEvent::Show) markMain(static_cast<QDialog*>(o));
        if (e->type() == QEvent::LayoutRequest || e->type() == QEvent::Show) fit(static_cast<QDialog*>(o));
        return false;
    }

private:
    // OK, Save, Rename: the button that goes on is in the accent color, in every window.
    static void markMain(QDialog* d)
    {
        for (const QDialogButtonBox* box : d->findChildren<QDialogButtonBox*>())
            for (QAbstractButton* b : box->buttons()) {
                const QDialogButtonBox::ButtonRole role = box->buttonRole(b);
                if ((role != QDialogButtonBox::AcceptRole && role != QDialogButtonBox::YesRole) || !b->objectName().isEmpty()) continue;
                b->setObjectName(QStringLiteral("primary"));
                b->style()->unpolish(b);
                b->style()->polish(b);
                break;
            }
    }
    static void fit(QDialog* d)
    {
        QLayout* l = d->layout();
        if (!l || !l->hasHeightForWidth() || l->sizeConstraint() != QLayout::SetDefaultConstraint) return;
        const QRect room = d->screen() ? d->screen()->availableGeometry() : QRect(0, 0, 1280, 800);
        const int need = qMin(l->totalHeightForWidth(d->width()), room.height() - 60);
        if (need <= d->height()) return;
        d->resize(d->width(), need);
        if (const int over = d->frameGeometry().bottom() - room.bottom(); over > 0 && d->isVisible())
            d->move(d->x(), qMax(room.top(), d->y() - over));
    }
};

// Menus with icons: the text begins where the icons end, so their rows start closer to the edge.
void placeIcons(QMenu* m)
{
    bool icons = false;
    for (const QAction* a : m->actions()) icons = icons || (a->isVisible() && !a->isSeparator() && !a->icon().isNull());
    if (m->property("icons").toBool() == icons) return;
    m->setProperty("icons", icons);
    m->style()->unpolish(m);
    m->style()->polish(m);
    QEvent changed(QEvent::StyleChange);   // the rows are measured again
    QApplication::sendEvent(m, &changed);
}

// The band of a list's headings goes on over its scroll bar, as in ListTable (which does it by itself).
class HeadEnd : public QObject {
public:
    HeadEnd(QAbstractItemView* view, QHeaderView* head) : QObject(view), m_view(view), m_head(head)
    {
        for (QObject* o : QList<QObject*>{view, view->verticalScrollBar(), head}) o->installEventFilter(this);
        place();
    }

protected:
    bool eventFilter(QObject* o, QEvent* e) override
    {
        if (e->type() == QEvent::Resize || e->type() == QEvent::Show || e->type() == QEvent::Hide || e->type() == QEvent::LayoutRequest) QTimer::singleShot(0, this, [this] { place(); });
        return QObject::eventFilter(o, e);
    }

private:
    void place()
    {
        QScrollBar* bar = m_view->verticalScrollBar();
        const int high = m_head->isHidden() ? 0 : m_head->height();
        const bool on = high > 0 && bar->isVisibleTo(m_view);
        if (on && !m_end) {
            m_end = new QWidget(m_view);
            m_end->setObjectName(QStringLiteral("headEnd"));
            m_end->setAttribute(Qt::WA_StyledBackground);
            m_end->setAttribute(Qt::WA_TransparentForMouseEvents);
        }
        if (const int above = on ? high : 0; above != m_from) {
            m_from = above;
            bar->setStyleSheet(above > 0 ? QStringLiteral("QScrollBar:vertical { margin-top: %1px; }").arg(above) : QString());
        }
        if (!m_end) return;
        const QRect in = m_view->contentsRect(), h = m_head->geometry();
        const int left = h.right() + 1 - 6;              // over the round corner of the headings
        m_end->setGeometry(left, h.y(), in.right() + 1 - left, high);
        m_end->setVisible(on);
        if (on) m_end->raise();
    }
    QAbstractItemView* m_view;
    QHeaderView* m_head;
    QWidget* m_end = nullptr;
    int m_from = 0;
};

QColor themeColor(const char* key, const QColor& other)
{
    const themes::Theme* t = themes::now();
    return t ? QColor(t->c(QString::fromLatin1(key))) : other;
}

class Base : public QProxyStyle {
public:
    using QProxyStyle::QProxyStyle;
    using QProxyStyle::polish;
    void polish(QWidget* widget) override
    {
        QProxyStyle::polish(widget);
        if (qobject_cast<QAbstractSpinBox*>(widget)) {   // a style sheet's padding doesn't reach their text
            if (auto* field = widget->findChild<QLineEdit*>()) field->setTextMargins(6, 0, 0, 0);
        } else if (auto* table = qobject_cast<QTableView*>(widget)) {
            table->setTabKeyNavigation(false);           // Tab leaves the list; the arrow keys move in it
            if (!table->inherits("ListTable")) once(table, [table] { new HeadEnd(table, table->horizontalHeader()); });
        } else if (auto* tree = qobject_cast<QTreeView*>(widget)) {
            once(tree, [tree] { new HeadEnd(tree, tree->header()); });
        } else if (auto* area = qobject_cast<QScrollArea*>(widget)) {
            // Tab goes to what is in it, not to the area itself, where nothing shows that it was reached.
            if (area->focusPolicy() == Qt::StrongFocus && area->objectName() != QLatin1String("guideScroll")) area->setFocusPolicy(Qt::ClickFocus);
        } else if (auto* menu = qobject_cast<QMenu*>(widget)) {
            once(menu, [menu] {
                if (!menu->isVisible()) {                  // round corners: what is outside of them is see-through
                    menu->setWindowFlags(menu->windowFlags() | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
                    menu->setAttribute(Qt::WA_TranslucentBackground);
                }
                QObject::connect(menu, &QMenu::aboutToShow, menu, [menu] {
                    // (not the menu bar's own: there an icon would stand at a few commands only)
                    if (!qobject_cast<QMenuBar*>(menu->parentWidget())) menus::fillIcons(menu);
                    placeIcons(menu);
                });
            });
        } else if (auto* box = qobject_cast<QMessageBox*>(widget)) {
            dress(box);
        } else if (auto* ask = qobject_cast<QInputDialog*>(widget)) {
            if (ask->layout()) ask->layout()->setContentsMargins(18, 16, 18, 16);
            if (ask->layout()) ask->layout()->setSpacing(10);
        } else if (auto* d = qobject_cast<QDialog*>(widget); d && !qobject_cast<QFileDialog*>(widget)) {
            once(d, [d] { new Grower(d); });
        }
    }
    QIcon standardIcon(StandardPixmap which, const QStyleOption* option, const QWidget* widget) const override
    {
        const QColor accent = QApplication::palette().color(QPalette::Highlight);
        switch (which) {
        case SP_MessageBoxInformation: return boxIcon(QStringLiteral("info"), themeColor("accent", accent));
        case SP_MessageBoxQuestion: return boxIcon(QStringLiteral("question"), themeColor("accent", accent));
        case SP_MessageBoxWarning: return boxIcon(QStringLiteral("alert"), themeColor("warn", Qt::darkYellow));
        case SP_MessageBoxCritical: return boxIcon(QStringLiteral("alert"), themeColor("err", Qt::red));
        case SP_LineEditClearButton: return icons::icon(QStringLiteral("close"), themeColor("muted", Qt::gray), 14);
        default: return QProxyStyle::standardIcon(which, option, widget);
        }
    }
    void drawPrimitive(PrimitiveElement what, const QStyleOption* option, QPainter* p, const QWidget* widget) const override
    {
        if (what == PE_FrameTabBarBase) return;            // a bright line beside the tabs, along the top of a card
        if (what == PE_IndicatorTabClose) {                // Fusion's is a small orange picture
            const bool over = option->state & State_MouseOver;
            QRectF r(0, 0, 14, 14);
            r.moveCenter(QRectF(option->rect).center());
            if (over) {
                p->save();
                p->setRenderHint(QPainter::Antialiasing);
                p->setPen(Qt::NoPen);
                p->setBrush(themeColor("track", Qt::gray));
                p->drawRoundedRect(r.adjusted(-2, -2, 2, 2), 4, 4);
                p->restore();
            }
            icons::paint(p, QStringLiteral("close"), r, themeColor(over ? "text" : "muted", Qt::gray));
            return;
        }
        if (what == PE_IndicatorItemViewItemCheck) {       // in a list: also on a chosen row, whose color is the box's own (not in tables)
            const bool chosen = (option->state & State_Selected) && !(widget && widget->inherits("QTableView")), on = option->state & (State_On | State_NoChange);
            const QColor accent = themeColor("accent", Qt::blue), over = themeColor("accent_text", Qt::white);
            const QColor edge = !(option->state & State_Enabled) ? themeColor("border", Qt::gray) : chosen ? over : on ? accent : themeColor("muted", Qt::gray);
            QRectF r(0, 0, 15, 15);
            r.moveCenter(QRectF(option->rect).center());
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            p->setPen(QPen(edge, 1));
            p->setBrush(on ? (chosen ? over : accent) : chosen ? QColor(Qt::transparent) : themeColor("input", Qt::white));
            p->drawRoundedRect(r, 3.5, 3.5);
            p->setPen(QPen(chosen ? accent : over, 1.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            const QPointF c = r.center();
            if (option->state & State_On) p->drawPolyline(QPolygonF{{c.x() - 3.6, c.y() + 0.2}, {c.x() - 1.1, c.y() + 2.8}, {c.x() + 3.8, c.y() - 2.7}});
            else if (on) p->drawLine(QPointF(c.x() - 3, c.y()), QPointF(c.x() + 3, c.y()));   // some of them
            p->restore();
            return;
        }
        if (what == PE_FrameFocusRect) {                   // Fusion: a dull box behind the letters, like marked text
            // In a red question Enter presses Cancel: that button has the ring from the start, also when it was asked by a click.
            const auto* push = qobject_cast<const QPushButton*>(widget);
            const bool answers = push && push->isDefault() && push->objectName() != QLatin1String("record") && push->window()->isModal() && push->window()->findChild<QPushButton*>(QStringLiteral("record"));
            if ((!(option->state & State_KeyboardFocusChange) && !answers) || !widget) return;
            const bool words = widget->inherits("QCheckBox") || widget->inherits("QRadioButton");
            if (!words && !widget->inherits("QAbstractButton")) return QProxyStyle::drawPrimitive(what, option, p, widget);
            const QString name = widget->objectName();
            const bool filled = name == QLatin1String("primary");
            const QRectF r = words ? QRectF(option->rect).adjusted(-3, 0, 3, 0) : QRectF(widget->rect());
            const qreal in = filled ? 3 : 1;
            p->save();
            p->setClipping(false);
            p->setRenderHint(QPainter::Antialiasing);
            p->setPen(QPen(themeColor(filled ? "accent_text" : "accent", Qt::blue), filled ? 1.4 : 2));
            p->setBrush(Qt::NoBrush);
            p->drawRoundedRect(r.adjusted(in, in, -in, -in), words ? 4 : 5, words ? 4 : 5);
            p->restore();
            return;
        }
        QProxyStyle::drawPrimitive(what, option, p, widget);
    }
    int pixelMetric(PixelMetric metric, const QStyleOption* option, const QWidget* widget) const override
    {
        if (metric == PM_TabCloseIndicatorWidth || metric == PM_TabCloseIndicatorHeight) return 18;
        if (metric == PM_MessageBoxIconSize) return 40;
        if ((metric == PM_IndicatorWidth || metric == PM_IndicatorHeight) && qobject_cast<const QAbstractItemView*>(widget)) return 16;
        return QProxyStyle::pixelMetric(metric, option, widget);
    }
    void drawControl(ControlElement what, const QStyleOption* option, QPainter* p, const QWidget* widget) const override
    {
        if (what != CE_RubberBand) return QProxyStyle::drawControl(what, option, p, widget);
        const QColor accent = themeColor("accent", option->palette.color(QPalette::Highlight));   // thin, and clear enough to read through
        QColor inside = accent;
        inside.setAlpha(34);
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        p->setPen(QPen(accent, 1));
        p->setBrush(inside);
        p->drawRoundedRect(QRectF(option->rect).adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
        p->restore();
    }

    int styleHint(StyleHint hint, const QStyleOption* option, const QWidget* widget, QStyleHintReturn* ret) const override
    {
        if (hint == QStyle::SH_UnderlineShortcut) return 0;   // Fusion underlines every shortcut letter all the time
        if (hint == QStyle::SH_DialogButtonBox_ButtonsHaveIcons) return 0;   // on Linux: a red X on Cancel, a dark tick on a blue OK
        return QProxyStyle::styleHint(hint, option, widget, ret);
    }

private:
    // A widget is polished again with every change of the theme.
    template <class F>
    static void once(QWidget* w, F f)
    {
        if (w->property("based").toBool()) return;
        w->setProperty("based", true);
        f();
    }
    // A soft round spot of the color with a line icon in it.
    static QIcon boxIcon(const QString& name, const QColor& color)
    {
        QIcon out;
        for (const int by : {1, 2, 3}) {
            QPixmap px(40 * by, 40 * by);
            px.fill(Qt::transparent);
            QPainter p(&px);
            p.scale(by, by);
            p.setRenderHint(QPainter::Antialiasing);
            QColor soft = color;
            soft.setAlphaF(0.16f);
            p.setPen(Qt::NoPen);
            p.setBrush(soft);
            p.drawEllipse(QRectF(0, 0, 40, 40));
            icons::paint(&p, name, QRectF(9, name == QLatin1String("alert") ? 8 : 9, 22, 22), color);
            p.end();
            px.setDevicePixelRatio(by);
            out.addPixmap(px);
        }
        return out;
    }
    static void dress(QMessageBox* box)
    {
        if (QLayout* l = box->layout()) {
            l->setContentsMargins(20, 18, 20, 16);
            if (auto* grid = qobject_cast<QGridLayout*>(l)) {
                grid->setHorizontalSpacing(7);          // (twice: Qt has an empty column between the icon and the text)
                grid->setVerticalSpacing(10);
            }
        }
        if (!box->informativeText().isEmpty())
            if (auto* words = box->findChild<QLabel*>(QStringLiteral("qt_msgbox_label"))) words->setProperty("heading", true);
        // The button that goes on: in the accent color, or red where something is lost for good; then Enter is Cancel.
        const auto name = [](QAbstractButton* b, const QString& as) {
            if (!b->objectName().isEmpty()) return;
            b->setObjectName(as);
            b->style()->unpolish(b);   // it got its looks when it was added
            b->style()->polish(b);
        };
        QAbstractButton *go = box->defaultButton(), *safe = nullptr;
        if (go && box->buttonRole(go) == QMessageBox::DestructiveRole) go = nullptr;   // never what Enter presses
        bool loses = false;
        const QList<QAbstractButton*> buttons = box->buttons();
        for (QAbstractButton* b : buttons) {
            const QMessageBox::ButtonRole role = box->buttonRole(b);
            if (role == QMessageBox::DestructiveRole) {
                name(b, QStringLiteral("record"));
                loses = true;
            }
            if (role == QMessageBox::RejectRole) safe = b;
            if (!go && (role == QMessageBox::AcceptRole || role == QMessageBox::YesRole)) go = b;
        }
        if (go) {
            const QMessageBox::ButtonRole role = box->buttonRole(go);
            if (role == QMessageBox::AcceptRole || role == QMessageBox::YesRole) name(go, QStringLiteral("primary"));
        }
        if (loses && safe && (!go || go == safe)) box->setDefaultButton(qobject_cast<QPushButton*>(safe));
    }
};

// Qt writes "Return" and "Del" beside a menu's commands; on the keyboard the keys are Enter and Delete. And its hint in a
// field for a shortcut is no title.
class KeyNames : public QTranslator {
public:
    using QTranslator::QTranslator;
    QString translate(const char* context, const char* source, const char*, int) const override
    {
        if (qstrcmp(source, "Press shortcut") == 0) return QStringLiteral("Press a Shortcut");
        if (qstrcmp(context, "QShortcut") != 0) return {};
        const std::pair<const char*, const char*> names[] = {{"Return", "Enter"}, {"Del", "Delete"}, {"Ins", "Insert"}, {"PgUp", "Page Up"}, {"PgDown", "Page Down"}};
        for (const auto& [qt, key] : names)
            if (qstrcmp(source, qt) == 0) return QLatin1String(key);
        return {};
    }
    bool isEmpty() const override { return false; }
};

}  // namespace

QString tipLines(const QString& text, int widest)
{
    if (text.size() < 40 || Qt::mightBeRichText(text)) return text;
    const QFont font = tipFont();
    const QFontMetrics fm(font);
    QStringList out;
    bool changed = false;
    for (const QString& line : text.split(QLatin1Char('\n'))) {
        const int whole = fm.horizontalAdvance(line);
        if (whole <= widest) {
            out << line;
            continue;
        }
        changed = true;
        // Lines of about the same length: no last line with a single word.
        const int count = int(std::ceil(whole / double(widest)));
        QStringList even = broken(line, font, qMin(widest, int(whole / double(count) * 1.06) + 24));
        if (even.size() > count) even = broken(line, font, widest);
        out += even;
    }
    return changed ? out.join(QLatin1Char('\n')) : text;
}

void install()
{
    QApplication::setStyle(new Base(QStyleFactory::create(QStringLiteral("Fusion"))));
    static QPointer<Events> events;   // (tests make several applications' worth of windows, but one application)
    if (events) return;
    qApp->installEventFilter(events = new Events(qApp));
    QCoreApplication::installTranslator(new KeyNames(qApp));
}

}  // namespace basestyle
