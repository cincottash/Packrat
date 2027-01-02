// How Staging's and Transfer's lists draw a file and a state:
// - PathCell: the file's name first, so that the names stand one under the other and are what a narrow column shows; behind
//   it the folder it is in, in a quiet color and as far as there is room. (The tooltip has the whole path.)
// - StateCell: a state's sign as a line icon, all of one weight, and its words, both in the state's own color.
#pragma once

#include "DashParts.h"
#include "FileIcons.h"
#include "ListTable.h"

#include <QLabel>
#include <QPainter>
#include <QRegularExpression>

namespace pathcells {

constexpr int kIconRole = Qt::UserRole + 40;   // StateCell: the icon's name; PathCell: a small one behind the text
constexpr int kSign = 15;                      // px
constexpr int kFolderLeast = 72;               // px: in less room a folder behind a name is only a few letters, and left out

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
// What is quiet is the same ink in a chosen row, thinner: the muted color is hard to read on the row's own.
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
    // A name in less room than it needs. Its middle goes, but never what tells the episodes of a show apart:
    // "Bonanza.S01E11…mkv", not "Bonanza.S....x264.mkv" five times.
    static QString shortened(const QFontMetrics& fm, const QString& name, int width)
    {
        if (fm.horizontalAdvance(name) <= width) return name;
        static const QString dots = QStringLiteral("…");
        static const QRegularExpression loose(QStringLiteral("[\\s._-]*…[\\s._-]*"));
        const auto tidy = [](QString s) { return s.replace(loose, dots); };
        const QString plain = tidy(fm.elidedText(name, Qt::ElideMiddle, width));
        static const QRegularExpression number(QStringLiteral("(?<![A-Za-z0-9])(S\\d{1,2}[ ._-]?E\\d{1,3}(-?E\\d{1,3})?|\\d{1,2}x\\d{2,3})(?![0-9])"), QRegularExpression::CaseInsensitiveOption);
        const auto m = number.match(name);
        if (!m.hasMatch() || plain.contains(m.captured())) return plain;
        const auto fits = [&](const QString& s) { return fm.horizontalAdvance(s) <= width; };
        const QString mark = m.captured(), rest = name.mid(m.capturedEnd()), ending = name.mid(qMax<qsizetype>(m.capturedEnd(), name.lastIndexOf(QLatin1Char('.')) + 1));
        for (const QString& tail : {rest.size() > ending.size() + 1 ? dots + ending : rest, rest.isEmpty() ? QString() : dots}) {
            // As much of the beginning as there is room for: all of it, or cut before the number.
            if (const QString whole = name.left(m.capturedEnd()) + tail; fits(whole)) return whole;
            for (qsizetype n = m.capturedStart(); n >= 3; --n)
                if (const QString s = tidy(name.left(n) + dots + mark + tail); fits(s)) return s;
        }
        return plain;
    }

    // As wide as the name: the folder takes what is left over.
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        QSize z = HoverDelegate::sizeHint(o, i);
        const QString path = i.data().toString();
        const QFontMetrics fm(o.font);
        z.rwidth() += fm.horizontalAdvance(nameOf(path)) - fm.horizontalAdvance(path) + 20 + (i.data(kIconRole).toString().isEmpty() ? 0 : kSign + 6);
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
        p->drawText(QRect(r.left(), r.top(), wide, r.height()), Qt::AlignLeft | Qt::AlignVCenter, shortened(fm, name, wide));
        const QColor soft = quiet(full, o.widget);
        if (!sign.isEmpty()) icons::paint(p, sign, QRectF(r.left() + wide + 6, r.center().y() - 6, 13, 13), soft);
        const int left = r.left() + wide + after + 10, room = r.right() - left;
        if (!folder.isEmpty() && room >= qMin(kFolderLeast, fm.horizontalAdvance(folder))) {
            p->setPen(soft);
            p->drawText(QRect(left, r.top(), room, r.height()), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(folder, Qt::ElideRight, room));
        }
        p->restore();
    }
};

