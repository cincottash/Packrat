#include "LibraryCheckParts.h"

#include "Cards.h"
#include "Dashboard.h"
#include "FileIcons.h"
#include "FilesChrome.h"
#include "JellyfinClient.h"
#include "PathCells.h"
#include "PathCombo.h"
#include "RowList.h"
#include "WrapRow.h"
#include "core/Duplicates.h"
#include "core/Format.h"

#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QKeyEvent>
#include <QListWidget>
#include <QMap>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <utility>

using namespace core::check;

namespace librarycheck {

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }
QString fmtSize(qint64 n) { return n < 0 ? QStringLiteral("–") : core::fmt::size(n); }
QColor tone(const QString& name) { return dash::tone(QApplication::palette(), name); }
// (A file's own name stays as it is.)

constexpr int kTitleRole = Qt::UserRole + 30;     // Duplicates: which title a row is a copy of

// A box that can't be ticked is pale. The copies of a title are held together by a bracket before their names.
class RowDelegate : public pathcells::StateCell {
public:
    RowDelegate(ListTable* t, std::function<bool(const QModelIndex&)> can) : StateCell(t), m_can(std::move(can)) {}

protected:
    void initStyleOption(QStyleOptionViewItem* o, const QModelIndex& i) const override
    {
        StateCell::initStyleOption(o, i);
        if (i.column() != 0 || !i.data(kTitleRole).isValid()) return;
        static const QIcon nothing = [] { QPixmap p(1, 1); p.fill(Qt::transparent); return QIcon(p); }();
        o->features |= QStyleOptionViewItem::HasDecoration;      // (only its room)
        o->icon = nothing;
        o->decorationSize = QSize(12, 16);
    }
    void paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        if (i.data(pathcells::kIconRole).toString().isEmpty()) HoverDelegate::paintCell(p, o, i);
        else StateCell::paintCell(p, o, i);
        if (const QVariant t = i.siblingAtColumn(0).data(kTitleRole); t.isValid()) {
            const QModelIndex first = i.siblingAtColumn(0);
            const bool above = first.row() > 0 && first.siblingAtRow(first.row() - 1).data(kTitleRole) == t;
            const QModelIndex next = first.siblingAtRow(first.row() + 1);
            const bool below = next.isValid() && next.data(kTitleRole) == t;
            p->save();
            if (!above && first.row() > 0) p->fillRect(QRect(o.rect.left(), o.rect.top(), o.rect.width(), 1), dash::thin(o.palette, 0.14));
            if (i.column() == 0 && (above || below)) {
                QStyleOptionViewItem opt(o);
                initStyleOption(&opt, i);
                const QRect r = o.widget->style()->subElementRect(QStyle::SE_ItemViewItemDecoration, &opt, o.widget);
                const double x = r.left() + 2.5, mid = o.rect.center().y() + 0.5, end = r.right() + 0.5;
                p->setRenderHint(QPainter::Antialiasing);
                QColor line = tone(q("accent"));
                line.setAlphaF(0.75f);
                p->setPen(QPen(line, 1.6));
                QPainterPath way;
                if (above && below) {
                    way.moveTo(x, o.rect.top());
                    way.lineTo(x, o.rect.bottom() + 1);
                    way.moveTo(x, mid);
                    way.lineTo(end, mid);
                } else {
                    const double out = below ? o.rect.bottom() + 1 : o.rect.top(), turn = below ? 5 : -5;
                    way.moveTo(x, out);
                    way.lineTo(x, mid + turn);
                    way.quadTo(x, mid, x + 5, mid);
                    way.lineTo(end, mid);
                }
                p->drawPath(way);
            }
            p->restore();
        }
        if (i.column() != 0 || m_can(i)) return;
        QStyleOptionViewItem opt(o);
        initStyleOption(&opt, i);
        QColor over = o.palette.color(QPalette::Base);
        over.setAlphaF(0.6f);
        p->fillRect(o.widget->style()->subElementRect(QStyle::SE_ItemViewItemCheckIndicator, &opt, o.widget), over);
    }

private:
    std::function<bool(const QModelIndex&)> m_can;
};

// The copies of a title stay together and in their order, whatever the list is sorted by.
class CopiesFilter : public pagetable::RowFilter {
public:
    using RowFilter::RowFilter;

protected:
    bool lessThan(const QModelIndex& a, const QModelIndex& b) const override
    {
        const QModelIndex x = a.siblingAtColumn(0), y = b.siblingAtColumn(0);
        if (!x.data(kTitleRole).isValid()) return RowFilter::lessThan(a, b);
        if (x.data(kTitleRole) != y.data(kTitleRole)) {
            if (RowFilter::lessThan(a, b)) return true;
            if (RowFilter::lessThan(b, a)) return false;
        }
        return (a.row() < b.row()) == (sortOrder() == Qt::AscendingOrder);
    }
};

// Two lines each; the arrow of a new name in the accent color.
class TwoLines : public HoverDelegate {
public:
    using HoverDelegate::HoverDelegate;
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        const int w = qMax(o.fontMetrics.horizontalAdvance(i.data().toString()), QFontMetrics(small(o.font)).horizontalAdvance(i.data(pagetable::kMoreRole).toString()));
        return {w + 24, o.fontMetrics.height() + QFontMetrics(small(o.font)).height() + 12};
    }

protected:
    static QFont small(QFont f)
    {
        f.setPointSizeF(f.pointSizeF() > 0 ? f.pointSizeF() * 0.88 : 9);
        return f;
    }
    void paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        QStyleOptionViewItem opt(o);
        initStyleOption(&opt, i);
        opt.text.clear();
        o.widget->style()->drawControl(QStyle::CE_ItemViewItem, &opt, p, o.widget);
        const QString text = i.data().toString(), under = i.data(pagetable::kMoreRole).toString(), icon = i.data(pagetable::kStateRole).toString();
        const bool chosen = o.state & QStyle::State_Selected;
        const QString color = i.data(pagetable::kToneRole).toString();
        const QColor ink = chosen ? o.palette.color(QPalette::HighlightedText) : color.isEmpty() ? o.palette.color(QPalette::Text) : dash::tone(o.palette, color);
        p->save();
        const QRect r = o.rect.adjusted(10, 0, -8, 0);
        if (!icon.isEmpty()) {
            icons::paint(p, icon, QRectF(r.left(), r.center().y() - 8, 16, 16), tone(q("accent")));      // (a list's own accent is a softer one)
        } else {
            const QFontMetrics fm(o.font), sm(small(o.font));
            const Qt::Alignment side = opt.displayAlignment & Qt::AlignRight ? Qt::AlignRight : Qt::AlignLeft;
            const int top = under.isEmpty() ? r.top() + (r.height() - fm.height()) / 2 : r.top() + (r.height() - fm.height() - sm.height()) / 2;
            p->setFont(o.font);
            p->setPen(ink);
            p->drawText(QRect(r.left(), top, r.width(), fm.height()), side | Qt::AlignVCenter, fm.elidedText(text, Qt::ElideMiddle, r.width()));
            p->setFont(small(o.font));
            p->setPen(chosen ? ink : dash::tone(o.palette, q("muted")));
            p->drawText(QRect(r.left(), top + fm.height(), r.width(), sm.height()), side | Qt::AlignVCenter, sm.elidedText(under, Qt::ElideMiddle, r.width()));
        }
        p->restore();
    }
};

}  // namespace

QString listTitle(int list) { return list == kIgnored ? q("Ignored") : title(Kind(list)); }
QString listKey(int list) { return list == kIgnored ? q("ignored") : key(Kind(list)); }

QString withYear(const Finding& f) { return f.year > 0 && !f.path.endsWith(QLatin1Char('/') + f.name) && !f.name.contains(QStringLiteral("(%1)").arg(f.year)) && f.itemType != QLatin1String("Episode") ? QStringLiteral("%1 (%2)").arg(f.name).arg(f.year) : f.name; }

QString things(int list, int n)
{
    if (list == kIgnored) return n == 1 ? q("entry") : q("entries");
    switch (Kind(list)) {
    case Kind::Episodes: return n == 1 ? q("episode") : q("episodes");
    case Kind::Facts:
    case Kind::Twice:
    case Kind::Subtitles: return n == 1 ? q("title") : q("titles");
    default: return n == 1 ? q("file") : q("files");
    }
}

QString cardAbout(Kind k)
{
    switch (k) {
    case Kind::Names: return q("Files whose names don't say which film or episode they are.");
    case Kind::Facts: return q("Films and shows that Jellyfin shows without a picture or a text.");
    case Kind::Episodes: return q("Gaps in a season that has other episodes.");
    case Kind::Twice: return q("Films and shows that are there twice, and how much room the other copy takes.");
    case Kind::LeftOver: return q("Empty folders, half downloads, samples, and pictures without a film.");
    case Kind::Subtitles: return q("Films and episodes without subtitles in your languages.");
    case Kind::Heavy: return q("Files that most devices can't play as they are.");
    }
    return {};
}

Finding asFinding(const Ignored& i)
{
    Finding f;
    f.kind = i.kind;
    f.id = i.id;
    f.name = i.name;
    f.folder = i.folder;
    f.what = title(i.kind);
    f.modified = i.since.toSecsSinceEpoch();
    return f;
}

