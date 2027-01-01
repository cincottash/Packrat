#include "DockerTabs.h"

#include "DashParts.h"
#include "ReadOnly.h"
#include "CardBoard.h"
#include "DockerDialogs.h"
#include "MenuHelp.h"
#include "Notice.h"
#include "core/Format.h"

#include <QAbstractScrollArea>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScopedValueRollback>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

using namespace pagetable;
using namespace core::docker;

namespace {

const QString kDetails = QStringLiteral("DETAILS");
const QString kArrow = QStringLiteral(" → ");

QString percent(double n) { return QStringLiteral("%1%").arg(n, 0, 'f', n < 9.95 ? 1 : 0); }
QString names(const QStringList& l) { return l.join(QLatin1String(", ")); }
QString numberKey(qint64 n) { return QStringLiteral("%1").arg(n, 20, 10, QLatin1Char('0')); }
QString dateText(const QDateTime& t) { return t.isValid() ? QStringLiteral("%1 ago").arg(span(t.secsTo(QDateTime::currentDateTime()))) : QString(); }

QPushButton* button(const QString& text, const QString& tip = QString(), const char* look = "")
{
    auto* b = new QPushButton(text);
    b->setToolTip(tip);
    b->setObjectName(QLatin1String(look));
    return b;
}
// The blue one, or one like the others.
void setPrimary(QPushButton* b, bool on)
{
    const QString name = on ? QStringLiteral("primary") : QString();
    if (b->objectName() == name) return;
    b->setObjectName(name);
    b->style()->unpolish(b);
    b->style()->polish(b);
    b->updateGeometry();
}
// May it be pressed; why not, as its tooltip.
void may(QWidget* w, const QString& whyNot, const QString& usual = QString())
{
    w->setEnabled(whyNot.isEmpty());
    w->setToolTip(whyNot.isEmpty() ? usual : whyNot);
}
QAction* add(QMenu* menu, const QString& text, const QString& whyNot, std::function<void()> run, const QString& tip = QString())
{
    QAction* a = menu->addAction(text, menu, std::move(run));
    menus::setAvailable(a, whyNot.isEmpty(), whyNot, tip);
    return a;
}
const QString kBusy = QStringLiteral("Something is being done to it already.");
const QString kNoCompose = QStringLiteral("Docker Compose isn't installed on the server.");
const QString kNotRunning = QStringLiteral("It isn't running.");

// The first of the reasons there is: what stands in the way first is said.
QString firstOf(std::initializer_list<QString> reasons)
{
    for (const QString& r : reasons)
        if (!r.isEmpty()) return r;
    return {};
}
QString fileWord(const DockerHost& d) { return d.locked().isEmpty() ? QStringLiteral("Edit File") : QStringLiteral("View File"); }   // (looking is allowed on a server that is read only)

// Why a stack's file can't be used, or nothing if it can.
QString whyNoFile(const Stack& s)
{
    if (s.files.isEmpty()) return QStringLiteral("Docker doesn't say which file it was made from.");
    return s.filesGone ? QStringLiteral("Its file can't be read on the server: %1.").arg(s.file()) : QString();
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// The buttons of the chosen thing

// Two calm rows: every button as high as the others, each row as wide as the card (up to a limit). In a card too narrow for
// them one row with the few that matter most; the menu of More has all of them.
class ButtonRows : public QWidget {
public:
    ButtonRows(const QList<QList<QWidget*>>& rows, const QList<QWidget*>& few) : m_rows(rows), m_few(few)
    {
        for (const QList<QWidget*>& row : m_rows)
            for (QWidget* w : row) {
                w->setParent(this);
                w->setProperty("tight", true);
            }
        QSizePolicy p(QSizePolicy::Preferred, QSizePolicy::Fixed);
        p.setHeightForWidth(true);
        setSizePolicy(p);
    }
    int heightForWidth(int w) const override
    {
        const int n = few(w) ? 1 : int(m_rows.size());
        return n * rowHeight() + (n - 1) * kGap;
    }
    QSize sizeHint() const override
    {
        int w = 0;
        for (const QList<QWidget*>& row : m_rows) w = qMax(w, need(row));
        return QSize(w, heightForWidth(w));
    }
    QSize minimumSizeHint() const override { return QSize(need(m_few), rowHeight()); }

protected:
    void resizeEvent(QResizeEvent*) override { place(); }
    bool event(QEvent* e) override
    {
        if (e->type() == QEvent::LayoutRequest) updateGeometry();
        if (e->type() == QEvent::LayoutRequest || e->type() == QEvent::Show) place();
        return QWidget::event(e);
    }

private:
    static constexpr int kGap = 8, kWidest = 460;
    static int widthOf(const QWidget* w) { return qMax(w->minimumWidth(), w->sizeHint().width()); }
    static int need(const QList<QWidget*>& row)
    {
        int sum = -kGap;
        for (const QWidget* w : row) sum += widthOf(w) + kGap;
        return sum;
    }
    bool few(int w) const { return std::any_of(m_rows.begin(), m_rows.end(), [w](const QList<QWidget*>& row) { return need(row) > w; }); }
    int rowHeight() const
    {
        int h = 0;
        for (const QList<QWidget*>& row : m_rows)
            for (const QWidget* w : row) h = qMax(h, w->sizeHint().height());
        return h;
    }
    void place()
    {
        const bool less = few(width());
        const QList<QList<QWidget*>> rows = less ? QList<QList<QWidget*>>{m_few} : m_rows;
        const int h = rowHeight(), most = qMin(width(), kWidest);
        for (const QList<QWidget*>& row : m_rows)
            for (QWidget* w : row) w->setVisible(!less || m_few.contains(w));
        // As many buttons in each row: they stand under one another, where there is room for that.
        QList<int> columns;
        if (rows.size() > 1 && std::all_of(rows.begin(), rows.end(), [&rows](const QList<QWidget*>& row) { return row.size() == rows.first().size(); })) {
            int sum = -kGap;
            for (qsizetype c = 0; c < rows.first().size(); ++c) {
                int wide = 0;
                for (const QList<QWidget*>& row : rows) wide = qMax(wide, widthOf(row.at(c)));
                columns << wide;
                sum += wide + kGap;
            }
            if (sum > most) columns.clear();
        }
        const auto least = [&columns](const QList<QWidget*>& row, int c) { return columns.isEmpty() ? widthOf(row.at(c)) : columns.at(c); };
        int y = 0;
        for (const QList<QWidget*>& row : rows) {
            int sum = -kGap;
            for (int c = 0; c < row.size(); ++c) sum += least(row, c) + kGap;
            int spare = qMax(0, most - sum), x = 0, left = int(row.size());
            for (int c = 0; c < row.size(); ++c) {
                QWidget* w = row.at(c);
                const int more = spare / left--;                         // (what's left over each time: the last one ends at the edge)
                spare -= more;
                const int wide = qMin(least(row, c) + more, qMax(1, width() - x));
                w->setGeometry(x, y, wide, h);
                x += wide + kGap;
            }
            y += h + kGap;
        }
    }
    QList<QList<QWidget*>> m_rows;
    QList<QWidget*> m_few;
};

// ---------------------------------------------------------------------------------------------------------------
// The chosen thing

// A value: it wraps, can be marked and copied. "/srv/media → /media" goes on in the next line before its arrow where it
// doesn't fit, never in the middle of the path behind it.
class FactValue : public QLabel {
public:
    FactValue()
    {
        setTextFormat(Qt::PlainText);
        setWordWrap(true);
        setAlignment(Qt::AlignLeft | Qt::AlignTop);
        setTextInteractionFlags(Qt::TextSelectableByMouse);
    }
    void setValue(const QString& whole)
    {
        if (whole == m_whole) return;
        m_whole = whole;
        const QString t = arranged(width());
        if (t != text()) setText(t);
    }
    int heightForWidth(int w) const override
    {
        const QString t = arranged(w);
        if (t == text()) return QLabel::heightForWidth(w);
        QLabel other;                          // the same words for that width
        other.setTextFormat(Qt::PlainText);
        other.setWordWrap(true);
        other.setTextInteractionFlags(Qt::TextSelectableByMouse);
        other.setFont(font());
        other.setText(t);
        return other.heightForWidth(w);
    }

protected:
    void resizeEvent(QResizeEvent* e) override
    {
        QLabel::resizeEvent(e);
        const QString t = arranged(width());
        if (t != text()) setText(t);
    }

private:
    QString arranged(int w) const
    {
        if (!m_whole.contains(kArrow)) return m_whole;
        QStringList l = m_whole.split(QLatin1Char('\n'));
        for (QString& line : l)
            if (const qsizetype at = line.indexOf(kArrow); at >= 0 && fontMetrics().horizontalAdvance(line) > w) line.replace(at, kArrow.size(), QStringLiteral("\n→\u00a0"));
        return l.join(QLatin1Char('\n'));
    }
    QString m_whole;
};

FactGrid::FactGrid(QWidget* parent) : QWidget(parent)
{
    auto* g = new QGridLayout(this);
    g->setContentsMargins(0, 0, 0, 0);
    g->setHorizontalSpacing(14);
    g->setVerticalSpacing(7);
    g->setColumnStretch(1, 1);
}

void FactGrid::set(const QList<QPair<QString, QString>>& facts, const QHash<QString, QString>& tones)
{
    // "13.1 MB", "2:39 AM": a number and its unit stay together.
    static const QRegularExpression unit(QStringLiteral("(\\d) (?=(?:B|KB|MB|GB|TB|PB|AM|PM)\\b)")), tooLong(QStringLiteral("[^\\s/]{38,}"));
    auto* g = static_cast<QGridLayout*>(layout());
    QStringList now;
    for (const auto& one : facts) now << one.first;
    bool other = false;
    if (now != m_names) {
        other = true;
        m_names = now;
        m_values.clear();
        while (QLayoutItem* it = g->takeAt(0)) {
            if (it->widget()) {
                it->widget()->hide();
                it->widget()->deleteLater();
            }
            delete it;
        }
        for (int i = 0; i < now.size(); ++i) {
            auto* k = new QLabel(now.at(i));
            k->setObjectName(QStringLiteral("muted"));
            auto* l = new FactValue;
            g->addWidget(k, i, 0, Qt::AlignLeft | Qt::AlignTop);
            g->addWidget(l, i, 1);
            m_values << l;
        }
    }
    for (int i = 0; i < facts.size(); ++i) {
        FactValue* l = m_values.at(i);
        const QString before = l->text();
        QString text = facts.at(i).second;
        text.replace(unit, QStringLiteral("\\1\u00a0"));
        // (a name longer than the card may break; the marks for that would be in a copied text, so only then)
        if (text.contains(tooLong)) text = core::fmt::breakable(text);
        l->setValue(text);
        other = other || l->text() != before;
        const QString tone = tones.value(facts.at(i).first);
        if (l->property("tone").toString() == tone) continue;
        l->setProperty("tone", tone);
        l->style()->unpolish(l);
        l->style()->polish(l);
    }
    // What is around it keeps the heights it has worked out, and a card that is away at the moment isn't told of new ones:
    // back again, it cut lines off.
    if (other)
        for (QWidget* w = this; w && !w->isWindow() && !qobject_cast<QAbstractScrollArea*>(w); w = w->parentWidget()) w->updateGeometry();
}

DetailsCard::DetailsCard(QLabel* title) : m_title(title)
{
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 2, 0, 2);
    outer->setSpacing(0);
    m_nothing = new QLabel;
    m_nothing->setObjectName(QStringLiteral("muted"));
    m_nothing->setWordWrap(true);
    m_nothing->hide();
    outer->addWidget(m_nothing);
    m_all = new QWidget;
    outer->addWidget(m_all);
    auto* v = new QVBoxLayout(m_all);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(12);
    m_above = new QVBoxLayout;
    m_above->setSpacing(12);
    v->addLayout(m_above);
    m_facts = new FactGrid;
    v->addWidget(m_facts);
    m_below = new QVBoxLayout;
    m_below->setSpacing(12);
    v->addLayout(m_below);
}

void DetailsCard::setTitle(const QString& text) { m_title->setText(text.toUpper()); }

void DetailsCard::setNothing(const QString& text)
{
    m_title->setText(kDetails);
    m_nothing->setText(text);
    m_nothing->show();
    m_all->hide();
}

void DetailsCard::setFacts(const QList<QPair<QString, QString>>& facts, const QHash<QString, QString>& tones)
{
    m_nothing->hide();
    m_all->show();
    m_facts->set(facts, tones);
}

// ---------------------------------------------------------------------------------------------------------------
// The containers of a stack

MemberList::MemberList(QWidget* parent) : QWidget(parent)
{
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void MemberList::set(const QList<Member>& members)
{
    if (members == m_members) return;
    const bool more = members.size() != m_members.size();
    m_members = members;
    m_over = -1;
    if (more) updateGeometry();
    update();
}

int MemberList::rowHeight() const { return fontMetrics().height() + 10; }
QSize MemberList::sizeHint() const { return QSize(280, rowHeight() * int(m_members.size())); }
QSize MemberList::minimumSizeHint() const { return QSize(120, sizeHint().height()); }
int MemberList::rowAt(const QPoint& at) const
{
    const int row = rect().contains(at) ? at.y() / rowHeight() : -1;
    return row < m_members.size() ? row : -1;
}

void MemberList::paintEvent(QPaintEvent*)
{
    const themes::Theme* t = themes::now();
    if (!t) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QFontMetrics fm = fontMetrics();
    const int h = rowHeight();
    for (int i = 0; i < m_members.size(); ++i) {
        const Member& m = m_members.at(i);
        const QRect r(0, i * h, width(), h);
        if (i == m_over) {
            QColor back(t->c(QStringLiteral("accent")));
            back.setAlphaF(0.12f);
            p.setPen(Qt::NoPen);
            p.setBrush(back);
            p.drawRoundedRect(r, 6, 6);
        }
        p.setPen(Qt::NoPen);
        p.setBrush(dash::dot(palette(), m.tone == QLatin1String("idle") ? QStringLiteral("muted") : m.tone));
        p.drawEllipse(QPointF(r.left() + 10, r.center().y() + 1), 4, 4);
        // The state is as long as there's room for beside the whole name.
        const int left = r.left() + 22, right = r.right() - 6, name = fm.horizontalAdvance(m.name);
        QString state = m.since.isEmpty() ? m.state : m.state + QStringLiteral(", ") + m.since;
        if (left + name + 14 + fm.horizontalAdvance(state) > right) state = m.state;
        if (left + qMin(name, 90) + 14 + fm.horizontalAdvance(state) > right) state.clear();
        const int stateWide = state.isEmpty() ? 0 : fm.horizontalAdvance(state) + 14;
        p.setPen(QColor(t->c(QStringLiteral("text"))));
        p.drawText(QRect(left, r.top(), right - left - stateWide, h), Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(m.name, Qt::ElideMiddle, right - left - stateWide));
        p.setPen(QColor(t->c(QStringLiteral("muted"))));
        p.drawText(QRect(left, r.top(), right - left, h), Qt::AlignVCenter | Qt::AlignRight, state);
    }
}

void MemberList::mouseMoveEvent(QMouseEvent* e)
{
    const int row = rowAt(e->position().toPoint());
    if (row == m_over) return;
    m_over = row;
    setCursor(row >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    setToolTip(row >= 0 ? QStringLiteral("%1: %2\nShows it under Containers.").arg(m_members.at(row).name, m_members.at(row).since.isEmpty() ? m_members.at(row).state : m_members.at(row).state + QStringLiteral(", ") + m_members.at(row).since) : QString());
    update();
}
void MemberList::mouseReleaseEvent(QMouseEvent* e)
{
    const int row = rowAt(e->position().toPoint());
    if (e->button() == Qt::LeftButton && row >= 0) emit clicked(m_members.at(row).id);
}
void MemberList::leaveEvent(QEvent* e)
{
    m_over = -1;
    update();
    QWidget::leaveEvent(e);
}

// ---------------------------------------------------------------------------------------------------------------
// What every tab does

// What an empty list says, and what to do about it; it stays in the middle of the list by itself.
class EmptyList : public Notice {
public:
    explicit EmptyList(QAbstractItemView* view) : Notice(view->viewport()), m_view(view)
    {
        layout()->setContentsMargins(16, 6, 16, 6);
        view->viewport()->installEventFilter(this);
        hide();
    }
    void place() { setGeometry(m_view->viewport()->rect()); }

protected:
    bool eventFilter(QObject* o, QEvent* e) override
    {
        if (e->type() == QEvent::Resize && o == parent()) place();
        return Notice::eventFilter(o, e);
    }

private:
    QAbstractItemView* m_view;
};

DockerTab::DockerTab(DockerHost& d, Settings& s, QWidget* parent) : QWidget(parent), m_d(d), m_s(s)
{
    for (const auto signal : {&DockerHost::changed, &DockerHost::loadChanged, &DockerHost::sizesChanged, &DockerHost::updatesChecked, &DockerHost::working})
        connect(&d, signal, this, [this] { fill(); });
    connect(&ReadOnly::all(), &ReadOnly::changed, this, [this] { fill(); });
}

void DockerTab::build(const QString& title, const QString& placeholder, const QList<QPair<QString, QString>>& shows, const QStringList& headers,
                      const QList<RowDelegate::Kind>& kinds, ListColumns columns, QByteArray* state)
{
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    m_board = new CardBoard(m_s, columns.key);
    outer->addWidget(m_board);
    connect(m_board, &CardBoard::changed, this, &DockerTab::settingsChanged);
    m_title = title;
    m_choose = QStringLiteral("Choose one in the list: what's known about it is shown here.");
    QVBoxLayout* left = nullptr;
    m_board->add(CardBoard::Left, title, &left);
    auto* top = new QWidget;                                       // as high on every tab, with buttons in it or not
    m_top = new QHBoxLayout(top);
    m_top->setContentsMargins(0, 0, 0, 0);
    m_top->setSpacing(8);
    m_search = new QLineEdit;
    m_search->setPlaceholderText(placeholder);
    m_search->setClearButtonEnabled(true);
    m_search->setMinimumWidth(120);
    m_search->setMaximumWidth(560);
    m_search->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_search->installEventFilter(this);
    m_show = new QComboBox;
    for (const auto& one : shows) m_show->addItem(one.first, one.second);
    m_top->addWidget(m_search, 1000);
    m_top->addWidget(m_show);
    m_top->addStretch(1);
    const QPushButton asHigh(QStringLiteral("New"));
    top->setMinimumHeight(asHigh.sizeHint().height());
    left->addWidget(top);
    m_filter = new RowFilter(this);
    m_table = table(this, headers, &m_model, m_filter);
    m_table->setItemDelegate(new RowDelegate(m_table, m_s, kinds));
    m_table->verticalHeader()->setDefaultSectionSize(RowDelegate::kRowHeight);
    columns.fill = 0;
    m_table->setColumns(columns, state, &m_s.tablesKeepWidths);
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_table, &ListTable::columnsChanged, this, &DockerTab::settingsChanged);
    m_table->setMinimumHeight(170);
    m_empty = new EmptyList(m_table);
    left->addWidget(m_table, 1);
    auto look = [this] {
        const QScopedValueRollback<bool> quiet(m_filling, true);
        m_filter->look(m_search->text().trimmed(), m_show->currentData().toString());
        fill();
    };
    connect(m_search, &QLineEdit::textChanged, this, look);
    connect(m_show, &QComboBox::currentIndexChanged, this, look);
    auto popup = [this](int row, const QPoint& at) {
        if (row < 0) return;
        if (!m_table->selectionModel()->isRowSelected(row, {})) m_table->selectRow(row);   // the right-clicked row becomes the selection
        QMenu* m = menuFor(selectedIds(m_table));
        if (!m) return;
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->popup(at);
    };
    connect(m_table, &QWidget::customContextMenuRequested, this, [this, popup](const QPoint& pos) { popup(m_table->rowAt(pos.y()), m_table->viewport()->mapToGlobal(pos)); });
    const int dots = int(kinds.size()) - 1;
    connect(m_table, &QAbstractItemView::clicked, this, [this, popup, dots](const QModelIndex& i) {
        if (i.column() != dots) return;
        m_table->selectRow(i.row());
        const QRect r = m_table->visualRect(i);
        popup(i.row(), m_table->viewport()->mapToGlobal(QPoint(r.left(), r.bottom())));
    });
    connect(m_table, &QAbstractItemView::doubleClicked, this, [this, dots](const QModelIndex& i) {
        if (i.column() != dots) open(i.siblingAtColumn(0).data(kIdRole).toString());
    });
    connect(m_table->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        if (m_filling) return;
        if (const QString id = chosenId(); !id.isEmpty()) m_picked = id;
        showDetails();
    });
}

bool DockerTab::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_search && (e->type() == QEvent::KeyPress || e->type() == QEvent::ShortcutOverride) && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape && !m_search->text().isEmpty()) {
        e->accept();
        if (e->type() == QEvent::KeyPress) m_search->clear();
        return true;
    }
    return QWidget::eventFilter(o, e);
}

