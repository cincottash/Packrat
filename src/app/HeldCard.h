// The card in the hand while it is dragged: drawn once, into a picture (the live card would draw everything in it at every
// move), slightly see-through (the user, 2026-12-20, of Biblioglot's cards: "it turns slightly translucent. And it slides very
// nicely"), with the accent color around it and a shadow. It is the window's, above everything: a card that stayed in its
// page went under the menu beside it (the user, 2026-12-30, of the Jellyfin page).
#pragma once

#include <QPixmap>
#include <QVariantAnimation>
#include <QWidget>

#include <functional>

class HeldCard : public QWidget {
    Q_OBJECT
public:
    static constexpr int kShadow = 12;
    // grabbed: where in the card the pointer is. shrinks: a big card gets smaller, so that one sees where it goes.
    HeldCard(QWidget* window, const QPixmap& picture, const QSize& card, const QPoint& grabbed, bool shrinks);
    void start(int ms);                                  // gets smaller, in this time
    void put(const QPointF& pointer);                    // in the window
    QRect card() const;                                  // where it is on the screen, without its shadow
    void flyTo(const QRect& global, int ms, std::function<void()> there);   // let go: to its place, then it goes away

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QPixmap m_picture, m_small;
    QSize m_card;
    QPoint m_grabbed;
    QPointF m_at;
    double m_factor = 1, m_least = 1;
    QVariantAnimation m_shrink, m_fly;
};
