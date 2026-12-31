#include "TailscaleTabs.h"

#include "CardBoard.h"

#include "MenuHelp.h"
#include "Notice.h"
#include "PageTable.h"
#include "RowList.h"
#include "TailscaleDialogs.h"
#include "WrapRow.h"
#include "core/Format.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStyle>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

using namespace pagetable;
using core::ts::Dns;

// ---------------------------------------------------------------------------------------------------------------
// What every tab does

TailTab::TailTab(Tailnet& net, Settings& s, const QString& needsKey, const QList<Tailnet::Part>& parts, QWidget* parent)
    : QWidget(parent), m_net(net), m_s(s), m_needsKey(needsKey), m_parts(parts)
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    m_content = new QWidget;
    v->addWidget(m_content, 1);
    m_notice = new Notice;
    v->addWidget(m_notice, 1);
    m_notice->hide();
    connect(&net, &Tailnet::changed, this, [this](int part) {
        if (m_parts.contains(Tailnet::Part(part))) refresh();
    });
    connect(&net, &Tailnet::keyChanged, this, [this] { refresh(); });
}

void TailTab::load()
{
    m_asked = QDateTime::currentDateTime();
    for (Tailnet::Part p : m_parts) m_net.load(p);
}

void TailTab::opened()
{
    bool there = true;
    for (Tailnet::Part p : m_parts) there = there && (m_net.has(p) || m_net.isLoading(p));
    if (!there || !m_asked.isValid() || m_asked.secsTo(QDateTime::currentDateTime()) > 60) load();
    refresh();
}

bool TailTab::showsNotice() const { return !m_needsKey.isEmpty() && (!m_net.hasKey() || !m_net.has(m_parts.first())); }

void TailTab::refresh()
{
    const bool notice = showsNotice();
    if (notice) {
        const Tailnet::Part first = m_parts.first();
        const QString problem = m_net.problem(first);
        const Notice::Button key{QStringLiteral("Connect With a Key…"), [this] { emit keyWanted(); }, QStringLiteral("The key is made once, on Tailscale's website.")};
        const Notice::Button other{QStringLiteral("Use Another Key…"), [this] { emit keyWanted(); }, {}};
        const Notice::Button again{QStringLiteral("Try Again"), [this] { load(); }, {}};
        if (!m_net.hasKey()) m_notice->say(QStringLiteral("Not Connected With a Key Yet"), m_needsKey, {key});
        else if (m_net.isLoading(first) || problem.isEmpty()) m_notice->say(QStringLiteral("Asking Tailscale…"), QString());
        else m_notice->say(QStringLiteral("Tailscale Didn't Show It"), problem, problem.contains(QLatin1String("key")) ? QList<Notice::Button>{other, again} : QList<Notice::Button>{again}, true);
    }
    m_notice->setVisible(notice);
    m_content->setVisible(!notice);
    if (!notice) fill();
}

Tailnet::Done TailTab::told(const QString& done)
{
    return [this, done](bool ok, const QString& text) { emit said(ok ? done : text, !ok); };
}

void TailTab::open(AskDialog* d, const QString& done)
{
    connect(d, &AskDialog::worked, this, [this, done] { emit said(done, false); });
    d->open();
}

void TailTab::copy(const QString& text, const QString& what)
{
    QApplication::clipboard()->setText(text);
    emit said(QStringLiteral("Copied %1.").arg(what.isEmpty() ? text : what), false);
}

void TailTab::onKeys(ListTable* t, std::function<void()> enter, std::function<void()> del)
{
    const auto on = [t](const QKeySequence& key, const std::function<void()>& run) {
        auto* k = new QShortcut(key, t);
        k->setContext(Qt::WidgetShortcut);
        QObject::connect(k, &QShortcut::activated, t, [t, run] {
            if (t->selectionModel()->selectedRows().size() == 1) run();
        });
    };
    if (enter) {
        on(QKeySequence(Qt::Key_Return), enter);
        on(QKeySequence(Qt::Key_Enter), enter);
    }
    if (del) on(QKeySequence(Qt::Key_Delete), del);
}

ListTable* TailTab::keep(ListTable* t)
{
    connect(t, &ListTable::columnsChanged, this, &TailTab::settingsChanged);
    return t;
}

CardBoard* TailTab::board(const QString& key)
{
    auto* v = new QVBoxLayout(m_content);
    v->setContentsMargins(0, 0, 0, 0);
    m_board = new CardBoard(m_s, key);
    v->addWidget(m_board);
    connect(m_board, &CardBoard::changed, this, &TailTab::settingsChanged);
    return m_board;
}

void TailTab::resetView()
{
    if (m_board) m_board->cards()->resetView();
}

