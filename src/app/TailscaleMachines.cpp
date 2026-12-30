#include "TailscaleTabs.h"

#include "CardBoard.h"
#include "FilesChrome.h"
#include "ReadOnly.h"

#include "FileDialogs.h"
#include "MenuHelp.h"
#include "NetworkPage.h"
#include "RowList.h"
#include "RunTool.h"
#include "TailscaleDialogs.h"
#include "core/Format.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

using namespace pagetable;
using core::ts::Machine;

namespace {

enum Column { Name, Address, Version, Status, More, ColumnCount };
const QString kDetails = QStringLiteral("DETAILS");

// "1.106.6" after "1.94.2"
QString versionKey(const QString& v)
{
    QString key;
    for (const QString& n : v.split(QLatin1Char('.'))) key += n.rightJustified(6, QLatin1Char('0')) + QLatin1Char('.');
    return key;
}

}  // namespace

MachinesTab::MachinesTab(Tailnet& net, Settings& s, QWidget* parent) : TailTab(net, s, QString(), {Tailnet::Machines}, parent)
{
    m_cards = board(QStringLiteral("tailscale_machines"));
    QVBoxLayout* left = nullptr;
    m_cards->add(CardBoard::Left, QStringLiteral("MACHINES"), &left);

    auto* top = new QHBoxLayout;
    m_search = new QLineEdit;
    m_search->setPlaceholderText(QStringLiteral("Search by Name, Address, System"));
    m_search->setClearButtonEnabled(true);
    m_search->setMinimumWidth(220);
    m_search->setMaximumWidth(560);
    m_search->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_show = new QComboBox;
    m_show->addItem(QStringLiteral("All Machines"), QStringLiteral("all"));
    m_show->addItem(QStringLiteral("Connected"), QStringLiteral("online"));
    m_show->addItem(QStringLiteral("Not Connected"), QStringLiteral("!online"));
    m_show->addItem(QStringLiteral("Needs Attention"), QStringLiteral("attention"));
    m_show->setItemData(3, QStringLiteral("A sign-in that ended or ends soon, an update, an approval or routes that wait for you."), Qt::ToolTipRole);
    top->addWidget(m_search, 1000);
    top->addWidget(m_show);
    top->addStretch(1);
    left->addLayout(top);

    auto* filter = new RowFilter(this);
    m_table = table(this, {QStringLiteral("Machine"), QStringLiteral("Address"), QStringLiteral("System"), QStringLiteral("Status"), QString()}, &m_model, filter);
    m_table->setItemDelegate(new RowDelegate(m_table, s, {RowDelegate::Name, RowDelegate::Text, RowDelegate::TwoLines, RowDelegate::State, RowDelegate::Menu}));
    m_table->verticalHeader()->setDefaultSectionSize(RowDelegate::kRowHeight);
    m_table->setColumns({QStringLiteral("tailscale_machines"), {380, 140, 150, 150, 48}, Name, 240, 44, Name, Qt::AscendingOrder, {0, 0, 90, 0, 44}, {Version, Address}},
                        &s.tailscaleMachinesTableState, &s.tablesKeepWidths);
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    keep(m_table);
    m_table->setMinimumHeight(170);
    m_empty = new EmptyText(m_table);
    left->addWidget(m_table, 1);
    auto look = [this, filter] {
        filter->look(m_search->text().trimmed(), m_show->currentData().toString());
        fill();
    };
    connect(m_search, &QLineEdit::textChanged, this, look);
    connect(m_show, &QComboBox::currentIndexChanged, this, look);
    connect(m_table, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        menuAt(m_table->rowAt(pos.y()), m_table->viewport()->mapToGlobal(pos));
    });
    connect(m_table, &QAbstractItemView::clicked, this, [this](const QModelIndex& i) {
        if (i.column() != More) return;
        m_table->selectRow(i.row());
        const QRect r = m_table->visualRect(i);
        menuAt(i.row(), m_table->viewport()->mapToGlobal(QPoint(r.left(), r.bottom())));
    });
    connect(m_table, &QAbstractItemView::doubleClicked, this, [this](const QModelIndex& i) {
        if (i.column() != More) showAll(m_net.machine(i.siblingAtColumn(0).data(kIdRole).toString()));
    });
    onKeys(m_table, [this] { showAll(chosen()); }, [this] { if (m_remove->isEnabled()) removeMachine(chosen()); });
    connect(m_table->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        if (!m_filling && m_table->selectionModel()->hasSelection()) m_choice = selectedIds(m_table).value(0);
        showDetails();
    });

    // The chosen machine
    QVBoxLayout* card = nullptr;
    m_cards->add(CardBoard::Right, kDetails, &card, &m_title);
    m_details = new QWidget;
    card->addWidget(m_details);
    auto* v = new QVBoxLayout(m_details);
    v->setContentsMargins(0, 2, 0, 2);
    v->setSpacing(12);
    m_factsHolder = new QWidget;
    m_factsHolder->setLayout(new QVBoxLayout);
    m_factsHolder->layout()->setContentsMargins(0, 0, 0, 0);
    v->addWidget(m_factsHolder);
    auto* never = new QVBoxLayout;
    never->setSpacing(3);
    m_never = new QCheckBox(QStringLiteral("Sign-In Never Ends"));
    never->addWidget(m_never);
    m_neverNote = note(QString());
    m_neverNote->setContentsMargins(26, 0, 0, 0);       // under the box's words
    never->addWidget(m_neverNote);
    v->addLayout(never);
    m_console = new QPushButton(QStringLiteral("Open in Console"));
    m_console->setObjectName(QStringLiteral("primary"));
    m_copy = new QPushButton(QStringLiteral("Copy Address"));
    m_ping = new QPushButton(QStringLiteral("Test the Connection"));
    m_ping->setToolTip(QStringLiteral("Asks the machine through Tailscale and says how long the answer took, and by which way it came."));
    m_rename = new QPushButton(QStringLiteral("Rename…"));
    m_more = new QToolButton;
    m_more->setObjectName(QStringLiteral("tool"));
    m_more->setText(QStringLiteral("More"));
    m_more->setPopupMode(QToolButton::InstantPopup);
    m_remove = new QPushButton(QStringLiteral("Remove…"));
    m_remove->setObjectName(QStringLiteral("record"));
    // Two beside each other, all of one width.
    auto* holder = new QWidget;
    holder->setMaximumWidth(420);
    auto* buttons = new QGridLayout(holder);
    buttons->setContentsMargins(0, 0, 0, 0);
    buttons->setSpacing(8);
    int at = 0;
    for (QWidget* w : std::initializer_list<QWidget*>{m_console, m_ping, m_copy, m_rename, m_more, m_remove}) {
        w->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        buttons->addWidget(w, at / 2, at % 2);
        ++at;
    }
    v->addWidget(holder);
    // What the test came to: under the buttons, on a line that is always there, so no button moves away from the pointer.
    m_test = new QLabel;
    m_test->setWordWrap(true);
    m_test->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_test->setMinimumHeight(m_test->fontMetrics().lineSpacing());
    v->addWidget(m_test);
    m_cards->finish({QStringLiteral("MACHINES")});
    connect(m_console, &QPushButton::clicked, this, [this] {
        if (const core::SshProfile* p = serverOf(chosen())) emit openConsole(*p);
    });
    connect(m_copy, &QPushButton::clicked, this, [this] { copy(chosen().ip); });
    connect(m_ping, &QPushButton::clicked, this, [this] { testConnection(chosen()); });
    connect(m_rename, &QPushButton::clicked, this, [this] { rename(chosen()); });
    connect(m_remove, &QPushButton::clicked, this, [this] { removeMachine(chosen()); });
    connect(m_never, &QCheckBox::clicked, this, [this](bool on) { setNeverExpires(chosen(), on); });
    auto* more = new QMenu(m_more);
    more->setToolTipsVisible(true);
    m_more->setMenu(more);
    connect(more, &QMenu::aboutToShow, this, [this, more] {
        more->clear();
        QMenu* m = machineMenu(chosen(), more);
        const QList<QAction*> all = m->actions();
        for (QAction* a : all) more->addAction(a);     // (they stay the inner menu's, which goes with `more`)
    });
    refresh();
}