QString keepText(Keep k)
{
    switch (k) {
    case Keep::Better: return q("The Better Picture");
    case Keep::Smaller: return q("The Smaller File");
    case Keep::Newer: return q("The Newer File");
    case Keep::Plays: return q("The One That Plays Everywhere");
    }
    return {};
}

// ---------------------------------------------------------------------------------------------------------------
// The rows

static bool isNumber(FindingsModel::Field f) { return f == FindingsModel::Size; }

FindingsModel::FindingsModel(int list, QObject* parent) : QAbstractTableModel(parent), m_list(list)
{
    if (list == kIgnored) {
        m_fields = {Name, List, Folder, Since};
        return;
    }
    switch (Kind(list)) {
    case Kind::Names: m_fields = {Name, NewName, Match, Folder, Size}; break;
    case Kind::Facts: m_fields = {Name, What, Folder}; break;
    case Kind::Episodes: m_fields = {Name, What, Missing, Folder}; break;
    case Kind::Twice: m_fields = {Name, Folder, What, Only, Size, Added}; break;
    case Kind::LeftOver: m_fields = {Name, What, Folder, Changed, Size}; break;
    case Kind::Subtitles:
    case Kind::Heavy: m_fields = {Name, What, Folder, Size}; break;
    }
}

void FindingsModel::setRows(const QList<Finding>& rows)
{
    beginResetModel();
    m_rows = rows;
    m_titles.clear();
    m_titleOf.clear();
    m_copyOf.clear();
    if (isCopies()) {
        m_titles = rows;
        m_rows.clear();
        for (int t = 0; t < m_titles.size(); ++t)
            for (int i = 0; i < m_titles.at(t).versions.size(); ++i) {
                m_rows << copyRow(m_titles.at(t), i);
                m_titleOf << t;
                m_copyOf << i;
            }
    }
    // Ticked from the start: only what is sure, and never where something goes to the Trash.
    QSet<QString> now;
    for (const Finding& f : std::as_const(m_rows)) {
        now.insert(f.id);
        if (m_known.contains(f.id) || !f.cannot.isEmpty() || m_list == kIgnored) continue;
        if ((f.kind == Kind::Names && f.guess == Guess::Sure) || f.kind == Kind::Facts) m_ticked.insert(f.id);
    }
    m_known = now;
    m_ticked.intersect(now);
    endResetModel();
    emit ticksChanged();
}

void FindingsModel::tick(const QList<int>& rows, bool on)
{
    // All copies of a title at once: the one that is kept by default stays without its tick.
    QSet<int> skip;
    if (on && isCopies()) {
        QHash<int, QList<int>> of;
        for (const int r : rows) of[titleOf(r)] << r;
        for (auto i = of.cbegin(); i != of.cend(); ++i) {
            QList<int> after;                                      // those that would be left without a tick
            for (int r = 0; r < m_rows.size(); ++r)
                if (titleOf(r) == i.key() && !isTicked(r) && !i.value().contains(r)) after << r;
            if (!after.isEmpty()) continue;
            const int keep = keepFirst(m_titles.at(i.key()).versions, m_keep);
            int stay = -1;
            for (const int r : i.value())
                if (!isTicked(r) && (stay < 0 || m_copyOf.at(r) == keep)) stay = r;
            if (stay >= 0) skip.insert(stay);
        }
    }
    for (const int r : rows) {
        if (on && canTick(r) && !skip.contains(r)) m_ticked.insert(m_rows.at(r).id);
        else if (!on) m_ticked.remove(m_rows.at(r).id);
    }
    if (!m_rows.isEmpty()) emit dataChanged(index(0, 0), index(int(m_rows.size()) - 1, 0), {Qt::CheckStateRole});
    emit ticksChanged();
}

bool FindingsModel::isLast(int row) const
{
    if (!isCopies()) return false;
    for (int r = 0; r < m_rows.size(); ++r)
        if (r != row && titleOf(r) == titleOf(row) && !isTicked(r)) return false;
    return true;
}

int FindingsModel::mostTicks(const QList<int>& rows) const
{
    QHash<int, int> shown;                                         // of each title
    int n = 0;
    for (const int r : rows) {
        if (!m_rows.at(r).cannot.isEmpty()) continue;
        ++n;
        ++shown[titleOf(r)];
    }
    if (isCopies())
        for (auto i = shown.cbegin(); i != shown.cend(); ++i) n -= i.value() >= m_titles.at(i.key()).versions.size();
    return n;
}

QList<std::pair<Finding, QSet<int>>> FindingsModel::copiesOf(const QList<Finding>& rows) const
{
    QList<std::pair<Finding, QSet<int>>> l;
    if (!isCopies()) return l;
    QHash<int, int> at;
    QHash<QString, int> rowOf;
    for (int r = 0; r < m_rows.size(); ++r) rowOf.insert(m_rows.at(r).id, r);
    for (const Finding& f : rows) {
        const int r = rowOf.value(f.id, -1);
        if (r < 0) continue;
        if (!at.contains(titleOf(r))) {
            at.insert(titleOf(r), int(l.size()));
            l.append({m_titles.at(titleOf(r)), {}});
        }
        l[at.value(titleOf(r))].second.insert(m_copyOf.at(r));
    }
    return l;
}

QList<Finding> FindingsModel::ticked() const
{
    QList<Finding> l;
    for (const Finding& f : m_rows)
        if (m_ticked.contains(f.id)) l << f;
    return l;
}

QString FindingsModel::text(const Finding& f, Field field) const
{
    switch (field) {
    case Name: return withYear(f);
    case NewName: return newName(f).isEmpty() ? QStringLiteral("–") : newName(f).section(QLatin1Char('/'), -1);
    case Match: return f.guess == Guess::Sure ? QStringLiteral("✓ Sure") : f.guess == Guess::Likely ? QStringLiteral("● Likely") : QStringLiteral("! Needs a Match");
    case What:
    case List: return f.what;
    case Folder: return f.folder;
    case Changed: return f.modified > 0 ? core::fmt::when(QDateTime::fromSecsSinceEpoch(f.modified)) : QStringLiteral("–");
    case Since: return core::fmt::when(QDateTime::fromSecsSinceEpoch(f.modified));
    case Size: return fmtSize(f.size);
    case Only: return f.missing.isEmpty() ? q("Nothing") : f.missing;
    case Added: return f.modified > 0 ? core::fmt::when(QDateTime::fromSecsSinceEpoch(f.modified)) : QStringLiteral("–");
    case Year: return f.year > 0 ? QString::number(f.year) : QString();
    case Missing: return f.missing;
    }
    return {};
}

