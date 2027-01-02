#include "SpaceLists.h"

#include "FileIcons.h"
#include "PathCells.h"
#include "Themes.h"
#include "core/FileKinds.h"
#include "core/Format.h"

#include <QApplication>
#include <QCollator>
#include <QDateTime>
#include <QLocale>
#include <QPainter>
#include <QStyle>

#include <algorithm>

using namespace core::space;

namespace spacelist {

QString endingText(const QString& ending) { return ending.isEmpty() ? QStringLiteral("No Extension") : QLatin1Char('.') + ending; }

QString dateText(quint32 seconds)
{
    return seconds ? QLocale::system().toString(QDateTime::fromSecsSinceEpoch(seconds).date(), QLocale::ShortFormat) : QString();
}

QString shownName(const QString& name)
{
    QString s = name;
    for (QChar& c : s)
        if (c < QLatin1Char(' ')) c = QChar(0x2423);   // ␣
    return s;
}

static constexpr int kRight = int(Qt::AlignRight | Qt::AlignVCenter), kLeft = int(Qt::AlignLeft | Qt::AlignVCenter);

static QString share(double part, double all) { return core::fmt::percent(all > 0 ? 100.0 * part / all : 0, 1); }

// By name as people count: "Season 2" before "Season 10".
static void byText(std::vector<std::pair<QString, quint32>>* all, Qt::SortOrder order)
{
    QCollator c;
    c.setNumericMode(true);
    c.setCaseSensitivity(Qt::CaseInsensitive);
    std::vector<std::pair<QCollatorSortKey, quint32>> keys;
    keys.reserve(all->size());
    for (const auto& [text, node] : *all) keys.emplace_back(c.sortKey(text), node);
    std::stable_sort(keys.begin(), keys.end(), [order](const auto& a, const auto& b) { return order == Qt::AscendingOrder ? a.first.compare(b.first) < 0 : b.first.compare(a.first) < 0; });
    for (size_t i = 0; i < keys.size(); ++i) (*all)[i].second = keys[i].second;
}

template <class F>
static void byNumber(std::vector<quint32>* all, Qt::SortOrder order, F number)
{
    std::stable_sort(all->begin(), all->end(), [&](quint32 a, quint32 b) { return order == Qt::AscendingOrder ? number(a) < number(b) : number(a) > number(b); });
}

// ---------------------------------------------------------------------------------------------------------------
// The folders

void TreeModel::setTree(const TreePtr& t)
{
    beginResetModel();
    m_tree = t;
    m_open.clear();
    m_rows.clear();
    if (t && !t->isEmpty()) {
        m_open.insert(0);
        m_rows.push_back({0, 0});
        fill(&m_rows, 0, 1);
    }
    endResetModel();
}

void TreeModel::setSame(const TreePtr& t)
{
    m_tree = t;
    again();
}

QStringList TreeModel::openPaths() const
{
    QStringList out;
    if (m_tree)
        for (quint32 n : m_open)
            if (m_tree->isThere(n)) out << m_tree->path(n);
    out.sort();
    return out;
}

void TreeModel::openThese(const QStringList& paths)
{
    if (!m_tree) return;
    for (const QString& p : paths)
        if (const quint32 n = m_tree->find(p); n != kNone && m_tree->at(n).isFolder()) m_open.insert(n);
    again();
}

bool TreeModel::canOpen(int row) const
{
    const quint32 n = node(row);
    return n != kNone && m_tree->at(n).count > 0 && n != 0;
}

std::vector<quint32> TreeModel::sorted(quint32 folder) const
{
    std::vector<quint32> all(m_tree->begin(folder), m_tree->end(folder));   // (the largest first)
    const auto at = [this](quint32 n) -> const Node& { return m_tree->at(n); };
    switch (m_sort) {
    case Name: {
        std::vector<std::pair<QString, quint32>> texts;
        texts.reserve(all.size());
        for (quint32 n : all) texts.emplace_back(m_tree->name(n), n);
        byText(&texts, m_order);
        for (size_t i = 0; i < all.size(); ++i) all[i] = texts[i].second;
        break;
    }
    case Share:
    case Size:
        if (m_order == Qt::AscendingOrder) std::reverse(all.begin(), all.end());
        break;
    case Disk: byNumber(&all, m_order, [&](quint32 n) { return at(n).disk; }); break;
    case Items: byNumber(&all, m_order, [&](quint32 n) { return at(n).isFolder() ? qint64(at(n).files) + at(n).folders : -1; }); break;
    case Files: byNumber(&all, m_order, [&](quint32 n) { return at(n).isFolder() ? qint64(at(n).files) : -1; }); break;
    case Folders: byNumber(&all, m_order, [&](quint32 n) { return at(n).isFolder() ? qint64(at(n).folders) : -1; }); break;
    case Modified: byNumber(&all, m_order, [&](quint32 n) { return at(n).modified; }); break;
    }
    return all;
}

void TreeModel::fill(std::vector<Row>* to, quint32 folder, int depth) const
{
    for (quint32 n : sorted(folder)) {
        to->push_back({n, depth});
        if (m_open.contains(n) && m_tree->at(n).count) fill(to, n, depth + 1);
    }
}

void TreeModel::setOpen(int row, bool open)
{
    if (!canOpen(row) || isOpen(row) == open) return;
    const quint32 n = node(row);
    if (open) {
        m_open.insert(n);
        std::vector<Row> more;
        fill(&more, n, depth(row) + 1);
        beginInsertRows({}, row + 1, row + int(more.size()));
        m_rows.insert(m_rows.begin() + row + 1, more.begin(), more.end());
        endInsertRows();
    } else {
        m_open.remove(n);
        int last = row;
        while (last + 1 < int(m_rows.size()) && depth(last + 1) > depth(row)) ++last;
        beginRemoveRows({}, row + 1, last);
        m_rows.erase(m_rows.begin() + row + 1, m_rows.begin() + last + 1);
        endRemoveRows();
    }
    emit dataChanged(index(row, 0), index(row, 0));
}

int TreeModel::rowOf(quint32 node) const
{
    const auto it = std::find_if(m_rows.begin(), m_rows.end(), [node](const Row& r) { return r.node == node; });
    return it == m_rows.end() ? -1 : int(it - m_rows.begin());
}

int TreeModel::reveal(quint32 node)
{
    if (!m_tree || node >= m_tree->size() || !m_tree->isThere(node)) return -1;
    std::vector<quint32> around;
    for (quint32 n = node; n; n = m_tree->at(n).parent) around.push_back(m_tree->at(n).parent);
    for (auto n = around.rbegin(); n != around.rend(); ++n)
        if (*n && !m_open.contains(*n)) setOpen(rowOf(*n), true);
    return rowOf(node);
}

void TreeModel::again()
{
    emit layoutAboutToBeChanged();
    const QModelIndexList before = persistentIndexList();
    std::vector<quint32> nodes;
    for (const QModelIndex& i : before) nodes.push_back(node(i.row()));
    m_rows.clear();
    if (m_tree && !m_tree->isEmpty()) {
        m_rows.push_back({0, 0});
        fill(&m_rows, 0, 1);
    }
    QHash<quint32, int> rows;
    for (quint32 n : nodes) rows.insert(n, -1);
    for (size_t r = 0; r < m_rows.size(); ++r)
        if (const auto it = rows.find(m_rows[r].node); it != rows.end()) *it = int(r);
    QModelIndexList after;
    for (qsizetype i = 0; i < before.size(); ++i) {
        const int r = rows.value(nodes[size_t(i)], -1);
        after << (r < 0 ? QModelIndex() : index(r, before.at(i).column()));
    }
    changePersistentIndexList(before, after);
    emit layoutChanged();
}

void TreeModel::sort(int column, Qt::SortOrder order)
{
    if (column < 0 || (column == m_sort && order == m_order)) return;
    m_sort = column;
    m_order = order;
    again();
}

QVariant TreeModel::headerData(int section, Qt::Orientation o, int role) const
{
    if (o != Qt::Horizontal || section < 0 || section >= ColumnCount) return {};
    static const char* const names[ColumnCount] = {"Folder", "% of Parent", "Size", "Allocated", "Items", "Files", "Folders", "Modified"};
    if (role == Qt::DisplayRole) return QString::fromLatin1(names[section]);
    if (role == Qt::TextAlignmentRole) return section <= Share ? kLeft : kRight;
    if (role == Qt::InitialSortOrderRole) return int(section == Name ? Qt::AscendingOrder : Qt::DescendingOrder);
    if (role == Qt::ToolTipRole) {
        static const char* const tips[ColumnCount] = {"", "How much of the folder around it this is.", "The bytes in it.", "The room it takes on the drive.",
                                                      "Files and folders in it, all the way down.", "Files in it, all the way down.", "Folders in it, all the way down.", "When the newest file in it was changed."};
        return QString::fromLatin1(tips[section]);
    }
    return {};
}

QVariant TreeModel::data(const QModelIndex& i, int role) const
{
    const quint32 n = node(i.row());
    if (n == kNone) return {};
    const Node& f = m_tree->at(n);
    if (role == Qt::DisplayRole) {
        switch (i.column()) {
        case Name: return shownName(n ? m_tree->name(n) : !m_tree->about().title.isEmpty() ? m_tree->about().title : m_tree->name(0));
        case Size: return core::fmt::size(f.size);
        case Disk: return core::fmt::size(f.disk);
        case Items: return f.isFolder() ? core::fmt::count(qint64(f.files) + f.folders) : QString();
        case Files: return f.isFolder() ? core::fmt::count(f.files) : QString();
        case Folders: return f.isFolder() ? core::fmt::count(f.folders) : QString();
        case Modified: return dateText(f.modified);
        default: return {};
        }
    }
    if (role == Qt::TextAlignmentRole) return i.column() <= Share ? kLeft : kRight;
    if (role == Qt::ForegroundRole && i.column() == Modified) return dash::tone(QApplication::palette(), QStringLiteral("muted"));
    if (i.column() == Share) {
        const double part = n ? double(f.size) : 1, all = n ? double(m_tree->at(f.parent).size) : 1;
        if (role == kShareRole) return all > 0 ? part / all : 0.0;
        if (role == kNumberRole || role == Qt::AccessibleTextRole) return share(part, all);
    }
    if (i.column() != Name) return {};
    switch (role) {
    case kDepthRole: return depth(i.row());
    case kOpenRole: return f.isFolder() && f.count ? QVariant(int(m_open.contains(n))) : QVariant();
    case kNoteRole: return f.flags & IsClosed ? QVariant(QStringLiteral("couldn't be read")) : f.flags & IsTwin ? QVariant(QStringLiteral("counted elsewhere")) : QVariant();
    case Qt::DecorationRole: {
        if (!n) return QStringLiteral("drive");
        if (f.isFolder()) return QStringLiteral("folder");
        return icons::nameOf(core::files::kindOf(m_tree->name(n), false));
    }
    case Qt::ToolTipRole: {
        QString tip = m_tree->path(n);
        if (f.flags & IsClosed) tip += QStringLiteral("\nThe user you sign in as may not look into this folder: what is in it isn't counted.");
        if (f.flags & IsTwin)
            if (const quint32 at = m_tree->twinOf(n); at != kNone) tip += QStringLiteral("\nThe same file is also at %1: it takes its space once, and is counted there.").arg(m_tree->path(at));
        if (f.flags & IsLink) tip += QStringLiteral("\nA link to another place: what is there isn't counted here.");
        return tip;
    }
    default: return {};
    }
}

// ---------------------------------------------------------------------------------------------------------------
// The file types

void TypesModel::set(const TreePtr& t, const SpaceColors& colors)
{
    beginResetModel();
    m_tree = t;
    m_colors = colors;
    m_rows = t ? t->typesBySize() : std::vector<quint16>();
    m_all = t ? t->bytesOfFiles() : 0;
    order();
    endResetModel();
}

int TypesModel::rowOf(int type) const
{
    const auto it = std::find(m_rows.begin(), m_rows.end(), type);
    return type < 0 || it == m_rows.end() ? -1 : int(it - m_rows.begin());
}

void TypesModel::order()
{
    if (!m_tree) return;
    const auto& t = m_tree->types();
    std::stable_sort(m_rows.begin(), m_rows.end(), [&](quint16 a, quint16 b) {
        if (m_order == Qt::DescendingOrder) std::swap(a, b);
        if (m_sort == Ending) return t[a].ending < t[b].ending;
        if (m_sort == Files) return t[a].files < t[b].files;
        return t[a].size < t[b].size;
    });
}

void TypesModel::sort(int column, Qt::SortOrder order)
{
    if (column < 0 || (column == m_sort && order == m_order)) return;
    m_sort = column;
    m_order = order;
    emit layoutAboutToBeChanged();
    const QModelIndexList before = persistentIndexList();
    std::vector<int> types;
    for (const QModelIndex& i : before) types.push_back(type(i.row()));
    this->order();
    QModelIndexList after;
    for (qsizetype i = 0; i < before.size(); ++i) after << index(rowOf(types[size_t(i)]), before.at(i).column());
    changePersistentIndexList(before, after);
    emit layoutChanged();
}

QVariant TypesModel::headerData(int section, Qt::Orientation o, int role) const
{
    if (o != Qt::Horizontal || section < 0 || section >= ColumnCount) return {};
    static const char* const names[ColumnCount] = {"Extension", "% of Total", "Size", "Files"};
    if (role == Qt::DisplayRole) return QString::fromLatin1(names[section]);
    if (role == Qt::TextAlignmentRole) return section == Ending ? kLeft : kRight;
    if (role == Qt::InitialSortOrderRole) return int(section == Ending ? Qt::AscendingOrder : Qt::DescendingOrder);
    return {};
}

QVariant TypesModel::data(const QModelIndex& i, int role) const
{
    const int n = type(i.row());
    if (n < 0) return {};
    const Type& t = m_tree->types()[size_t(n)];
    if (role == Qt::TextAlignmentRole) return i.column() == Ending ? kLeft : kRight;
    if (role == kColorRole && i.column() == Ending) return m_colors.of(n);
    if (role == Qt::ToolTipRole) return QStringLiteral("%1: %2 in %3").arg(endingText(t.ending), core::fmt::size(t.size), core::fmt::countOf(t.files, QStringLiteral("file"), QStringLiteral("files")));
    if (role != Qt::DisplayRole) return {};
    switch (i.column()) {
    case Ending: return t.ending.isEmpty() ? QStringLiteral("No Extension") : endingText(t.ending);
    case Share: return share(double(t.size), double(m_all));
    case Size: return core::fmt::size(t.size);
    case Files: return core::fmt::count(t.files);
    default: return {};
    }
}

// ---------------------------------------------------------------------------------------------------------------
// The biggest files

void FilesModel::set(const TreePtr& t, const SpaceColors& colors, const Biggest& files)
{
    beginResetModel();
    m_tree = t;
    m_colors = colors;
    m_rows = files.files;
    m_all = t ? t->bytesOfFiles() : 0;
    m_largest = !m_rows.empty() ? t->at(m_rows.front()).size : 0;
    QSet<quint32> still;
    for (quint32 n : m_rows)
        if (m_ticks.contains(n)) still.insert(n);
    m_ticks = still;
    order();
    endResetModel();
    emit ticksChanged();
}

int FilesModel::rowOf(quint32 node) const
{
    const auto it = std::find(m_rows.begin(), m_rows.end(), node);
    return it == m_rows.end() ? -1 : int(it - m_rows.begin());
}

std::vector<quint32> FilesModel::ticked() const
{
    std::vector<quint32> out;
    for (quint32 n : m_rows)
        if (m_ticks.contains(n)) out.push_back(n);
    return out;
}

void FilesModel::setTicked(const QList<int>& rows, bool on)
{
    for (int r : rows) {
        const quint32 n = node(r);
        if (n == kNone || on == m_ticks.contains(n)) continue;
        if (on) m_ticks.insert(n);
        else m_ticks.remove(n);
        emit dataChanged(index(r, Tick), index(r, Tick));
    }
    emit ticksChanged();
}

void FilesModel::tickAll(bool on)
{
    m_ticks.clear();
    if (on)
        for (quint32 n : m_rows) m_ticks.insert(n);
    if (!m_rows.empty()) emit dataChanged(index(0, Tick), index(int(m_rows.size()) - 1, Tick));
    emit ticksChanged();
}

void FilesModel::order()
{
    if (!m_tree) return;
    const auto at = [this](quint32 n) -> const Node& { return m_tree->at(n); };
    std::vector<std::pair<QString, quint32>> texts;
    switch (m_sort) {
    case Tick: byNumber(&m_rows, m_order, [&](quint32 n) { return int(m_ticks.contains(n)); }); return;
    case Size:
    case Share: byNumber(&m_rows, m_order, [&](quint32 n) { return at(n).size; }); return;
    case Modified: byNumber(&m_rows, m_order, [&](quint32 n) { return at(n).modified; }); return;
    case Name:
        for (quint32 n : m_rows) texts.emplace_back(m_tree->name(n), n);
        break;
    case Type:
        for (quint32 n : m_rows) texts.emplace_back(m_tree->types()[at(n).type].ending, n);
        break;
    case Folder:
        for (quint32 n : m_rows) texts.emplace_back(m_tree->folderOf(n), n);
        break;
    }
    byText(&texts, m_order);
    for (size_t i = 0; i < m_rows.size(); ++i) m_rows[i] = texts[i].second;
}

void FilesModel::sort(int column, Qt::SortOrder order)
{
    if (column < 0 || (column == m_sort && order == m_order)) return;
    emit layoutAboutToBeChanged();
    const QModelIndexList before = persistentIndexList();
    std::vector<quint32> nodes;
    for (const QModelIndex& i : before) nodes.push_back(node(i.row()));
    m_sort = column;
    m_order = order;
    this->order();
    QModelIndexList after;
    for (qsizetype i = 0; i < before.size(); ++i) after << index(rowOf(nodes[size_t(i)]), before.at(i).column());
    changePersistentIndexList(before, after);
    emit layoutChanged();
}

QVariant FilesModel::headerData(int section, Qt::Orientation o, int role) const
{
    if (o != Qt::Horizontal || section < 0 || section >= ColumnCount) return {};
    static const char* const names[ColumnCount] = {"", "Name", "Size", "% of Total", "Type", "Modified", "Folder"};
    if (role == Qt::DisplayRole) return QString::fromLatin1(names[section]);
    if (role == Qt::TextAlignmentRole) return section == Size || section == Modified ? kRight : kLeft;
    if (role == Qt::InitialSortOrderRole) return int(section == Size || section == Share || section == Modified || section == Tick ? Qt::DescendingOrder : Qt::AscendingOrder);
    return {};
}

QVariant FilesModel::data(const QModelIndex& i, int role) const
{
    const quint32 n = node(i.row());
    if (n == kNone) return {};
    const Node& f = m_tree->at(n);
    const int c = i.column();
    if (role == Qt::DisplayRole) {
        switch (c) {
        case Name: return shownName(m_tree->name(n));
        case Size: return core::fmt::size(f.size);
        case Type: return m_tree->types()[f.type].ending.isEmpty() ? QStringLiteral("No Extension") : endingText(m_tree->types()[f.type].ending);
        case Modified: return dateText(f.modified);
        case Folder: return shownName(m_tree->folderOf(n));
        default: return {};
        }
    }
    if (role == Qt::TextAlignmentRole) return c == Size || c == Modified ? kRight : kLeft;
    if (role == Qt::ForegroundRole && c == Folder) return dash::tone(QApplication::palette(), QStringLiteral("muted"));
    if (role == Qt::ToolTipRole && (c == Name || c == Folder)) return m_tree->path(n);
    if (role == Qt::CheckStateRole && c == Tick) return int(m_ticks.contains(n) ? Qt::Checked : Qt::Unchecked);
    if (role == kColorRole && (c == Type || c == Share)) return m_colors.of(f.type);
    if (c == Share && role == kShareRole) return m_largest > 0 ? 0.7 * double(f.size) / double(m_largest) : 0.0;   // against the largest one: 2.7% of a drive would be a line
    if (c == Share && (role == kNumberRole || role == Qt::AccessibleTextRole)) return share(double(f.size), double(m_all));
    return {};
}

// ---------------------------------------------------------------------------------------------------------------
// The cells

// The row's own background, as every other cell has it.
static void ground(QPainter* p, const QStyleOptionViewItem& o)
{
    const QWidget* w = o.widget;
    (w ? w->style() : QApplication::style())->drawPrimitive(QStyle::PE_PanelItemViewItem, &o, p, w);
}

static QColor mixed(const QColor& a, const QColor& b, double t)
{
    return QColor(qRound(a.red() + (b.red() - a.red()) * t), qRound(a.green() + (b.green() - a.green()) * t), qRound(a.blue() + (b.blue() - a.blue()) * t));
}

QSize NameCell::sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const
{
    const QString note = i.data(kNoteRole).toString();
    const int words = o.fontMetrics.horizontalAdvance(i.data().toString()) + (note.isEmpty() ? 0 : 10 + o.fontMetrics.horizontalAdvance(note));
    return QSize(4 + i.data(kDepthRole).toInt() * kStep + kStep + 4 + 17 + 7 + words + 10, HoverDelegate::sizeHint(o, i).height());
}

void NameCell::paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const
{
    ground(p, o);
    p->save();
    p->setClipRect(o.rect, Qt::IntersectClip);
    const QRect a = arrow(o.rect, i.data(kDepthRole).toInt());
    const QColor quiet = pathcells::quiet(o, m_table);
    if (const QVariant open = i.data(kOpenRole); open.isValid() && i.data(kDepthRole).toInt() >= 0) {
        QPointF c = QRectF(a).center();
        const bool down = open.toInt();
        p->setRenderHint(QPainter::Antialiasing);
        p->setPen(QPen(quiet, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        if (down) p->drawPolyline(QPolygonF{c + QPointF(-4, -2), c + QPointF(0, 2), c + QPointF(4, -2)});
        else p->drawPolyline(QPolygonF{c + QPointF(-2, -4), c + QPointF(2, 0), c + QPointF(-2, 4)});
    }
    const QString icon = i.data(Qt::DecorationRole).toString();
    const QColor ink = pathcells::ink(o);
    const QRectF box(a.right() + 1, o.rect.center().y() - 8, 17, 17);
    icons::paint(p, icon, box, icon == QLatin1String("folder") ? icons::colorOf(core::files::Kind::Folder, QApplication::palette()) : quiet);
    QRect words(int(box.right()) + 7, o.rect.top(), 0, o.rect.height());
    words.setRight(o.rect.right() - 6);
    p->setFont(o.font);
    p->setPen(ink);
    const QString name = i.data().toString(), note = i.data(kNoteRole).toString();
    const int noteWide = note.isEmpty() ? 0 : o.fontMetrics.horizontalAdvance(note);
    const QString text = pathcells::PathCell::shortened(o.fontMetrics, name, words.width());
    p->drawText(words, kLeft, text);
    const int after = o.fontMetrics.horizontalAdvance(text) + 10;
    if (noteWide && after + noteWide <= words.width()) {
        p->setPen(quiet);
        p->drawText(words.adjusted(after, 0, 0, 0), kLeft, note);
    }
    p->restore();
}

QSize BarCell::sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const
{
    return QSize(100, HoverDelegate::sizeHint(o, i).height());
}

void BarCell::paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const
{
    ground(p, o);
    const QVariant share = i.data(kShareRole);
    if (!share.isValid()) return;
    const themes::Theme* t = themes::now();
    const QPalette pal = QApplication::palette();
    const QColor card = t ? QColor(t->c(QStringLiteral("card"))) : pal.color(QPalette::Base), track = t ? QColor(t->c(QStringLiteral("track"))) : pal.color(QPalette::Mid);
    const bool dark = card.lightness() < 128;
    const QVariant own = i.data(kColorRole);
    const QColor color = own.isValid() ? own.value<QColor>() : t ? QColor(t->c(QStringLiteral("accent"))) : pal.color(QPalette::Highlight);
    p->save();
    p->setClipRect(o.rect, Qt::IntersectClip);
    p->setRenderHint(QPainter::Antialiasing);
    p->setPen(Qt::NoPen);
    const int high = qMin(21, o.rect.height() - 6);
    const QRectF bar(o.rect.left() + 9, o.rect.top() + (o.rect.height() - high) / 2.0, o.rect.width() - 18, high);
    if (bar.width() >= 8) {
        p->setBrush(track);
        p->drawRoundedRect(bar, 3, 3);
        const double w = bar.width() * qBound(0.0, share.toDouble(), 1.0);
        if (w >= 0.5) {
            // Only as wide as it is, with the bar's own round corners.
            p->setClipRect(QRectF(bar.left(), bar.top(), w, bar.height()), Qt::IntersectClip);
            p->setBrush(mixed(card, color, dark ? 0.66 : 0.42));
            p->drawRoundedRect(bar, 3, 3);
            p->setClipRect(o.rect);
        }
        QFont small = o.font;
        small.setPointSizeF(o.font.pointSizeF() - 0.5);
        p->setFont(small);
        p->setPen(t ? QColor(t->c(QStringLiteral("text"))) : pal.color(QPalette::Text));
        p->drawText(bar.adjusted(0, 0, -7, 0), kRight, i.data(kNumberRole).toString());
    }
    p->restore();
}

QSize SwatchCell::sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const
{
    return QSize(9 + 13 + 9 + o.fontMetrics.horizontalAdvance(i.data().toString()) + 10, HoverDelegate::sizeHint(o, i).height());
}

void SwatchCell::paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const
{
    ground(p, o);
    p->save();
    p->setClipRect(o.rect, Qt::IntersectClip);
    p->setRenderHint(QPainter::Antialiasing);
    p->setPen(Qt::NoPen);
    p->setBrush(i.data(kColorRole).value<QColor>());
    p->drawRoundedRect(QRectF(o.rect.left() + 9, o.rect.top() + (o.rect.height() - 13) / 2.0, 13, 13), 3, 3);
    const QRect words(o.rect.left() + 31, o.rect.top(), o.rect.width() - 31 - 6, o.rect.height());
    p->setFont(o.font);
    p->setPen(pathcells::ink(o));
    p->drawText(words, kLeft, o.fontMetrics.elidedText(i.data().toString(), Qt::ElideRight, words.width()));
    p->restore();
}

QRect TickCell::box(const QRect& cell, const QWidget* w)
{
    const int side = w->style()->pixelMetric(QStyle::PM_IndicatorWidth, nullptr, w);
    return QRect(cell.left() + 9, cell.top() + (cell.height() - side) / 2, side, side);
}

void TickCell::paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const
{
    ground(p, o);
    QStyleOptionViewItem box(o);
    box.rect = TickCell::box(o.rect, m_table);
    box.state &= ~(QStyle::State_HasFocus | QStyle::State_Selected | QStyle::State_On | QStyle::State_Off);
    box.state |= i.data(Qt::CheckStateRole).toInt() == Qt::Checked ? QStyle::State_On : QStyle::State_Off;
    m_table->style()->drawPrimitive(QStyle::PE_IndicatorItemViewItemCheck, &box, p, m_table);
}

}  // namespace spacelist