QPushButton* DockerTab::addButton(const QString& text, const QString& tip, std::function<void()> run)
{
    auto* b = new QPushButton(text);
    b->setToolTip(tip);
    m_top->addWidget(b);
    connect(b, &QPushButton::clicked, this, std::move(run));
    return b;
}

DetailsCard* DockerTab::addDetails()
{
    QVBoxLayout* b = nullptr;
    QLabel* title = nullptr;
    m_board->add(CardBoard::Right, kDetails, &b, &title);
    m_details = new DetailsCard(title);
    b->addWidget(m_details);
    return m_details;
}

void DockerTab::put(const QList<QList<QStandardItem*>>& rows, const Empty& none)
{
    const bool wasFilling = std::exchange(m_filling, true);
    // One that was made again (an update) has another id, and is still the one that was looked at.
    const QString id = chosenId();
    QString name;
    for (int r = 0; r < m_model->rowCount() && !id.isEmpty(); ++r)
        if (m_model->item(r, 0)->data(kIdRole).toString() == id) name = m_model->item(r, 0)->text();
    refill(m_table, m_model, rows);
    const bool empty = m_table->model()->rowCount() == 0;
    if (empty) {
        const bool update = m_show->currentData().toString() == QLatin1String("update");
        Empty say = none;
        if (rows.isEmpty() && m_d.host().version.isEmpty()) say = {QString(), m_d.problem().isEmpty() ? QStringLiteral("Asking Docker…") : m_d.problem(), QString()};
        else if (rows.isEmpty()) say = none;
        else if (update && m_d.checking()) say = {QStringLiteral("Asking for Newer Images…"), QString(), QString()};
        else if (update && !m_d.checkedForUpdates()) say = {QStringLiteral("Not Checked Yet"), QStringLiteral("Whether there are newer images is known after a check. Nothing is downloaded or changed by it."), QStringLiteral("Check for Updates"), [this] { emit checkWanted(); }};
        else if (update && !m_d.newer()) say = {m_d.updatesText(), QString(), QStringLiteral("Show All"), [this] { m_show->setCurrentIndex(0); }};
        else say = {QStringLiteral("Nothing Found"), QString(), QStringLiteral("Show All"), [this] {
            m_search->clear();
            m_show->setCurrentIndex(0);
        }};
        m_empty->say(say.title, say.text, say.button.isEmpty() ? QList<Notice::Button>{} : QList<Notice::Button>{{say.button, say.run, QString(), say.on}});
        m_empty->place();
    }
    m_empty->setVisible(empty);
    // (a search that found nothing took the choice away: it is the same one again when its row is back)
    if (!empty && !m_picked.isEmpty() && m_table->selectionModel()->selectedRows().isEmpty()) selectId(m_table, m_picked);
    if (!empty && m_table->selectionModel()->selectedRows().isEmpty()) {
        for (int r = 0; r < m_table->model()->rowCount() && !name.isEmpty(); ++r)
            if (m_table->model()->index(r, 0).data().toString() == name) {
                m_table->selectRow(r);
                break;
            }
        if (m_table->selectionModel()->selectedRows().isEmpty()) m_table->selectRow(0);
    }
    m_filling = wasFilling;
    showDetails();
}