QVariant FindingsModel::data(const QModelIndex& i, int role) const
{
    if (!i.isValid() || i.row() >= m_rows.size()) return {};
    const Finding& f = m_rows.at(i.row());
    const Field field = m_fields.at(i.column());
    switch (role) {
    case Qt::DisplayRole: return text(f, field).replace(QLatin1Char('\n'), QLatin1Char(' '));
    case Qt::CheckStateRole:
        if (i.column() == 0) return m_ticked.contains(f.id) ? Qt::Checked : Qt::Unchecked;
        return {};
    case Qt::TextAlignmentRole: return int((isNumber(field) ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
    case Qt::ForegroundRole:
        if (field == Folder || field == Since || field == Added) return tone(q("muted"));
        if (field == Only) return tone(f.missing.isEmpty() ? q("muted") : q("warn"));
        if (field == Changed) return f.busy ? tone(q("warn")) : tone(q("muted"));
        if (field == Match) return tone(f.guess == Guess::Sure ? q("ok") : f.guess == Guess::Likely ? q("accent") : q("warn"));
        if (field == NewName && newName(f).isEmpty()) return tone(q("muted"));
        return {};
    case Qt::ToolTipRole: {
        if (i.column() == 0 && !m_whyOff.isEmpty() && m_list != kIgnored) return QString(f.path.isEmpty() ? withYear(f) : f.path) + QLatin1Char('\n') + m_whyOff;
        if (i.column() == 0 && isCopies() && f.cannot.isEmpty() && !isTicked(i.row()) && isLast(i.row())) return f.path + q("\nOne copy always stays. Take the tick off another one first.");
        QStringList l{field == NewName && !newName(f).isEmpty() ? f.root + QLatin1Char('/') + newName(f) : f.path.isEmpty() ? withYear(f) : f.path};
        if (!f.why.isEmpty()) l << f.why;
        if (!f.inside.isEmpty()) l << QStringLiteral("In it: %1").arg(f.inside.join(q(", ")) + (f.count > f.inside.size() ? QStringLiteral(" and %1 more").arg(f.count - f.inside.size()) : QString()));
        if (!f.cannot.isEmpty()) l << f.cannot;
        return l.join(QLatin1Char('\n'));
    }
    case kTitleRole: return i.column() == 0 && isCopies() ? QVariant(titleOf(i.row())) : QVariant();
    case pathcells::kIconRole: return field == Match ? pathcells::signOf(text(f, field)) : QString();
    case pagetable::kSortRole:
        if (isCopies()) {                                             // by title: the same for all of its copies
            const Finding& t = m_titles.at(titleOf(i.row()));
            if (field == Name) return withYear(t).toLower();
            if (field == Size || field == Added) {
                qint64 most = 0;
                for (const Version& v : t.versions) most = qMax(most, field == Size ? v.size : v.added.isValid() ? v.added.toSecsSinceEpoch() : 0);
                return most;
            }
            return text(m_rows.at(m_titleOf.indexOf(titleOf(i.row()))), field).toLower();
        }
        if (field == Changed || field == Since) return f.modified;
        if (field == Size) return f.size;
        if (field == Match) return int(f.guess);
        if (field == What && f.kind == Kind::Episodes) return f.what.section(QLatin1Char(' '), 1).toInt();
        return text(f, field).toLower();
    case pagetable::kIdRole: return f.id;
    case pagetable::kStateRole:
        if (isCopies()) return QStringList{f.isDir ? q("TV Shows") : q("Films")};
        return QStringList{f.kind == Kind::Names ? guessText(f.guess) : f.kind == Kind::Heavy && m_list != kIgnored ? f.what.section(QLatin1Char(','), 0, 0) : f.kind == Kind::Episodes && m_list != kIgnored ? QString() : f.what};
    case pagetable::kTextRole:
        if (isCopies()) {                                             // found by any of them: a copy alone says nothing
            QStringList l{withYear(m_titles.at(titleOf(i.row())))};
            for (int r = 0; r < m_rows.size(); ++r)
                if (titleOf(r) == titleOf(i.row())) l << m_rows.at(r).name << m_rows.at(r).folder << m_rows.at(r).what;
            return l.join(QLatin1Char(' '));
        }
        return QStringList{withYear(f), f.what, f.folder, f.missing, f.kind == Kind::Names ? newName(f) : QString()}.join(QLatin1Char(' '));
    default: return {};
    }
}

bool FindingsModel::setData(const QModelIndex& i, const QVariant& value, int role)
{
    if (role != Qt::CheckStateRole || i.column() != 0 || !canTick(i.row())) return false;
    const QString& id = m_rows.at(i.row()).id;
    if (value.toInt() == Qt::Checked) m_ticked.insert(id);
    else m_ticked.remove(id);
    if (isCopies()) emit dataChanged(index(0, 0), index(int(m_rows.size()) - 1, 0), {Qt::CheckStateRole});     // (the other boxes of the title)
    else emit dataChanged(i, i, {Qt::CheckStateRole});
    emit ticksChanged();
    return true;
}

Qt::ItemFlags FindingsModel::flags(const QModelIndex& i) const
{
    Qt::ItemFlags f = QAbstractTableModel::flags(i);
    if (i.isValid() && i.column() == 0 && canTick(i.row())) f |= Qt::ItemIsUserCheckable;
    return f;
}

QVariant FindingsModel::headerData(int section, Qt::Orientation o, int role) const
{
    if (o != Qt::Horizontal || section < 0 || section >= m_fields.size()) return {};
    if (role == Qt::TextAlignmentRole) return int((isNumber(m_fields.at(section)) ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
    if (role != Qt::DisplayRole) return {};
    switch (m_fields.at(section)) {
    case Name: return QString(5, QChar(0xa0)) + QChar(0x200a) + (m_list == int(Kind::Episodes) ? q("Show") : m_list == int(Kind::Twice) ? q("Title") : q("Name"));   // (room for the box that ticks all of them)
    case NewName: return q("New Name");
    case Match: return q("Match");
    case What: return m_list == int(Kind::Episodes) ? q("Season") : m_list == int(Kind::Twice) ? q("What's There") : m_list == int(Kind::Heavy) ? q("Reason") : m_list == int(Kind::LeftOver) ? q("Kind") : q("Missing");
    case List: return q("List");
    case Folder: return q("Folder");
    case Changed: return q("Changed");
    case Since: return q("Ignored Since");
    case Size: return q("Size");
    case Only: return q("Only in This One");
    case Added: return q("Added");
    case Year: return q("Year");
    case Missing: return q("Missing");
    }
    return {};
}

// ---------------------------------------------------------------------------------------------------------------
// The words on a card

CardText::CardText()
{
    setObjectName(q("muted"));
    setTextFormat(Qt::PlainText);
    setAlignment(Qt::AlignLeft | Qt::AlignTop);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
}

void CardText::setRows(const QList<Row>& rows)
{
    if (rows == m_rows && m_names.isEmpty() && m_note.isEmpty() && !wordWrap()) return;
    m_rows = rows;
    m_names.clear();
    m_note.clear();
    setWordWrap(false);
    fit();
}

void CardText::setNames(const QStringList& names, qsizetype all, bool underRows)
{
    m_names = names;
    m_all = qMax(all, names.size());
    m_under = underRows;
    if (!wordWrap()) fit();
}

void CardText::setNote(const QString& text)
{
    m_rows.clear();
    m_names.clear();
    m_note = text;
    setWordWrap(false);
    fit();
    updateGeometry();
}

QSize CardText::minimumSizeHint() const
{
    if (!m_note.isEmpty()) return {40, 0};
    return {40, wordWrap() ? QLabel::minimumSizeHint().height() : int(qMax(qsizetype(1), m_rows.size())) * fontMetrics().lineSpacing()};
}

void CardText::setSentence(const QString& text)
{
    m_rows.clear();
    m_names.clear();
    m_note.clear();
    setWordWrap(true);
    setToolTip({});
    if (this->text() != text) setText(text);
}

void CardText::resizeEvent(QResizeEvent* e)
{
    QLabel::resizeEvent(e);
    if (!wordWrap()) fit();
}

void CardText::fit()
{
    QStringList l, whole;
    const QFontMetrics fm = fontMetrics();
    QList<Row> rows = m_rows;
    const qsizetype room = height() / fm.lineSpacing();
    if (!m_note.isEmpty()) {
        QString line;
        for (const QString& word : m_note.split(QLatin1Char(' '))) {
            const QString longer = line.isEmpty() ? word : line + QLatin1Char(' ') + word;
            if (!line.isEmpty() && fm.horizontalAdvance(longer) > width() - 2) rows << Row{std::exchange(line, word), {}};
            else line = longer;
        }
        rows << Row{line, {}};
        if (rows.size() > room) rows.clear();
    }
    if (room >= 9 && m_names.size() > 2) {                               // (at its usual size a card says it in two lines)
        if (m_under) rows << Row{};
        else rows.clear();
        const qsizetype free = room - rows.size() - 1;                   // (one line stays free above the buttons)
        const qsizetype fits = m_all <= free && m_names.size() == m_all ? m_all : qMin(free - 1, m_names.size());
        for (qsizetype i = 0; i < fits; ++i) rows << Row{m_names.at(i), {}};
        if (fits < m_all) rows << Row{QStringLiteral("and %1 more").arg(core::fmt::count(m_all - fits)), {}};
    }
    for (const Row& r : std::as_const(rows)) {
        l << fm.elidedText(r.text, Qt::ElideRight, qMax(40, width() - fm.horizontalAdvance(r.end) - 2)) + r.end;
        whole << r.text + r.end;
    }
    const QString now = l.join(QLatin1Char('\n'));
    setToolTip(l == whole ? QString() : whole.join(QLatin1Char('\n')));
    if (text() != now) setText(now);
}

TicksCombo::TicksCombo(QMenu* menu) : m_menu(menu)
{
    menu->setParent(this, menu->windowFlags());
    connect(menu, &QMenu::aboutToHide, this, [this] { m_closed.start(); });
}

void TicksCombo::setShown(const QString& text)
{
    if (count() == 1 && itemText(0) == text) return;
    clear();
    addItem(text);
}

void TicksCombo::showPopup()
{
    if (m_closed.isValid() && m_closed.elapsed() < 250) return;
    m_menu->setMinimumWidth(width());
    m_menu->popup(mapToGlobal(QPoint(0, height())));
}

PartsLine::PartsLine()
{
    setObjectName(q("muted"));
    setTextFormat(Qt::PlainText);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
}

void PartsLine::setParts(const QStringList& parts, const QStringList& more)
{
    m_parts = parts;
    setToolTip((parts + more).join(QLatin1Char('\n')));
    fit();
}

void PartsLine::resizeEvent(QResizeEvent* e)
{
    QLabel::resizeEvent(e);
    fit();
}

void PartsLine::fit()
{
    QStringList some = m_parts;
    const auto line = [&some] { return some.join(QStringLiteral("  ·  ")); };
    while (some.size() > 1 && fontMetrics().horizontalAdvance(line()) > width()) some.removeLast();
    if (text() != line()) setText(line());
}

// ---------------------------------------------------------------------------------------------------------------
// The list

FindingsList::FindingsList(int list, Settings& s, QWidget* parent) : QWidget(parent), m_list(list), m_s(s), m_model(new FindingsModel(list, this)), m_filter(new CopiesFilter(this))
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(8);
    auto* row = new WrapRow(8);
    m_show = new QComboBox;
    m_show->setAccessibleName(q("Show"));
    m_show->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_show->setMinimumWidth(190);
    auto* box = new SearchBox;
    box->setObjectName(q("listSearch"));                                 // as high as the drop-down beside it
    m_search = box;
    m_search->setPlaceholderText(q("Search"));
    m_search->setAccessibleName(q("Search"));
    m_search->setClearButtonEnabled(true);
    m_search->setMinimumWidth(160);
    row->addWidget(m_show);
    row->addWidget(m_search);
    v->addLayout(row);

    m_filter->setSourceModel(m_model);
    m_filter->setSortRole(pagetable::kSortRole);
    m_filter->setSortCaseSensitivity(Qt::CaseInsensitive);
    m_table = new ListTable;
    m_table->setModel(m_filter);
    m_table->setAccessibleName(listTitle(list));
    m_table->setMinimumHeight(120);
    m_table->setItemDelegate(new RowDelegate(m_table, [this](const QModelIndex& i) { return m_model->canTick(m_filter->mapToSource(i).row()); }));
    m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    ListColumns c;
    c.key = q("library_check_") + (m_model->isCopies() ? q("copies") : listKey(list));
    c.fill = 0;
    c.fillMin = m_list == int(Kind::Twice) ? 290 : 220;                  // (the copies' names differ at their ends)
    c.sortColumn = list == int(Kind::LeftOver) ? 1 : 0;           // the empty folders together, the samples together
    for (const FindingsModel::Field f : m_model->fields()) {
        const int at = int(c.widths.size());
        switch (f) {
        case FindingsModel::NewName: c.widths << 320; c.least << 160; break;
        case FindingsModel::Folder: c.widths << 240; c.least << 120; break;
        case FindingsModel::What:
        case FindingsModel::List:
        case FindingsModel::Only:
        case FindingsModel::Missing: c.widths << 180; c.least << 110; break;
        case FindingsModel::Match: c.widths << 150; c.least << 0; c.longest.insert(at, QStringLiteral("! Needs a Match")); break;
        case FindingsModel::Changed:
        case FindingsModel::Added:
        case FindingsModel::Since: c.widths << 130; c.least << 0; c.longest.insert(at, QStringLiteral("December 30, 2024")); break;
        case FindingsModel::Size: c.widths << 90; c.least << 0; c.longest.insert(at, QStringLiteral("000.0 GB")); break;
        default: c.widths << 320; c.least << 200; break;
        }
    }
    for (const FindingsModel::Field f : {FindingsModel::Changed, FindingsModel::Added, FindingsModel::Since, FindingsModel::Folder, FindingsModel::Size})
        if (const int at = m_model->column(f); at >= 0 && !(m_model->isCopies() && f == FindingsModel::Folder)) c.goFirst << at;
    m_table->setColumns(c, &m_s.listStates[c.key], &m_s.tablesKeepWidths);
    connect(m_table, &ListTable::columnsChanged, this, &FindingsList::settingsChanged);
    v->addWidget(m_table, 1);
    m_empty = new pagetable::EmptyText(m_table);

    m_all = new AllBox(m_table->horizontalHeader());
    m_all->setTristate(true);
    m_all->setStyleSheet(q("QCheckBox::indicator { width: 14px; height: 14px; }"));      // as large as the rows' boxes
    m_all->setFocusPolicy(Qt::NoFocus);
    m_all->setAccessibleName(q("Tick All"));
    m_all->setCursor(Qt::ArrowCursor);
    connect(m_all, &QCheckBox::clicked, this, [this] {
        QList<int> rows;
        for (int i = 0; i < m_filter->rowCount(); ++i) rows << m_filter->mapToSource(m_filter->index(i, 0)).row();
        m_model->setKeep(Keep(qBound(0, m_s.checkKeep, 3)));
        m_model->tick(rows, m_all->checkState() == Qt::Checked);
    });
    QHeaderView* h = m_table->horizontalHeader();
    h->installEventFilter(this);
    connect(h, &QHeaderView::sectionResized, this, &FindingsList::placeBox);
    connect(h, &QHeaderView::sectionMoved, this, &FindingsList::placeBox);
    connect(h, &QHeaderView::geometriesChanged, this, &FindingsList::placeBox);

    connect(m_search, &QLineEdit::textChanged, this, [this] {
        m_filter->look(m_search->text(), m_show->currentData().toString());
        showBox();
    });
    connect(m_show, &QComboBox::activated, this, [this] {
        m_filter->look(m_search->text(), m_show->currentData().toString());
        showBox();
    });
    connect(m_model, &FindingsModel::ticksChanged, this, [this] {
        showBox();
        emit ticksChanged();
    });
    connect(m_table, &QAbstractItemView::doubleClicked, this, [this](const QModelIndex& i) { emit opened(m_model->rows().at(m_filter->mapToSource(i).row())); });
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_table, &QWidget::customContextMenuRequested, this, [this](const QPoint& p) {
        if (m_table->indexAt(p).isValid() || !selected().isEmpty()) emit menuWanted(m_table->viewport()->mapToGlobal(p));
    });
    m_table->installEventFilter(this);
    fillShow();
}

void FindingsList::fillShow()
{
    const QString now = m_show->currentData().toString();
    QStringList all;
    for (const Finding& f : m_model->rows()) {
        const QString s = m_model->index(int(&f - m_model->rows().constData()), 0).data(pagetable::kStateRole).toStringList().value(0);
        if (!s.isEmpty() && !all.contains(s)) all << s;
    }
    all.sort();
    m_show->clear();
    m_show->addItem(q("Show: All"), q("all"));
    for (const QString& s : std::as_const(all)) m_show->addItem(QStringLiteral("Show: ") + s, s);
    const int at = m_show->findData(now);
    m_show->setCurrentIndex(qMax(0, at));
}

void FindingsList::setRows(const QList<Finding>& rows, const QString& whyEmpty)
{
    const QList<Finding> were = selected();
    const int at = m_table->verticalScrollBar()->value();
    m_whyEmpty = whyEmpty;
    m_model->setRows(rows);
    fillShow();
    m_filter->look(m_search->text(), m_show->currentData().toString());
    QItemSelection again;                      // what was marked stays marked
    QSet<QString> ids;
    for (const Finding& f : were) ids.insert(f.id);
    if (!ids.isEmpty())
        for (int i = 0; i < m_filter->rowCount(); ++i)
            if (ids.contains(m_filter->index(i, 0).data(pagetable::kIdRole).toString())) again.select(m_filter->index(i, 0), m_filter->index(i, m_filter->columnCount() - 1));
    m_table->selectionModel()->select(again, QItemSelectionModel::ClearAndSelect);
    m_table->verticalScrollBar()->setValue(at);
    showBox();
}

void FindingsList::showBox()
{
    int on = 0;
    QList<int> rows;
    for (int i = 0; i < m_filter->rowCount(); ++i) {
        rows << m_filter->mapToSource(m_filter->index(i, 0)).row();
        on += m_model->isTicked(rows.last());
    }
    const int can = m_model->mostTicks(rows);
    m_all->setCheckState(on == 0 ? Qt::Unchecked : on < can ? Qt::PartiallyChecked : Qt::Checked);
    m_all->setEnabled(can > 0);
    m_all->setToolTip(can == 0 ? q("There is nothing here that can be ticked.") : on == can ? q("Takes the ticks off all rows shown.") : m_model->isCopies() ? q("Ticks all copies but one of each title. The one that “Keep by Default” under Compare… says stays.") : q("Ticks all rows shown."));
    const bool none = m_filter->rowCount() == 0;
    m_empty->show(!m_model->rows().isEmpty() ? q("Nothing here matches the search.") : m_whyEmpty, none);
    placeBox();
}

void FindingsList::placeBox()
{
    QHeaderView* h = m_table->horizontalHeader();
    const QSize z = m_all->sizeHint();
    m_all->setGeometry(h->sectionViewportPosition(0) + 9, (h->height() - z.height()) / 2, qMin(z.width(), 20), z.height());
    m_all->raise();
}

bool FindingsList::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_table->horizontalHeader() && (e->type() == QEvent::Resize || e->type() == QEvent::Show)) placeBox();
    if (o == m_table && e->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent*>(e)->key();
        const bool plain = static_cast<QKeyEvent*>(e)->modifiers() == Qt::NoModifier || static_cast<QKeyEvent*>(e)->modifiers() == Qt::KeypadModifier;
        if (plain && key == Qt::Key_Space) {
            QList<int> rows;
            bool all = true;
            for (const QModelIndex& i : m_table->selectionModel()->selectedRows()) {
                rows << m_filter->mapToSource(i).row();
                all = all && (m_model->isTicked(rows.last()) || !m_model->canTick(rows.last()));
            }
            m_model->setKeep(Keep(qBound(0, m_s.checkKeep, 3)));
            if (!rows.isEmpty()) m_model->tick(rows, !all);
            return true;
        }
        if (plain && (key == Qt::Key_Return || key == Qt::Key_Enter)) {
            const QModelIndex i = m_table->currentIndex();
            if (i.isValid()) emit opened(m_model->rows().at(m_filter->mapToSource(i).row()));
            return true;
        }
        if (plain && key == Qt::Key_Delete) {
            if (!selected().isEmpty()) emit deleteWanted();
            return true;
        }
    }
    return QWidget::eventFilter(o, e);
}

