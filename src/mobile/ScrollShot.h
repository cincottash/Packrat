// Scrolling screenshots. Android and Samsung look for something that scrolls among an app's own Android views, and to them
// this whole app is one picture. This finds what scrolls on the screen that's open (AndroidSystem then keeps an invisible
// Android scroll view in the same place), and scrolls and draws it piece by piece when Android asks for that.
#pragma once

#include <QImage>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QTimer>
#include <functional>

class QQuickItem;
class QQuickWindow;

class ScrollShot : public QObject {
    Q_OBJECT
    // While a screenshot is made piece by piece: what stands still over a list (a button, the scroll bar) hides, or it
    // would be in every piece.
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
public:
    explicit ScrollShot(QObject* parent = nullptr);

    void watch(QQuickWindow* window);
    QRect area() const { return m_area; }                    // in the window's own pixels; empty: nothing scrolls here
    int whole() const { return m_whole; }                    // how high all of it is, and how far down it's scrolled
    int at() const { return m_at; }
    bool running() const { return m_running; }

    // One screenshot: begin, any number of pieces, end (which scrolls back to where it was).
    bool begin();
    // The piece from `top` to `bottom` (pixels, 0 is the area's upper edge when it began, less than 0 is above that).
    // What there is of it comes back, with where it starts and ends: less or nothing at the ends of the list.
    void piece(int top, int bottom, std::function<void(QImage picture, int top, int bottom)> done);
    void end();

    void look();                                             // finds the area again at once

signals:
    void areaChanged();                                      // or whole() or at()
    void runningChanged();

private:
    QQuickItem* find() const;
    QRect place(const QQuickItem* item) const;
    double lowest() const;                                   // the scroll positions of the list's two ends, in pixels
    double highest() const;
    void setRunning(bool on);

    QPointer<QQuickWindow> m_window;
    QPointer<QQuickItem> m_scrolls;
    QRect m_area;
    int m_whole = 0, m_at = 0;
    QTimer m_soon;
    bool m_running = false;
    double m_started = 0;                                    // the scroll position it began at, in pixels
    double m_before = 0;                                     // and as the list has it
};
