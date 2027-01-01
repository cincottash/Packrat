#include "SyncFoldersCompare.h"

#include "Asks.h"
#include "FileIcons.h"
#include "FilesChrome.h"
#include "MenuHelp.h"
#include "ReadOnly.h"
#include "SyncFoldersCard.h"
#include "Themes.h"
#include "core/Format.h"

#include <QComboBox>
#include <QContextMenuEvent>
#include <QDesktopServices>
#include <QDir>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTabBar>
#include <QUrl>
#include <QVBoxLayout>

using namespace core::sync;
using core::fmt::count;
using core::fmt::countOf;

namespace {

constexpr int kRowHigh = 31, kGroupHigh = 37, kPillWide = 54, kPillHigh = 24, kSide = 12;

QColor themed(const QString& name)
{
    const themes::Theme* t = themes::now();
    return t ? QColor(t->c(name)) : QColor(Qt::gray);
}
QColor mix(const QColor& a, const QColor& b, double share)
{
    return QColor::fromRgbF(float(a.redF() * share + b.redF() * (1 - share)), float(a.greenF() * share + b.greenF() * (1 - share)), float(a.blueF() * share + b.blueF() * (1 - share)));
}

QString files(qint64 n) { return countOf(n, QStringLiteral("file"), QStringLiteral("files")); }
QString day(qint64 seconds) { return QLocale().toString(QDateTime::fromSecsSinceEpoch(seconds).date(), QLocale::ShortFormat); }

// The arrow of a row, as a small pill: where the file goes, or that it doesn't.
void paintPill(QPainter* p, const QRectF& r, Do d, bool ticked, bool hot, bool chosen = false)
{
    const bool acts = d != Do::Skip && d != Do::Ask;
    const QColor accent = themed(QStringLiteral("accent")), input = themed(QStringLiteral("input")), muted = themed(QStringLiteral("muted"));
    QColor fill, edge, ink;
    if (d == Do::Ask) fill = themed(QStringLiteral("warn_bg")), edge = themed(QStringLiteral("warn_border")), ink = themed(QStringLiteral("warn"));
    else if (d == Do::Skip || !ticked) fill = themed(QStringLiteral("card")), edge = themed(QStringLiteral("border")), ink = muted;
    else if (deletes(d)) fill = themed(QStringLiteral("err_bg")), edge = mix(themed(QStringLiteral("err")), fill, 0.45), ink = themed(QStringLiteral("err"));
    else fill = mix(accent, input, 0.24), edge = mix(accent, input, 0.55), ink = mix(accent, themed(QStringLiteral("text")), 0.55);
    if (chosen && acts && ticked && !deletes(d)) fill = edge = accent, ink = themed(QStringLiteral("accent_text"));     // on the tint of a chosen row
    if (acts && !ticked && deletes(d)) ink = themed(QStringLiteral("err"));
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    p->setPen(QPen(hot ? accent : edge, 1));
    p->setBrush(fill);
    p->drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), r.height() / 2, r.height() / 2);
    if (d == Do::Ask) {
        QFont f = p->font();
        f.setBold(true);
        p->setFont(f);
        p->setPen(ink);
        p->drawText(r, Qt::AlignCenter, QStringLiteral("?"));
    } else {
        const QString icon = d == Do::Skip ? QStringLiteral("minus") : d == Do::ToServer ? QStringLiteral("forward") : d == Do::ToPc ? QStringLiteral("back") : d == Do::KeepBoth ? QStringLiteral("duplicate") : QStringLiteral("trash");
        icons::paint(p, icon, QRectF(r.center().x() - 8, r.center().y() - 8, 16, 16), ink);
    }
    p->restore();
}

void paintTick(QPainter* p, const QRect& cell, Qt::CheckState state, bool enabled, const QWidget* w)
{
    QStyleOptionViewItem o;
    o.initFrom(w);
    o.rect = QRect(cell.left() + kSide, cell.center().y() - 8, 17, 17);
    o.state = enabled ? QStyle::State_Enabled : QStyle::State_None;
    o.state |= state == Qt::Checked ? QStyle::State_On : state == Qt::PartiallyChecked ? QStyle::State_NoChange : QStyle::State_Off;
    w->style()->drawPrimitive(QStyle::PE_IndicatorItemViewItemCheck, &o, p, w);
}

class CompareDelegate : public QStyledItemDelegate {
public:
    CompareDelegate(CompareTable* t, CompareModel* m) : QStyledItemDelegate(t), m_table(t), m_model(m) {}

    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        const CompareModel::Ref& ref = m_model->at(i.row());
        const Compare* c = m_model->compare();
        p->save();
        p->setClipRect(o.rect, Qt::IntersectClip);
        p->setFont(o.font);
        if (ref.kind == CompareModel::Group) group(p, o, i, ref);
        else file(p, o, i, ref, *c);
        p->restore();
    }

