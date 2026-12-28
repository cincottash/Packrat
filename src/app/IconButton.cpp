#include "IconButton.h"

#include <QEvent>
#include <QIcon>
#include <QPainter>
#include <QSvgRenderer>

IconButton::IconButton(const QString& paths, QWidget* parent) : QToolButton(parent), m_paths(paths)
{
    setObjectName(QStringLiteral("headerButton"));
    setCursor(Qt::PointingHandCursor);
    setIconSize(QSize(18, 18));
    redraw();
}

QString IconButton::panelPaths()
{
    return QStringLiteral("<rect x='3' y='4.5' width='18' height='15' rx='2.5'/><path d='M9.5 4.5v15'/>");
}

QString IconButton::upPaths() { return QStringLiteral("<path d='M12 19V6M6 12l6-6 6 6'/>"); }

void IconButton::changeEvent(QEvent* e)
{
    QToolButton::changeEvent(e);
    if (e->type() == QEvent::PaletteChange || e->type() == QEvent::StyleChange) redraw();
}

void IconButton::redraw() { setIcon(draw(m_paths, palette().color(QPalette::Text), iconSize())); }

QIcon IconButton::draw(const QString& paths, const QColor& color, const QSize& size)
{
    const QString svg = QStringLiteral("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' fill='none' stroke='%1' "
                                       "stroke-width='1.8' stroke-linecap='round' stroke-linejoin='round'>%2</svg>")
                            .arg(color.name(), paths);
    QSvgRenderer r(svg.toUtf8());
    QIcon icon;
    for (const qreal scale : {1.0, 1.25, 1.5, 2.0, 3.0}) {   // every usual Windows display scale sharp
        QPixmap pm(size * scale);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        r.render(&p, QRectF(QPointF(0, 0), QSizeF(pm.size())));
        p.end();
        pm.setDevicePixelRatio(scale);
        icon.addPixmap(pm);
    }
    return icon;
}
