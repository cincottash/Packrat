// How far something is, in a list: a bar and the percentage beside it, the same on every page. The bars are all one length and
// level with the middle of their numbers; what is under way is in the accent color, what is finished in the ok color, what is
// paused or waits in gray. A cell without a share is drawn as any other state: its sign as an icon, and its words.
#pragma once

#include "DashParts.h"
#include "ListTable.h"
#include "PathCells.h"
#include "Themes.h"

#include <QApplication>
#include <QPainter>
#include <QStyle>

namespace progresscell {

constexpr int kShareRole = Qt::UserRole + 60;   // 0 to 1; not set: no bar
constexpr int kToneRole = Qt::UserRole + 61;    // "accent", "ok", "muted", "warn", "err"
constexpr int kNumberRole = Qt::UserRole + 62;  // "31%"

constexpr int kBar = 64, kThick = 6, kGap = 8, kMargin = 9;   // (kMargin: where the other cells' texts begin)

inline int numberWidth(const QFontMetrics& fm) { return qMax(fm.horizontalAdvance(QStringLiteral("100%")), fm.horizontalAdvance(QStringLiteral("99.9%"))); }
inline int width(const QFontMetrics& fm) { return 2 * kMargin + kBar + kGap + numberWidth(fm); }

inline QColor color(const QPalette& pal, const QString& tone)
{
    const themes::Theme* t = themes::now();
    if (t && !t->c(tone).isEmpty()) return QColor(t->c(tone));
    return tone == QLatin1String("track") ? pal.color(QPalette::Mid) : dash::tone(pal, tone);
}

inline void draw(QPainter* p, const QRect& cell, const QPalette& pal, const QFont& font, bool selected, double share, const QString& tone, const QString& number)
{
    const QFontMetrics fm(font);
    const QRect in = cell.adjusted(kMargin, 0, -kMargin, 0);
    const int room = numberWidth(fm);
    const int bar = qMin(kBar, in.width() - kGap - room);
    share = qBound(0.0, share, 1.0);
    p->save();
    p->setClipRect(cell, Qt::IntersectClip);
    p->setRenderHint(QPainter::Antialiasing);
    const QColor ink = pal.color(selected ? QPalette::HighlightedText : QPalette::Text);
    if (bar >= 16) {                                    // (a column made very narrow has the number only)
        const qreal dpr = p->device()->devicePixelRatioF();
        const auto whole = [dpr](qreal v) { return qRound(v * dpr) / dpr; };   // sharp edges
        // The middle of the digits, not of the line: a line has more room below than above them.
        const qreal baseline = cell.top() + (cell.height() - fm.height()) / 2.0 + fm.ascent();
        const QRectF r(whole(in.left()), whole(baseline - fm.capHeight() / 2.0 - kThick / 2.0), bar, kThick);
        QColor behind = selected ? pal.color(QPalette::HighlightedText) : color(pal, QStringLiteral("track"));
        if (selected) behind.setAlphaF(0.32f);          // a selected row has the accent color itself
        p->setPen(Qt::NoPen);
        p->setBrush(behind);
        p->drawRoundedRect(r, kThick / 2.0, kThick / 2.0);
        if (share > 0) {
            p->setBrush(selected ? pal.color(QPalette::HighlightedText) : color(pal, tone.isEmpty() ? QStringLiteral("accent") : tone));
            p->drawRoundedRect(QRectF(r.left(), r.top(), qMax<qreal>(kThick, whole(r.width() * share)), r.height()), kThick / 2.0, kThick / 2.0);
        }
    }
    p->setFont(font);
    p->setPen(tone == QLatin1String("muted") && !selected ? color(pal, tone) : ink);
    const QRect t(in.left() + (bar >= 16 ? bar + kGap : 0), in.top(), bar >= 16 ? room : in.width(), in.height());
    p->drawText(t, Qt::AlignRight | Qt::AlignVCenter, fm.elidedText(number, Qt::ElideRight, t.width()));
    p->restore();
}

// The delegate of a column that shows it (over the hover tint, as the other columns).
class Delegate : public pathcells::StateCell {
public:
    using StateCell::StateCell;
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        const QSize s = StateCell::sizeHint(o, i);
        return i.data(kShareRole).isValid() ? QSize(width(o.fontMetrics), s.height()) : s;
    }

protected:
    void paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        const QVariant share = i.data(kShareRole);
        if (!share.isValid()) {
            StateCell::paintCell(p, o, i);
            return;
        }
        // The row's background only: the base class would write the words too, under the bar.
        QStyleOptionViewItem opt = o;
        initStyleOption(&opt, i);
        opt.text.clear();
        const QWidget* w = opt.widget;
        (w ? w->style() : QApplication::style())->drawPrimitive(QStyle::PE_PanelItemViewItem, &opt, p, w);
        draw(p, o.rect, o.palette, o.font, false, share.toDouble(), i.data(kToneRole).toString(), i.data(kNumberRole).toString());
    }
};

}  // namespace progresscell