namespace {

QString dateText(const QDateTime& t) { return core::fmt::moment(t); }
QString dayOf(const QDateTime& t) { return core::fmt::when(t); }
QString orDash(const QString& t) { return t.isEmpty() ? QStringLiteral("–") : t; }
QString dateKey(const QDateTime& t) { return t.isValid() ? t.toUTC().toString(Qt::ISODateWithMs) : QString(); }

void may(QWidget* w, const QString& whyNot, const QString& usual = QString())
{
    w->setEnabled(whyNot.isEmpty());
    w->setToolTip(whyNot.isEmpty() ? usual : whyNot);
}

// A box to tick and what it means: under its words, close to it, and away from the next one.
void withNote(QVBoxLayout* v, QCheckBox* box, QLabel* about)
{
    auto* both = new QVBoxLayout;
    both->setContentsMargins(0, 0, 0, 6);
    both->setSpacing(3);
    both->addWidget(box);
    about->setContentsMargins(26, 0, 0, 0);
    both->addWidget(about);
    v->addLayout(both);
}

// Rows of a few words with links behind them: the links stand under each other, not each where its words end.
// They are made anew only when something changed.
struct LinkRow {
    QString text, more, tip, id;
    QList<QPair<QString, std::function<void()>>> links;
};
void linkRows(QWidget* holder, const QList<LinkRow>& all, const QString& none, const QString& why)
{
    QStringList now{none, why};
    for (const LinkRow& r : all) now << r.text << r.more << r.tip << r.id;
    const bool same = holder->property("rows").toStringList() == now;
    if (same) return;
    holder->setProperty("rows", now);
    while (QLayoutItem* it = holder->layout()->takeAt(0)) {
        if (it->widget()) {
            it->widget()->hide();
            it->widget()->deleteLater();
        }
        delete it;
    }
    if (all.isEmpty()) return holder->layout()->addWidget(note(none));
    auto* w = new QWidget;
    auto* g = new QGridLayout(w);
    g->setContentsMargins(0, 0, 0, 0);
    g->setHorizontalSpacing(16);
    g->setVerticalSpacing(6);
    int row = 0;
    for (const LinkRow& r : all) {
        auto* text = new QLabel(r.text);
        text->setTextFormat(Qt::PlainText);
        text->setTextInteractionFlags(Qt::TextSelectableByMouse);
        text->setToolTip(r.tip);
        g->addWidget(text, row, 0, Qt::AlignVCenter);
        QLabel* more = note(r.more);
        more->setToolTip(r.tip);
        g->addWidget(more, row, 1, Qt::AlignVCenter);
        int column = 2;
        for (const auto& l : r.links) {
            auto* x = new QToolButton;
            x->setObjectName(QStringLiteral("link"));
            x->setText(l.first);
            may(x, why);
            QObject::connect(x, &QToolButton::clicked, holder, l.second);
            g->addWidget(x, row, column++, Qt::AlignVCenter);
        }
        ++row;
    }
    g->setColumnStretch(1, 1);
    holder->layout()->addWidget(w);
}

// The row a menu was asked for becomes the selection; -1: no row there.
int rowFor(ListTable* t, const QPoint& pos)
{
    const int row = t->rowAt(pos.y());
    if (row >= 0 && !t->selectionModel()->isRowSelected(row, {})) t->selectRow(row);
    return row;
}

class TextFilter : public QSortFilterProxyModel {
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;
    void look(const QString& text)
    {
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
        beginFilterChange();
        m_text = text;
        endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
        m_text = text;
        invalidateFilter();
#endif
    }

protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override
    {
        QString all;
        for (int c = 0; c < sourceModel()->columnCount(); ++c) all += sourceModel()->index(row, c, parent).data().toString() + QLatin1Char(' ');
        for (const QString& word : m_text.split(QLatin1Char(' '), Qt::SkipEmptyParts))
            if (!all.contains(word, Qt::CaseInsensitive)) return false;
        return true;
    }

private:
    QString m_text;
};

QLineEdit* searchField(const QString& hint)
{
    auto* e = new QLineEdit;
    e->setPlaceholderText(hint);
    e->setClearButtonEnabled(true);
    e->setMinimumWidth(220);
    e->setMaximumWidth(560);
    e->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    return e;
}

constexpr int kRow = 36;           // the height of a row with one line and the three dots

// ---------------------------------------------------------------------------------------------------------------
// Services

class ServicesTab : public TailTab {
public:
    ServicesTab(Tailnet& net, Settings& s)
        : TailTab(net, s, QStringLiteral("Services: Jellyfin or a website gets its own name and address, whichever machine it runs on. With a key, they are shown and made here."), {Tailnet::Services})
    {
        CardBoard* cards = board(QStringLiteral("tailscale_services"));
        QVBoxLayout* v = nullptr;
        cards->add(CardBoard::Left, QStringLiteral("SERVICES"), &v);
        auto* top = new QHBoxLayout;
        top->addWidget(note(QStringLiteral("Gives Jellyfin or a website its own name and address, whichever machine it runs on: jellyfin instead of media:8096.")), 1);
        m_add = new QPushButton(QStringLiteral("Add a Service…"));
        m_add->setObjectName(QStringLiteral("primary"));
        top->addWidget(m_add, 0, Qt::AlignTop);
        v->addLayout(top);
        m_table = table(this, {QStringLiteral("Service"), QStringLiteral("Address"), QStringLiteral("Ports"), QStringLiteral("Tags"), QStringLiteral("Comment"), QString()}, &m_model);
        m_table->setItemDelegate(new RowDelegate(m_table, s, {RowDelegate::Name, RowDelegate::Text, RowDelegate::Text, RowDelegate::Text, RowDelegate::Text, RowDelegate::Menu}));
        m_table->verticalHeader()->setDefaultSectionSize(kRow);
        m_table->setColumns({QStringLiteral("tailscale_services"), {220, 150, 130, 160, 260, 48}, 4, 160, 44, 0, Qt::AscendingOrder, {110, 0, 80, 80, 0, 44}, {3, 4, 2}},
                            &s.tailscaleServicesTableState, &s.tablesKeepWidths);
        m_table->setContextMenuPolicy(Qt::CustomContextMenu);
        keep(m_table);
        m_empty = new EmptyText(m_table);
        v->addWidget(m_table, 1);
        cards->finish({QStringLiteral("SERVICES")});
        connect(m_add, &QPushButton::clicked, this, [this] { open(tsdialogs::service(m_net, {}, this), QStringLiteral("The service is added.")); });
        connect(m_table, &QAbstractItemView::doubleClicked, this, [this](const QModelIndex& i) {
            if (i.column() != 5) change(selectedIds(m_table).value(0));
        });
        onKeys(m_table, [this] { change(selectedIds(m_table).value(0)); }, [this] { remove(selectedIds(m_table).value(0)); });
        connect(m_table, &QAbstractItemView::clicked, this, [this](const QModelIndex& i) {
            if (i.column() == 5) menuAt(i.row(), m_table->viewport()->mapToGlobal(m_table->visualRect(i).bottomLeft()));
        });
        connect(m_table, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
            menuAt(rowFor(m_table, pos), m_table->viewport()->mapToGlobal(pos));
        });
    }
    void resetView() override
    {
        TailTab::resetView();
        m_table->resetColumns();
    }
    void saveState() override { m_table->keepState(); }

protected:
    void fill() override
    {
        QList<QList<QStandardItem*>> rows;
        for (const core::ts::Service& s : m_net.services()) {
            QStandardItem* name = cell(s.shown());
            name->setData(s.name, kIdRole);
            name->setToolTip(s.name);
            QStandardItem* comment = cell(s.comment);
            comment->setToolTip(s.comment);
            rows << QList<QStandardItem*>{name, cell(s.addresses.value(0), addressKey(s.addresses.value(0))), cell(core::ts::withoutPrefix(s.ports, "tcp:")), cell(core::ts::withoutPrefix(s.tags, "tag:")), comment, cell(QString(), 0)};
        }
        refill(m_table, m_model, rows);
        m_empty->show(QStringLiteral("No Services Yet\nAdd a Service… makes the first one."), rows.isEmpty());
        may(m_add, m_net.whyNot("services"));
    }

private:
    core::ts::Service find(const QString& name) const
    {
        for (const core::ts::Service& s : m_net.services())
            if (s.name == name) return s;
        return {};
    }
    void menuAt(int row, const QPoint& at)
    {
        if (row < 0) return;
        const QString id = m_table->model()->index(row, 0).data(kIdRole).toString();
        const core::ts::Service s = find(id);
        auto* m = new QMenu(this);
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->setToolTipsVisible(true);
        const QString why = m_net.whyNot("services"), address = s.addresses.value(0), name = QString(s.name).remove(QLatin1String("svc:"));
        menus::setAvailable(m->addAction(QStringLiteral("Copy Address"), this, [this, address] { copy(address); }), !address.isEmpty(), QStringLiteral("Tailscale hasn't given it an address yet."), address);
        m->addAction(QStringLiteral("Copy Name"), this, [this, name] { copy(name); });
        m->addSeparator();
        menus::setAvailable(m->addAction(QStringLiteral("Change…"), this, [this, id] { change(id); }), why.isEmpty(), why);
        menus::setAvailable(m->addAction(QStringLiteral("Remove…"), this, [this, id] { remove(id); }), why.isEmpty(), why);
        m->popup(at);
    }
    void change(const QString& name)
    {
        const core::ts::Service s = find(name);
        if (s.name.isEmpty() || !m_net.whyNot("services").isEmpty()) return;
        open(tsdialogs::service(m_net, s, this), QStringLiteral("%1 is saved.").arg(s.shown()));
    }
    void remove(const QString& name)
    {
        const core::ts::Service s = find(name);
        if (s.name.isEmpty() || !m_net.whyNot("services").isEmpty()) return;
        open(tsdialogs::sure(core::ts::askRemove(s), [this, name](Tailnet::Done done) { m_net.removeService(name, done); }, this), QStringLiteral("%1 is removed.").arg(s.shown()));
    }

    ListTable* m_table;
    QStandardItemModel* m_model;
    EmptyText* m_empty;
    QPushButton* m_add;
};

// ---------------------------------------------------------------------------------------------------------------
// DNS

