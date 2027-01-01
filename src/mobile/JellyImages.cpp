#include "JellyImages.h"

#include "PhoneJellyfin.h"
#include "ThumbImages.h"

JellyImages::JellyImages(PhoneJellyfin& from) : QQuickImageProvider(QQuickImageProvider::Pixmap), m_from(&from) {}
JellyImages::~JellyImages() = default;

QPixmap JellyImages::requestPixmap(const QString& id, QSize* size, const QSize& wanted)
{
    const QSize s = wanted.isValid() && !wanted.isEmpty() ? wanted : QSize(64, 64);
    if (size) *size = s;
    const QStringList p = QString::fromUtf8(QByteArray::fromBase64(id.section(QLatin1Char('/'), 2, 2).toLatin1(), QByteArray::Base64UrlEncoding)).split(QLatin1Char('|'));
    const QPixmap from = m_from && m_from->client() && p.size() == 3 ? m_from->client()->picture({p.at(0), p.at(1), p.at(2)}, s) : QPixmap();
    return ThumbImages::rounded(from, s, id.section(QLatin1Char('/'), 0, 0).toDouble());
}
