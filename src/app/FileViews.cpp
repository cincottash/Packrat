#include "FileViews.h"

#include "DashParts.h"
#include "FileIcons.h"
#include "MediaProbe.h"
#include "TerminalScreen.h"
#include "Thumbs.h"
#include "core/FileKinds.h"
#include "core/Format.h"
#include "core/LibraryCheck.h"
#include "core/MediaInfo.h"
#include "core/NaturalOrder.h"
#include "core/RemoteOps.h"

#include <QApplication>
#include <QDrag>
#include <QDragEnterEvent>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QStyledItemDelegate>
#include <QTextLayout>
#include <QTimer>
#include <QToolTip>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

using core::RemoteEntry;
namespace files = core::files;

// ---------------------------------------------------------------------------------------------------------------
// The views and their order

namespace fileviews {

namespace {
struct Named {
    FileView view;
    const char* key;
    const char* title;
};
const Named kViews[] = {
    {FileView::Details, "details", "List"},           {FileView::List, "list", "Names Only"},
    {FileView::Small, "small", "Small Icons"},        {FileView::Medium, "medium", "Medium Icons"},
    {FileView::Large, "large", "Large Icons"},        {FileView::ExtraLarge, "extralarge", "Extra Large Icons"},
    {FileView::Columns, "columns", "Columns"},        {FileView::Gallery, "gallery", "Gallery"},
};
}  // namespace

QString key(FileView v)
{
    for (const Named& n : kViews)
        if (n.view == v) return QString::fromLatin1(n.key);
    return {};
}

FileView fromKey(const QString& k, FileView otherwise)
{
    for (const Named& n : kViews)
        if (k == QLatin1String(n.key)) return n.view;
    return otherwise;
}

QString title(FileView v)
{
    for (const Named& n : kViews)
        if (n.view == v) return QString::fromLatin1(n.title);
    return {};
}

QList<FileView> all()
{
    QList<FileView> l;
    for (const Named& n : kViews) l << n.view;
    return l;
}

bool isIcons(FileView v) { return v == FileView::Small || v == FileView::Medium || v == FileView::Large || v == FileView::ExtraLarge; }

FileView stepped(FileView from, int steps)
{
    if (steps == 0) return from;
    static const QList<FileView> line = {FileView::Details, FileView::Small, FileView::Medium, FileView::Large, FileView::ExtraLarge};
    if (from == FileView::Gallery && steps > 0) return from;   // nothing larger
    // Names Only and Columns are beside the list: one step larger is the small icons, one smaller the list itself.
    if (from == FileView::List || from == FileView::Columns) return steps < 0 ? line.first() : line.at(qMin(steps, int(line.size()) - 1));
    const int at = from == FileView::Gallery ? int(line.size()) : int(line.indexOf(from));
    return line.at(qBound(0, at + steps, int(line.size()) - 1));
}

static QColor mixed(const QColor& a, const QColor& b, double part)
{
    return QColor::fromRgbF(float(a.redF() * (1 - part) + b.redF() * part), float(a.greenF() * (1 - part) + b.greenF() * part),
                            float(a.blueF() * (1 - part) + b.blueF() * part));
}

QColor chosenColor(const QPalette& pal)
{
    // The accent over the background, as strong as the text on it can take: some themes' accents are near their text.
    static QHash<QString, QColor> kept;
    const QColor bg = pal.color(QPalette::Window), accent = pal.color(QPalette::Highlight), text = pal.color(QPalette::Text);
    const QString key = bg.name() + accent.name() + text.name();
    if (const auto it = kept.constFind(key); it != kept.cend()) return *it;
    const auto light = [](const QColor& c) {
        const auto f = [](double v) { return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
        return 0.2126 * f(c.redF()) + 0.7152 * f(c.greenF()) + 0.0722 * f(c.blueF());
    };
    QColor c;
    for (double part = 0.30; part > 0.1; part -= 0.02) {
        c = mixed(bg, accent, part);
        const double a = light(c), b = light(text);
        if ((std::max(a, b) + 0.05) / (std::min(a, b) + 0.05) >= 4.6) break;
    }
    kept.insert(key, c);
    return c;
}
QColor hoverColor(const QPalette& pal) { return raised(pal.color(QPalette::Window), pal); }
QColor raised(const QColor& c, const QPalette& pal) { return mixed(c, pal.color(QPalette::Text), 0.075); }

}  // namespace fileviews

namespace {

QIcon upIcon()   // the ".." row's arrow, in the theme's text color
{
    static QHash<QRgb, QIcon> kept;
    const QColor c = QApplication::palette().color(QPalette::Text);
    auto it = kept.find(c.rgb());
    if (it == kept.end()) it = kept.insert(c.rgb(), icons::icon(QStringLiteral("up"), c, 16));
    return *it;
}

// The entry of a row in any of the views (they all show a RemoteSort over a RemoteModel); nullptr: "..".
const RemoteEntry* entryOf(const QModelIndex& i, QString* path = nullptr, int* sourceRow = nullptr)
{
    const auto* sort = static_cast<const RemoteSort*>(i.model());
    const int row = sort->mapToSource(i).row();
    if (sourceRow) *sourceRow = row;
    if (path) *path = sort->files()->pathAt(row);
    return sort->files()->at(row);
}

QString baseName(const QString& path) { return path.section(QLatin1Char('/'), -1); }

// A picture filling the box, its edges cut off, with round corners.
void drawCover(QPainter* p, const QRectF& box, const QPixmap& pm, double radius)
{
    const QSizeF s = pm.deviceIndependentSize();
    const double f = qMax(box.width() / s.width(), box.height() / s.height());
    QTransform t;
    t.translate(box.center().x() - s.width() * f / 2, box.center().y() - s.height() * f / 2);
    t.scale(f * s.width() / pm.width(), f * s.height() / pm.height());
    QPixmap plain = pm;
    plain.setDevicePixelRatio(1);
    QBrush b(plain);
    b.setTransform(t);
    p->save();
    p->setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    p->setPen(Qt::NoPen);
    p->setBrush(b);
    p->drawRoundedRect(box, radius, radius);
    p->restore();
}

// The whole picture inside the box; true: nearly the box's own shape, so it fills it instead.
void drawPicture(QPainter* p, const QRectF& box, const QPixmap& pm, double radius)
{
    const double shape = pm.width() / double(qMax(1, pm.height())), want = box.width() / box.height();
    if (shape / want > 0.8 && shape / want < 1.25) {
        drawCover(p, box, pm, radius);
        return;
    }
    const QSizeF s = QSizeF(pm.size()).scaled(box.size(), Qt::KeepAspectRatio);
    drawCover(p, QRectF(box.center().x() - s.width() / 2, box.center().y() - s.height() / 2, s.width(), s.height()), pm, qMin(radius, 6.0));
}

// A small sign at the corner of an icon: a lock (this user can't look into the folder), a link without a target.
void paintSign(QPainter* p, const RemoteEntry& e, const QRectF& icon, const QPalette& pal)
{
    if (!e.closed && !e.broken) return;
    const double d = qBound(11.0, icon.width() * 0.5, 28.0);
    const QRectF b(icon.right() - d * 0.7, icon.bottom() - d * 0.75, d, d);
    p->setPen(Qt::NoPen);
    p->setBrush(pal.color(QPalette::Window));
    p->drawEllipse(b.adjusted(-1.5, -1.5, 1.5, 1.5));
    icons::paint(p, e.closed ? QStringLiteral("lock") : QStringLiteral("unlink"), b, pal.color(QPalette::Text));
}

// A name in one line, the letters that were searched for in the accent color.
void drawName(QPainter* p, const QRect& t, const QFont& f, const QString& name, Qt::TextElideMode mode, const QStringList& marks, const QColor& mark)
{
    const QString shown = QFontMetrics(f).elidedText(name, mode, t.width());
    const QList<QPair<int, int>> found = marks.isEmpty() ? QList<QPair<int, int>>() : core::remote::foundIn(marks, shown);
    if (found.isEmpty()) {
        p->drawText(t, Qt::AlignVCenter | Qt::AlignLeft, shown);
        return;
    }
    QList<QTextLayout::FormatRange> parts;
    for (const auto& [at, n] : found) {
        QTextLayout::FormatRange r;
        r.start = at;
        r.length = n;
        QColor back = mark;                                // a field behind the letters: blue and underlined, they looked like a link
        back.setAlphaF(0.38f);
        r.format.setBackground(back);
        parts << r;
    }
    QTextLayout l(shown, f);
    QTextOption o;
    o.setWrapMode(QTextOption::NoWrap);
    l.setTextOption(o);
    l.setFormats(parts);
    l.beginLayout();
    QTextLine line = l.createLine();
    line.setLineWidth(t.width() + 100);
    l.endLayout();
    l.draw(p, QPointF(t.left(), t.top() + (t.height() - line.height()) / 2.0));
}

// Nothing is chosen yet: the first press of an arrow key chooses the item one is at, the next goes on from there.
bool choosesFirst(QAbstractItemView* v, const QKeyEvent* e, bool sideways)
{
    if ((e->modifiers() & ~Qt::KeypadModifier) || !v->selectionModel() || v->selectionModel()->hasSelection()) return false;
    const int k = e->key();
    if (k != Qt::Key_Down && k != Qt::Key_Up && !(sideways && (k == Qt::Key_Left || k == Qt::Key_Right))) return false;
    const QModelIndex i = v->currentIndex().isValid() ? v->currentIndex().siblingAtColumn(0) : v->model() ? v->model()->index(0, 0) : QModelIndex();
    if (!i.isValid()) return false;
    v->selectionModel()->setCurrentIndex(i, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    v->scrollTo(i);
    return true;
}

int picturePixels(double height, const QPainter* p) { return int(height * p->device()->devicePixelRatioF() + 0.5); }

// A drag of the chosen items, the pressed one in it. The drag itself is the page's own, never Qt's; the list then
// forgets the press.
void runDrag(QAbstractItemView* view, const FileHooks& hooks, const QModelIndex& pressed)
{
    if (!view->selectionModel()->isSelected(pressed))
        view->selectionModel()->select(pressed, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    QMimeData* data = hooks.makeDrag();
    if (!data) return;
    const int n = int(view->selectionModel()->selectedRows().size());
    const RemoteEntry* e = entryOf(pressed.siblingAtColumn(RemoteModel::Name));
    // What is dragged: its icon and name, and how many there are.
    const QPalette pal = view->window()->palette();
    const qreal dpr = view->devicePixelRatioF();
    const QString text = n > 1 ? QStringLiteral("%1 items").arg(core::fmt::count(n)) : e ? baseName(e->name) : QString();
    const QFontMetrics fm(view->font());
    const QString shown = fm.elidedText(text, Qt::ElideMiddle, 220);
    const QSize size(fm.horizontalAdvance(shown) + 48, 34);
    QPixmap pm(size * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    {
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(pal.color(QPalette::Highlight), 1));
        p.setBrush(pal.color(QPalette::Button));
        p.drawRoundedRect(QRectF(QPointF(0.5, 0.5), QSizeF(size) - QSizeF(1, 1)), 8, 8);
        const files::Kind k = e ? files::kindOf(*e) : files::Kind::Other;
        icons::paint(&p, icons::nameOf(k), QRectF(11, 8, 18, 18), icons::colorOf(k, pal), k == files::Kind::Folder);
        p.setPen(pal.color(QPalette::Text));
        p.setFont(view->font());
        p.drawText(QRect(37, 0, size.width() - 40, size.height()), Qt::AlignVCenter | Qt::AlignLeft, shown);
    }
    auto* drag = new QDrag(view);
    drag->setMimeData(data);
    drag->setPixmap(pm);
    drag->setHotSpot(QPoint(-14, -8));
    drag->exec(Qt::MoveAction | Qt::CopyAction, Qt::MoveAction);   // what happens is the drop's to do
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// The list's model and sort

void RemoteModel::setEntries(const QList<RemoteEntry>& e, bool parentRow, const QStringList& kinds)
{
    beginResetModel();
    m_entries = e;
    m_kinds = kinds;
    m_parentRow = parentRow;
    endResetModel();
}

void RemoteModel::setKindHeader(const QString& h, const QString& time)
{
    if (h == m_kindHeader && time == m_timeHeader) return;
    m_kindHeader = h;
    m_timeHeader = time;
    emit headerDataChanged(Qt::Horizontal, Modified, Kind);
}

void RemoteModel::setCut(const QSet<QString>& paths)
{
    if (paths == m_cut) return;
    m_cut = paths;
    if (rowCount() > 0) emit dataChanged(index(0, 0), index(rowCount() - 1, ColumnCount - 1), {Qt::DecorationRole});
}

QString RemoteModel::pathAt(int row) const
{
    if (isParent(row)) return core::parentRemote(m_folder);
    const RemoteEntry* e = at(row);
    return e && !m_folder.isEmpty() ? core::joinRemote(m_folder, e->name) : QString();
}

int RemoteModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : int(m_entries.size()) + (m_parentRow ? 1 : 0); }
int RemoteModel::columnCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : ColumnCount; }

bool RemoteModel::hasMedia() const
{
    return std::any_of(m_entries.cbegin(), m_entries.cend(), [](const RemoteEntry& e) {
        const files::Kind k = files::kindOf(e);
        return !e.isDir && !e.broken && (k == files::Kind::Video || k == files::Kind::Music);
    });
}

void RemoteModel::setName(const QString& path, const QString& name)
{
    for (int r = 0; r < rowCount(); ++r) {
        if (isParent(r) || pathAt(r) != path) continue;
        QString& n = m_entries[entryIndex(r)].name;
        n = n.left(n.lastIndexOf(QLatin1Char('/')) + 1) + name;
        emit dataChanged(index(r, 0), index(r, ColumnCount - 1));
        return;
    }
}

void RemoteModel::mediaChanged()
{
    if (rowCount() > 0) emit dataChanged(index(0, Picture), index(rowCount() - 1, PlaysOn), {Qt::DisplayRole});
}

// What is inside a film: "4K, HDR10", "TrueHD 7.1", "2 of 3".
QVariant RemoteModel::media(const RemoteEntry& e, const QModelIndex& index, int role) const
{
    if (role != Qt::DisplayRole && role != Qt::ToolTipRole && role != SortRole && role != ToneRole) return {};
    const files::Kind k = files::kindOf(e);
    if (!m_media || e.isDir || e.broken || (k != files::Kind::Video && k != files::Kind::Music)) return {};
    const MediaProbe::File f{pathAt(index.row()), e.size, e.modified.toSecsSinceEpoch()};
    const core::media::Brief* b = m_media->brief(f);
    const int c = index.column();
    if (role == SortRole) return !b || !b->ok ? QVariant() : c == Picture ? QVariant(b->pixels) : c == Sound ? QVariant(b->sound.toLower()) : QVariant(b->playing);
    if (!b) return role == Qt::DisplayRole && m_media->pending(f) ? QVariant(QStringLiteral("…")) : QVariant();
    if (role == Qt::DisplayRole) {
        if (!b->ok) return QStringLiteral("–");
        const QString text = c == Picture ? b->picture : c == Sound ? b->sound : QStringLiteral("%1 of %2").arg(b->playing).arg(b->of);
        return text.isEmpty() ? QStringLiteral("–") : text;
    }
    if (role == ToneRole) return c != PlaysOn || !b->ok ? QVariant() : b->playing == b->of ? QStringLiteral("ok") : b->playing > 0 ? QStringLiteral("warn") : QStringLiteral("err");
    const core::media::Info* i = m_media->known(f);
    if (!i->ok()) return i->why;
    QStringList l;
    if (c == PlaysOn) {
        for (const core::check::Plays& p : i->plays()) l << QStringLiteral("%1: %2").arg(core::check::deviceName(p.device), p.whole() ? QStringLiteral("plays it as it is") : p.why());
    } else {
        for (const core::media::Track& t : i->of(c == Picture ? core::media::Track::Picture : core::media::Track::Sound)) {
            const QString text = core::media::trackText(*i, t);
            l << (c == Picture ? text : QStringLiteral("%1: %2").arg(core::media::languageOf(t), text));
        }
        constexpr int kMost = 12;
        if (l.size() > kMost) l = l.mid(0, kMost) << QStringLiteral("and %1 more").arg(l.size() - kMost);
    }
    return l.join(QLatin1Char('\n'));
}

QVariant RemoteModel::data(const QModelIndex& index, int role) const
{
    if (isParent(index.row())) {   // ".."
        switch (role) {
        case Qt::DisplayRole:
            if (index.column() == Name) return QStringLiteral("..");
            return QString();   // its Type blank, as File Explorer's (the tooltip says what it is)
        case Qt::DecorationRole:
            if (index.column() == Name) return upIcon();
            break;
        case Qt::ToolTipRole: return QStringLiteral("The folder above (double-click, Enter or Backspace).");
        case Qt::TextAlignmentRole: return int(Qt::AlignLeft | Qt::AlignVCenter);
        case SortRole: return QString();
        case IsDirRole: return true;
        case IsParentRole: return true;
        case IsHiddenRole: return false;
        case PathRole: return pathAt(index.row());
        }
        return {};
    }
    const RemoteEntry* e = at(index.row());
    if (!e) return {};
    const int i = entryIndex(index.row());
    if (index.column() >= Picture && role < IsDirRole && role != Qt::TextAlignmentRole && !e->closed) return media(*e, index, role);
    switch (role) {
    case ToneRole: return index.column() >= Picture ? media(*e, index, role) : QVariant();
    case Qt::DisplayRole:
        switch (index.column()) {
        case Name: return baseName(e->name);   // (of what a search found: its folder has a column of its own)
        case Size: return e->isDir || e->broken ? QString() : core::fmt::size(e->size);
        case Modified: return core::fmt::when(e->modified);
        case Kind: return i < m_kinds.size() && !m_kinds.at(i).isEmpty() ? m_kinds.at(i) : files::kindWord(*e);
        }
        break;
    case Qt::DecorationRole:
        if (index.column() == Name) return icons::forEntry(*e);
        break;
    case Qt::ToolTipRole:
        if (e->broken) return e->target.isEmpty() ? QStringLiteral("A link to something that isn't there any more.") : QStringLiteral("A link to %1, which isn't there any more.").arg(e->target);
        if (e->closed) return QStringLiteral("%1: this user isn't allowed to look inside.").arg(baseName(e->name));
        if (index.column() == Name && e->name.contains(QLatin1Char('/'))) return e->name;   // a search result's path
        if (index.column() == Modified && e->modified.isValid()) return QLocale::system().toString(e->modified, QLocale::LongFormat);
        break;
    case Qt::TextAlignmentRole:
        return int((index.column() == Size ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
    case SortRole:
        switch (index.column()) {
        case Name: return e->name.toLower();
        case Size: return e->size;
        case Modified: return e->modified;
        case Kind: return data(index, Qt::DisplayRole).toString().toLower();
        }
        break;
    case IsDirRole: return e->isDir;
    case IsParentRole: return false;
    case IsHiddenRole: return isHidden(index.row());
    case PathRole: return pathAt(index.row());
    }
    return {};
}

bool RemoteModel::isHidden(int row) const
{
    const RemoteEntry* e = at(row);
    return e && QStringView(e->name).mid(e->name.lastIndexOf(QLatin1Char('/')) + 1).startsWith(QLatin1Char('.'));
}

QVariant RemoteModel::headerData(int section, Qt::Orientation o, int role) const
{
    if (o != Qt::Horizontal) return {};
    if (role == Qt::DisplayRole) {
        switch (section) {
        case Name: return QStringLiteral("Name");
        case Size: return QStringLiteral("Size");
        case Modified: return m_timeHeader;
        case Kind: return m_kindHeader;
        case Picture: return QStringLiteral("Picture");
        case Sound: return QStringLiteral("Sound");
        case PlaysOn: return QStringLiteral("Plays On");
        }
    }
    if (role == Qt::ToolTipRole && section == PlaysOn) return QStringLiteral("How many of three kinds of devices play it as it is: a TV, a phone, and a browser.");
    if (role == Qt::TextAlignmentRole) return int((section == Size ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
    // The first click on a heading: the largest and newest first, names and types A to Z.
    if (role == Qt::InitialSortOrderRole) return int(section == Size || section == Modified || section == Picture ? Qt::DescendingOrder : Qt::AscendingOrder);
    return {};
}

bool RemoteSort::lessThan(const QModelIndex& a, const QModelIndex& b) const
{
    // ".." stays first whichever way the list is sorted (a descending sort turns the answer round).
    const bool pa = a.data(RemoteModel::IsParentRole).toBool(), pb = b.data(RemoteModel::IsParentRole).toBool();
    if (pa != pb) return sortOrder() == Qt::AscendingOrder ? pa : pb;
    const bool da = a.data(RemoteModel::IsDirRole).toBool(), db = b.data(RemoteModel::IsDirRole).toBool();
    if (da != db) return sortOrder() == Qt::AscendingOrder ? da : db;   // folders stay on top either way
    const RemoteEntry *x = files()->at(a.row()), *y = files()->at(b.row());
    if (!x || !y) return QSortFilterProxyModel::lessThan(a, b);
    const int byName = core::naturalCompare(baseName(x->name), baseName(y->name));
    if (a.column() == RemoteModel::Name) return byName < 0;
    if (a.column() >= RemoteModel::Picture) {   // what isn't known is last, whichever way it is sorted
        const bool ka = a.data(RemoteModel::SortRole).isValid(), kb = b.data(RemoteModel::SortRole).isValid();
        if (ka != kb) return sortOrder() == Qt::AscendingOrder ? ka : kb;
        if (!ka) return sortOrder() == Qt::AscendingOrder ? byName < 0 : byName > 0;
    }
    const bool less = QSortFilterProxyModel::lessThan(a, b);
    if (less || QSortFilterProxyModel::lessThan(b, a)) return less;
    return sortOrder() == Qt::AscendingOrder ? byName < 0 : byName > 0;   // the same type, size or time: A to Z either way
}

void RemoteSort::resort()
{
    if (sortColumn() >= 0) sort(sortColumn(), sortOrder());
}

void RemoteSort::refilter()
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    invalidateFilter();
#endif
    resort();   // the rows that came back are among the others, not behind them
}

void RemoteSort::setFilterText(const QString& text)
{
    if (text == m_text) return;
    m_text = text;
    m_patterns = core::remote::searchPatterns(text);
    refilter();
}

void RemoteSort::setShowHidden(bool on)
{
    if (on == m_hidden) return;
    m_hidden = on;
    refilter();
}

void RemoteSort::setParentShown(bool on)
{
    if (on == m_parent) return;
    m_parent = on;
    refilter();
}

bool RemoteSort::filterAcceptsRow(int row, const QModelIndex& parent) const
{
    const QModelIndex i = sourceModel()->index(row, RemoteModel::Name, parent);
    if (i.data(RemoteModel::IsParentRole).toBool()) return m_parent;
    if (!m_hidden && i.data(RemoteModel::IsHiddenRole).toBool()) return false;
    if (!m_patterns.isEmpty() && !core::remote::matchesAll(m_patterns, i.data(Qt::DisplayRole).toString())) return false;
    return true;
}

// ---------------------------------------------------------------------------------------------------------------
// Drags and keys

QStringList RemoteMime::formats() const
{
    QStringList f = QMimeData::formats();
    if (!f.contains(internalFormat())) f << internalFormat();
    if (download && !f.contains(QStringLiteral("text/uri-list"))) f << QStringLiteral("text/uri-list");
    return f;
}

bool RemoteMime::hasFormat(const QString& mime) const
{
    if (mime == QLatin1String("text/uri-list")) return bool(download);
    return QMimeData::hasFormat(mime);
}

QVariant RemoteMime::retrieveData(const QString& mime, QMetaType type) const
{
    // Windows asks for the files only when they're dropped on it (Explorer, the desktop): downloaded then, once.
    if (mime == QLatin1String("text/uri-list") && download) {
        if (!m_fetched) {
            m_fetched = true;
            for (const QString& f : download()) m_urls << QUrl::fromLocalFile(f);
        }
        QVariantList list;
        for (const QUrl& u : std::as_const(m_urls)) list << u;
        return list;
    }
    return QMimeData::retrieveData(mime, type);
}

bool RemoteMime::droppable(const QMimeData* d)
{
    return d->hasFormat(internalFormat()) || (d->hasUrls() && !d->urls().isEmpty() && d->urls().first().isLocalFile());
}

QStringList RemoteMime::folders(const QMimeData* d)
{
    QStringList out;
    if (!d->hasFormat(internalFormat())) return out;
    for (const QString& line : QString::fromUtf8(d->data(internalFormat())).split(QLatin1Char('\n'), Qt::SkipEmptyParts))
        if (line.startsWith(QLatin1String("D\t"))) out << line.mid(2);
    return out;
}

Qt::DropAction RemoteMime::actionFor(const QMimeData* d, Qt::KeyboardModifiers keys)
{
    return d->hasFormat(internalFormat()) && !(keys & Qt::ControlModifier) ? Qt::MoveAction : Qt::CopyAction;
}

bool FileHooks::key(QKeyEvent* e) const
{
    const bool alt = e->modifiers() & Qt::AltModifier, shift = e->modifiers() & Qt::ShiftModifier, ctrl = e->modifiers() & Qt::ControlModifier;
    const auto run = [](const std::function<void()>& f) {
        if (f) f();
        return bool(f);
    };
    switch (e->key()) {
    case Qt::Key_Return:
    case Qt::Key_Enter: return alt && onProperties ? run(onProperties) : ctrl && onOpenInTab ? run(onOpenInTab) : run(onOpen);
    case Qt::Key_Backspace: return run(onUp);
    case Qt::Key_F2: return run(onRename);
    case Qt::Key_Escape: return run(onEscape);
    case Qt::Key_Delete: return shift && onDeleteForever ? run(onDeleteForever) : run(onDelete);
    default: return false;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Details

namespace {

constexpr int kRowPad = 12;        // before the picture, and at the end of a row
constexpr int kActionSize = 30;    // a button in the row under the pointer
constexpr int kSign = 22;          // the sign before "2 of 3", with its gap

// The cells' contents; the rows' backgrounds are the table's.
class DetailsDelegate : public QStyledItemDelegate {
public:
    explicit DetailsDelegate(RemoteTable* t) : QStyledItemDelegate(t), m_table(t) {}

    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        const QFontMetrics fm(o.font);
        const int text = fm.horizontalAdvance(i.data(Qt::DisplayRole).toString()) + 2;   // (rounded, and a scaled screen's letters are up to 1 px wider: "16.5 ...")
        return QSize(text + (i.column() == RemoteModel::Name ? kRowPad + 34 + 10 : i.column() == RemoteModel::PlaysOn ? 20 + kSign : 20), 44);
    }

    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        QString path;
        int source = 0;
        const RemoteEntry* e = entryOf(i, &path, &source);
        const bool selected = o.state & QStyle::State_Selected;
        const QPalette pal = m_table->window()->palette();   // (the table's own has no selection color: the rows are painted here)
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const RemoteModel* model = static_cast<const RemoteSort*>(i.model())->files();
        if (model->isCut(source)) p->setOpacity(0.45);
        else if (model->isHidden(source)) p->setOpacity(0.62);
        QRect r = o.rect;
        if (i.column() != RemoteModel::Name) {
            const int right = i.column() == RemoteModel::Size ? 10 : 6;
            p->setPen(pal.color(selected ? QPalette::Text : QPalette::PlaceholderText));
            p->setFont(o.font);
            QRect t = r.adjusted(10, 0, -right, 0);
            if (const QString tone = i.data(RemoteModel::ToneRole).toString(); !tone.isEmpty()) {
                const QColor plain = dash::tone(pal, tone);
                const QColor ink = selected ? TerminalScreen::readable(plain, fileviews::chosenColor(pal)) : plain;   // (yellow on a light theme's chosen row)
                icons::paint(p, tone == QLatin1String("ok") ? QStringLiteral("check") : QStringLiteral("alert"), QRectF(t.left(), t.center().y() - 7.5, 16, 16), ink);
                p->setPen(ink);
                t.setLeft(t.left() + kSign);
            }
            p->drawText(t, i.data(Qt::TextAlignmentRole).toInt(), QFontMetrics(o.font).elidedText(i.data().toString(), Qt::ElideRight, t.width()));
            p->restore();
            return;
        }
        // The picture or icon in a box of 28 x 32, then the name.
        const QRectF box(r.left() + kRowPad, r.center().y() - 15.5, 28, 32);
        QPixmap pm;
        if (e && m_table->thumbs()) pm = m_table->thumbs()->picture(path, picturePixels(box.height(), p));
        if (!pm.isNull()) {
            if (pm.height() > pm.width()) drawCover(p, QRectF(box.center().x() - 11, box.top() - 0.5, 22, 33), pm, 4);   // a poster's own shape
            else drawPicture(p, box.adjusted(0, 4, 0, -4), pm, 4);
        } else if (e) {
            const files::Kind k = files::kindOf(*e);
            const QRectF icon(box.center().x() - 11, box.center().y() - 10, 22, 22);   // in line with the middle of the small letters
            icons::paint(p, icons::nameOf(k), icon, icons::colorOf(k, pal), k == files::Kind::Folder);
            paintSign(p, *e, icon, pal);
        } else {
            icons::paint(p, QStringLiteral("up"), QRectF(box.center().x() - 9, box.center().y() - 8, 18, 18), pal.color(QPalette::PlaceholderText));
        }
        int right = 8;
        if (m_table->hoverRow() == i.row() && !m_table->selecting() && e && m_table->rowActions) {
            const QStringList actions = m_table->rowActions();
            const QPoint pointer = m_table->viewport()->mapFromGlobal(QCursor::pos());
            for (int a = 0; a < actions.size(); ++a) {
                const QRect b = m_table->actionRect(i.row(), a);
                if (b.isEmpty()) continue;
                if (b.contains(pointer)) {
                    p->setPen(Qt::NoPen);
                    QColor c = pal.color(QPalette::Text);
                    c.setAlphaF(0.12f);
                    p->setBrush(c);
                    p->drawRoundedRect(b.adjusted(1, 1, -1, -1), 7, 7);
                }
                QColor ink = pal.color(QPalette::Text);
                if (m_table->rowActionOff && m_table->rowActionOff(actions.at(a))) ink.setAlphaF(0.35f);
                icons::paint(p, actions.at(a), QRectF(b.center().x() - 8.5, b.center().y() - 8.5, 18, 18), ink);
                right = qMax(right, r.right() - b.left() + 6);
            }
        }
        QFont f = o.font;
        if (selected) f.setWeight(QFont::DemiBold);
        p->setFont(f);
        p->setPen(pal.color(QPalette::Text));
        const QRect t(int(box.right()) + 9, r.top(), r.right() - right - int(box.right()) - 9, r.height());
        drawName(p, t, f, i.data().toString(), Qt::ElideMiddle, model->marks(), icons::colorOf(files::Kind::Folder, pal));
        p->restore();
    }

private:
    RemoteTable* m_table;
};

}  // namespace

RemoteTable::RemoteTable(QWidget* parent) : ListTable(parent)
{
    setObjectName(QStringLiteral("files"));
    setOwnRows(true);
    setAlternatingRowColors(false);
    setShowGrid(false);
    setFrameShape(QFrame::NoFrame);
    setItemDelegate(new DetailsDelegate(this));
    verticalHeader()->setDefaultSectionSize(44);
    setTextElideMode(Qt::ElideMiddle);
    // Pressing on an item that's already selected keeps the selection until the button is let go, so several items
    // can be dragged at once (the drag itself is this list's own, never Qt's).
    setDragEnabled(true);
    setAcceptDrops(true);
    viewport()->setAcceptDrops(true);
    setDropIndicatorShown(false);
}

void RemoteTable::setBottomRoom(int px)
{
    if (px == m_room) return;
    m_room = px;
    updateGeometries();
}

void RemoteTable::updateGeometries()
{
    ListTable::updateGeometries();
    if (m_room > 0 && verticalScrollMode() == ScrollPerPixel && model() && verticalHeader()->length() + m_room > viewport()->height())
        verticalScrollBar()->setMaximum(qMax(0, verticalHeader()->length() + m_room - viewport()->height()));
}

void RemoteTable::keyPressEvent(QKeyEvent* e)
{
    if (!key(e) && !choosesFirst(this, e, false)) ListTable::keyPressEvent(e);
}

QRect RemoteTable::handleRect(int row) const
{
    const QModelIndex name = model() ? model()->index(row, RemoteModel::Name) : QModelIndex();
    if (!name.isValid()) return {};
    const QRect cell = visualRect(name);
    QFont f = font();
    if (selectionModel()->isRowSelected(row, {})) f.setWeight(QFont::DemiBold);
    const int wide = kRowPad + 28 + 9 + QFontMetrics(f).horizontalAdvance(name.data().toString()) + 6;
    return QRect(cell.left(), cell.top(), qMin(cell.width(), wide), cell.height());
}

QRect RemoteTable::nameRect(int row) const
{
    const QModelIndex name = model() ? model()->index(row, RemoteModel::Name) : QModelIndex();
    if (!name.isValid()) return {};
    const QRect cell = visualRect(name);
    return QRect(cell.left() + kRowPad + 28 + 9, cell.top(), cell.width() - kRowPad - 28 - 9 - 8, cell.height());
}

bool RemoteTable::viewportEvent(QEvent* e)
{
    if (e->type() == QEvent::ToolTip && rowActions && rowActionTip) {   // a button of the row says what it does
        auto* help = static_cast<QHelpEvent*>(e);
        if (const int a = actionAt(help->pos()); a >= 0) {
            QToolTip::showText(help->globalPos(), rowActionTip(rowActions().value(a)), viewport(), actionRect(hoverRow(), a));
            return true;
        }
    }
    return ListTable::viewportEvent(e);
}

int RemoteTable::folderRowAt(const QPoint& pos) const
{
    const QModelIndex i = indexAt(pos);
    if (!i.isValid()) return -1;
    auto* proxy = qobject_cast<QSortFilterProxyModel*>(model());
    const int src = proxy ? proxy->mapToSource(i).row() : i.row();
    return isFolderRow && isFolderRow(src) ? src : -1;
}

QRect RemoteTable::actionRect(int row, int i) const
{
    const int n = rowActions ? int(rowActions().size()) : 0;
    const QModelIndex name = model() ? model()->index(row, RemoteModel::Name) : QModelIndex();
    if (i < 0 || i >= n || !name.isValid()) return {};
    const QRect cell = visualRect(name);
    if (cell.width() < kRowPad + 34 + 90 + n * kActionSize) return {};   // a narrow column has the name only
    return QRect(cell.right() - 6 - (n - i) * kActionSize, cell.center().y() - kActionSize / 2 + 1, kActionSize, kActionSize);
}

int RemoteTable::actionAt(const QPoint& pos) const
{
    if (hoverRow() < 0 || !rowActions) return -1;
    auto* proxy = qobject_cast<QSortFilterProxyModel*>(model());
    const QModelIndex i = model()->index(hoverRow(), RemoteModel::Name);
    if (proxy && proxy->mapToSource(i).data(RemoteModel::IsParentRole).toBool()) return -1;
    const int n = int(rowActions().size());
    for (int a = 0; a < n; ++a)
        if (actionRect(hoverRow(), a).contains(pos)) return a;
    return -1;
}

void RemoteTable::mousePressEvent(QMouseEvent* e)
{
    const QPoint pos = e->position().toPoint();
    m_armed = false;
    m_action.clear();
    if (e->button() == Qt::LeftButton && e->modifiers() == Qt::NoModifier) {
        if (const int a = actionAt(pos); a >= 0) {   // a button of the row: that item alone, unless it's one of the chosen
            m_action = rowActions().value(a);
            const QModelIndex i = model()->index(hoverRow(), RemoteModel::Name);
            if (!selectionModel()->isRowSelected(i.row(), {})) selectionModel()->select(i, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
            selectionModel()->setCurrentIndex(i, QItemSelectionModel::NoUpdate);
            e->accept();
            return;
        }
    }
    const QModelIndex i = indexAt(pos);
    const bool chosen = i.isValid() && selectionModel()->isRowSelected(i.row(), {}) && !(e->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier));
    // The picture and the name drag the item, and so does any part of a chosen row; the rest of a row begins a
    // selection box: a folder with more items than fit has no other empty place for one.
    const bool grip = chosen || (i.isValid() && handleRect(i.row()).contains(pos));
    ListTable::mousePressEvent(e);
    if (e->button() == Qt::LeftButton && grip && makeDrag) {
        auto* proxy = qobject_cast<QSortFilterProxyModel*>(model());
        const QModelIndex src = proxy ? proxy->mapToSource(i) : i;
        m_armed = !src.data(RemoteModel::IsParentRole).toBool();
        m_pressPos = pos;
    }
}

void RemoteTable::mouseMoveEvent(QMouseEvent* e)
{
    if (!m_action.isEmpty()) {
        if (e->buttons() & Qt::LeftButton) return;
        m_action.clear();   // let go somewhere else
    }
    if (!m_armed || !(e->buttons() & Qt::LeftButton)) {
        ListTable::mouseMoveEvent(e);
        if (hoverRow() >= 0 && rowActions && !selecting()) viewport()->update(visualRect(model()->index(hoverRow(), RemoteModel::Name)));   // the button under the pointer
        return;
    }
    if ((e->position().toPoint() - m_pressPos).manhattanLength() < QApplication::startDragDistance()) return;
    m_armed = false;
    // The selection as it is now (a press on a selected item leaves it whole until the button is let go).
    QEvent leave(QEvent::Leave);          // the row under the pointer isn't followed during the drag: none is marked
    ListTable::leaveEvent(&leave);
    runDrag(this, *this, indexAt(m_pressPos));
    const QItemSelection dragged = selectionModel()->selection();
    // The press is over: the list forgets it (and keeps the selection dragged).
    QMouseEvent release(QEvent::MouseButtonRelease, m_pressPos, mapToGlobal(m_pressPos), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    ListTable::mouseReleaseEvent(&release);
    selectionModel()->select(dragged, QItemSelectionModel::ClearAndSelect);
}

void RemoteTable::mouseReleaseEvent(QMouseEvent* e)
{
    m_armed = false;
    if (!m_action.isEmpty()) {
        const QString what = std::exchange(m_action, {});
        const int a = e->button() == Qt::LeftButton ? actionAt(e->position().toPoint()) : -1;
        // (After the release: the command may open a dialog.)
        if (a >= 0 && rowActions().value(a) == what) QTimer::singleShot(0, this, [this, what] { if (onRowAction) onRowAction(what); });
        return;
    }
    ListTable::mouseReleaseEvent(e);
}

void RemoteTable::mouseDoubleClickEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton && actionAt(e->position().toPoint()) >= 0) return;   // two quick clicks on a button: the first did it
    ListTable::mouseDoubleClickEvent(e);
}

void RemoteTable::dragEnterEvent(QDragEnterEvent* e)
{
    if (!canDrop(e->mimeData())) {
        e->ignore();
        refuse(e->mimeData());
        return;
    }
    e->acceptProposedAction();
}

void RemoteTable::dragMoveEvent(QDragMoveEvent* e)
{
    if (!canDrop(e->mimeData())) {
        e->ignore();
        return;
    }
    const QPoint pos = e->position().toPoint();
    const int row = folderRowAt(pos) >= 0 ? indexAt(pos).row() : -1;
    if (row != m_dropRow) {
        m_dropRow = row;
        viewport()->update();
    }
    e->setDropAction(RemoteMime::actionFor(e->mimeData(), e->modifiers()));
    e->accept();
}

void RemoteTable::dragLeaveEvent(QDragLeaveEvent* e)
{
    m_dropRow = -1;
    viewport()->update();
    ListTable::dragLeaveEvent(e);
}

void RemoteTable::dropEvent(QDropEvent* e)
{
    const int folder = folderRowAt(e->position().toPoint());
    m_dropRow = -1;
    viewport()->update();
    if (!canDrop(e->mimeData())) {
        e->ignore();
        return;
    }
    const Qt::DropAction action = RemoteMime::actionFor(e->mimeData(), e->modifiers());
    e->setDropAction(action);
    e->accept();
    onDrop(e->mimeData(), action, folder);
}

void RemoteTable::paintEvent(QPaintEvent* e)
{
    if (model() && model()->rowCount() > 0) {
        QPainter p(viewport());
        p.setRenderHint(QPainter::Antialiasing);
        const int first = qMax(0, rowAt(0));
        int last = rowAt(viewport()->height() - 1);
        if (last < 0) last = model()->rowCount() - 1;
        const QPalette pal = window()->palette();
        for (int r = first; r <= last; ++r) {
            const QRectF band(1, rowViewportPosition(r) + 1, viewport()->width() - 2, rowHeight(r) - 2);
            if (!band.toAlignedRect().intersects(e->rect())) continue;
            const bool selected = selectionModel() && selectionModel()->isRowSelected(r, rootIndex());
            if (!selected && (r != hoverRow() || selecting()) && r != m_dropRow) continue;
            p.setPen(r == m_dropRow ? QPen(pal.color(QPalette::Highlight), 2) : QPen(Qt::NoPen));   // the folder a drop would go into
            p.setBrush(selected || r == m_dropRow ? fileviews::chosenColor(pal) : fileviews::hoverColor(pal));
            p.drawRoundedRect(band, 8, 8);
        }
    }
    ListTable::paintEvent(e);
}

// ---------------------------------------------------------------------------------------------------------------
// List, icons, a column, the strip

namespace {

class GridDelegate : public QStyledItemDelegate {
public:
    explicit GridDelegate(RemoteGrid* g) : QStyledItemDelegate(g), m_grid(g) {}
    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override
    {
        const QSize g = m_grid->gridSize();
        return g.isValid() ? g : m_grid->tile();
    }
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override { m_grid->paintItem(p, o, i); }

private:
    RemoteGrid* m_grid;
};

constexpr int kTilePad = 7;    // round a tile's picture: what is tinted when it's chosen
constexpr int kTileGap = 12;   // between two tiles, at least

}  // namespace

RemoteGrid::RemoteGrid(const FileHooks* hooks, Thumbs* thumbs, QWidget* parent) : QListView(parent), m_hooks(hooks), m_thumbs(thumbs)
{
    setObjectName(QStringLiteral("fileGrid"));
    setFrameShape(QFrame::NoFrame);
    setItemDelegate(new GridDelegate(this));
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setSelectionBehavior(QAbstractItemView::SelectRows);   // the page reads the selection by rows, whichever view made it
    setUniformItemSizes(true);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setSelectionRectVisible(true);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    setMouseTracking(true);
    viewport()->setMouseTracking(true);
    if (m_thumbs)
        connect(m_thumbs, &Thumbs::arrived, this, [this](const QString&) { if (isVisible()) viewport()->update(); });
    m_fit.setSingleShot(true);
    m_fit.setInterval(0);
    connect(&m_fit, &QTimer::timeout, this, [this] { if (m_shape == Shape::List) fitGrid(); });
    setShape(Shape::Icons);
}

void RemoteGrid::setShape(Shape s)
{
    m_shape = s;
    setViewMode(s == Shape::Icons ? QListView::IconMode : QListView::ListMode);
    setFlow(s == Shape::Icons || s == Shape::Strip ? QListView::LeftToRight : QListView::TopToBottom);
    setWrapping(s == Shape::Icons || s == Shape::List);
    setResizeMode(QListView::Adjust);
    setMovement(QListView::Static);
    setDragEnabled(true);   // a press on a chosen item keeps the selection until it's let go (the drag is this list's own)
    setAcceptDrops(m_hooks != nullptr);
    viewport()->setAcceptDrops(m_hooks != nullptr);
    setDropIndicatorShown(false);
    setViewportMargins(s == Shape::Strip ? 12 : 0, s == Shape::Column ? 6 : 0, s == Shape::Strip ? 12 : 0, 0);
    setHorizontalScrollBarPolicy(s == Shape::List || s == Shape::Strip ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(s == Shape::List || s == Shape::Strip ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);
    fitGrid();
}

void RemoteGrid::setLevel(FileView v)
{
    m_level = v;
    setShape(v == FileView::List ? Shape::List : Shape::Icons);
}

void RemoteGrid::setTall(bool on)
{
    if (on == m_tall) return;
    m_tall = on;
    fitGrid();
}

QSize RemoteGrid::pictureBox() const
{
    if (m_shape == Shape::Strip) return m_tall ? QSize(56, 84) : QSize(92, 68);
    int w = 176;
    switch (m_level) {
    case FileView::Small: w = 74; break;
    case FileView::Medium: w = 116; break;
    case FileView::ExtraLarge: w = 248; break;
    default: break;
    }
    return QSize(w, m_tall ? qRound(w * 1.5) : qRound(w * 0.78));   // posters are 2:3
}

QSize RemoteGrid::tile() const
{
    const QFontMetrics fm(font());
    switch (m_shape) {
    case Shape::List: {
        // As wide as its longest name, within reason.
        int widest = 120;
        for (int r = 0; model() && r < qMin(4000, model()->rowCount()); ++r)
            widest = qMax(widest, fm.horizontalAdvance(model()->index(r, 0).data().toString()));
        return QSize(qMin(420, widest + 58), 32);
    }
    case Shape::Column: return QSize(100, 38);
    case Shape::Strip: {
        const QSize b = pictureBox();
        return QSize(b.width() + 14, b.height() + 14);
    }
    case Shape::Icons: break;
    }
    const QSize b = pictureBox();
    const int texts = 2 * fm.height() + (m_level == FileView::Small ? 6 : 10);
    return QSize(b.width() + 2 * kTilePad, b.height() + 2 * kTilePad + texts);
}

QRect RemoteGrid::pictureRect(const QRect& cell) const
{
    const QSize b = pictureBox();
    return QRect(cell.center().x() - b.width() / 2 + 1, cell.top() + (m_shape == Shape::Strip ? 7 : kTileGap / 2 + kTilePad), b.width(), b.height());
}

QRect RemoteGrid::tickRect(const QModelIndex& i) const
{
    if (m_shape != Shape::Icons || !i.isValid()) return {};
    const QRect pic = pictureRect(visualRect(i));
    const int d = m_level == FileView::Small ? 20 : 24;
    return QRect(pic.right() - d - 4, pic.top() + 5, d, d);
}

QRect RemoteGrid::nameRect(const QModelIndex& i) const
{
    if (!i.isValid() || m_shape == Shape::Strip) return {};
    const QRect cell = visualRect(i);
    if (m_shape == Shape::Icons) {   // (paintTile)
        const QRect pic = pictureRect(cell);
        return QRect(pic.left() + 2, pic.bottom() + 7, pic.width() - 4, QFontMetrics(font()).height());
    }
    const bool column = m_shape == Shape::Column;   // (paintRow)
    const int left = cell.left() + (column ? 8 : 2) + 10 + 18 + 9;
    return QRect(left, cell.top(), cell.right() - (column ? 8 : 6) - 10 - left, cell.height());
}

int RemoteGrid::columns() const
{
    if (m_shape != Shape::Icons) return 1;
    return gridSize().width() > 0 ? qMax(1, viewport()->width() / gridSize().width()) : 1;
}

void RemoteGrid::fitGrid()
{
    const QSize t = tile();
    QSize g;
    if (m_shape == Shape::Icons) {
        // The tiles share out the width that's left, whether the scroll bar is there or not: it coming and going never
        // moves them.
        const int room = width() - verticalScrollBar()->sizeHint().width() - 2;
        const int pitch = t.width() + kTileGap;
        const int n = qMax(1, room / pitch);
        g = QSize(qBound(pitch, room / n, pitch + pitch / 3), t.height() + kTileGap);
    } else if (m_shape == Shape::List) {
        g = t + QSize(8, 0);
    }
    if (g != gridSize()) setGridSize(g);
    else scheduleDelayedItemsLayout();
}

void RemoteGrid::reset()
{
    QListView::reset();
    if (m_shape == Shape::List) fitGrid();
}

void RemoteGrid::rowsInserted(const QModelIndex& parent, int start, int end)
{
    QListView::rowsInserted(parent, start, end);
    if (m_shape == Shape::List) m_fit.start();
}

void RemoteGrid::resizeEvent(QResizeEvent* e)
{
    if (m_shape == Shape::Icons) fitGrid();
    QListView::resizeEvent(e);
}

void RemoteGrid::wheelEvent(QWheelEvent* e)
{
    if (m_shape == Shape::Strip && e->angleDelta().x() == 0) {   // an ordinary wheel moves the strip sideways
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - e->angleDelta().y());
        e->accept();
        return;
    }
    QListView::wheelEvent(e);
}

void RemoteGrid::setBottomRoom(int px)
{
    if (px == m_room) return;
    m_room = px;
    updateGeometries();
}

void RemoteGrid::updateGeometries()
{
    QListView::updateGeometries();
    if (m_room > 0 && m_shape != Shape::Strip && m_shape != Shape::Column && contentsSize().height() + m_room > viewport()->height())
        verticalScrollBar()->setMaximum(qMax(0, contentsSize().height() + m_room - viewport()->height()));
}

void RemoteGrid::setHover(const QModelIndex& i)
{
    if (i == m_hover) return;
    m_hover = i;
    viewport()->update();
}

void RemoteGrid::keyPressEvent(QKeyEvent* e)
{
    const bool column = m_shape == Shape::Column;
    if (m_hooks && m_hooks->key(e)) return;
    if (column && !(e->modifiers() & ~Qt::KeypadModifier) && (e->key() == Qt::Key_Left || e->key() == Qt::Key_Right)) {
        emit stepped(e->key() == Qt::Key_Right);
        return;
    }
    if (m_hooks && choosesFirst(this, e, !column)) return;
    QListView::keyPressEvent(e);
}

QItemSelectionModel::SelectionFlags RemoteGrid::selectionCommand(const QModelIndex& index, const QEvent* event) const
{
    return QListView::selectionCommand(index, event);
}

int RemoteGrid::folderRowAt(const QPoint& pos) const
{
    const QModelIndex i = indexAt(pos);
    if (!i.isValid() || !m_hooks || !m_hooks->isFolderRow) return -1;
    int row = -1;
    entryOf(i, nullptr, &row);
    return m_hooks->isFolderRow(row) ? row : -1;
}

void RemoteGrid::mousePressEvent(QMouseEvent* e)
{
    const QPoint pos = e->position().toPoint();
    const QModelIndex i = indexAt(pos);
    m_armed = false;
    if (e->button() == Qt::LeftButton && m_hooks && i.isValid() && tickRect(i).contains(pos)) {   // the tick: this one too, or not any more
        selectionModel()->select(i, QItemSelectionModel::Toggle | QItemSelectionModel::Rows);
        selectionModel()->setCurrentIndex(i, QItemSelectionModel::NoUpdate);
        setFocus();
        e->accept();
        m_pressPos = QPoint(-1, -1);
        return;
    }
    m_pressPos = pos;
    QListView::mousePressEvent(e);
    m_armed = e->button() == Qt::LeftButton && i.isValid() && m_hooks && m_hooks->makeDrag && !i.data(RemoteModel::IsParentRole).toBool();
}

void RemoteGrid::mouseMoveEvent(QMouseEvent* e)
{
    const QPoint pos = e->position().toPoint();
    if (!(e->buttons() & Qt::LeftButton)) {
        const QModelIndex i = indexAt(pos);
        setHover(i);
        if (i.isValid() && m_shape == Shape::Icons) viewport()->update(tickRect(i));
        QListView::mouseMoveEvent(e);
        return;
    }
    if (m_pressPos.x() < 0) return;   // from the tick
    if (!m_armed) {
        QListView::mouseMoveEvent(e);
        return;
    }
    if ((pos - m_pressPos).manhattanLength() < QApplication::startDragDistance()) return;
    m_armed = false;
    setHover({});
    runDrag(this, *m_hooks, indexAt(m_pressPos));
    const QItemSelection dragged = selectionModel()->selection();
    QMouseEvent release(QEvent::MouseButtonRelease, m_pressPos, mapToGlobal(m_pressPos), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QListView::mouseReleaseEvent(&release);
    selectionModel()->select(dragged, QItemSelectionModel::ClearAndSelect);
}

void RemoteGrid::mouseReleaseEvent(QMouseEvent* e)
{
    m_armed = false;
    if (m_pressPos.x() < 0) {
        m_pressPos = QPoint();
        return;
    }
    QListView::mouseReleaseEvent(e);
}

void RemoteGrid::leaveEvent(QEvent* e)
{
    setHover({});
    QListView::leaveEvent(e);
}

void RemoteGrid::dragEnterEvent(QDragEnterEvent* e)
{
    if (!m_hooks || !m_hooks->canDrop(e->mimeData())) {
        e->ignore();
        if (m_hooks) m_hooks->refuse(e->mimeData());
        return;
    }
    e->acceptProposedAction();
}

void RemoteGrid::dragMoveEvent(QDragMoveEvent* e)
{
    if (!m_hooks || !m_hooks->canDrop(e->mimeData())) {
        e->ignore();
        return;
    }
    const QPoint pos = e->position().toPoint();
    const int row = folderRowAt(pos) >= 0 ? indexAt(pos).row() : -1;
    if (row != m_dropRow) {
        m_dropRow = row;
        viewport()->update();
    }
    e->setDropAction(RemoteMime::actionFor(e->mimeData(), e->modifiers()));
    e->accept();
}

void RemoteGrid::dragLeaveEvent(QDragLeaveEvent* e)
{
    m_dropRow = -1;
    viewport()->update();
    e->accept();
}

void RemoteGrid::dropEvent(QDropEvent* e)
{
    const int folder = folderRowAt(e->position().toPoint());
    m_dropRow = -1;
    viewport()->update();
    if (!m_hooks || !m_hooks->canDrop(e->mimeData())) {
        e->ignore();
        return;
    }
    const Qt::DropAction action = RemoteMime::actionFor(e->mimeData(), e->modifiers());
    e->setDropAction(action);
    e->accept();
    m_hooks->onDrop(e->mimeData(), action, folder);
}

void RemoteGrid::paintItem(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const
{
    QString path;
    int source = 0;
    const RemoteEntry* e = entryOf(i, &path, &source);
    p->save();
    p->setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    if (static_cast<const RemoteSort*>(i.model())->files()->isCut(source)) p->setOpacity(0.45);
    else if (static_cast<const RemoteSort*>(i.model())->files()->isHidden(source)) p->setOpacity(0.62);
    if (m_shape == Shape::List || m_shape == Shape::Column) paintRow(p, o, i, e, path);
    else paintTile(p, o, i, e, path);
    p->restore();
}

void RemoteGrid::paintRow(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i, const RemoteEntry* e, const QString& path) const
{
    const QPalette pal = window()->palette();
    const bool selected = o.state & QStyle::State_Selected, column = m_shape == Shape::Column;
    const bool open = column && !m_chosen.isEmpty() && path == m_chosen;   // the folder open beside this column
    const QRectF band = QRectF(o.rect).adjusted(column ? 8 : 2, 1, column ? -8 : -6, -1);
    if (selected || open || i.row() == m_dropRow || (i == m_hover && state() != DragSelectingState)) {
        p->setPen(i.row() == m_dropRow ? QPen(pal.color(QPalette::Highlight), 2) : QPen(Qt::NoPen));
        // (Chosen in the column in use, as in every other view; the folders on the way to it are grey.)
        p->setBrush((selected && !(column && !m_hooks)) || i.row() == m_dropRow ? fileviews::chosenColor(pal) : fileviews::hoverColor(pal));
        p->drawRoundedRect(band, 7, 7);
    }
    const QColor text = pal.color(QPalette::Text);
    const QRectF icon(band.left() + 10, band.center().y() - 8, 18, 18);
    if (e) {
        const files::Kind k = files::kindOf(*e);
        icons::paint(p, icons::nameOf(k), icon, icons::colorOf(k, pal), k == files::Kind::Folder);
        paintSign(p, *e, icon, pal);
    } else {
        icons::paint(p, QStringLiteral("up"), icon, pal.color(QPalette::PlaceholderText));
    }
    double right = band.right() - 10;
    if (column && e && e->isDir) {
        icons::paint(p, QStringLiteral("right"), QRectF(right - 13, band.center().y() - 7, 14, 14), pal.color(QPalette::PlaceholderText));
        right -= 18;
    }
    p->setPen(text);
    p->setFont(font());
    const QRectF t(icon.right() + 9, band.top(), right - icon.right() - 9, band.height());
    drawName(p, t.toRect(), font(), i.data().toString(), Qt::ElideMiddle, static_cast<const RemoteSort*>(i.model())->files()->marks(), icons::colorOf(files::Kind::Folder, pal));
}

void RemoteGrid::paintTile(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i, const RemoteEntry* e, const QString& path) const
{
    const QPalette pal = window()->palette();
    const bool selected = o.state & QStyle::State_Selected, strip = m_shape == Shape::Strip, over = i == m_hover && state() != DragSelectingState;
    const QRect pic = pictureRect(o.rect);
    const int bottom = strip ? pic.bottom() + 6 : o.rect.bottom() - kTileGap / 2;
    const QRectF around(pic.left() - kTilePad, pic.top() - kTilePad, pic.width() + 2 * kTilePad, bottom - pic.top() + kTilePad);
    const bool drop = i.row() == m_dropRow;
    if (selected || over || drop) {
        p->setPen(drop ? QPen(pal.color(QPalette::Highlight), 2) : QPen(Qt::NoPen));
        p->setBrush(selected || drop ? fileviews::chosenColor(pal) : fileviews::hoverColor(pal));
        p->drawRoundedRect(around.adjusted(1, 1, -1, -1), 13, 13);
    } else if (o.state & QStyle::State_HasFocus) {   // moved to with Ctrl and an arrow key
        QColor c = pal.color(QPalette::Highlight);
        c.setAlphaF(0.7f);
        p->setPen(QPen(c, 1.4));
        p->setBrush(Qt::NoBrush);
        p->drawRoundedRect(around.adjusted(1, 1, -1, -1), 13, 13);
    }

    // The picture, or the kind's icon on a card.
    const double radius = m_level == FileView::Small || strip ? 7 : 10;
    const QPixmap pm = e && m_thumbs ? m_thumbs->picture(path, picturePixels(pic.height(), p)) : QPixmap();
    if (!pm.isNull()) {
        const double shape = pm.width() / double(qMax(1, pm.height())), want = pic.width() / double(pic.height());
        if (shape / want <= 0.8 || shape / want >= 1.25) {   // another shape than the tile's: on the card, whole
            p->setPen(Qt::NoPen);
            p->setBrush(fileviews::hoverColor(pal));
            p->drawRoundedRect(pic, radius, radius);
        }
        drawPicture(p, pic, pm, radius);
    } else {
        p->setPen(Qt::NoPen);
        // Lighter than what it lies on: the tile under the pointer, or the chosen one.
        p->setBrush(fileviews::raised(selected ? fileviews::chosenColor(pal) : over ? fileviews::hoverColor(pal) : pal.color(QPalette::Window), pal));
        p->drawRoundedRect(pic, radius, radius);
        const files::Kind k = e ? files::kindOf(*e) : files::Kind::Folder;
        const double s = qBound(24.0, qMin(pic.width(), pic.height()) * 0.36, 72.0);
        const QRectF icon(pic.center().x() - s / 2 + 0.5, pic.center().y() - s / 2 + 0.5, s, s);
        icons::paint(p, e ? icons::nameOf(k) : QStringLiteral("up"), icon, icons::colorOf(k, pal), k == files::Kind::Folder);
        if (e) paintSign(p, *e, icon, pal);
    }
    if (strip) return;

    // The round tick: chosen, or to be ticked.
    if (selected || (over && m_hooks)) {
        const QRectF t = QRectF(tickRect(i)).adjusted(1, 1, -1, -1);
        const bool under = t.contains(viewport()->mapFromGlobal(QCursor::pos()));
        p->setPen(QPen(selected ? pal.color(QPalette::HighlightedText) : QColor(255, 255, 255, under ? 255 : 190), selected ? 1.2 : 1.8));
        p->setBrush(selected ? pal.color(QPalette::Highlight) : QColor(0, 0, 0, 90));
        p->drawEllipse(t);
        if (selected) icons::paint(p, QStringLiteral("check"), t.adjusted(4, 4, -4, -4), pal.color(QPalette::HighlightedText));
    }

    // "Night of the Living Dead", and under it 1968; for a file its size, for any other folder when it was changed.
    QString name = i.data().toString(), under;
    if (e) {
        QString title, year;
        if (e->isDir && files::splitYear(baseName(e->name), &title, &year)) {
            name = title;
            under = year;
        } else {
            name = baseName(e->name);
            under = e->broken ? QStringLiteral("Broken Link") : e->isDir ? core::fmt::when(e->modified) : core::fmt::size(e->size);
        }
    }
    if (m_typed.isValid() && m_typed == i) return;
    const QStringList& marks = static_cast<const RemoteSort*>(i.model())->files()->marks();
    const QColor mark = icons::colorOf(files::Kind::Folder, pal);
    QFont bold = font();
    bold.setWeight(QFont::DemiBold);
    const QFontMetrics fm(font());
    const QRect t(pic.left() + 2, pic.bottom() + 7, pic.width() - 4, fm.height());
    p->setPen(pal.color(QPalette::Text));
    if (m_level == FileView::Small) {
        // Two lines for the name under a small picture: the second one keeps its end, the part names differ in.
        p->setFont(font());
        const QRect wide = t.adjusted(-5, 0, 5, 0);
        qsizetype cut = name.size();
        if (fm.horizontalAdvance(name) > wide.width()) {
            cut = 1;
            while (cut < name.size() && fm.horizontalAdvance(name.left(cut + 1)) <= wide.width()) ++cut;
            for (qsizetype c = cut; c > cut / 2; --c)   // between two words, if one ends there
                if (name.at(c - 1) == QLatin1Char(' ') || QStringLiteral("._-").contains(name.at(c - 1))) {
                    cut = c;
                    break;
                }
        }
        const auto line = [&](const QString& part, const QRect& r, Qt::TextElideMode mode) {
            const QString text = part.trimmed();
            const int left = r.left() + qMax(0, (r.width() - fm.horizontalAdvance(text)) / 2);
            drawName(p, QRect(left, r.top(), r.right() - left + 1, r.height()), font(), text, mode, marks, mark);
        };
        line(name.left(cut), wide, Qt::ElideNone);
        if (cut < name.size()) line(name.mid(cut), wide.translated(0, fm.height()), e && !e->isDir ? Qt::ElideLeft : Qt::ElideRight);
        return;
    }
    p->setFont(bold);
    drawName(p, t, bold, name, e && !e->isDir ? Qt::ElideMiddle : Qt::ElideRight, marks, mark);
    QFont small = font();
    small.setPointSizeF(font().pointSizeF() * 0.92);
    p->setFont(small);
    p->setPen(pal.color(QPalette::PlaceholderText));
    p->drawText(t.translated(0, fm.height() + 1), Qt::AlignVCenter | Qt::AlignLeft, QFontMetrics(small).elidedText(under, Qt::ElideRight, t.width()));
}

// ---------------------------------------------------------------------------------------------------------------
// Columns

ColumnsView::ColumnsView(const FileHooks* hooks, Thumbs* thumbs, QWidget* parent) : QScrollArea(parent), m_hooks(hooks), m_thumbs(thumbs)
{
    setObjectName(QStringLiteral("fileColumns"));
    setWidgetResizable(true);
    setFrameShape(QFrame::NoFrame);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_row = new QWidget;
    m_lay = new QHBoxLayout(m_row);
    m_lay->setContentsMargins(0, 0, 0, 0);
    m_lay->setSpacing(0);
    m_active = new RemoteGrid(hooks, thumbs);
    m_active->setObjectName(QStringLiteral("fileColumn"));
    m_active->setShape(RemoteGrid::Shape::Column);
    m_active->setMinimumWidth(270);
    connect(m_active, &RemoteGrid::stepped, this, &ColumnsView::step);
    m_lay->addWidget(m_active, 1);
    setWidget(m_row);
}

ColumnsView::Side ColumnsView::make(const QString& folder)
{
    Side s;
    s.folder = folder;
    s.list = new RemoteGrid(nullptr, m_thumbs);
    s.list->setObjectName(QStringLiteral("fileColumn"));
    s.list->setShape(RemoteGrid::Shape::Column);
    s.list->setFixedWidth(210);
    s.list->setSelectionMode(QAbstractItemView::NoSelection);
    s.list->setFocusPolicy(Qt::NoFocus);
    s.model = new RemoteModel(s.list);
    s.model->setFolder(folder);
    s.sort = new RemoteSort(s.list);
    s.sort->setSourceModel(s.model);
    s.sort->setSortRole(RemoteModel::SortRole);
    s.sort->setShowHidden(m_hidden);
    s.sort->sort(RemoteModel::Name);
    s.list->setModel(s.sort);
    connect(s.list, &QAbstractItemView::clicked, this, [this, folder](const QModelIndex& i) {
        if (const RemoteEntry* e = entryOf(i)) emit picked(folder, e->name);
    });
    connect(s.list, &QAbstractItemView::doubleClicked, this, [this](const QModelIndex& i) {
        QString path;
        if (const RemoteEntry* e = entryOf(i, &path); e && e->isDir) emit opened(path);
    });
    return s;
}

ColumnsView::Side* ColumnsView::side(const QString& folder)
{
    for (Side& s : m_sides)
        if (s.folder == folder) return &s;
    return m_peek.list && m_peek.folder == folder ? &m_peek : nullptr;
}

void ColumnsView::setFolder(const QString& path)
{
    m_folder = path;
    QStringList above;
    for (QString p = path; !p.isEmpty() && p != QLatin1String("/");) {
        const QString up = core::parentRemote(p);
        if (up == p) break;
        above.prepend(up);
        p = up;
    }
    QList<Side> next;
    for (const QString& f : std::as_const(above)) {
        bool had = false;
        for (int i = 0; i < m_sides.size() && !had; ++i)
            if (m_sides.at(i).folder == f) {
                next << m_sides.takeAt(i);
                had = true;
            }
        if (!had) {
            next << make(f);
            emit wanted(f);
        }
    }
    for (const Side& s : std::as_const(m_sides)) {
        s.list->hide();
        s.list->setParent(nullptr);
        s.list->deleteLater();
    }
    m_sides = next;
    for (int i = 0; i < m_sides.size(); ++i) m_sides.at(i).list->setChosenPath(i + 1 < m_sides.size() ? m_sides.at(i + 1).folder : path);
    setPeek(QString());
    place();
}

void ColumnsView::step(bool right)
{
    const auto nameAt = [](const QModelIndex& i) {
        const RemoteEntry* e = i.isValid() ? entryOf(i.siblingAtColumn(0)) : nullptr;
        return e ? e->name : QString();
    };
    if (!right) {   // back to the column before, where this folder is the chosen one
        if (m_folder.isEmpty() || m_folder == QLatin1String("/")) return;
        const QString up = core::parentRemote(m_folder);
        const QModelIndexList rows = m_active->selectionModel() ? m_active->selectionModel()->selectedRows() : QModelIndexList();
        m_last.insert(m_folder, rows.isEmpty() ? QString() : nameAt(rows.first()));
        emit picked(up, m_folder.mid(up == QLatin1String("/") ? 1 : up.size() + 1));
        return;
    }
    if (!m_peek.list) return;                                 // (a file is chosen, or nothing)
    QString name = m_last.value(m_peek.folder);
    bool there = false;
    for (int r = 0; r < m_peek.sort->rowCount() && !there; ++r) there = nameAt(m_peek.sort->index(r, 0)) == name;
    if (!there) name = m_peek.sort->rowCount() > 0 ? nameAt(m_peek.sort->index(0, 0)) : QString();
    emit picked(QString(m_peek.folder), name);
}

void ColumnsView::place()
{
    while (m_lay->count() > 0) delete m_lay->takeAt(0);
    for (const Side& s : std::as_const(m_sides)) {
        m_lay->addWidget(s.list);
        s.list->show();
    }
    m_lay->addWidget(m_active, 1);
    if (m_peek.list) {
        m_lay->addWidget(m_peek.list);
        m_peek.list->show();
    }
    // The folder shown and what's in it are at the right end.
    QTimer::singleShot(0, this, [this] {
        horizontalScrollBar()->setValue(horizontalScrollBar()->maximum());
        for (const Side& s : std::as_const(m_sides))
            for (int r = 0; r < s.sort->rowCount(); ++r)
                if (s.sort->index(r, 0).data(RemoteModel::PathRole).toString() == (&s == &m_sides.last() ? m_folder : QString())) s.list->scrollTo(s.sort->index(r, 0));
    });
}

void ColumnsView::setListing(const QString& folder, const QList<RemoteEntry>& entries)
{
    Side* s = side(folder);
    if (!s) return;
    s->model->setEntries(entries, false);
    const QString chosen = s == &m_peek ? QString() : m_sides.last().list == s->list ? m_folder : m_sides.value(int(s - m_sides.data()) + 1).folder;
    for (int r = 0; !chosen.isEmpty() && r < s->sort->rowCount(); ++r)
        if (s->sort->index(r, 0).data(RemoteModel::PathRole).toString() == chosen) {
            s->list->scrollTo(s->sort->index(r, 0), QAbstractItemView::PositionAtCenter);
            break;
        }
}

void ColumnsView::setPeek(const QString& folder)
{
    if (m_peek.list && m_peek.folder == folder) return;
    if (m_peek.list) {
        m_lay->removeWidget(m_peek.list);
        m_peek.list->hide();
        m_peek.list->setParent(nullptr);
        m_peek.list->deleteLater();
        m_peek = Side();
    }
    if (folder.isEmpty()) return;
    m_peek = make(folder);
    m_lay->addWidget(m_peek.list);
    m_peek.list->show();
    emit wanted(folder);
    QTimer::singleShot(0, this, [this] { horizontalScrollBar()->setValue(horizontalScrollBar()->maximum()); });
}

void ColumnsView::setShowHidden(bool on)
{
    m_hidden = on;
    for (const Side& s : std::as_const(m_sides)) s.sort->setShowHidden(on);
    if (m_peek.sort) m_peek.sort->setShowHidden(on);
}

void ColumnsView::forget()
{
    for (const Side& s : std::as_const(m_sides)) {
        s.list->hide();
        s.list->setParent(nullptr);
        s.list->deleteLater();
    }
    m_sides.clear();
    m_folder.clear();
    m_last.clear();
    setPeek(QString());
}

QStringList ColumnsView::shown() const
{
    QStringList l;
    for (const Side& s : m_sides) l << s.folder;
    l << m_folder;
    if (m_peek.list) l << m_peek.folder;
    return l;
}

// ---------------------------------------------------------------------------------------------------------------
// Gallery

GalleryView::GalleryView(const FileHooks* hooks, Thumbs* thumbs, QWidget* parent) : QWidget(parent), m_thumbs(thumbs)
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->addStretch(1);
    m_strip = new RemoteGrid(hooks, thumbs);
    m_strip->setShape(RemoteGrid::Shape::Strip);
    m_strip->setFixedHeight(m_strip->tile().height() + 22);
    v->addWidget(m_strip);
    setMinimumSize(260, 260);
    connect(thumbs, &Thumbs::arrived, this, [this](const QString& path) { if (path == m_path) update(); });
}

void GalleryView::showItem(const QString& path, const RemoteEntry* e)
{
    m_have = e != nullptr;
    m_path = e ? path : QString();
    m_entry = e ? *e : RemoteEntry();
    m_strip->setFixedHeight(m_strip->tile().height() + 22);   // (its tiles may have another shape in this folder)
    update();
}

QRect GalleryView::stage() const { return QRect(24, 16, width() - 48, height() - m_strip->height() - 16 - 2 * fontMetrics().height() - 26); }

void GalleryView::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const QRect s = stage();
    if (!m_have) {
        p.setPen(window()->palette().color(QPalette::PlaceholderText));
        p.drawText(s, Qt::AlignCenter, QStringLiteral("Choose an item below."));
        return;
    }
    const QPixmap pm = m_thumbs->picture(m_path, picturePixels(qMin(s.height(), Thumbs::kLargest), &p));
    if (!pm.isNull()) {
        // Not larger than one and a half times its own size: a small picture isn't blown up.
        QSizeF size = QSizeF(pm.size()).scaled(s.size(), Qt::KeepAspectRatio);
        const double most = 1.5 / p.device()->devicePixelRatioF();
        if (size.height() > pm.height() * most) size = QSizeF(pm.size()) * most;
        drawCover(&p, QRectF(s.center().x() - size.width() / 2, s.center().y() - size.height() / 2, size.width(), size.height()), pm, 12);
    } else {
        const files::Kind k = files::kindOf(m_entry);
        const double d = qBound(48.0, s.height() * 0.45, 132.0);
        p.setPen(Qt::NoPen);
        p.setBrush(fileviews::hoverColor(window()->palette()));
        p.drawRoundedRect(QRectF(s.center().x() - d, s.center().y() - d, 2 * d, 2 * d), 18, 18);
        icons::paint(&p, icons::nameOf(k), QRectF(s.center().x() - d / 2, s.center().y() - d / 2, d, d), icons::colorOf(k, window()->palette()), k == files::Kind::Folder);
    }
    QFont f = font();
    f.setPointSizeF(f.pointSizeF() * 1.2);
    f.setWeight(QFont::DemiBold);
    p.setFont(f);
    p.setPen(window()->palette().color(QPalette::Text));
    const QFontMetrics fm(f);
    const QRect name(24, s.bottom() + 6, width() - 48, fm.height());
    p.drawText(name, Qt::AlignCenter, fm.elidedText(baseName(m_entry.name), Qt::ElideMiddle, name.width()));
    p.setFont(font());
    p.setPen(window()->palette().color(QPalette::PlaceholderText));
    QStringList facts{files::kindWord(m_entry)};
    if (!m_entry.isDir) facts << core::fmt::size(m_entry.size);
    if (m_entry.modified.isValid()) facts << core::fmt::when(m_entry.modified);
    p.drawText(QRect(24, name.bottom() + 2, width() - 48, fontMetrics().height()), Qt::AlignCenter, facts.join(QStringLiteral("  ·  ")));
}

void GalleryView::mouseDoubleClickEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton && stage().contains(e->position().toPoint())) emit opened();
}
