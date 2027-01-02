// The fingers on a picture that fills the screen (PicturePage): two of them make it larger and smaller around the place
// between them, one moves it about, a double tap goes in and out again, and a swipe over a whole picture goes to the next
// one. It draws nothing: it says where the picture is to be (`shown`).
#pragma once

#include <QElapsedTimer>
#include <QQuickItem>
#include <QRectF>
#include <QtQml/qqmlregistration.h>

class PictureHands : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QSizeF picture READ picture WRITE setPicture NOTIFY pictureChanged)   // its pixels; empty: there is none
    Q_PROPERTY(double zoom READ zoom NOTIFY shownChanged)                            // 1: all of it is seen
    Q_PROPERTY(QRectF shown READ shown NOTIFY shownChanged)
    Q_PROPERTY(bool hasNext MEMBER m_hasNext)
    Q_PROPERTY(bool hasPrevious MEMBER m_hasPrevious)
public:
    explicit PictureHands(QQuickItem* parent = nullptr);

    QSizeF picture() const { return m_picture; }
    void setPicture(const QSizeF& s);                         // another one: all of it is seen again
    double zoom() const { return m_zoom; }
    double mostZoom() const;
    QRectF shown() const;
    Q_INVOKABLE void zoomAt(double to, const QPointF& place);

signals:
    void pictureChanged();
    void shownChanged();
    void step(int by);                                        // a swipe: 1 the next picture, -1 the one before

protected:
    void geometryChange(const QRectF& now, const QRectF& before) override;
    void touchEvent(QTouchEvent* e) override;
    void touchUngrabEvent() override { cancel(); }
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseUngrabEvent() override { cancel(); }
    void wheelEvent(QWheelEvent* e) override;

private:
    void fingers(const QList<QPointF>& down);                 // where they are now
    void cancel();
    void settle();                                            // nothing of the screen stays empty that the picture could fill
    double fit() const;
    QSizeF m_picture;
    double m_zoom = 1, m_slide = 0, m_apart = 0;
    QPointF m_corner, m_first, m_last, m_tapAt;
    int m_count = 0;
    bool m_moved = false, m_pinched = false, m_hasNext = false, m_hasPrevious = false;
    QElapsedTimer m_since, m_tap;
};
