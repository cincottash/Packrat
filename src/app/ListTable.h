// The app's lists (videos, staging files, torrents, server files, files to send, devices, proxy hosts), all alike:
// - Select like File Explorer: click, Ctrl, Shift, and a selection box dragged from anywhere in the list, the empty
//   space below and beside the rows included. A row reaches across the whole list, also past its last column.
// - The row under the pointer gets a faint tint of the accent colour, in any column.
// - Every column's width can be dragged and its heading moved; a click on a heading sorts by it (the first click
//   the way that column is most useful: newest, largest and longest first, names A to Z), again for the other way
//   round. Widths, order and sort are kept in the settings as soon as they change.
// - The columns fit themselves to what is in them, as Excel's AutoFit (the user, 2026-12-29): a value longer than the
//   column makes it wider, up to a limit for long texts. A column whose edge was dragged keeps that width; a
//   double-click on the edge fits it to its contents again, Fit Columns to Contents (a right-click on the headings)
//   fits them all.
// - One wide column (the name or title) takes the list's spare width until its own edge is dragged; Reset Column
//   Widths (a right-click on the headings) and View > Reset View Options bring that back.
// - A dragged edge stays under the pointer, as in Excel and File Explorer: the columns before it don't move, the ones
//   after it are pushed along, and nothing is fitted meanwhile, also when the values change (a torrent list does every
//   second), nor when it's let go. What is then too much or too little for the window stays so until the window's own
//   width changes: that uses it up first.
// - In a narrow list the other columns give way first: down to what their headings and values need, then (names and
//   other long texts) to the least set for them. With more room they get their own widths back, which are the ones
//   kept. The list scrolls sideways only when even that doesn't fit. A shortened text is shown whole when hovered.
// - Rows never move under the pointer: after the values change, the list is sorted again only once the pointer
//   is off it.
#pragma once

#include <QHash>
#include <QItemSelectionModel>
#include <QSet>
#include <QStyledItemDelegate>
#include <QTableView>
#include <QTimer>
#include <functional>

class QHeaderView;
class QMenu;
class QRubberBand;
class QSortFilterProxyModel;

struct ListColumns {
    QString key;                         // the list's name in Settings::tablesKeepWidths ("youtube", "torrents"...)
    QList<int> widths;                   // each column's width at the start and after a reset (logical order)
    int fill = -1;                       // the column that takes the spare width; -1: none
    int fillMin = 200;                   // the other columns give way before it gets narrower than this
    int minWidth = 50;                   // the narrowest any column can be dragged
    int sortColumn = 0;                  // the sort at the start and after View > Reset View Options
    Qt::SortOrder sortOrder = Qt::AscendingOrder;
    // How narrow the other columns may get by themselves (logical order): a width, their longer texts then shortened;
    // 0 or missing: never narrower than their heading and values.
    QList<int> least = {};
    // Where even that isn't enough, these go away, the first named first, and come back with more room: a list in a small
    // window shows its name and its status, not half of all columns and a scroll bar.
    QList<int> goFirst = {};
    // The longest text a column shows now and then ("● Restarting…"): room for it from the start, so that the columns don't
    // jump with every change of a status.
    QHash<int, QString> longest = {};
    // The widest a column gets by itself for its values, where the usual limit would take the name's room.
    QHash<int, int> most = {};
};

class ListTable : public QTableView {
    Q_OBJECT
    Q_PROPERTY(int rightReserve READ rightReserve)
public:
    explicit ListTable(QWidget* parent = nullptr);

    // Set after setModel(). state: the header's saved state (widths, order, sort), kept up to date from now on;
    // keepWidths: the lists whose wide column keeps a dragged width (this one is in it after its edge is dragged).
    void setColumns(const ListColumns& columns, QByteArray* state, QStringList* keepWidths);
    void resetColumns(bool sortToo = true);   // widths and order as at the start, fitting on; with the sort too
    void fitToContents(int column);           // as wide as its heading and values (the wide column: the spare width)
    void fitAllToContents();
    bool isNeverCut(int column) const { return column != m_cols.fill && m_cols.fill >= 0 && m_cols.least.value(column, 0) <= 0; }   // by the list itself
    bool isDragged(int column) const { return m_dragged.contains(column); }   // keeps the width it was given by hand
    QMenu* headerMenu();                      // the headings' right-click menu (built anew; the caller shows it)
    bool fitsWidth() const { return m_fit; }  // the wide column takes the spare width
    static int headingWidth(const QHeaderView* header, int column);   // of the heading's words
    // Columns that aren't there: turned off, or with nothing to say in what is shown now. (Not the wide one.)
    // early: columns of goFirst that already go when the wide one would get narrower than the width given here.
    void setAbsent(const QSet<int>& columns, const QHash<int, int>& early = {});
    const QSet<int>& absent() const { return m_absent; }
    bool isAway(int column) const { return m_away.contains(column); }   // no room for it now
    void refit() { valuesChanged(); }         // values changed without the model saying so
    std::function<void(QMenu*)> onHeaderMenu; // more in the headings' menu
    void fitColumns();
    int othersWidth() const;                  // the columns beside the wide one: their own widths together ...
    int othersLeast() const;                  // ... and as narrow as they get by themselves
    void keepState();                         // the header's state into the settings (pages: before the app closes)
    // Room kept free on the right of the columns (for a preview drawn there), worked out from the list's width.
    void setRightReserve(std::function<int(int viewportWidth)> reserve);
    int rightReserve() const;

