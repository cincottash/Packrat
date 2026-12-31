// How the lists of the Tailscale and the Docker page look: a row has two lines, a name with its labels, a dot that shows
// a state and three dots that open the row's menu. And their search field and Show box.
#pragma once

#include "PageTable.h"
#include "Settings.h"
#include "Themes.h"

#include <QCursor>
#include <QPainter>

namespace pagetable {

class RowFilter : public QSortFilterProxyModel {
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;

    // text: every word of it is in the row's kTextRole. show: "all", a state of kStateRole, or "!state" for those without.
    void look(const QString& text, const QString& show)
    {
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
        beginFilterChange();
#endif
        m_text = text;
        m_show = show;
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
        endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
        invalidateFilter();
#endif
    }

protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override
    {
        const QModelIndex i = sourceModel()->index(row, 0, parent);
        if (m_show != QLatin1String("all")) {
            const QStringList state = i.data(kStateRole).toStringList();
            const bool without = m_show.startsWith(QLatin1Char('!'));
            if (state.contains(without ? m_show.mid(1) : m_show) == without) return false;
        }
        const QString all = i.data(kTextRole).toString();
        for (const QString& word : m_text.split(QLatin1Char(' '), Qt::SkipEmptyParts))
            if (!all.contains(word, Qt::CaseInsensitive)) return false;
        return true;
    }

private:
    QString m_text, m_show = QStringLiteral("all");
};

class RowDelegate : public HoverDelegate {
public:
    // What a column shows: plain text; a name with labels (kMoreRole: "tone|text" each) and a second line (kUnderRole);
    // two lines (kMoreRole: the second); a state with its dot (kMoreRole: ok, warn, err, idle) and maybe a second line
    // (kUnderRole: since when); the three dots; a state in its colored pill (kMoreRole: likewise); a button with the cell's
    // text (the page acts when the cell is clicked).
    enum Kind { Text, Name, TwoLines, State, Menu, Pill, Button };
    static constexpr int kRowHeight = 48;

