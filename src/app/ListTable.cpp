#include "ListTable.h"

#include "FileViews.h"
#include "TerminalScreen.h"

#include <QApplication>
#include <QCursor>
#include <QHeaderView>
#include <QHelpEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QRubberBand>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSortFilterProxyModel>
#include <QToolTip>

#include <algorithm>
#include <numeric>
#include <utility>

namespace {
constexpr int kArrow = 14;        // the sort arrow beside a heading's words, with its gap

// The headings: which one the list is sorted by is shown right beside its words (after them; before them where they are
// aligned to the right), in every width of the column.
class ListHeader : public QHeaderView {
public:
    explicit ListHeader(QWidget* parent) : QHeaderView(Qt::Horizontal, parent) {}

protected:
    void paintSection(QPainter* p, const QRect& r, int i) const override
    {
        if (!isSortIndicatorShown() || sortIndicatorSection() != i || !model()) {
            QHeaderView::paintSection(p, r, i);
            return;
        }
        const QVariant set = model()->headerData(i, Qt::Horizontal, Qt::TextAlignmentRole);
        const Qt::Alignment way = set.isValid() ? Qt::Alignment(set.toInt()) : defaultAlignment();
        const bool right = way & Qt::AlignRight, middle = way & Qt::AlignHCenter;
        int words = ListTable::headingWidth(this, i);
        QRect in = r;                                     // too narrow for both: the words are shortened, not the arrow
        if (words + 16 + kArrow > r.width()) right ? in.setLeft(r.left() + kArrow) : in.setRight(r.right() - kArrow);
        words = qMin(words, in.width() - 16);
        p->save();
        QHeaderView::paintSection(p, in, i);
        p->restore();
        const qreal x = right ? in.right() - 10 - words - 6 - 8 : middle ? in.center().x() + words / 2 + 6 : in.left() + 10 + words + 6;
        const bool up = sortIndicatorOrder() == Qt::AscendingOrder;
        const qreal y = r.center().y() + 2;
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        p->setPen(QPen(palette().color(QPalette::PlaceholderText), 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p->drawPolyline(QPolygonF{{x, y + (up ? 2 : -2)}, {x + 4, y + (up ? -2 : 2)}, {x + 8, y + (up ? 2 : -2)}});
        p->restore();
    }
};
}  // namespace

constexpr int kFillLeast = 140;   // the wide column in a narrow list: at least; below it the list scrolls sideways
constexpr int kGrowMost = 420;    // a column widened for its values: at most (a double-click on its edge: any width)
constexpr int kSteady = 24;       // values that need this much less than before leave the column as it is

QColor onChosen(const QColor& c, bool chosen) { return chosen ? TerminalScreen::readable(c, fileviews::chosenColor(QApplication::palette())) : c; }

void HoverDelegate::paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& i) const
{
    // Rows are selected whole, so no focus frame around the one cell clicked last (a faint box around a word such
    // as "Deleted" in the Status column, 2026-12-20).
    QStyleOptionViewItem o(option);
    o.state &= ~QStyle::State_HasFocus;
    // Shortened in the middle: names and paths only. A size or a status dragged narrow keeps its start ("1.4…").
    if (m_table->isNeverCut(i.column())) o.textElideMode = Qt::ElideRight;
    if (i.row() == m_table->hoverRow() && !m_table->selecting()) {
        QColor c = QApplication::palette().color(QPalette::Highlight);   // (a list's own may be a softer one)
        const bool selected = o.state & QStyle::State_Selected;
        if (!selected) {
            c.setAlphaF(0.22);
            p->fillRect(o.rect, c);
        }
        paintCell(p, o, i);
        if (selected) {                      // a chosen row: a little stronger
            c.setAlphaF(0.10);
            p->fillRect(o.rect, c);
        }
        return;
    }
    paintCell(p, o, i);
}

ListTable::ListTable(QWidget* parent) : QTableView(parent)
{
    setItemDelegate(new HoverDelegate(this));
    setMouseTracking(true);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    setSelectionBehavior(QAbstractItemView::SelectRows);
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setAlternatingRowColors(false);                            // (no stripes: only some themes showed them)
    setShowGrid(false);
    setWordWrap(false);
    setHorizontalHeader(new ListHeader(this));
    horizontalHeader()->setSortIndicatorShown(true);
    horizontalHeader()->setSectionsClickable(true);
    horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    verticalHeader()->hide();
    verticalHeader()->setDefaultSectionSize(30);
    horizontalHeader()->setHighlightSections(false);
    horizontalHeader()->setTextElideMode(Qt::ElideRight);
    horizontalHeader()->viewport()->installEventFilter(this);
    m_scroll.setInterval(30);
    connect(&m_scroll, &QTimer::timeout, this, [this] {
        if (!m_active) return;
        const int h = viewport()->height(), edge = 12;
        int step = 0;
        if (m_last.y() < edge) step = -qMax(4, (edge - m_last.y()) / 2);
        else if (m_last.y() > h - edge) step = qMax(4, (m_last.y() - (h - edge)) / 2);
        if (!step) return;
        QScrollBar* bar = verticalScrollBar();
        const int before = bar->value();
        bar->setValue(before + step);
        if (bar->value() != before) updateBand();
    });
    m_resort.setSingleShot(true);
    connect(&m_resort, &QTimer::timeout, this, [this] {
        if (!m_resortPending) return;
        if (pointerOver()) {   // never re-order the rows under the pointer: try again a little later
            m_resort.start(m_resortDelay);
            return;
        }
        resortNow();
    });
    m_refit.setSingleShot(true);
    m_refit.setInterval(120);
    connect(&m_refit, &QTimer::timeout, this, &ListTable::fitColumns);
}

// ---------------------------------------------------------------------------------------------------------------
// Columns

void ListTable::setColumns(const ListColumns& columns, QByteArray* state, QStringList* keepWidths)
{
    m_cols = columns;
    m_state = state;
    m_keep = keepWidths;
    m_fit = m_cols.fill >= 0 && !(m_keep && m_keep->contains(m_cols.key));

    // Values that change don't re-order the rows at once (they'd move under the pointer): see scheduleResort().
    m_proxy = qobject_cast<QSortFilterProxyModel*>(model());
    if (m_proxy) {
        m_proxy->setDynamicSortFilter(false);
        if (QAbstractItemModel* src = m_proxy->sourceModel()) {
            connect(src, &QAbstractItemModel::dataChanged, this, &ListTable::scheduleResort);
            connect(src, &QAbstractItemModel::rowsInserted, this, &ListTable::scheduleResort);
            connect(src, &QAbstractItemModel::rowsRemoved, this, &ListTable::scheduleResort);
        }
    }
    if (const QAbstractItemModel* shown = model()) {
        connect(shown, &QAbstractItemModel::dataChanged, this, [this](const QModelIndex& a, const QModelIndex& b) { valuesChanged(a.column(), b.column()); });
        connect(shown, &QAbstractItemModel::rowsInserted, this, [this] { valuesChanged(); });
        connect(shown, &QAbstractItemModel::rowsRemoved, this, [this] { valuesChanged(); });
        connect(shown, &QAbstractItemModel::modelReset, this, [this] {
            m_grown.clear();   // another folder, another list: fitted to it from the start
            valuesChanged();
        });
        connect(shown, &QAbstractItemModel::layoutChanged, this, [this] { valuesChanged(); });
    }

    QHeaderView* hh = horizontalHeader();
    m_loading = true;
    hh->setMinimumSectionSize(m_cols.minWidth);
    for (int i = 0; i < m_cols.widths.size() && i < hh->count(); ++i)
        hh->resizeSection(i, i == m_cols.fill ? qMax(m_cols.fillMin, m_cols.widths.at(i)) : m_cols.widths.at(i));
    setSortingEnabled(true);
    sortByColumn(m_cols.sortColumn, m_cols.sortOrder);
    if (m_state && !m_state->isEmpty() && hh->restoreState(*m_state)) {
        // A state saved before the lists worked this way had the last column stretching to the list's edge: that
        // width (often most of the list) isn't a choice, so it goes back to the column's own.
        if (hh->stretchLastSection()) {
            hh->setStretchLastSection(false);
            const int last = hh->logicalIndex(hh->count() - 1);
            if (last >= 0 && last < m_cols.widths.size() && last != m_cols.fill) hh->resizeSection(last, m_cols.widths.at(last));
        }
        const int sorted = hh->sortIndicatorSection();
        if (sorted >= 0 && sorted < hh->count()) sortByColumn(sorted, hh->sortIndicatorOrder());
        else sortByColumn(m_cols.sortColumn, m_cols.sortOrder);
    }
    applyHeaderModes();
    allBack();
    takeWidths();
    m_dragged.clear();
    if (m_keep && !m_cols.key.isEmpty())
        for (int i = 0; i < hh->count(); ++i)
            if (i != m_cols.fill && m_want.at(i) >= m_cols.minWidth && m_keep->contains(QStringLiteral("%1:%2").arg(m_cols.key).arg(i))) m_dragged.insert(i);
    for (int i = 0; i < m_want.size(); ++i)   // kept as a column of no width: its own one again
        if (m_want.at(i) < m_cols.minWidth) m_want[i] = m_cols.widths.value(i, m_cols.minWidth);
    m_loading = false;

    // A double-click on a heading's edge fits the column to its contents (Qt's own way would count as a drag, and
    // leaves room for a sort arrow beside the text).
    disconnect(hh, &QHeaderView::sectionHandleDoubleClicked, this, nullptr);
    connect(hh, &QHeaderView::sectionHandleDoubleClicked, this, &ListTable::fitToContents);
    connect(hh, &QHeaderView::sectionResized, this, [this](int section, int before, int width) {
        // (0: away or back, not dragged. When the rows are sorted again, Qt hides the hidden columns once more and says so like this.)
        if (m_loading || m_fitting || before <= 0 || width <= 0) return;
        if (section >= 0 && section < m_want.size()) m_want[section] = width;
        setDragged(section, true);
        if (section == m_cols.fill) setFit(false);   // dragged by hand: that width stays
        if (m_edgeDown) {   // the rest when it's let go
            m_edgeMoved = true;
            return;
        }
        settle();
        keepState();
        emit columnsChanged();
    });
    connect(hh, &QHeaderView::sectionMoved, this, [this] {
        if (m_loading) return;
        keepState();
        emit columnsChanged();
    });
    connect(hh, &QHeaderView::sortIndicatorChanged, this, [this] {
        valuesChanged();   // the arrow is in another heading
        if (m_loading) return;
        keepState();
        emit columnsChanged();
    });
    // A click on a heading: the list starts at its top in the new order.
    connect(hh, &QHeaderView::sectionClicked, this, [this] { scrollToTop(); });
    hh->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(hh, &QWidget::customContextMenuRequested, this, [this, hh](const QPoint& at) {
        QMenu* m = headerMenu();
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->popup(hh->viewport()->mapToGlobal(at));
    });
    fitColumns();
}

void ListTable::applyHeaderModes()
{
    QHeaderView* hh = horizontalHeader();
    hh->setSectionResizeMode(QHeaderView::Interactive);   // every column can be dragged, none stretches
    hh->setStretchLastSection(false);
    hh->setSectionsMovable(true);
    hh->setFirstSectionMovable(true);
    hh->setSectionsClickable(true);
    hh->setSortIndicatorShown(true);
    hh->setMinimumSectionSize(m_cols.minWidth);
    hh->setHighlightSections(false);
}

void ListTable::resetColumns(bool sortToo)
{
    QHeaderView* hh = horizontalHeader();
    m_loading = true;
    allBack();
    for (int i = 0; i < hh->count(); ++i)
        if (hh->visualIndex(i) != i) hh->moveSection(hh->visualIndex(i), i);
    for (int i = 0; i < m_cols.widths.size() && i < hh->count(); ++i)
        hh->resizeSection(i, i == m_cols.fill ? qMax(m_cols.fillMin, m_cols.widths.at(i)) : m_cols.widths.at(i));
    if (sortToo) sortByColumn(m_cols.sortColumn, m_cols.sortOrder);
    applyHeaderModes();
    takeWidths();
    for (int i = 0; i < hh->count(); ++i) setDragged(i, false);
    m_grown.clear();
    m_hold = false;
    m_slack = 0;
    m_loading = false;
    setFit(m_cols.fill >= 0);
    fitColumns();
    keepState();
    emit columnsChanged();
}

void ListTable::fitToContents(int column)
{
    if (column < 0 || column >= m_want.size()) return;
    m_need.remove(column);
    m_grown.remove(column);
    setDragged(column, false);
    if (column == m_cols.fill) {
        // The room the other columns leave, as they are now. Only this column changes; when they leave too little, all
        // are fitted again.
        setFit(true);
        const int left = viewport()->width() - rightReserve() - (shownWidth() - horizontalHeader()->sectionSize(column));
        m_hold = false;
        m_slack = 0;
        if (left >= kFillLeast) {
            m_fitting = true;
            horizontalHeader()->resizeSection(column, left);
            m_fitting = false;
            settle();
        } else {
            fitColumns();
        }
    } else {
        // More than the limit for a column widened by itself: a width of its own, as if dragged there.
        const int need = contentWidth(column);
        m_want[column] = qMin(need, qMax(viewport()->width(), kGrowMost));
        if (need > kGrowMost) setDragged(column, true);
        m_fitting = true;   // (this column's edge moves, the others keep their widths)
        horizontalHeader()->resizeSection(column, m_want.at(column));
        m_fitting = false;
        settle();
    }
    keepState();
    emit columnsChanged();
}

void ListTable::fitAllToContents()
{
    m_need.clear();
    m_grown.clear();
    for (int i = 0; i < m_want.size(); ++i) {
        setDragged(i, false);
        if (i != m_cols.fill) m_want[i] = qMin(contentWidth(i), kGrowMost);
    }
    if (m_cols.fill >= 0) setFit(true);
    m_hold = false;
    m_slack = 0;
    fitColumns();
    keepState();
    emit columnsChanged();
}

int ListTable::shownWidth() const
{
    const QHeaderView* hh = horizontalHeader();
    int sum = 0;
    for (int i = 0; i < hh->count(); ++i)
        if (!hh->isSectionHidden(i)) sum += hh->sectionSize(i);
    return sum;
}

void ListTable::settle()
{
    m_room = viewport()->width() - rightReserve();
    m_slack = m_cols.fill >= 0 ? shownWidth() - m_room : 0;
    m_hold = true;
}

// An edge is dragged from the button's press to its release: nothing else sizes a column in between.
bool ListTable::eventFilter(QObject* watched, QEvent* e)
{
    if (watched == horizontalHeader()->viewport()) {
        if (e->type() == QEvent::MouseButtonPress && static_cast<QMouseEvent*>(e)->button() == Qt::LeftButton) {
            m_edgeDown = true;
            m_edgeMoved = false;
            m_scrolled = horizontalScrollBar()->value();
        } else if (e->type() == QEvent::MouseMove && m_edgeDown && static_cast<QMouseEvent*>(e)->position().x() < 0) {
            // A quick drag out of the list: Qt leaves out moves left of it, and the column stayed at a width on the way.
            auto* move = static_cast<QMouseEvent*>(e);
            QMouseEvent atEdge(move->type(), QPointF(0, move->position().y()), move->globalPosition(), move->button(), move->buttons(), move->modifiers(), move->pointingDevice());
            QApplication::sendEvent(watched, &atEdge);
            return true;
        } else if (e->type() == QEvent::MouseButtonRelease && static_cast<QMouseEvent*>(e)->button() == Qt::LeftButton && m_edgeDown) {
            m_edgeDown = false;
            if (m_edgeMoved) {
                m_edgeMoved = false;
                settle();
                keepState();
                updateGeometries();
                emit columnsChanged();
            }
            m_refit.start();   // what changed meanwhile
        }
    }
    return QTableView::eventFilter(watched, e);
}

// Scrolled sideways, and a column made narrower: the list would scroll back, and the edge leave the pointer.
// The band of the headings goes on over the scroll bar: it ended before it, with a notch in the list's corner.
void ListTable::placeHeadEnd()
{
    QScrollBar* bar = verticalScrollBar();
    const int high = horizontalHeader()->isHidden() ? 0 : horizontalHeader()->height();
    const bool on = high > 0 && bar->isVisibleTo(this) && objectName() != QLatin1String("files");     // (the Files page's list has no such band)
    if (on && !m_headEnd) {
        m_headEnd = new QWidget(this);
        m_headEnd->setObjectName(QStringLiteral("headEnd"));
        m_headEnd->setAttribute(Qt::WA_StyledBackground);
        m_headEnd->setAttribute(Qt::WA_TransparentForMouseEvents);
    }
    if (const int above = on ? high : 0; above != m_barFrom) {
        m_barFrom = above;
        bar->setStyleSheet(above > 0 ? QStringLiteral("QScrollBar:vertical { margin-top: %1px; }").arg(above) : QString());
    }
    if (!m_headEnd) return;
    const QRect in = contentsRect();
    const int left = horizontalHeader()->geometry().right() + 1 - kHeadRound;     // over the round corner of the headings
    m_headEnd->setGeometry(left, horizontalHeader()->y(), in.right() + 1 - left, high);
    m_headEnd->setVisible(on);
    if (on) m_headEnd->raise();
}

void ListTable::resizeEvent(QResizeEvent* e)
{
    QTableView::resizeEvent(e);
    placeHeadEnd();
}

void ListTable::updateGeometries()
{
    QTableView::updateGeometries();
    placeHeadEnd();
    QScrollBar* bar = horizontalScrollBar();
    if (!m_edgeDown || !m_edgeMoved || bar->maximum() >= m_scrolled) return;
    bar->setMaximum(m_scrolled);
    bar->setValue(m_scrolled);
}

void ListTable::setDragged(int column, bool on)
{
    if (on) m_dragged.insert(column);
    else m_dragged.remove(column);
    if (!m_keep || m_cols.key.isEmpty() || column == m_cols.fill) return;   // (the wide column's is setFit())
    const QString name = QStringLiteral("%1:%2").arg(m_cols.key).arg(column);
    if (!on) m_keep->removeAll(name);
    else if (!m_keep->contains(name)) m_keep->append(name);
}

QMenu* ListTable::headerMenu()
{
    auto* m = new QMenu(this);
    QAction* fit = m->addAction(QStringLiteral("Fit Columns to Contents"), this, &ListTable::fitAllToContents);
    fit->setObjectName(QStringLiteral("fitColumns"));
    QAction* reset = m->addAction(QStringLiteral("Reset Column Widths"), this, [this] { resetColumns(false); });
    reset->setObjectName(QStringLiteral("resetColumns"));
    if (onHeaderMenu) onHeaderMenu(m);
    return m;
}

void ListTable::setFit(bool on)
{
    on = on && m_cols.fill >= 0;
    m_fit = on;
    if (!m_keep || m_cols.key.isEmpty()) return;
    if (on) m_keep->removeAll(m_cols.key);
    else if (!m_keep->contains(m_cols.key)) m_keep->append(m_cols.key);
}

void ListTable::setRightReserve(std::function<int(int)> reserve)
{
    m_reserve = std::move(reserve);
    fitColumns();
    viewport()->update();
}

int ListTable::rightReserve() const { return m_reserve ? qMax(0, m_reserve(viewport()->width())) : 0; }

// The widths shown are the columns' own from now on.
void ListTable::takeWidths()
{
    const QHeaderView* hh = horizontalHeader();
    const QList<int> was = std::exchange(m_want, {});
    for (int i = 0; i < hh->count(); ++i) m_want << (hh->isSectionHidden(i) && i < was.size() ? was.at(i) : hh->sectionSize(i));
}

// Kept with the header's state, but not a choice: after a start all are there until there is too little room.
void ListTable::allBack()
{
    for (int c : std::as_const(m_cols.goFirst))
        if (c < horizontalHeader()->count()) horizontalHeader()->setSectionHidden(c, m_absent.contains(c));
    m_away.clear();
}

void ListTable::setAbsent(const QSet<int>& columns, const QHash<int, int>& early)
{
    QHeaderView* hh = horizontalHeader();
    bool same = columns == m_absent && early == m_early;
    for (int c = 0; same && c < hh->count(); ++c) same = hh->isSectionHidden(c) == (columns.contains(c) || m_away.contains(c));
    if (same) return;
    m_absent = columns;
    m_early = early;
    m_away.clear();
    const bool fitting = std::exchange(m_fitting, true);   // not widths given by hand
    for (int c = 0; c < hh->count(); ++c)
        if (c != m_cols.fill) hh->setSectionHidden(c, columns.contains(c));
    m_fitting = fitting;
    m_hold = false;
    m_slack = 0;
    m_need.clear();
    fitColumns();
}

void ListTable::giveWay(int room)
{
    if (m_cols.goFirst.isEmpty()) return;
    QHeaderView* hh = horizontalHeader();
    QSet<int> away;
    const auto need = [&](int column) {
        const int name = qMax(m_cols.fillMin, m_early.value(column));
        int sum = m_fit ? name : qMin(name, m_want.value(m_cols.fill));
        for (int i = 0; i < m_want.size(); ++i)
            if (i != m_cols.fill && !away.contains(i) && (!hh->isSectionHidden(i) || m_away.contains(i))) sum += leastOf(i);   // (hidden, but not by the list: by its page)
        return sum;
    };
    for (int c : std::as_const(m_cols.goFirst)) {
        if (need(c) <= room) break;
        if (!m_absent.contains(c)) away.insert(c);
    }
    if (away == m_away) return;
    const bool fitting = std::exchange(m_fitting, true);   // not a width given by hand
    for (int c : std::as_const(m_cols.goFirst))
        if (c < hh->count()) hh->setSectionHidden(c, away.contains(c) || m_absent.contains(c));
    m_fitting = fitting;
    m_away = away;
}

int ListTable::headingWidth(const QHeaderView* header, int column)
{
    QFont f = header->font();
    if (!header->parentWidget() || header->parentWidget()->objectName() != QLatin1String("files")) f.setWeight(QFont::DemiBold);   // (Themes.cpp)
    return QFontMetrics(f).horizontalAdvance(header->model()->headerData(column, Qt::Horizontal).toString());
}

int ListTable::contentWidth(int column) const
{
    auto it = m_need.constFind(column);
    if (it == m_need.constEnd()) {
        // The heading's text and its padding (Themes.cpp), and the arrow in the column the list is sorted by: the
        // heading's own size hint keeps up to 25 px for an arrow in every column, which the names can have instead.
        const int heading = headingWidth(horizontalHeader(), column) + 22 + (horizontalHeader()->sortIndicatorSection() == column ? kArrow : 0);
        // Not less than a column can be: the header makes it that wide anyway, and the last one ended outside the list.
        int values = sizeHintForColumn(column);
        if (const QString longest = m_cols.longest.value(column); !longest.isEmpty()) values = qMax(values, fontMetrics().horizontalAdvance(longest) + 20);
        it = m_need.insert(column, qMax(m_cols.minWidth, qMax(heading, values)));
    }
    return *it;
}

// A column that wasn't dragged is as wide as its values need: its own width at least; names and other long texts up
// to half as much again. Numbers that change all the time (a speed) don't make it jump to and fro.
int ListTable::grown(int column) const
{
    const int own = m_want.value(column);
    if (m_dragged.contains(column) || column == m_cols.fill) return own;
    const int most = m_cols.most.contains(column) ? qMax(own, m_cols.most.value(column)) : m_cols.least.value(column, 0) > 0 ? qMax(own, qMin(kGrowMost, own * 3 / 2)) : qMax(own, kGrowMost);
    int now = qBound(own, contentWidth(column), most);
    const int before = m_grown.value(column, 0);
    if (now < before && before - now < kSteady) now = before;
    m_grown.insert(column, now);
    return now;
}

// What a column's heading and values need, up to the width it has.
int ListTable::valuesNeed(int column) const
{
    if (m_dragged.contains(column)) return m_want.value(column);
    return qMin(grown(column), contentWidth(column));
}

int ListTable::leastOf(int column) const
{
    const int least = m_cols.least.value(column, 0);
    if (m_dragged.contains(column)) return m_want.value(column);
    if (least <= 0) return contentWidth(column);   // a number or a date is never cut off
    return qMin(qMax(least, m_cols.minWidth), m_want.value(column));
}

int ListTable::othersWidth() const
{
    int sum = 0;
    for (int i = 0; i < m_want.size(); ++i)
        if (i != m_cols.fill && !horizontalHeader()->isSectionHidden(i)) sum += grown(i);
    return sum;
}

int ListTable::othersLeast() const
{
    int sum = 0;
    for (int i = 0; i < m_want.size(); ++i)
        if (i != m_cols.fill && !horizontalHeader()->isSectionHidden(i)) sum += leastOf(i);
    return sum;
}

// New values can need more room than the ones before (a status such as "Downloading"): fitted again soon.
void ListTable::valuesChanged(int first, int last)
{
    if (last < 0) m_need.clear();
    for (int i = first; i <= last; ++i) m_need.remove(i);
    if (!m_refit.isActive()) m_refit.start();
}

void ListTable::fitColumns()
{
    QHeaderView* hh = horizontalHeader();
    const int fill = m_cols.fill;
    if (m_edgeDown) return;   // (looked at again when it's let go)
    if (m_loading || m_fitting || !model() || fill >= hh->count() || m_want.size() != hh->count()) return;
    if (fill < 0) {   // no wide column: each one as its values need
        m_fitting = true;
        for (int i = 0; i < m_want.size(); ++i)
            if (!hh->isSectionHidden(i) && hh->sectionSize(i) != grown(i)) hh->resizeSection(i, grown(i));
        m_fitting = false;
        return;
    }
    int room = viewport()->width() - rightReserve();
    const int more = m_room < 0 ? 0 : room - m_room;
    m_room = room;
    if (m_hold && more == 0) {
        // Widths given by hand stay. Only a number that no longer fits its column gets the room it needs.
        m_fitting = true;
        for (int i = 0; i < m_want.size(); ++i) {
            if (i == fill || hh->isSectionHidden(i) || m_dragged.contains(i) || m_cols.least.value(i, 0) > 0) continue;
            const int need = qMin(contentWidth(i), kGrowMost);
            if (need <= hh->sectionSize(i)) continue;
            m_slack += need - hh->sectionSize(i);
            hh->resizeSection(i, need);
        }
        m_fitting = false;
        return;
    }
    m_hold = false;
    if (m_slack > 0 && more > 0) m_slack = qMax(0, m_slack - more);
    if (m_slack < 0 && more < 0) m_slack = qMin(0, m_slack - more);
    room += m_slack;
    // The strip kept free at the right depends on the columns in view: when some of them come back (or go), it is asked for again.
    for (int pass = 0; pass < 3; ++pass) {
        const int others = othersWidth();
        giveWay(room);
        if (othersWidth() == others) break;
        m_room = viewport()->width() - rightReserve();
        room = m_room + m_slack;
    }
    QList<int> w = m_want;
    QList<int> beside;   // the columns beside the wide one
    for (int i = 0; i < w.size(); ++i)
        if (i != fill && !hh->isSectionHidden(i)) {
            beside << i;
            w[i] = grown(i);
        }
    auto sum = [&] { return std::accumulate(beside.cbegin(), beside.cend(), 0, [&](int s, int i) { return s + w.at(i); }); };
    // Narrows them by `over` px together, each by its share of what it can give.
    auto narrow = [&](int over, auto least) {
        int give = 0;
        for (int i : std::as_const(beside)) give += qMax(0, w.at(i) - least(i));
        over = qMin(over, give);
        for (int i : std::as_const(beside)) {
            const int can = qMax(0, w.at(i) - least(i));
            if (can <= 0) continue;
            const int cut = int(qint64(over) * can / give);   // of what's left each time: the last one leaves no gap
            w[i] -= cut;
            over -= cut;
            give -= can;
        }
    };
    int wide = m_fit ? m_cols.fillMin : w.at(fill);
    const int good = !m_fit || m_early.isEmpty() ? wide : qMax(wide, *std::max_element(m_early.cbegin(), m_early.cend()));
    if (sum() + good > room) narrow(sum() + good - room, [this](int i) { return valuesNeed(i); });
    // A wide column with a width given by hand gives way next, before the others' values are cut. (With more room it has it back.)
    if (!m_fit && sum() + wide > room) wide = qMax(qMin(wide, m_cols.fillMin), room - sum());
    const QList<int> whole = w;   // every value beside the wide column still whole
    if (sum() + wide > room) narrow(sum() + wide - room, [this](int i) { return leastOf(i); });
    const int left = room - sum();
    if (left >= qMin(kFillLeast, wide)) {
        if (m_fit) w[fill] = left;
        else w[fill] = qMin(w.at(fill), left);
    } else {   // too narrow for all of them: the list scrolls sideways, and only the wide column's texts are shortened
        w = whole;
        w[fill] = wide;
        // The columns in view are whole ones: the wide column takes what's left beside them, instead of the next
        // column being cut off at the list's edge.
        int end = 0;
        bool in = false;
        for (int v = 0; v < hh->count(); ++v) {
            const int i = hh->logicalIndex(v);
            if (hh->isSectionHidden(i)) continue;
            if (end + w.at(i) > room) break;
            end += w.at(i);
            in = in || i == fill;
        }
        if (in && m_fit) w[fill] += room - end;
    }
    bool changed = false;
    m_fitting = true;
    for (int i = 0; i < w.size(); ++i) {
        if (hh->isSectionHidden(i) || hh->sectionSize(i) == w.at(i)) continue;
        hh->resizeSection(i, w.at(i));
        changed = true;
    }
    m_fitting = false;
    if (changed) keepState();   // kept, but no reason to write the settings file
}

// The header's state, with the columns' own widths where the list has narrowed them.
void ListTable::keepState()
{
    if (!m_state) return;
    QHeaderView* hh = horizontalHeader();
    QList<QPair<int, int>> shown;
    const QSignalBlocker quiet(hh);
    for (int i = 0; i < m_want.size() && i < hh->count(); ++i) {
        if ((i == m_cols.fill && m_fit) || hh->isSectionHidden(i) || hh->sectionSize(i) == m_want.at(i)) continue;
        shown << qMakePair(i, hh->sectionSize(i));
        hh->resizeSection(i, m_want.at(i));
    }
    *m_state = hh->saveState();
    for (const auto& [i, px] : std::as_const(shown)) hh->resizeSection(i, px);
}

// ---------------------------------------------------------------------------------------------------------------
// Sorting again after the values change

void ListTable::scheduleResort()
{
    if (!m_proxy) return;
    m_resortPending = true;
    if (!m_resort.isActive()) m_resort.start(m_resortDelay);
}

bool ListTable::pointerOver() const
{
    return isVisible() && (underMouse() || viewport()->underMouse() || m_pointerInside || m_pressed);
}

void ListTable::resortNow()
{
    m_resort.stop();
    m_resortPending = false;
    if (!m_proxy) return;
    m_proxy->invalidate();   // filters and sorts again; the selection stays with its rows
}

// ---------------------------------------------------------------------------------------------------------------
// Selection box and hover

QPoint ListTable::contentPos(QPoint p) const { return p + QPoint(horizontalOffset(), verticalOffset()); }

int ListTable::columnsRight() const { return horizontalHeader()->length() - horizontalOffset(); }

// A point right of the last column, on a row: the same row's last column, so a click there acts on the row (rows
// reach across the whole list, as in File Explorer).
QPoint ListTable::intoColumns(QPoint p) const
{
    const int right = columnsRight();
    if (p.x() < right || right <= 0 || rowAt(p.y()) < 0) return p;
    return QPoint(right - 2, p.y());
}

void ListTable::mousePressEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton) {
        QTableView::mousePressEvent(e);
        return;
    }
    m_pressed = true;
    m_active = false;
    m_origin = contentPos(e->position().toPoint());
    m_last = e->position().toPoint();
    m_before = (e->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier)) ? selectionModel()->selection() : QItemSelection();
    const QPoint at = intoColumns(e->position().toPoint());
    if (at == e->position().toPoint()) {
        QTableView::mousePressEvent(e);
        return;
    }
    QMouseEvent moved(e->type(), at, e->globalPosition(), e->button(), e->buttons(), e->modifiers(), e->pointingDevice());
    QTableView::mousePressEvent(&moved);
    e->setAccepted(moved.isAccepted());
}

