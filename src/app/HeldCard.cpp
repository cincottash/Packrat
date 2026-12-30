#include "HeldCard.h"

#include <QPainter>

HeldCard::HeldCard(QWidget* window, const QPixmap& picture, const QSize& card, const QPoint& grabbed, bool shrinks)
    : QWidget(window), m_picture(picture), m_card(card), m_grabbed(grabbed)
{
    setObjectName(QStringLiteral("heldCard"));
    setAttribute(Qt::WA_TransparentForMouseEvents);
    if (shrinks && card.height() > 120) m_least = qBound(0.5, qMin(560.0 / card.width(), 420.0 / card.height()), 1.0);
    if (m_least < 1) {
        const qreal dpr = picture.devicePixelRatio();
        m_small = picture.scaled((QSizeF(card) * m_least * dpr).toSize(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        m_small.setDevicePixelRatio(dpr);
    }
    m_shrink.setStartValue(1.0);
    m_shrink.setEndValue(m_least);
    m_shrink.setEasingCurve(QEasingCurve::OutCubic);
    connect(&m_shrink, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        m_factor = v.toDouble();
        put(m_at);
        update();
    });
}

void HeldCard::start(int ms)
{
    m_shrink.setDuration(ms);
    if (ms > 0 && m_least < 1) m_shrink.start();
    else m_factor = m_least;
}

void HeldCard::put(const QPointF& pointer)
{
    m_at = pointer;
    const QPointF topLeft = pointer - QPointF(m_grabbed) * m_factor - QPointF(kShadow, kShadow);
    setGeometry(QRect(topLeft.toPoint(), (QSizeF(m_card) * m_factor).toSize() + QSize(2 * kShadow, 2 * kShadow)));
}

QRect HeldCard::card() const { return QRect(mapToGlobal(QPoint(kShadow, kShadow)), (QSizeF(m_card) * m_factor).toSize()); }

void HeldCard::flyTo(const QRect& global, int ms, std::function<void()> there)
{
    m_shrink.stop();
    const QRect to = QRect(parentWidget()->mapFromGlobal(global.topLeft()), global.size()).adjusted(-kShadow, -kShadow, kShadow, kShadow);
    if (ms <= 0 || !isVisible()) return there();
    m_fly.setStartValue(geometry());
    m_fly.setEndValue(to);
    m_fly.setDuration(ms);
    m_fly.setEasingCurve(QEasingCurve::OutCubic);
    connect(&m_fly, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) { setGeometry(v.toRect()); });
    connect(&m_fly, &QVariantAnimation::finished, this, there);
    m_fly.start();
}

void HeldCard::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const QRectF card = QRectF(rect()).adjusted(kShadow, kShadow, -kShadow, -kShadow);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 9));
    for (int i = 1; i < kShadow - 2; ++i) p.drawRoundedRect(card.adjusted(-i, 3 - i, i, 3 + i), 8 + i, 8 + i);
    p.setOpacity(0.94);
    const bool small = m_least < 1 && m_factor == m_least && m_fly.state() != QAbstractAnimation::Running;
    if (small) p.drawPixmap(card.topLeft(), m_small);
    else p.drawPixmap(card, m_picture, m_picture.rect());
    p.setOpacity(1);
    p.setPen(QPen(palette().color(QPalette::Highlight), 1.5));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(card.adjusted(0.75, 0.75, -0.75, -0.75), 8, 8);
}