    RowDelegate(ListTable* t, const Settings& s, const QList<Kind>& kinds) : HoverDelegate(t), m_s(s), m_kinds(kinds) {}

    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        QSize z = HoverDelegate::sizeHint(o, i);
        const QFontMetrics fm(o.font), small(smaller(o.font));
        switch (m_kinds.value(i.column())) {
        case TwoLines: z.setWidth(qMax(fm.horizontalAdvance(i.data().toString()), small.horizontalAdvance(i.data(kMoreRole).toString())) + 24); break;
        case State: z.setWidth(qMax(fm.horizontalAdvance(i.data().toString()), small.horizontalAdvance(i.data(kUnderRole).toString())) + 40); break;
        case Menu: z.setWidth(44); break;
        case Pill: z.setWidth(small.horizontalAdvance(i.data().toString()) + 40); break;
        case Button: z.setWidth(fm.horizontalAdvance(i.data().toString()) + 46); break;
        default: break;
        }
        return z;
    }
    // Where the button of a cell is, in the list's viewport.
    static QRect buttonRect(const QRect& cell, const QFontMetrics& fm, const QString& text)
    {
        const int w = qMin(fm.horizontalAdvance(text) + 28, cell.width() - 8), h = qMin(fm.height() + 12, cell.height() - 6);
        return QRect(cell.left() + 6, cell.top() + (cell.height() - h) / 2, w, h);
    }

protected:
    void paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        QStyleOptionViewItem opt(o);
        initStyleOption(&opt, i);
        const QString text = i.data().toString();
        opt.text.clear();
        o.widget->style()->drawControl(QStyle::CE_ItemViewItem, &opt, p, o.widget);
        const themes::Theme& t = themes::now() ? *themes::now() : themes::forChoice(m_s.theme);   // (the one pointed at, in a preview)
        const bool chosen = o.state & QStyle::State_Selected;
        const QColor ink = o.palette.color(chosen ? QPalette::HighlightedText : QPalette::Text);
        const QColor faint = onChosen(QColor(t.c(QStringLiteral("muted"))), chosen);
        const QRect r = o.rect.adjusted(10, 0, -8, 0);
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        p->setPen(ink);
        switch (m_kinds.value(i.column())) {
        case Name: {
            QFont bold(o.font);
            bold.setWeight(QFont::DemiBold);
            const QString under = i.data(kUnderRole).toString();
            const QFontMetrics fm(bold), sm(smaller(o.font));
            QRect line = r;
            if (!under.isEmpty()) {
                line = QRect(r.left(), r.top() + (r.height() - fm.height() - sm.height()) / 2, r.width(), fm.height());
                p->setFont(smaller(o.font));
                p->setPen(faint);
                p->drawText(QRect(r.left(), line.bottom() + 1, r.width(), sm.height()), Qt::AlignVCenter | Qt::AlignLeft, sm.elidedText(under, o.widget->property("sentence").toBool() ? Qt::ElideRight : Qt::ElideMiddle, r.width()));   // (a path is cut in its middle)
                p->setPen(ink);
            }
            p->setFont(bold);
            const int width = qMin(fm.horizontalAdvance(text) + 2, line.width());
            p->drawText(line, Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(text, Qt::ElideRight, line.width()));
            labels(p, t, sm, smaller(o.font), QRect(line.left() + width + 8, line.top(), line.width() - width - 8, line.height()), i.data(kMoreRole).toStringList(), faint,
                   QColor());
            break;
        }
        case TwoLines: {
            const QFontMetrics fm(o.font);
            const QFont small = smaller(o.font);
            const QFontMetrics sm(small);
            const QString second = i.data(kMoreRole).toString();
            if (text.isEmpty() || second.isEmpty()) {
                p->drawText(r, Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(text.isEmpty() ? second : text, Qt::ElideRight, r.width()));
                break;
            }
            const int top = r.top() + (r.height() - fm.height() - sm.height()) / 2;
            p->drawText(QRect(r.left(), top, r.width(), fm.height()), Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(text, Qt::ElideRight, r.width()));
            p->setFont(small);
            p->setPen(faint);
            p->drawText(QRect(r.left(), top + fm.height(), r.width(), sm.height()), Qt::AlignVCenter | Qt::AlignLeft, sm.elidedText(second, Qt::ElideRight, r.width()));
            break;
        }
        case State: {
            const QString tone = i.data(kMoreRole).toString(), under = i.data(kUnderRole).toString();
            const bool lit = !tone.isEmpty() && tone != QLatin1String("idle");
            const QFontMetrics sm(smaller(o.font));
            QRect line = r.adjusted(16, 0, 0, 0);
            if (!under.isEmpty()) {
                line = QRect(line.left(), r.top() + (r.height() - o.fontMetrics.height() - sm.height()) / 2, line.width(), o.fontMetrics.height());
                p->setFont(smaller(o.font));
                p->setPen(faint);
                p->drawText(QRect(line.left(), line.bottom() + 1, line.width(), sm.height()), Qt::AlignVCenter | Qt::AlignLeft, sm.elidedText(under, Qt::ElideRight, line.width()));
                p->setFont(o.font);
            }
            p->setPen(Qt::NoPen);
            p->setBrush(lit ? themes::mark(t, tone) : faint);
            p->drawEllipse(QPointF(r.left() + 4, line.center().y() + (under.isEmpty() ? 0.5 : 1.5)), 4, 4);
            p->setPen(ink);
            p->drawText(line, Qt::AlignVCenter | Qt::AlignLeft, o.fontMetrics.elidedText(text, Qt::ElideRight, line.width()));
            break;
        }
        case Menu: {
            const QPointF c = QRectF(o.rect).center();
            p->setPen(Qt::NoPen);
            p->setBrush(ink);
            if (i.row() == m_table->hoverRow()) {
                p->setBrush(QColor(t.c(QStringLiteral("track"))));
                p->drawRoundedRect(QRectF(c.x() - 15, c.y() - 11, 30, 22), 6, 6);
                p->setBrush(QColor(t.c(QStringLiteral("text"))));
            }
            for (int d = -1; d <= 1; ++d) p->drawEllipse(QPointF(c.x() + d * 6, c.y()), 1.7, 1.7);
            break;
        }
        case Pill: {
            const QString tone = i.data(kMoreRole).toString();
            labels(p, t, QFontMetrics(smaller(o.font)), smaller(o.font), r, {(tone.isEmpty() ? QStringLiteral("idle") : tone) + QLatin1Char('|') + text}, faint, QColor());
            break;
        }
        case Button: {
            if (text.isEmpty()) break;
            const QRect b = buttonRect(o.rect, o.fontMetrics, text);
            const bool over = b.contains(m_table->viewport()->mapFromGlobal(QCursor::pos())) && i.row() == m_table->hoverRow();
            p->setPen(QPen(QColor(t.c(over ? QStringLiteral("accent") : QStringLiteral("border"))), 1));
            p->setBrush(QColor(t.c(QStringLiteral("card"))));
            p->drawRoundedRect(QRectF(b).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
            p->setPen(QColor(t.c(QStringLiteral("text"))));
            p->drawText(b, Qt::AlignCenter, o.fontMetrics.elidedText(text, Qt::ElideRight, b.width() - 8));
            break;
        }
        case Text: p->drawText(r, Qt::AlignVCenter | Qt::AlignLeft, o.fontMetrics.elidedText(text, Qt::ElideRight, r.width()));
        }
        p->restore();
    }

private:
    static QFont smaller(QFont f)
    {
        f.setPointSizeF(f.pointSizeF() > 0 ? f.pointSizeF() * 0.88 : 9);
        return f;
    }
    static void labels(QPainter* p, const themes::Theme& t, const QFontMetrics& sm, const QFont& small, const QRect& room, const QStringList& all, const QColor& faint,
                       const QColor& row)      // row: the selected row's own color
    {
        p->setFont(small);
        int x = room.left();
        for (const QString& one : all) {
            const QString tone = one.section(QLatin1Char('|'), 0, 0), label = one.section(QLatin1Char('|'), 1);
            int w = sm.horizontalAdvance(label) + 16;
            QString shown = label;
            if (x + w > room.right() && room.right() - x >= 56) {             // a part of it, rather than nothing but dots
                w = room.right() - x;
                shown = sm.elidedText(label, Qt::ElideRight, w - 14);
            }
            if (x + w > room.right()) {                                       // no room for it: the tooltip has them all
                p->setPen(faint);
                if (x + 12 < room.right()) p->drawText(QRect(x, room.top(), room.right() - x, room.height()), Qt::AlignVCenter | Qt::AlignLeft, QStringLiteral("…"));
                break;
            }
            const bool info = tone == QLatin1String("info"), idle = tone == QLatin1String("idle");
            const QRect box(x, room.center().y() - sm.height() / 2 - 1, w, sm.height() + 4);
            p->setPen(Qt::NoPen);
            p->setBrush(info && row.isValid() ? faint : QColor(info ? t.c(QStringLiteral("accent")) : idle ? t.c(QStringLiteral("track")) : t.c(tone + QStringLiteral("_bg"))));
            p->drawRoundedRect(box, box.height() / 2.0, box.height() / 2.0);
            p->setPen(info && row.isValid() ? row : QColor(info ? t.c(QStringLiteral("accent_text")) : idle ? t.c(QStringLiteral("muted")) : t.c(tone)));
            p->drawText(box, Qt::AlignCenter, shown);
            x += w + 6;
        }
    }

    const Settings& m_s;
    QList<Kind> m_kinds;
};

}  // namespace pagetable