void DockerTab::showDetails()
{
    const QString id = chosenId();
    if (!m_finished) {   // the first rows: every card is there now
        m_finished = true;
        m_board->finish({m_title});
    }
    // The card stays while its list has anything in it, also when nothing of that is found: the list doesn't jump.
    if (m_details) {
        m_board->setCardShown(kDetails, m_model->rowCount() > 0);
        if (id.isEmpty()) m_details->setNothing(m_choose);
    }
    if (!id.isEmpty()) chosenChanged();
}

bool DockerTab::says(const QString& reason) const
{
    if (!m_details || reason.isEmpty()) return false;
    for (const QLabel* l : m_details->findChildren<QLabel*>())
        if (l->property("tone").toString() == QLatin1String("err") && l->isVisible() && l->text().simplified() == reason.simplified()) return true;
    return false;
}

void DockerTab::choose(const QString& id) { selectId(m_table, id); }
QString DockerTab::chosenId() const { return selectedIds(m_table).value(0); }

DockerHost::Done DockerTab::told(const QString& good, const QString& bad)
{
    return [self = QPointer<DockerTab>(this), good, bad](bool ok, const QString& text) {
        if (self) emit self->said(ok ? good : dockerdialogs::notDone(bad, text), !ok);
    };
}

DockerHost::Done DockerTab::toldStarted(const QString& name, const QStringList& ids, const QString& good, const QString& bad)
{
    return [self = QPointer<DockerTab>(this), name, ids, good, bad](bool ok, const QString& text) {
        if (!self) return;
        if (ok && self->fellOver(name, ids)) return;
        self->told(good, bad)(ok, text);
        if (!ok) return;
        QTimer::singleShot(2500, self, [self, name, ids] {
            self->m_d.lookAgain([self, name, ids] {
                if (self) self->fellOver(name, ids);
            });
        });
    };
}

bool DockerTab::fellOver(const QString& name, const QStringList& ids)
{
    const bool one = ids.size() == 1;
    for (const QString& id : ids) {
        const Container* c = m_d.host().container(id);
        if (!c || m_d.allDoing().contains(id)) continue;                 // (gone, or being stopped by now)
        const bool again = c->state == QLatin1String("restarting");
        // In a stack a helper may be done at once, and that is right.
        if (!again && (c->alive() || (!one && !c->failed()))) continue;
        const QString what = again ? QStringLiteral("keeps stopping and starting again.") : QStringLiteral("stopped again right away.");
        emit saidWith(one ? QStringLiteral("%1 started, but %2").arg(name, what) : QStringLiteral("%1 started, but %2 %3").arg(name, c->name, what),
                      QStringLiteral("Show Log"), [self = QPointer<DockerTab>(this), id] { if (self) self->showLogOf(id); });
        return true;
    }
    return false;
}

void DockerTab::sure(const core::ts::Ask& ask, std::function<void()> run, bool gone)
{
    tsdialogs::sure(ask, [run](Tailnet::Done done) {
        done(true, QString());
        run();
    }, this, gone)->open();
}

void DockerTab::resetView()
{
    m_board->cards()->resetView();
    m_table->resetColumns();
    m_show->setCurrentIndex(0);
    m_search->clear();
}
void DockerTab::saveState() { m_table->keepState(); }
void DockerTab::applyLook() { m_table->viewport()->update(); }
void DockerTab::focusSearch() { m_search->setFocus(Qt::ShortcutFocusReason); }

