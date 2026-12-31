// What the Network and the Tailscale page's lists have in common: a ListTable over a plain model, cells that know what
// they sort by, filling a list again without losing what's selected in it, and the text of an empty one.
#pragma once

#include "DashParts.h"
#include "ListTable.h"
#include "Themes.h"

#include <QEvent>
#include <QHostAddress>
#include <QLabel>
#include <QPainter>
#include <QSortFilterProxyModel>
#include <QStandardItemModel>

#include <algorithm>

namespace pagetable {

constexpr int kSortRole = Qt::UserRole + 1;   // what a list sorts by (addresses by their numbers, dates by date)
constexpr int kIdRole = Qt::UserRole + 2;     // the first cell: which thing the row is
constexpr int kMoreRole = Qt::UserRole + 3;   // what a cell's own delegate draws besides the text
constexpr int kStateRole = Qt::UserRole + 4;  // the first cell, for the Show box: "online", "attention"
constexpr int kTextRole = Qt::UserRole + 5;   // ... and all it can be found by
constexpr int kUnderRole = Qt::UserRole + 6;  // the first cell's second line
constexpr int kToneRole = Qt::UserRole + 7;   // a status: the color of the dot before it ("ok", "warn", "muted"...; dash::tone)

inline QLabel* note(const QString& text)
{
    auto* l = new QLabel(text);
    l->setObjectName(QStringLiteral("muted"));
    l->setWordWrap(true);
    return l;
}

// A list of the page: its model holds the rows in the order they came; the list shows them sorted by the heading
// clicked. Every heading's text sits left, as its values do. sort: the page's own, with a filter in it.
inline ListTable* table(QObject* owner, const QStringList& headers, QStandardItemModel** model, QSortFilterProxyModel* sort = nullptr)
{
    auto* m = new QStandardItemModel(0, int(headers.size()), owner);
    m->setHorizontalHeaderLabels(headers);
    for (int c = 0; c < headers.size(); ++c) m->setHeaderData(c, Qt::Horizontal, int(Qt::AlignLeft | Qt::AlignVCenter), Qt::TextAlignmentRole);
    if (!sort) sort = new QSortFilterProxyModel(owner);
    sort->setSourceModel(m);
    sort->setSortRole(kSortRole);
    auto* t = new ListTable;
    t->setModel(sort);
    t->setMinimumHeight(120);
    *model = m;
    return t;
}

inline QStandardItem* cell(const QString& text, const QVariant& sortKey = {})
{
    auto* it = new QStandardItem(text);
    it->setData(sortKey.isValid() ? sortKey : QVariant(text.toLower()), kSortRole);
    return it;
}

// An address sorts by its numbers (10.0.0.9 before 10.0.0.10); anything else after them, by its text.
inline QVariant addressKey(const QString& ip)
{
    const QHostAddress a(ip);
    bool ok = false;
    const quint32 v4 = a.toIPv4Address(&ok);
    return ok ? QStringLiteral("0%1").arg(v4, 10, 10, QLatin1Char('0')) : QStringLiteral("1") + ip.toLower();
}

inline void setEmpty(QLabel* label, QAbstractItemView* view, const QString& text, bool empty)
{
    label->setText(empty ? text : QString());
    label->setVisible(empty);
    label->setGeometry(view->viewport()->rect().adjusted(20, 10, -20, -10));
}

// A status with a dot in its color before it (kToneRole).
class DotDelegate : public HoverDelegate {
public:
    using HoverDelegate::HoverDelegate;

protected:
    void initStyleOption(QStyleOptionViewItem* o, const QModelIndex& i) const override
    {
        HoverDelegate::initStyleOption(o, i);
        const QString tone = i.data(kToneRole).toString();
        if (tone.isEmpty()) return;
        const QWidget* w = m_table->window();
        const qreal dpr = w->devicePixelRatioF();
        QPixmap dot((QSizeF(9, 9) * dpr).toSize());
        dot.setDevicePixelRatio(dpr);
        dot.fill(Qt::transparent);
        QPainter p(&dot);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(dash::dot(w->palette(), tone));
        p.drawEllipse(QRectF(1, 1, 7, 7));
        p.end();
        o->features |= QStyleOptionViewItem::HasDecoration;
        o->icon = QIcon(dot);
        o->icon.addPixmap(dot, QIcon::Selected);          // a chosen row doesn't tint it
        o->decorationSize = QSize(9, 9);
    }
};

// The empty list's text, which stays in the middle of the list by itself.
class EmptyText : public QLabel {
public:
    explicit EmptyText(QAbstractItemView* view) : QLabel(view->viewport()), m_view(view)
    {
        setObjectName(QStringLiteral("emptyText"));
        setAlignment(Qt::AlignCenter);
        setWordWrap(true);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        view->viewport()->installEventFilter(this);
        hide();
    }
    void show(const QString& text, bool empty) { setEmpty(this, m_view, text, empty); }

protected:
    // "Title\nWhat to do": the title stands out, as in a page's own notice (Notice.h); a sentence alone is quiet.
    void paintEvent(QPaintEvent* e) override
    {
        const QString title = text().section(QLatin1Char('\n'), 0, 0), more = text().section(QLatin1Char('\n'), 1).trimmed();
        if (more.isEmpty()) return QLabel::paintEvent(e);
        QFont bold = font(), small = font();
        bold.setWeight(QFont::DemiBold);
        small.setPointSizeF(qMax(8.0, font().pointSizeF() - 1));
        constexpr int kWords = Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap;
        const QRect all = contentsRect();
        const int most = qMin(all.width(), 560);
        const QRect in(all.left() + (all.width() - most) / 2, all.top(), most, all.height());
        const int first = QFontMetrics(bold).boundingRect(QRect(0, 0, most, 1000), kWords, title).height();
        const int rest = QFontMetrics(small).boundingRect(QRect(0, 0, most, 1000), kWords, more).height();
        const int gap = first + 6 + rest <= in.height() ? 6 : 0;
        const int top = in.top() + qMax(0, (in.height() - first - gap - rest) / 2);
        QPainter p(this);
        const themes::Theme* t = themes::now();
        p.setFont(bold);
        p.setPen(t ? QColor(t->c(QStringLiteral("text"))) : palette().color(QPalette::WindowText));
        p.drawText(QRect(in.left(), top, most, first), kWords, title);
        p.setFont(small);
        p.setPen(t ? QColor(t->c(QStringLiteral("muted"))) : palette().color(QPalette::PlaceholderText));
        p.drawText(QRect(in.left(), top + first + gap, most, rest), kWords, more);
    }
    bool eventFilter(QObject* o, QEvent* e) override
    {
        if (e->type() == QEvent::Resize && o == parent()) setGeometry(m_view->viewport()->rect().adjusted(20, 10, -20, -10));
        return QLabel::eventFilter(o, e);
    }

private:
    QAbstractItemView* m_view;
};

// The rows' ids (kIdRole of the first cell) that are selected, in the list's order.
inline QStringList selectedIds(const ListTable* t)
{
    QStringList ids;
    QModelIndexList rows = t->selectionModel()->selectedRows();
    std::sort(rows.begin(), rows.end(), [](const QModelIndex& a, const QModelIndex& b) { return a.row() < b.row(); });
    for (const QModelIndex& i : std::as_const(rows)) ids << i.data(kIdRole).toString();
    return ids;
}

inline void selectId(ListTable* t, const QString& id, bool add = false)
{
    for (int r = 0; r < t->model()->rowCount(); ++r) {
        const QModelIndex i = t->model()->index(r, 0);
        if (i.data(kIdRole).toString() != id) continue;
        t->selectionModel()->select(i, (add ? QItemSelectionModel::Select : QItemSelectionModel::ClearAndSelect) | QItemSelectionModel::Rows);
        if (!add) t->selectionModel()->setCurrentIndex(i, QItemSelectionModel::NoUpdate);
        return;
    }
}

// New values for a list that's looked at: with the same rows only the changed cells change, so nothing moves or flickers;
// otherwise the rows are made anew and those selected before are selected again.
inline void refill(ListTable* t, QStandardItemModel* m, const QList<QList<QStandardItem*>>& rows)
{
    bool same = m->rowCount() == rows.size();
    for (int r = 0; same && r < rows.size(); ++r) same = m->item(r, 0)->data(kIdRole) == rows.at(r).at(0)->data(kIdRole);
    if (same) {
        for (int r = 0; r < rows.size(); ++r)
            for (int c = 0; c < rows.at(r).size(); ++c) {
                QStandardItem *now = m->item(r, c), *want = rows.at(r).at(c);
                for (const int role : {int(Qt::DisplayRole), int(Qt::ToolTipRole), kSortRole, kMoreRole, kStateRole, kTextRole, kUnderRole, kToneRole})
                    if (now->data(role) != want->data(role)) now->setData(want->data(role), role);
                delete want;
            }
        return;
    }
    const QStringList chosen = selectedIds(t);
    m->setRowCount(0);
    for (const QList<QStandardItem*>& row : rows) m->appendRow(row);
    t->resortNow();
    for (int i = 0; i < chosen.size(); ++i) selectId(t, chosen.at(i), i > 0);
}

}  // namespace pagetable