private:
    // A group's line goes across all columns: each cell draws its part of it.
    void group(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i, const CompareModel::Ref& ref) const
    {
        const QColor line = themed(QStringLiteral("border"));
        p->fillRect(o.rect, themed(QStringLiteral("card")));
        p->fillRect(QRect(o.rect.left(), o.rect.bottom(), o.rect.width(), 1), line);
        if (i.row() > 0) p->fillRect(QRect(o.rect.left(), o.rect.top(), o.rect.width(), 1), line);
        if (i.column() == CompareModel::Tick) {
            if (ref.group < CompareModel::kLeft) paintTick(p, o.rect, m_model->stateOf(ref.group), true, m_table);
            return;
        }
        const int from = m_table->columnViewportPosition(CompareModel::PcName) + 4;
        const int to = m_table->columnViewportPosition(CompareModel::ServerTime) + m_table->columnWidth(CompareModel::ServerTime) - kSide;
        const QRect all(from, o.rect.top(), to - from, o.rect.height());
        QFont bold = o.font;
        bold.setWeight(QFont::DemiBold);
        p->setFont(bold);
        p->setPen(themed(QStringLiteral("text")));
        const QString name = CompareModel::groupName(ref.group, m_model->compare() && m_model->compare()->rules.newOnly);
        p->drawText(all, Qt::AlignVCenter | Qt::AlignLeft, name);
        int x = QFontMetrics(bold).horizontalAdvance(name) + 10;
        p->setFont(o.font);
        p->setPen(themed(QStringLiteral("muted")));
        const QString n = count(m_model->filesIn(ref.group));
        p->drawText(all.adjusted(x, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, n);
        x += QFontMetrics(o.font).horizontalAdvance(n) + 24;
        if (const QString note = m_model->groupNote(ref.group); !note.isEmpty())
            p->drawText(all.adjusted(x, 0, 0, 0), Qt::AlignVCenter | Qt::AlignRight, o.fontMetrics.elidedText(note, Qt::ElideRight, all.width() - x));
    }

    void file(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i, const CompareModel::Ref& ref, const Compare& c) const
    {
        const bool chosen = o.state & QStyle::State_Selected, hover = m_table->hot().y() == i.row();
        if (chosen || hover) {
            QColor tint = themed(QStringLiteral("accent"));
            tint.setAlphaF(chosen ? (hover ? 0.30F : 0.24F) : 0.10F);
            p->fillRect(o.rect, tint);
        }
        const QColor text = themed(QStringLiteral("text")), muted = themed(QStringLiteral("muted"));
        const auto words = [&](const QString& s, const QColor& color, bool right, Qt::TextElideMode cut = Qt::ElideMiddle) {
            const QRect r = right ? o.rect.adjusted(2, 0, -kSide, 0) : o.rect.adjusted(4, 0, -10, 0);
            p->setPen(color);
            p->drawText(r, Qt::AlignVCenter | (right ? Qt::AlignRight : Qt::AlignLeft), o.fontMetrics.elidedText(s, cut, r.width()));
        };
        if (ref.kind == CompareModel::Left) {
            // Its name, and across the server's columns why.
            if (i.column() == CompareModel::PcName) words(i.data().toString(), text, false);
            if (i.column() < CompareModel::ServerName) return;
            const int from = m_table->columnViewportPosition(CompareModel::ServerName) + 4;
            const int to = m_table->columnViewportPosition(CompareModel::ServerTime) + m_table->columnWidth(CompareModel::ServerTime) - kSide;
            p->setPen(muted);
            p->drawText(QRect(from, o.rect.top(), to - from, o.rect.height()), Qt::AlignVCenter | Qt::AlignLeft,
                        o.fontMetrics.elidedText(i.siblingAtColumn(CompareModel::ServerName).data().toString(), Qt::ElideRight, to - from));
            return;
        }
        if (ref.kind == CompareModel::Same) {
            if (i.column() == CompareModel::Tick) return;
            if (i.column() == CompareModel::Arrow) {
                p->setPen(muted);
                p->drawText(o.rect, Qt::AlignCenter, QStringLiteral("="));
                return;
            }
            words(i.data().toString(), i.column() == CompareModel::PcName || i.column() == CompareModel::ServerName ? text : muted, i.column() != CompareModel::PcName && i.column() != CompareModel::ServerName);
            return;
        }
        const Row& row = c.found.plan.rows.at(ref.index);
        switch (i.column()) {
        case CompareModel::Tick:
            paintTick(p, o.rect, c.does(ref.index) ? Qt::Checked : Qt::Unchecked, choices(row, c.rules).size() > 1, m_table);
            return;
        case CompareModel::Arrow: {
            QRectF r(0, 0, kPillWide, kPillHigh);
            r.moveCenter(QRectF(o.rect).center());
            paintPill(p, r, c.action.at(ref.index), c.tick.at(ref.index), m_table->hot() == QPoint(i.column(), i.row()), chosen);
            return;
        }
        default: break;
        }
        const bool pc = i.column() < CompareModel::Arrow, right = i.column() != CompareModel::PcName && i.column() != CompareModel::ServerName;
        const bool there = pc ? row.pc.has_value() : row.server.has_value();
        // The older one's date is muted where only one of the two changed.
        const bool old = right && row.group == core::sync::Group::OneSide && row.known && there && *row.on(pc ? Side::Pc : Side::Server) == (pc ? row.known->pc : row.known->server);
        words(i.data().toString(), !there || (old && (i.column() == CompareModel::PcTime || i.column() == CompareModel::ServerTime)) ? muted : text, right);
    }

    CompareTable* m_table;
    CompareModel* m_model;
};

// The heading with a tick for everything (but not for what deletes).
class CompareHeader : public QHeaderView {
public:
    CompareHeader(CompareModel* m, CompareTable* t) : QHeaderView(Qt::Horizontal, t), m_model(m), m_table(t) {}

protected:
    // The names stand exactly over what is under them (the style's own have another margin than the cells).
    void paintSection(QPainter* p, const QRect& r, int i) const override
    {
        if (i == CompareModel::Tick) {
            if (m_model->compare() && !m_model->compare()->action.isEmpty()) paintTick(p, r, m_model->stateOf(-1), true, m_table);
            return;
        }
        const bool right = i != CompareModel::PcName && i != CompareModel::ServerName;
        const QRect in = right ? r.adjusted(2, 0, -kSide, 0) : r.adjusted(4, 0, -10, 0);
        QFont f = font();
        f.setWeight(QFont::DemiBold);
        p->save();
        p->setFont(f);
        p->setPen(themed(QStringLiteral("muted")));
        p->drawText(in, Qt::AlignVCenter | (right ? Qt::AlignRight : Qt::AlignLeft), QFontMetrics(f).elidedText(m_model->headerData(i, Qt::Horizontal, Qt::DisplayRole).toString(), Qt::ElideRight, in.width()));
        p->restore();
    }
    void mousePressEvent(QMouseEvent* e) override
    {
        if (e->button() == Qt::LeftButton && logicalIndexAt(e->position().toPoint()) == CompareModel::Tick && m_model->compare()) {
            m_model->tickGroup(-1, m_model->stateOf(-1) != Qt::Checked);
            emit m_table->changed();
            return;
        }
        QHeaderView::mousePressEvent(e);
    }

private:
    CompareModel* m_model;
    CompareTable* m_table;
};

}  // namespace

// ---- What is chosen ----

void Compare::take(const syncrun::Compared& c)
{
    looking = false;
    found = c;
    rules = c.rules;
    action.clear();
    tick.clear();
    for (const Row& r : c.plan.rows) {
        action << r.action;
        tick << (r.action != Do::Skip && r.action != Do::Ask && !deletes(r.action));    // nothing that deletes is ticked beforehand
    }
}

void Compare::setConflict(Conflict to)
{
    rules.conflict = to;
    for (int i = 0; i < action.size(); ++i) {
        const Row& r = found.plan.rows.at(i);
        if (r.group != core::sync::Group::BothSides) continue;
        action[i] = decide(r, rules);
        tick[i] = action.at(i) != Do::Skip && action.at(i) != Do::Ask;
    }
}

void Compare::setTick(int row, bool on)
{
    if (on && (action.at(row) == Do::Skip || action.at(row) == Do::Ask)) {
        // What the rules say, or else what copies: never what deletes.
        const Row& r = found.plan.rows.at(row);
        Rules newer = rules;
        if (newer.conflict == Conflict::Ask) newer.conflict = Conflict::Newer;
        Do d = decide(r, newer);
        if (d == Do::Skip || d == Do::Ask || deletes(d))
            for (const Do x : core::sync::choices(r, rules))
                if (x != Do::Skip && !deletes(x)) { d = x; break; }
        if (d == Do::Skip || d == Do::Ask || deletes(d)) return;
        action[row] = d;
    }
    tick[row] = on;
}