namespace {
// The first cell of a row.
QStandardItem* nameCell(const QString& name, const QString& id, const QString& under, const QList<core::ts::Chip>& labels, const QStringList& state, const QStringList& find)
{
    QStandardItem* c = cell(name);
    QStringList chips, tips{name};
    if (!under.isEmpty()) tips << under;
    for (const core::ts::Chip& one : labels) {
        chips << one.tone + QLatin1Char('|') + one.text;
        tips << one.text;
    }
    c->setData(id, kIdRole);
    c->setData(under, kUnderRole);
    c->setData(chips, kMoreRole);
    c->setData(state, kStateRole);
    c->setData((find + tips).join(QLatin1Char(' ')), kTextRole);
    c->setToolTip(tips.join(QLatin1Char('\n')));
    return c;
}
// since: small under it, "3 weeks".
QStandardItem* stateCell(const QString& text, const QString& since, const QString& tone, const QString& key)
{
    QStandardItem* c = cell(text, key);
    c->setData(tone, kMoreRole);
    c->setData(since, kUnderRole);
    c->setToolTip(since.isEmpty() ? text : text + QStringLiteral(", ") + since);
    return c;
}
// What's being done to it now, in the color of what's under way.
QStandardItem* busyCell(const QString& doing, const QString& key) { return stateCell(doing, QString(), QStringLiteral("accent"), key); }
QStandardItem* tipped(QStandardItem* c)
{
    c->setToolTip(c->text());
    return c;
}
QStandardItem* usedCell(const QStringList& by)
{
    return tipped(by.isEmpty() ? cell(QStringLiteral("Not Used"), QStringLiteral("1")) : cell(names(by), QStringLiteral("0") + names(by).toLower()));
}
QStandardItem* dateCell(const QDateTime& t)
{
    QStandardItem* c = cell(dateText(t), numberKey(t.isValid() ? QDateTime::currentSecsSinceEpoch() - t.toSecsSinceEpoch() : 0));
    if (t.isValid()) c->setToolTip(t.toLocalTime().toString(QStringLiteral("M/d/yyyy h:mm AP")));
    return c;
}
QList<QPair<QString, QString>> usedOrNot(const QString& all)
{
    return {{all, QStringLiteral("all")}, {QStringLiteral("In Use"), QStringLiteral("used")}, {QStringLiteral("Not Used"), QStringLiteral("!used")}};
}
}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Containers

ContainersTab::ContainersTab(DockerHost& d, Settings& s, QWidget* parent) : DockerTab(d, s, parent)
{
    build(QStringLiteral("CONTAINERS"), QStringLiteral("Search by Name, Image, Stack, Port"),
          {{QStringLiteral("All Containers"), QStringLiteral("all")}, {QStringLiteral("Running"), QStringLiteral("running")}, {QStringLiteral("Not Running"), QStringLiteral("!running")},
           {QStringLiteral("Needs Attention"), QStringLiteral("attention")}, {QStringLiteral("Update Available"), QStringLiteral("update")}},
          {QStringLiteral("Container"), QStringLiteral("Status"), QStringLiteral("CPU"), QStringLiteral("Memory"), QStringLiteral("Ports"), QStringLiteral("Stack"), QString()},
          {RowDelegate::Name, RowDelegate::State, RowDelegate::Text, RowDelegate::Text, RowDelegate::Text, RowDelegate::Text, RowDelegate::Menu},
          {.key = QStringLiteral("docker_containers"), .widths = {340, 170, 70, 90, 130, 110, 48}, .fillMin = 220, .minWidth = 44, .least = {0, 0, 0, 0, 70, 70, 44},
           .goFirst = {5, 4, 2, 3}, .longest = {{1, QStringLiteral("●  Ended With Error 1")}}}, &s.dockerContainersTableState);
    m_card = addDetails();
    m_web = button(QStringLiteral("Open Web Page"), QString(), "primary");
    m_startStop = button(QStringLiteral("Resume"), QString(), "primary");
    m_startStop->setMinimumWidth(88);                              // (its words change: the others stay where they are)
    m_restart = button(QStringLiteral("Restart…"));
    m_log = button(QStringLiteral("Log"), QStringLiteral("What its program writes, as it writes it."));
    m_inside = button(QStringLiteral("Console Inside"));
    m_update = button(QStringLiteral("Update…"));
    auto chosen = [this]() -> const Container* { return m_d.host().container(chosenId()); };
    QHBoxLayout holder;                                            // (the button is made for a row of buttons)
    QToolButton* more = menus::moreButton(&holder, [this, chosen] {
        const Container* c = chosen();
        return c ? menuOf(*c) : new QMenu;
    });
    m_card->above()->addWidget(new ButtonRows({{m_web, m_startStop, m_restart}, {m_log, m_inside, m_update, more}}, {m_startStop, m_log, more}));
    connect(m_web, &QPushButton::clicked, this, [this, chosen] {
        if (const Container* c = chosen()) QDesktopServices::openUrl(QUrl(webAddresses(*c, m_d.address()).value(0)));
    });
    connect(m_startStop, &QPushButton::clicked, this, [this, chosen] {
        if (const Container* c = chosen()) run({c->id}, c->state == QLatin1String("paused") ? Do::Resume : c->alive() ? Do::Stop : Do::Start);
    });
    connect(m_restart, &QPushButton::clicked, this, [this, chosen] { if (const Container* c = chosen()) run({c->id}, Do::Restart); });
    connect(m_log, &QPushButton::clicked, this, [this, chosen] { if (const Container* c = chosen()) showLog(*c); });
    connect(m_inside, &QPushButton::clicked, this, [this, chosen] { if (const Container* c = chosen()) emit insideWanted(c->name); });
    connect(m_update, &QPushButton::clicked, this, [this, chosen] { if (const Container* c = chosen()) update(*c); });
    fill();
}

void ContainersTab::fill()
{
    QList<QList<QStandardItem*>> rows;
    for (const Container& c : m_d.host().containers) {
        QStringList state;
        if (c.running()) state << QStringLiteral("running");
        if (c.needsAttention()) state << QStringLiteral("attention");
        if (c.newer != Newer::No) state << QStringLiteral("update");
        const Load load = m_d.load().value(c.id);
        const bool busy = c.running() && m_d.load().contains(c.id);
        const QString doing = m_d.doingHere(c.id), off = c.running() ? QStringLiteral("…") : QStringLiteral("–");
        // Trouble first, then what runs (the longest first), then the others.
        const QString key = c.needsAttention() ? QStringLiteral("0") : (c.running() ? QStringLiteral("1") : QStringLiteral("2")) + numberKey((c.running() ? c.started : c.finished).toSecsSinceEpoch());
        rows << QList<QStandardItem*>{nameCell(c.name, c.id, c.image, chips(c), state, {c.stack, c.service, portsText(c), c.shortId(), stateText(c)}),
                                      doing.isEmpty() ? stateCell(stateWord(c), stateSince(c), stateTone(c), key) : busyCell(doing, key),
                                      cell(busy ? percent(load.cpu) : off, numberKey(busy ? 1 + qint64(load.cpu * 1000) : 0)),
                                      cell(busy ? core::fmt::size(load.memory) : off, numberKey(busy ? 1 + load.memory : 0)),
                                      tipped(cell(portsText(c), numberKey(c.ports.isEmpty() ? 0 : c.ports.first().outside))), tipped(cell(c.stack)), cell(QString(), 0)};
    }
    put(rows, {QStringLiteral("No Containers Yet"), QStringLiteral("A new stack makes the first ones: under Stacks.")});
}

void ContainersTab::chosenChanged()
{
    const Container* c = m_d.host().container(chosenId());
    if (!c) return;
    m_card->setTitle(c->name);
    QList<QPair<QString, QString>> f = facts(*c, m_d.host());
    const QString doing = m_d.doingHere(c->id);
    if (!doing.isEmpty()) f.first().second = doing;        // (how far it is stands at the bottom of the page: a second line here moved all below it)
    f.prepend(qMakePair(QStringLiteral("Name"), c->name));
    // Their rows are there from the start: "…" until the first numbers come, "–" while it's off.
    const bool known = c->running() && m_d.load().contains(c->id);
    const Load l = m_d.load().value(c->id);
    const QString none = c->running() ? QStringLiteral("…") : QStringLiteral("–");
    int at = 2;
    for (const auto& [name, value] : {std::pair{QStringLiteral("CPU"), known ? percent(l.cpu) : none},
                                      {QStringLiteral("Memory"), !known ? none : l.memoryLimit > 0 ? QStringLiteral("%1 of %2").arg(core::fmt::size(l.memory), core::fmt::size(l.memoryLimit)) : core::fmt::size(l.memory)},
                                      {QStringLiteral("Traffic"), known && !l.network.isEmpty() ? l.network : none},
                                      {QStringLiteral("Disk"), known && !l.disk.isEmpty() ? l.disk : none}})
        f.insert(at++, qMakePair(name, value));
    const QString tone = stateTone(*c);
    m_card->setFacts(f, {{QStringLiteral("Status"), !doing.isEmpty() ? QStringLiteral("accent") : tone == QLatin1String("idle") ? QString() : tone},
                         {QStringLiteral("Health"), c->unhealthy() ? QStringLiteral("warn") : QString()}, {QStringLiteral("Why"), QStringLiteral("err")}});
    const QString busy = firstOf({m_d.locked(), doing.isEmpty() ? QString() : kBusy}), off = c->running() ? QString() : kNotRunning;
    const QStringList web = webAddresses(*c, m_d.address());
    may(m_web, !web.isEmpty() ? QString() : c->running() ? QStringLiteral("It offers no web page on a port of the server.") : off, web.value(0));
    const bool paused = c->state == QLatin1String("paused");
    m_startStop->setText(paused ? QStringLiteral("Resume") : c->alive() ? QStringLiteral("Stop…") : QStringLiteral("Start"));
    setPrimary(m_startStop, !c->alive() || paused);
    setPrimary(m_web, !web.isEmpty());
    may(m_startStop, busy);
    may(m_restart, !busy.isEmpty() ? busy : c->alive() ? QString() : off);
    may(m_inside, off, QStringLiteral("A command line inside the container, on the Console page."));
    may(m_update, busy.isEmpty() ? whyNotUpdate(*c, m_d.host()) : busy, QStringLiteral("Downloads the newest image and makes the container again with it."));
}

