#include "TwoFingers.h"

#include <QCoreApplication>
#include <QLineF>
#include <QQuickWindow>
#include <QTouchEvent>

#include <cmath>

void TwoFingers::itemChange(ItemChange change, const ItemChangeData& data)
{
    if (change == ItemSceneChange) {
        if (window()) window()->removeEventFilter(this);
        if (data.window) data.window->installEventFilter(this);
    }
    QQuickItem::itemChange(change, data);
}

bool TwoFingers::eventFilter(QObject* watched, QEvent* e)
{
    if (e->type() == QEvent::TouchCancel) {
        if (m_active) return false;                           // the one sent below
        m_from = 0;
        return false;
    }
    if (e->type() != QEvent::TouchBegin && e->type() != QEvent::TouchUpdate && e->type() != QEvent::TouchEnd) return false;
    auto* touch = static_cast<QTouchEvent*>(e);
    QList<QPointF> down;
    for (const QEventPoint& p : touch->points())
        if (p.state() != QEventPoint::Released) down << p.scenePosition();
    if (m_active && down.isEmpty()) {                         // the last finger has gone
        m_active = false;
        m_from = 0;
        e->accept();
        return true;
    }
    const auto here = [this](const QPointF& p) { return contains(mapFromScene(p)); };
    if (down.size() != 2) {
        m_from = 0;
    } else if (const double d = QLineF(down.at(0), down.at(1)).length(); m_from <= 0) {
        // (Two fingers closer than that are one thumb held flat.)
        if ((m_active || (isVisible() && isEnabled() && here(down.at(0)) && here(down.at(1)))) && d > 24) m_from = m_start = d;
    } else {
        if (!m_active && std::abs(d - m_start) > 14) {
            m_active = true;
            QTouchEvent cancel(QEvent::TouchCancel, touch->pointingDevice());
            QCoreApplication::sendEvent(watched, &cancel);
        }
        if (m_active && (d >= m_from * 1.25 || d <= m_from * 0.8)) {
            const bool wider = d > m_from;
            m_from = d;
            if (wider) emit apart();
            else emit together();
        }
    }
    if (m_active) e->accept();
    return m_active;
}
