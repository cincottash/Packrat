#include "VideoView.h"

#include "VideoEngine.h"

#include <QPainter>

VideoView::VideoView(QWidget* parent) : QWidget(parent)
{
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMouseTracking(true);
}

void VideoView::setEngine(VideoEngine* engine)
{
    if (m_engine == engine) return;
    if (m_engine) disconnect(m_engine, nullptr, this, nullptr);
    m_engine = engine;
    if (engine) connect(engine, &VideoEngine::pictureChanged, this, qOverload<>(&VideoView::update));
    tellSize();
    update();
}

void VideoView::setPicture(const QImage& i)
{
    m_still = i;
    update();
}

void VideoView::tellSize()
{
    if (m_engine && isVisible()) m_engine->setPictureSize(size() * devicePixelRatioF());
}

void VideoView::resizeEvent(QResizeEvent*) { tellSize(); }
void VideoView::showEvent(QShowEvent*) { tellSize(); }

void VideoView::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    const QImage now = m_engine ? m_engine->picture() : QImage();
    if (now.isNull()) {
        p.fillRect(rect(), Qt::black);
        if (m_still.isNull()) return;
        const QSizeF size = QSizeF(m_still.size()).scaled(this->size(), Qt::KeepAspectRatio);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        return p.drawImage(QRectF(QPointF((width() - size.width()) / 2, (height() - size.height()) / 2), size), m_still);
    }
    // (while the window is being sized, the last picture is stretched until the next one has the new size)
    p.drawImage(QRectF(rect()), now);
}