class DnsTab : public TailTab {
public:
    DnsTab(Tailnet& net, Settings& s)
        : TailTab(net, s, QStringLiteral("DNS: how your machines find each other by name, and who is asked for all other names. With a key, it's shown and changed here."), {Tailnet::Dns, Tailnet::Options})
    {
        CardBoard* cards = board(QStringLiteral("tailscale_dns"));
        QVBoxLayout* b = nullptr;
        cards->add(CardBoard::Left, QStringLiteral("NAMES"), &b);
        m_name = new QLabel;
        m_name->setObjectName(QStringLiteral("value"));
        m_name->setTextInteractionFlags(Qt::TextSelectableByMouse);
        auto* row = new QHBoxLayout;
        row->addWidget(m_name);
        auto* site = new QToolButton;
        site->setObjectName(QStringLiteral("link"));
        site->setText(QStringLiteral("Choose Another on the Website"));
        site->setToolTip(QStringLiteral("Tailscale offers new names only on its website."));
        row->addWidget(site);
        row->addStretch();
        b->addLayout(row);
        m_magic = new QCheckBox(QStringLiteral("MagicDNS: Reach Machines by Their Names"));
        m_magicNote = note(QString());
        withNote(b, m_magic, m_magicNote);
        m_https = new QCheckBox(QStringLiteral("HTTPS Certificates for the Machines' Names"));
        withNote(b, m_https, note(QStringLiteral("Lets a machine get a real certificate for its name (tailscale cert, tailscale serve). The names of those machines are then in the public "
                                                 "list of certificates.")));
        cards->add(CardBoard::Left, QStringLiteral("NAMESERVERS"), &b);
        b->addWidget(note(QStringLiteral("Who is asked for the names of the internet.")));
        m_serverRows = new QWidget;
        b->addWidget(m_serverRows);
        m_override = new QCheckBox(QStringLiteral("Use These Instead of Each Machine's Own"));
        b->addWidget(m_override);
        m_addServer = new QToolButton;
        m_addServer->setObjectName(QStringLiteral("tool"));
        m_addServer->setText(QStringLiteral("Add a Nameserver"));
        m_addServer->setPopupMode(QToolButton::InstantPopup);
        b->addWidget(m_addServer, 0, Qt::AlignLeft);
        auto* known = new QMenu(m_addServer);
        for (const core::ts::KnownResolver& k : core::ts::knownResolvers())
            known->addAction(QStringLiteral("%1 (%2)").arg(k.name, k.addresses.first()), this, [this, k] {
                Dns d = m_net.dns();
                for (const QString& a : k.addresses) core::ts::addResolver(d.nameservers, a);
                save(d, QStringLiteral("%1 is asked now.").arg(k.name));
            });
        known->addSeparator();
        known->addAction(QStringLiteral("Another…"), this, [this] {
            open(tsdialogs::line(QStringLiteral("Add a Nameserver"), QStringLiteral("Address"), QStringLiteral("192.168.1.1"), QStringLiteral("Add"), core::ts::resolverProblem,
                                 [this](const QString& t, Tailnet::Done done) {
                                     Dns d = m_net.dns();
                                     core::ts::addResolver(d.nameservers, t);
                                     m_net.setDns(d, done);
                                 }, this, QStringLiteral("Its address, or one that starts with https://.")),
                 QStringLiteral("The nameserver is added."));
        });
        m_addServer->setMenu(known);

        cards->add(CardBoard::Right, QStringLiteral("NAMESERVERS FOR CERTAIN DOMAINS"), &b);
        b->addWidget(note(QStringLiteral("Names that end in one of these are asked of a server of their own, for example the home network's.")));
        m_splitRows = new QWidget;
        b->addWidget(m_splitRows);
        m_addSplit = new QPushButton(QStringLiteral("Add a Domain…"));
        b->addWidget(m_addSplit, 0, Qt::AlignLeft);
        cards->add(CardBoard::Right, QStringLiteral("SEARCH DOMAINS"), &b);
        b->addWidget(note(QStringLiteral("Tried at the end of a short name: with example.org here, “wiki” finds wiki.example.org.")));
        m_searchRows = new QWidget;
        b->addWidget(m_searchRows);
        m_addSearch = new QPushButton(QStringLiteral("Add a Search Domain…"));
        b->addWidget(m_addSearch, 0, Qt::AlignLeft);
        cards->cards()->setMain(QStringLiteral("NAMES"));
        cards->cards()->setEven(true);
        cards->finish({});
        for (QWidget* w : {m_serverRows, m_splitRows, m_searchRows}) {
            auto* l = new QVBoxLayout(w);
            l->setContentsMargins(0, 0, 0, 0);
            l->setSpacing(4);
        }

        connect(site, &QToolButton::clicked, this, [] { QDesktopServices::openUrl(QUrl(Tailnet::page("dns"))); });
        connect(&m_net, &Tailnet::changed, this, [this](int part) {     // the network's name comes with the machines
            if (part == Tailnet::Machines && m_net.has(Tailnet::Dns)) fill();
        });
        connect(m_magic, &QCheckBox::clicked, this, [this](bool on) {
            Dns d = m_net.dns();
            d.magicDns = on;
            save(d, on ? QStringLiteral("Machines are reached by their names.") : QStringLiteral("Machines are reached by their addresses only."));
        });
        connect(m_override, &QCheckBox::clicked, this, [this](bool on) {
            Dns d = m_net.dns();
            d.overrideLocal = on;
            save(d, on ? QStringLiteral("Every machine asks these nameservers.") : QStringLiteral("Every machine asks its own nameservers first."));
        });
        connect(m_https, &QCheckBox::clicked, this, [this](bool on) {
            m_https->setEnabled(false);
            m_net.setOption(QStringLiteral("httpsEnabled"), on, after(on ? QStringLiteral("Machines may get certificates.") : QStringLiteral("Machines get no certificates any more.")));
        });
        connect(m_addSplit, &QPushButton::clicked, this, [this] { addDomain(); });
        connect(m_addSearch, &QPushButton::clicked, this, [this] {
            open(tsdialogs::line(QStringLiteral("Add a Search Domain"), QStringLiteral("Domain"), QStringLiteral("example.org"), QStringLiteral("Add"), core::ts::domainProblem,
                                 [this](const QString& t, Tailnet::Done done) {
                                     Dns d = m_net.dns();
                                     if (!d.searchPaths.contains(t)) d.searchPaths << t;
                                     m_net.setDns(d, done);
                                 }, this, QStringLiteral("Short names are tried with it at their end.")),
                 QStringLiteral("The search domain is added."));
        });
    }

protected:
    void fill() override
    {
        const Dns d = m_net.dns();
        const QString why = m_busy ? QStringLiteral("Asking Tailscale…") : m_net.whyNot("dns");
        QString suffix = m_net.here().suffix;
        if (suffix.isEmpty())
            for (const core::ts::Machine& m : m_net.machines())
                if (!m.external && m.dnsName.contains(QLatin1Char('.'))) {
                    suffix = m.dnsName.section(QLatin1Char('.'), 1);
                    break;
                }
        m_name->setText(suffix.isEmpty() ? QStringLiteral("Your network's name isn't known yet.") : suffix);
        set(m_magic, d.magicDns, why);
        const QString text = d.magicDns ? QStringLiteral("On: http://media:8096 works on every machine, without its address.")
                                        : QStringLiteral("Off: machines are reached by their addresses only. When it's on, http://media:8096 works too.");
        if (m_magicNote->text() != text) m_magicNote->setText(text);
        set(m_override, d.overrideLocal, !why.isEmpty() ? why : d.nameservers.isEmpty() ? QStringLiteral("Add a nameserver first.") : QString());
        const bool known = m_net.has(Tailnet::Options);
        set(m_https, m_net.options().value(QLatin1String("httpsEnabled")).toBool(),
            !known ? QStringLiteral("Tailscale hasn't said yet whether it's on.") : m_net.whyNot("networking_settings"));
        may(m_addServer, why);
        may(m_addSplit, why);
        may(m_addSearch, why);
        // Each is taken away for the whole network, so it's asked first; by its name, not its place in a list that may have changed.
        const QString remove = QStringLiteral("Remove…");
        QList<LinkRow> servers, domains, search;
        for (const core::ts::Resolver& r : d.nameservers) {
            QStringList more;
            if (const QString who = core::ts::resolverName(r.address); !who.isEmpty()) more << who;
            if (r.withExitNode) more << QStringLiteral("also with an exit node");
            servers << LinkRow{r.address, more.join(QStringLiteral(", ")), {}, {}, {{remove, [this, address = r.address] {
                ask(QStringLiteral("Remove %1?").arg(address), QStringLiteral("Every machine in the network stops asking it for the names of the internet."), [address](Dns& n) {
                    n.nameservers.removeIf([&address](const core::ts::Resolver& one) { return one.address == address; });
                    if (n.nameservers.isEmpty()) n.overrideLocal = false;
                }, QStringLiteral("%1 isn't asked any more.").arg(address));
            }}}};
        }
        for (const auto& one : d.split)
            domains << LinkRow{core::ts::splitText(one), {}, {}, {}, {{remove, [this, domain = one.first] {
                ask(QStringLiteral("Remove %1?").arg(domain), QStringLiteral("Names that end in it are asked like all others again, on every machine in the network."), [domain](Dns& n) {
                    n.split.removeIf([&domain](const auto& s) { return s.first == domain; });
                }, QStringLiteral("%1 has no nameserver of its own any more.").arg(domain));
            }}}};
        for (const QString& domain : d.searchPaths)
            search << LinkRow{domain, {}, {}, {}, {{remove, [this, domain] {
                ask(QStringLiteral("Remove %1?").arg(domain), QStringLiteral("Short names aren't tried with it at their end any more, on every machine in the network."), [domain](Dns& n) {
                    n.searchPaths.removeAll(domain);
                }, QStringLiteral("%1 isn't a search domain any more.").arg(domain));
            }}}};
        linkRows(m_serverRows, servers, QStringLiteral("None: every machine asks its own."), why);
        linkRows(m_splitRows, domains, QStringLiteral("None yet."), why);
        linkRows(m_searchRows, search, QStringLiteral("None yet."), why);
    }

private:
    static void set(QCheckBox* b, bool on, const QString& why)
    {
        const QSignalBlocker quiet(b);
        b->setChecked(on);
        may(b, why);
    }
    // A question, then the change to the settings as they are by then.
    void ask(const QString& title, const QString& text, const std::function<void(Dns&)>& change, const QString& done)
    {
        open(tsdialogs::sure({title, text, QStringLiteral("Remove")}, [this, change](Tailnet::Done then) {
            Dns n = m_net.dns();
            change(n);
            m_net.setDns(n, then);
        }, this), done);
    }
    Tailnet::Done after(const QString& done)
    {
        return [this, say = told(done)](bool ok, const QString& text) {
            m_busy = false;
            say(ok, text);
            fill();
        };
    }
    // The whole of it goes to Tailscale, so one change waits for the one before.
    void save(const Dns& d, const QString& done)
    {
        m_busy = true;
        m_net.setDns(d, after(done));
        fill();
    }
    void addDomain()
    {
        auto* d = new AskDialog(QStringLiteral("Add a Domain"), QStringLiteral("Add"), this);
        QFormLayout* f = d->form();
        auto* domain = new QLineEdit;
        domain->setPlaceholderText(QStringLiteral("example.org"));
        auto* server = new QLineEdit;
        server->setPlaceholderText(QStringLiteral("192.168.1.1"));
        const QString hint = QStringLiteral("Every name that ends in it."), hint2 = QStringLiteral("Who is asked for them.");
        QLabel *under = d->row(f, QStringLiteral("Domain"), domain, hint), *under2 = d->row(f, QStringLiteral("Nameserver"), server, hint2);
        auto check = [=] {
            const QString one = domain->text().trimmed(), two = server->text().trimmed();
            const QString a = core::ts::domainProblem(one), b = core::ts::resolverProblem(two);
            d->setReady(a.isEmpty() && b.isEmpty(), a.isEmpty() ? b : a);
            AskDialog::setHint(under, one.isEmpty() || a.isEmpty() ? hint : a, !one.isEmpty() && !a.isEmpty());
            AskDialog::setHint(under2, two.isEmpty() || b.isEmpty() ? hint2 : b, !two.isEmpty() && !b.isEmpty());
        };
        connect(domain, &QLineEdit::textChanged, d, check);
        connect(server, &QLineEdit::textChanged, d, check);
        check();
        d->setWork([this, domain, server](Tailnet::Done done) {
            Dns n = m_net.dns();
            core::ts::addSplit(n, domain->text().trimmed(), server->text().trimmed());
            m_net.setDns(n, done);
        });
        open(d, QStringLiteral("The domain is added."));
    }

