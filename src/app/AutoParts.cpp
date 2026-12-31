#include "AutoParts.h"

#include "AutoDownloads.h"
#include "Fields.h"
#include "FileIcons.h"
#include "FileViews.h"
#include "ListTable.h"
#include "PageTable.h"
#include "SteadyText.h"
#include "Themes.h"
#include "core/Format.h"

#include <QBoxLayout>
#include <QContextMenuEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollBar>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>

namespace ad = core::autodl;
using core::fmt::countOf;

namespace {

QColor themed(const QString& name)
{
    const themes::Theme* t = themes::now();
    return t ? QColor(t->c(name)) : QColor(Qt::gray);
}
QFont smaller(QFont f)
{
    f.setPointSizeF(f.pointSizeF() > 0 ? f.pointSizeF() * 0.9 : 9);
    return f;
}
QString entries(qsizetype n) { return countOf(n, QStringLiteral("entry"), QStringLiteral("entries")); }

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Rows of two lines

class LineList::Painter : public QStyledItemDelegate {
public:
    explicit Painter(LineList* l) : QStyledItemDelegate(l), m_l(l) {}
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex&) const override
    {
        Q_UNUSED(o);
        return {100, m_l->rowHeight()};
    }
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        const Line* l = m_l->line(i.row());
        if (!l) return;
        const bool chosen = o.state & QStyle::State_Selected, over = m_l->m_overRow == i.row();
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        if (chosen || over) {
            p->setPen(Qt::NoPen);
            const themes::Theme* t = themes::now();          // (the list's own palette has no base: it is see-through)
            const QPalette of = t ? themes::palette(*t) : o.palette;
            p->setBrush(chosen ? fileviews::chosenColor(of) : fileviews::hoverColor(of));
            p->drawRoundedRect(QRectF(o.rect).adjusted(0, 0.5, 0, -0.5), 6, 6);
        }
        const QColor text = themed(QStringLiteral("text")), muted = onChosen(themed(QStringLiteral("muted")), chosen);
        const QColor lit = l->tone.isEmpty() ? muted : onChosen(themed(l->tone), chosen);
        const QRect box = m_l->boxRect(o.rect);
        if (l->checks) {
            QStyleOptionViewItem b;
            b.rect = box;
            b.palette = o.palette;
            b.state = QStyle::State_Enabled | (l->checked ? QStyle::State_On : QStyle::State_Off);
            m_l->style()->drawPrimitive(QStyle::PE_IndicatorItemViewItemCheck, &b, p, nullptr);
        } else if (!l->icon.isEmpty()) {
            icons::paint(p, l->icon, QRectF(box.center().x() - 8, box.center().y() - 8, 17, 17), lit);
        }
        const bool sign = l->checks || !l->icon.isEmpty();
        const QRect in(sign ? box.right() + 8 : o.rect.left() + 10, o.rect.top(), 0, o.rect.height());
        const int right = l->dots ? m_l->dotsRect(o.rect).left() - 6 : o.rect.right() - 8;
        const QFont small = smaller(o.font);
        const QFontMetrics fm(o.font), sm(small);
        const int width = qMax(0, right - in.left());
        if (l->under.isEmpty()) {
            p->setPen(text);
            p->drawText(QRect(in.left(), in.top(), width, in.height()), Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(l->text, Qt::ElideRight, width));
        } else {
            const int top = in.top() + (in.height() - fm.height() - sm.height()) / 2;
            p->setPen(text);
            p->drawText(QRect(in.left(), top, width, fm.height()), Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(l->text, Qt::ElideRight, width));
            p->setFont(small);
            p->setPen(lit);
            p->drawText(QRect(in.left(), top + fm.height(), width, sm.height()), Qt::AlignVCenter | Qt::AlignLeft, sm.elidedText(l->under, Qt::ElideRight, width));
        }
        if (l->dots) {
            const QRect d = m_l->dotsRect(o.rect);
            p->setPen(Qt::NoPen);
            if (over && m_l->m_over == Dots) {
                p->setBrush(themed(QStringLiteral("track")));
                p->drawRoundedRect(QRectF(d), 6, 6);
            }
            p->setBrush(over || chosen ? text : muted);
            const QPointF c = QRectF(d).center();
            for (int n = -1; n <= 1; ++n) p->drawEllipse(QPointF(c.x() + n * 5.5, c.y()), 1.5, 1.5);
        }
        if (m_l->hasFocus() && (o.state & QStyle::State_KeyboardFocusChange) && m_l->currentRow() == i.row()) {
            p->setPen(QPen(themed(QStringLiteral("accent")), 1.4));
            p->setBrush(Qt::NoBrush);
            p->drawRoundedRect(QRectF(o.rect).adjusted(1, 1.5, -1, -1.5), 6, 6);
        }
        p->restore();
    }