void ListTable::mouseMoveEvent(QMouseEvent* e)
{
    const QPoint p = e->position().toPoint();
    m_pointerInside = true;
    if (!m_pressed || !(e->buttons() & Qt::LeftButton)) {
        setHover(m_active ? -1 : rowAt(p.y()));
        QTableView::mouseMoveEvent(e);
        return;
    }
    m_last = p;
    if (!m_active) {
        if ((contentPos(p) - m_origin).manhattanLength() < QApplication::startDragDistance()) return;
        m_active = true;
        if (!m_band) m_band = new QRubberBand(QRubberBand::Rectangle, viewport());
        m_band->show();
        setHover(-1);
        m_scroll.start();
    }
    updateBand();
}

void ListTable::updateBand()
{
    const QRect box = QRect(m_origin, contentPos(m_last)).normalized();
    m_band->setGeometry(box.translated(-horizontalOffset(), -verticalOffset()).intersected(viewport()->rect().adjusted(0, 0, 1, 1)));
    QItemSelection sel = m_before;
    QHeaderView* rows = verticalHeader();
    const int cols = model() ? model()->columnCount() : 0;
    int runStart = -1, lastTouched = -1;
    auto close = [&](int end) {
        if (runStart >= 0) sel.select(model()->index(runStart, 0), model()->index(end, cols - 1));
        runStart = -1;
    };
    for (int r = 0; model() && r < model()->rowCount(); ++r) {
        if (isRowHidden(r)) {
            close(lastTouched);
            continue;
        }
        const int y = rows->sectionPosition(r), h = rows->sectionSize(r);
        const bool touched = y + h > box.top() && y <= box.bottom();
        if (touched) {
            if (runStart < 0) runStart = r;
            lastTouched = r;
        } else if (runStart >= 0) {
            close(lastTouched);
        }
    }
    close(lastTouched);
    selectionModel()->select(sel, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
}

void ListTable::mouseReleaseEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton) m_pressed = false;
    if (m_active && e->button() == Qt::LeftButton) {
        m_active = false;
        m_scroll.stop();
        if (m_band) m_band->hide();
        setState(QAbstractItemView::NoState);
        setHover(rowAt(e->position().toPoint().y()));
        e->accept();
        return;
    }
    const QPoint at = intoColumns(e->position().toPoint());
    if (at == e->position().toPoint()) {
        QTableView::mouseReleaseEvent(e);
        return;
    }
    QMouseEvent moved(e->type(), at, e->globalPosition(), e->button(), e->buttons(), e->modifiers(), e->pointingDevice());
    QTableView::mouseReleaseEvent(&moved);
    e->setAccepted(moved.isAccepted());
}