    QLabel *m_name, *m_magicNote;
    QCheckBox *m_magic, *m_https, *m_override;
    QWidget *m_serverRows, *m_splitRows, *m_searchRows;
    QToolButton* m_addServer;
    QPushButton *m_addSplit, *m_addSearch;
    bool m_busy = false;
};

// ---------------------------------------------------------------------------------------------------------------
// Users

class UsersTab : public TailTab {
public:
    UsersTab(Tailnet& net, Settings& s)
        : TailTab(net, s, QStringLiteral("Users: who is in the network, and what they may do. With a key, they are shown and invited here."), {Tailnet::Users, Tailnet::Invites})
    {
        CardBoard* cards = board(QStringLiteral("tailscale_users"));
        QVBoxLayout* v = nullptr;
        cards->add(CardBoard::Left, QStringLiteral("USERS"), &v);
        auto* top = new QHBoxLayout;
        auto* filter = new TextFilter(this);
        m_search = searchField(QStringLiteral("Search by Name, Email, Role"));
        top->addWidget(m_search, 10);
        top->addStretch(1);
        m_invite = new QPushButton(QStringLiteral("Invite Someone…"));
        m_invite->setObjectName(QStringLiteral("primary"));
        top->addWidget(m_invite);
        v->addLayout(top);
        m_table = table(this, {QStringLiteral("User"), QStringLiteral("Signs In As"), QStringLiteral("Role"), QStringLiteral("Status"), QStringLiteral("Machines"), QStringLiteral("Joined"), QStringLiteral("Last Seen"), QString()},
                        &m_model, filter);
        m_table->setItemDelegate(new RowDelegate(m_table, s, {RowDelegate::Name, RowDelegate::Text, RowDelegate::Text, RowDelegate::State, RowDelegate::Text, RowDelegate::Text, RowDelegate::Text, RowDelegate::Menu}));
        m_table->verticalHeader()->setDefaultSectionSize(kRow);
        m_table->setColumns({QStringLiteral("tailscale_users"), {200, 230, 130, 160, 90, 100, 150, 48}, 0, 160, 44, 0, Qt::AscendingOrder, {0, 120, 0, 0, 0, 0, 0, 44}, {5, 4, 6, 1}},
                            &s.tailscaleUsersTableState, &s.tablesKeepWidths);
        m_table->setContextMenuPolicy(Qt::CustomContextMenu);
        keep(m_table);
        m_empty = new EmptyText(m_table);
        v->addWidget(m_table, 1);
        cards->finish({QStringLiteral("USERS")});
        connect(m_search, &QLineEdit::textChanged, this, [this, filter](const QString& t) {
            filter->look(t.trimmed());
            fill();
        });
        connect(m_invite, &QPushButton::clicked, this, [this] {
            AskDialog* d = tsdialogs::invite(m_net, this);
            connect(d, &AskDialog::worked, this, [this](const QString& link) {
                if (!link.isEmpty())
                    tsdialogs::once(QStringLiteral("Invite Someone"), QStringLiteral("Whoever opens this link can join the network. If an email address was given, Tailscale sends the invite there too. "
                                                                                     "Until they have joined, the link stays in the list: Copy Link in the row's menu."), link, this, {}, false)->open();
            });
            open(d, QStringLiteral("The invite is made."));
        });
        const auto menuAt = [this](int row, const QPoint& at) {
            if (row < 0) return;
            QMenu* m = userMenu(m_table->model()->index(row, 0).data(kIdRole).toString());
            m->setAttribute(Qt::WA_DeleteOnClose);
            m->popup(at);
        };
        connect(m_table, &QWidget::customContextMenuRequested, this, [this, menuAt](const QPoint& pos) { menuAt(rowFor(m_table, pos), m_table->viewport()->mapToGlobal(pos)); });
        connect(m_table, &QAbstractItemView::clicked, this, [this, menuAt](const QModelIndex& i) {
            if (i.column() == 7) menuAt(i.row(), m_table->viewport()->mapToGlobal(m_table->visualRect(i).bottomLeft()));
        });
        // There is nothing to open about a user: what can be done with them is in the menu.
        const auto menuUnder = [this, menuAt] {
            const QModelIndex i = m_table->currentIndex();
            if (i.isValid()) menuAt(i.row(), m_table->viewport()->mapToGlobal(m_table->visualRect(i.siblingAtColumn(0)).bottomLeft() + QPoint(24, 0)));
        };
        connect(m_table, &QAbstractItemView::doubleClicked, this, [menuUnder](const QModelIndex& i) {
            if (i.column() != 7) menuUnder();
        });
        onKeys(m_table, menuUnder, [this] { remove(selectedIds(m_table).value(0)); });
    }
    void resetView() override
    {
        TailTab::resetView();
        m_table->resetColumns();
    }
    void saveState() override { m_table->keepState(); }
    void focusSearch() override { m_search->setFocus(Qt::ShortcutFocusReason); }

protected:
    void fill() override
    {
        QList<QList<QStandardItem*>> rows;
        for (const core::ts::User& u : m_net.users()) {
            QStandardItem* name = cell(u.shown());
            name->setData(u.id, kIdRole);
            rows << QList<QStandardItem*>{name, cell(u.login), cell(u.roleText()), state(u.statusText(), u.status == QLatin1String("needs-approval") || u.status == QLatin1String("over-billing-limit") ? "warn"
                                                                                                             : u.status == QLatin1String("suspended") ? "idle" : u.online ? "ok" : "accent"),
                                          cell(core::fmt::count(u.devices), u.devices), cell(orDash(dayOf(u.created)), dateKey(u.created)),
                                          cell(u.online ? QStringLiteral("Now") : orDash(dateText(u.lastSeen)), u.online ? QStringLiteral("9") : dateKey(u.lastSeen)), cell(QString(), 0)};
        }
        for (const core::ts::Invite& i : m_net.invites()) {
            QStandardItem* name = cell(i.email.isEmpty() ? QStringLiteral("(Whoever Has the Link)") : i.email);
            name->setData(QStringLiteral("invite:") + i.id, kIdRole);
            core::ts::User as;
            as.role = i.role;
            rows << QList<QStandardItem*>{name, cell(i.email), cell(as.roleText()), state(QStringLiteral("Invited"), "idle"), cell(orDash({}), -1), cell(orDash({})), cell(orDash({})), cell(QString(), 0)};
        }
        refill(m_table, m_model, rows);
        m_empty->show(m_search->text().trimmed().isEmpty() ? QStringLiteral("No Users Yet\nInvite Someone… makes a link to join the network with.") : QStringLiteral("No Users Found"), m_table->model()->rowCount() == 0);
        may(m_invite, m_net.isPersonal() ? QString() : QStringLiteral("This key can't invite people. One that starts with tskey-api- can."));
    }

private:
    static QStandardItem* state(const QString& text, const char* tone)
    {
        QStandardItem* it = cell(text);
        it->setData(QLatin1String(tone), kMoreRole);
        return it;
    }
    core::ts::User find(const QString& id) const
    {
        for (const core::ts::User& one : m_net.users())
            if (one.id == id) return one;
        return {};
    }
    QString whyNot(const core::ts::User& u) const
    {
        return u.role == QLatin1String("owner") ? QStringLiteral("The owner can't be changed here.")
               : u.type == QLatin1String("shared") ? QStringLiteral("Not a member: a machine was shared with them.") : m_net.whyNot("users");
    }
    void remove(const QString& id)
    {
        if (id.startsWith(QLatin1String("invite:")))
            return open(tsdialogs::sure({QStringLiteral("Cancel the Invite?"), QStringLiteral("Its link doesn't work any more after that."), QStringLiteral("Cancel the Invite")},
                                        [this, id](Tailnet::Done done) { m_net.cancelInvite(id.mid(7), done); }, this), QStringLiteral("The invite is cancelled."));
        const core::ts::User u = find(id);
        if (u.id.isEmpty() || !whyNot(u).isEmpty()) return;
        open(tsdialogs::sure(core::ts::askRemove(u), [this, id](Tailnet::Done done) { m_net.userAction(id, "delete", done); }, this), QStringLiteral("%1 is removed.").arg(u.shown()));
    }
    QMenu* userMenu(const QString& id)
    {
        auto* m = new QMenu(this);
        m->setToolTipsVisible(true);
        auto add = [this, m](QMenu* to, const QString& text, const QString& why, std::function<void()> run) {
            QAction* a = to->addAction(text, this, std::move(run));
            menus::setAvailable(a, why.isEmpty(), why);
            return a;
        };
        if (id.startsWith(QLatin1String("invite:"))) {
            core::ts::Invite i;
            for (const core::ts::Invite& one : m_net.invites())
                if (one.id == id.mid(7)) i = one;
            add(m, QStringLiteral("Copy Link"), i.url.isEmpty() ? QStringLiteral("Tailscale didn't say the link.") : QString(), [this, i] { copy(i.url, QStringLiteral("the link")); });
            add(m, QStringLiteral("Cancel the Invite…"), QString(), [this, id] { remove(id); });
            return m;
        }
        const core::ts::User u = find(id);
        const QString name = u.shown(), why = whyNot(u);
        add(m, QStringLiteral("Copy Email"), u.login.isEmpty() ? QStringLiteral("It isn't known.") : QString(), [this, u] { copy(u.login); });
        m->addSeparator();
        QMenu* role = m->addMenu(QStringLiteral("Role"));
        for (const auto& r : core::ts::roles()) {
            if (r.first == QLatin1String("owner")) continue;
            QAction* a = role->addAction(r.second, this, [this, u, name, r] { m_net.setRole(u.id, r.first, told(QStringLiteral("The role of %1 is now %2.").arg(name, r.second))); });
            a->setCheckable(true);
            a->setChecked(r.first == u.role);
        }
        menus::setAvailable(role->menuAction(), why.isEmpty(), why);
        if (u.status == QLatin1String("needs-approval"))
            add(m, QStringLiteral("Approve"), why, [this, u, name] { m_net.userAction(u.id, "approve", told(QStringLiteral("%1 may join.").arg(name))); });
        if (u.status == QLatin1String("suspended"))
            add(m, QStringLiteral("Restore"), why, [this, u, name] { m_net.userAction(u.id, "restore", told(QStringLiteral("%1 is back in the network.").arg(name))); });
        else
            add(m, QStringLiteral("Suspend…"), why, [this, u, name] {
                open(tsdialogs::sure(core::ts::askSuspend(u), [this, id = u.id](Tailnet::Done done) { m_net.userAction(id, "suspend", done); }, this),
                     QStringLiteral("%1 is suspended.").arg(name));
            });
        add(m, QStringLiteral("Remove…"), why, [this, id] { remove(id); });
        return m;
    }

