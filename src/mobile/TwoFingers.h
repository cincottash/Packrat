// Two fingers going apart or together, anywhere over this item. Qt's own (PinchHandler, PinchArea) get only one of them
// each while the fingers are on two different buttons, such as two films' posters: this one looks at the window's touches
// before they are handed out. Once it's clear that it's a pinch, whatever the fingers were on is let go of.
#pragma once

#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

class TwoFingers : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
public:
    explicit TwoFingers(QQuickItem* parent = nullptr) : QQuickItem(parent) {}

signals:
    void apart();                                             // each time they are a quarter further from each other
    void together();

protected:
    void itemChange(ItemChange change, const ItemChangeData& data) override;
    bool eventFilter(QObject* watched, QEvent* e) override;

private:
    double m_from = 0;                                        // their distance at the last step; 0: there aren't two
    double m_start = 0;
    bool m_active = false;                                    // it's a pinch: nobody else gets these fingers
};