void ContainersTab::run(const QStringList& ids, Do what)
{
    QList<Container> all;
    for (const QString& id : ids)
        if (const Container* c = m_d.host().container(id)) all << *c;
    if (all.isEmpty()) return;
    static const char* const done[] = {"%1 is started.", "%1 is stopped.", "%1 is restarted.", "%1 is paused.", "%1 is running again."};
    static const char* const bad[] = {"%1 wasn't started.", "%1 wasn't stopped.", "%1 wasn't restarted.", "%1 wasn't paused.", "%1 is still paused."};
    auto go = [this, all, what] {
        for (const Container& c : all) {
            const QString good = QString::fromUtf8(done[int(what)]).arg(c.name), no = QString::fromUtf8(bad[int(what)]).arg(c.name);
            m_d.container(c, what, what == Do::Start || what == Do::Restart ? toldStarted(c.name, {c.id}, good, no) : told(good, no));
        }
    };
    if (what != Do::Stop && what != Do::Restart) return go();
    if (all.size() == 1) return sure(what == Do::Stop ? askStop(all.first(), m_d.host(), m_d.throughTailscale()) : askRestart(all.first(), m_d.host(), m_d.throughTailscale()), go);
    QStringList who;
    QString more;
    for (const Container& c : std::as_const(all)) {
        who << c.name;
        if (m_d.throughTailscale() && c.carriesTailscale()) more = askStop(c, m_d.host(), true).text.section(QLatin1String("\n\n"), 1);
    }
    const QString verb = what == Do::Stop ? QStringLiteral("Stop") : QStringLiteral("Restart");
    sure({QStringLiteral("%1 %2 Containers?").arg(verb).arg(all.size()), names(who) + (more.isEmpty() ? QString() : QStringLiteral("\n\n") + more), verb}, go);
}

void ContainersTab::update(const Container& c)
{
    sure(askUpdate(c, m_d.host(), m_d.throughTailscale()),
         [this, c] { m_d.updateContainer(c, told(QStringLiteral("%1 has the newest image.").arg(c.name), QStringLiteral("%1 wasn't updated.").arg(c.name))); });
}

void ContainersTab::showLog(const Container& c)
{
    (new DockerLog(m_d, c.name, [this, id = c.id](int lines, bool times) { return logCommand(m_d.host().cli, id, lines, times); }, this))->QWidget::show();
}

void ContainersTab::showLogOf(const QString& id)
{
    if (const Container* c = m_d.host().container(id)) showLog(*c);
}

void ContainersTab::open(const QString& id)
{
    if (const Container* c = m_d.host().container(id)) dockerdialogs::details(m_d, *c, this)->open();
}

QMenu* ContainersTab::menuFor(const QStringList& ids)
{
    if (ids.size() == 1) {
        const Container* c = m_d.host().container(ids.first());
        return c ? menuOf(*c) : nullptr;
    }
    auto* m = new QMenu(this);
    m->setToolTipsVisible(true);
    const QString locked = m_d.locked();
    QStringList off, on, all;
    for (const QString& id : ids)
        if (const Container* c = m_d.host().container(id)) {
            (c->alive() ? on : off) << id;
            all << c->name;
        }
    add(m, QStringLiteral("Start"), !locked.isEmpty() ? locked : off.isEmpty() ? QStringLiteral("They're all running already.") : QString(), [this, off] { run(off, Do::Start); });
    add(m, QStringLiteral("Stop…"), !locked.isEmpty() ? locked : on.isEmpty() ? QStringLiteral("None of them is running.") : QString(), [this, on] { run(on, Do::Stop); });
    add(m, QStringLiteral("Restart…"), !locked.isEmpty() ? locked : on.isEmpty() ? QStringLiteral("None of them is running.") : QString(), [this, on] { run(on, Do::Restart); });
    m->addSeparator();
    add(m, QStringLiteral("Copy Names"), QString(), [this, all] {
        QApplication::clipboard()->setText(all.join(QLatin1Char('\n')));
        emit said(QStringLiteral("Copied %1 names.").arg(all.size()), false);
    });
    return m;
}

QMenu* ContainersTab::menuOf(const Container& c)
{
    auto* m = new QMenu(this);
    m->setToolTipsVisible(true);
    const QString busy = firstOf({m_d.locked(), m_d.doing(c.id).isEmpty() ? QString() : kBusy});
    const QString off = c.running() ? QString() : kNotRunning;
    const QStringList web = webAddresses(c, m_d.address());
    if (web.size() > 1) {
        QMenu* w = m->addMenu(QStringLiteral("Open Web Page"));
        for (const QString& one : web) w->addAction(one, m, [one] { QDesktopServices::openUrl(QUrl(one)); });
    } else {
        add(m, QStringLiteral("Open Web Page"), web.isEmpty() ? c.running() ? QStringLiteral("It offers no web page on a port of the server.") : off : QString(),
            [web] { QDesktopServices::openUrl(QUrl(web.value(0))); }, web.value(0));
    }
    m->addSeparator();
    if (!c.alive()) add(m, QStringLiteral("Start"), busy, [this, id = c.id] { run({id}, Do::Start); });
    else add(m, QStringLiteral("Stop…"), busy, [this, id = c.id] { run({id}, Do::Stop); });
    add(m, QStringLiteral("Restart…"), !busy.isEmpty() ? busy : c.alive() ? QString() : off, [this, id = c.id] { run({id}, Do::Restart); });
    if (c.state == QLatin1String("paused")) add(m, QStringLiteral("Resume"), busy, [this, id = c.id] { run({id}, Do::Resume); });
    else add(m, QStringLiteral("Pause"), !busy.isEmpty() ? busy : off, [this, id = c.id] { run({id}, Do::Pause); }, QStringLiteral("Its programs stand still, and go on where they were."));
    m->addSeparator();
    add(m, QStringLiteral("Log"), QString(), [this, c] { showLog(c); });
    add(m, QStringLiteral("Console Inside"), off, [this, name = c.name] { emit insideWanted(name); }, QStringLiteral("A command line inside the container, on the Console page."));
    add(m, QStringLiteral("All Details"), QString(), [this, id = c.id] { open(id); });
    add(m, QStringLiteral("Copy Name"), QString(), [this, name = c.name] {
        QApplication::clipboard()->setText(name);
        emit said(QStringLiteral("Copied."), false);
    });
    m->addSeparator();
    add(m, QStringLiteral("Update…"), busy.isEmpty() ? whyNotUpdate(c, m_d.host()) : busy, [this, c] { update(c); }, QStringLiteral("Downloads the newest image and makes the container again with it."));
    QMenu* again = m->addMenu(QStringLiteral("Autostart"));
    again->setToolTipsVisible(true);
    for (const Policy& p : policies()) {
        QAction* a = again->addAction(p.text, m, [this, c, p] {
            m_d.setRestart(c, p.key, told(c.stack.isEmpty() ? p.said.arg(c.name) : QStringLiteral("%1 To keep that when the stack makes it again, write restart: %2 in the stack's file.").arg(p.said.arg(c.name), p.key),
                                          QStringLiteral("Autostart of %1 wasn't changed.").arg(c.name)));
        });
        a->setToolTip(p.info);
        a->setCheckable(true);
        a->setChecked(p.key == c.restart);
    }
    menus::setAvailable(again->menuAction(), busy.isEmpty(), busy, QStringLiteral("When Docker starts it automatically."));
    add(m, QStringLiteral("Rename…"), !busy.isEmpty() ? busy : c.stack.isEmpty() ? QString() : QStringLiteral("Its name comes from the stack's file: container_name there."), [this, c] {
        AskDialog* d = dockerdialogs::name({.title = QStringLiteral("Rename %1").arg(c.name), .label = QStringLiteral("New Name"), .start = c.name, .okText = QStringLiteral("Rename"),
                                            .problem = [this](const QString& n) { return m_d.host().container(n) ? QStringLiteral("A container has that name already.") : nameProblem(n); },
                                            .work = [this, c](const QString& n, DockerHost::Done done) {
                                                m_d.rename(c, n, [self = QPointer<ContainersTab>(this), c, n, done](bool ok, const QString& text) {
                                                    if (ok && self) emit self->said(QStringLiteral("%1 is now called %2.").arg(c.name, n), false);
                                                    done(ok, text);
                                                });
                                            }}, this);
        d->open();
    });
    m->addSeparator();
    add(m, QStringLiteral("Remove…"), busy, [this, c] {
        sure(askRemove(c, m_d.host(), m_d.throughTailscale()),
             [this, c] { m_d.removeContainer(c, told(QStringLiteral("%1 is removed.").arg(c.name), QStringLiteral("%1 wasn't removed.").arg(c.name))); }, true);
    });
    return m;
}