    ListTable* m_table;
    QStandardItemModel* m_model;
    EmptyText* m_empty;
    QLineEdit* m_search;
    QPushButton* m_invite;
};

// ---------------------------------------------------------------------------------------------------------------
// Access rules

class RulesTab : public TailTab {
public:
    RulesTab(Tailnet& net, Settings& s) : TailTab(net, s, QStringLiteral("Access rules: which machine may reach which. With a key, they are shown and changed here."), {Tailnet::Rules})
    {
        CardBoard* cards = board(QStringLiteral("tailscale_rules"));
        QVBoxLayout* v = nullptr;
        cards->add(CardBoard::Left, QStringLiteral("ACCESS RULES"), &v);
        v->addWidget(note(QStringLiteral("Which machine may reach which, and who may use Tailscale SSH. It's the same text as on the website, comments included.")));
        m_edit = new QPlainTextEdit;
        m_edit->setLineWrapMode(QPlainTextEdit::NoWrap);
        m_edit->setTabStopDistance(m_edit->fontMetrics().horizontalAdvance(QLatin1Char(' ')) * 4);
        v->addWidget(m_edit, 1);
        m_result = new QLabel;
        m_result->setWordWrap(true);
        m_result->setTextFormat(Qt::PlainText);
        m_result->setTextInteractionFlags(Qt::TextSelectableByMouse);
        m_result->setMinimumHeight(m_result->fontMetrics().lineSpacing());   // its line is there from the start: the text above it doesn't move
        v->addWidget(m_result);
        auto* row = new QHBoxLayout;
        m_save = new QPushButton(QStringLiteral("Save"));
        m_save->setObjectName(QStringLiteral("primary"));
        m_check = new QPushButton(QStringLiteral("Check"));
        m_check->setToolTip(QStringLiteral("Asks Tailscale whether the text is right, and runs the tests in it. Nothing changes."));
        m_undo = new QPushButton(QStringLiteral("Undo Changes"));
        m_undo->setToolTip(QStringLiteral("Back to the rules as Tailscale has them."));
        auto* help = new QToolButton;
        help->setObjectName(QStringLiteral("link"));
        help->setText(QStringLiteral("How Rules Are Written"));
        row->addWidget(m_save);
        row->addWidget(m_check);
        row->addWidget(m_undo);
        row->addWidget(help);
        row->addStretch();
        v->addLayout(row);
        cards->finish({QStringLiteral("ACCESS RULES")});
        connect(m_edit, &QPlainTextEdit::textChanged, this, [this] {
            if (!m_filling) {
                m_result->clear();
                buttons();
            }
        });
        connect(m_check, &QPushButton::clicked, this, [this] {
            busy(QStringLiteral("Asking Tailscale…"));
            m_net.checkRules(m_edit->toPlainText(), [this](bool ok, const QString& text) { result(ok ? QStringLiteral("✓ Tailscale found no mistakes. Nothing is saved yet.") : text, ok ? "ok" : "err"); });
        });
        connect(m_save, &QPushButton::clicked, this, [this] {
            busy(QStringLiteral("Saving…"));
            const QString text = m_edit->toPlainText();
            m_net.saveRules(text, m_tag, [this, text](bool ok, const QString& error) {
                if (ok) {
                    m_base = text;
                    m_tag = m_net.rulesTag();
                }
                result(ok ? QStringLiteral("✓ Saved. The rules count from now on.") : error, ok ? "ok" : "err");
                if (ok) fill();
            });
        });
        connect(m_undo, &QPushButton::clicked, this, [this] {
            m_base = m_net.rules();
            m_tag = m_net.rulesTag();
            put(m_base);
            m_result->clear();
            load();
        });
        connect(help, &QToolButton::clicked, this, [] { QDesktopServices::openUrl(QUrl(QStringLiteral("https://tailscale.com/kb/1337/policy-syntax"))); });
    }
    bool unsaved() const override { return !m_base.isNull() && m_edit->toPlainText() != m_base; }

protected:
    void fill() override
    {
        // What's typed and not saved yet stays, whatever comes.
        const QString now = m_net.rules();
        if (!unsaved()) {
            if (m_base.isNull() || now != m_base) put(now);
            m_base = m_edit->toPlainText();
            m_tag = m_net.rulesTag();
        } else if (now != m_base && !m_busy && now != m_edit->toPlainText()) {
            result(QStringLiteral("The rules were changed somewhere else in the meantime. Undo Changes shows those."), "warn");
        }
        buttons();
    }

private:
    void put(const QString& text)
    {
        m_filling = true;
        m_edit->setPlainText(text);
        m_filling = false;
    }
    void busy(const QString& text)
    {
        m_busy = true;
        show(text, "");
        buttons();
    }
    void result(const QString& text, const char* tone)
    {
        m_busy = false;
        show(text, tone);
        buttons();
    }
    void show(const QString& text, const char* tone)
    {
        m_result->setText(text);
        m_result->setProperty("tone", QLatin1String(tone));
        m_result->style()->unpolish(m_result);
        m_result->style()->polish(m_result);
    }
    void buttons()
    {
        const QString why = m_net.whyNot("policy_file");
        const QString wait = m_busy ? QStringLiteral("Asking Tailscale…") : QString();
        const QString same = unsaved() ? QString() : QStringLiteral("Nothing was changed.");
        m_edit->setReadOnly(!why.isEmpty() || m_busy);
        may(m_save, !why.isEmpty() ? why : !wait.isEmpty() ? wait : same);
        may(m_check, !why.isEmpty() ? why : wait, QStringLiteral("Asks Tailscale whether the text is right, and runs the tests in it. Nothing changes."));
        may(m_undo, !wait.isEmpty() ? wait : same, QStringLiteral("Back to the rules as Tailscale has them."));
    }

