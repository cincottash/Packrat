#include "RoomParts.h"

#include "DashParts.h"
#include "FileDialogs.h"
#include "FileIcons.h"
#include "ListTable.h"
#include "PageTable.h"
#include "Settings.h"
#include "core/Format.h"

#include <QApplication>
#include <QClipboard>
#include <QEnterEvent>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QPaintEvent>
#include <QPushButton>
#include <QSaveFile>
#include <QStandardItemModel>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace fmt = core::fmt;

namespace roomparts {

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }

QFont smaller(const QFont& f)
{
    QFont s = f;
    s.setPointSizeF(qMax(8.0, f.pointSizeF() - 0.75));
    return s;
}

void track(QPainter* p, const QRectF& at, const QColor& c)
{
    p->setPen(Qt::NoPen);
    p->setBrush(c);
    p->drawRoundedRect(at, at.height() / 2, at.height() / 2);
}

// Not to be chosen, and small: a heading in the list.
constexpr int kHeading = pagetable::kMoreRole;

class ListCell : public HoverDelegate {
public:
    using HoverDelegate::HoverDelegate;

protected:
    void paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        if (i.siblingAtColumn(0).data(kHeading).toBool()) {
            p->save();
            QFont f = o.font;
            f.setWeight(QFont::DemiBold);
            p->setFont(f);
            p->setPen(o.palette.color(QPalette::Text));
            p->drawText(o.rect.adjusted(9, 0, -10, 0), int(Qt::AlignLeft | Qt::AlignVCenter), i.data().toString());
            p->restore();
            return;
        }
        if (i.column() == 0) return HoverDelegate::paintCell(p, o, i);
        QStyleOptionViewItem opt(o);
        initStyleOption(&opt, i);
        const QColor quiet = o.palette.color(QPalette::PlaceholderText);
        if (i.column() < 3 && !(o.state & QStyle::State_Selected))
            for (const QPalette::ColorGroup g : {QPalette::Active, QPalette::Inactive}) opt.palette.setColor(g, QPalette::Text, quiet);
        o.widget->style()->drawControl(QStyle::CE_ItemViewItem, &opt, p, o.widget);
    }
};

}  // namespace

QString day(const QDate& d, const QDate& today)
{
    const QString format = QLocale::system().dateFormat(QLocale::ShortFormat);
    const bool dayFirst = format.indexOf(QLatin1Char('d')) < format.indexOf(QLatin1Char('M')) && !format.startsWith(QLatin1Char('y'));
    const qint64 ahead = today.daysTo(d);
    const bool year = d.year() != today.year() && !(ahead >= 0 && ahead < 60);
    return QLocale(QLocale::English, QLocale::UnitedStates).toString(d, dayFirst ? (year ? q("d MMMM yyyy") : q("d MMMM")) : (year ? q("MMMM d, yyyy") : q("MMMM d")));
}

QList<ExactList::Group> byDay(QList<core::room::Kept> l, const QDate& today)
{
    std::stable_sort(l.begin(), l.end(), [](const auto& a, const auto& b) { return a.put < b.put; });
    QList<ExactList::Group> r;
    QDate at;
    for (const core::room::Kept& k : std::as_const(l)) {
        if (const QDate d = k.put.toLocalTime().date(); r.isEmpty() || d != at) {
            at = d;
            r << ExactList::Group{q("In the Trash since %1").arg(day(d, today)), {}};
        }
        r.last().rows << ExactList::Row{k.item.originalPath, k.why, k.was.size, k.was.type == 'd' ? k.was.count : 1, k.was.type == 'd'};
    }
    return r;
}

// ---------------------------------------------------------------------------------------------------------------