void MachinesTab::menuAt(int row, const QPoint& at)
{
    if (row < 0) return;
    if (!m_table->selectionModel()->isRowSelected(row, {})) m_table->selectRow(row);   // the right-clicked row becomes the selection
    const QStringList ids = selectedIds(m_table);
    QMenu* m = nullptr;
    if (ids.size() > 1) {
        m = new QMenu(this);
        QStringList names, addresses;
        for (const QString& id : ids) {
            const Machine one = m_net.machine(id);
            names << one.name;
            addresses << one.ip;
        }
        const QString all = core::fmt::count(ids.size());
        m->addAction(QStringLiteral("Copy Addresses"), this, [this, addresses, all] { copy(addresses.join(QLatin1Char('\n')), QStringLiteral("%1 addresses").arg(all)); });
        m->addAction(QStringLiteral("Copy Names"), this, [this, names, all] { copy(names.join(QLatin1Char('\n')), QStringLiteral("%1 names").arg(all)); });
    } else {
        m = machineMenu(m_net.machine(m_table->model()->index(row, 0).data(kIdRole).toString()), this);
    }
    m->setAttribute(Qt::WA_DeleteOnClose);
    m->popup(at);
}

void MachinesTab::showAll(const Machine& m)
{
    if (!m.name.isEmpty()) tsdialogs::details(m, serverOf(m) ? serverOf(m)->name : QString(), this)->open();
}