// ---------------------------------------------------------------------------------------------------------------
// Stacks

StacksTab::StacksTab(DockerHost& d, Settings& s, QWidget* parent) : DockerTab(d, s, parent)
{
    build(QStringLiteral("STACKS"), QStringLiteral("Search by Name, Folder, Service"),
          {{QStringLiteral("All Stacks"), QStringLiteral("all")}, {QStringLiteral("Running"), QStringLiteral("running")}, {QStringLiteral("Not Running"), QStringLiteral("!running")},
           {QStringLiteral("Needs Attention"), QStringLiteral("attention")}, {QStringLiteral("Update Available"), QStringLiteral("update")}},
          {QStringLiteral("Stack"), QStringLiteral("Status"), QStringLiteral("Services"), QString()}, {RowDelegate::Name, RowDelegate::State, RowDelegate::Text, RowDelegate::Menu},
          {.key = QStringLiteral("docker_stacks"), .widths = {360, 170, 260, 48}, .fillMin = 220, .minWidth = 44, .least = {0, 0, 90, 44}, .goFirst = {2}, .longest = {{1, QStringLiteral("●  Taking Down…")}}}, &s.dockerStacksTableState);
    m_new = addButton(QStringLiteral("New Stack…"), QStringLiteral("Makes a folder and a compose file on the server, and starts what's in it."), [] {});
    m_card = addDetails();
    m_members = new MemberList;
    connect(m_members, &MemberList::clicked, this, &DockerTab::containerWanted);
    m_card->below()->addWidget(m_members);
    m_startStop = button(QStringLiteral("Start"), QString(), "primary");
    m_startStop->setMinimumWidth(88);
    m_restart = button(QStringLiteral("Restart…"));
    m_update = button(QStringLiteral("Update…"));
    m_file = button(QStringLiteral("Edit File"));
    m_log = button(QStringLiteral("Log"));
    auto chosen = [this]() -> const Stack* { return m_d.host().stack(chosenId()); };
    QHBoxLayout holder;
    QToolButton* more = menus::moreButton(&holder, [this, chosen] {
        const Stack* s = chosen();
        return s ? menuFor({s->name}) : new QMenu;
    });
    m_card->above()->addWidget(new ButtonRows({{m_startStop, m_restart, m_update}, {m_file, m_log, more}}, {m_startStop, m_log, more}));
    connect(m_startStop, &QPushButton::clicked, this, [this, chosen] { if (const Stack* s = chosen()) run(*s, s->running ? StackDo::Stop : StackDo::Start); });
    connect(m_restart, &QPushButton::clicked, this, [this, chosen] { if (const Stack* s = chosen()) run(*s, StackDo::Restart); });
    connect(m_update, &QPushButton::clicked, this, [this, chosen] { if (const Stack* s = chosen()) run(*s, StackDo::Update); });
    connect(m_log, &QPushButton::clicked, this, [this, chosen] { if (const Stack* s = chosen()) showLog(*s); });
    connect(m_file, &QPushButton::clicked, this, [this, chosen] { if (const Stack* s = chosen()) emit fileWanted(*s); });
    fill();
}

void StacksTab::fill()
{
    QList<QList<QStandardItem*>> rows;
    for (const Stack& s : m_d.host().stacks) {
        QStringList state;
        if (s.running) state << QStringLiteral("running");
        if (s.needsAttention) state << QStringLiteral("attention");
        if (s.newer != Newer::No) state << QStringLiteral("update");
        QList<core::ts::Chip> labels;
        if (s.needsAttention) labels << core::ts::Chip{QStringLiteral("Needs Attention"), QStringLiteral("warn")};
        if (s.newer != Newer::No) labels << core::ts::Chip{QStringLiteral("Update Available"), QStringLiteral("info")};
        const QString doing = m_d.doingHere(QStringLiteral("stack:") + s.name);
        const QString key = s.needsAttention ? QStringLiteral("0") : s.running ? QStringLiteral("1") : s.down() ? QStringLiteral("3") : QStringLiteral("2");
        QStandardItem* status = doing.isEmpty() ? stateCell(stackText(s, m_d.host()), QString(), stackTone(s, m_d.host()), key) : busyCell(doing, key);
        if (doing.isEmpty() && s.down()) status->setToolTip(QStringLiteral("Only its file is there: Start makes its containers."));
        rows << QList<QStandardItem*>{nameCell(s.name, s.name, s.file().isEmpty() ? s.folder : s.file(), labels, state, s.services), status, tipped(cell(names(s.services))), cell(QString(), 0)};
    }
    const QString why = m_d.host().version.isEmpty() ? QStringLiteral("Connect to Docker first.") : m_d.host().cli.compose.isEmpty() ? kNoCompose : QString();
    put(rows, {QStringLiteral("No Stacks Yet"), QStringLiteral("A stack is a compose file and the containers it describes."), QStringLiteral("New Stack…"), [this] { m_new->click(); }, why.isEmpty() && m_d.locked().isEmpty()});
    may(m_new, firstOf({why, m_d.locked()}), QStringLiteral("Makes a folder and a compose file on the server, and starts what's in it."));
    if (!m_wanted.isEmpty() && m_d.host().stack(m_wanted)) choose(std::exchange(m_wanted, QString()));
}

void StacksTab::chosenChanged()
{
    const Stack* s = m_d.host().stack(chosenId());
    if (!s) return;
    const QString key = QStringLiteral("stack:") + s->name, doing = m_d.doingHere(key);
    m_card->setTitle(s->name);
    const QString tone = stackTone(*s, m_d.host());
    QList<QPair<QString, QString>> f{{QStringLiteral("Name"), s->name}, {QStringLiteral("Status"), doing.isEmpty() ? stackText(*s, m_d.host()) : doing}};
    QStringList why;                                       // of the ones that couldn't start
    for (const Container* c : m_d.host().of(*s))
        if (const QString one = c->alive() || c->error.isEmpty() ? QString() : errorText(c->error, QString(), &m_d.host()); !one.isEmpty() && !why.contains(one)) why << one;
    if (!why.isEmpty() && doing.isEmpty()) f << qMakePair(QStringLiteral("Why"), why.join(QLatin1Char('\n')));
    if (!s->folder.isEmpty()) f << qMakePair(QStringLiteral("Folder"), s->folder);
    QStringList files;
    for (const QString& one : s->files) files << (one.startsWith(s->folder + QLatin1Char('/')) ? one.mid(s->folder.size() + 1) : one);
    f << qMakePair(files.size() > 1 ? QStringLiteral("Files") : QStringLiteral("File"),
                   files.isEmpty() ? QStringLiteral("Not known: another program made it") : s->filesGone ? files.join(QLatin1Char('\n')) + QStringLiteral("\nIt can't be read there") : files.join(QLatin1Char('\n')));
    m_card->setFacts(f, {{QStringLiteral("Status"), !doing.isEmpty() ? QStringLiteral("accent") : tone == QLatin1String("idle") ? QString() : tone}, {f.last().first, s->filesGone ? QStringLiteral("warn") : QString()}, {QStringLiteral("Why"), QStringLiteral("err")}});
    QList<MemberList::Member> members;
    for (const Container* c : m_d.host().of(*s)) {
        const QString now = m_d.doingHere(c->id);
        members << (now.isEmpty() ? MemberList::Member{c->id, c->name, stateWord(*c), stateSince(*c), stateTone(*c)} : MemberList::Member{c->id, c->name, now, QString(), QStringLiteral("accent")});
    }
    m_members->set(members);
    m_members->setVisible(!members.isEmpty());
    const QString busy = doing.isEmpty() ? QString() : kBusy, noFile = whyNoFile(*s);
    const QString look = !busy.isEmpty() ? busy : m_d.host().cli.compose.isEmpty() ? kNoCompose : QString(), no = firstOf({m_d.locked(), look});
    m_startStop->setText(s->running ? QStringLiteral("Stop…") : QStringLiteral("Start"));
    setPrimary(m_startStop, !s->running);
    may(m_startStop, no.isEmpty() && s->down() ? noFile : no, s->running ? QString() : QStringLiteral("Makes and starts everything in its file."));
    may(m_restart, no.isEmpty() && s->down() ? kNotRunning : no);
    may(m_update, no.isEmpty() ? noFile : no, QStringLiteral("Downloads the newest images and makes the containers again that have one."));
    may(m_log, look.isEmpty() && s->down() ? QStringLiteral("It has no containers now.") : look, QStringLiteral("All its containers in one log."));
    m_file->setText(fileWord(m_d));
    may(m_file, noFile, s->file());
}

void StacksTab::start(const Stack& s, Ended ended)
{
    m_d.stack(s, StackDo::Start, [self = QPointer<StacksTab>(this), s, ended](bool ok, const QString& text) {
        const bool shown = ended && ended(ok, text);
        if (!self || (!ok && shown)) return;
        QStringList ids;
        if (const Stack* now = self->m_d.host().stack(s.name))
            for (const Container* c : self->m_d.host().of(*now)) ids << c->id;
        self->toldStarted(s.name, ids, QStringLiteral("%1 is running.").arg(s.name), QStringLiteral("%1 wasn't started.").arg(s.name))(ok, text);
    });
}

