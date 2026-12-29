#include "ThumbImages.h"

#include "app/Thumbs.h"

#include <QPainter>
#include <QPainterPath>

ThumbImages::ThumbImages(Thumbs& from) : QQuickImageProvider(QQuickImageProvider::Pixmap), m_from(&from) {}
ThumbImages::~ThumbImages() = default;

QPixmap ThumbImages::requestPixmap(const QString& id, QSize* size, const QSize& wanted)
{
    const QSize s = wanted.isValid() && !wanted.isEmpty() ? wanted : QSize(64, 64);
    if (size) *size = s;
    QPixmap out(s);
    out.fill(Qt::transparent);
    const double radius = id.section(QLatin1Char('/'), 0, 0).toDouble();
    const QString path = QString::fromUtf8(QByteArray::fromBase64(id.section(QLatin1Char('/'), 2, 2).toLatin1(), QByteArray::Base64UrlEncoding));
    const QPixmap from = m_from ? m_from->picture(path, s.height()) : QPixmap();
    if (from.isNull()) return out;
    // Its middle, as large as it takes to fill the place.
    const double f = qMax(s.width() / double(from.width()), s.height() / double(from.height()));
    const QSizeF part(s.width() / f, s.height() / f);
    QPainter p(&out);
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    QPainterPath shape;
    shape.addRoundedRect(QRectF(QPointF(), QSizeF(s)), radius, radius);
    p.setClipPath(shape);
    p.drawPixmap(QRectF(QPointF(), QSizeF(s)), from, QRectF(QPointF((from.width() - part.width()) / 2, (from.height() - part.height()) / 2), part));
    return out;
}