    // The rows are painted by the list's own delegate, their colors too: nothing is added beside the last column.
    void setOwnRows(bool on) { m_ownRows = on; }

    bool selecting() const { return m_band != nullptr && m_active; }
    int hoverRow() const { return m_hover; }  // the row under the pointer (-1: none)
    bool pointerOver() const;                 // the pointer is over the list (a re-sort waits)
    bool resortPending() const { return m_resortPending; }
    void setResortDelay(int ms) { m_resortDelay = ms; }
    void resortNow();                         // sort and filter again with the latest values

signals:
    void hoveredRow(int row);                 // the pointer is over this row (any column); -1: over none
    void columnsChanged();                    // a width, the order or the sort changed (save the settings)

protected:
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    bool viewportEvent(QEvent* e) override;
    void scrollContentsBy(int dx, int dy) override;
    void paintEvent(QPaintEvent* e) override;
    void updateGeometries() override;
    void resizeEvent(QResizeEvent* e) override;
    void selectionChanged(const QItemSelection& now, const QItemSelection& before) override;
    bool eventFilter(QObject* watched, QEvent* e) override;   // the headings: an edge held down

private:
    static constexpr int kHeadRound = 5;      // px, as QHeaderView in Themes.cpp
    void placeHeadEnd();
    QWidget* m_headEnd = nullptr;
    int m_barFrom = 0;                        // where the scroll bar begins, under the band of the headings
    QPoint contentPos(QPoint viewportPos) const;
    int columnsRight() const;                 // the viewport x where the last column ends
    QPoint intoColumns(QPoint viewportPos) const;
    void updateBand();
    void setHover(int row);
    void setFit(bool on);
    void giveWay(int room);                   // the columns that can be missed, away or back
    void allBack();
    void takeWidths();
    int contentWidth(int column) const;       // of its heading and values
    int grown(int column) const;              // its own width, or more when its values need it
    int valuesNeed(int column) const;
    void setDragged(int column, bool on);     // kept in the settings, beside the wide column's
    int leastOf(int column) const;
    void valuesChanged(int first = 0, int last = -1);   // in these columns (-1: all)
    void applyHeaderModes();
    void settle();                            // the widths shown now stay, whatever the list has room for
    int shownWidth() const;                   // all columns together, as they are now
    void scheduleResort();

    // Selection box and hover
    QRubberBand* m_band = nullptr;
    bool m_pressed = false, m_active = false;
    QPoint m_origin;                     // content coordinates
    QPoint m_last;                       // viewport coordinates of the pointer
    QItemSelection m_before;             // kept when Ctrl or Shift is held: the box adds to it
    QTimer m_scroll;                     // scrolls while the box is dragged past the top or bottom edge
    int m_hover = -1;
    bool m_pointerInside = false;
    bool m_ownRows = false;

    // Columns
    ListColumns m_cols;
    QByteArray* m_state = nullptr;
    QStringList* m_keep = nullptr;
    QList<int> m_want;                   // each column's own width (logical order), also while it's narrowed
    mutable QHash<int, int> m_need;      // contentWidth(), worked out once until the values change
    mutable QHash<int, int> m_grown;     // the width a column has grown to: a little less need doesn't move it back
    QSet<int> m_dragged;                 // given a width by hand: neither widened nor narrowed by the list
    QSet<int> m_away;                    // hidden by the list itself: no room
    QHash<int, int> m_early;
    QSet<int> m_absent;
    QTimer m_refit;
    bool m_fit = false;
    bool m_fitting = false;              // the list sizes its wide column itself
    bool m_edgeDown = false;             // the mouse button is down on the headings
    bool m_edgeMoved = false;            // ... and has changed a width
    int m_scrolled = 0;                  // how far the list was scrolled sideways then
    bool m_hold = false;                 // after a drag: the widths stay as they are, until the list's own width changes
    int m_slack = 0;                     // after a drag: this much wider (or narrower) than the list
    int m_room = -1;                     // the list's width at the last fitting
    bool m_loading = false;              // widths, order or sort being put back
    std::function<int(int)> m_reserve;

    // Sorting again once the pointer is off the list
    QSortFilterProxyModel* m_proxy = nullptr;
    QTimer m_resort;
    int m_resortDelay = 500;
    bool m_resortPending = false;
};

// A color of the theme as it is on a chosen row: moved until it can be read there (a gray on a gray-green in some themes).
QColor onChosen(const QColor& c, bool chosen = true);

// Paints the hover tint under a cell of the hovered row: the theme's accent, faint, so it reads as "here" and never
// as "selected". A delegate of its own for a column derives from it and draws the cell in paintCell().
class HoverDelegate : public QStyledItemDelegate {
public:
    explicit HoverDelegate(ListTable* table) : QStyledItemDelegate(table), m_table(table) {}
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const final;

protected:
    virtual void paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const
    {
        QStyledItemDelegate::paint(p, o, i);
    }
    ListTable* m_table;
};