// The sign a state begins with ("✓ Sent"), by the name of its icon; empty: it has none. "dot" is a filled circle.
inline QString signOf(const QString& text)
{
    if (text.size() < 3 || text.at(1) != QLatin1Char(' ')) return {};
    switch (text.at(0).unicode()) {
    case 0x2713: return QStringLiteral("check");
    case 0x2715: return QStringLiteral("close");
    case 0x2013: return QStringLiteral("minus");
    case 0x25CF: return QStringLiteral("dot");
    case '!': return QStringLiteral("alert");
    default: return {};
    }
}
inline void paintSign(QPainter* p, const QString& sign, const QRectF& r, const QColor& c)
{
    if (sign != QLatin1String("dot")) return icons::paint(p, sign, r, c);
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    p->setPen(Qt::NoPen);
    p->setBrush(c);
    p->drawEllipse(r.center(), r.width() * 0.23, r.width() * 0.23);
    p->restore();
}

// A line of words with a sign drawn before it, in the line's own color. Where the words wrap, they stay beside the sign.
class SignLabel : public QLabel {
public:
    explicit SignLabel(QWidget* parent = nullptr) : QLabel(parent) {}
    // gap: from the sign to the words; before: what is left free on the left
    void setSign(const QString& icon, const QColor& color = {}, int before = 0, int gap = 7)
    {
        m_sign = icon;
        m_color = color;
        m_before = before;
        const QMargins m = contentsMargins();
        setContentsMargins(before + kSign + gap, m.top(), m.right(), m.bottom());
        update();
    }
    QString sign() const { return m_sign; }

protected:
    void paintEvent(QPaintEvent* e) override
    {
        QLabel::paintEvent(e);
        if (m_sign.isEmpty()) return;
        QPainter p(this);
        const int line = fontMetrics().height(), top = (alignment() & Qt::AlignTop) || heightForWidth(width()) > line * 3 / 2 ? contentsMargins().top() : (height() - line) / 2;
        paintSign(&p, m_sign, QRectF(m_before, top + (line - kSign) / 2.0 + 0.5, kSign, kSign), m_color.isValid() ? m_color : palette().color(foregroundRole()));
    }

private:
    QString m_sign;
    QColor m_color;
    int m_before = 0;
};

class StateCell : public HoverDelegate {
public:
    using HoverDelegate::HoverDelegate;
    static QString signIn(const QModelIndex& i)
    {
        const QString own = i.data(kIconRole).toString();
        return own.isEmpty() ? signOf(i.data().toString()) : own;
    }

    // "✓ Sent": the sign is drawn, the words follow it.
    static QString words(const QString& text)
    {
        return text.size() > 2 && text.at(1) == QLatin1Char(' ') && !text.at(0).isLetterOrNumber() ? text.mid(2) : text;
    }
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        QSize z = HoverDelegate::sizeHint(o, i);
        if (signIn(i).isEmpty()) return z;
        z.setWidth(QFontMetrics(o.font).horizontalAdvance(words(i.data().toString())) + kSign + 26);
        return z;
    }

protected:
    void paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        const QString sign = signIn(i);
        if (sign.isEmpty()) return HoverDelegate::paintCell(p, o, i);
        QStyleOptionViewItem full(o);
        initStyleOption(&full, i);
        const QString text = words(full.text);
        QRect r = textRect(p, full, o.widget);
        const QFontMetrics fm(full.font);
        const QColor c = ink(full);
        p->save();
        paintSign(p, sign, QRectF(r.left() - 1, r.center().y() - kSign / 2.0 + 0.5, kSign, kSign), c);
        r.setLeft(r.left() + kSign + 5);
        p->setFont(full.font);
        p->setPen(c);
        p->drawText(r, Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(text, Qt::ElideRight, r.width()));
        p->restore();
    }
};

}  // namespace pathcells