    QPlainTextEdit* m_edit;
    QLabel* m_result;
    QPushButton *m_save, *m_check, *m_undo;
    QString m_base;                       // the text as it was read, or saved
    QByteArray m_tag;                     // Tailscale's mark of just that text
    bool m_filling = false, m_busy = false;
};

// ---------------------------------------------------------------------------------------------------------------
// Change log

class LogTab : public TailTab {
public:
    LogTab(Tailnet& net, Settings& s) : TailTab(net, s, QStringLiteral("Change log: what was changed in the network, when and by whom. A key shows it here."), {Tailnet::Log})
    {
        CardBoard* cards = board(QStringLiteral("tailscale_log"));
        QVBoxLayout* v = nullptr;
        cards->add(CardBoard::Left, QStringLiteral("CHANGE LOG"), &v);
        auto* top = new QHBoxLayout;
        auto* filter = new TextFilter(this);
        m_search = searchField(QStringLiteral("Search the Changes"));
        m_days = new QComboBox;
        for (const auto& d : {qMakePair(1, "The Last Day"), qMakePair(7, "The Last 7 Days"), qMakePair(30, "The Last 30 Days"), qMakePair(90, "The Last 90 Days")})
            m_days->addItem(QLatin1String(d.second), d.first);
        m_days->setCurrentIndex(m_days->findData(net.logDays()));
        top->addWidget(m_search, 1000);
        top->addWidget(m_days);
        top->addStretch(1);
        v->addLayout(top);
        m_table = table(this, {QStringLiteral("When"), QStringLiteral("Who"), QStringLiteral("What"), QStringLiteral("On"), QStringLiteral("Details")}, &m_model, filter);
        m_table->setColumns({QStringLiteral("tailscale_log"), {170, 150, 240, 170, 300}, 4, 180, 50, 0, Qt::DescendingOrder, {0, 90, 130, 90, 0}, {1, 4}}, &s.tailscaleLogTableState, &s.tablesKeepWidths);
        keep(m_table);
        m_empty = new EmptyText(m_table);
        v->addWidget(m_table, 1);
        connect(m_search, &QLineEdit::textChanged, this, [this, filter](const QString& t) {
            filter->look(t.trimmed());
            fill();
        });
        cards->finish({QStringLiteral("CHANGE LOG")});
        connect(m_days, &QComboBox::currentIndexChanged, this, [this] { m_net.setLogDays(m_days->currentData().toInt()); });
    }
    void resetView() override
    {
        TailTab::resetView();
        m_table->resetColumns();
    }
    void saveState() override { m_table->keepState(); }
    void focusSearch() override { m_search->setFocus(Qt::ShortcutFocusReason); }

protected:
    void fill() override
    {
        QList<QList<QStandardItem*>> rows;
        for (const core::ts::LogEntry& e : m_net.log()) {
            QStandardItem* at = cell(dateText(e.time), dateKey(e.time));
            at->setData(dateKey(e.time) + e.who + e.what + e.on, kIdRole);
            QStandardItem* details = cell(e.detailText());
            details->setToolTip(e.detailText());
            rows << QList<QStandardItem*>{at, cell(e.who), cell(e.what), cell(e.on), details};
        }
        refill(m_table, m_model, rows);
        const QString problem = m_net.problem(Tailnet::Log);
        m_empty->show(!problem.isEmpty() ? problem : rows.isEmpty() ? QStringLiteral("Nothing Was Changed in This Time") : QStringLiteral("No Changes Found"), m_table->model()->rowCount() == 0);
    }

private:
    ListTable* m_table;
    QStandardItemModel* m_model;
    EmptyText* m_empty;
    QLineEdit* m_search;
    QComboBox* m_days;
};

