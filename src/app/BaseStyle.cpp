#include "BaseStyle.h"

#include "FileIcons.h"
#include "Themes.h"

#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QCursor>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFontMetrics>
#include <QHeaderView>
#include <QHelpEvent>
#include <QInputDialog>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QProxyStyle>
#include <QPushButton>
#include <QScreen>
#include <QStyleFactory>
#include <QTabBar>
#include <QTextLayout>
#include <QTimer>
#include <QToolTip>
#include <QTranslator>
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
            return false;
        case QEvent::Hide:
            if (qobject_cast<QMenu*>(w)) QTimer::singleShot(0, this, &Events::letGo);
            return false;
        default: return false;
        }
    }

private:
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
        } else if (auto* menu = qobject_cast<QMenu*>(widget)) {
            once(menu, [menu] {
                if (!menu->isVisible()) {                  // round corners: what is outside of them is see-through
                    menu->setWindowFlags(menu->windowFlags() | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
                    menu->setAttribute(Qt::WA_TranslucentBackground);
                }
                QObject::connect(menu, &QMenu::aboutToShow, menu, [menu] { placeIcons(menu); });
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
        if (what == PE_FrameFocusRect) {                   // Fusion: a dull box behind the letters, like marked text
            if (!(option->state & State_KeyboardFocusChange) || !widget) return;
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
        return QProxyStyle::pixelMetric(metric, option, widget);
    }
    int styleHint(StyleHint hint, const QStyleOption* option, const QWidget* widget, QStyleHintReturn* ret) const override
    {
        if (hint == QStyle::SH_UnderlineShortcut) return 0;   // Fusion underlines every shortcut letter all the time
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

// Qt writes "Return" and "Del" beside a menu's commands; on the keyboard the keys are Enter and Delete.
class KeyNames : public QTranslator {
public:
    using QTranslator::QTranslator;
    QString translate(const char* context, const char* source, const char*, int) const override
    {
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