void Compare::set(int row, Do d)
{
    action[row] = d;
    tick[row] = d != Do::Skip && d != Do::Ask;
}

void Compare::turn(int row)
{
    const QList<Do> all = core::sync::choices(found.plan.rows.at(row), rules);
    const qsizetype at = all.indexOf(action.at(row));
    // One that deletes and isn't ticked: the first click is on what is shown, so it goes on from there too.
    set(row, all.at(at < 0 ? 0 : (at + 1) % all.size()));
}

Totals Compare::totals() const
{
    Totals t;
    for (int i = 0; i < action.size(); ++i) {
        if (does(i)) t.add(found.plan.rows.at(i), action.at(i), rules);
        else if (action.at(i) == Do::Ask) ++t.ask;
    }
    return t;
}

QList<syncrun::Choice> Compare::choices() const
{
    QList<syncrun::Choice> l;
    for (int i = 0; i < action.size(); ++i)
        if (does(i)) l.append({found.plan.rows.at(i), action.at(i)});
    return l;
}

// ---- The model ----

CompareModel::CompareModel(QObject* parent) : QAbstractTableModel(parent) {}

void CompareModel::show(Compare* c, bool all)
{
    beginResetModel();
    m_c = c;
    m_refs.clear();
    m_same.clear();
    std::fill(std::begin(m_count), std::end(m_count), 0);
    if (c && c->found.ok) {
        int group = -1;
        const QList<core::sync::Row>& rows = c->found.plan.rows;
        for (const core::sync::Row& r : rows) ++m_count[int(r.group)];
        for (int i = 0; i < rows.size(); ++i) {
            const int g = int(rows.at(i).group);
            if (g != group) m_refs.append({Group, group = g, 0});
            m_refs.append({Row, g, i});
        }
        m_count[kLeft] = int(c->found.plan.left.size());
        if (m_count[kLeft]) m_refs.append({Group, kLeft, 0});
        for (int i = 0; i < m_count[kLeft]; ++i) m_refs.append({Left, kLeft, i});
        m_count[kSame] = int(c->found.plan.same.size());
        if (all && m_count[kSame]) {
            m_same = c->found.plan.same.keys();
            m_refs.append({Group, kSame, 0});
            for (int i = 0; i < m_same.size(); ++i) m_refs.append({Same, kSame, i});
        }
    }
    endResetModel();
}

void CompareModel::refresh()
{
    if (!m_refs.isEmpty()) emit dataChanged(index(0, 0), index(int(m_refs.size()) - 1, ColumnCount - 1));
    emit headerDataChanged(Qt::Horizontal, 0, 0);
}

int CompareModel::rowOfGroup(int group) const
{
    for (int i = 0; i < m_refs.size(); ++i)
        if (m_refs.at(i).kind == Group && m_refs.at(i).group == group) return i;
    return -1;
}

Qt::CheckState CompareModel::stateOf(int group) const
{
    int on = 0, off = 0;
    for (int i = 0; m_c && i < m_c->action.size(); ++i) {
        const core::sync::Row& r = m_c->found.plan.rows.at(i);
        if (group >= 0 && int(r.group) != group) continue;
        // For the tick of all of them, what deletes doesn't count: it isn't ticked by it either.
        if (group < 0 && deletes(m_c->action.at(i)) && !m_c->does(i)) continue;
        ++(m_c->does(i) ? on : off);
    }
    return on == 0 ? Qt::Unchecked : off == 0 ? Qt::Checked : Qt::PartiallyChecked;
}

void CompareModel::tickGroup(int group, bool on)
{
    if (!m_c) return;
    for (int i = 0; i < m_c->action.size(); ++i) {
        const core::sync::Row& r = m_c->found.plan.rows.at(i);
        if (group >= 0 ? int(r.group) != group : on && deletes(m_c->action.at(i))) continue;
        // (Two that wait for a choice get none by a tick for everything.)
        if (group < 0 && on && (m_c->action.at(i) == Do::Ask || r.group == core::sync::Group::Deleted)) continue;
        m_c->setTick(i, on);
    }
    refresh();
}

QString CompareModel::groupName(int group, bool newOnly)
{
    switch (group) {
    case int(core::sync::Group::NewOnPc): return QStringLiteral("New on the PC");
    case int(core::sync::Group::NewOnServer): return QStringLiteral("New on the Server");
    case int(core::sync::Group::OneSide): return QStringLiteral("Changed on One Side");
    case int(core::sync::Group::BothSides): return newOnly ? QStringLiteral("Same Name, Different Content") : QStringLiteral("Changed on Both Sides");
    case int(core::sync::Group::Deleted): return QStringLiteral("Deleted on One Side");
    case kLeft: return QStringLiteral("Left Alone");
    default: return QStringLiteral("The Same");
    }
}

QString CompareModel::groupNote(int group) const
{
    if (!m_c) return {};
    const Direction d = m_c->rules.direction;
    using core::sync::Group;
    if (group == int(Group::NewOnPc) && d == Direction::ToPc) return QStringLiteral("Files only come from the server, so these aren't copied");
    if (group == int(Group::NewOnServer) && d == Direction::ToServer) return QStringLiteral("Files are only sent to the server, so these aren't copied");
    if (m_c->rules.newOnly && (group == int(Group::OneSide) || group == int(Group::BothSides))) return QStringLiteral("Only new files are sent, so these are left alone on both sides");
    if (m_c->rules.newOnly && group == int(Group::Deleted)) return QStringLiteral("Files cleared from the PC stay on the server");
    if (group == int(Group::Deleted)) return m_c->rules.deletions == Deletions::Never ? QStringLiteral("Deleted files stay on the other side") : QStringLiteral("Only what is ticked goes to the Trash");
    if (group == kLeft) return QStringLiteral("Never copied or changed");
    return {};
}

QString CompareModel::why(Odd o)
{
    switch (o) {
    case Odd::Link: return QStringLiteral("A link to another place");
    case Odd::Special: return QStringLiteral("Not a file and not a folder");
    case Odd::Closed: return QStringLiteral("This folder can't be opened");
    case Odd::NoDrive: return QStringLiteral("The drive that was here isn't mounted now");
    case Odd::SameName: return QStringLiteral("These names differ only in upper and lower case");
    case Odd::WindowsName: return QStringLiteral("Windows can't have this name");
    case Odd::LongPath: return QStringLiteral("The path is longer than the 260 letters Windows takes");
    case Odd::LongName: return QStringLiteral("The name is longer than the server takes");
    case Odd::BadLetters: return QStringLiteral("The name has letters that can't be read");
    case Odd::FileAndFolder: return QStringLiteral("A file on one side and a folder on the other");
    case Odd::Unfinished: return QStringLiteral("Still being downloaded");
    case Odd::Aside: return QStringLiteral("An older version, kept here because there is no Trash");
    }
    return {};
}

