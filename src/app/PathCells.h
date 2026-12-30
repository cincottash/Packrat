// How Staging's and Transfer's lists draw a file and a state:
// - PathCell: the file's name first, so that the names stand one under the other and are what a narrow column shows; behind
//   it the folder it is in, in a quiet color and as far as there is room. (The tooltip has the whole path.)
// - StateCell: a state's sign as a line icon, all of one weight, and its words, both in the state's own color.
#pragma once

#include "DashParts.h"
#include "FileIcons.h"
#include "ListTable.h"

#include <QPainter>

namespace pathcells {

constexpr int kIconRole = Qt::UserRole + 40;   // StateCell: the icon's name; PathCell: a small one behind the text
constexpr int kSign = 15;                      // px

// Where a cell's text goes, and the cell without it (its background, its check box).
inline QRect textRect(QPainter* p, const QStyleOptionViewItem& full, const QWidget* w)
{
    const QStyle* st = w->style();
    const int margin = st->pixelMetric(QStyle::PM_FocusFrameHMargin, &full, w) + 1;
    QRect r = st->subElementRect(QStyle::SE_ItemViewItemText, &full, w);
    r = QRect(r.left() + margin, full.rect.top(), full.rect.right() - 8 - r.left() - margin, full.rect.height());
    QStyleOptionViewItem bare(full);
    bare.text.clear();
    st->drawControl(QStyle::CE_ItemViewItem, &bare, p, w);
    return r;
}
inline QColor ink(const QStyleOptionViewItem& o)
{
    return o.palette.color(o.state & QStyle::State_Selected ? QPalette::HighlightedText : QPalette::Text);
}
// Selected rows have a strong color of their own: what is quiet there is the same ink, thinner.
inline QColor quiet(const QStyleOptionViewItem& o, const QWidget* w)
{
    if (!(o.state & QStyle::State_Selected)) return dash::tone(w->palette(), QStringLiteral("muted"));
    QColor c = o.palette.color(QPalette::HighlightedText);
    c.setAlphaF(0.72);
    return c;
}

class PathCell : public HoverDelegate {
public:
    using HoverDelegate::HoverDelegate;

    static QString nameOf(const QString& path) { return path.mid(qMax(path.lastIndexOf(QLatin1Char('/')), path.lastIndexOf(QLatin1Char('\\'))) + 1); }
    // As wide as the name: the folder takes what is left over.
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        QSize z = HoverDelegate::sizeHint(o, i);
        const QString path = i.data().toString();
        const QFontMetrics fm(o.font);
        z.rwidth() += fm.horizontalAdvance(nameOf(path)) - fm.horizontalAdvance(path) + 8 + (i.data(kIconRole).toString().isEmpty() ? 0 : kSign + 6);
        return z;
    }

protected:
    void paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        QStyleOptionViewItem full(o);
        initStyleOption(&full, i);
        const QRect r = textRect(p, full, o.widget);
        const QString name = nameOf(full.text), folder = full.text.left(qMax<qsizetype>(0, full.text.size() - name.size() - 1)), sign = i.data(kIconRole).toString();
        const QFontMetrics fm(full.font);
        const int after = sign.isEmpty() ? 0 : kSign + 6;
        const int wide = qMin(fm.horizontalAdvance(name) + 1, r.width() - after);
        p->save();
        p->setFont(full.font);
        p->setPen(ink(full));
        p->drawText(QRect(r.left(), r.top(), wide, r.height()), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(name, Qt::ElideMiddle, wide));
        const QColor soft = quiet(full, o.widget);
        if (!sign.isEmpty()) icons::paint(p, sign, QRectF(r.left() + wide + 6, r.center().y() - 6, 13, 13), soft);
        const int left = r.left() + wide + after + 10, room = r.right() - left;
        if (!folder.isEmpty() && room > 44) {
            p->setPen(soft);
            p->drawText(QRect(left, r.top(), room, r.height()), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(folder, Qt::ElideRight, room));
        }
        p->restore();
    }
};

class StateCell : public HoverDelegate {
public:
    using HoverDelegate::HoverDelegate;

    // "✓ Sent": the sign is drawn, the words follow it.
    static QString words(const QString& text)
    {
        return text.size() > 2 && text.at(1) == QLatin1Char(' ') && !text.at(0).isLetterOrNumber() ? text.mid(2) : text;
    }
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        QSize z = HoverDelegate::sizeHint(o, i);
        z.setWidth(QFontMetrics(o.font).horizontalAdvance(words(i.data().toString())) + kSign + 26);
        return z;
    }

protected:
    void paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        QStyleOptionViewItem full(o);
        initStyleOption(&full, i);
        const QString text = words(full.text);
        QRect r = textRect(p, full, o.widget);
        const QFontMetrics fm(full.font);
        const QColor c = ink(full);
        p->save();
        icons::paint(p, i.data(kIconRole).toString(), QRectF(r.left() - 1, r.center().y() - kSign / 2.0 + 0.5, kSign, kSign), c);
        r.setLeft(r.left() + kSign + 5);
        p->setFont(full.font);
        p->setPen(c);
        p->drawText(r, Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(text, Qt::ElideRight, r.width()));
        p->restore();
    }
};

}  // namespace pathcells