QList<Finding> FindingsList::ticked() const
{
    QList<Finding> l;
    QSet<int> shown;
    for (int i = 0; i < m_filter->rowCount(); ++i) {
        const int row = m_filter->mapToSource(m_filter->index(i, 0)).row();
        shown << row;
        if (m_model->isTicked(row)) l << m_model->rows().at(row);
    }
    for (int row = 0; row < m_model->rows().size(); ++row)      // those the search hides are ticked all the same
        if (!shown.contains(row) && m_model->isTicked(row)) l << m_model->rows().at(row);
    return l;
}

QList<Finding> FindingsList::selected() const
{
    QList<Finding> l;
    QModelIndexList rows = m_table->selectionModel()->selectedRows();
    std::sort(rows.begin(), rows.end());
    for (const QModelIndex& i : std::as_const(rows)) l << m_model->rows().at(m_filter->mapToSource(i).row());
    return l;
}

void FindingsList::selectAll()
{
    m_table->setFocus();
    m_table->selectAll();
}

void FindingsList::keepState() { m_table->keepState(); }

// ---------------------------------------------------------------------------------------------------------------
// What will change

QString textsText(int episodes)
{
    return episodes == 1 ? q("The subtitles of 1 episode go to the Trash too, and the copy that stays has none for it.")
                         : QStringLiteral("The subtitles of %1 episodes go to the Trash too, and the copy that stays has none for them.").arg(core::fmt::count(episodes));
}