private:
    LineList* m_l;
};

LineList::LineList(int rowHeight, QWidget* parent) : QListWidget(parent), m_rowHeight(rowHeight)
{
    setObjectName(QStringLiteral("lineList"));
    setFrameShape(QFrame::NoFrame);
    setMouseTracking(true);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setItemDelegate(new Painter(this));
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    connect(this, &QListWidget::currentRowChanged, this, [this](int row) {
        if (const Line* l = line(row)) emit picked(l->id);
    });
}

// All rows are of one height: with a second line in any of them, there is room for it in all.
int LineList::rowHeight() const
{
    const bool two = std::any_of(m_lines.cbegin(), m_lines.cend(), [](const Line& l) { return !l.under.isEmpty(); });
    return two ? qMax(m_rowHeight, fontMetrics().height() + QFontMetrics(smaller(font())).height() + 8) : qMax(m_rowHeight, fontMetrics().height() + 6);
}

QSize LineList::sizeHint() const { return {200, qBound(m_least, int(m_lines.size()), m_most) * rowHeight() + 2}; }
QSize LineList::minimumSizeHint() const { return {60, qBound(m_least, int(m_lines.size()), qMax(m_least, qMin(3, m_most))) * rowHeight() + 2}; }

void LineList::setLines(const QList<Line>& l)
{
    if (l == m_lines) return;
    const QString was = chosen();
    const bool size = l.size() != m_lines.size();
    bool same = !size;
    for (qsizetype i = 0; same && i < l.size(); ++i) same = l.at(i).id == m_lines.at(i).id;
    m_lines = l;
    const QSignalBlocker quiet(this);
    if (!same) {
        clear();
        for (const Line& x : l) new QListWidgetItem(x.text, this);
    }
    for (int i = 0; i < l.size(); ++i) {
        QListWidgetItem* it = item(i);
        it->setText(l.at(i).text);
        it->setToolTip(l.at(i).tip);
        it->setData(Qt::AccessibleDescriptionRole, l.at(i).under);
    }
    if (!same) choose(was);
    if (size) updateGeometry();
    viewport()->update();
}

QString LineList::chosen() const
{
    const Line* l = currentItem() && currentItem()->isSelected() ? line(currentRow()) : nullptr;
    return l ? l->id : QString();
}

void LineList::choose(const QString& id)
{
    const QSignalBlocker quiet(this);
    for (int i = 0; i < m_lines.size(); ++i)
        if (m_lines.at(i).id == id) return setCurrentRow(i);
    setCurrentRow(-1);
    clearSelection();
}

QRect LineList::boxRect(const QRect& row) const { return QRect(row.left() + 6, row.top() + (row.height() - 24) / 2, 24, 24); }
QRect LineList::dotsRect(const QRect& row) const { return QRect(row.right() - 33, row.top() + (row.height() - 24) / 2, 30, 24); }

LineList::Part LineList::partAt(const QPoint& p, int* row) const
{
    const QModelIndex i = indexAt(p);
    *row = i.isValid() ? i.row() : -1;
    const Line* l = line(*row);
    if (!l) return Nothing;
    const QRect r = visualRect(i);
    if (l->checks && boxRect(r).contains(p)) return Box;
    if (l->dots && dotsRect(r).contains(p)) return Dots;
    return Nothing;
}

void LineList::mousePressEvent(QMouseEvent* e)
{
    m_pressed = partAt(e->position().toPoint(), &m_pressedRow);
    if (e->button() != Qt::LeftButton) m_pressed = Nothing;
    if (m_pressed == Dots && !m_lines.at(m_pressedRow).checks) return;
    QListWidget::mousePressEvent(e);
}

void LineList::mouseMoveEvent(QMouseEvent* e)
{
    int row = -1;
    const Part part = partAt(e->position().toPoint(), &row);
    if (row != m_overRow || part != m_over) {
        m_overRow = row;
        m_over = part;
        viewport()->update();
    }
    if (!(e->buttons() & Qt::LeftButton)) QListWidget::mouseMoveEvent(e);   // (held: nothing is chosen in passing)
}

