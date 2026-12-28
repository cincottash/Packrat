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

void IconButton::setPaths(const QString& paths)
{
    if (paths == m_paths) return;
    m_paths = paths;
    redraw();
}

QString IconButton::panelPaths()
{
    return QStringLiteral("<rect x='3' y='4.5' width='18' height='15' rx='2.5'/><path d='M9.5 4.5v15'/>");
}

// As the cards' own padlocks (Cards.cpp).
QString IconButton::lockPaths(bool shut)
{
    return shut ? QStringLiteral("<rect x='5' y='11' width='14' height='9.5' rx='2'/><path d='M8 11V8a4 4 0 018 0v3'/>")
                : QStringLiteral("<rect x='5' y='11' width='14' height='9.5' rx='2'/><path d='M8 11V8a4 4 0 017.6-1.7'/>");
}

void IconButton::changeEvent(QEvent* e)
{
    QToolButton::changeEvent(e);
    if (e->type() == QEvent::PaletteChange || e->type() == QEvent::StyleChange) redraw();
}

void IconButton::redraw()
{
    const QString svg = QStringLiteral("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' fill='none' stroke='%1' "
                                       "stroke-width='1.8' stroke-linecap='round' stroke-linejoin='round'>%2</svg>")
                            .arg(palette().color(QPalette::Text).name(), m_paths);
    QSvgRenderer r(svg.toUtf8());
    QIcon icon;
    for (const qreal scale : {1.0, 1.25, 1.5, 2.0, 3.0}) {   // every usual Windows display scale sharp
        QPixmap pm(iconSize() * scale);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        r.render(&p, QRectF(QPointF(0, 0), QSizeF(pm.size())));
        p.end();
        pm.setDevicePixelRatio(scale);
        icon.addPixmap(pm);
    }
    setIcon(icon);
}