ListDialog::ListDialog(Look look, const QString& title, const QString& okText, const QString& about, const QList<Line>& lines, const QString& sum, Settings& s, QWidget* parent)
    : AskDialog(title, okText, parent, look == Trash), m_look(look)          // (Enter is Cancel where something goes to the Trash)
{
    say(about);
    const bool arrow = look == Renames || look == Matches;
    const QStringList heads = look == Renames ? QStringList{q("Now"), QString(), q("After")} : look == Matches ? QStringList{q("Title"), QString(), q("What Happens")}
                              : look == Trash ? QStringList{q("Name"), q("Kind"), q("Size")} : QStringList{q("Name"), q("Why")};
    QStandardItemModel* m = nullptr;
    m_table = pagetable::table(this, heads, &m);
    m_table->setItemDelegate(new TwoLines(m_table));
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setAccessibleName(title);
    m_lines = m;
    fillLines(lines);
    if (look == Trash) m->setHeaderData(2, Qt::Horizontal, int(Qt::AlignRight | Qt::AlignVCenter), Qt::TextAlignmentRole);
    m_table->verticalHeader()->setDefaultSectionSize(TwoLines(m_table).sizeHint([this] {
        QStyleOptionViewItem o;
        o.font = m_table->font();
        o.fontMetrics = QFontMetrics(o.font);
        return o;
    }(), {}).height());
    ListColumns c;
    c.key = q("library_check_window_") + QString::number(int(look));
    c.widths = arrow ? QList<int>{330, 40, 380} : look == Trash ? QList<int>{420, 150, 100} : QList<int>{320, 420};
    c.least = arrow ? QList<int>{180, 40, 200} : look == Trash ? QList<int>{200, 110, 0} : QList<int>{180, 200};
    c.fill = arrow ? 2 : look == Trash ? 0 : 1;
    c.fillMin = 220;
    c.minWidth = 36;
    c.sortColumn = -1;
    m_table->setColumns(c, &s.listStates[c.key], &s.tablesKeepWidths);
    m_table->setSortingEnabled(false);          // in the order in which it is done
    body()->addWidget(m_table, 1);
    m_sum = say(sum, true);
    // As high as its rows, up to nine of them, and no higher than the window it belongs to.
    const int row = m_table->verticalHeader()->defaultSectionSize(), room = parent ? parent->window()->height() - 300 : 600;
    const int rows = qBound(2, qMin(int(lines.size()), room / row), 9);
    m_table->setMinimumHeight(rows * row + m_table->horizontalHeader()->sizeHint().height() + 8);
    m_table->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);      // (a list of its own accord wants to be higher)
    resize(qMin(860, parent ? int(parent->window()->width() * 0.92) : 860), minimumSizeHint().height());
    if (look == Stayed)
        if (auto* box = findChild<QDialogButtonBox*>()) box->button(QDialogButtonBox::Cancel)->hide();
}

void ListDialog::fillLines(const QList<Line>& lines)
{
    const bool arrow = m_look == Renames || m_look == Matches;
    for (const Line& l : lines) {
        QList<QStandardItem*> row;
        auto* a = pagetable::cell(l.now);
        a->setData(l.under, pagetable::kMoreRole);
        row << a;
        if (arrow) {
            auto* to = pagetable::cell({});
            to->setData(l.after.isEmpty() ? QString() : q("forward"), pagetable::kStateRole);
            row << to;
        }
        auto* b = pagetable::cell(l.after.isEmpty() ? l.afterUnder : l.after);
        if (!l.after.isEmpty()) b->setData(l.afterUnder, pagetable::kMoreRole);
        else b->setData(q("muted"), pagetable::kToneRole);
        row << b;
        if (m_look == Trash) {
            row << pagetable::cell(l.size);
            row.last()->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        }
        for (QStandardItem* i : std::as_const(row)) {
            i->setEditable(false);
            i->setToolTip(l.tip);
        }
        m_lines->appendRow(row);
    }
}

void ListDialog::setLines(const QList<Line>& lines, const QString& title, const QString& okText, const QString& sum, const QString& why)
{
    m_lines->removeRows(0, m_lines->rowCount());
    fillLines(lines);
    setWindowTitle(title);
    okButton()->setText(okText);
    m_sum->setText(sum);
    setReady(why.isEmpty(), why);
}

QCheckBox* ListDialog::addBox(const QString& text, bool on, const QString& tip)
{
    auto* b = new QCheckBox(text);
    b->setChecked(on);
    b->setToolTip(tip);
    body()->addWidget(b);
    return b;
}

QString ListDialog::sum() const { return m_sum->text(); }

// ---------------------------------------------------------------------------------------------------------------
// Two files beside each other

VersionPanel::VersionPanel(QWidget* parent) : QAbstractButton(parent)
{
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    connect(this, &QAbstractButton::toggled, this, qOverload<>(&QWidget::update));
}

void VersionPanel::setVersion(const QString& name, const QString& size, bool locked)
{
    m_name = name;
    m_size = size;
    m_locked = locked;
    setAccessibleName(QStringLiteral("Keep %1, %2").arg(name, size));
    updateGeometry();
    update();
}

void VersionPanel::setFate(const QString& going, const QString& tip)
{
    m_going = going;
    setToolTip(tip);
    update();
}

QList<SeasonFields*> CompareView::seasonFields() const { return m_table ? m_table->findChildren<SeasonFields*>() : QList<SeasonFields*>(); }

QFont VersionPanel::large() const
{
    QFont f = font();
    if (f.pointSizeF() > 0) f.setPointSizeF(f.pointSizeF() * 1.15);
    f.setWeight(QFont::DemiBold);
    return f;
}
int VersionPanel::headHeight() const { return 16 + QFontMetrics(large()).height() + 4 + QFontMetrics(font()).height() + 8; }
QSize VersionPanel::sizeHint() const { return {QFontMetrics(large()).horizontalAdvance(m_name + m_size) + 90, headHeight()}; }
QSize VersionPanel::minimumSizeHint() const { return {190, headHeight()}; }

void VersionPanel::enterEvent(QEnterEvent* e)
{
    QAbstractButton::enterEvent(e);
    update();
}
void VersionPanel::leaveEvent(QEvent* e)
{
    QAbstractButton::leaveEvent(e);
    update();
}

void VersionPanel::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPalette pal = palette();
    const QColor accent = dash::tone(pal, q("accent")), muted = dash::tone(pal, q("muted")), text = pal.color(QPalette::Text);
    const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
    QColor fill = accent;
    p.setPen(QPen(isChecked() ? accent : dash::thin(pal, underMouse() || hasFocus() ? 0.5 : 0.2), 1.2));
    p.setBrush(isChecked() ? QBrush([&] { fill.setAlphaF(0.12f); return fill; }()) : QBrush(pal.color(QPalette::Base)));
    p.drawRoundedRect(r, 8, 8);
    const QFont big = large();
    const QFontMetrics fm(font()), bm(big);
    const double top = r.top() + 14;
    // the round button
    const QPointF c(r.left() + 24, top + bm.height() / 2.0);
    if (hasFocus()) {
        p.setPen(QPen(dash::thin(pal, 0.5), 1));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(c, 11, 11);
    }
    p.setPen(QPen(isChecked() ? accent : muted, 1.6));
    p.setBrush(Qt::NoBrush);
    if (isChecked()) {
        p.setPen(Qt::NoPen);
        p.setBrush(accent);
        p.drawEllipse(c, 8.5, 8.5);
        p.setBrush(pal.color(QPalette::HighlightedText));
        p.drawEllipse(c, 3.2, 3.2);
    } else {
        p.drawEllipse(c, 7.8, 7.8);
    }
    const double left = r.left() + 42, room = r.right() - 16 - left;
    p.setFont(big);
    p.setPen(text);
    p.drawText(QRectF(left, top, room, bm.height()), Qt::AlignLeft | Qt::AlignVCenter, bm.elidedText(m_name, Qt::ElideRight, int(room - bm.horizontalAdvance(m_size) - 12)));
    p.drawText(QRectF(left, top, room, bm.height()), Qt::AlignRight | Qt::AlignVCenter, m_size);
    p.setFont(font());
    p.setPen(muted);
    p.drawText(QRectF(left, top + bm.height() + 4, room, fm.height()), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(fate(), Qt::ElideRight, int(room)));
}

// ---------------------------------------------------------------------------------------------------------------
// The seasons of a copy