void ListTable::mouseDoubleClickEvent(QMouseEvent* e)
{
    const QPoint at = intoColumns(e->position().toPoint());
    if (at == e->position().toPoint()) {
        QTableView::mouseDoubleClickEvent(e);
        return;
    }
    QMouseEvent moved(e->type(), at, e->globalPosition(), e->button(), e->buttons(), e->modifiers(), e->pointingDevice());
    QTableView::mouseDoubleClickEvent(&moved);
    e->setAccepted(moved.isAccepted());
}

void ListTable::leaveEvent(QEvent* e)
{
    m_pointerInside = false;
    setHover(-1);
    QTableView::leaveEvent(e);
}

bool ListTable::viewportEvent(QEvent* e)
{
    if (e->type() == QEvent::Leave) {
        m_pointerInside = false;
        setHover(-1);
        if (m_resortPending && !m_pressed) m_resort.start(qMin(m_resortDelay, 150));   // sort soon after the pointer leaves
    } else if (e->type() == QEvent::Enter) {
        m_pointerInside = true;
    } else if (e->type() == QEvent::Resize) {
        const bool result = QTableView::viewportEvent(e);
        fitColumns();
        return result;
    } else if (e->type() == QEvent::ToolTip && !m_reserve) {   // (a list with a preview beside it shows the name there)
        // A shortened text is shown whole.
        auto* help = static_cast<QHelpEvent*>(e);
        const QModelIndex i = indexAt(help->pos());
        const QString text = i.data().toString();
        if (!text.isEmpty() && i.data(Qt::ToolTipRole).toString().isEmpty() && sizeHintForIndex(i).width() > visualRect(i).width()) {
            QToolTip::showText(help->globalPos(), text, viewport(), visualRect(i));
            return true;
        }
    }
    return QTableView::viewportEvent(e);
}