void StacksTab::run(const Stack& s, StackDo what)
{
    const bool through = m_d.throughTailscale();
    auto go = [this, s, what](const char* good, const char* bad) {
        return [this, s, what, good, bad] { m_d.stack(s, what, told(QString::fromUtf8(good).arg(s.name), QString::fromUtf8(bad).arg(s.name))); };
    };
    switch (what) {
    case StackDo::Start: return start(s);
    case StackDo::Stop: return sure(askStop(s, m_d.host(), through), go("%1 is stopped.", "%1 wasn't stopped."));
    case StackDo::Restart: return sure(askRestart(s, m_d.host(), through), go("%1 is restarted.", "%1 wasn't restarted."));
    case StackDo::Update: return sure(askUpdate(s, m_d.host(), through), go("%1 has the newest images.", "%1 wasn't updated."));
    case StackDo::TakeDown: return sure(askTakeDown(s, m_d.host(), through), go("%1 is taken down. Start makes it again.", "%1 wasn't taken down."), true);
    }
}

void StacksTab::showLogOf(const QString& id)
{
    if (const Container* c = m_d.host().container(id))
        (new DockerLog(m_d, c->name, [this, id](int lines, bool times) { return logCommand(m_d.host().cli, id, lines, times); }, this))->QWidget::show();
}

void StacksTab::showLog(const Stack& s)
{
    (new DockerLog(m_d, s.name, [this, s](int lines, bool times) { return stackLogCommand(m_d.host().cli, s, lines, times); }, this))->QWidget::show();
}

void StacksTab::open(const QString& id)
{
    if (const Stack* s = m_d.host().stack(id); s && s->hasFile()) emit fileWanted(*s);
}

QMenu* StacksTab::menuFor(const QStringList& ids)
{
    const Stack* one = m_d.host().stack(ids.value(0));
    if (!one) return nullptr;
    const Stack s = *one;
    auto* m = new QMenu(this);
    m->setToolTipsVisible(true);
    if (ids.size() > 1) {
        add(m, QStringLiteral("Copy Names"), QString(), [this, ids] {
            QApplication::clipboard()->setText(ids.join(QLatin1Char('\n')));
            emit said(QStringLiteral("Copied %1 names.").arg(ids.size()), false);
        });
        return m;
    }
    const QString look = !m_d.doing(QStringLiteral("stack:") + s.name).isEmpty() ? kBusy : m_d.host().cli.compose.isEmpty() ? kNoCompose : QString(), busy = firstOf({m_d.locked(), look});
    const QString noFile = whyNoFile(s), down = s.down() ? kNotRunning : QString();
    // (also of a running one: what's new or changed in its file is made)
    add(m, QStringLiteral("Start"), !busy.isEmpty() ? busy : s.down() ? noFile : QString(), [this, s] { start(s); }, QStringLiteral("Starts what's off, and makes what's new or changed in its file."));
    add(m, QStringLiteral("Stop…"), !busy.isEmpty() ? busy : s.running ? QString() : kNotRunning, [this, s] { run(s, StackDo::Stop); });
    add(m, QStringLiteral("Restart…"), !busy.isEmpty() ? busy : down, [this, s] { run(s, StackDo::Restart); });
    m->addSeparator();
    add(m, QStringLiteral("Update…"), !busy.isEmpty() ? busy : noFile, [this, s] { run(s, StackDo::Update); }, QStringLiteral("Downloads the newest images and makes the containers again that have one."));
    m->addSeparator();
    add(m, fileWord(m_d), noFile, [this, s] { emit fileWanted(s); }, s.file());
    add(m, QStringLiteral("Log"), !look.isEmpty() ? look : down, [this, s] { showLog(s); });
    add(m, QStringLiteral("Open Folder in Console"), s.folder.isEmpty() ? noFile : QString(), [this, s] { emit consoleWanted(s.folder); }, s.folder);
    add(m, QStringLiteral("Copy Path"), s.files.isEmpty() ? noFile : QString(), [this, s] {
        QApplication::clipboard()->setText(s.file());
        emit said(QStringLiteral("Copied."), false);
    }, s.file());
    m->addSeparator();
    add(m, QStringLiteral("Take Down…"), !busy.isEmpty() ? busy : s.down() ? QStringLiteral("It has no containers now.") : noFile, [this, s] { run(s, StackDo::TakeDown); },
        QStringLiteral("Stops and removes its containers. Volumes, folders and the file stay."));
    return m;
}

// ---------------------------------------------------------------------------------------------------------------
// Images

ImagesTab::ImagesTab(DockerHost& d, Settings& s, QWidget* parent) : DockerTab(d, s, parent)
{
    build(QStringLiteral("IMAGES"), QStringLiteral("Search by Name, Container"), usedOrNot(QStringLiteral("All Images")), {QStringLiteral("Image"), QStringLiteral("Size"), QStringLiteral("Created"), QStringLiteral("Used By"), QString()},
          {RowDelegate::Name, RowDelegate::Text, RowDelegate::Text, RowDelegate::Text, RowDelegate::Menu},
          {.key = QStringLiteral("docker_images"), .widths = {420, 100, 140, 260, 48}, .fillMin = 240, .minWidth = 44, .least = {0, 0, 0, 90, 44}, .goFirst = {2, 1}}, &s.dockerImagesTableState);
    m_new = addButton(QStringLiteral("Download Image…"), QStringLiteral("From Docker Hub or another registry, by its name."), [this] { download(); });
    fill();
}

void ImagesTab::fill()
{
    QList<QList<QStandardItem*>> rows;
    for (const Image& i : m_d.host().images) {
        const QString doing = m_d.doingHere(QStringLiteral("image:") + i.id), id = i.id.section(QLatin1Char(':'), -1).left(12);
        const QStringList also = i.tags.mid(1);
        rows << QList<QStandardItem*>{nameCell(i.name(), i.id, !doing.isEmpty() ? doing : also.isEmpty() ? id : QStringLiteral("%1  ·  also %2").arg(id, names(also)), {},
                                               i.usedBy.isEmpty() ? QStringList{} : QStringList{QStringLiteral("used")}, i.usedBy + i.tags),
                                      cell(core::fmt::size(i.size), numberKey(i.size)), dateCell(i.created), usedCell(i.usedBy), cell(QString(), 0)};
    }
    put(rows, {QStringLiteral("No Images Yet"), QStringLiteral("A stack downloads the ones it needs when it's started."), QStringLiteral("Download Image…"), [this] { download(); }, m_d.locked().isEmpty()});
    menus::setAvailable(m_new, m_d.locked().isEmpty(), m_d.locked());
}

void ImagesTab::download()
{
    dockerdialogs::name({.title = QStringLiteral("Download an Image"), .label = QStringLiteral("Name"), .example = QStringLiteral("jellyfin/jellyfin:latest"), .okText = QStringLiteral("Download"),
                         .about = QStringLiteral("From Docker Hub, or from another registry with its address before the name."), .problem = imageProblem,
                         .work = [this](const QString& name, DockerHost::Done done) {
                             done(true, QString());                 // how far it is: at the bottom of the page
                             m_d.pull(name, told(QStringLiteral("%1 is downloaded.").arg(name), QStringLiteral("%1 wasn't downloaded.").arg(name)));
                         }}, this)->open();
}

QMenu* ImagesTab::menuFor(const QStringList& ids)
{
    auto* m = new QMenu(this);
    m->setToolTipsVisible(true);
    QList<Image> free;
    QStringList all;
    qint64 bytes = 0;
    for (const QString& id : ids)
        if (const Image* i = m_d.host().image(id)) {
            all << i->name();
            if (i->usedBy.isEmpty()) {
                free << *i;
                bytes += i->size;
            }
        }
    if (all.isEmpty()) return m;
    const Image* first = m_d.host().image(ids.first());
    if (ids.size() == 1)
        add(m, QStringLiteral("Download the Newest"), !m_d.locked().isEmpty() ? m_d.locked() : first->tags.isEmpty() ? QStringLiteral("It has no name any more: a newer one took it.") : QString(), [this, tag = first->tags.value(0)] {
            m_d.pull(tag, told(QStringLiteral("The newest %1 is on the server. A container takes it up with Update.").arg(tag), QStringLiteral("%1 wasn't downloaded.").arg(tag)));
        });
    add(m, all.size() == 1 ? QStringLiteral("Copy Name") : QStringLiteral("Copy Names"), QString(), [this, all] {
        QApplication::clipboard()->setText(all.join(QLatin1Char('\n')));
        emit said(all.size() == 1 ? QStringLiteral("Copied.") : QStringLiteral("Copied %1 names.").arg(all.size()), false);
    });
    m->addSeparator();
    const QString used = !m_d.locked().isEmpty() ? m_d.locked() : ids.size() == 1 ? whyNotRemove(*first) : free.isEmpty() ? QStringLiteral("Containers use all of them.") : QString();
    add(m, QStringLiteral("Remove…"), used, [this, free, bytes] {
        QStringList who;
        for (const Image& i : free) who << i.name();
        auto go = [this, free] {
            for (const Image& i : free) m_d.removeImage(i, told(QStringLiteral("%1 is removed.").arg(i.name()), QStringLiteral("%1 wasn't removed.").arg(i.name())));
        };
        if (free.size() == 1) return sure(askRemove(free.first()), go, true);
        sure({QStringLiteral("Remove %1 Images?").arg(free.size()), QStringLiteral("%1\n\nNo container uses them. Up to %2.").arg(who.join(QLatin1Char('\n')), core::fmt::size(bytes)), QStringLiteral("Remove")}, go, true);
    });
    return m;
}