SeasonFields::SeasonFields(const QList<Season>& l, QWidget* parent) : QWidget(parent), m_all(l)
{
    QSizePolicy p(QSizePolicy::Expanding, QSizePolicy::Preferred);
    p.setHeightForWidth(true);
    setSizePolicy(p);
    setAttribute(Qt::WA_TransparentForMouseEvents);              // (a click chooses the copy it lies on)
    QStringList words;
    for (const Season& s : l)
        if (s.state != None) words << (s.number == 0 ? q("Specials") : QStringLiteral("Season %1").arg(s.number)) + (s.state == Both ? q(", in another copy too") : s.state == Only ? q(", only in this one") : q(", partly only in this one"));
    setAccessibleName(words.join(q("; ")));
}

QRect SeasonFields::fieldAt(int i, int w) const
{
    const int least = fontMetrics().horizontalAdvance(q("S00")) + 14, gap = 5, high = fontMetrics().height() + 9;
    const int fits = qMax(1, (w + gap) / (least + gap)), across = qBound(1, int(m_all.size()), fits);
    const double wide = qMin(72.0, double(w - (across - 1) * gap) / across);
    return QRect(int((i % across) * (wide + gap)), (i / across) * (high + gap), int(wide), high);
}
int SeasonFields::heightForWidth(int w) const { return m_all.isEmpty() ? 0 : fieldAt(int(m_all.size()) - 1, w).bottom() + 1; }

void SeasonFields::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPalette pal = palette();
    const QColor ink = pal.color(QPalette::Text), muted = dash::tone(pal, q("muted"));
    QColor both = dash::tone(pal, q("accent")), only = dash::tone(pal, q("warn"));
    both.setAlphaF(0.42f);
    only.setAlphaF(0.36f);
    for (int i = 0; i < m_all.size(); ++i) {
        const Season& s = m_all.at(i);
        const QRectF r = QRectF(fieldAt(i, width())).adjusted(0.5, 0.5, -0.5, -0.5);
        QPainterPath box;
        box.addRoundedRect(r, 5, 5);
        if (s.state == None) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(dash::thin(pal, 0.28), 1, Qt::DashLine));
            p.drawPath(box);
        } else {
            p.fillPath(box, s.state == Only ? only : both);
            if (s.state == Only) p.strokePath(box, QPen(dash::tone(pal, q("warn")), 1));
            if (s.state == Some) {                                // its right half
                p.save();
                p.setClipPath(box);
                p.setCompositionMode(QPainter::CompositionMode_Source);
                p.fillRect(QRectF(r.center().x(), r.top(), r.width(), r.height()), pal.color(QPalette::Base));
                p.setCompositionMode(QPainter::CompositionMode_SourceOver);
                p.fillRect(QRectF(r.center().x(), r.top(), r.width(), r.height()), only);
                p.restore();
            }
        }
        p.setPen(s.state == None ? muted : ink);
        p.drawText(r, Qt::AlignCenter, s.number == 0 ? q("SP") : QStringLiteral("S%1").arg(s.number));
    }
}

// ---------------------------------------------------------------------------------------------------------------

namespace {

constexpr int kFilmRole = Qt::UserRole + 1, kUnder = Qt::UserRole + 2, kYear = Qt::UserRole + 3, kPoster = Qt::UserRole + 4;

// A film of the list: its poster, its title and year, and what could go.
class FilmDelegate : public QStyledItemDelegate {
public:
    FilmDelegate(QListWidget* l, std::function<QPixmap(int row, QSize px)> picture) : QStyledItemDelegate(l), m_picture(std::move(picture)) {}
    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override { return {200, 72}; }
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const bool chosen = o.state & QStyle::State_Selected, over = o.state & QStyle::State_MouseOver;
        if (chosen || over) {
            QColor fill = tone(q("accent"));
            fill.setAlphaF(chosen ? 0.32f : 0.09f);
            p->setPen(Qt::NoPen);
            p->setBrush(fill);
            p->drawRoundedRect(QRectF(o.rect).adjusted(1, 1, -1, -1), 7, 7);
        }
        const QRectF poster(o.rect.left() + 9, o.rect.top() + 7, 39, 58);
        const qreal dpr = p->device()->devicePixelRatioF();
        const QPixmap pic = m_picture(i.row(), (poster.size() * dpr).toSize());
        QPainterPath round;
        round.addRoundedRect(poster, 4, 4);
        p->setClipPath(round);
        if (pic.isNull()) {
            p->fillRect(poster, dash::thin(o.palette, 0.12));
            icons::paint(p, q("video"), QRectF(poster.center().x() - 9, poster.center().y() - 9, 18, 18), dash::tone(o.palette, q("muted")));
        } else {
            p->setRenderHint(QPainter::SmoothPixmapTransform);
            const QSizeF z = QSizeF(pic.size()).scaled(poster.size(), Qt::KeepAspectRatioByExpanding);
            p->drawPixmap(QRectF(poster.center().x() - z.width() / 2, poster.center().y() - z.height() / 2, z.width(), z.height()), pic, pic.rect());
        }
        p->setClipping(false);
        QFont bold = o.font;
        bold.setWeight(QFont::DemiBold);
        const QFontMetrics bm(bold), fm(o.font);
        const int left = int(poster.right()) + 13, room = o.rect.right() - 10 - left;
        const int top = o.rect.top() + (o.rect.height() - 2 * fm.height() - 4) / 2;
        const QString year = i.data(kYear).toString();
        const int yearRoom = year.isEmpty() ? 0 : fm.horizontalAdvance(year) + 8;
        p->setFont(bold);
        p->setPen(o.palette.color(QPalette::Text));
        const QString title = bm.elidedText(i.data().toString(), Qt::ElideRight, room - yearRoom);
        p->drawText(QRect(left, top, room, fm.height()), Qt::AlignLeft | Qt::AlignVCenter, title);
        p->setFont(o.font);
        p->setPen(dash::tone(o.palette, q("muted")));
        p->drawText(QRect(left + bm.horizontalAdvance(title) + 8, top, room, fm.height()), Qt::AlignLeft | Qt::AlignVCenter, year);
        p->drawText(QRect(left, top + fm.height() + 4, room, fm.height()), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(i.data(kUnder).toString(), Qt::ElideRight, room));
        p->restore();
    }

private:
    std::function<QPixmap(int, QSize)> m_picture;
};

QString resolution(const Version& v)
{
    const core::jelly::Stream* s = v.video();
    return s && s->width > 0 ? QStringLiteral("%1 × %2").arg(s->width).arg(s->height) : QString();
}
QString video(const Version& v)
{
    const core::jelly::Stream* s = v.video();
    if (!s) return {};
    QStringList l{core::jelly::codecName(s->codec)};
    if (s->bits > 8) l << QStringLiteral("%1-bit").arg(s->bits);
    if (const QString r = core::jelly::rate(s->bitRate > 0 ? s->bitRate : v.bitRate); !r.isEmpty()) l << r;
    return l.join(q(", "));
}
QString sound(const Version& v)
{
    QStringList l;
    for (const core::jelly::Stream& s : v.streams) {
        if (s.type != QLatin1String("Audio")) continue;
        const QString channels = s.channels == 8 ? q("7.1") : s.channels == 6 ? q("5.1") : s.channels == 2 ? q("Stereo") : s.channels == 1 ? q("Mono") : QString();
        const QString lang = core::jelly::language(s.language);
        QStringList words{core::check::soundCodec(s.codec), channels, lang == QLatin1String("Unknown") ? QString() : lang};
        words.removeAll(QString());
        const QString one = words.join(q(", "));
        if (!l.contains(one)) l << one;
    }
    return l.join(QStringLiteral("  ·  "));
}
QString subtitles(const Version& v)
{
    QStringList l;
    for (const core::jelly::Stream& s : v.streams)
        if (s.type == QLatin1String("Subtitle"))
            if (const QString lang = core::jelly::language(s.language); !l.contains(lang)) l << lang;
    if (l == QStringList{q("Unknown")}) return q("Language Unknown");
    return l.isEmpty() ? (v.streams.isEmpty() ? QString() : q("None")) : l.join(q(", "));
}
int channels(const Version& v)
{
    int n = 0;
    for (const core::jelly::Stream& s : v.streams)
        if (s.type == QLatin1String("Audio")) n = qMax(n, s.channels);
    return n;
}

}  // namespace