// ---------------------------------------------------------------------------------------------------------------
// Settings

class SettingsTab : public TailTab {
public:
    SettingsTab(Tailnet& net, Settings& s)
        : TailTab(net, s, QStringLiteral("Settings of the whole network: approval, updates, how long a sign-in lasts, keys and webhooks. With a key, they are shown and changed here."),
                  {Tailnet::Options, Tailnet::Keys, Tailnet::Webhooks})
    {
        CardBoard* cards = board(QStringLiteral("tailscale_settings"));
        QVBoxLayout* b = nullptr;
        cards->add(CardBoard::Left, QStringLiteral("MACHINES"), &b);
        settingsOf(b, "Machines");
        auto* row = new QHBoxLayout;
        row->addWidget(new QLabel(QStringLiteral("A Sign-In Lasts")));
        m_days = new DaysBox(QStringLiteral("A Sign-In Lasts"), {30, 60, 90, 180}, 180, 180);
        row->addWidget(m_days);
        row->addStretch();
        b->addLayout(row);
        b->addWidget(note(QStringLiteral("After that somebody signs in on the machine again. For a server, Sign-In Never Ends in its menu is the better way.")));
        cards->add(CardBoard::Left, QStringLiteral("USERS"), &b);
        settingsOf(b, "Users");
        cards->add(CardBoard::Left, QStringLiteral("NETWORK"), &b);
        settingsOf(b, "Network");

        cards->add(CardBoard::Right, QStringLiteral("KEYS"), &b);
        b->addWidget(note(QStringLiteral("Auth keys sign machines in without a browser. Access tokens and trust credentials let programs such as this one look at the network.")));
        m_keys = table(this, {QStringLiteral("Kind"), QStringLiteral("Description"), QStringLiteral("Made"), QStringLiteral("Ends"), QStringLiteral("What It May Do")}, &m_keyModel);
        m_keys->setColumns({QStringLiteral("tailscale_keys"), {180, 110, 90, 100, 260}, 4, 200, 50, 0, Qt::AscendingOrder, {0, 80, 0, 0, 0}, {2, 1, 4}}, &s.tailscaleKeysTableState, &s.tablesKeepWidths);
        m_keys->setMinimumHeight(170);
        m_keys->setContextMenuPolicy(Qt::CustomContextMenu);
        keep(m_keys);
        m_keysEmpty = new EmptyText(m_keys);
        b->addWidget(m_keys);
        auto* keyRow = new QHBoxLayout;
        m_makeKey = new QPushButton(QStringLiteral("Make an Auth Key…"));
        m_removeKey = new QPushButton(QStringLiteral("Remove…"));
        auto* site = new QToolButton;
        site->setObjectName(QStringLiteral("link"));
        site->setText(QStringLiteral("Make Other Kinds on the Website"));
        keyRow->addWidget(m_makeKey);
        keyRow->addWidget(m_removeKey);
        keyRow->addWidget(site);
        keyRow->addStretch();
        b->addLayout(keyRow);

        cards->add(CardBoard::Right, QStringLiteral("WEBHOOKS"), &b);
        b->addWidget(note(QStringLiteral("Tailscale sends a message to an address of yours (Discord, Slack or a program) when something happens in your network.")));
        m_hookRows = new QWidget;
        auto* l = new QVBoxLayout(m_hookRows);
        l->setContentsMargins(0, 0, 0, 0);
        l->setSpacing(6);
        b->addWidget(m_hookRows);
        m_addHook = new QPushButton(QStringLiteral("Add a Webhook…"));
        b->addWidget(m_addHook, 0, Qt::AlignLeft);
        cards->cards()->setMain(QStringLiteral("KEYS"));
        cards->cards()->setEven(true);
        cards->finish({QStringLiteral("KEYS")});

        connect(m_days, &DaysBox::picked, this, [this](int days) { option("devicesKeyDurationDays", days, QStringLiteral("A new sign-in lasts %1 now.").arg(core::fmt::countOf(days, QStringLiteral("day"), QStringLiteral("days")))); });
        connect(site, &QToolButton::clicked, this, [] { QDesktopServices::openUrl(QUrl(Tailnet::page("settings/keys"))); });
        connect(m_makeKey, &QPushButton::clicked, this, [this] {
            AskDialog* d = tsdialogs::authKey(m_net, this);
            connect(d, &AskDialog::worked, this, [this](const QString& key) {
                tsdialogs::once(QStringLiteral("The New Auth Key"), QStringLiteral("Copy it now: Tailscale shows it only this once."), key, this, QStringLiteral("tailscale up --auth-key=%1"))->open();
            });
            open(d, QStringLiteral("The auth key is made."));
        });
        connect(m_removeKey, &QPushButton::clicked, this, [this] { removeKey(); });
        connect(m_keys->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] { keyButtons(); });
        onKeys(m_keys, {}, [this] { removeKey(); });
        connect(m_keys, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
            if (rowFor(m_keys, pos) < 0) return;
            QMenu m(this);
            m.setToolTipsVisible(true);
            const QString why = whyNotRemove();
            menus::setAvailable(m.addAction(QStringLiteral("Remove…"), this, [this] { removeKey(); }), why.isEmpty(), why);
            menus::giveIcons(&m);
            m.exec(m_keys->viewport()->mapToGlobal(pos));
        });
        connect(m_addHook, &QPushButton::clicked, this, [this] {
            AskDialog* d = tsdialogs::webhook(m_net, this);
            connect(d, &AskDialog::worked, this, [this](const QString& secret) {
                if (!secret.isEmpty())
                    tsdialogs::once(QStringLiteral("The Webhook's Secret"), QStringLiteral("A program can tell with it that a message really comes from Tailscale. It's shown only this once; "
                                                                                          "Discord and Slack don't need it."), secret, this)->open();
            });
            open(d, QStringLiteral("The webhook is added."));
        });
    }
    void resetView() override
    {
        TailTab::resetView();
        m_keys->resetColumns();
    }
    void saveState() override { m_keys->keepState(); }