QString CompareModel::about(int at) const
{
    const Ref& ref = m_refs.at(at);
    if (!m_c || ref.kind != Row) return {};
    const core::sync::Row& r = m_c->found.plan.rows.at(ref.index);
    const Do d = m_c->action.at(ref.index);
    const QString server = m_c->server, bin = syncrun::pcTrash(), trash = syncrun::serversTrash(server);
    QString s;
    switch (d) {
    case Do::ToServer: s = r.server ? QStringLiteral("The one on this PC is copied to %1. The one there goes to the Trash first.").arg(server) : QStringLiteral("It's copied to %1.").arg(server); break;
    case Do::ToPc: s = r.pc ? QStringLiteral("The one on %1 is copied to this PC. The one here goes to %2 first.").arg(server, bin) : QStringLiteral("It's copied to this PC."); break;
    case Do::KeepBoth: s = QStringLiteral("Both are kept: the older one is called %1 then.").arg(r.dated.section(QLatin1Char('/'), -1)); break;
    case Do::TrashServer: s = QStringLiteral("It was deleted on this PC, so it goes to %1.").arg(trash); break;
    case Do::TrashPc: s = QStringLiteral("It was deleted on %1, so it goes to %2.").arg(server, bin); break;
    case Do::Ask:
        s = r.pc && r.server && qAbs(r.pc->time - r.server->time) <= 2 ? QStringLiteral("Both were changed at the same time, so neither is the newer one. Nothing is copied until an arrow is chosen.")
                                                                               : QStringLiteral("Both were changed. Nothing is copied until an arrow is chosen.");
        break;
    case Do::Skip: s = QStringLiteral("Nothing happens to it."); break;
    }
    if (d != Do::Skip && d != Do::Ask && !m_c->tick.at(ref.index)) s = QStringLiteral("Not ticked. If it is: ") + s;
    return s + (core::sync::choices(r, m_c->rules).size() > 1 ? QStringLiteral("\nA click changes it.") : QString());
}

QVariant CompareModel::data(const QModelIndex& i, int role) const
{
    if (!i.isValid() || i.row() >= m_refs.size() || !m_c) return {};
    const Ref& ref = m_refs.at(i.row());
    if (ref.kind == Group) {
        if (role == Qt::DisplayRole) return i.column() == PcName ? QStringLiteral("%1 %2").arg(groupName(ref.group, m_c->rules.newOnly), count(m_count[ref.group])) : i.column() == ServerName ? groupNote(ref.group) : QString();
        if (role == Qt::CheckStateRole && i.column() == Tick && ref.group < kLeft) return stateOf(ref.group);
        return {};
    }
    const auto native = [this](const QString& path, bool pc) { return pc ? QDir::toNativeSeparators(m_c->pcFolder + QLatin1Char('/') + path) : core::joinRemote(m_c->serverFolder, path); };
    if (ref.kind == Left) {
        const core::sync::Left& l = m_c->found.plan.left.at(ref.index);
        const QString what = why(l.why) + (l.files > 1 ? QStringLiteral(" (%1 in it)").arg(files(l.files)) : QString());
        if (role == Qt::DisplayRole) return i.column() == PcName ? l.paths.join(QStringLiteral(", ")) : i.column() == ServerName ? what : QString();
        if (role == Qt::ToolTipRole) return l.paths.join(QLatin1Char('\n')) + QLatin1Char('\n') + what + QLatin1Char('.');
        return {};
    }
    const QString path = ref.kind == Same ? m_same.at(ref.index) : m_c->found.plan.rows.at(ref.index).path;
    const bool pc = i.column() < Arrow;
    std::optional<File> f;
    if (ref.kind == Same) {
        const Known k = m_c->found.plan.same.value(path);
        f = pc ? k.pc : k.server;
    } else {
        const core::sync::Row& r = m_c->found.plan.rows.at(ref.index);
        f = r.on(pc ? Side::Pc : Side::Server);
        if (role == Qt::CheckStateRole && i.column() == Tick) return m_c->does(ref.index) ? Qt::Checked : Qt::Unchecked;
        if (i.column() == Arrow && role == Qt::ToolTipRole) return about(i.row());
        if (!f && role == Qt::DisplayRole && r.known) {
            if (i.column() == PcName || i.column() == ServerName) return QStringLiteral("Deleted here");
            if (i.column() == PcTime || i.column() == ServerTime) return day(m_c->found.last.when.toSecsSinceEpoch());   // when it was there last
            return QString();
        }
        if (!f && role == Qt::ToolTipRole && r.known && i.column() != Tick) return QStringLiteral("It was here after the last sync, %1.").arg(core::fmt::moment(m_c->found.last.when));
    }
    if (role == Qt::DisplayRole) {
        switch (i.column()) {
        case PcName:
        case ServerName: return f ? path : QStringLiteral("–");
        case PcSize:
        case ServerSize: return f ? core::fmt::size(f->size) : QString();
        case PcTime:
        case ServerTime: return f ? day(f->time) : QString();
        case Arrow:
            if (ref.kind == Same) return QStringLiteral("=");
            switch (m_c->action.at(ref.index)) {
            case Do::ToServer: return QStringLiteral("→");
            case Do::ToPc: return QStringLiteral("←");
            case Do::KeepBoth: return QStringLiteral("Both");
            case Do::Ask: return QStringLiteral("?");
            case Do::Skip: return QStringLiteral("–");
            default: return QStringLiteral("Trash");
            }
        default: return {};
        }
    }
    if (role == Qt::ToolTipRole && f) {
        if (i.column() == PcName || i.column() == ServerName) return native(path, pc);
        if (i.column() == PcTime || i.column() == ServerTime) return QLocale().toString(QDateTime::fromSecsSinceEpoch(f->time), QLocale::ShortFormat);
        if (i.column() == PcSize || i.column() == ServerSize) return QStringLiteral("%1 bytes").arg(count(f->size));
    }
    return {};
}

QVariant CompareModel::headerData(int section, Qt::Orientation o, int role) const
{
    if (o != Qt::Horizontal) return {};
    if (role == Qt::DisplayRole) {
        switch (section) {
        case PcName: return QStringLiteral("On This PC");
        case PcSize:
        case ServerSize: return QStringLiteral("Size");
        case PcTime:
        case ServerTime: return QStringLiteral("Modified");
        case ServerName: return QStringLiteral("On %1").arg(m_c ? m_c->server : QStringLiteral("the Server"));
        default: return QString();
        }
    }
    if (role == Qt::ToolTipRole && section == Tick) return QStringLiteral("Ticks everything that only copies. What deletes, and what needs a choice, is ticked automatically.");
    if (role == Qt::TextAlignmentRole) return int(Qt::AlignVCenter | (section == PcName || section == ServerName ? Qt::AlignLeft : Qt::AlignRight));
    return {};
}

