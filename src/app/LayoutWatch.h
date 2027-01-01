// Tells the window that cards or panels were moved, sized, folded or locked, or that others are seen now: whether there is
// something for Reset Layout to do.
#pragma once

#include <QObject>

class LayoutWatch : public QObject {
    Q_OBJECT
public:
    static LayoutWatch* it();

signals:
    void changed();
    void snapping(bool on);                                // Snap Cards to Each Other was switched (cardsnap::set)

private:
    using QObject::QObject;
};
