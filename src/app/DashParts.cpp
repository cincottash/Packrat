#include "DashParts.h"

#include "FileIcons.h"
#include "Themes.h"

#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QToolTip>

#include <algorithm>
#include <cmath>

namespace dash {

QColor thin(const QPalette& pal, double share)
{
    QColor c = pal.color(QPalette::WindowText);
    c.setAlphaF(float(share));
    return c;
}

// The theme these colors are of; none while another one is only looked at in the menu.
static const themes::Theme* themeOf(const QPalette& pal)
{
    const themes::Theme* t = themes::now();
    return t && QColor(t->c(QStringLiteral("text"))).rgb() == pal.color(QPalette::WindowText).rgb() ? t : nullptr;
}

QColor tone(const QPalette& pal, const QString& name)
{
    if (name == QLatin1String("ok"))                      // one green in the whole app: the theme's own
        if (const themes::Theme* t = themeOf(pal)) return QColor(t->c(name));
    // (from the text: in a scrolled area the background roles are see-through, which reads as black)
    const bool dark = pal.color(QPalette::WindowText).lightnessF() > 0.5;
    if (name == QLatin1String("ok")) return dark ? QColor(0x4a, 0xde, 0x80) : QColor(0x16, 0x80, 0x3d);
    if (name == QLatin1String("warn")) return dark ? QColor(0xfc, 0xd3, 0x4d) : QColor(0x9a, 0x62, 0x00);
    if (name == QLatin1String("err")) return dark ? QColor(0xf8, 0x71, 0x71) : QColor(0xc6, 0x28, 0x28);
    if (name == QLatin1String("purple")) return dark ? QColor(0xc7, 0x92, 0xea) : QColor(0x7b, 0x3f, 0xb5);
    if (name == QLatin1String("accent")) return pal.color(QPalette::Highlight);
    if (name == QLatin1String("muted")) return pal.color(QPalette::PlaceholderText);
    return pal.color(QPalette::WindowText);
}

QColor dot(const QPalette& pal, const QString& name)
{
    const bool light = pal.color(QPalette::WindowText).lightnessF() <= 0.5;
    return light && name == QLatin1String("warn") ? QColor(0xe0, 0x92, 0x05) : tone(pal, name);
}

QScrollArea* scrolled(QWidget* w)
{
    class Area : public QScrollArea {
    public:
        Area()   // a little room between the text and the bar, when there is one
        {
            connect(verticalScrollBar(), &QScrollBar::rangeChanged, this, [this](int, int most) { setViewportMargins(0, 0, most > 0 ? 6 : 0, 0); });
        }
    };
    auto* a = new Area;
    a->setFrameShape(QFrame::NoFrame);
    a->setWidgetResizable(true);
    a->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    a->setMinimumHeight(20);
    a->setFocusPolicy(Qt::NoFocus);
    a->setWidget(w);
    return a;
}

namespace {

void drawBar(QPainter& p, const QRectF& r, double share, const QColor& c, const QPalette& pal)
{
    p.setPen(Qt::NoPen);
    p.setBrush(thin(pal, 0.13));
    p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
    const double w = r.width() * qBound(0.0, share, 1.0);
    if (w <= 0) return;
    QPainterPath in;
    in.addRoundedRect(r, r.height() / 2, r.height() / 2);
    p.save();
    p.setClipPath(in);
    p.setBrush(c);
    p.drawRoundedRect(QRectF(r.left(), r.top(), qMax(w, r.height()), r.height()), r.height() / 2, r.height() / 2);
    p.restore();
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Rows

Rows::Rows(Look look, QWidget* parent) : QWidget(parent), m_look(look)
{
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
}

QFont Rows::strong() const
{
    QFont f = font();
    f.setWeight(QFont::DemiBold);
    return f;
}

int Rows::least() const { return fontMetrics().height() + (m_look == Bars ? 15 : m_look == Table ? 5 : 2); }

int Rows::rowHeight() const
{
    if (m_rows.isEmpty()) return least();
    const int most = least() + (m_look == Bars ? 19 : 9);
    // In a high card (a large window) the lines stand further apart, so that it doesn't look empty below them.
    return m_whole ? most : qBound(least(), height() / int(m_rows.size()), int(most * qBound(1.0, height() / 170.0, 1.6)));
}

int Rows::shown() const { return m_whole ? qBound(1, height() / qMax(1, rowHeight()), qMax(1, int(m_rows.size()))) : int(m_rows.size()); }

void Rows::setRows(const QList<Row>& rows)
{
    if (rows == m_rows) return;
    const bool other = rows.size() != m_rows.size();
    m_rows = rows;
    m_cut.clear();
    if (m_hover >= m_rows.size()) m_hover = -1;
    if (other) updateGeometry();
    update();
}

void Rows::setEmptyText(const QString& text, const QString& link, const QString& key)
{
    if (text == m_empty && link == m_link && key == m_linkKey) return;
    m_empty = text;
    m_link = link;
    m_linkKey = key;
    updateGeometry();
    update();
}

QString Rows::shownText() const
{
    QStringList l;
    for (const Row& r : m_rows) l << QStringList{r.name, r.text, r.right}.join(QLatin1Char('|'));
    return m_rows.isEmpty() ? m_empty : l.join(QLatin1Char('\n'));
}

QRect Rows::linkRect() const
{
    if (!m_rows.isEmpty() || m_link.isEmpty()) return {};
    const QFontMetrics fm = fontMetrics();
    const int top = m_empty.isEmpty() ? 0 : fm.boundingRect(QRect(0, 0, qMax(80, width()), 1000), Qt::TextWordWrap, m_empty).height() + 8;
    return QRect(0, top, qMin(width(), fm.horizontalAdvance(m_link) + 2), fm.height() + 4);
}

QSize Rows::sizeHint() const { return QSize(220, minimumSizeHint().height()); }

QSize Rows::minimumSizeHint() const
{
    if (!m_rows.isEmpty()) return QSize(80, m_whole ? rowHeight() : int(m_rows.size()) * least());
    if (m_empty.isEmpty()) return QSize(80, 0);
    return QSize(80, fontMetrics().boundingRect(QRect(0, 0, qMax(80, width()), 1000), Qt::TextWordWrap, m_empty).height() + 4 + (m_link.isEmpty() ? 0 : fontMetrics().height() + 8));
}

int Rows::rowAt(int y) const
{
    const int i = y / rowHeight();
    return y >= 0 && i < shown() && i < m_rows.size() ? i : -1;
}

void Rows::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor text = tone(palette(), {}), muted = tone(palette(), QStringLiteral("muted"));
    if (m_rows.isEmpty()) {
        p.setPen(muted);
        p.drawText(rect().adjusted(0, 2, 0, 0), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, m_empty);
        if (const QRect link = linkRect(); !link.isEmpty()) {
            QFont f = font();
            f.setUnderline(m_hover == -2);           // (the pointer is on it)
            p.setFont(f);
            p.setPen(tone(palette(), QStringLiteral("accent")));
            p.drawText(link, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, fontMetrics().elidedText(m_link, Qt::ElideRight, width()));
        }
        return;
    }
    m_cut = QList<bool>(m_rows.size(), false);
    const QFontMetrics fm = fontMetrics(), sm(strong());
    const int h = rowHeight(), w = width(), gap = 14, count = shown();
    // A dot in the middle of the small letters beside it, which are a little below the middle of the line.
    const double lower = qMax(0.0, (fm.ascent() - fm.descent() - (fm.capHeight() + fm.xHeight()) / 2.0) / 2.0);
    // The columns of all rows: each as wide as its longest text, the text's own takes what's left.
    int names = 0, texts = 0, rights = 0;
    bool dots = false, bars = false, icon = false;
    for (const Row& r : std::as_const(m_rows)) {
        names = qMax(names, (m_look == Table && !m_plain && (r.dot || !r.icon.isEmpty()) ? sm : fm).horizontalAdvance(r.name));
        texts = qMax(texts, fm.horizontalAdvance(r.text));
        rights = qMax(rights, fm.horizontalAdvance(r.right));
        dots = dots || r.dot || !r.icon.isEmpty();
        icon = icon || !r.icon.isEmpty();
        bars = bars || r.share >= 0;
    }
    const auto draw = [&](int i, const QRect& r, const QString& s, const QColor& c, const QFont& f, Qt::Alignment a = Qt::AlignLeft) {
        if (r.width() <= 0 || s.isEmpty()) {
            if (!s.isEmpty()) m_cut[i] = true;
            return;
        }
        p.setFont(f);
        p.setPen(c);
        const QString shown = QFontMetrics(f).elidedText(s, Qt::ElideRight, r.width() + 1);
        if (shown != s) m_cut[i] = true;
        p.drawText(r, int(a | Qt::AlignVCenter | Qt::TextSingleLine | Qt::TextDontClip), shown);
    };
    for (int i = 0; i < count; ++i) {
        const Row& r = m_rows.at(i);
        const int y = i * h;
        const QRect line(0, y, w, m_look == Bars ? fm.height() + 2 : h);
        if (i == m_hover && !r.key.isEmpty()) {
            p.setPen(Qt::NoPen);
            p.setBrush(thin(palette(), 0.07));
            p.drawRoundedRect(QRectF(0, y, w, h).adjusted(0, 0.5, 0, -0.5), 5, 5);
        }
        if (m_look == Bars) {
            const int name = qMin(sm.horizontalAdvance(r.name), qMax(60, w - fm.horizontalAdvance(r.right) - gap));
            draw(i, QRect(0, y, name + 1, line.height()), r.name, text, strong());
            const int right = qMin(fm.horizontalAdvance(r.right), qMax(0, w - name - gap));
            draw(i, QRect(w - right, y, right, line.height()), r.right, text, font(), Qt::AlignRight);
            const int room = w - name - right - 2 * gap + 4;
            if (room > 40) draw(i, QRect(name + 10, y, room, line.height()), r.text, muted, font());
            const int more = qMin(4, (h - least()) / 3);
            if (r.share >= 0) drawBar(p, QRectF(0, y + line.height() + 3 + more / 2, w, 6 + more / 2), r.share, tone(palette(), r.tone.isEmpty() ? QStringLiteral("accent") : r.tone), palette());
        } else if (m_look == Facts) {
            const int name = qMin(names, w * 45 / 100);
            draw(i, QRect(0, y, name, h), r.name, muted, font());
            draw(i, QRect(name + gap, y, w - name - gap, h), r.text, r.tone.isEmpty() ? text : tone(palette(), r.tone), font());
        } else {
            int x = 0;
            if (dots) {
                if (!r.icon.isEmpty()) {
                    icons::paint(&p, r.icon, QRectF(1, y + h / 2.0 - 8, 16, 16), muted);
                } else if (r.dot) {
                    p.setPen(Qt::NoPen);
                    p.setBrush(dot(palette(), r.tone));
                    p.drawEllipse(QPointF(icon ? 9 : 5, y + h / 2.0 + lower), 3.5, 3.5);
                }
                x = icon ? 26 : 18;
            }
            const int right = qMin(rights, w * 40 / 100);
            // The bar is the first to go in a narrow card.
            const int left = w - x - (rights ? right + gap : 0), bar = bars && left > 300 ? qBound(70, left / 4, 240) : 0;
            const int room = left - (bar ? bar + gap : 0);
            const bool one = texts == 0, named = r.dot || !r.icon.isEmpty();
            // Where the name says it all (a container, a user) the text behind it makes room first.
            const int name = one ? room : qMin(names, qMax(room * 45 / 100, room - gap - (r.dot && !m_plain ? qMin(texts, room / 4) : texts)));
            draw(i, QRect(x, y, name + 1, h), r.name, named ? text : muted, named && !m_plain ? strong() : font());
            if (!one) draw(i, QRect(x + name + gap, y, room - name - gap, h), r.text, named ? muted : text, font());
            if (bar && r.share >= 0) drawBar(p, QRectF(x + room + gap, y + h / 2.0 - 4, bar, 8), r.share, tone(palette(), QStringLiteral("accent")), palette());
            if (rights) draw(i, QRect(w - right, y, right, h), r.right, r.dot ? muted : text, font(), Qt::AlignRight);
            if (i + 1 < count) {
                p.setPen(QPen(thin(palette(), 0.09), 1));
                p.drawLine(QPointF(0, y + h - 0.5), QPointF(w, y + h - 0.5));
            }
        }
    }
}

bool Rows::event(QEvent* e)
{
    if (e->type() == QEvent::ToolTip) {
        const int i = rowAt(static_cast<QHelpEvent*>(e)->pos().y());
        QString t;
        if (i >= 0) {
            const Row& r = m_rows.at(i);
            t = r.tip;
            if (t.isEmpty() && m_cut.value(i)) t = QStringList{r.name, r.text, r.right}.filter(QRegularExpression(QStringLiteral("."))).join(QStringLiteral("\n"));
        }
        if (t.isEmpty()) QToolTip::hideText();
        else QToolTip::showText(static_cast<QHelpEvent*>(e)->globalPos(), t, this);
        return true;
    }
    return QWidget::event(e);
}

void Rows::mouseMoveEvent(QMouseEvent* e)
{
    const int i = linkRect().contains(e->position().toPoint()) ? -2 : rowAt(e->position().toPoint().y());
    const bool opens = i == -2 || (i >= 0 && !m_rows.at(i).key.isEmpty());
    if (i != m_hover) {
        m_hover = i;
        update();
    }
    if (opens) setCursor(Qt::PointingHandCursor);
    else unsetCursor();
    if (!(e->buttons() & Qt::LeftButton) || m_pressed == -1) e->ignore();   // (the card is dragged by its empty parts)
}

void Rows::mousePressEvent(QMouseEvent* e)
{
    const int i = rowAt(e->position().toPoint().y());
    m_pressed = e->button() != Qt::LeftButton ? -1 : linkRect().contains(e->position().toPoint()) ? -2 : i >= 0 && !m_rows.at(i).key.isEmpty() ? i : -1;
    if (m_pressed == -1) e->ignore();
}

void Rows::mouseReleaseEvent(QMouseEvent* e)
{
    const int i = m_pressed;
    m_pressed = -1;
    if (i == -1) e->ignore();
    else if (i == -2) {
        if (linkRect().contains(e->position().toPoint())) emit opened(m_linkKey);
    } else if (rowAt(e->position().toPoint().y()) == i && rect().contains(e->position().toPoint())) emit opened(m_rows.at(i).key);
}

void Rows::leaveEvent(QEvent*)
{
    m_hover = -1;
    update();
}

void Rows::changeEvent(QEvent* e)
{
    if (e->type() == QEvent::FontChange || e->type() == QEvent::StyleChange) updateGeometry();
    QWidget::changeEvent(e);
}

// ---------------------------------------------------------------------------------------------------------------
// A large number and its last minutes

Number::Number(QWidget* parent) : QWidget(parent)
{
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

QFont Number::bigFont() const
{
    // Larger in a high card, smaller when the card is too narrow for it.
    double times = qBound(1.75, height() / 85.0, 2.75);
    QFont f = font();
    f.setWeight(QFont::DemiBold);
    for (;; times *= 0.88) {
        f.setPointSizeF(font().pointSizeF() * times);
        if (times < 1.25 || QFontMetrics(f).horizontalAdvance(m_big) <= width()) return f;
    }
}

QSize Number::minimumSizeHint() const { return QSize(60, fontMetrics().height() * 7 / 4); }

void Number::setNumber(const QString& big, const QString& small, const QString& tone)
{
    if (big == m_big && small == m_small && tone == m_tone) return;
    m_big = big;
    m_small = small;
    m_tone = tone;
    update();
}

void Number::setPast(const QList<Line>& lines, double most, double every, std::function<QString(double)> say)
{
    m_most = most;
    m_every = every;
    m_say = std::move(say);
    if (lines == m_lines) return;
    m_lines = lines;
    update();
}

QRectF Number::chart() const
{
    if (m_lines.isEmpty()) return {};
    const int big = QFontMetrics(bigFont()).height();
    int top = big + 4;
    // The small text beside the number when there's room, else under it.
    if (!m_small.isEmpty() && QFontMetrics(bigFont()).horizontalAdvance(m_big) + 10 + fontMetrics().horizontalAdvance(m_small) > width() && height() > big + fontMetrics().height() + 26)
        top += fontMetrics().height();
    return height() - top >= 18 ? QRectF(0, top, width(), height() - top) : QRectF();
}

void Number::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor text = tone(palette(), m_tone), muted = tone(palette(), QStringLiteral("muted"));
    const QFontMetrics bm(bigFont()), fm = fontMetrics();
    p.setFont(bigFont());
    p.setPen(text);
    const int big = bm.horizontalAdvance(m_big);
    const QString shown = bm.elidedText(m_big, Qt::ElideRight, width());
    const auto piece = [&](qsizetype from, qsizetype n, const QColor& c) {
        p.setPen(c);
        p.drawText(QRect(bm.horizontalAdvance(shown.left(from)), 0, width(), bm.height()), Qt::AlignLeft | Qt::AlignVCenter, shown.mid(from, n));
    };
    qsizetype done = 0;
    if (m_lines.size() == 2)                         // two lines and their numbers: each arrow in the color of its line
        for (int i = 0; i < 2; ++i)
            if (const qsizetype at = shown.indexOf(i ? QChar(0x2191) : QChar(0x2193), done); at >= 0) {
                if (at > done) piece(done, at - done, text);
                piece(at, 1, tone(palette(), m_lines.at(i).tone));
                done = at + 1;
            }
    piece(done, shown.size() - done, text);
    if (!m_small.isEmpty()) {
        p.setFont(font());
        p.setPen(muted);
        const int side = width() - big - 10;
        if (fm.horizontalAdvance(m_small) <= side) p.drawText(QPointF(big + 10, bm.ascent()), m_small);
        else if (height() >= bm.height() + fm.height()) p.drawText(QRect(0, bm.height() - 1, width(), fm.height()), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(m_small, Qt::ElideRight, width()));
        else if (side > 40) p.drawText(QPointF(big + 10, bm.ascent()), fm.elidedText(m_small, Qt::ElideRight, side));
    }
    const QRectF c = chart();
    if (c.isEmpty()) return;
    double most = m_most;
    qsizetype n = 2;
    for (const Line& l : std::as_const(m_lines)) {
        n = qMax(n, l.values.size());
        if (m_most <= 0)
            for (double v : l.values) most = qMax(most, v);
    }
    if (most <= 0) most = 1;
    // The newest at the right edge; the chart fills up from there.
    const qsizetype room = qMax<qsizetype>(n, 30);
    const double step = c.width() / double(room - 1);
    const auto at = [&](const Line& l, qsizetype i) {
        const double x = c.right() - double(l.values.size() - 1 - i) * step;
        return QPointF(x, c.bottom() - 1 - qBound(0.0, l.values.at(i) / most, 1.0) * (c.height() - 3));
    };
    for (const Line& l : std::as_const(m_lines)) {
        if (l.values.size() < 2) continue;
        const QColor color = tone(palette(), l.tone);
        QPainterPath path(at(l, 0));
        for (qsizetype i = 1; i < l.values.size(); ++i) path.lineTo(at(l, i));
        if (m_lines.size() == 1) {
            QPainterPath under = path;
            under.lineTo(c.right(), c.bottom());
            under.lineTo(at(l, 0).x(), c.bottom());
            under.closeSubpath();
            QColor soft = color;
            soft.setAlphaF(0.18f);
            p.fillPath(under, soft);
        }
        p.setPen(QPen(color, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
        if (m_at >= 0 && m_at < l.values.size()) {
            const QPointF dot = at(l, l.values.size() - 1 - m_at);
            p.setPen(QPen(palette().color(QPalette::Button), 2));
            p.setBrush(color);
            p.drawEllipse(dot, 4.5, 4.5);
        }
    }
}

void Number::mouseMoveEvent(QMouseEvent* e)
{
    if (!(e->buttons() & Qt::LeftButton)) {
        const QRectF c = chart();
        int at = -1;
        if (!c.isEmpty() && c.adjusted(0, -4, 0, 4).contains(e->position())) {
            qsizetype n = 0;
            for (const Line& l : std::as_const(m_lines)) n = qMax(n, l.values.size());
            const double step = c.width() / double(qMax<qsizetype>(n, 30) - 1);
            at = qRound((c.right() - e->position().x()) / step);
            if (at >= n) at = -1;
        }
        if (at != m_at) {
            m_at = at;
            update();
        }
        if (at >= 0 && m_say) {
            const int seconds = qRound(at * m_every);
            QStringList l;
            for (const Line& one : std::as_const(m_lines))
                if (at < one.values.size()) l << (m_lines.size() > 1 ? QStringLiteral("%1 %2").arg(one.name, m_say(one.values.at(one.values.size() - 1 - at))) : m_say(one.values.at(one.values.size() - 1 - at)));
            l << (seconds < 2 ? QStringLiteral("now") : seconds < 90 ? QStringLiteral("%1 seconds ago").arg(seconds) : QStringLiteral("%1 minutes ago").arg(qRound(seconds / 60.0)));
            QToolTip::showText(e->globalPosition().toPoint(), l.join(QStringLiteral("\n")), this);
        } else {
            QToolTip::hideText();
        }
    }
    e->ignore();   // (the card is dragged by it)
}

void Number::leaveEvent(QEvent*)
{
    m_at = -1;
    update();
}

}  // namespace dash