Qt::ItemFlags CompareModel::flags(const QModelIndex& i) const
{
    if (!i.isValid()) return {};
    return m_refs.at(i.row()).kind == Group ? Qt::ItemIsEnabled : Qt::ItemIsEnabled | Qt::ItemIsSelectable;
}

// ---- The list ----

CompareTable::CompareTable(CompareModel* model, QWidget* parent) : QTableView(parent), m_model(model)
{
    setHorizontalHeader(new CompareHeader(model, this));
    setModel(model);
    setItemDelegate(new CompareDelegate(this, model));
    setMouseTracking(true);
    setShowGrid(false);
    setWordWrap(false);
    setSelectionBehavior(QAbstractItemView::SelectRows);
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    verticalHeader()->hide();
    verticalHeader()->setDefaultSectionSize(kRowHigh);
    verticalHeader()->setMinimumSectionSize(10);
    QHeaderView* h = horizontalHeader();
    h->setHighlightSections(false);
    h->setSectionsClickable(true);
    h->setSectionsMovable(false);
    h->setMinimumSectionSize(20);
    h->setTextElideMode(Qt::ElideRight);
    h->setFixedHeight(kGroupHigh);
    for (int c = 0; c < CompareModel::ColumnCount; ++c)
        h->setSectionResizeMode(c, c == CompareModel::PcName || c == CompareModel::ServerName ? QHeaderView::Stretch : QHeaderView::Fixed);
    m_conflict = new RuleCombo(viewport());
    m_conflict->add(QStringLiteral("Keep the Newer"), int(Conflict::Newer), QStringLiteral("The older goes to the Trash"));
    m_conflict->add(QStringLiteral("Ask Me"), int(Conflict::Ask), QStringLiteral("Nothing is copied until then"));
    m_conflict->add(QStringLiteral("Keep Both"), int(Conflict::Both), QStringLiteral("The older gets its date in the name"));
    m_conflict->setToolTip(QStringLiteral("For all files in this group, this time only."));
    m_conflict->setAccessibleName(QStringLiteral("Changed on Both Sides"));
    m_conflict->hide();
    connect(m_conflict, &QComboBox::currentIndexChanged, this, [this] {
        if (!m_model->compare()) return;
        m_model->compare()->setConflict(Conflict(m_conflict->currentData().toInt()));
        m_model->refresh();
        emit changed();
    });
    widths();
}

void CompareTable::widths()
{
    const QFontMetrics fm(font());
    const int size = fm.horizontalAdvance(QStringLiteral("888.88 MB")) + kSide + 8, date = qMax(fm.horizontalAdvance(day(1797700000)), fm.horizontalAdvance(QStringLiteral("Modified "))) + kSide + 10;
    setColumnWidth(CompareModel::Tick, 40);
    setColumnWidth(CompareModel::Arrow, kPillWide + 26);
    for (const int c : {int(CompareModel::PcSize), int(CompareModel::ServerSize)}) setColumnWidth(c, size);
    for (const int c : {int(CompareModel::PcTime), int(CompareModel::ServerTime)}) setColumnWidth(c, date);
}

void CompareTable::changeEvent(QEvent* e)
{
    QTableView::changeEvent(e);
    if (e->type() == QEvent::FontChange || e->type() == QEvent::StyleChange) widths();
}

void CompareTable::refit()
{
    for (int g = 0; g <= CompareModel::kSame; ++g)
        if (const int r = m_model->rowOfGroup(g); r >= 0) setRowHeight(r, kGroupHigh);
    if (const Compare* c = m_model->compare()) m_conflict->choose(int(c->rules.conflict));
    m_hot = {-1, -1};
    placeBox();
}

void CompareTable::placeBox()
{
    const int row = m_model->rowOfGroup(int(Group::BothSides));
    if (row < 0 || (m_model->compare() && m_model->compare()->rules.newOnly)) {     // (there is nothing to choose)
        m_conflict->hide();
        return;
    }
    const int w = m_conflict->sizeHint().width(), h = kGroupHigh - 7;
    const int right = columnViewportPosition(CompareModel::ServerTime) + columnWidth(CompareModel::ServerTime) - kSide + 2;
    m_conflict->setGeometry(right - w, rowViewportPosition(row) + 3, w, h);
    m_conflict->show();
}

void CompareTable::updateGeometries()
{
    QTableView::updateGeometries();
    if (m_conflict) placeBox();
}

void CompareTable::scrollContentsBy(int dx, int dy)
{
    QTableView::scrollContentsBy(dx, dy);
    if (m_conflict) placeBox();
}

void CompareTable::act(const QModelIndex& i)
{
    const CompareModel::Ref& ref = m_model->at(i.row());
    Compare* c = m_model->compare();
    if (ref.kind == CompareModel::Group && ref.group < CompareModel::kLeft) m_model->tickGroup(ref.group, m_model->stateOf(ref.group) != Qt::Checked);
    else if (ref.kind == CompareModel::Row) {
        if (i.column() == CompareModel::Arrow) c->turn(ref.index);
        else c->setTick(ref.index, !c->does(ref.index));
        m_model->refresh();
    } else return;
    emit changed();
}

void CompareTable::mousePressEvent(QMouseEvent* e)
{
    const QModelIndex i = indexAt(e->position().toPoint());
    if (e->button() == Qt::LeftButton && i.isValid()) {
        const CompareModel::Ref& ref = m_model->at(i.row());
        if (i.column() == CompareModel::Tick || (ref.kind == CompareModel::Row && i.column() == CompareModel::Arrow) || ref.kind == CompareModel::Group) {
            if (ref.kind != CompareModel::Group || i.column() == CompareModel::Tick) act(i);
            return;
        }
    }
    QTableView::mousePressEvent(e);
}

void CompareTable::mouseDoubleClickEvent(QMouseEvent* e)
{
    // Two quick clicks on an arrow are two clicks; on a name they tick it.
    const QModelIndex i = indexAt(e->position().toPoint());
    if (e->button() != Qt::LeftButton || !i.isValid()) return QTableView::mouseDoubleClickEvent(e);
    if (i.column() == CompareModel::Tick || i.column() == CompareModel::Arrow) return mousePressEvent(e);
    if (m_model->at(i.row()).kind == CompareModel::Row) act(i.siblingAtColumn(CompareModel::Tick));
}

void CompareTable::mouseMoveEvent(QMouseEvent* e)
{
    const QModelIndex i = indexAt(e->position().toPoint());
    const QPoint hot = i.isValid() ? QPoint(i.column(), i.row()) : QPoint(-1, -1);
    if (hot != m_hot) {
        m_hot = hot;
        viewport()->update();
        const bool hand = i.isValid() && i.column() == CompareModel::Arrow && m_model->at(i.row()).kind == CompareModel::Row;
        viewport()->setCursor(hand ? Qt::PointingHandCursor : Qt::ArrowCursor);
    }
    QTableView::mouseMoveEvent(e);
}