void LineList::mouseReleaseEvent(QMouseEvent* e)
{
    int row = -1;
    const Part part = partAt(e->position().toPoint(), &row), was = std::exchange(m_pressed, Nothing);
    const int from = std::exchange(m_pressedRow, -1);
    QListWidget::mouseReleaseEvent(e);
    if (was == Nothing || part != was || row != from || row >= m_lines.size()) return;
    const Line l = m_lines.at(row);
    if (part == Box) emit ticked(l.id, !l.checked);
    else emit menuWanted(l.id, viewport()->mapToGlobal(dotsRect(visualItemRect(item(row))).bottomLeft() + QPoint(0, 2)));
}

void LineList::mouseDoubleClickEvent(QMouseEvent* e)
{
    int row = -1;
    if (partAt(e->position().toPoint(), &row) != Nothing) return mousePressEvent(e);   // the second of two quick clicks
    if (e->button() == Qt::LeftButton && row >= 0) emit opened(m_lines.at(row).id);
}

void LineList::leaveEvent(QEvent* e)
{
    m_overRow = -1;
    m_over = Nothing;
    viewport()->update();
    QListWidget::leaveEvent(e);
}

void LineList::keyPressEvent(QKeyEvent* e)
{
    const Line* l = line(currentRow());
    if (l && e->key() == Qt::Key_Space && l->checks) return emit ticked(l->id, !l->checked);
    if (l && (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter)) return emit opened(l->id);
    QListWidget::keyPressEvent(e);
}

void LineList::contextMenuEvent(QContextMenuEvent* e)
{
    int row = currentRow();
    QPoint at = e->globalPos();
    if (e->reason() == QContextMenuEvent::Mouse) partAt(viewport()->mapFromGlobal(e->globalPos()), &row);
    else if (row >= 0) at = viewport()->mapToGlobal(visualItemRect(item(row)).center());
    if (const Line* l = line(row)) emit menuWanted(l->id, at);
}

// ---------------------------------------------------------------------------------------------------------------
// The tried entries

void TriedModel::setRows(const QList<Row>& rows, const QDateTime& now)
{
    m_now = now;
    if (rows == m_rows) {
        if (!rows.isEmpty()) emit dataChanged(index(0, Age), index(int(rows.size()) - 1, Age), {Qt::DisplayRole});
        return;
    }
    bool same = rows.size() == m_rows.size();
    for (qsizetype i = 0; same && i < rows.size(); ++i) same = rows.at(i).id == m_rows.at(i).id;
    if (same) {
        m_rows = rows;
        emit dataChanged(index(0, 0), index(int(rows.size()) - 1, ColumnCount - 1));
        return;
    }
    beginResetModel();
    m_rows = rows;
    endResetModel();
}

