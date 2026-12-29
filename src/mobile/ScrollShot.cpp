#include "ScrollShot.h"

#include <QQuickItem>
#include <QQuickWindow>

#include <algorithm>
#include <cmath>

namespace {

constexpr int kLookAgainMs = 150;       // after the last picture that was drawn
constexpr int kDrawMs = 60;             // a list that was scrolled makes its new rows and draws them
constexpr int kSmallest = 120;          // a list lower than this (in points) isn't worth a scrolling screenshot

double number(const QQuickItem* item, const char* name) { return item->property(name).toDouble(); }

bool scrollsUpAndDown(const QQuickItem* item)
{
    return item->inherits("QQuickFlickable") && item->property("interactive").toBool() && item->height() >= kSmallest
        && number(item, "contentHeight") + number(item, "topMargin") + number(item, "bottomMargin") > item->height() + 1;
}

}  // namespace

ScrollShot::ScrollShot(QObject* parent) : QObject(parent)
{
    m_soon.setSingleShot(true);
    m_soon.setInterval(kLookAgainMs);
    connect(&m_soon, &QTimer::timeout, this, &ScrollShot::look);
}

void ScrollShot::watch(QQuickWindow* window)
{
    m_window = window;
    // Whatever scrolls comes, goes, moves or grows only with a new picture on the screen.
    connect(window, &QQuickWindow::frameSwapped, this, [this] {
        if (!m_soon.isActive()) m_soon.start();
    }, Qt::QueuedConnection);
    m_soon.start();
}

// Of what scrolls on the open screen, the largest. A menu or a question lies over the screen: then only what's in it counts.
QQuickItem* ScrollShot::find() const
{
    if (!m_window) return nullptr;
    QQuickItem* from = m_window->contentItem();
    QList<QQuickItem*> top = from->childItems();
    if (from->parentItem()) top += from->parentItem()->childItems();        // where menus and questions are depends on Qt's version
    for (QQuickItem* i : std::as_const(top))
        if (i->inherits("QQuickOverlay") && i->isVisible() && std::ranges::any_of(i->childItems(), &QQuickItem::isVisible)) from = i;
    QQuickItem* best = nullptr;
    double most = 0;
    QList<QQuickItem*> open{from};
    while (!open.isEmpty()) {
        QQuickItem* i = open.takeLast();
        if (!i->isVisible() || i->opacity() < 0.01) continue;
        if (scrollsUpAndDown(i)) {
            const QRect r = place(i);
            const double size = double(r.width()) * r.height();
            if (size > most) {
                most = size;
                best = i;
            }
            continue;                   // what scrolls inside it goes along with it
        }
        open += i->childItems();
    }
    return best;
}

QRect ScrollShot::place(const QQuickItem* item) const
{
    QRectF points = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
    // What stands beside the list and belongs in the picture (line numbers, an empty edge) makes it wider, never higher.
    if (const auto* beside = item->property("beside").value<QQuickItem*>()) {
        const QRectF r = beside->mapRectToScene(QRectF(0, 0, beside->width(), beside->height()));
        points.setLeft(std::min(points.left(), r.left()));
        points.setRight(std::max(points.right(), r.right()));
    }
    const double dpr = m_window->effectiveDevicePixelRatio();
    const QRectF pixels(points.x() * dpr, points.y() * dpr, points.width() * dpr, points.height() * dpr);
    return pixels.toRect() & QRect(QPoint(0, 0), (QSizeF(m_window->size()) * dpr).toSize());
}

void ScrollShot::look()
{
    if (!m_window || m_running) return;     // it stays what it was while a screenshot is made of it
    m_scrolls = find();
    const QRect now = m_scrolls ? place(m_scrolls) : QRect();
    const int whole = m_scrolls ? int(highest() - lowest()) + now.height() : 0;
    const int at = m_scrolls ? int(std::round(number(m_scrolls, "contentY") * m_window->effectiveDevicePixelRatio()) - lowest()) : 0;
    if (now == m_area && whole == m_whole && at == m_at) return;
    m_area = now;
    m_whole = whole;
    m_at = at;
    emit areaChanged();
}

double ScrollShot::lowest() const
{
    return std::round((number(m_scrolls, "originY") - number(m_scrolls, "topMargin")) * m_window->effectiveDevicePixelRatio());
}

double ScrollShot::highest() const
{
    const double end = number(m_scrolls, "originY") + number(m_scrolls, "contentHeight") + number(m_scrolls, "bottomMargin") - m_scrolls->height();
    return std::max(lowest(), std::round(end * m_window->effectiveDevicePixelRatio()));
}

void ScrollShot::setRunning(bool on)
{
    if (m_running == on) return;
    m_running = on;
    if (m_scrolls)
        for (QQuickItem* i : m_scrolls->childItems())
            if (i->inherits("QQuickScrollBar")) i->setOpacity(on ? 0 : 1);
    emit runningChanged();
}

bool ScrollShot::begin()
{
    end();
    look();
    if (!m_scrolls || m_area.isEmpty()) return false;
    m_before = number(m_scrolls, "contentY");
    m_started = std::clamp(std::round(m_before * m_window->effectiveDevicePixelRatio()), lowest(), highest());
    setRunning(true);
    return true;
}

void ScrollShot::piece(int top, int bottom, std::function<void(QImage, int, int)> done)
{
    if (!m_running || !m_scrolls || !m_window || bottom <= top) return done({}, top, top);
    bottom = std::min(bottom, top + m_area.height());
    const double dpr = m_window->effectiveDevicePixelRatio();
    m_scrolls->setProperty("contentY", std::clamp(m_started + top, lowest(), highest()) / dpr);
    m_window->update();
    QTimer::singleShot(kDrawMs, this, [this, top, bottom, dpr, done = std::move(done)] {
        if (!m_running || !m_scrolls || !m_window) return done({}, top, top);
        // A list learns its real height only while it's scrolled: where it is now is what counts.
        const double at = std::round(number(m_scrolls, "contentY") * dpr) - m_started;
        const int from = std::max<int>(top, int(at)), to = std::min<int>(bottom, int(at) + m_area.height());
        if (to <= from) return done({}, top, top);
        QImage all = m_window->grabWindow();
        if (all.isNull()) return done({}, top, top);
        all.setDevicePixelRatio(1);
        done(all.copy(m_area.x(), m_area.y() + from - int(at), m_area.width(), to - from), from, to);
    });
}

void ScrollShot::end()
{
    if (!m_running) return;
    if (m_scrolls) m_scrolls->setProperty("contentY", m_before);
    setRunning(false);
    m_soon.start();
}