void CompareTable::leaveEvent(QEvent* e)
{
    m_hot = {-1, -1};
    viewport()->update();
    QTableView::leaveEvent(e);
}

QList<int> CompareTable::chosenRows() const
{
    QList<int> l;
    for (const QModelIndex& i : selectionModel()->selectedRows())
        if (m_model->at(i.row()).kind == CompareModel::Row) l << m_model->at(i.row()).index;
    return l;
}

void CompareTable::keyPressEvent(QKeyEvent* e)
{
    if (e->key() == Qt::Key_Space && e->modifiers() == Qt::NoModifier) {
        const QList<int> l = chosenRows();
        Compare* c = m_model->compare();
        const bool on = std::any_of(l.begin(), l.end(), [c](int i) { return !c->does(i); });
        for (const int i : l) c->setTick(i, on);
        m_model->refresh();
        emit changed();
        return;
    }
    QTableView::keyPressEvent(e);
}

void CompareTable::contextMenuEvent(QContextMenuEvent* e)
{
    QModelIndex i = e->reason() == QContextMenuEvent::Keyboard ? currentIndex() : indexAt(e->pos());
    if (!i.isValid() || m_model->at(i.row()).kind != CompareModel::Row) return;
    if (!selectionModel()->isRowSelected(i.row(), {})) selectRow(i.row());
    Compare* c = m_model->compare();
    const QList<int> l = chosenRows();
    PopMenu m(this);
    const auto entry = [&](const QString& icon, const QString& text, Do d, const QString& tip) {
        const bool can = std::any_of(l.begin(), l.end(), [&](int r) { return core::sync::choices(c->found.plan.rows.at(r), c->rules).contains(d); });
        if (!can) return;                                   // (what's never possible for these files isn't offered)
        QAction* a = m.add(icon, text, [this, c, l, d] {
            for (const int r : l)
                if (core::sync::choices(c->found.plan.rows.at(r), c->rules).contains(d)) c->set(r, d);
            m_model->refresh();
            emit changed();
        }, {}, deletes(d));
        a->setToolTip(tip);
    };
    entry(QStringLiteral("forward"), QStringLiteral("Copy to the Server"), Do::ToServer, QStringLiteral("What it replaces there goes to the Trash first."));
    entry(QStringLiteral("back"), QStringLiteral("Copy to the PC"), Do::ToPc, QStringLiteral("What it replaces here goes to %1 first.").arg(syncrun::pcTrash()));
    entry(QStringLiteral("duplicate"), QStringLiteral("Keep Both"), Do::KeepBoth, QStringLiteral("The older one gets its date in its name."));
    entry(QStringLiteral("trash"), QStringLiteral("Move to Trash on the Server"), Do::TrashServer, QStringLiteral("It was deleted on the PC."));
    entry(QStringLiteral("trash"), QStringLiteral("Move to Trash on the PC"), Do::TrashPc, QStringLiteral("It was deleted on the server."));
    entry(QStringLiteral("minus"), QStringLiteral("Skip"), Do::Skip, QStringLiteral("Nothing happens to it this time."));
    m.addSeparator();
    const core::sync::Row& r = c->found.plan.rows.at(m_model->at(i.row()).index);
    const QString local = c->pcFolder + QLatin1Char('/') + r.path;
    QAction* show = m.add(QStringLiteral("folder"), QStringLiteral("Show in Folder"), [local] { QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(local).absolutePath())); });
    menus::setAvailable(show, r.pc.has_value(), QStringLiteral("It isn't on this PC."));
    m.exec(e->reason() == QContextMenuEvent::Keyboard ? viewport()->mapToGlobal(visualRect(i).center()) : e->globalPos());
}

// ---- The window ----

namespace {
class LegendPill : public QWidget {
public:
    explicit LegendPill(Do d) : m_d(d) { setFixedSize(kPillWide, kPillHigh); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        paintPill(&p, rect(), m_d, true, false);
    }

private:
    Do m_d;
};
}  // namespace

