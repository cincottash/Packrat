#include "PictureHands.h"

#include <QLineF>
#include <QMouseEvent>
#include <QQuickWindow>
#include <QTouchEvent>
#include <QWheelEvent>

#include <cmath>

namespace {
constexpr double kStill = 10;         // a finger that moved less than this was a tap
constexpr int kTapMs = 300;
constexpr double kDouble = 2.5;       // how far in a double tap goes
}  // namespace

PictureHands::PictureHands(QQuickItem* parent) : QQuickItem(parent)
{
    setAcceptTouchEvents(true);
    setAcceptedMouseButtons(Qt::LeftButton);
}

void PictureHands::setPicture(const QSizeF& s)
{
    if (s == m_picture) return;
    m_picture = s;
    m_zoom = 1;
    m_slide = 0;
    settle();
    emit pictureChanged();
}

// A small picture isn't blown up to the whole screen: four of its points for one of the phone's are enough.
double PictureHands::fit() const
{
    if (m_picture.isEmpty() || width() <= 0 || height() <= 0) return 0;
    const double dots = window() ? window()->effectiveDevicePixelRatio() : 1;
    return qMin(qMin(width() / m_picture.width(), height() / m_picture.height()), 4 / dots);
}

double PictureHands::mostZoom() const
{
    const double dots = window() ? window()->effectiveDevicePixelRatio() : 1, f = fit();
    return f > 0 ? qMax(4.0, 3 / (f * dots)) : 1;
}

QRectF PictureHands::shown() const
{
    const double f = fit() * m_zoom;
    return {m_corner + QPointF(m_slide, 0), m_picture * f};
}

void PictureHands::settle()
{
    const QSizeF s = m_picture * (fit() * m_zoom);
    const auto side = [](double at, double size, double room) { return size <= room ? (room - size) / 2 : qBound(room - size, at, 0.0); };
    m_corner = {side(m_corner.x(), s.width(), width()), side(m_corner.y(), s.height(), height())};
    emit shownChanged();
}

void PictureHands::zoomAt(double to, const QPointF& place)
{
    const double z = qBound(1.0, to, mostZoom());
    m_corner = place - (place - m_corner) * (z / m_zoom);
    m_zoom = z;
    settle();
}

void PictureHands::geometryChange(const QRectF& now, const QRectF& before)
{
    QQuickItem::geometryChange(now, before);
    if (now.size() == before.size()) return;
    m_zoom = qMin(m_zoom, mostZoom());
    settle();
}

void PictureHands::cancel()
{
    m_count = 0;
    m_apart = 0;
    if (m_slide == 0) return;
    m_slide = 0;
    emit shownChanged();
}

void PictureHands::fingers(const QList<QPointF>& down)
{
    const int count = int(qMin<qsizetype>(2, down.size()));
    if (count == 0) {                                         // the last one has gone
        if (m_count == 0) return;
        const double slid = m_slide;
        const bool tap = !m_moved && !m_pinched && m_since.isValid() && m_since.elapsed() < kTapMs;
        cancel();
        if (tap) {
            if (m_tap.isValid() && m_tap.elapsed() < kTapMs && QLineF(m_tapAt, m_last).length() < 40) {
                m_tap.invalidate();
                zoomAt(m_zoom > 1.01 ? 1 : kDouble, m_last);
            } else {
                m_tap.start();
                m_tapAt = m_last;
            }
        } else if (!m_pinched && std::abs(slid) > qMin(90.0, width() * 0.2)) {
            if (slid < 0 ? m_hasNext : m_hasPrevious) emit step(slid < 0 ? 1 : -1);
        }
        return;
    }
    const QPointF mid = count == 2 ? (down.at(0) + down.at(1)) / 2 : down.at(0);
    if (count != m_count) {                                   // one more or one less: it goes on from here
        if (m_count == 0) {
            m_first = mid;
            m_moved = m_pinched = false;
            m_since.start();
        }
        m_pinched = m_pinched || count == 2;
        m_count = count;
        m_last = mid;
        m_apart = count == 2 ? QLineF(down.at(0), down.at(1)).length() : 0;
        if (m_slide != 0 && count == 2) {
            m_slide = 0;
            emit shownChanged();
        }
        return;
    }
    if (QLineF(m_first, mid).length() > kStill) m_moved = true;
    const QPointF by = mid - m_last;
    m_last = mid;
    if (count == 2) {
        const double apart = QLineF(down.at(0), down.at(1)).length();
        m_corner += by;
        if (m_apart > 24 && apart > 24) zoomAt(m_zoom * apart / m_apart, mid);
        else settle();
        m_apart = apart;
    } else if (m_zoom > 1.001) {
        m_corner += by;
        settle();
    } else if (m_moved && !m_pinched) {
        const double x = mid.x() - m_first.x();
        m_slide = (x < 0 ? m_hasNext : m_hasPrevious) ? x : x / 4;    // (at the end of the folder it only gives a little)
        emit shownChanged();
    }
}

void PictureHands::touchEvent(QTouchEvent* e)
{
    if (e->type() == QEvent::TouchCancel) return cancel();
    QList<QPointF> down;
    for (const QEventPoint& p : e->points())
        if (p.state() != QEventPoint::Released) down << p.position();
    fingers(down);
    e->accept();
}

void PictureHands::mousePressEvent(QMouseEvent* e) { fingers({e->position()}); }
void PictureHands::mouseMoveEvent(QMouseEvent* e) { fingers({e->position()}); }
void PictureHands::mouseReleaseEvent(QMouseEvent*) { fingers({}); }
void PictureHands::wheelEvent(QWheelEvent* e)
{
    zoomAt(m_zoom * std::pow(1.2, e->angleDelta().y() / 120.0), e->position());
    e->accept();
}
