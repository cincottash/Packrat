#include "GridLayout.h"

#include <algorithm>

namespace core::grid {

namespace {

bool free(const Layout& placed, const Cell& c)
{
    return std::none_of(placed.begin(), placed.end(), [&c](const Cell& o) { return o.id != c.id && o.meets(c); });
}

void inside(Cell& c, int columns)
{
    const int fine = columns > 24 ? 10 : 1;   // a grid whose cells are a few pixels
    c.w = qBound(1, c.w, columns);
    c.h = qBound(1, c.h, 40 * fine);
    c.x = qBound(0, c.x, columns - c.w);
    c.y = qBound(0, c.y, 400 * fine);
}

// From the top left, as they are read.
void sortByPlace(Layout& l)
{
    std::stable_sort(l.begin(), l.end(), [](const Cell& a, const Cell& b) { return a.y != b.y ? a.y < b.y : a.x < b.x; });
}

// `held` counts as fixed where it is; the others keep their places or go below what is in their way.
Layout around(Layout others, const Cell& held)
{
    Layout placed;
    for (const Cell& c : std::as_const(others))
        if (c.fixed) placed << c;
    Cell h = held;
    while (!free(placed, h)) ++h.y;     // (not over a locked one)
    placed << h;
    sortByPlace(others);
    for (Cell c : std::as_const(others)) {
        if (c.fixed) continue;
        while (!free(placed, c)) ++c.y;
        placed << c;
    }
    return placed;
}

// In the order of `like`, so that a layout only differs where a card is.
Layout inOrderOf(const Layout& like, const Layout& l)
{
    Layout out;
    for (const Cell& c : like)
        if (const int i = indexOf(l, c.id); i >= 0) out << l.at(i);
    for (const Cell& c : l)
        if (indexOf(out, c.id) < 0) out << c;
    return out;
}

}  // namespace

int indexOf(const Layout& l, const QString& id)
{
    for (int i = 0; i < l.size(); ++i)
        if (l.at(i).id == id) return i;
    return -1;
}

int rows(const Layout& l)
{
    int n = 0;
    for (const Cell& c : l) n = qMax(n, c.y + c.h);
    return n;
}

Layout tidy(Layout l, int columns)
{
    const Layout like = l;
    for (Cell& c : l) inside(c, columns);
    Layout placed;
    for (const Cell& c : std::as_const(l))
        if (c.fixed && free(placed, c)) placed << c;
    sortByPlace(l);
    for (Cell c : std::as_const(l)) {
        if (indexOf(placed, c.id) >= 0) continue;
        while (!free(placed, c)) ++c.y;
        if (!c.fixed)
            for (Cell up = c; up.y > 0;) {
                --up.y;
                if (!free(placed, up)) break;
                c = up;
            }
        placed << c;
    }
    return inOrderOf(like, placed);
}

int inLine(const Layout& l, const QString& id, int x, int columns)
{
    const int at = indexOf(l, id);
    if (at < 0) return x;
    const int w = l.at(at).w;
    int best = w / 4 + 1, to = x;
    const auto edge = [&](int at) {
        if (at >= 0 && at + w <= columns && qAbs(at - x) < best) best = qAbs(at - x), to = at;
    };
    edge(0);
    edge(columns - w);
    for (const Cell& c : l) {
        if (c.id == id) continue;
        for (const int e : {c.x, c.x + c.w - w, c.x + c.w, c.x - w}) edge(e);
    }
    return to;
}

Layout moved(const Layout& from, const QString& id, int x, int y, int columns)
{
    const int at = indexOf(from, id);
    if (at < 0) return from;
    Layout others = from;
    Cell held = others.takeAt(at);
    const Cell was = held;
    held.x = x;
    held.y = y;
    inside(held, columns);
    if (held == was) return from;
    others = tidy(others, columns);      // the gap it leaves closes first: that decides what it is above and below of
    return inOrderOf(from, tidy(around(others, held), columns));
}

Layout resized(const Layout& from, const QString& id, int w, int h, int columns)
{
    const int at = indexOf(from, id);
    if (at < 0) return from;
    Layout others = from;
    Cell held = others.takeAt(at);
    held.w = qBound(1, w, columns - held.x);
    held.h = qMax(1, h);
    return inOrderOf(from, tidy(around(others, held), columns));
}

Layout added(const Layout& l, Cell c, int columns)
{
    inside(c, columns);
    for (int y = 0;; ++y)
        for (int x = 0; x + c.w <= columns; ++x) {
            c.x = x;
            c.y = y;
            if (!free(l, c)) continue;
            Layout out = l;
            out << c;
            return tidy(out, columns);
        }
}

Layout removed(const Layout& l, const QString& id, int columns)
{
    Layout out = l;
    if (const int i = indexOf(out, id); i >= 0) out.removeAt(i);
    return tidy(out, columns);
}

Layout closed(const Layout& l, int columns, const QString& stays)
{
    Layout out = tidy(l, columns);
    // As far to the left as nothing is in its way.
    const auto leftOf = [&out](Cell c) {
        for (Cell to = c; to.x > 0; c = to) {
            --to.x;
            if (!free(out, to)) break;
        }
        return c;
    };
    // How high the card that was put down can be while c is there: none of the others closes up to a place over it that
    // holds it down. It was put above them.
    const auto putAt = [&](const Cell& c) {
        const int at = indexOf(out, stays);
        if (at < 0) return 0;
        Layout with = out;
        with[indexOf(with, c.id)] = c;
        return tidy(with, columns).at(at).y;
    };
    for (bool other = true; other;) {                   // (cards only go up, or left in their rows: this ends)
        other = false;
        Layout order = out;
        sortByPlace(order);
        for (const Cell& c : std::as_const(order)) {
            if (c.fixed || c.id == stays) continue;
            const int put = putAt(c);
            Cell to = leftOf(c);
            if (to != c && putAt(to) > put) to = c;
            bool found = false;
            for (int y = 0; y < c.y && !found; ++y)
                for (int x = 0; x + c.w <= columns && !found; ++x) {
                    Cell up = c;
                    up.x = x;
                    up.y = y;
                    if (!free(out, up) || putAt(up) > put) continue;
                    to = up;
                    found = true;
                }
            if (to == c) continue;
            out[indexOf(out, c.id)] = to;
            other = true;
        }
        out = tidy(out, columns);
        // The others are at their places: now the one that was put down, unless it is at the top beside some of them.
        const int at = other ? -1 : indexOf(out, stays);
        if (at < 0 || out.at(at).fixed) continue;
        const Cell put = out.at(at);
        if (put.y == 0 && std::any_of(out.cbegin(), out.cend(), [&put](const Cell& o) { return o.id != put.id && o.y < put.h; })) continue;
        const Cell to = leftOf(put);
        if (to == put) continue;
        out[at] = to;
        out = tidy(out, columns);
        other = true;
    }
    return out;
}

Layout narrowed(const Layout& l, int from, int to)
{
    // As they are read, each at the first place that has room. A card of half the width or more takes all of it, a
    // small one a third, the others half.
    Layout sorted = l, out;
    sortByPlace(sorted);
    for (Cell c : std::as_const(sorted)) {
        c.w = c.w * 2 >= from ? to : c.w * 6 <= from ? qMax(1, to / 3) : qMax(1, to / 2);
        c.fixed = false;                                // its cells there are others
        out = added(out, c, to);
    }
    // A gap beside a card with nothing next to it is given to it.
    for (Cell& c : out) {
        Cell wide = c;
        while (wide.x + wide.w < to) {
            ++wide.w;
            if (!free(out, wide)) {
                --wide.w;
                break;
            }
        }
        c = wide;
    }
    return inOrderOf(l, out);
}

QStringList toText(const Layout& l)
{
    QStringList out;
    for (const Cell& c : l) out << QStringLiteral("%1=%2,%3,%4,%5").arg(c.id).arg(c.x).arg(c.y).arg(c.w).arg(c.h);
    return out;
}

Layout fromText(const QStringList& text, int columns)
{
    Layout out;
    for (const QString& line : text) {
        const QStringList n = line.section(QLatin1Char('='), 1).split(QLatin1Char(','));
        Cell c;
        c.id = line.section(QLatin1Char('='), 0, 0);
        if (c.id.isEmpty() || n.size() != 4 || indexOf(out, c.id) >= 0) continue;
        bool ok[4];
        c.x = n.at(0).toInt(&ok[0]);
        c.y = n.at(1).toInt(&ok[1]);
        c.w = n.at(2).toInt(&ok[2]);
        c.h = n.at(3).toInt(&ok[3]);
        if (!ok[0] || !ok[1] || !ok[2] || !ok[3]) continue;
        inside(c, columns);
        out << c;
    }
    return out;
}

}  // namespace core::grid
