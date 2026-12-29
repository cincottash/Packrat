#include "DockerTabs.h"

#include "DockerDialogs.h"
#include "MenuHelp.h"
#include "WrapRow.h"
#include "core/Format.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

using namespace pagetable;
using namespace core::docker;

namespace {

constexpr int kDetailsFrom = 1080;                // narrower than this the details aren't beside the list

QString percent(double n) { return QStringLiteral("%1%").arg(n, 0, 'f', n < 9.95 ? 1 : 0); }
QString names(const QStringList& l) { return l.join(QLatin1String(", ")); }
QString numberKey(qint64 n) { return QStringLiteral("%1").arg(n, 20, 10, QLatin1Char('0')); }
QString nothing(const DockerHost& d, const QString& none)
{
    return !d.problem().isEmpty() && d.host().version.isEmpty() ? d.problem() : d.host().version.isEmpty() ? QStringLiteral("Asking Docker…") : none;
}
QString dateText(const QDateTime& t) { return t.isValid() ? QStringLiteral("%1 ago").arg(span(t.secsTo(QDateTime::currentDateTime()))) : QString(); }

QPushButton* button(QLayout* row, const QString& text, const QString& tip = QString(), const char* look = "")
{
    auto* b = new QPushButton(text);
    b->setToolTip(tip);
    b->setObjectName(QLatin1String(look));
    row->addWidget(b);
    return b;
}
QToolButton* moreButton(QLayout* row, std::function<QMenu*()> fill)
{
    auto* b = new QToolButton;
    b->setObjectName(QStringLiteral("tool"));
    b->setText(QStringLiteral("More"));
    b->setPopupMode(QToolButton::InstantPopup);
    row->addWidget(b);
    auto* m = new QMenu(b);
    m->setToolTipsVisible(true);
    b->setMenu(m);
    QObject::connect(m, &QMenu::aboutToShow, m, [m, fill] {
        m->clear();
        QMenu* from = fill();
        from->setParent(m);
        for (QAction* a : from->actions()) m->addAction(a);     // (they stay the inner menu's, which goes with this one)
    });
    return b;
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

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// The chosen thing

DetailsCard::DetailsCard(QWidget* parent) : QFrame(parent)
{
    setObjectName(QStringLiteral("card"));
    setFixedWidth(380);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(1, 1, 1, 1);
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    outer->addWidget(scroll);
    auto* inner = new QWidget;
    scroll->setWidget(inner);
    scroll->viewport()->setAutoFillBackground(false);
    inner->setAutoFillBackground(false);
    auto* v = new QVBoxLayout(inner);
    v->setContentsMargins(14, 12, 14, 14);
    v->setSpacing(12);
    m_title = new QLabel;
    m_title->setObjectName(QStringLiteral("cardTitle"));
    m_title->setWordWrap(true);
    v->addWidget(m_title);
    m_above = new QVBoxLayout;
    m_above->setSpacing(12);
    v->addLayout(m_above);
    m_holder = new QWidget;
    m_holder->setLayout(new QVBoxLayout);
    m_holder->layout()->setContentsMargins(0, 0, 0, 0);
    v->addWidget(m_holder);
    m_below = new QVBoxLayout;
    m_below->setSpacing(12);
    v->addLayout(m_below);
    v->addStretch(1);
}

void DetailsCard::setTitle(const QString& text) { m_title->setText(text.toUpper()); }

void DetailsCard::setFacts(const QList<QPair<QString, QString>>& facts, const QHash<QString, QString>& tones)
{
    QStringList now;
    for (const auto& one : facts) now << one.first;
    if (now != m_names) {
        m_names = now;
        m_values.clear();
        while (QLayoutItem* it = m_holder->layout()->takeAt(0)) {
            if (it->widget()) {
                it->widget()->setParent(nullptr);
                it->widget()->deleteLater();
            }
            delete it;
        }
        auto* w = new QWidget;
        auto* f = new QFormLayout(w);
        f->setContentsMargins(0, 0, 0, 0);
        f->setHorizontalSpacing(14);
        f->setVerticalSpacing(7);
        for (const QString& name : std::as_const(now)) {
            auto* k = new QLabel(name);
            k->setObjectName(QStringLiteral("muted"));
            auto* l = new QLabel;
            l->setTextFormat(Qt::PlainText);
            l->setWordWrap(true);
            l->setTextInteractionFlags(Qt::TextSelectableByMouse);
            f->addRow(k, l);
            m_values << l;
        }
        m_holder->layout()->addWidget(w);
    }
    for (int i = 0; i < facts.size(); ++i) {
        QLabel* l = m_values.at(i);
        // (a name longer than the card may break; the marks for that would be in a copied text, so only then)
        static const QRegularExpression tooLong(QStringLiteral("[^\\s/]{38,}"));
        const QString text = facts.at(i).second.contains(tooLong) ? core::fmt::breakable(facts.at(i).second) : facts.at(i).second;
        if (l->text() != text) l->setText(text);
        const QString tone = tones.value(facts.at(i).first);
        if (l->property("tone").toString() == tone) continue;
        l->setProperty("tone", tone);
        l->style()->unpolish(l);
        l->style()->polish(l);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// What every tab does

DockerTab::DockerTab(DockerHost& d, Settings& s, QWidget* parent) : QWidget(parent), m_d(d), m_s(s)
{
    m_outer = new QHBoxLayout(this);
    m_outer->setContentsMargins(0, 0, 0, 0);
    m_outer->setSpacing(12);
    for (const auto signal : {&DockerHost::changed, &DockerHost::loadChanged, &DockerHost::sizesChanged, &DockerHost::working})
        connect(&d, signal, this, [this] { fill(); });
}

void DockerTab::build(const QString& placeholder, const QList<QPair<QString, QString>>& shows, const QStringList& headers,
                      const QList<RowDelegate::Kind>& kinds, ListColumns columns, QByteArray* state)
{
    auto* left = new QVBoxLayout;
    left->setSpacing(10);
    m_outer->addLayout(left, 1);
    m_top = new QHBoxLayout;
    m_search = new QLineEdit;
    m_search->setPlaceholderText(placeholder);
    m_search->setClearButtonEnabled(true);
    m_search->setMinimumWidth(180);
    m_search->setMaximumWidth(560);
    m_search->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_show = new QComboBox;
    for (const auto& one : shows) m_show->addItem(one.first, one.second);
    m_top->addWidget(m_search, 1000);
    m_top->addWidget(m_show);
    m_top->addStretch(1);
    left->addLayout(m_top);
    m_filter = new RowFilter(this);
    m_table = table(this, headers, &m_model, m_filter);
    m_table->setItemDelegate(new RowDelegate(m_table, m_s, kinds));
    m_table->verticalHeader()->setDefaultSectionSize(RowDelegate::kRowHeight);
    columns.fill = 0;
    m_table->setColumns(columns, state, &m_s.tablesKeepWidths);
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_table, &ListTable::columnsChanged, this, &DockerTab::settingsChanged);
    m_empty = new EmptyText(m_table);
    left->addWidget(m_table, 1);
    auto look = [this] {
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
    connect(m_table->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] { showDetails(); });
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
    m_details = new DetailsCard;
    m_outer->addWidget(m_details);
    return m_details;
}

void DockerTab::put(const QList<QList<QStandardItem*>>& rows, const QString& none)
{
    refill(m_table, m_model, rows);
    const bool empty = m_table->model()->rowCount() == 0;
    m_empty->show(rows.isEmpty() ? nothing(m_d, none) : QStringLiteral("Nothing Found"), empty);
    if (!empty && m_table->selectionModel()->selectedRows().isEmpty()) m_table->selectRow(0);
    showDetails();
}

void DockerTab::showDetails()
{
    const QString id = chosenId();
    if (m_details) m_details->setVisible(width() >= kDetailsFrom && !id.isEmpty());
    if (!id.isEmpty()) chosenChanged();
}

void DockerTab::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    if (m_details) m_details->setVisible(width() >= kDetailsFrom && !chosenId().isEmpty());
}

void DockerTab::choose(const QString& id) { selectId(m_table, id); }
QString DockerTab::chosenId() const { return selectedIds(m_table).value(0); }

DockerHost::Done DockerTab::told(const QString& good)
{
    return [self = QPointer<DockerTab>(this), good](bool ok, const QString& text) {
        if (self) emit self->said(ok ? good : text, !ok);
    };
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
QStandardItem* stateCell(const QString& text, const QString& tone, const QString& key)
{
    QStandardItem* c = cell(text, key);
    c->setData(tone, kMoreRole);
    c->setToolTip(text);
    return c;
}
QStandardItem* tipped(QStandardItem* c)
{
    c->setToolTip(c->text());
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
    build(QStringLiteral("Search by name, image, stack, port"),
          {{QStringLiteral("All Containers"), QStringLiteral("all")}, {QStringLiteral("Running"), QStringLiteral("running")}, {QStringLiteral("Not Running"), QStringLiteral("!running")},
           {QStringLiteral("Needs Attention"), QStringLiteral("attention")}, {QStringLiteral("Update Available"), QStringLiteral("update")}},
          {QStringLiteral("Container"), QStringLiteral("Status"), QStringLiteral("CPU"), QStringLiteral("Memory"), QStringLiteral("Ports"), QStringLiteral("Stack"), QString()},
          {RowDelegate::Name, RowDelegate::State, RowDelegate::Text, RowDelegate::Text, RowDelegate::Text, RowDelegate::Text, RowDelegate::Menu},
          {QStringLiteral("docker_containers"), {340, 170, 70, 90, 130, 110, 48}, 0, 220, 44, 0, Qt::AscendingOrder, {0, 110, 0, 0, 70, 70, 44}}, &s.dockerContainersTableState);
    m_card = addDetails();
    auto* row = new WrapRow;
    m_card->above()->addLayout(row);
    m_web = button(row, QStringLiteral("Open Web Page"), QString(), "primary");
    m_startStop = button(row, QString());
    m_restart = button(row, QStringLiteral("Restart"));
    m_log = button(row, QStringLiteral("Log"));
    m_inside = button(row, QStringLiteral("Console Inside"));
    m_update = button(row, QStringLiteral("Update…"));
    auto chosen = [this]() -> const Container* { return m_d.host().container(chosenId()); };
    m_more = moreButton(row, [this, chosen] {
        const Container* c = chosen();
        return c ? menuOf(*c) : new QMenu;
    });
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
        const QString doing = m_d.doing(c.id);
        // Trouble first, then what runs (the longest first), then the others.
        const QString key = c.needsAttention() ? QStringLiteral("0") : (c.running() ? QStringLiteral("1") : QStringLiteral("2")) + numberKey((c.running() ? c.started : c.finished).toSecsSinceEpoch());
        rows << QList<QStandardItem*>{nameCell(c.name, c.id, c.image, chips(c), state, {c.stack, c.service, portsText(c), c.shortId(), stateText(c)}),
                                      doing.isEmpty() ? stateCell(stateText(c), stateTone(c), key) : stateCell(doing, QStringLiteral("warn"), key),
                                      cell(busy ? percent(load.cpu) : QString(), numberKey(busy ? 1 + qint64(load.cpu * 1000) : 0)),
                                      cell(busy ? core::fmt::size(load.memory) : QString(), numberKey(busy ? 1 + load.memory : 0)),
                                      tipped(cell(portsText(c), numberKey(c.ports.isEmpty() ? 0 : c.ports.first().outside))), tipped(cell(c.stack)), cell(QString(), 0)};
    }
    put(rows, QStringLiteral("No Containers Yet\n\nUnder Stacks, New Stack makes the first ones."));
}

void ContainersTab::chosenChanged()
{
    const Container* c = m_d.host().container(chosenId());
    if (!c) return;
    m_card->setTitle(c->name);
    QList<QPair<QString, QString>> f = facts(*c, m_d.host());
    const QString doing = m_d.doing(c->id);
    if (!doing.isEmpty()) f.first().second = doing;
    if (c->running() && m_d.load().contains(c->id)) {
        const Load l = m_d.load().value(c->id);
        f.insert(1, qMakePair(QStringLiteral("CPU"), percent(l.cpu)));
        f.insert(2, qMakePair(QStringLiteral("Memory"), l.memoryLimit > 0 ? QStringLiteral("%1 of %2").arg(core::fmt::size(l.memory), core::fmt::size(l.memoryLimit)) : core::fmt::size(l.memory)));
        if (!l.network.isEmpty()) f.insert(3, qMakePair(QStringLiteral("Network In / Out"), l.network));
        if (!l.disk.isEmpty()) f.insert(l.network.isEmpty() ? 3 : 4, qMakePair(QStringLiteral("Disk Read / Written"), l.disk));
    }
    const QString tone = stateTone(*c);
    m_card->setFacts(f, {{QStringLiteral("Status"), tone == QLatin1String("idle") ? QString() : tone}, {QStringLiteral("Health"), c->health == QLatin1String("unhealthy") ? QStringLiteral("warn") : QString()},
                         {QStringLiteral("Why"), QStringLiteral("err")}});
    const QString busy = doing.isEmpty() ? QString() : kBusy, off = c->running() ? QString() : QStringLiteral("It isn't running.");
    const QStringList web = webAddresses(*c, m_d.address());
    m_web->setVisible(!web.isEmpty());
    m_web->setToolTip(web.value(0));
    m_startStop->setText(c->state == QLatin1String("paused") ? QStringLiteral("Resume") : c->alive() ? QStringLiteral("Stop") : QStringLiteral("Start"));
    may(m_startStop, busy);
    may(m_restart, busy);
    may(m_inside, off, QStringLiteral("A command line inside the container, on the Console page."));
    may(m_update, busy.isEmpty() ? whyNotUpdate(*c, m_d.host()) : busy, QStringLiteral("Downloads the newest image and makes the container again with it."));
}

void ContainersTab::run(const QStringList& ids, Do what)
{
    QList<Container> all;
    for (const QString& id : ids)
        if (const Container* c = m_d.host().container(id)) all << *c;
    if (all.isEmpty()) return;
    static const char* const done[] = {"started", "stopped", "restarted", "paused", "going on"};
    auto go = [this, all, what] {
        for (const Container& c : all)
            m_d.container(c, what, told(QStringLiteral("%1 is %2.").arg(c.name, QLatin1String(done[int(what)]))));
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
    sure(askUpdate(c, m_d.host(), m_d.throughTailscale()), [this, c] { m_d.updateContainer(c, told(QStringLiteral("%1 has the newest image.").arg(c.name))); });
}

void ContainersTab::showLog(const Container& c)
{
    (new DockerLog(m_d, c.name, [this, id = c.id](int lines, bool times) { return logCommand(m_d.host().cli, id, lines, times); }, this))->QWidget::show();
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
    QStringList off, on, all;
    for (const QString& id : ids)
        if (const Container* c = m_d.host().container(id)) {
            (c->alive() ? on : off) << id;
            all << c->name;
        }
    add(m, QStringLiteral("Start"), off.isEmpty() ? QStringLiteral("They're all running already.") : QString(), [this, off] { run(off, Do::Start); });
    add(m, QStringLiteral("Stop…"), on.isEmpty() ? QStringLiteral("None of them is running.") : QString(), [this, on] { run(on, Do::Stop); });
    add(m, QStringLiteral("Restart…"), on.isEmpty() ? QStringLiteral("None of them is running.") : QString(), [this, on] { run(on, Do::Restart); });
    m->addSeparator();
    add(m, QStringLiteral("Copy Names"), QString(), [all] { QApplication::clipboard()->setText(all.join(QLatin1Char('\n'))); });
    return m;
}

QMenu* ContainersTab::menuOf(const Container& c)
{
    auto* m = new QMenu(this);
    m->setToolTipsVisible(true);
    const QString busy = m_d.doing(c.id).isEmpty() ? QString() : kBusy;
    const QString off = c.running() ? QString() : QStringLiteral("It isn't running.");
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
    add(m, QStringLiteral("Copy Name"), QString(), [name = c.name] { QApplication::clipboard()->setText(name); });
    m->addSeparator();
    add(m, QStringLiteral("Update…"), busy.isEmpty() ? whyNotUpdate(c, m_d.host()) : busy, [this, c] { update(c); });
    QMenu* again = m->addMenu(QStringLiteral("Starts Again"));
    again->setToolTipsVisible(true);
    for (const Policy& p : policies()) {
        QAction* a = again->addAction(p.text, m, [this, c, p] {
            m_d.setRestart(c, p.key, told(c.stack.isEmpty() ? QStringLiteral("%1 starts again: %2.").arg(c.name, p.text)
                                                            : QStringLiteral("%1 starts again: %2. To keep that when the stack makes it again, write restart: %3 in the stack's file.").arg(c.name, p.text, p.key)));
        });
        a->setToolTip(p.info);
        a->setCheckable(true);
        a->setChecked(p.key == c.restart);
    }
    menus::setAvailable(again->menuAction(), busy.isEmpty(), busy, QStringLiteral("When does Docker start it by itself?"));
    add(m, QStringLiteral("Rename…"), !busy.isEmpty() ? busy : c.stack.isEmpty() ? QString() : QStringLiteral("Its name comes from the stack's file: container_name there."), [this, c] {
        AskDialog* d = tsdialogs::line(QStringLiteral("Rename %1").arg(c.name), QStringLiteral("Name"), c.name, QStringLiteral("Rename"), [this, c](const QString& n) {
            return m_d.host().container(n) ? QStringLiteral("A container has that name already.") : nameProblem(n);
        }, [this, c](const QString& n, Tailnet::Done done) { m_d.rename(c, n, done); }, this);
        d->setBusyText(QStringLiteral("Asking Docker…"));
        if (auto* e = d->findChild<QLineEdit*>()) {
            e->setText(c.name);
            e->selectAll();
        }
        connect(d, &AskDialog::worked, this, [this, c] { emit said(QStringLiteral("%1 has its new name.").arg(c.name), false); });
        d->open();
    });
    m->addSeparator();
    add(m, QStringLiteral("Remove…"), busy, [this, c] {
        sure(askRemove(c, m_d.host(), m_d.throughTailscale()), [this, c] { m_d.removeContainer(c, told(QStringLiteral("%1 is removed.").arg(c.name))); }, true);
    });
    return m;
}

// ---------------------------------------------------------------------------------------------------------------
// Stacks

StacksTab::StacksTab(DockerHost& d, Settings& s, QWidget* parent) : DockerTab(d, s, parent)
{
    build(QStringLiteral("Search by name, folder, service"),
          {{QStringLiteral("All Stacks"), QStringLiteral("all")}, {QStringLiteral("Running"), QStringLiteral("running")}, {QStringLiteral("Not Running"), QStringLiteral("!running")},
           {QStringLiteral("Needs Attention"), QStringLiteral("attention")}, {QStringLiteral("Update Available"), QStringLiteral("update")}},
          {QStringLiteral("Stack"), QStringLiteral("Status"), QStringLiteral("Services"), QString()}, {RowDelegate::Name, RowDelegate::State, RowDelegate::Text, RowDelegate::Menu},
          {QStringLiteral("docker_stacks"), {360, 170, 260, 48}, 0, 220, 44, 0, Qt::AscendingOrder, {0, 110, 90, 44}}, &s.dockerStacksTableState);
    m_new = addButton(QStringLiteral("New Stack…"), QStringLiteral("Makes a folder and a compose file on the server, and starts what's in it."), [] {});
    m_card = addDetails();
    m_members = new QLabel;
    m_members->setWordWrap(true);
    m_members->setTextFormat(Qt::RichText);
    connect(m_members, &QLabel::linkActivated, this, &DockerTab::containerWanted);
    m_card->below()->addWidget(m_members);
    auto* row = new WrapRow;
    m_card->above()->addLayout(row);
    m_startStop = button(row, QString());
    m_restart = button(row, QStringLiteral("Restart"));
    m_update = button(row, QStringLiteral("Update…"));
    m_file = button(row, QStringLiteral("Edit File"));
    m_log = button(row, QStringLiteral("Log"));
    auto chosen = [this]() -> const Stack* { return m_d.host().stack(chosenId()); };
    m_more = moreButton(row, [this, chosen] {
        const Stack* s = chosen();
        return s ? menuFor({s->name}) : new QMenu;
    });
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
        const QString doing = m_d.doing(QStringLiteral("stack:") + s.name);
        const QString tone = s.needsAttention ? QStringLiteral("warn") : s.running && s.running == s.total ? QStringLiteral("ok") : s.running ? QStringLiteral("warn") : QStringLiteral("idle");
        const QString key = s.needsAttention ? QStringLiteral("0") : s.running ? QStringLiteral("1") : s.down() ? QStringLiteral("3") : QStringLiteral("2");
        rows << QList<QStandardItem*>{nameCell(s.name, s.name, s.file().isEmpty() ? s.folder : s.file(), labels, state, s.services),
                                      doing.isEmpty() ? stateCell(stackText(s), tone, key) : stateCell(doing, QStringLiteral("warn"), key), tipped(cell(names(s.services))), cell(QString(), 0)};
    }
    put(rows, QStringLiteral("No Stacks Yet\n\nA stack is a compose file and the containers it describes."));
    const QString why = m_d.host().version.isEmpty() ? QStringLiteral("Connect to Docker first.") : m_d.host().cli.compose.isEmpty() ? QStringLiteral("Docker Compose isn't installed on the server.") : QString();
    may(m_new, why, QStringLiteral("Makes a folder and a compose file on the server, and starts what's in it."));
}

void StacksTab::chosenChanged()
{
    const Stack* s = m_d.host().stack(chosenId());
    if (!s) return;
    const QString doing = m_d.doing(QStringLiteral("stack:") + s->name);
    m_card->setTitle(s->name);
    QList<QPair<QString, QString>> f{{QStringLiteral("Status"), doing.isEmpty() ? stackText(*s) : doing}};
    if (!s->folder.isEmpty()) f << qMakePair(QStringLiteral("Folder"), s->folder);
    QStringList files;
    for (const QString& one : s->files) files << (one.startsWith(s->folder + QLatin1Char('/')) ? one.mid(s->folder.size() + 1) : one);
    if (!files.isEmpty()) f << qMakePair(files.size() > 1 ? QStringLiteral("Files") : QStringLiteral("File"), files.join(QLatin1Char('\n')));
    m_card->setFacts(f);
    QString list;
    const themes::Theme& t = themes::forChoice(m_s.theme);
    for (const Container* c : m_d.host().of(*s)) {
        const QString tone = stateTone(*c);
        list += QStringLiteral("<tr><td style='color:%1'>●&nbsp;</td><td><a href='%2' style='color:%3; text-decoration:none'>%4</a>&nbsp;&nbsp;</td><td style='color:%5'>%6</td></tr>")
                    .arg(t.c(tone == QLatin1String("idle") ? QStringLiteral("muted") : tone), c->id, t.c(QStringLiteral("text")), c->name.toHtmlEscaped(), t.c(QStringLiteral("muted")), stateText(*c).toHtmlEscaped());
    }
    const QString html = list.isEmpty() ? QString() : QStringLiteral("<table cellspacing='0' cellpadding='2'>%1</table>").arg(list);
    if (m_members->text() != html) m_members->setText(html);
    m_members->setVisible(!html.isEmpty());
    const QString busy = doing.isEmpty() ? QString() : kBusy, noCompose = m_d.host().cli.compose.isEmpty() ? QStringLiteral("Docker Compose isn't installed on the server.") : QString();
    const QString no = busy.isEmpty() ? noCompose : busy, noFile = s->files.isEmpty() ? QStringLiteral("Docker doesn't say which file it was made from.") : QString();
    m_startStop->setText(s->running ? QStringLiteral("Stop") : QStringLiteral("Start"));
    m_startStop->setObjectName(s->running ? QString() : QStringLiteral("primary"));
    m_startStop->style()->unpolish(m_startStop);
    m_startStop->style()->polish(m_startStop);
    may(m_startStop, no, s->running ? QString() : QStringLiteral("Makes and starts everything in its file."));
    may(m_restart, no.isEmpty() && s->down() ? QStringLiteral("It isn't running.") : no);
    may(m_update, no.isEmpty() ? noFile : no, QStringLiteral("Downloads the newest images and makes the containers again that have one."));
    may(m_log, no.isEmpty() && s->down() ? QStringLiteral("It has no containers now.") : no, QStringLiteral("All its containers in one log."));
    may(m_file, noFile, s->file());
}

void StacksTab::start(const Stack& s) { m_d.stack(s, StackDo::Start, told(QStringLiteral("%1 is running.").arg(s.name))); }

void StacksTab::run(const Stack& s, StackDo what)
{
    const bool through = m_d.throughTailscale();
    switch (what) {
    case StackDo::Start: return start(s);
    case StackDo::Stop: return sure(askStop(s, m_d.host(), through), [this, s] { m_d.stack(s, StackDo::Stop, told(QStringLiteral("%1 is stopped.").arg(s.name))); });
    case StackDo::Restart: return sure(askRestart(s, m_d.host(), through), [this, s] { m_d.stack(s, StackDo::Restart, told(QStringLiteral("%1 is restarted.").arg(s.name))); });
    case StackDo::Update: return sure(askUpdate(s, m_d.host(), through), [this, s] { m_d.stack(s, StackDo::Update, told(QStringLiteral("%1 has the newest images.").arg(s.name))); });
    case StackDo::TakeDown: return sure(askTakeDown(s, m_d.host(), through), [this, s] { m_d.stack(s, StackDo::TakeDown, told(QStringLiteral("%1 is taken down. Start makes it again.").arg(s.name))); }, true);
    }
}

void StacksTab::showLog(const Stack& s)
{
    (new DockerLog(m_d, s.name, [this, s](int lines, bool times) { return stackLogCommand(m_d.host().cli, s, lines, times); }, this))->QWidget::show();
}

void StacksTab::open(const QString& id)
{
    if (const Stack* s = m_d.host().stack(id); s && !s->files.isEmpty()) emit fileWanted(*s);
}

QMenu* StacksTab::menuFor(const QStringList& ids)
{
    const Stack* one = m_d.host().stack(ids.value(0));
    if (!one) return nullptr;
    const Stack s = *one;
    auto* m = new QMenu(this);
    m->setToolTipsVisible(true);
    if (ids.size() > 1) {
        add(m, QStringLiteral("Copy Names"), QString(), [ids] { QApplication::clipboard()->setText(ids.join(QLatin1Char('\n'))); });
        return m;
    }
    const QString busy = m_d.doing(QStringLiteral("stack:") + s.name).isEmpty() ? m_d.host().cli.compose.isEmpty() ? QStringLiteral("Docker Compose isn't installed on the server.") : QString() : kBusy;
    const QString noFile = s.files.isEmpty() ? QStringLiteral("Docker doesn't say which file it was made from.") : QString();
    const QString down = s.down() ? QStringLiteral("It isn't running.") : QString();
    // (also of a running one: what's new or changed in its file is made)
    add(m, QStringLiteral("Start"), busy, [this, s] { start(s); }, QStringLiteral("Starts what's off, and makes what's new or changed in its file."));
    add(m, QStringLiteral("Stop…"), !busy.isEmpty() ? busy : s.running ? QString() : QStringLiteral("It isn't running."), [this, s] { run(s, StackDo::Stop); });
    add(m, QStringLiteral("Restart…"), !busy.isEmpty() ? busy : down, [this, s] { run(s, StackDo::Restart); });
    m->addSeparator();
    add(m, QStringLiteral("Update…"), !busy.isEmpty() ? busy : noFile, [this, s] { run(s, StackDo::Update); });
    m->addSeparator();
    add(m, QStringLiteral("Edit File"), noFile, [this, s] { emit fileWanted(s); }, s.file());
    add(m, QStringLiteral("Log"), !busy.isEmpty() ? busy : down, [this, s] { showLog(s); });
    add(m, QStringLiteral("Open Folder in Console"), s.folder.isEmpty() ? noFile : QString(), [this, s] { emit consoleWanted(s.folder); }, s.folder);
    add(m, QStringLiteral("Copy Path"), noFile, [s] { QApplication::clipboard()->setText(s.file()); }, s.file());
    m->addSeparator();
    add(m, QStringLiteral("Take Down…"), !busy.isEmpty() ? busy : s.down() ? QStringLiteral("It has no containers now.") : noFile, [this, s] { run(s, StackDo::TakeDown); },
        QStringLiteral("Stops and removes its containers. Volumes, folders and the file stay."));
    return m;
}

// ---------------------------------------------------------------------------------------------------------------
// Images

ImagesTab::ImagesTab(DockerHost& d, Settings& s, QWidget* parent) : DockerTab(d, s, parent)
{
    build(QStringLiteral("Search by name, container"), usedOrNot(QStringLiteral("All Images")), {QStringLiteral("Image"), QStringLiteral("Size"), QStringLiteral("Made"), QStringLiteral("Used By"), QString()},
          {RowDelegate::Name, RowDelegate::Text, RowDelegate::Text, RowDelegate::Text, RowDelegate::Menu},
          {QStringLiteral("docker_images"), {420, 100, 140, 260, 48}, 0, 240, 44, 0, Qt::AscendingOrder, {0, 0, 0, 90, 44}}, &s.dockerImagesTableState);
    addButton(QStringLiteral("Download Image…"), QStringLiteral("From Docker Hub or another registry, by its name."), [this] { download(); });
    fill();
}

void ImagesTab::fill()
{
    QList<QList<QStandardItem*>> rows;
    for (const Image& i : m_d.host().images) {
        const QString doing = m_d.doing(QStringLiteral("image:") + i.id);
        QStringList also = i.tags.mid(1);
        rows << QList<QStandardItem*>{nameCell(i.name(), i.id, !doing.isEmpty() ? doing : also.isEmpty() ? i.id.section(QLatin1Char(':'), -1).left(12) : QStringLiteral("also %1").arg(names(also)), {},
                                               i.usedBy.isEmpty() ? QStringList{} : QStringList{QStringLiteral("used")}, i.usedBy + i.tags),
                                      cell(core::fmt::size(i.size), numberKey(i.size)), cell(dateText(i.created), numberKey(i.created.isValid() ? QDateTime::currentSecsSinceEpoch() - i.created.toSecsSinceEpoch() : 0)),
                                      tipped(cell(names(i.usedBy))), cell(QString(), 0)};
    }
    put(rows, QStringLiteral("No Images Yet"));
}

void ImagesTab::download()
{
    AskDialog* d = tsdialogs::line(QStringLiteral("Download an Image"), QStringLiteral("Name"), QStringLiteral("jellyfin/jellyfin:latest"), QStringLiteral("Download"), imageProblem,
                                   [this](const QString& name, Tailnet::Done done) {
                                       done(true, QString());                 // how far it is: at the bottom of the page
                                       m_d.pull(name, told(QStringLiteral("%1 is downloaded.").arg(name)));
                                   }, this);
    d->open();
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
        add(m, QStringLiteral("Download the Newest"), first->tags.isEmpty() ? QStringLiteral("It has no name any more: a newer one took it.") : QString(), [this, tag = first->tags.value(0)] {
            m_d.pull(tag, told(QStringLiteral("%1 is up to date here. A container takes it up with Update.").arg(tag)));
        });
    add(m, all.size() == 1 ? QStringLiteral("Copy Name") : QStringLiteral("Copy Names"), QString(), [all] { QApplication::clipboard()->setText(all.join(QLatin1Char('\n'))); });
    m->addSeparator();
    const QString used = ids.size() == 1 ? whyNotRemove(*first) : free.isEmpty() ? QStringLiteral("Containers use all of them.") : QString();
    add(m, QStringLiteral("Remove…"), used, [this, free, bytes] {
        QStringList who;
        for (const Image& i : free) who << i.name();
        auto go = [this, free] {
            for (const Image& i : free) m_d.removeImage(i, told(QStringLiteral("%1 is removed.").arg(i.name())));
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
    build(QStringLiteral("Search by name, container"), usedOrNot(QStringLiteral("All Volumes")), {QStringLiteral("Volume"), QStringLiteral("Size"), QStringLiteral("Made"), QStringLiteral("Used By"), QString()},
          {RowDelegate::Name, RowDelegate::Text, RowDelegate::Text, RowDelegate::Text, RowDelegate::Menu},
          {QStringLiteral("docker_volumes"), {420, 100, 140, 260, 48}, 0, 240, 44, 0, Qt::AscendingOrder, {0, 0, 0, 90, 44}}, &s.dockerVolumesTableState);
    m_measure = addButton(QStringLiteral("Measure Sizes"), QString(), [this] { m_d.measure(); });
    addButton(QStringLiteral("New Volume…"), QStringLiteral("An empty one, for a container made by hand. A stack makes its own."), [this] {
        AskDialog* d = tsdialogs::line(QStringLiteral("New Volume"), QStringLiteral("Name"), QStringLiteral("backup"), QStringLiteral("Create"), [this](const QString& n) {
            return m_d.host().volume(n) ? QStringLiteral("There's one with that name already.") : nameProblem(n);
        }, [this](const QString& n, Tailnet::Done done) { m_d.createVolume(n, done); }, this);
        d->setBusyText(QStringLiteral("Asking Docker…"));
        connect(d, &AskDialog::worked, this, [this] { emit said(QStringLiteral("The volume is made."), false); });
        d->open();
    });
    fill();
}

void VolumesTab::fill()
{
    QList<QList<QStandardItem*>> rows;
    for (const Volume& v : m_d.host().volumes) {
        const QString stack = v.stack.isEmpty() ? v.folder : QStringLiteral("Stack %1").arg(v.stack);
        rows << QList<QStandardItem*>{nameCell(v.shownName(), v.name, stack, {}, v.usedBy.isEmpty() ? QStringList{} : QStringList{QStringLiteral("used")}, v.usedBy + QStringList{v.name, v.stack}),
                                      cell(v.size >= 0 ? core::fmt::size(v.size) : QString(), numberKey(v.size + 1)),
                                      cell(dateText(v.created), numberKey(v.created.isValid() ? QDateTime::currentSecsSinceEpoch() - v.created.toSecsSinceEpoch() : 0)), tipped(cell(names(v.usedBy))), cell(QString(), 0)};
    }
    put(rows, QStringLiteral("No Volumes Yet"));
    m_measure->setText(m_d.measuring() ? QStringLiteral("Measuring…") : QStringLiteral("Measure Sizes"));
    may(m_measure, m_d.measuring() ? QStringLiteral("Docker adds up their files. With a lot of them that takes a while.") : QString(), QStringLiteral("Docker adds up their files. With a lot of them that takes a while."));
}

QMenu* VolumesTab::menuFor(const QStringList& ids)
{
    const Volume* one = m_d.host().volume(ids.value(0));
    if (!one) return nullptr;
    const Volume v = *one;
    auto* m = new QMenu(this);
    m->setToolTipsVisible(true);
    add(m, ids.size() == 1 ? QStringLiteral("Copy Name") : QStringLiteral("Copy Names"), QString(), [ids] { QApplication::clipboard()->setText(ids.join(QLatin1Char('\n'))); });
    add(m, QStringLiteral("Copy Folder"), ids.size() > 1 ? QStringLiteral("One at a time.") : v.folder.isEmpty() ? QStringLiteral("Docker doesn't say where it is.") : QString(), [v] { QApplication::clipboard()->setText(v.folder); }, v.folder);
    m->addSeparator();
    // One at a time, on purpose: there is no Trash for them.
    add(m, QStringLiteral("Remove…"), ids.size() > 1 ? QStringLiteral("Volumes are removed one at a time: what's in them is gone for good.") : whyNotRemove(v), [this, v] {
        dockerdialogs::removeVolume(v, [this, v] { m_d.removeVolume(v, told(QStringLiteral("%1 is removed.").arg(v.shownName()))); }, this)->open();
    });
    return m;
}

// ---------------------------------------------------------------------------------------------------------------
// Networks

NetworksTab::NetworksTab(DockerHost& d, Settings& s, QWidget* parent) : DockerTab(d, s, parent)
{
    build(QStringLiteral("Search by name, address, container"), usedOrNot(QStringLiteral("All Networks")), {QStringLiteral("Network"), QStringLiteral("Addresses"), QStringLiteral("Used By"), QString()},
          {RowDelegate::Name, RowDelegate::Text, RowDelegate::Text, RowDelegate::Menu},
          {QStringLiteral("docker_networks"), {420, 150, 320, 48}, 0, 240, 44, 0, Qt::AscendingOrder, {0, 0, 90, 44}}, &s.dockerNetworksTableState);
    addButton(QStringLiteral("New Network…"), QStringLiteral("Containers in the same network reach each other by name."), [this] {
        AskDialog* d = tsdialogs::line(QStringLiteral("New Network"), QStringLiteral("Name"), QStringLiteral("proxy"), QStringLiteral("Create"), [this](const QString& n) {
            return m_d.host().network(n) ? QStringLiteral("There's one with that name already.") : nameProblem(n);
        }, [this](const QString& n, Tailnet::Done done) { m_d.createNetwork(n, done); }, this);
        d->setBusyText(QStringLiteral("Asking Docker…"));
        connect(d, &AskDialog::worked, this, [this] { emit said(QStringLiteral("The network is made."), false); });
        d->open();
    });
    fill();
}

void NetworksTab::fill()
{
    QList<QList<QStandardItem*>> rows;
    for (const Network& n : m_d.host().networks) {
        QList<core::ts::Chip> labels;
        if (n.builtIn()) labels << core::ts::Chip{QStringLiteral("Docker's Own"), QStringLiteral("idle")};
        if (n.internal) labels << core::ts::Chip{QStringLiteral("No Internet"), QStringLiteral("idle")};
        rows << QList<QStandardItem*>{nameCell(n.name, n.id, n.stack.isEmpty() ? n.driver : QStringLiteral("Stack %1").arg(n.stack), labels, n.usedBy.isEmpty() ? QStringList{} : QStringList{QStringLiteral("used")}, n.usedBy + QStringList{n.subnet, n.driver}),
                                      cell(n.subnet, addressKey(n.subnet.section(QLatin1Char('/'), 0, 0))), tipped(cell(names(n.usedBy))), cell(QString(), 0)};
    }
    put(rows, QStringLiteral("No Networks Yet"));
}

QMenu* NetworksTab::menuFor(const QStringList& ids)
{
    const Network* one = m_d.host().network(ids.value(0));
    if (!one) return nullptr;
    const Network n = *one;
    auto* m = new QMenu(this);
    m->setToolTipsVisible(true);
    add(m, QStringLiteral("Copy Name"), ids.size() > 1 ? QStringLiteral("One at a time.") : QString(), [n] { QApplication::clipboard()->setText(n.name); });
    m->addSeparator();
    add(m, QStringLiteral("Remove…"), ids.size() > 1 ? QStringLiteral("One at a time.") : whyNotRemove(n), [this, n] {
        sure(askRemove(n), [this, n] { m_d.removeNetwork(n, told(QStringLiteral("%1 is removed.").arg(n.name))); }, true);
    });
    return m;
}