// ---------------------------------------------------------------------------------------------------------------
// Volumes

VolumesTab::VolumesTab(DockerHost& d, Settings& s, QWidget* parent) : DockerTab(d, s, parent)
{
    build(QStringLiteral("VOLUMES"), QStringLiteral("Search by Name, Container"), usedOrNot(QStringLiteral("All Volumes")), {QStringLiteral("Volume"), QStringLiteral("Size"), QStringLiteral("Created"), QStringLiteral("Used By"), QString()},
          {RowDelegate::Name, RowDelegate::Text, RowDelegate::Text, RowDelegate::Text, RowDelegate::Menu},
          {.key = QStringLiteral("docker_volumes"), .widths = {420, 100, 140, 260, 48}, .fillMin = 240, .minWidth = 44, .least = {0, 0, 0, 90, 44}, .goFirst = {2, 1}}, &s.dockerVolumesTableState);
    m_measure = addButton(QStringLiteral("Measure Sizes"), QStringLiteral("Docker adds up their files. With a lot of them that takes a while."), [this] { m_d.measure(); });
    m_new = addButton(QStringLiteral("New Volume…"), QStringLiteral("An empty one, for a container made manually. A stack makes its own."), [this] { create(); });
    fill();
}

void VolumesTab::create()
{
    dockerdialogs::name({.title = QStringLiteral("New Volume"), .label = QStringLiteral("Name"), .example = QStringLiteral("backup"), .okText = QStringLiteral("Create"),
                         .problem = [this](const QString& n) { return m_d.host().volume(n) ? QStringLiteral("There's a volume with that name already.") : nameProblem(n); },
                         .work = [this](const QString& n, DockerHost::Done done) {
                             m_d.createVolume(n, [self = QPointer<VolumesTab>(this), n, done](bool ok, const QString& text) {
                                 if (ok && self) emit self->said(QStringLiteral("The volume %1 is created.").arg(n), false);
                                 done(ok, text);
                             });
                         }}, this)->open();
}

void VolumesTab::fill()
{
    QList<QList<QStandardItem*>> rows;
    for (const Volume& v : m_d.host().volumes) {
        const QString doing = m_d.doingHere(QStringLiteral("volume:") + v.name), stack = !doing.isEmpty() ? doing : v.stack.isEmpty() ? v.folder : QStringLiteral("Stack %1").arg(v.stack);
        QStandardItem* size = cell(v.size >= 0 ? core::fmt::size(v.size) : m_d.measuring() ? QStringLiteral("…") : QStringLiteral("–"), numberKey(v.size + 1));
        if (v.size < 0) size->setToolTip(QStringLiteral("Measure Sizes adds up its files."));
        rows << QList<QStandardItem*>{nameCell(v.shownName(), v.name, stack, {}, v.usedBy.isEmpty() ? QStringList{} : QStringList{QStringLiteral("used")}, v.usedBy + QStringList{v.name, v.stack}),
                                      size, dateCell(v.created), usedCell(v.usedBy), cell(QString(), 0)};
    }
    put(rows, {QStringLiteral("No Volumes Yet"), QStringLiteral("In a volume a program keeps its data. A stack makes the ones it needs."), QStringLiteral("New Volume…"), [this] { create(); }, m_d.locked().isEmpty()});
    menus::setAvailable(m_new, m_d.locked().isEmpty(), m_d.locked());
    m_measure->setEnabled(!m_d.measuring() && !rows.isEmpty());
    m_measure->setToolTip(m_d.measuring() ? QStringLiteral("Docker is adding up their files. With a lot of them that takes a while.") : rows.isEmpty() ? QStringLiteral("There's nothing to measure.")
                                                                                                                         : QStringLiteral("Docker adds up their files. With a lot of them that takes a while."));
}

QMenu* VolumesTab::menuFor(const QStringList& ids)
{
    const Volume* one = m_d.host().volume(ids.value(0));
    if (!one) return nullptr;
    const Volume v = *one;
    auto* m = new QMenu(this);
    m->setToolTipsVisible(true);
    add(m, ids.size() == 1 ? QStringLiteral("Copy Name") : QStringLiteral("Copy Names"), QString(), [this, ids] {
        QApplication::clipboard()->setText(ids.join(QLatin1Char('\n')));
        emit said(ids.size() == 1 ? QStringLiteral("Copied.") : QStringLiteral("Copied %1 names.").arg(ids.size()), false);
    });
    add(m, QStringLiteral("Copy Folder"), ids.size() > 1 ? QStringLiteral("One at a time.") : v.folder.isEmpty() ? QStringLiteral("Docker doesn't say where it is.") : QString(), [this, v] {
        QApplication::clipboard()->setText(v.folder);
        emit said(QStringLiteral("Copied."), false);
    }, v.folder);
    m->addSeparator();
    // One at a time, on purpose: there is no Trash for them.
    add(m, QStringLiteral("Remove…"), !m_d.locked().isEmpty() ? m_d.locked() : ids.size() > 1 ? QStringLiteral("Volumes are removed one at a time: what's in them is gone for good.") : whyNotRemove(v), [this, v] {
        dockerdialogs::removeVolume(v, [this, v] { m_d.removeVolume(v, told(QStringLiteral("%1 is removed.").arg(v.shownName()), QStringLiteral("%1 wasn't removed.").arg(v.shownName()))); }, this)->open();
    });
    return m;
}

// ---------------------------------------------------------------------------------------------------------------
// Networks

NetworksTab::NetworksTab(DockerHost& d, Settings& s, QWidget* parent) : DockerTab(d, s, parent)
{
    build(QStringLiteral("NETWORKS"), QStringLiteral("Search by Name, Address, Container"), usedOrNot(QStringLiteral("All Networks")), {QStringLiteral("Network"), QStringLiteral("Addresses"), QStringLiteral("Used By"), QString()},
          {RowDelegate::Name, RowDelegate::Text, RowDelegate::Text, RowDelegate::Menu},
          {.key = QStringLiteral("docker_networks"), .widths = {420, 150, 320, 48}, .fillMin = 240, .minWidth = 44, .least = {0, 0, 90, 44}, .goFirst = {1}}, &s.dockerNetworksTableState);
    m_new = addButton(QStringLiteral("New Network…"), QStringLiteral("Containers in the same network reach each other by name."), [this] { create(); });
    fill();
}

void NetworksTab::create()
{
    dockerdialogs::name({.title = QStringLiteral("New Network"), .label = QStringLiteral("Name"), .example = QStringLiteral("proxy"), .okText = QStringLiteral("Create"),
                         .problem = [this](const QString& n) { return m_d.host().network(n) ? QStringLiteral("There's a network with that name already.") : nameProblem(n); },
                         .work = [this](const QString& n, DockerHost::Done done) {
                             m_d.createNetwork(n, [self = QPointer<NetworksTab>(this), n, done](bool ok, const QString& text) {
                                 if (ok && self) emit self->said(QStringLiteral("The network %1 is created.").arg(n), false);
                                 done(ok, text);
                             });
                         }}, this)->open();
}

void NetworksTab::fill()
{
    QList<QList<QStandardItem*>> rows;
    for (const Network& n : m_d.host().networks) {
        QList<core::ts::Chip> labels;
        if (n.builtIn()) labels << core::ts::Chip{QStringLiteral("Docker's Own"), QStringLiteral("idle")};
        if (n.internal) labels << core::ts::Chip{QStringLiteral("No Internet"), QStringLiteral("idle")};
        const QString doing = m_d.doingHere(QStringLiteral("network:") + n.id);
        rows << QList<QStandardItem*>{nameCell(n.name, n.id, doing.isEmpty() ? networkText(n) : doing, labels, n.usedBy.isEmpty() ? QStringList{} : QStringList{QStringLiteral("used")}, n.usedBy + QStringList{n.subnet, n.driver}),
                                      cell(n.subnet.isEmpty() ? QStringLiteral("–") : n.subnet, addressKey(n.subnet.section(QLatin1Char('/'), 0, 0))), usedCell(n.usedBy), cell(QString(), 0)};
    }
    put(rows, {QStringLiteral("No Networks Yet"), QString(), QStringLiteral("New Network…"), [this] { create(); }, m_d.locked().isEmpty()});
    menus::setAvailable(m_new, m_d.locked().isEmpty(), m_d.locked());
}

QMenu* NetworksTab::menuFor(const QStringList& ids)
{
    const Network* one = m_d.host().network(ids.value(0));
    if (!one) return nullptr;
    const Network n = *one;
    auto* m = new QMenu(this);
    m->setToolTipsVisible(true);
    add(m, QStringLiteral("Copy Name"), ids.size() > 1 ? QStringLiteral("One at a time.") : QString(), [this, n] {
        QApplication::clipboard()->setText(n.name);
        emit said(QStringLiteral("Copied."), false);
    });
    m->addSeparator();
    add(m, QStringLiteral("Remove…"), !m_d.locked().isEmpty() ? m_d.locked() : ids.size() > 1 ? QStringLiteral("One at a time.") : whyNotRemove(n), [this, n] {
        sure(askRemove(n), [this, n] { m_d.removeNetwork(n, told(QStringLiteral("%1 is removed.").arg(n.name), QStringLiteral("%1 wasn't removed.").arg(n.name))); }, true);
    });
    return m;
}