protected:
    void fill() override
    {
        const QJsonObject o = m_net.options();
        for (const Box& one : std::as_const(m_boxes)) {
            const QSignalBlocker quiet(one.box);
            const QJsonValue v = o.value(QLatin1String(one.name));
            one.box->setChecked(v.toBool());
            may(one.box, v.isBool() ? why(one.scope) : core::ts::kOptionUnknown);
        }
        for (const Choice& one : std::as_const(m_choices)) {
            const QSignalBlocker quiet(one.box);
            const QJsonValue v = o.value(QLatin1String(one.name));
            const int i = one.box->findData(v.toString());
            one.box->setCurrentIndex(i);
            may(one.box, v.isString() ? why(one.scope) : core::ts::kOptionUnknown);
        }
        const int days = o.value(QLatin1String("devicesKeyDurationDays")).toInt(180);
        if (days != m_days->days() && !m_busy) m_days->setDays(days);
        may(m_days, why("feature_settings"));

        QList<QList<QStandardItem*>> rows;
        const QString own = m_net.key().section(QLatin1Char('-'), 2, 2);
        for (const core::ts::Key& k : m_net.keys()) {
            QStandardItem* kind = cell(k.kindText() + (k.id == own ? QStringLiteral(" (This App's)") : QString()));
            kind->setData(k.id, kIdRole);
            QStandardItem *about = cell(k.description), *may = cell(k.traits());
            about->setToolTip(k.description);
            may->setToolTip(k.traits());
            rows << QList<QStandardItem*>{kind, about, cell(dayOf(k.created), dateKey(k.created)),
                                          cell(k.over() ? QStringLiteral("Ended") : k.expires.isValid() ? dayOf(k.expires) : QStringLiteral("Never"), k.expires.isValid() ? dateKey(k.expires) : QStringLiteral("9")), may};
        }
        refill(m_keys, m_keyModel, rows);
        const QString problem = m_net.problem(Tailnet::Keys);
        m_keysEmpty->show(!problem.isEmpty() ? problem : m_net.isLoading(Tailnet::Keys) ? QStringLiteral("Asking Tailscale…") : QStringLiteral("No Keys"), rows.isEmpty());
        may(m_makeKey, m_net.whyNot("auth_keys"));
        keyButtons();
        hooks();
    }

private:
    struct Box {
        QCheckBox* box;
        const char *name, *scope;
    };
    struct Choice {
        QComboBox* box;
        const char *name, *scope;
    };
    QString why(const char* scope) const { return m_busy ? QStringLiteral("Asking Tailscale…") : m_net.whyNot(scope); }

    void settingsOf(QVBoxLayout* b, const char* group)
    {
        for (const core::ts::Option& o : core::ts::options()) {
            if (qstrcmp(o.group, group) != 0) continue;
            if (o.choices.isEmpty()) {
                auto* c = new QCheckBox(o.title);
                withNote(b, c, note(o.about));
                m_boxes << Box{c, o.name, o.scope};
                connect(c, &QCheckBox::clicked, this, [this, o](bool on) { option(o.name, on, QStringLiteral("%1: %2.").arg(o.title, on ? QStringLiteral("on") : QStringLiteral("off"))); });
            } else {
                auto* c = new QComboBox;
                for (const auto& one : o.choices) c->addItem(one.second, one.first);
                auto* row = new WrapRow;
                row->addWidget(new QLabel(o.title));
                row->addWidget(c);
                b->addLayout(row);
                m_choices << Choice{c, o.name, o.scope};
                connect(c, &QComboBox::activated, this, [this, c, o] { option(o.name, c->currentData().toString(), QStringLiteral("%1: %2.").arg(o.title, c->currentText())); });
            }
        }
    }
    void option(const char* name, const QJsonValue& value, const QString& done)
    {
        m_busy = true;
        m_net.setOption(QLatin1String(name), value, [this, say = told(done)](bool ok, const QString& text) {
            m_busy = false;
            say(ok, text);
            fill();                  // as Tailscale has it, also when it said no
        });
        fill();
    }
    core::ts::Key chosen() const
    {
        const QString id = selectedIds(m_keys).value(0);
        for (const core::ts::Key& k : m_net.keys())
            if (k.id == id) return k;
        return {};
    }
    QString whyNotRemove() const
    {
        const core::ts::Key k = chosen();
        if (k.id.isEmpty()) return QStringLiteral("Click a key in the list first.");
        return m_net.whyNot(k.kind == QLatin1String("auth") ? "auth_keys" : k.kind == QLatin1String("api") ? "api_access_tokens" : "oauth_keys");
    }
    void keyButtons() { may(m_removeKey, whyNotRemove()); }
    void removeKey()
    {
        const core::ts::Key k = chosen();
        if (!whyNotRemove().isEmpty()) return;
        const QString own = m_net.key().section(QLatin1Char('-'), 2, 2);
        open(tsdialogs::sure(core::ts::askRemove(k, k.id == own), [this, id = k.id](Tailnet::Done done) { m_net.removeKey(id, done); }, this),
             QStringLiteral("The key is removed."));
    }
    void hooks()
    {
        const QString no = m_net.whyNot("webhooks"), problem = m_net.problem(Tailnet::Webhooks);
        may(m_addHook, no);
        QList<LinkRow> rows;
        for (const core::ts::Webhook& w : m_net.webhooks()) {
            rows << LinkRow{w.host(), core::ts::eventsText(w.events), {}, w.id, {{QStringLiteral("Send a Test"), [this, w] {
                m_net.testWebhook(w.id, told(QStringLiteral("A test message is on its way to %1.").arg(w.host())));
            }}, {QStringLiteral("Remove…"), [this, w] {
                open(tsdialogs::sure(core::ts::askRemove(w), [this, id = w.id](Tailnet::Done done) { m_net.removeWebhook(id, done); }, this), QStringLiteral("The webhook is removed."));
            }}}};
        }
        linkRows(m_hookRows, rows, problem.isEmpty() ? QStringLiteral("None yet.") : problem, no);
    }

    QList<Box> m_boxes;
    QList<Choice> m_choices;
    DaysBox* m_days;
    ListTable* m_keys;
    QStandardItemModel* m_keyModel;
    EmptyText* m_keysEmpty;
    QPushButton *m_makeKey, *m_removeKey, *m_addHook;
    QWidget* m_hookRows;
    bool m_busy = false;
};

}  // namespace

namespace tailtabs {
TailTab* services(Tailnet& net, Settings& s) { return new ServicesTab(net, s); }
TailTab* dns(Tailnet& net, Settings& s) { return new DnsTab(net, s); }
TailTab* users(Tailnet& net, Settings& s) { return new UsersTab(net, s); }
TailTab* rules(Tailnet& net, Settings& s) { return new RulesTab(net, s); }
TailTab* log(Tailnet& net, Settings& s) { return new LogTab(net, s); }
TailTab* settings(Tailnet& net, Settings& s) { return new SettingsTab(net, s); }
}  // namespace tailtabs