const core::SshProfile* MachinesTab::serverOf(const Machine& m) const
{
    for (const core::SshProfile& p : m_s.servers)
        if (m.isAt(p.tailscaleHost) || m.isAt(p.host)) return &p;
    return nullptr;
}

QString MachinesTab::serverText(const Machine& m) const
{
    const core::SshProfile* p = serverOf(m);
    return p ? QStringLiteral("%1 in " APP_NAME).arg(p->name) : QString();
}

void MachinesTab::fill()
{
    const QList<Machine> all = m_net.machines();
    QList<QList<QStandardItem*>> rows;
    for (const Machine& m : all) {
        QStringList chips, tips;
        for (const core::ts::Chip& c : core::ts::chips(m, serverText(m), QStringLiteral("This Computer"))) {
            chips << c.tone + QLatin1Char('|') + c.text;
            tips << c.text;
        }
        // This computer first in A to Z order; the others by name.
        QStandardItem* name = cell(m.name, QStringLiteral("%1%2").arg(m.self ? 0 : 1).arg(m.name.toLower()));
        name->setData(m.key(), kIdRole);
        name->setData(chips, kMoreRole);
        name->setToolTip(((m.dnsName.isEmpty() ? QStringList{m.name} : QStringList{m.dnsName}) << tips).join(QLatin1Char('\n')));
        QStringList state;
        if (m.online) state << QStringLiteral("online");
        if (m.needsAttention()) state << QStringLiteral("attention");
        name->setData(state, kStateRole);
        name->setData(QStringList{m.name, m.dnsName, m.hostname, m.ip, m.ip6, m.system, m.version, m.user, chips.join(QLatin1Char(' '))}.join(QLatin1Char(' ')), kTextRole);
        QStandardItem* version = cell(m.system, m.system.toLower() + versionKey(m.version));
        version->setData(m.version.isEmpty() ? QString() : QStringLiteral("Tailscale %1").arg(m.version), kMoreRole);
        // Connected first, then the most recently seen.
        const QString seen = m.lastSeen.isValid() ? QStringLiteral("%1").arg(9999999999LL - m.lastSeen.toSecsSinceEpoch(), 10, 10, QLatin1Char('0')) : QStringLiteral("9999999999");
        QStandardItem* status = cell(m.statusText(), (m.online ? QStringLiteral("0") : QStringLiteral("1")) + seen);
        status->setData(m.online ? QStringLiteral("ok") : QStringLiteral("idle"), kMoreRole);
        rows << QList<QStandardItem*>{name, cell(m.ip, addressKey(m.ip)), version, status, cell(QString(), 0)};
    }
    m_filling = true;                   // what is selected in here isn't the user's choice
    refill(m_table, m_model, rows);
    const bool none = m_table->model()->rowCount() == 0;
    QString why = QStringLiteral("No Machines Found");
    if (all.isEmpty()) {
        const core::TailscaleStatus& here = m_net.here();
        why = m_net.isLoading(Tailnet::Machines) ? QStringLiteral("Reading Your Machines…")
              : !m_net.hasKey() && !here.error.isEmpty() ? here.error
              : !m_net.hasKey() && here.state == QLatin1String("NeedsLogin") ? QStringLiteral("Sign in to Tailscale on this computer, or connect with a key.")
                                                                              : QStringLiteral("No Machines Yet");
    }
    static_cast<EmptyText*>(m_empty)->show(why, none);
    // The machine the user chose is chosen again as soon as it's in the list again: a search may have hidden it for a while.
    if (m_net.machine(m_choice).name.isEmpty()) m_choice.clear();
    if (!none && selectedIds(m_table).value(0) != m_choice && m_table->selectionModel()->selectedRows().size() < 2) selectId(m_table, m_choice);
    if (!none && !m_table->selectionModel()->hasSelection()) m_table->selectRow(0);
    if (m_choice.isEmpty()) m_choice = selectedIds(m_table).value(0);
    m_filling = false;
    showDetails();
}