SyncCompare::SyncCompare(SyncFolders* tab, const QStringList& ids, QWidget* parent) : QDialog(parent), m_tab(tab)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName(QStringLiteral("ask"));              // (the ground of the app's small windows)
    for (const QString& id : ids)
        if (const SyncPair* p = tab->pair(id)) {
            Compare c;
            c.id = id;
            c.name = p->name;
            c.server = p->server;
            c.pcFolder = p->pc;
            c.serverFolder = p->serverFolder;
            m_all << c;
        }
    setWindowTitle(m_all.size() == 1 ? QStringLiteral("Compare: %1").arg(m_all.first().name) : QStringLiteral("Compare All"));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 14, 18, 16);
    v->setSpacing(12);

    m_bar = new QTabBar;
    m_bar->setDrawBase(false);
    m_bar->setExpanding(false);
    m_bar->setUsesScrollButtons(true);
    m_bar->setElideMode(Qt::ElideNone);
    for (const Compare& c : std::as_const(m_all)) m_bar->addTab(PopMenu::plain(c.name));
    m_bar->setVisible(m_all.size() > 1);
    v->addWidget(m_bar);

    auto* top = new QHBoxLayout;
    top->setSpacing(10);
    m_head = new ElideLabel;
    m_head->setObjectName(QStringLiteral("muted"));
    auto* showName = new QLabel(QStringLiteral("Show"));
    showName->setObjectName(QStringLiteral("muted"));
    auto* show = new RuleCombo;
    show->add(QStringLiteral("Only Differences"), 0);
    show->add(QStringLiteral("All Files"), 1);
    show->setToolTip(QStringLiteral("All Files lists what's the same on both sides, too."));
    show->setMinimumWidth(190);
    m_show = show;
    showName->setBuddy(show);
    m_refresh = new QPushButton(QStringLiteral("Refresh"));
    m_refresh->setToolTip(QStringLiteral("Looks at both folders again."));
    top->addWidget(m_head, 1);
    top->addWidget(showName);
    top->addWidget(m_show);
    top->addWidget(m_refresh);
    v->addLayout(top);

    m_model = new CompareModel(this);
    m_table = new CompareTable(m_model);
    m_pages = new QStackedWidget;
    auto* wait = new QFrame;
    wait->setObjectName(QStringLiteral("card"));
    auto* w = new QVBoxLayout(wait);
    w->setContentsMargins(40, 20, 40, 20);
    w->setSpacing(10);
    m_title = new QLabel;
    m_title->setAlignment(Qt::AlignCenter);
    m_title->setWordWrap(true);
    m_title->setTextFormat(Qt::PlainText);
    m_title->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_far = new QProgressBar;
    m_far->setRange(0, 1000);
    m_far->setTextVisible(false);
    m_doing = new ElideLabel(Qt::ElideMiddle);
    m_doing->setObjectName(QStringLiteral("muted"));
    m_doing->setAlignment(Qt::AlignCenter);
    w->addStretch(2);
    w->addWidget(m_title);
    w->addWidget(m_far);
    w->addWidget(m_doing);
    w->addStretch(3);
    m_pages->addWidget(wait);
    m_pages->addWidget(m_table);
    v->addWidget(m_pages, 1);

    m_legend = new QWidget;
    auto* l = new QHBoxLayout(m_legend);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(10);
    for (const auto& [d, text] : {std::pair{Do::ToServer, "Copy to the Server"}, std::pair{Do::ToPc, "Copy to the PC"}, std::pair{Do::KeepBoth, "Keep Both"}, std::pair{Do::Skip, "Skip"},
                                  std::pair{Do::Ask, "Needs a Choice"}, std::pair{Do::TrashServer, "Move to Trash"}}) {
        auto* one = new QWidget;
        one->setProperty("does", int(d));
        auto* h = new QHBoxLayout(one);
        h->setContentsMargins(0, 0, 12, 0);
        h->setSpacing(9);
        h->addWidget(new LegendPill(d));
        auto* t = new QLabel(QLatin1String(text));
        t->setObjectName(QStringLiteral("muted"));
        h->addWidget(t);
        l->addWidget(one);
    }
    auto* tip = new ElideLabel;
    tip->setText(QStringLiteral("Click an arrow to change it."));
    tip->setObjectName(QStringLiteral("muted"));
    tip->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    l->addWidget(tip, 1);
    v->addWidget(m_legend);

    auto* line = new QFrame;
    line->setObjectName(QStringLiteral("fileUnder"));
    line->setFixedHeight(1);
    v->addWidget(line);
    auto* foot = new QHBoxLayout;
    foot->setSpacing(10);
    m_totals = new QLabel;
    m_totals->setTextFormat(Qt::RichText);
    m_totals->setWordWrap(true);
    m_sync = new QPushButton;
    m_sync->setObjectName(QStringLiteral("primary"));
    m_cancel = new QPushButton(QStringLiteral("Cancel"));
    foot->addWidget(m_totals, 1);
    foot->addWidget(m_sync);
    foot->addWidget(m_cancel);
    v->addLayout(foot);
    for (QPushButton* b : {m_refresh, m_cancel}) b->setAutoDefault(false);
    m_sync->setAutoDefault(true);
    m_sync->setDefault(true);

    connect(m_cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_refresh, &QPushButton::clicked, this, &SyncCompare::look);
    connect(m_sync, &QPushButton::clicked, this, &SyncCompare::sync);
    connect(m_show, &QComboBox::currentIndexChanged, this, &SyncCompare::showPair);
    connect(m_bar, &QTabBar::tabBarClicked, this, [this] { m_picked = true; });
    connect(m_bar, &QTabBar::currentChanged, this, [this](int i) { m_at = qBound(0, i, int(m_all.size()) - 1); showPair(); });
    connect(m_table, &CompareTable::changed, this, &SyncCompare::showTotals);
    connect(tab, &SyncFolders::stateChanged, this, &SyncCompare::showWork);
    connect(&ReadOnly::all(), &ReadOnly::changed, this, &SyncCompare::showTotals);
    const QSize room = parent ? parent->size() : QSize(1320, 860);
    setMinimumSize(620, 420);
    resize(qMin(1320, room.width() - 40), qMin(960, room.height() - 90));
    showPair();
}

void SyncCompare::look()
{
    for (Compare& c : m_all) {
        c.looking = true;
        QPointer<SyncCompare> self(this);
        const QString id = c.id;
        m_tab->look(id, this, [self, id](const syncrun::Compared& found) { if (self) self->take(id, found); });
    }
    showPair();
}

void SyncCompare::take(const QString& id, const syncrun::Compared& found)
{
    for (int i = 0; i < m_all.size(); ++i) {
        if (m_all.at(i).id != id) continue;
        m_all[i].take(found);
        const Totals t = m_all.at(i).totals();
        m_bar->setTabText(i, PopMenu::plain(m_all.at(i).name) + (t.all + t.ask > 0 ? QLatin1Char(' ') + count(t.all + t.ask) : QString()));
        if (i == m_at) showPair();
    }
    // It opens on the first pair with something to sync, unless another one was clicked meanwhile.
    const auto something = [this](int i) { const Totals t = m_all.at(i).totals(); return !m_all.at(i).looking && m_all.at(i).found.ok && t.all + t.ask > 0; };
    if (!m_picked && !now().looking) {
        if (now().found.ok && !something(m_at))
            for (int i = 0; i < m_all.size() && !m_picked; ++i)
                if (something(i)) m_picked = true, m_bar->setCurrentIndex(i);
        m_picked = m_picked || !now().found.ok || something(m_at);
    }
    showTotals();
}

void SyncCompare::showPair()
{
    if (m_all.isEmpty()) return;
    Compare& c = now();
    const bool list = !c.looking && c.found.ok && (!c.found.plan.rows.isEmpty() || !c.found.plan.left.isEmpty() || (m_show->currentIndex() == 1 && !c.found.plan.same.isEmpty()));
    m_model->show(list ? &c : nullptr, m_show->currentIndex() == 1);
    if (list) m_table->refit();
    m_pages->setCurrentIndex(list ? 1 : 0);
    m_legend->setVisible(list);
    const bool ok = !c.looking && c.found.ok;
    const int same = int(c.found.plan.same.size());
    m_head->setText(ok && same > 0 ? (same == 1 ? QStringLiteral("Nothing has been changed yet. 1 file is the same on both sides.") : QStringLiteral("Nothing has been changed yet. %1 are the same on both sides.").arg(files(same))) : QStringLiteral("Nothing has been changed yet."));
    m_show->setEnabled(ok);
    showWork();
    showTotals();
}

void SyncCompare::showWork()
{
    if (m_all.isEmpty()) return;
    const Compare& c = now();
    const bool any = std::any_of(m_all.begin(), m_all.end(), [](const Compare& x) { return x.looking; });
    m_refresh->setEnabled(!any);
    m_refresh->setToolTip(any ? QStringLiteral("It's looking at the folders now.") : QStringLiteral("Looks at both folders again."));
    if (m_pages->currentIndex() == 1) return;
    const SyncFolders::Now n = m_tab->now(c.id);
    QString title, doing;
    double share = -1;
    if (c.looking) {
        const auto& g = n.progress;
        if (n.phase == SyncFolders::Now::Waiting) title = QStringLiteral("Waiting for the pair before it…");
        else if (n.phase == SyncFolders::Now::Connecting) title = QStringLiteral("Connecting to %1…").arg(c.server);
        else if (g.phase == syncrun::Progress::Checking) {
            title = QStringLiteral("Looking into %1 with the same size and another date…").arg(files(g.allFiles));
            doing = g.path;
            share = g.allBytes > 0 ? double(g.bytes) / double(g.allBytes) : 0;
        } else title = QStringLiteral("Looking at both folders…");
    } else if (!c.found.ok) title = c.found.why;
    else title = c.found.plan.same.isEmpty() ? QStringLiteral("Both folders are empty.") : QStringLiteral("Both folders hold the same files.");
    m_title->setText(title);
    const bool bad = !c.looking && !c.found.ok;
    if (m_title->property("tone").toString() != (bad ? QStringLiteral("err") : QString())) {
        m_title->setProperty("tone", bad ? QStringLiteral("err") : QString());
        m_title->style()->unpolish(m_title);
        m_title->style()->polish(m_title);
    }
    m_doing->setText(doing);
    m_doing->setVisible(share >= 0);
    m_far->setVisible(share >= 0);
    m_far->setValue(share < 0 ? 0 : int(share * 1000));
}