KindRow::KindRow(const QString& icon, const QString& title) : m_icon(icon)
{
    setText(title);
    setCheckable(true);
    setAutoExclusive(true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void KindRow::show(const QString& under, const QString& size, const QString& state, double share, bool off)
{
    if (under == m_under && size == m_size && state == m_state && qFuzzyCompare(share + 1, m_share + 1) && off == m_off) return;
    m_under = under;
    m_size = size;
    m_state = state;
    m_share = qBound(0.0, share, 1.0);
    m_off = off;
    setAccessibleDescription(QStringList{under, size, state}.join(q(", ")));
    setToolTip(under);
    update();
}

QSize KindRow::sizeHint() const { return {280, fontMetrics().height() + QFontMetrics(smaller(font())).height() + 34}; }

void KindRow::enterEvent(QEnterEvent* e)
{
    QAbstractButton::enterEvent(e);
    update();
}

void KindRow::leaveEvent(QEvent* e)
{
    QAbstractButton::leaveEvent(e);
    update();
}

// The arrow keys choose the next one, as in a list.
void KindRow::keyPressEvent(QKeyEvent* e)
{
    const int step = e->key() == Qt::Key_Down || e->key() == Qt::Key_Right ? 1 : e->key() == Qt::Key_Up || e->key() == Qt::Key_Left ? -1 : 0;
    if (!step || !parentWidget()) return QAbstractButton::keyPressEvent(e);
    QList<KindRow*> all;
    for (QObject* o : parentWidget()->children())
        if (auto* r = dynamic_cast<KindRow*>(o)) all << r;
    if (KindRow* r = all.value(all.indexOf(this) + step)) {
        r->setFocus(Qt::TabFocusReason);
        r->click();
    }
}

void KindRow::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor accent = palette().color(QPalette::Highlight), ink = palette().color(QPalette::Active, QPalette::WindowText), quiet = palette().color(QPalette::Active, QPalette::PlaceholderText);
    if (isChecked() || underMouse() || isDown()) {
        QColor ground = isChecked() ? accent : ink;
        ground.setAlphaF(isChecked() ? 0.26f : 0.06f);
        p.setPen(Qt::NoPen);
        p.setBrush(ground);
        p.drawRoundedRect(QRectF(rect()), 7, 7);
    }
    if (hasFocus()) {
        p.setPen(QPen(accent, 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 7, 7);
    }
    const QFont small = smaller(font());
    const QFontMetrics fm(font()), sm(small);
    const int top = 11 + qMax(0, height() - sizeHint().height()) / 2, left = 45, right = width() - 12;
    const QColor words = m_off ? quiet : ink;
    icons::paint(&p, m_icon, QRectF(13, top, 17, 17), isChecked() ? ink : quiet);
    p.setFont(font());
    p.setPen(words);
    const int size = fm.horizontalAdvance(m_size);
    p.drawText(QRect(right - size, top - 1, size, fm.height()), int(Qt::AlignRight | Qt::AlignVCenter), m_size);
    p.drawText(QRect(left, top - 1, right - size - 12 - left, fm.height()), int(Qt::AlignLeft | Qt::AlignVCenter), fm.elidedText(text(), Qt::ElideRight, right - size - 12 - left));
    p.setFont(small);
    p.setPen(quiet);
    const int second = top - 1 + fm.height() + 1, state = sm.horizontalAdvance(m_state);
    p.drawText(QRect(right - state, second, state, sm.height()), int(Qt::AlignRight | Qt::AlignVCenter), m_state);
    p.drawText(QRect(left, second, right - state - 12 - left, sm.height()), int(Qt::AlignLeft | Qt::AlignVCenter), sm.elidedText(m_under, Qt::ElideRight, right - state - 12 - left));
    const QRectF bar(left, second + sm.height() + 6, right - left, 4);
    track(&p, bar, dash::thin(palette(), 0.14));
    if (m_share > 0) track(&p, QRectF(bar.left(), bar.top(), qMax(4.0, bar.width() * m_share), 4), accent);
}

// ---------------------------------------------------------------------------------------------------------------

RoomBar::RoomBar()
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QSize RoomBar::sizeHint() const { return {300, 12 + 7 + QFontMetrics(smaller(font())).height()}; }

void RoomBar::show(const QList<Part>& parts, qint64 all, const QString& none)
{
    m_parts = parts;
    m_none = none;
    m_all = all;
    QStringList said;
    for (const Part& p : parts) said << p.tip;
    setAccessibleName(q("Chosen So Far"));
    setAccessibleDescription(said.isEmpty() ? none : said.join(q(", ")));
    update();
}

QList<QPair<QRectF, RoomBar::Part>> RoomBar::places() const
{
    qint64 sum = 0;
    for (const Part& p : m_parts) sum += p.size;
    const double all = double(qMax(m_all, sum));
    QList<QPair<QRectF, Part>> l;
    if (all <= 0) return l;
    double x = 0;
    for (const Part& p : m_parts) {
        const double w = width() * double(p.size) / all;
        if (p.size > 0) l << qMakePair(QRectF(x, 0, w, 12), p);
        x += w;
    }
    return l;
}

void RoomBar::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF bar(0, 0, width(), 12);
    track(&p, bar, dash::thin(palette(), 0.14));
    const auto l = places();
    const QFont small = smaller(font());
    const QFontMetrics sm(small);
    p.setFont(small);
    QPainterPath round;
    round.addRoundedRect(bar, 6, 6);
    const QColor accent = palette().color(QPalette::Highlight);
    const auto roomFor = [&](int i) {                              // under its piece, as far as the next one's name
        const QRectF& at = l.at(i).first;
        return (i == l.size() - 1 && at.right() < width() - 1 ? width() : at.right() - 8) - at.left();
    };
    const auto fits = [&](int i) { return roomFor(i) >= qMin(46, sm.horizontalAdvance(l.at(i).second.name)); };
    QStringList names;
    bool each = true;
    for (int i = 0; i < l.size(); ++i) {
        names << l.at(i).second.whole;
        each = each && fits(i);
    }
    const double end = l.isEmpty() ? 0 : l.last().first.right();
    // Hardly anything is chosen: no piece has room for its name, so they stand in a row.
    const bool row = !each && end < 120;
    for (int i = 0; i < l.size(); ++i) {
        const QRectF& at = l.at(i).first;
        p.save();
        p.setClipPath(round);
        const QRectF piece = at.adjusted(0, 0, i < l.size() - 1 ? -2 : 0, 0);
        p.fillRect(piece.width() < 1 ? QRectF(at.left(), 0, 1, 12) : piece, accent);
        p.restore();
        if (row || !fits(i)) continue;
        p.setPen(palette().color(QPalette::Active, QPalette::PlaceholderText));
        p.drawText(QRectF(at.left(), 19, roomFor(i), sm.height()), int(Qt::AlignLeft | Qt::AlignVCenter), sm.elidedText(sm.horizontalAdvance(l.at(i).second.whole) <= roomFor(i) ? l.at(i).second.whole : l.at(i).second.name, Qt::ElideRight, int(roomFor(i))));
    }
    if (l.isEmpty()) names << m_none;
    else if (!row) return;
    p.setPen(palette().color(QPalette::Active, QPalette::PlaceholderText));
    p.drawText(QRectF(0, 19, width(), sm.height()), int(Qt::AlignLeft | Qt::AlignVCenter), sm.elidedText(names.join(q(", ")), Qt::ElideRight, width()));
}

bool RoomBar::event(QEvent* e)
{
    if (e->type() != QEvent::ToolTip) return QWidget::event(e);
    auto* h = static_cast<QHelpEvent*>(e);
    QString tip;
    for (const auto& [at, part] : places())
        if (h->pos().x() >= at.left() && h->pos().x() < at.right()) tip = part.tip;
    if (tip.isEmpty()) QToolTip::hideText();
    else QToolTip::showText(h->globalPos(), tip, this);
    return true;
}

// ---------------------------------------------------------------------------------------------------------------

ExactList::ExactList(const Words& w, const QList<Group>& groups, Settings& s, QWidget* parent) : AskDialog(w.title, w.ok, parent, w.harm), m_words(w), m_groups(groups)
{
    say(w.text);
    m_table = pagetable::table(this, {q("File"), q("Folder"), q("Why"), q("Size")}, &m_model);
    m_table->setObjectName(q("roomExact"));
    m_table->setAccessibleName(q("Everything That Will Happen"));
    m_table->setItemDelegate(new ListCell(m_table));
    m_table->verticalHeader()->setDefaultSectionSize(29);
    m_table->setTabKeyNavigation(false);
    m_model->setHeaderData(3, Qt::Horizontal, int(Qt::AlignRight | Qt::AlignVCenter), Qt::TextAlignmentRole);
    int rows = 0;
    QList<int> heads;
    for (const Group& g : groups) {
        qint64 all = 0;
        int files = 0;
        for (const Row& r : g.rows) {
            all += r.size;
            files += r.files;
        }
        auto* head = pagetable::cell(q("%1: %2, %3").arg(g.title, fmt::countOf(files, q("file"), q("files")), fmt::size(all)));
        head->setData(true, kHeading);
        QList<QStandardItem*> line{head, pagetable::cell({}), pagetable::cell({}), pagetable::cell({})};
        for (QStandardItem* i : std::as_const(line)) i->setFlags(Qt::ItemIsEnabled);
        m_model->appendRow(line);
        heads << rows++;
        QString keeps;
        for (const Row& r : g.rows) {
            if (!r.keeps.isEmpty() && r.keeps != keeps) {
                auto* said = pagetable::cell(r.keeps);
                said->setToolTip(r.keeps);
                QList<QStandardItem*> over{said, pagetable::cell({}), pagetable::cell({}), pagetable::cell({})};
                for (QStandardItem* i : std::as_const(over)) i->setFlags(Qt::ItemIsEnabled);
                m_model->appendRow(over);
                heads << rows++;
            }
            keeps = r.keeps;
            auto* name = pagetable::cell(r.path.section(QLatin1Char('/'), -1) + (r.folder ? q("  (folder, %1)").arg(fmt::countOf(r.files, q("file"), q("files"))) : QString()));
            name->setData(r.path, pagetable::kIdRole);
            auto* size = pagetable::cell(fmt::size(r.size), r.size);
            size->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            const QList<QStandardItem*> cells{name, pagetable::cell(r.path.section(QLatin1Char('/'), 0, -2)), pagetable::cell(r.why), size};
            for (QStandardItem* i : cells) i->setToolTip(r.path);
            m_model->appendRow(cells);
            ++rows;
        }
    }
    ListColumns c;
    c.key = q("room_exact");
    c.widths = {250, 430, 130, 86};
    c.least = {0, 110, 90, 0};
    c.fill = 0;
    c.fillMin = 210;
    c.sortColumn = -1;
    c.goFirst = {2};
    m_table->setColumns(c, &s.listStates[c.key], &s.tablesKeepWidths);
    m_table->setSortingEnabled(false);
    for (const int r : std::as_const(heads)) m_table->setSpan(r, 0, 1, 4);
    m_table->installEventFilter(this);
    body()->addWidget(m_table, 1);
    for (const QString& line : w.lines) say(line);
    for (const QString& line : w.warn) say(line)->setProperty("tone", q("warn"));
    auto* save = new QPushButton(q("Save the List…"));
    save->setToolTip(q("Writes every path and size into a text file on this PC."));
    save->setAutoDefault(false);
    foot()->insertWidget(0, save);
    connect(save, &QPushButton::clicked, this, &ExactList::saveList);

    const int row = m_table->verticalHeader()->defaultSectionSize(), room = parent ? parent->window()->height() - 330 - 26 * int(w.lines.size() + w.warn.size()) : 500;
    m_table->setMinimumHeight(qBound(3, qMin(rows, room / row), 14) * row + m_table->horizontalHeader()->sizeHint().height() + 8);
    m_table->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    resize(qMin(1020, parent ? int(parent->window()->width() * 0.92) : 1020), minimumSizeHint().height());
}

QString ExactList::asText() const
{
    QStringList l{m_words.title, m_words.text, QString()};
    for (const Group& g : m_groups) {
        l << g.title;
        QString keeps;
        for (const Row& r : g.rows) {
            if (!r.keeps.isEmpty() && r.keeps != keeps) l << q("  ") + r.keeps;
            keeps = r.keeps;
            l << q("  %1\t%2\t%3").arg(r.path, fmt::size(r.size), r.why);
        }
        l << QString();
    }
    return (l + m_words.lines + m_words.warn).join(QLatin1Char('\n')) + QLatin1Char('\n');
}

void ExactList::saveList()
{
    const QString to = QFileDialog::getSaveFileName(this, q("Save the List"), q(core::room::kPageTitle) + q(".txt"), q("Text Files (*.txt)"), nullptr, filedialogs::options());
    if (to.isEmpty()) return;
    QSaveFile f(to);
    const QByteArray text = asText().toUtf8();
    const bool ok = f.open(QIODevice::WriteOnly) && f.write(text) == text.size() && f.commit();
    setFoot(ok ? q("Saved.") : q("It couldn't be saved: %1").arg(f.errorString()));
}

bool ExactList::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_table && e->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(e)->matches(QKeySequence::Copy)) {
        QStringList l = pagetable::selectedIds(m_table);
        l.removeAll(QString());
        QApplication::clipboard()->setText(l.join(QLatin1Char('\n')));
        return true;
    }
    return AskDialog::eventFilter(o, e);
}

