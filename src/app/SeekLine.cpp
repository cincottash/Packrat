#include "SeekLine.h"

#include "Themes.h"

#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>

SeekLine::SeekLine(QWidget* parent) : QWidget(parent)
{
    setFixedHeight(54);
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
}

void SeekLine::setQuiet(bool on)
{
    m_quiet = on;
    setFixedHeight(on ? 22 : 54);
}

void SeekLine::setThin(bool on)
{
    if (m_thin == on) return;
    m_thin = on;
    setFixedHeight(on ? 3 : m_quiet ? 22 : 54);
    setAttribute(Qt::WA_TransparentForMouseEvents, on);
    m_over = -1;
}

void SeekLine::setShare(double share)
{
    share = qBound(0.0, share, 1.0);
    if (qAbs(share - m_share) * width() < 0.25 && share != 0) return;
    m_share = share;
    update();
}

void SeekLine::setAhead(double share)
{
    share = qBound(0.0, share, 1.0);
    if (qAbs(share - m_ahead) * width() < 1) return;
    m_ahead = share;
    update();
}

void SeekLine::setMarks(const QList<double>& marks)
{
    if (m_marks == marks) return;
    m_marks = marks;
    update();
}

void SeekLine::setFade(double fade)
{
    m_fade = fade;
    update();
}

QRectF SeekLine::line() const
{
    if (m_thin) return rect();
    const double high = m_quiet ? 4 : isEnabled() && m_over >= 0 ? 6 : 4;
    const double middle = m_quiet ? height() / 2.0 : height() - 11;
    return QRectF(6, middle - high / 2, width() - 12, high);
}

double SeekLine::shareAt(double x) const
{
    const QRectF l = line();
    return qBound(0.0, (x - l.left()) / qMax(1.0, l.width()), 1.0);
}

void SeekLine::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setOpacity(m_thin ? 1 : m_fade);
    const QRectF l = line();
    const themes::Theme* t = themes::now();
    const QColor accent = m_quiet ? QColor(Qt::white) : t ? QColor(t->c(QStringLiteral("accent"))) : QColor(0x3B, 0x82, 0xF6);
    p.setPen(Qt::NoPen);
    // In pieces, one for each chapter, with a small gap between them.
    QList<double> ends = m_marks;
    ends << 1.0;
    double from = 0;
    const double gap = m_marks.size() > l.width() / 12 ? 0 : 2;   // (too many for gaps)
    for (const double to : std::as_const(ends)) {
        const QRectF piece(l.left() + from * l.width() + (from > 0 ? gap / 2 : 0), l.top(), qMax(0.5, (to - from) * l.width() - (from > 0 ? gap / 2 : 0) - (to < 1 ? gap / 2 : 0)), l.height());
        const auto fill = [&](double upTo, const QColor& c) {
            const double x = l.left() + upTo * l.width();
            if (x <= piece.left()) return;
            p.setBrush(c);
            const double round = m_thin ? 0 : l.height() / 2;
            p.drawRoundedRect(QRectF(piece.left(), piece.top(), qMin(piece.width(), x - piece.left()), piece.height()), round, round);
        };
        fill(1, QColor(255, 255, 255, 70));
        fill(m_ahead, QColor(255, 255, 255, 90));
        fill(m_share, isEnabled() || m_quiet ? accent : QColor(255, 255, 255, 120));
        from = to;
    }
    if (m_thin) return;
    if (isEnabled() && (!m_quiet || underMouse() || m_held)) {
        const double r = m_quiet ? 5 : m_over >= 0 ? 7 : 6;
        p.setBrush(Qt::white);
        p.drawEllipse(QPointF(l.left() + m_share * l.width(), l.center().y()), r, r);
    }
    if (m_quiet || m_over < 0 || !isEnabled() || !words) return;
    // Where the pointer is: "42:10, The Bridge".
    const QString text = fontMetrics().elidedText(words(m_over), Qt::ElideRight, qMax(40, width() - 24));
    const double wide = fontMetrics().horizontalAdvance(text) + 18, x = l.left() + m_over * l.width();
    const QRectF bubble(qBound(0.0, x - wide / 2, qMax(0.0, width() - wide)), 4, wide, 26);
    p.setBrush(QColor(20, 22, 27, 235));
    p.setPen(QPen(QColor(255, 255, 255, 60), 1));
    p.drawRoundedRect(bubble.adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
    p.setPen(Qt::white);
    p.drawText(bubble, Qt::AlignCenter, text);
}

void SeekLine::mousePressEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton) return e->ignore();
    if (!m_quiet && e->position().y() < height() - 24) return e->ignore();   // (over the line: the film)
    m_held = true;
    m_share = m_over = shareAt(e->position().x());
    update();
    emit wanted(m_share, false);
}

void SeekLine::mouseMoveEvent(QMouseEvent* e)
{
    if (!m_held && !m_quiet && e->position().y() < height() - 24) {
        setCursor(Qt::ArrowCursor);
        if (m_over >= 0) {
            m_over = -1;
            update();
        }
        return;
    }
    setCursor(Qt::PointingHandCursor);
    m_over = shareAt(e->position().x());
    update();
    if (m_held) {
        m_share = m_over;
        emit wanted(m_share, false);
    }
    if (m_quiet && words) QToolTip::showText(e->globalPosition().toPoint(), words(m_held ? m_over : m_share), this);
}

void SeekLine::mouseReleaseEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton || !m_held) return e->ignore();
    m_held = false;
    m_share = shareAt(e->position().x());
    update();
    emit wanted(m_share, true);
}

void SeekLine::leaveEvent(QEvent*)
{
    m_over = -1;
    update();
}
