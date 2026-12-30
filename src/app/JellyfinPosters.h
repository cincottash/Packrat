// Films, shows, episodes and albums as pictures with two lines under each: in one row that scrolls sideways (Continue
// Watching), or as a grid that fills its card (a library; Ctrl and the wheel make them larger or smaller). What was
// watched has a tick, what was begun a bar, a show the number of episodes that are left. A click opens it; under the
// pointer are a button that plays it and three dots with everything else.
#pragma once

#include "JellyfinClient.h"

#include <QListView>
#include <QTimer>

class QLabel;
class QToolButton;
class QVariantAnimation;

namespace posters {
// On a picture: a star when it's a favorite, a tick when it was watched. And what is drawn where there is no picture.
void marks(QPainter* p, const QRectF& picture, const core::jelly::Item& i, const QPalette& pal);
void noPicture(QPainter* p, const QRectF& picture, const core::jelly::Item& i, const QPalette& pal);
}  // namespace posters

class Posters : public QListView {
    Q_OBJECT
public:
    enum Shape { Tall, Square, Wide };                       // a film, an album, an episode
    enum Way { Row, Grid };
    Posters(JellyfinClient& c, Shape shape, Way way, QWidget* parent = nullptr);

    void setShape(Shape s);
    Shape shape() const { return m_shape; }
    void setItems(const core::jelly::Items& all);            // the first of them: the rest is asked for when it's scrolled to
    void addItems(const core::jelly::Items& more);
    void change(const core::jelly::Item& item);              // the same one, with new values
    QList<core::jelly::Item> items() const;
    int total() const { return m_total; }
    void setEmpty(const QString& text);                      // said while there are none
    void setPosterWidth(int px);                             // Grid: about so wide
    int posterWidth() const { return m_width; }
    void setChosen(const QString& id);                       // marked: the season whose episodes are shown
    void reveal(const QString& id);                          // scrolled to, in the middle of a row

    std::function<QMenu*(const core::jelly::Item&)> menuFor;
    std::function<QPair<QString, QString>(const core::jelly::Item&)> words;   // the two lines, when they aren't the usual ones

    // For its delegate and the tests
    QRect pictureOf(const QRect& cell) const;
    QRect playOf(const QRect& picture) const;
    QRect dotsOf(const QRect& picture) const;
    QPair<QString, QString> linesOf(const core::jelly::Item& i) const;
    JellyfinClient& client() const { return m_c; }
    int hovered() const { return m_hover; }
    QPoint pointer() const { return m_at; }
    QString chosen() const { return m_chosen; }
    static constexpr int kLeast = 96, kMost = 280;

signals:
    void filled();                                           // emitted by whoever asked for its items: they are here
    void opened(const core::jelly::Item& item);
    void playWanted(const core::jelly::Item& item);
    void moreWanted(int from);                               // the ones after these
    void posterWidthChanged(int px);                         // by the user

protected:
    void resizeEvent(QResizeEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void enterEvent(QEnterEvent* e) override;
    void changeEvent(QEvent* e) override;
    bool viewportEvent(QEvent* e) override;

private:
    double ratio() const { return m_shape == Tall ? 2.0 / 3.0 : m_shape == Square ? 1.0 : 16.0 / 9.0; }
    int textHeight() const;
    int rowWidth() const;                                    // Grid: what the list has for its pictures
    void fit();
    void setHover(int row);
    void askMore();
    void placeArrows();
    void slide(int direction);
    void menu(int row, const QPoint& global);

    JellyfinClient& m_c;
    Shape m_shape;
    Way m_way;
    class Model;
    Model* m_model;
    int m_total = 0, m_width = 150, m_hover = -1, m_pressed = -1, m_asked = -1;
    QSize m_picture{100, 150};
    QPoint m_at, m_pressAt;
    QString m_chosen;
    QLabel* m_empty;
    QToolButton *m_left = nullptr, *m_right = nullptr;
    QVariantAnimation* m_slide = nullptr;
};
