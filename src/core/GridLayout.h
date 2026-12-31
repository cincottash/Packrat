// Where the cards of a dashboard are (DashGrid shows them): each has its cells in a grid of 12 columns, moves up as far
// as nothing is in its way, and makes room for one that is dragged or made larger. A fixed card (locked) stays at its
// cells and the others move around it.
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

namespace core::grid {

struct Cell {
    QString id;
    int x = 0, y = 0, w = 1, h = 1;
    bool fixed = false;
    bool operator==(const Cell&) const = default;
    bool meets(const Cell& o) const { return x < o.x + o.w && o.x < x + w && y < o.y + o.h && o.y < y + h; }
};
using Layout = QList<Cell>;

int indexOf(const Layout& l, const QString& id);                    // -1: not in it
int rows(const Layout& l);
// Every card up as far as it goes, none over another; one that is over a card above it goes below that one.
Layout tidy(Layout l, int columns);
// The card held over a place: the others make room, then everything moves up. from: the layout before the drag.
Layout moved(const Layout& from, const QString& id, int x, int y, int columns);
// Where a card held near another one's edge goes: in line with it, not a step beside it (up to a quarter of its own width).
int inLine(const Layout& l, const QString& id, int x, int columns);
Layout resized(const Layout& from, const QString& id, int w, int h, int columns);
// A new card at the first place that has room for it, from the top.
Layout added(const Layout& l, Cell c, int columns);
Layout removed(const Layout& l, const QString& id, int columns);
// The holes closed after a change: as they are read, each card goes to the first place above it that has room for it,
// also beside where it is, and then to the left as far as nothing is there. stays: the card the user has just put
// somewhere; it only moves straight up, and to the left unless it is at the top beside others. The others don't close up to
// a place over it where they would hold it down.
Layout closed(const Layout& l, int columns, const QString& stays = {});
// The same cards in fewer columns (a narrow window).
Layout narrowed(const Layout& l, int from, int to);

QStringList toText(const Layout& l);                             // "drives=0,0,7,3"
Layout fromText(const QStringList& text, int columns);           // without what can't be read

}  // namespace core::grid
