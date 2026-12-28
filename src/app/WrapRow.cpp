#include "WrapRow.h"

#include <QLineEdit>
#include <QWidget>

WrapRow::WrapRow(int spacing)
{
    setContentsMargins(0, 0, 0, 0);
    setSpacing(spacing);
}

WrapRow::~WrapRow() { qDeleteAll(m_items); }

bool WrapRow::grows(const QLayoutItem* item)
{
    return item->expandingDirections().testFlag(Qt::Horizontal) && item->maximumSize().width() > item->minimumSize().width();
}

int WrapRow::least(const QLayoutItem* item)
{
    if (!grows(item)) return qMax(item->minimumSize().width(), qMin(item->sizeHint().width(), item->maximumSize().width()));
    int w = item->minimumSize().width();
    if (auto* field = qobject_cast<QLineEdit*>(const_cast<QLayoutItem*>(item)->widget())) {
        field->ensurePolished();   // the theme's font
        w = qMax(w, field->fontMetrics().horizontalAdvance(field->placeholderText()) + 30);
    }
    return w;
}

QList<WrapRow::Line> WrapRow::lines(int width) const
{
    QList<Line> all;
    for (QLayoutItem* item : m_items) {
        if (item->isEmpty()) continue;   // hidden
        const int w = least(item);
        if (all.isEmpty() || all.last().least + spacing() + w > width) {
            all << Line{{item}, w, item->sizeHint().height()};
            continue;
        }
        Line& line = all.last();
        line.items << item;
        line.least += spacing() + w;
        line.height = qMax(line.height, item->sizeHint().height());
    }
    return all;
}

int WrapRow::heightForWidth(int width) const
{
    int h = 0;
    const QList<Line> all = lines(width);
    for (const Line& line : all) h += line.height + (h > 0 ? spacing() : 0);
    return h;
}

QSize WrapRow::minimumSize() const
{
    QSize s;
    for (const QLayoutItem* item : m_items)
        if (!item->isEmpty()) s = s.expandedTo(QSize(least(item), item->sizeHint().height()));
    return s;
}

QSize WrapRow::sizeHint() const
{
    QSize s;
    for (const QLayoutItem* item : m_items) {
        if (item->isEmpty()) continue;
        s.setWidth(s.width() + (s.width() > 0 ? spacing() : 0) + qMax(least(item), qMin(item->sizeHint().width(), item->maximumSize().width())));
        s.setHeight(qMax(s.height(), item->sizeHint().height()));
    }
    return s;
}

void WrapRow::setGeometry(const QRect& r)
{
    QLayout::setGeometry(r);
    const QList<Line> all = lines(r.width());
    int y = r.y();
    for (const Line& line : all) {
        int growing = 0;
        for (const QLayoutItem* item : line.items) growing += grows(item);
        int spare = qMax(0, r.width() - line.least);
        int x = r.x();
        for (QLayoutItem* item : line.items) {
            int w = qMin(least(item), r.width());
            if (growing > 0 && grows(item)) {
                const int share = spare / growing--;   // of what's left each time: the last one leaves no gap
                w += share;
                spare -= share;
            }
            const int h = qMin(item->sizeHint().height(), line.height);
            item->setGeometry(QRect(x, y + (line.height - h) / 2, w, h));
            x += w + spacing();
        }
        y += line.height + spacing();
    }
}