void SyncCompare::showTotals()
{
    if (m_all.isEmpty()) return;
    Totals t;
    bool looking = false, both = false, trash = false, any = false;
    QString locked;                                 // why nothing may be changed on a server
    for (const Compare& c : std::as_const(m_all)) {
        looking = looking || c.looking;
        if (c.looking || !c.found.ok) continue;
        const Totals x = c.totals();
        any = any || !c.found.plan.rows.isEmpty();
        t.toServer += x.toServer;
        t.toPc += x.toPc;
        t.bytesToServer += x.bytesToServer;
        t.bytesToPc += x.bytesToPc;
        t.deleted += x.deleted;
        t.replaced += x.replaced;
        t.ask += x.ask;
        t.all += x.all;
        if (x.all > 0 && c.rules.direction != Direction::ToPc && locked.isEmpty()) locked = ReadOnly::why(c.server);
    }
    const Compare& c = now();
    for (const Do d : c.action) both = both || d == Do::KeepBoth, trash = trash || deletes(d);
    // The legend explains what is in the list; the two that are rare only when they are there.
    for (QWidget* w : m_legend->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly)) {
        if (!w->property("does").isValid()) continue;
        const Do d = Do(w->property("does").toInt());
        const bool shown = d == Do::KeepBoth ? both : d == Do::TrashServer ? trash : d == Do::ToServer ? c.rules.direction != Direction::ToPc : d == Do::ToPc ? c.rules.direction != Direction::ToServer : true;
        w->setVisible(shown);
    }
    const auto tinted = [](const QString& s, const QString& color) { return QStringLiteral("<span style=\"color:%1\">%2</span>").arg(themed(color).name(), s); };
    const QString dot = QStringLiteral(" &nbsp;·&nbsp; ");
    QStringList parts;
    const auto side = [](int n, qint64 bytes, const char* where) { return QStringLiteral("<b>%1</b> to the %2").arg(count(n), QLatin1String(where)) + (n > 0 ? QStringLiteral(", ") + core::fmt::size(bytes) : QString()); };
    parts << side(t.toServer, t.bytesToServer, "server") << side(t.toPc, t.bytesToPc, "PC");
    if (t.ask > 0) parts << tinted(t.ask == 1 ? QStringLiteral("1 needs a choice") : QStringLiteral("%1 need a choice").arg(count(t.ask)), QStringLiteral("warn"));
    parts << (t.deleted > 0 ? tinted(QStringLiteral("%1 deleted").arg(count(t.deleted)), QStringLiteral("err")) : QStringLiteral("0 deleted"));
    m_totals->setText(any ? parts.join(dot) : QString());
    m_sync->setText(t.all == 1 ? QStringLiteral("Sync 1 File…") : t.all > 0 ? QStringLiteral("Sync %1 Files…").arg(count(t.all)) : QStringLiteral("Sync Files…"));
    m_sync->setEnabled(t.all > 0 && !looking && locked.isEmpty());
    m_cancel->setText(any || looking ? QStringLiteral("Cancel") : QStringLiteral("Close"));
    m_sync->setToolTip(looking ? QStringLiteral("Wait until both folders have been looked at.") : !locked.isEmpty() ? locked : t.all == 0 ? (any ? QStringLiteral("Tick what should be copied first.") : QStringLiteral("There is nothing to sync.")) : QStringLiteral("Asks once more, then copies what is ticked."));
    m_model->refresh();
}

void SyncCompare::sync()
{
    Totals t;
    QStringList to;
    for (const Compare& c : std::as_const(m_all)) {
        const Totals x = c.totals();
        t.toServer += x.toServer, t.toPc += x.toPc, t.bytesToServer += x.bytesToServer, t.bytesToPc += x.bytesToPc, t.deleted += x.deleted, t.replaced += x.replaced, t.all += x.all;
        if (x.toServer > 0 && !to.contains(c.server)) to << c.server;
    }
    QStringList parts;
    if (t.toServer > 0) parts << QStringLiteral("%1 copied to %2 (%3)").arg(t.toServer == 1 ? QStringLiteral("1 file is") : QStringLiteral("%1 files are").arg(count(t.toServer)), to.size() == 1 ? to.first() : QStringLiteral("the servers"), core::fmt::size(t.bytesToServer));
    if (t.toPc > 0) parts << QStringLiteral("%1 copied to this PC (%2)").arg(t.toPc == 1 ? QStringLiteral("1 file is") : QStringLiteral("%1 files are").arg(count(t.toPc)), core::fmt::size(t.bytesToPc));
    QString more = parts.join(QStringLiteral(", and "));
    if (!more.isEmpty()) more += QLatin1Char('.');
    if (t.replaced > 0) more += QStringLiteral(" %1 to the Trash first.").arg(t.replaced == 1 ? QStringLiteral("The older one that is replaced goes") : QStringLiteral("The %1 older ones that are replaced go").arg(count(t.replaced)));
    if (t.deleted > 0) {
        if (!more.isEmpty()) more += QStringLiteral("\n\n");
        more += t.deleted == 1 ? QStringLiteral("1 file is moved to the Trash, because it was deleted on the other side.") : QStringLiteral("%1 files are moved to the Trash, because they were deleted on the other side.").arg(count(t.deleted));
    }
    asks::Sure q;
    q.title = windowTitle();
    q.text = t.all == 1 ? QStringLiteral("Sync 1 file?") : QStringLiteral("Sync %1 files?").arg(count(t.all));
    q.more = more;
    q.yes = t.all == 1 ? QStringLiteral("Sync 1 File") : QStringLiteral("Sync %1 Files").arg(count(t.all));
    q.harm = t.deleted > 0;
    if (!asks::sure(this, q)) return;
    for (const Compare& c : std::as_const(m_all))
        if (const auto l = c.choices(); !l.isEmpty()) m_tab->run(c.id, c.found, l);
    accept();
}

void SyncCompare::done(int result)
{
    // Closed while it looks: nobody waits for that any more.
    for (const Compare& c : std::as_const(m_all))
        if (c.looking) m_tab->stop(c.id);
    QDialog::done(result);
}