void ListTable::scrollContentsBy(int dx, int dy)
{
    QTableView::scrollContentsBy(dx, dy);
    if (m_hover >= 0 && !m_active) {
        const QPoint p = viewport()->mapFromGlobal(QCursor::pos());
        setHover(viewport()->rect().contains(p) ? rowAt(p.y()) : -1);
    }
}

void ListTable::setHover(int row)
{
    if (row == m_hover) return;
    m_hover = row;
    viewport()->update();
    emit hoveredRow(row);
}

// Rows reach across the whole list: right of the last column each row goes on with its own background, selection
// and hover tint, so a list narrower than its window (or with room kept for a preview) still reads as rows.
// The table repaints the cells that changed; a row's color goes on beside its last one.
void ListTable::selectionChanged(const QItemSelection& now, const QItemSelection& before)
{
    QTableView::selectionChanged(now, before);
    if (!m_ownRows && model()) viewport()->update(qMax(0, columnsRight()), 0, viewport()->width(), viewport()->height());
}

void ListTable::paintEvent(QPaintEvent* e)
{
    QTableView::paintEvent(e);
    if (m_ownRows) return;
    const int right = qMax(0, columnsRight());
    QWidget* vp = viewport();
    if (!model() || right >= vp->width() || model()->rowCount() == 0) return;
    int first = rowAt(0), last = rowAt(vp->height() - 1);
    if (first < 0) return;
    if (last < 0) last = model()->rowCount() - 1;
    QPainter p(vp);
    const QPalette& pal = palette();
    QColor hover = QApplication::palette().color(QPalette::Highlight);
    for (int r = first; r <= last; ++r) {
        if (isRowHidden(r)) continue;
        const QRect band(right, rowViewportPosition(r), vp->width() - right, rowHeight(r));
        if (!band.intersects(e->rect())) continue;
        const bool selected = selectionModel() && selectionModel()->isRowSelected(r, rootIndex());
        if (selected) p.fillRect(band, pal.color(QPalette::Highlight));
        else if (alternatingRowColors() && (verticalHeader()->visualIndex(r) & 1)) p.fillRect(band, pal.color(QPalette::AlternateBase));
        if (r != m_hover || selecting()) continue;
        hover.setAlphaF(selected ? 0.10 : 0.22);                // (as the cells: HoverDelegate)
        p.fillRect(band, hover);
    }
}