CompareView::CompareView(Settings& s, QWidget* parent) : QWidget(parent), m_s(s)
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    m_board = new Dashboard(s, q("library_check_compare"));
    m_board->grid()->setRowHeights(40, 110);                // (all of it fits into 1100x700)
    v->addWidget(m_board);
    m_board->add({.id = q("films"), .name = q("Titles"), .usual = QRect(0, 0, 3, 7), .least = QSize(2, 3), .fill = [this](QVBoxLayout* l) {
        m_list = new QListWidget;
        m_list->setObjectName(q("jellyMenu"));                    // (a list without a frame, on its card)
        m_list->setFrameShape(QFrame::NoFrame);
        m_list->viewport()->setAutoFillBackground(false);
        m_list->setAccessibleName(q("Titles"));
        m_list->setMouseTracking(true);
        m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        m_list->setUniformItemSizes(true);
        m_list->setItemDelegate(new FilmDelegate(m_list, [this](int row, QSize px) {
            return m_jelly && row < m_films.size() && !m_films.at(row).poster.isNull() ? m_jelly->picture(m_films.at(row).poster, px) : QPixmap();
        }));
        connect(m_list, &QListWidget::currentRowChanged, this, [this](int r) {
            if (r < 0 || r == m_at || r >= m_films.size()) return;
            m_at = r;
            m_keep = keepFirst(m_films.at(r).versions, rule());
            show();
            emit changed();
        });
        l->addWidget(m_list, 1);
    }});
    m_board->add({.id = q("keep"), .name = q("Keep by Default"), .usual = QRect(0, 7, 3, 3), .least = QSize(2, 2), .fill = [this](QVBoxLayout* l) {
        m_rule = new QComboBox;
        m_rule->setAccessibleName(q("Keep by Default"));
        for (const Keep k : {Keep::Better, Keep::Smaller, Keep::Newer, Keep::Plays}) m_rule->addItem(keepText(k), int(k));
        m_rule->setCurrentIndex(qMax(0, m_rule->findData(m_s.checkKeep)));
        connect(m_rule, &QComboBox::activated, this, [this] {
            m_s.checkKeep = m_rule->currentData().toInt();
            if (const Finding* f = film()) m_keep = keepFirst(f->versions, rule());
            showList();
            show();
            emit changed();
            emit settingsChanged();
        });
        l->addWidget(m_rule);
        auto* about = pagetable::note(q("Chosen first for every title here. The other one can still be picked."));
        about->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        l->addWidget(about, 1);
    }});
    m_board->add({.id = q("film"), .name = q("Title"), .usual = QRect(3, 0, 9, 10), .least = QSize(4, 5), .fill = [this](QVBoxLayout* l) {
        auto* inner = new QWidget;
        auto* iv = new QVBoxLayout(inner);
        iv->setContentsMargins(0, 4, 6, 0);
        iv->setSpacing(12);
        m_table = new QWidget;
        m_grid = new QGridLayout(m_table);
        m_grid->setContentsMargins(0, 0, 0, 0);
        m_grid->setHorizontalSpacing(16);
        m_grid->setVerticalSpacing(16);
        iv->addWidget(m_table);
        iv->addStretch(1);
        l->addWidget(dash::scrolled(inner), 1);
        m_foot = new QWidget;
        auto* f = new QHBoxLayout(m_foot);
        f->setContentsMargins(0, 0, 0, 0);
        f->setSpacing(10);
        auto* play = new QWidget;
        m_play = new WrapRow(8);
        play->setLayout(m_play);
        QSizePolicy policy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        policy.setHeightForWidth(true);
        play->setSizePolicy(policy);
        m_place = new QLabel;
        m_place->setObjectName(q("muted"));
        m_next = new QPushButton(q("Next Title"));
        m_next->setLayoutDirection(Qt::RightToLeft);           // its arrow behind the words
        connect(m_next, &QPushButton::clicked, this, &CompareView::next);
        f->addWidget(play, 1);
        f->addWidget(m_place);
        f->addWidget(m_next);
        l->addWidget(m_foot);
    }});
    m_board->start();
    connect(m_board, &Dashboard::changed, this, &CompareView::settingsChanged);
}

Keep CompareView::rule() const { return Keep(qBound(0, m_s.checkKeep, 3)); }

void CompareView::setJellyfin(JellyfinClient* c)
{
    m_jelly = c;
    if (c) connect(c, &JellyfinClient::pictureReady, this, [this] { if (m_list) m_list->viewport()->update(); });
}

void CompareView::setFilms(const QList<Finding>& l)
{
    const QString now = film() ? film()->id : QString();
    const int was = m_at, keep = m_keep;
    m_films = l;
    m_at = -1;
    for (int i = 0; i < l.size(); ++i)
        if (l.at(i).id == now) m_at = i;
    if (m_at < 0 && !l.isEmpty()) {
        m_at = qBound(0, was, int(l.size()) - 1);
        m_keep = keepFirst(l.at(m_at).versions, rule());
    } else if (m_at >= 0) {
        m_keep = qMin(keep, int(l.at(m_at).versions.size()) - 1);
    }
    showList();
    show();
    emit changed();
}

void CompareView::setLocked(const QString& why)
{
    if (why == m_why) return;
    m_why = why;
    show();
}

void CompareView::choose(const QString& id)
{
    for (int i = 0; i < m_films.size(); ++i) {
        if (m_films.at(i).id != id) continue;
        m_at = i;
        m_keep = keepFirst(m_films.at(i).versions, rule());
    }
    showList();
    show();
    emit changed();
}

void CompareView::next()
{
    if (m_films.isEmpty()) return;
    m_at = (m_at + 1) % int(m_films.size());
    m_keep = keepFirst(m_films.at(m_at).versions, rule());
    showList();
    show();
    emit changed();
}

void CompareView::setKeep(int i)
{
    if (i == m_keep) return;
    m_keep = i;
    show();
    emit changed();
}

void CompareView::showList()
{
    if (!m_list) return;
    const QSignalBlocker quiet(m_list);
    m_list->clear();
    for (const Finding& f : std::as_const(m_films)) {
        auto* i = new QListWidgetItem(f.name, m_list);
        i->setData(kYear, f.year > 0 ? QString::number(f.year) : QString());
        i->setData(kUnder, f.size == 0 && !f.why.isEmpty() ? q("Frees no room") : couldGo(f.versions, rule()) <= 0 ? q("Nothing is in both") : QStringLiteral("%1 could go").arg(core::fmt::size(couldGo(f.versions, rule()))));
        i->setToolTip(f.why.isEmpty() ? f.what : f.what + QLatin1Char('\n') + f.why);
    }
    m_list->setCurrentRow(m_at);
}

