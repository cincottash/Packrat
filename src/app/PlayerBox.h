// What is seen of the player: the film, and over it the controls, which fade away while it plays and nobody moves the
// pointer. In a card, in the window's corner (small: only what fits) or on the whole screen.
#pragma once

#include <QTimer>
#include <QVariantAnimation>
#include <QWidget>

#include <optional>

class Player;
class QAbstractButton;
class QLabel;
class QMenu;
class QProgressBar;
class QPushButton;
class SeekLine;
class VideoView;

class PlayerBox : public QWidget {
    Q_OBJECT
public:
    enum Shape { Card, Corner, Full };
    explicit PlayerBox(Player& p);
    void setShape(Shape s);
    Shape shape() const { return m_shape; }
    void engineCame();
    double fade() const { return m_fade; }                    // of the controls: 0 to 1
    bool says() const;                                        // words or buttons in its middle
    void wake();                                              // the controls are there again
    QAbstractButton* button(const QString& id) const;         // play, rewind, skip, volume, captions, sound, settings, corner, full, close
    SeekLine* seekLine() const { return m_seek; }
    VideoView* view() const { return m_view; }
    QLabel* words() const { return m_words; }
    void setPicture(const QImage& i);                         // pictures of the program: in place of a film
    static QString clock(double seconds);                     // "1:18:09", "26:31"
    void fillCaptions(QMenu* m);
    void fillSounds(QMenu* m);
    void fillSettings(QMenu* m);

protected:
    void resizeEvent(QResizeEvent*) override;
    void keepPlace();                                        // where the corner player is, and how large
    void paintEvent(QPaintEvent*) override;
    void keyPressEvent(QKeyEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void enterEvent(QEnterEvent*) override;
    void leaveEvent(QEvent*) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void changeEvent(QEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void arrange();
    void colorWords();
    void putMiddle();
    void makeRoom();
    void showState();
    void showTime();
    void fadeTo(double to);
    bool rests() const;                                       // the controls may go away now
    void popup(QAbstractButton* from, const std::function<void(QMenu*)>& fill);

    Player& m_p;
    Shape m_shape = Card;
    VideoView* m_view;
    QWidget *m_chrome, *m_middle = nullptr;
    SeekLine *m_seek, *m_volume;
    QHash<QString, QAbstractButton*> m_buttons;
    QLabel *m_time, *m_title, *m_words, *m_small, *m_cover;
    QProgressBar* m_bar;
    QPushButton *m_first, *m_second;
    double m_fade = 1;
    QVariantAnimation m_fading;
    QTimer m_rest;
    std::optional<bool> m_paused;                             // whether it was, before the last click on the picture
    bool m_menu = false, m_moved = false, m_toggled = false, m_there = true;   // m_there: the controls are, or come
    QPoint m_pressed;
    int m_edge = 0;                                           // the corner player's edge that is dragged: 1 left, 2 top, 3 both
    QRect m_was;
};