QVariant TriedModel::headerData(int section, Qt::Orientation o, int role) const
{
    if (o != Qt::Horizontal) return {};
    static const char* names[] = {"", "Entry", "Feed", "Size", "Age", "Result"};
    if (role == Qt::DisplayRole) return QString::fromLatin1(names[section]);
    if (role == Qt::ToolTipRole && section == Result) return QStringLiteral("Whether the rule wants it, or why not. Sorted by it: what fits is at the top.");
    if (role == Qt::TextAlignmentRole) return int((section == Size || section == Age ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
    if (role == Qt::InitialSortOrderRole) return int(section == Size ? Qt::DescendingOrder : Qt::AscendingOrder);
    return {};
}

QVariant TriedModel::data(const QModelIndex& i, int role) const
{
    const Row* r = at(i.row());
    if (!r) return {};
    switch (role) {
    case Qt::DisplayRole:
        switch (i.column()) {
        case Entry: return r->title;
        case FeedName: return r->feed;
        case Size: return r->bytes > 0 ? core::fmt::size(r->bytes) : QString();
        case Age: return ad::ageText(r->when, m_now);
        case Result: return r->result;
        }
        return {};
    case Qt::TextAlignmentRole: return int((i.column() == Size || i.column() == Age ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
    case Qt::ForegroundRole:
        if (i.column() == Result && (r->good || r->waits || r->bad)) return themed(r->waits || r->bad ? QStringLiteral("warn") : QStringLiteral("ok"));
        if (r->came && i.column() == Result) return {};
        if (r->good && (i.column() == Entry || i.column() == Size)) return {};
        return themed(QStringLiteral("muted"));
    case Qt::DecorationRole:
        if (i.column() != Sign) return {};
    {
        const QString sign = r->bad ? QStringLiteral("alert") : r->came ? QStringLiteral("download") : r->good ? QStringLiteral("check") : QStringLiteral("minus");
        const QColor color = themed(r->waits || r->bad ? QStringLiteral("warn") : r->came ? QStringLiteral("accent") : r->good ? QStringLiteral("ok") : QStringLiteral("muted"));
        QIcon two = icons::icon(sign, color);
        for (const qreal dpr : {1.0, 2.0}) two.addPixmap(icons::icon(sign, onChosen(color, true)).pixmap(QSize(16, 16), dpr), QIcon::Selected);      // read on a chosen row, too
        return two;
    }
    case Qt::AccessibleTextRole:
        if (i.column() == Sign) return r->bad ? QStringLiteral("Failed") : r->came ? QStringLiteral("Added") : r->good ? QStringLiteral("Fits") : QStringLiteral("Doesn't fit");
        break;
    case Qt::ToolTipRole:
        if (i.column() == Result || i.column() == Sign) return r->tip.isEmpty() ? r->result : r->tip;
        if (i.column() == Age && r->when.isValid()) return QLocale::system().toString(r->when.toLocalTime(), QLocale::ShortFormat);
        break;
    case pagetable::kIdRole: return r->id;
    case pagetable::kSortRole:
        switch (i.column()) {
        case Entry: return r->title.toLower();
        case FeedName: return r->feed.toLower();
        case Size: return r->bytes;
        case Age: return r->when.isValid() ? r->when.secsTo(m_now) : std::numeric_limits<qint64>::max();
        }
        return i.row();                                      // as they came: what fits first
    }
    return {};
}

// ---------------------------------------------------------------------------------------------------------------
// Two halves

TwoHalves::TwoHalves(QWidget* first, QWidget* second, int gap, int lineGap, QWidget* parent)
    : QWidget(parent), m_first(first), m_second(second), m_lay(new QBoxLayout(QBoxLayout::LeftToRight, this)), m_gap(gap), m_lineGap(lineGap)
{
    m_lay->setContentsMargins(0, 0, 0, 0);
    m_lay->setSpacing(gap);
    m_lay->addWidget(first, 1);
    m_lay->addWidget(second, 1);
}

bool TwoHalves::isNarrow() const { return m_lay->direction() == QBoxLayout::TopToBottom; }

// One of them alone has to fit: side by side isn't needed.
QSize TwoHalves::minimumSizeHint() const
{
    const QSize a = m_first->minimumSizeHint(), b = m_second->minimumSizeHint();
    return {qMax(a.width(), b.width()), isNarrow() ? a.height() + b.height() + m_lineGap : qMax(a.height(), b.height())};
}

void TwoHalves::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    share();
}

void TwoHalves::setSecondWants(int width)
{
    if (width == m_wants) return;
    m_wants = width;
    share();
}

void TwoHalves::share()
{
    const int first = m_first->minimumSizeHint().width(), second = m_second->minimumSizeHint().width(), small = m_gap / 3;
    const bool narrow = width() < first + second + small;
    const int gap = narrow ? m_lineGap : qBound(small, width() - 2 * qMax(second, m_wants), m_gap);
    const int room = width() - gap;
    const int forSecond = narrow ? 1 : qMax(second, qMin(qMax(room / 2, m_wants), room - first));
    m_lay->setStretch(0, narrow ? 1 : qMax(1, room - forSecond));
    m_lay->setStretch(1, forSecond);
    m_lay->setSpacing(gap);
    if (narrow == isNarrow()) return;
    m_lay->setDirection(narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    updateGeometry();
}

// ---------------------------------------------------------------------------------------------------------------
// Add Feed

FeedDialog::FeedDialog(AutoDownloads* a, const ad::Feed* change, QWidget* parent) : QDialog(parent), m_a(a), m_change(change), m_changed(change ? change->id : QString())
{
    setObjectName(QStringLiteral("ask"));
    setWindowTitle(change ? QStringLiteral("Address of %1").arg(change->name) : QStringLiteral("Add Feed"));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 16);
    v->setSpacing(8);
    const auto field = [&](const QString& label, const QString& hint) {
        auto* l = new QLabel(label);
        auto* f = new QLineEdit;
        f->setPlaceholderText(hint);
        l->setBuddy(f);
        v->addWidget(l);
        v->addWidget(f);
        return f;
    };
    m_address = field(change ? QStringLiteral("New Address") : QStringLiteral("Address"), change ? change->secret ? core::feed::shown(change->address) : change->address : QStringLiteral("https://…"));
    m_address->setToolTip(QStringLiteral("The address of an RSS or Atom feed with torrents: a site's own, or one of Jackett or Prowlarr."));
    m_line = new QLabel;
    m_line->setWordWrap(true);
    m_line->setTextFormat(Qt::PlainText);
    v->addWidget(m_line);
    if (!change) m_name = field(QStringLiteral("Name"), QStringLiteral("As the Feed Calls Itself"));
    m_what = new QLabel;
    m_what->setObjectName(QStringLiteral("muted"));
    v->addWidget(m_what);
    m_list = new LineList(36);
    m_list->setSelectionMode(QAbstractItemView::NoSelection);
    m_list->setFocusPolicy(Qt::NoFocus);
    m_list->setRoom(5, 6);
    v->addWidget(m_list, 1);
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    m_ok = new QPushButton;
    m_ok->setObjectName(QStringLiteral("primary"));
    m_ok->setDefault(true);
    auto* cancel = new QPushButton(QStringLiteral("Cancel"));
    cancel->setAutoDefault(false);
    row->addStretch(1);
    row->addWidget(m_ok);
    row->addWidget(cancel);
    v->addSpacing(4);
    v->addLayout(row);
    keepRoomFor(m_ok, {QStringLiteral("Look at Feed"), QStringLiteral("Looking…"), QStringLiteral("Add Feed"), QStringLiteral("Change Address")});
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_ok, &QPushButton::clicked, this, [this] {
        if (m_checked.isEmpty()) look();
        else accept();
    });
    const auto anew = [this] {                               // what is shown below isn't at this address
        ++m_round;
        m_checked.clear();
        m_doc = {};
        tell(false, QString());
    };
    connect(m_address, &QLineEdit::textChanged, this, anew);
    if (change && !change->secret) m_address->setText(change->address);      // (one with a key in it isn't shown: it is only typed anew)
    anew();
    resize(560, 430);
    m_address->setFocus();
}

QString FeedDialog::name() const { return m_name ? m_name->text().simplified() : QString(); }

void FeedDialog::tell(bool ok, const QString& text)
{
    fields::say(m_line, text, ok || text.isEmpty() ? QString() : QStringLiteral("err"));
    m_line->setVisible(!text.isEmpty());
    m_ok->setEnabled(!m_address->text().trimmed().isEmpty());
    m_ok->setToolTip(m_ok->isEnabled() ? QString() : QStringLiteral("Type the feed's address first."));
    m_ok->setText(m_checked.isEmpty() ? QStringLiteral("Look at Feed") : m_change ? QStringLiteral("Change Address") : QStringLiteral("Add Feed"));
    QList<LineList::Line> l;
    const QDateTime now = QDateTime::currentDateTime();
    for (const core::feed::Entry& e : std::as_const(m_doc.entries)) {
        if (l.size() == 60) break;
        QStringList under;
        if (e.bytes > 0) under << core::fmt::size(e.bytes);
        if (const QString age = ad::ageText(e.when, now); !age.isEmpty()) under << age + (age == QLatin1String("just now") ? QString() : QStringLiteral(" ago"));
        if (e.link.isEmpty()) under << QStringLiteral("no torrent in it");
        l << LineList::Line{.id = e.id, .text = e.title, .under = under.join(QStringLiteral(", "))};
    }
    m_list->setLines(l);
    const auto links = std::count_if(m_doc.entries.cbegin(), m_doc.entries.cend(), [](const core::feed::Entry& e) { return !e.link.isEmpty(); });
    m_what->setText(m_checked.isEmpty() ? QStringLiteral("What is in the feed is shown here first.")
                    : m_doc.entries.isEmpty() ? QStringLiteral("It is a feed, and there is nothing in it now.")
                    : links == 0 ? QStringLiteral("%1, but none of them has a torrent.").arg(entries(m_doc.entries.size()))
                                 : QStringLiteral("%1 now. They count as old: only what comes later is new.").arg(entries(m_doc.entries.size())));
}

void FeedDialog::look()
{
    QString problem;
    const QString where = core::feed::checked(m_address->text(), &problem);
    if (where.isEmpty()) return tell(false, problem);
    if (const ad::Feed* same = m_a->feedAt(where); same && (!m_change || same->id != m_changed)) return tell(false, QStringLiteral("%1 has this address already.").arg(same->name));
    const int round = ++m_round;
    m_ok->setEnabled(false);
    m_ok->setText(QStringLiteral("Looking…"));
    fields::say(m_line, QStringLiteral("Asking %1…").arg(QUrl(where).host()));
    m_line->show();
    m_a->tryAddress(where, [self = QPointer<FeedDialog>(this), round, where](const core::feed::Doc& doc, const WebFetch::Got& got) {
        if (!self || round != self->m_round) return;
        if (!got.ok || !doc.ok) return self->tell(false, got.ok ? doc.problem : got.problem);
        self->m_checked = where;
        self->m_doc = doc;
        self->m_got = got;
        if (self->m_name) self->m_name->setPlaceholderText(doc.title.isEmpty() ? QUrl(where).host() : doc.title.simplified().left(80));
        self->tell(true, doc.broken ? QStringLiteral("A part of this feed is broken. What could be read is shown.") : QString());
    });
}

// ---------------------------------------------------------------------------------------------------------------
// Turn On Rule

TurnOnDialog::TurnOnDialog(const ad::Rule& r, const QList<Entry>& now, const QStringList& more, QWidget* parent) : QDialog(parent), m_entries(now)
{
    setObjectName(QStringLiteral("ask"));
    setWindowTitle(QStringLiteral("Turn On %1").arg(r.name));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 16);
    v->setSpacing(10);
    qint64 bytes = 0;
    bool all = true;
    for (const Entry& e : now) {
        bytes += qMax<qint64>(0, e.bytes);
        all = all && e.bytes > 0;
    }
    const QString size = bytes <= 0 ? QString() : all ? core::fmt::size(bytes) : QStringLiteral("%1 and more").arg(core::fmt::size(bytes));
    const auto words = [v](const QString& text, bool muted) {
        auto* l = new QLabel(text);
        l->setWordWrap(true);
        l->setTextFormat(Qt::PlainText);
        if (muted) l->setObjectName(QStringLiteral("muted"));
        v->addWidget(l);
        return l;
    };
    if (now.isEmpty()) {
        words(QStringLiteral("Nothing that is in the feeds now fits. What comes from now on and fits is downloaded."), false);
    } else {
        words(QStringLiteral("%1 in the feeds now:").arg(now.size() == 1 ? QStringLiteral("One entry fits") : QStringLiteral("%1 entries fit").arg(core::fmt::count(now.size()))) , false);
        auto* list = new LineList(26);
        list->setSelectionMode(QAbstractItemView::NoSelection);
        list->setFocusPolicy(Qt::NoFocus);
        QList<LineList::Line> l;
        for (const Entry& e : now)
            l << LineList::Line{.id = e.id, .text = e.bytes > 0 ? QStringLiteral("%1   %2").arg(core::fmt::size(e.bytes), e.title) : e.title, .tip = e.title};
        list->setLines(l);
        list->setRoom(1, 8);
        v->addWidget(list);
        m_later = new QRadioButton(QStringLiteral("Only What Comes From Now On"));
        m_later->setChecked(true);
        v->addWidget(m_later);
        words(QStringLiteral("What is there now is left alone, in every version of it."), true)->setIndent(24);
        m_now = new QRadioButton((now.size() == 1 ? QStringLiteral("This One Now%1, and What Comes") : QStringLiteral("These %2 Now%1, and What Comes").arg(QStringLiteral("%1"), core::fmt::count(now.size())))
                                     .arg(size.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(size)));
        v->addWidget(m_now);
    }
    for (const QString& m : more) words(m, true);
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    auto* ok = new QPushButton(QStringLiteral("Turn On Rule"));
    ok->setObjectName(QStringLiteral("primary"));
    ok->setDefault(true);
    auto* cancel = new QPushButton(QStringLiteral("Cancel"));
    cancel->setAutoDefault(false);
    connect(ok, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    row->addStretch(1);
    row->addWidget(ok);
    row->addWidget(cancel);
    v->addSpacing(2);
    v->addLayout(row);
    setMinimumWidth(480);
    resize(520, sizeHint().height());
    if (m_now) m_later->setFocus();
}

QStringList TurnOnDialog::also() const
{
    QStringList l;
    if (m_now && m_now->isChecked())
        for (const Entry& e : m_entries) l << e.id;
    return l;
}