void CompareView::show()
{
    if (!m_grid) return;
    m_panels.clear();
    for (int i = 0; i < m_grid->rowCount(); ++i) m_grid->setRowMinimumHeight(i, 0);
    while (QLayoutItem* i = m_grid->takeAt(0)) {
        if (QWidget* w = i->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete i;
    }
    for (int i = 0; i < m_grid->columnCount(); ++i) {
        m_grid->setColumnStretch(i, 0);
        m_grid->setColumnMinimumWidth(i, 0);
    }
    const Finding* f = film();
    m_foot->setVisible(f);
    m_board->grid()->setTitle(q("film"), f ? withYear(*f) : q("Title"));
    if (!f) {
        auto* none = new QLabel(q("Nothing is here twice."));
        none->setObjectName(q("emptyText"));
        none->setAlignment(Qt::AlignCenter);
        m_grid->addWidget(none, 0, 0);
        m_grid->setColumnStretch(0, 1);
        return;
    }
    const QList<Version>& all = f->versions;
    const QStringList names = versionNames(all);
    const bool shows = isShow(*f);
    const QSet<int> away = others(*f, m_keep);
    int row = 0;
    const auto label = [&](const QString& text) {
        auto* l = new QLabel(text);
        l->setObjectName(q("muted"));
        l->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        l->setWordWrap(true);
        l->setMinimumWidth(110);
        l->setMaximumWidth(150);
        m_grid->addWidget(l, row, 0);
        return l;
    };
    // One row of facts; best: which of them are the better ones there (none: all are alike).
    using Sign = QPair<QString, QString>;                        // an icon and its color
    const auto facts = [&](const QString& name, const std::function<QString(const Version&)>& text, const QSet<int>& best = {}, const std::function<Sign(const Version&)>& signs = {}) {
        QStringList l;
        for (const Version& v : all) l << text(v);
        if (std::all_of(l.cbegin(), l.cend(), [](const QString& t) { return t.isEmpty(); })) return;
        label(name);
        for (int i = 0; i < all.size(); ++i) {
            const Sign sign = l.at(i).isEmpty() ? Sign() : signs ? signs(all.at(i)) : best.contains(i) ? Sign(q("check"), q("ok")) : Sign();
            auto* t = new pathcells::SignLabel;
            t->setText(l.at(i).isEmpty() ? QStringLiteral("–") : l.at(i));
            t->setTextFormat(Qt::PlainText);
            t->setWordWrap(true);
            t->setAlignment(Qt::AlignLeft | Qt::AlignTop);
            t->setContentsMargins(0, 0, 12, 0);
            t->setSign(sign.first, sign.second.isEmpty() ? QColor() : tone(sign.second), 17);
            t->setAttribute(Qt::WA_TransparentForMouseEvents);           // a click chooses the panel it lies on
            m_grid->addWidget(t, row, i + 1);
        }
        ++row;
    };
    const auto most = [&](const std::function<double(const Version&)>& of) {      // those that have the most of it; none: alike
        double top = 0;
        for (const Version& v : all) top = qMax(top, of(v));
        QSet<int> best;
        for (int i = 0; i < all.size(); ++i)
            if (of(all.at(i)) == top) best << i;
        return best.size() == all.size() ? QSet<int>() : best;
    };
    label(q("Keep"))->setContentsMargins(0, 16, 0, 0);
    for (int i = 0; i < all.size(); ++i) {
        auto* p = new VersionPanel;
        const QString name = versionText(all.at(i));             // (its size is beside it)
        p->setVersion(shows ? copyTitle(all.at(i)) : name.isEmpty() || names.at(i).startsWith(QLatin1String("File ")) ? names.at(i).section(q(" ("), 0, 0) : name, core::fmt::size(all.at(i).size), !m_why.isEmpty());
        if (shows && i != m_keep) {
            const QString goes = goingText(*f, i, away), only = episodesText(goingOf(*f, i, away).only);
            p->setFate(goes.isEmpty() ? q("Stays: nothing in it is in the other one") : goes == QLatin1String("Everything") ? q("Goes to the Trash") : QStringLiteral("Goes to the Trash: %1").arg(goes),
                       all.at(i).folder + (only.isEmpty() ? QString() : q("\nOnly in this one:\n") + only));
        } else {
            p->setToolTip(shows ? all.at(i).folder : all.at(i).paths.join(QLatin1Char('\n')));
        }
        p->setChecked(i == m_keep);
        p->setAutoExclusive(true);
        connect(p, &QAbstractButton::clicked, this, [this, i] { setKeep(i); });
        m_grid->setColumnStretch(i + 1, 1);
        m_grid->setColumnMinimumWidth(i + 1, 190);
        m_panels << p;
    }
    m_grid->setRowMinimumHeight(row++, m_panels.first()->headHeight() - 6);
    const auto at = [&all](const Version& v) { return int(&v - all.constData()); };
    if (shows) {
        facts(q("Folder"), [&](const Version& v) { return copyPlace(*f, at(v)); });
        facts(q("Episodes"), [](const Version& v) { return QStringLiteral("%1 in %2").arg(core::fmt::count(v.episodes.size()), copyText(v)); }, most([](const Version& v) { return double(v.episodes.size()); }));
    }
    if (!shows) {
        const auto inFolder = [&](const Version& v) {            // "Movies/Metropolis (1927)"
            const QString p = v.path().left(v.path().lastIndexOf(QLatin1Char('/')));
            return f->root.isEmpty() || (p != f->root && !p.startsWith(f->root + QLatin1Char('/'))) ? p : f->folder.section(QLatin1Char('/'), 0, 0) + p.mid(f->root.size());
        };
        facts(q("File"), [](const Version& v) {
            QStringList l;
            for (const QString& p : v.paths) l << core::fmt::breakable(p.section(QLatin1Char('/'), -1));
            return l.join(QLatin1Char('\n'));
        });
        facts(q("Folder"), [&](const Version& v) { return core::fmt::breakable(inFolder(v)); });
    }
    facts(q("Picture"), resolution, most([](const Version& v) { return v.video() ? double(v.video()->width) : 0; }));
    facts(q("Video"), video);
    facts(q("Sound"), sound, most([](const Version& v) { return double(channels(v)); }));
    if (shows) {
        const auto beside = [](const Version& v) { return int(std::count_if(v.episodes.cbegin(), v.episodes.cend(), [](const Episode& e) { return e.texts; })); };
        const bool any = std::any_of(all.cbegin(), all.cend(), [&](const Version& v) { return beside(v) > 0; });
        facts(q("Subtitles"), [&](const Version& v) {
            const int n = beside(v);
            if (!any) return subtitles(v);
            if (n == 0) return subtitles(v).isEmpty() || subtitles(v) == QLatin1String("None") ? q("None beside its episodes") : subtitles(v);
            return n == v.episodes.size() ? q("Beside every episode") : QStringLiteral("Beside %1 of %2 episodes").arg(core::fmt::count(n), core::fmt::count(v.episodes.size()));
        }, any ? most([&](const Version& v) { return double(beside(v)); }) : QSet<int>());
    } else {
        facts(q("Subtitles"), subtitles, most([](const Version& v) { const QString t = subtitles(v); return t.isEmpty() || t == QLatin1String("None") ? 0.0 : 1.0 + double(t.count(QLatin1Char(','))); }));
    }
    const auto cutOff = [&](const Version& v) { return core::check::muchShorter(v, all); };
    facts(q("Length"), [&](const Version& v) { return v.ticks <= 0 ? QString() : core::jelly::clock(v.ticks) + (cutOff(v) ? q(", much shorter: not the whole film?") : QString()); }, {},
          [&](const Version& v) { return cutOff(v) ? Sign(q("alert"), q("warn")) : Sign(); });
    facts(q("Added"), [](const Version& v) { return v.added.isValid() ? QLocale(QLocale::English).toString(v.added.toLocalTime().date(), q("MMMM d, yyyy")) : QString(); });
    facts(q("Plays on Most Devices"), [](const Version& v) {
        const QString h = heavyText(v);
        return v.streams.isEmpty() ? QString() : h.isEmpty() ? q("Yes, as it is") : QStringLiteral("Has to be converted: %1").arg(h);
    }, {}, [](const Version& v) { return v.streams.isEmpty() ? Sign() : heavyText(v).isEmpty() ? Sign(q("check"), q("ok")) : Sign(q("refresh"), q("warn")); });
    if (shows) {
        facts(q("Only in This One"), [&](const Version& v) { const QString t = onlyText(*f, at(v)); return t.isEmpty() ? q("Nothing") : t; }, {},
              [&](const Version& v) { return onlyText(*f, at(v)).isEmpty() ? Sign() : Sign(q("alert"), q("warn")); });
        QMap<int, int> numbers;                                  // every season that one of them has
        for (const Version& v : all)
            for (const Episode& e : v.episodes) ++numbers[e.season];
        label(q("Seasons"));
        for (int i = 0; i < all.size(); ++i) {
            QHash<int, int> has, alone;
            for (const Episode& e : all.at(i).episodes) ++has[e.season];
            for (const Episode& e : onlyIn(*f, i)) ++alone[e.season];
            QList<SeasonFields::Season> l;
            for (const int n : numbers.keys()) l << SeasonFields::Season{n, !has.value(n) ? SeasonFields::None : !alone.value(n) ? SeasonFields::Both : alone.value(n) == has.value(n) ? SeasonFields::Only : SeasonFields::Some};
            auto* fields = new SeasonFields(l);
            auto* holder = new QWidget;                          // as far from the panel's edges as the facts
            holder->setAttribute(Qt::WA_TransparentForMouseEvents);
            auto* in = new QVBoxLayout(holder);
            in->setContentsMargins(17, 0, 14, 4);
            in->addWidget(fields);
            QSizePolicy policy(QSizePolicy::Expanding, QSizePolicy::Preferred);
            policy.setHeightForWidth(true);
            holder->setSizePolicy(policy);
            m_grid->addWidget(holder, row, i + 1);
        }
        ++row;
    }
    m_grid->setRowMinimumHeight(row, 2);                         // the panels go on a little below the last fact
    for (int i = 0; i < all.size(); ++i) {
        m_grid->addWidget(m_panels.at(i), 0, i + 1, row + 1, 1);
        m_panels.at(i)->lower();
    }
    m_grid->setRowMinimumHeight(++row, 2);
    ++row;
    if (shows) {
        label({});
        bool blue = false, yellow = false, half = false;         // only what can be seen is explained
        for (int i = 0; i < all.size(); ++i) {
            QHash<int, int> has, alone;
            for (const Episode& e : all.at(i).episodes) ++has[e.season];
            for (const Episode& e : onlyIn(*f, i)) ++alone[e.season];
            for (auto s = has.cbegin(); s != has.cend(); ++s) (!alone.value(s.key()) ? blue : alone.value(s.key()) == s.value() ? yellow : half) = true;
        }
        QStringList says;
        if (blue) says << q("Blue seasons are in another copy too.");
        if (yellow) says << q("Yellow seasons are only in this copy, and stay.");
        if (half) says << q("Where a season has both colors, some of its episodes are only in this copy, and stay.");
        auto* t = new QLabel(says.join(QLatin1Char(' ')));
        t->setObjectName(q("muted"));
        t->setWordWrap(true);
        m_grid->addWidget(t, row++, 1, 1, int(all.size()));
        if (const int n = textsLost(*f, away)) {
            label({});
            auto* w = new QLabel(textsText(n));
            w->setObjectName(q("compareTexts"));
            w->setWordWrap(true);
            w->setProperty("tone", q("warn"));
            m_grid->addWidget(w, row++, 1, 1, int(all.size()));
        }
    }
    if (!f->why.isEmpty()) {
        label({});
        auto* t = new QLabel(f->why);
        t->setWordWrap(true);
        t->setProperty("tone", q("warn"));
        m_grid->addWidget(t, row++, 1, 1, int(all.size()));
    }
    while (QLayoutItem* i = m_play->takeAt(0)) {
        if (i->widget()) i->widget()->deleteLater();
        if (i->widget()) i->widget()->hide();
        delete i;
    }
    if (!shows && std::any_of(all.cbegin(), all.cend(), [](const Version& v) { return !v.item.isEmpty(); })) {
        for (int i = 0; i < all.size(); ++i) {
            auto* b = new QPushButton(QStringLiteral("Play %1").arg(names.at(i)));
            b->setIcon(icons::icon(q("youtube"), QApplication::palette().color(QPalette::ButtonText), 14));
            connect(b, &QPushButton::clicked, this, [this, i] { if (film()) emit playWanted(*film(), i); });
            m_play->addWidget(b);
        }
    }
    m_next->setIcon(icons::icon(q("forward"), QApplication::palette().color(QPalette::ButtonText), 14));
    m_next->setEnabled(m_films.size() > 1);
    m_next->setToolTip(m_films.size() > 1 ? QString() : q("This is the only title that is here twice."));
    m_place->setText(QStringLiteral("Title %1 of %2").arg(m_at + 1).arg(m_films.size()));
}

}  // namespace librarycheck