// ---------------------------------------------------------------------------------------------------------------

void showStayed(const QString& title, const QString& about, const QList<QPair<QString, QString>>& stayed, Settings& s, QWidget* parent)
{
    auto* d = new AskDialog(title, q("Close"), parent);
    d->say(about);
    QStandardItemModel* m = nullptr;
    ListTable* t = pagetable::table(d, {q("File"), q("Why")}, &m);
    t->setObjectName(q("roomStayed"));
    t->setAccessibleName(q("What Stayed"));
    t->verticalHeader()->setDefaultSectionSize(29);
    t->setTabKeyNavigation(false);
    for (const auto& [path, why] : stayed) {
        const QList<QStandardItem*> row{pagetable::cell(path.section(QLatin1Char('/'), -1)), pagetable::cell(why)};
        row.at(0)->setData(path, pagetable::kIdRole);
        row.at(0)->setToolTip(path);
        row.at(1)->setToolTip(why);
        m->appendRow(row);
    }
    ListColumns c;
    c.key = q("room_stayed");
    c.widths = {260, 380};
    c.least = {120, 0};
    c.fill = 1;
    c.fillMin = 220;
    t->setColumns(c, &s.listStates[c.key], &s.tablesKeepWidths);
    t->setMinimumHeight(qBound(3, int(stayed.size()), 10) * 29 + t->horizontalHeader()->sizeHint().height() + 8);
    d->body()->addWidget(t, 1);
    d->onlyClose();
    d->resize(qMin(720, parent ? int(parent->window()->width() * 0.92) : 720), d->minimumSizeHint().height());
    d->open();
}

}  // namespace roomparts