// With an empty list (nothing found) still the one from before, so that its card stays and the list keeps its width.
Machine MachinesTab::chosen() const
{
    const QString id = selectedIds(m_table).value(0);
    return m_net.machine(id.isEmpty() ? m_choice : id);
}

void MachinesTab::choose(const QString& nameOrId)
{
    const Machine m = m_net.machine(nameOrId);
    if (m.name.isEmpty()) return;
    m_choice = m.key();
    selectId(m_table, m_choice);
}

QString MachinesTab::whyNoTest(const Machine& m) const
{
    const core::TailscaleStatus& here = m_net.here();
    return m.self ? QStringLiteral("It's this computer.")
           : NetworkPage::tailscaleTool().isEmpty() ? QStringLiteral("Tailscale isn't installed on this computer.")
           : here.ok && here.state != QLatin1String("Running") ? QStringLiteral("Tailscale is off on this computer. Connect at the top turns it on.") : QString();
}

void MachinesTab::showDetails()
{
    const Machine m = chosen();
    m_cards->setCardShown(kDetails, !m.name.isEmpty());
    if (m.name.isEmpty()) return;
    m_title->setText(m.name.toUpper());
    const QList<QPair<QString, QString>> facts = core::ts::facts(m, serverText(m), false);
    if (facts != m_facts) {
        m_facts = facts;
        while (QLayoutItem* it = m_factsHolder->layout()->takeAt(0)) {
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
        for (const auto& one : facts) {
            auto* k = new QLabel(one.first);
            k->setObjectName(QStringLiteral("muted"));
            auto* l = new QLabel(one.second);
            l->setTextFormat(Qt::PlainText);
            l->setWordWrap(true);
            l->setTextInteractionFlags(Qt::TextSelectableByMouse);
            if (one.first == QLatin1String("Status") && m.online) l->setProperty("tone", QStringLiteral("ok"));
            if (one.first == QLatin1String("Sign-In Ended") || (one.first == QLatin1String("Sign-In Ends") && m.expiresSoon())) l->setProperty("tone", QStringLiteral("warn"));
            f->addRow(k, l);
        }
        m_factsHolder->layout()->addWidget(w);
    }
    const bool several = m_table->selectionModel()->selectedRows().size() > 1;
    const QString why = several ? QStringLiteral("Several machines are marked: click one of them.") : m.external ? core::ts::kTheirs : m_net.whyNot("devices:core");
    auto may = [](QWidget* w, bool on, const QString& reason, const QString& usual = QString()) {
        w->setEnabled(on);
        w->setToolTip(on ? usual : reason);
    };
    const QSignalBlocker quiet(m_never);
    m_never->setChecked(m.keyNeverExpires);
    m_never->setVisible(m.keyKnown);
    may(m_never, why.isEmpty(), why);
    m_neverNote->setVisible(m_never->isVisibleTo(m_details) && !m.external);
    m_neverNote->setText(core::ts::neverText(m));
    const core::SshProfile* p = serverOf(m);
    // Greyed out, all six look alike.
    const auto look = [](QPushButton* b, const char* name, bool on) {
        const QString as = on ? QString::fromLatin1(name) : QString();
        if (b->objectName() == as) return;
        b->setObjectName(as);
        b->style()->unpolish(b);
        b->style()->polish(b);
    };
    look(m_console, "primary", p != nullptr);
    look(m_remove, "record", why.isEmpty());
    may(m_console, p != nullptr, QStringLiteral("It isn't one of your servers yet: More > Use for Server connects it with one."),
        p ? QStringLiteral("Opens a session on %1 (%2).").arg(p->name, p->user) : QString());
    may(m_ping, whyNoTest(m).isEmpty(), whyNoTest(m),
        QStringLiteral("Asks the machine through Tailscale and says how long the answer took, and by which way it came."));
    may(m_rename, why.isEmpty(), why);
    may(m_remove, why.isEmpty(), why);
    if (m_testOf != m.key()) m_test->clear();
}

QMenu* MachinesTab::machineMenu(const Machine& m, QWidget* parent)
{
    auto* menu = new QMenu(parent);
    menu->setToolTipsVisible(true);
    const QString theirs = m.external ? core::ts::kTheirs : QString();
    const QString core = !theirs.isEmpty() ? theirs : m_net.whyNot("devices:core");
    const QString routes = !theirs.isEmpty() ? theirs : m_net.whyNot("devices:routes");
    const QString tool = NetworkPage::tailscaleTool().isEmpty() ? QStringLiteral("Tailscale isn't installed on this computer.") : QString();
    auto add = [this, menu](const QString& text, const QString& whyNot, std::function<void()> run) {
        QAction* a = menu->addAction(text, this, std::move(run));
        menus::setAvailable(a, whyNot.isEmpty(), whyNot);
        return a;
    };
    add(QStringLiteral("Copy Address"), QString(), [this, m] { copy(m.ip); })->setToolTip(m.ip);
    if (!m.dnsName.isEmpty()) add(QStringLiteral("Copy Name"), QString(), [this, m] { copy(m.dnsName); })->setToolTip(m.dnsName);
    const core::SshProfile* p = serverOf(m);
    add(QStringLiteral("Open in Console"), p ? QString() : QStringLiteral("It isn't one of your servers yet: Use for Server connects it with one."),
        [this, m] { if (const core::SshProfile* s = serverOf(m)) emit openConsole(*s); });
    auto* use = new PopMenu(menu);
    use->setTitle(QStringLiteral("Use for Server"));
    menu->addMenu(use);
    for (const core::SshProfile& s : m_s.servers) {
        QAction* a = use->addAction(s.name, this, [this, name = s.name, m] { useForServer(name, m); });
        a->setCheckable(true);
        a->setChecked(s.tailscaleHost == m.ip);
        ReadOnly::mark(a, s.name);
    }
    menus::setAvailable(use->menuAction(), !m_s.servers.isEmpty() && !m.self, m.self ? QStringLiteral("It's this computer.") : QStringLiteral("Add a server on the Files page first."),
                        QStringLiteral("Says that this machine is one of your servers. Its Tailscale address is then used whenever the home address doesn't answer."));
    menu->addSeparator();
    const QString away = whyNoTest(m);
    add(QStringLiteral("Test the Connection"), away, [this, m] { choose(m.key()); testConnection(m); });
    add(QStringLiteral("Send Files…"), !away.isEmpty() ? away : !m.online ? QStringLiteral("It isn't connected right now.") : QString(), [this, m] { sendFiles(m); });
    add(QStringLiteral("Share…"), !theirs.isEmpty() ? theirs : !m_net.hasKey() ? m_net.whyNot("devices:core") : m_net.isPersonal() ? QString()
            : QStringLiteral("This key can't share a machine. One that starts with tskey-api- can."),
        [this, m] {
            AskDialog* d = tsdialogs::share(m_net, m, this);
            connect(d, &AskDialog::worked, this, [this, m](const QString& link) {
                tsdialogs::once(QStringLiteral("Share %1").arg(m.name), QStringLiteral("Send this link to the person who should reach %1. It works once.").arg(m.name), link, this)->open();
            });
            open(d, QStringLiteral("The link for %1 is made.").arg(m.name));
        });
    menu->addSeparator();
    if (!m.authorized)
        add(QStringLiteral("Approve"), core, [this, m] { m_net.setAuthorized(m.id, true, told(QStringLiteral("%1 may join the network.").arg(m.name))); });
    add(QStringLiteral("Rename…"), core, [this, m] { rename(m); });
    QAction* never = add(QStringLiteral("Sign-In Never Ends"), core, [this, m] { setNeverExpires(m, !m.keyNeverExpires); });
    never->setCheckable(true);
    never->setChecked(m.keyNeverExpires);
    if (core.isEmpty()) never->setToolTip(QStringLiteral("Nobody has to sign in on it again. Tailscale's website calls it key expiry."));
    add(QStringLiteral("Review Routes…"), routes, [this, m] { open(tsdialogs::routes(m_net, m, this), QStringLiteral("The routes of %1 are saved.").arg(m.name)); });
    add(QStringLiteral("Tags…"), core, [this, m] { open(tsdialogs::tags(m_net, m, this), QStringLiteral("The tags of %1 are saved.").arg(m.name)); });
    add(QStringLiteral("Change Address…"), core, [this, m] { changeAddress(m); });
    menu->addSeparator();
    add(QStringLiteral("All Details…"), QString(), [this, m] { showAll(m); });
    menu->addSeparator();
    add(QStringLiteral("End Its Sign-In…"), !core.isEmpty() ? core : m.expired() ? QStringLiteral("Its sign-in has ended already.") : QString(), [this, m] { open(tsdialogs::endSignIn(m_net, m, this), QStringLiteral("%1 is signed out.").arg(m.name)); });
    add(QStringLiteral("Remove From Tailscale…"), core, [this, m] { removeMachine(m); });
    return menu;
}

void MachinesTab::rename(const Machine& m)
{
    AskDialog* d = tsdialogs::rename(m_net, m, this);
    connect(d, &AskDialog::worked, this, [this, m] {
        const QString now = m_net.machine(m.id).name;        // (read again by then)
        emit said(now.isEmpty() || now == m.name ? QStringLiteral("%1 has its new name.").arg(m.name) : QStringLiteral("%1 is called %2 now.").arg(m.name, now), false);
    });
    d->open();
}

void MachinesTab::changeAddress(const Machine& m)
{
    const core::SshProfile* p = serverOf(m);
    AskDialog* d = tsdialogs::address(m_net, m, this, p ? p->name : QString());
    connect(d, &AskDialog::worked, this, [this, m](const QString& now) {
        // The app's server at that address goes with it: it would be out of reach away from home, without a word.
        QStringList with;
        for (core::SshProfile& s : m_s.servers) {
            if (s.tailscaleHost != m.ip && s.host != m.ip) continue;
            if (s.tailscaleHost == m.ip) s.tailscaleHost = now;
            if (s.host == m.ip) s.host = now;
            with << s.name;
        }
        if (!with.isEmpty()) {
            emit settingsChanged();
            emit serverEdited();
            fill();
        }
        emit said(with.isEmpty() ? QStringLiteral("%1 is at %2 now.").arg(m.name, now)
                                 : QStringLiteral("%1 is at %2 now, and so is %3 in " APP_NAME ".").arg(m.name, now, with.join(QStringLiteral(", "))), false);
    });
    d->open();
}

void MachinesTab::removeMachine(const Machine& m)
{
    const core::SshProfile* p = serverOf(m);
    open(tsdialogs::remove(m_net, m, p ? p->name : QString(), this), QStringLiteral("%1 is removed from Tailscale.").arg(m.name));
}

void MachinesTab::setNeverExpires(const Machine& m, bool never)
{
    m_never->setEnabled(false);      // until Tailscale has answered: then the machines are read again
    m_net.setKeyNeverExpires(m.id, never, [this, say = told(never ? QStringLiteral("The sign-in of %1 never ends now.").arg(m.name)
                                                                  : QStringLiteral("The sign-in of %1 ends one day again.").arg(m.name))](bool ok, const QString& text) {
        say(ok, text);
        if (!ok) showDetails();      // the box back to how it is
    });
}

void MachinesTab::useForServer(const QString& server, const Machine& m)
{
    for (core::SshProfile& p : m_s.servers) {
        if (p.name != server) continue;
        p.tailscaleHost = m.ip;      // the address, not the name: it works without Tailscale's own DNS too
        emit settingsChanged();
        emit serverEdited();
        emit said(QStringLiteral("%1 is %2 in Tailscale (%3): used when its home address doesn't answer.").arg(server, m.name, m.ip), false);
        fill();
        return;
    }
}

void MachinesTab::testConnection(const Machine& m)
{
    const QString tool = NetworkPage::tailscaleTool();
    if (!whyNoTest(m).isEmpty() || m.ip.isEmpty()) return;
    m_testOf = m.key();
    auto show = [this, id = m.key()](const QString& text, const char* tone) {
        if (m_testOf != id) return;
        m_test->setText(text);
        m_test->setProperty("tone", QLatin1String(tone));
        m_test->style()->unpolish(m_test);
        m_test->style()->polish(m_test);
    };
    show(QStringLiteral("Asking %1…").arg(m.name), "");
    m_ping->setEnabled(false);
    runTool(this, tool, {QStringLiteral("ping"), QStringLiteral("--c"), QStringLiteral("5"), QStringLiteral("--timeout"), QStringLiteral("3s"), m.ip}, 25000,
            [this, show, m](int, const QString& out, const QString& err) {
                const QString text = core::ts::pingText(out + QLatin1Char('\n') + err);
                m_ping->setEnabled(true);
                const QString words = text.isEmpty() ? QStringLiteral("%1 doesn't answer. Is it on, and is Tailscale connected on it?").arg(m.name)
                                                    : QStringLiteral("%1 answers. %2.").arg(m.name, text);
                show((text.isEmpty() ? QStringLiteral("✕ ") : QStringLiteral("✓ ")) + words, text.isEmpty() ? "err" : "ok");
                if (!m_details->isVisible()) emit said(words, text.isEmpty());
                emit lookAgain();
            });
}

void MachinesTab::sendFiles(const Machine& m)
{
    const QStringList files = QFileDialog::getOpenFileNames(this, QStringLiteral("Send Files to %1").arg(m.name), QDir::homePath(), QString(), nullptr, filedialogs::options());
    if (files.isEmpty()) return;
    const QString what = files.size() == 1 ? QFileInfo(files.first()).fileName() : core::fmt::countOf(files.size(), QStringLiteral("file"), QStringLiteral("files"));
    emit said(QStringLiteral("Sending %1 to %2…").arg(what, m.name), false);
    QStringList args{QStringLiteral("file"), QStringLiteral("cp")};
    for (const QString& f : files) args << QDir::toNativeSeparators(f);
    args << m.ip + QLatin1Char(':');
    runTool(this, NetworkPage::tailscaleTool(), args, 6 * 3600 * 1000, [this, what, m](int code, const QString& out, const QString& err) {
        if (code == 0) emit said(QStringLiteral("%1 sent to %2. It's in Tailscale's own folder there until it's saved.").arg(what, m.name), false);
        else emit said(QStringLiteral("%1 wasn't sent to %2: %3").arg(what, m.name, (err + out).trimmed().right(300)), true);
    });
}

void MachinesTab::resetView()
{
    TailTab::resetView();
    m_table->resetColumns();
    m_show->setCurrentIndex(0);
    m_search->clear();
}

void MachinesTab::saveState() { m_table->keepState(); }
void MachinesTab::focusSearch() { m_search->setFocus(Qt::ShortcutFocusReason); }
void MachinesTab::applyLook() { m_table->viewport()->update(); }
