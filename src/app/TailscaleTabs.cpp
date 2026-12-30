#include "TailscaleTabs.h"

#include "CardBoard.h"

#include "MenuHelp.h"
#include "PageTable.h"
#include "TailscaleDialogs.h"
#include "WrapRow.h"
#include "core/Format.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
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
    m_notice = new QWidget;
    auto* n = new QVBoxLayout(m_notice);
    n->setSpacing(14);
    n->addStretch(2);
    m_noticeText = new QLabel;
    m_noticeText->setObjectName(QStringLiteral("emptyText"));
    m_noticeText->setAlignment(Qt::AlignCenter);
    m_noticeText->setWordWrap(true);
    m_noticeText->setTextFormat(Qt::PlainText);
    n->addWidget(m_noticeText);
    m_noticeButton = new QPushButton;
    n->addWidget(m_noticeButton, 0, Qt::AlignHCenter);
    n->addStretch(3);
    v->addWidget(m_notice, 1);
    m_notice->hide();
    connect(m_noticeButton, &QPushButton::clicked, this, [this] {
        if (m_net.hasKey()) load();
        else emit keyWanted();
    });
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

void TailTab::refresh()
{
    QString text, button;
    if (!m_needsKey.isEmpty()) {
        const Tailnet::Part first = m_parts.first();
        if (!m_net.hasKey()) {
            text = m_needsKey;
            button = QStringLiteral("Connect With a Key…");
        } else if (!m_net.has(first)) {
            const QString problem = m_net.problem(first);
            text = m_net.isLoading(first) || problem.isEmpty() ? QStringLiteral("Asking Tailscale…") : problem;
            if (!m_net.isLoading(first) && !problem.isEmpty()) button = QStringLiteral("Try Again");
        }
    }
    m_noticeText->setText(text);
    m_noticeButton->setText(button);
    m_noticeButton->setObjectName(m_net.hasKey() ? QString() : QStringLiteral("primary"));
    m_noticeButton->style()->unpolish(m_noticeButton);
    m_noticeButton->style()->polish(m_noticeButton);
    m_noticeButton->setVisible(!button.isEmpty());
    m_notice->setVisible(!text.isEmpty());
    m_content->setVisible(text.isEmpty());
    if (text.isEmpty()) fill();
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

QString dateText(const QDateTime& t) { return t.isValid() ? QLocale::system().toString(t.toLocalTime(), QLocale::ShortFormat) : QString(); }
QString dayOf(const QDateTime& t) { return t.isValid() ? QLocale::system().toString(t.toLocalTime().date(), QLocale::ShortFormat) : QString(); }
QString dateKey(const QDateTime& t) { return t.isValid() ? t.toUTC().toString(Qt::ISODateWithMs) : QString(); }

void may(QWidget* w, const QString& whyNot, const QString& usual = QString())
{
    w->setEnabled(whyNot.isEmpty());
    w->setToolTip(whyNot.isEmpty() ? usual : whyNot);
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

// ---------------------------------------------------------------------------------------------------------------
// Services

class ServicesTab : public TailTab {
public:
    ServicesTab(Tailnet& net, Settings& s)
        : TailTab(net, s, QStringLiteral("Services give something your machines offer a name and an address of its own, whichever machine runs it. "
                                         "A key shows them here."), {Tailnet::Services})
    {
        CardBoard* cards = board(QStringLiteral("tailscale_services"));
        QVBoxLayout* v = nullptr;
        cards->add(CardBoard::Left, QStringLiteral("SERVICES"), &v);
        auto* top = new QHBoxLayout;
        top->addWidget(note(QStringLiteral("A service has a name and an address of its own, whichever machine runs it: jellyfin instead of media:8096.")), 1);
        m_add = new QPushButton(QStringLiteral("Add a Service…"));
        m_add->setObjectName(QStringLiteral("primary"));
        top->addWidget(m_add, 0, Qt::AlignTop);
        v->addLayout(top);
        m_table = table(this, {QStringLiteral("Service"), QStringLiteral("Address"), QStringLiteral("Ports"), QStringLiteral("Tags"), QStringLiteral("Comment")}, &m_model);
        m_table->setColumns({QStringLiteral("tailscale_services"), {220, 150, 130, 160, 260}, 4, 160, 50, 0, Qt::AscendingOrder, {110, 0, 80, 80, 0}},
                            &s.tailscaleServicesTableState, &s.tablesKeepWidths);
        m_table->setContextMenuPolicy(Qt::CustomContextMenu);
        keep(m_table);
        m_empty = new EmptyText(m_table);
        v->addWidget(m_table, 1);
        cards->finish({QStringLiteral("SERVICES")});
        connect(m_add, &QPushButton::clicked, this, [this] { open(tsdialogs::service(m_net, {}, this), QStringLiteral("The service is added.")); });
        connect(m_table, &QAbstractItemView::doubleClicked, this, [this](const QModelIndex& i) {
            if (m_net.whyNot("services").isEmpty()) change(i.siblingAtColumn(0).data(kIdRole).toString());
        });
        connect(m_table, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
            const int row = rowFor(m_table, pos);
            if (row < 0) return;
            const QString id = m_table->model()->index(row, 0).data(kIdRole).toString();
            const core::ts::Service s = find(id);
            QMenu m(this);
            m.setToolTipsVisible(true);
            const QString why = m_net.whyNot("services");
            m.addAction(QStringLiteral("Copy Address"), this, [s] { QApplication::clipboard()->setText(s.addresses.value(0)); });
            m.addAction(QStringLiteral("Copy Name"), this, [s] { QApplication::clipboard()->setText(QString(s.name).remove(QLatin1String("svc:"))); });
            m.addSeparator();
            menus::setAvailable(m.addAction(QStringLiteral("Change…"), this, [this, id] { change(id); }), why.isEmpty(), why);
            menus::setAvailable(m.addAction(QStringLiteral("Remove…"), this, [this, s] {
                open(tsdialogs::sure(core::ts::askRemove(s), [this, name = s.name](Tailnet::Done done) { m_net.removeService(name, done); }, this),
                     QStringLiteral("%1 is removed.").arg(s.shown()));
            }), why.isEmpty(), why);
            m.exec(m_table->viewport()->mapToGlobal(pos));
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
            rows << QList<QStandardItem*>{name, cell(s.addresses.value(0), addressKey(s.addresses.value(0))), cell(core::ts::withoutPrefix(s.ports, "tcp:")), cell(core::ts::withoutPrefix(s.tags, "tag:")), cell(s.comment)};
        }
        refill(m_table, m_model, rows);
        m_empty->show(QStringLiteral("No Services Yet"), rows.isEmpty());
        may(m_add, m_net.whyNot("services"));
    }

private:
    core::ts::Service find(const QString& name) const
    {
        for (const core::ts::Service& s : m_net.services())
            if (s.name == name) return s;
        return {};
    }
    void change(const QString& name) { open(tsdialogs::service(m_net, find(name), this), QStringLiteral("The service is saved.")); }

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
        : TailTab(net, s, QStringLiteral("How your machines find each other by name, and who is asked for all other names. A key shows and changes it here."), {Tailnet::Dns, Tailnet::Options})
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
        site->setText(QStringLiteral("Pick Another on the Website"));
        site->setToolTip(QStringLiteral("Tailscale offers new names only on its website."));
        row->addWidget(site);
        row->addStretch();
        b->addLayout(row);
        m_magic = new QCheckBox(QStringLiteral("MagicDNS: Reach Machines by Their Names"));
        b->addWidget(m_magic);
        b->addWidget(note(QStringLiteral("On: http://media:8096 works on every machine, without its address.")));
        m_https = new QCheckBox(QStringLiteral("HTTPS Certificates for Your Machines' Names"));
        b->addWidget(m_https);
        b->addWidget(note(QStringLiteral("Lets a machine get a real certificate for its name (tailscale cert, tailscale serve). The names of those machines are then in the public "
                                         "list of certificates.")));
        cards->add(CardBoard::Left, QStringLiteral("NAMESERVERS"), &b);
        b->addWidget(note(QStringLiteral("Who is asked for the names of the internet.")));
        m_servers = b;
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
                                 }, this),
                 QStringLiteral("The nameserver is added."));
        });
        m_addServer->setMenu(known);

        cards->add(CardBoard::Right, QStringLiteral("NAMESERVERS FOR CERTAIN DOMAINS"), &b);
        b->addWidget(note(QStringLiteral("Names that end in one of these are asked of their own server, for example a home network's.")));
        m_splitRows = new QWidget;
        b->addWidget(m_splitRows);
        m_addSplit = new QPushButton(QStringLiteral("Add a Domain…"));
        b->addWidget(m_addSplit, 0, Qt::AlignLeft);
        cards->add(CardBoard::Right, QStringLiteral("SEARCH DOMAINS"), &b);
        b->addWidget(note(QStringLiteral("Tried at the end of a short name: with example.org here, \"wiki\" finds wiki.example.org.")));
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
                                 }, this),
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
        set(m_override, d.overrideLocal, !why.isEmpty() ? why : d.nameservers.isEmpty() ? QStringLiteral("Add a nameserver first.") : QString());
        const bool known = m_net.has(Tailnet::Options);
        set(m_https, m_net.options().value(QLatin1String("httpsEnabled")).toBool(),
            !known ? QStringLiteral("Tailscale hasn't said yet whether it's on.") : m_net.whyNot("networking_settings"));
        may(m_addServer, why);
        may(m_addSplit, why);
        may(m_addSearch, why);
        rows(m_serverRows, d.nameservers.size(), QStringLiteral("None: every machine asks its own."), why,
             [&](int i) { return d.nameservers.at(i).address + (d.nameservers.at(i).withExitNode ? QStringLiteral(" (also with an exit node)") : QString()); },
             [this](int i) {
                 Dns n = m_net.dns();
                 if (i >= n.nameservers.size()) return;
                 const QString gone = n.nameservers.takeAt(i).address;
                 if (n.nameservers.isEmpty()) n.overrideLocal = false;
                 save(n, QStringLiteral("%1 isn't asked any more.").arg(gone));
             });
        rows(m_splitRows, d.split.size(), QStringLiteral("None."), why,
             [&](int i) { return core::ts::splitText(d.split.at(i)); },
             [this](int i) {
                 Dns n = m_net.dns();
                 if (i >= n.split.size()) return;
                 const QString gone = n.split.takeAt(i).first;
                 save(n, QStringLiteral("%1 has no nameserver of its own any more.").arg(gone));
             });
        rows(m_searchRows, d.searchPaths.size(), QStringLiteral("None."), why, [&](int i) { return d.searchPaths.at(i); },
             [this](int i) {
                 Dns n = m_net.dns();
                 if (i >= n.searchPaths.size()) return;
                 const QString gone = n.searchPaths.takeAt(i);
                 save(n, QStringLiteral("%1 isn't a search domain any more.").arg(gone));
             });
    }

private:
    static void set(QCheckBox* b, bool on, const QString& why)
    {
        const QSignalBlocker quiet(b);
        b->setChecked(on);
        may(b, why);
    }
    static void rows(QWidget* holder, qsizetype n, const QString& none, const QString& why, const std::function<QString(int)>& text, const std::function<void(int)>& remove)
    {
        while (QLayoutItem* it = holder->layout()->takeAt(0)) {
            if (it->widget()) {
                it->widget()->setParent(nullptr);
                it->widget()->deleteLater();
            }
            delete it;
        }
        if (n == 0) holder->layout()->addWidget(note(none));
        for (int i = 0; i < n; ++i) {
            auto* row = new QWidget;
            auto* h = new QHBoxLayout(row);
            h->setContentsMargins(0, 0, 0, 0);
            h->setSpacing(12);
            auto* l = new QLabel(text(i));
            l->setTextFormat(Qt::PlainText);
            l->setTextInteractionFlags(Qt::TextSelectableByMouse);
            h->addWidget(l);
            auto* x = new QToolButton;
            x->setObjectName(QStringLiteral("link"));
            x->setText(QStringLiteral("Remove"));
            may(x, why);
            QObject::connect(x, &QToolButton::clicked, holder, [remove, i] { remove(i); });
            h->addWidget(x);
            h->addStretch();
            holder->layout()->addWidget(row);
        }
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
        auto* f = new QFormLayout;
        auto* domain = new QLineEdit;
        domain->setPlaceholderText(QStringLiteral("example.org"));
        auto* server = new QLineEdit;
        server->setPlaceholderText(QStringLiteral("192.168.1.1"));
        f->addRow(QStringLiteral("Names That End in"), domain);
        f->addRow(QStringLiteral("Are Asked of"), server);
        d->body()->addLayout(f);
        auto check = [=] {
            const QString a = core::ts::domainProblem(domain->text().trimmed()), b = core::ts::resolverProblem(server->text().trimmed());
            d->setReady(a.isEmpty() && b.isEmpty(), a.isEmpty() ? b : a);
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

    QLabel* m_name;
    QCheckBox *m_magic, *m_https, *m_override;
    QVBoxLayout* m_servers;
    QWidget *m_serverRows, *m_splitRows, *m_searchRows;
    QToolButton* m_addServer;
    QPushButton *m_addSplit, *m_addSearch;
    bool m_busy = false;
};

// ---------------------------------------------------------------------------------------------------------------
// Users

class UsersTab : public TailTab {
public:
    UsersTab(Tailnet& net, Settings& s) : TailTab(net, s, QStringLiteral("Who is in your network, and what they may do. A key shows it here."), {Tailnet::Users, Tailnet::Invites})
    {
        CardBoard* cards = board(QStringLiteral("tailscale_users"));
        QVBoxLayout* v = nullptr;
        cards->add(CardBoard::Left, QStringLiteral("USERS"), &v);
        auto* top = new QHBoxLayout;
        auto* filter = new TextFilter(this);
        m_search = searchField(QStringLiteral("Search by name, email, role"));
        top->addWidget(m_search, 10);
        top->addStretch(1);
        m_invite = new QPushButton(QStringLiteral("Invite Someone…"));
        m_invite->setObjectName(QStringLiteral("primary"));
        top->addWidget(m_invite);
        v->addLayout(top);
        m_table = table(this, {QStringLiteral("User"), QStringLiteral("Signs In As"), QStringLiteral("Role"), QStringLiteral("Status"), QStringLiteral("Machines"), QStringLiteral("Joined"), QStringLiteral("Last Seen")},
                        &m_model, filter);
        m_table->setColumns({QStringLiteral("tailscale_users"), {200, 230, 130, 150, 90, 100, 150}, 0, 160, 50, 0, Qt::AscendingOrder, {0, 120, 0, 0, 0, 0, 0}}, &s.tailscaleUsersTableState,
                            &s.tablesKeepWidths);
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
                    tsdialogs::once(QStringLiteral("Invite Someone"), QStringLiteral("Send this link to the person. It's in the list under Invited until they have joined."), link, this)->open();
            });
            open(d, QStringLiteral("The invite is made."));
        });
        connect(m_table, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
            const int row = rowFor(m_table, pos);
            if (row < 0) return;
            QMenu* m = userMenu(m_table->model()->index(row, 0).data(kIdRole).toString());
            m->setAttribute(Qt::WA_DeleteOnClose);
            m->popup(m_table->viewport()->mapToGlobal(pos));
        });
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
            rows << QList<QStandardItem*>{name, cell(u.login), cell(u.roleText()), cell(u.statusText()), cell(core::fmt::count(u.devices), u.devices), cell(dayOf(u.created), dateKey(u.created)),
                                          cell(u.online ? QStringLiteral("Now") : dateText(u.lastSeen), u.online ? QStringLiteral("9") : dateKey(u.lastSeen))};
        }
        for (const core::ts::Invite& i : m_net.invites()) {
            QStandardItem* name = cell(i.email.isEmpty() ? QStringLiteral("(Whoever Has the Link)") : i.email);
            name->setData(QStringLiteral("invite:") + i.id, kIdRole);
            core::ts::User as;
            as.role = i.role;
            rows << QList<QStandardItem*>{name, cell(i.email), cell(as.roleText()), cell(QStringLiteral("Invited")), cell(QString(), -1), cell(QString()), cell(QString())};
        }
        refill(m_table, m_model, rows);
        m_empty->show(QStringLiteral("No Users Found"), m_table->model()->rowCount() == 0);
        may(m_invite, m_net.isPersonal() ? QString() : QStringLiteral("Tailscale lets only an access token invite people, not a trust credential."));
    }

private:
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
            add(m, QStringLiteral("Copy Link"), i.url.isEmpty() ? QStringLiteral("Tailscale didn't say the link.") : QString(), [i] { QApplication::clipboard()->setText(i.url); });
            add(m, QStringLiteral("Cancel the Invite"), QString(), [this, i] { m_net.cancelInvite(i.id, told(QStringLiteral("The invite is cancelled: its link doesn't work any more."))); });
            return m;
        }
        core::ts::User u;
        for (const core::ts::User& one : m_net.users())
            if (one.id == id) u = one;
        const QString name = u.shown();
        const QString why = u.role == QLatin1String("owner") ? QStringLiteral("The owner can't be changed here.")
                            : u.type == QLatin1String("shared") ? QStringLiteral("Not a member: a machine was shared with them.") : m_net.whyNot("users");
        add(m, QStringLiteral("Copy Email"), u.login.isEmpty() ? QStringLiteral("It isn't known.") : QString(), [u] { QApplication::clipboard()->setText(u.login); });
        m->addSeparator();
        QMenu* role = m->addMenu(QStringLiteral("Role"));
        for (const auto& r : core::ts::roles()) {
            if (r.first == QLatin1String("owner")) continue;
            QAction* a = role->addAction(r.second, this, [this, u, name, r] { m_net.setRole(u.id, r.first, told(QStringLiteral("%1 is now: %2.").arg(name, r.second))); });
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
        add(m, QStringLiteral("Remove…"), why, [this, u, name] {
            open(tsdialogs::sure(core::ts::askRemove(u), [this, id = u.id](Tailnet::Done done) { m_net.userAction(id, "delete", done); }, this),
                 QStringLiteral("%1 is removed.").arg(name));
        });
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
    RulesTab(Tailnet& net, Settings& s) : TailTab(net, s, QStringLiteral("Which machine may reach which. A key shows the rules here."), {Tailnet::Rules})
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
        m_result->hide();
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
                m_result->hide();
                buttons();
            }
        });
        connect(m_check, &QPushButton::clicked, this, [this] {
            busy(QStringLiteral("Asking Tailscale…"));
            m_net.checkRules(m_edit->toPlainText(), [this](bool ok, const QString& text) { result(ok ? QStringLiteral("The rules are right.") : text, ok ? "ok" : "err"); });
        });
        connect(m_save, &QPushButton::clicked, this, [this] {
            busy(QStringLiteral("Saving…"));
            const QString text = m_edit->toPlainText();
            m_net.saveRules(text, m_tag, [this, text](bool ok, const QString& error) {
                if (ok) {
                    m_base = text;
                    m_tag = m_net.rulesTag();
                }
                result(ok ? QStringLiteral("Saved: the rules count from now on.") : error, ok ? "ok" : "err");
                if (ok) fill();
            });
        });
        connect(m_undo, &QPushButton::clicked, this, [this] {
            m_base = m_net.rules();
            m_tag = m_net.rulesTag();
            put(m_base);
            m_result->hide();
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
        m_result->show();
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
    LogTab(Tailnet& net, Settings& s) : TailTab(net, s, QStringLiteral("What was changed in your network, when and by whom. A key shows it here."), {Tailnet::Log})
    {
        CardBoard* cards = board(QStringLiteral("tailscale_log"));
        QVBoxLayout* v = nullptr;
        cards->add(CardBoard::Left, QStringLiteral("CHANGE LOG"), &v);
        auto* top = new QHBoxLayout;
        auto* filter = new TextFilter(this);
        m_search = searchField(QStringLiteral("Search the changes"));
        m_days = new QComboBox;
        for (const auto& d : {qMakePair(1, "The Last Day"), qMakePair(7, "The Last 7 Days"), qMakePair(30, "The Last 30 Days"), qMakePair(90, "The Last 90 Days")})
            m_days->addItem(QLatin1String(d.second), d.first);
        m_days->setCurrentIndex(m_days->findData(net.logDays()));
        top->addWidget(m_search, 1000);
        top->addWidget(m_days);
        top->addStretch(1);
        v->addLayout(top);
        m_table = table(this, {QStringLiteral("When"), QStringLiteral("Who"), QStringLiteral("What"), QStringLiteral("On"), QStringLiteral("Details")}, &m_model, filter);
        m_table->setColumns({QStringLiteral("tailscale_log"), {150, 150, 240, 170, 320}, 4, 180, 50, 0, Qt::DescendingOrder, {0, 90, 130, 90, 0}}, &s.tailscaleLogTableState, &s.tablesKeepWidths);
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
            rows << QList<QStandardItem*>{at, cell(e.who), cell(e.what), cell(e.on), cell(e.detailText())};
        }
        refill(m_table, m_model, rows);
        const QString problem = m_net.problem(Tailnet::Log);
        m_empty->show(!problem.isEmpty() ? problem : rows.isEmpty() ? QStringLiteral("Nothing Was Changed") : QStringLiteral("No Changes Found"), m_table->model()->rowCount() == 0);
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
        : TailTab(net, s, QStringLiteral("The settings of your whole network: approval, updates, how long a sign-in lasts, keys and webhooks. A key shows them here."),
                  {Tailnet::Options, Tailnet::Keys, Tailnet::Webhooks})
    {
        CardBoard* cards = board(QStringLiteral("tailscale_settings"));
        QVBoxLayout* b = nullptr;
        cards->add(CardBoard::Left, QStringLiteral("MACHINES"), &b);
        settingsOf(b, "Machines");
        auto* row = new QHBoxLayout;
        row->addWidget(new QLabel(QStringLiteral("A Sign-In Lasts")));
        m_days = new QSpinBox;
        m_days->setRange(1, 180);
        m_days->setSuffix(QStringLiteral(" days"));
        m_saveDays = new QPushButton(QStringLiteral("Save"));
        row->addWidget(m_days);
        row->addWidget(m_saveDays);
        row->addStretch();
        b->addLayout(row);
        b->addWidget(note(QStringLiteral("After that somebody signs in on the machine again. For a server, Disable Key Expiry in its menu is the better way.")));
        cards->add(CardBoard::Left, QStringLiteral("USERS"), &b);
        settingsOf(b, "Users");
        cards->add(CardBoard::Left, QStringLiteral("NETWORK"), &b);
        settingsOf(b, "Network");

        cards->add(CardBoard::Right, QStringLiteral("KEYS"), &b);
        b->addWidget(note(QStringLiteral("Auth keys sign machines in without a browser. Access tokens and trust credentials let programs such as this one look at the network.")));
        m_keys = table(this, {QStringLiteral("Kind"), QStringLiteral("Description"), QStringLiteral("Made"), QStringLiteral("Ends"), QStringLiteral("What It May Do")}, &m_keyModel);
        m_keys->setColumns({QStringLiteral("tailscale_keys"), {210, 200, 100, 110, 220}, 4, 120, 50, 0, Qt::AscendingOrder, {0, 90, 0, 0, 0}}, &s.tailscaleKeysTableState, &s.tablesKeepWidths);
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

        connect(m_saveDays, &QPushButton::clicked, this, [this] { option("devicesKeyDurationDays", m_days->value(), QStringLiteral("A new sign-in lasts %1 now.").arg(core::fmt::countOf(m_days->value(), QStringLiteral("day"), QStringLiteral("days")))); });
        connect(m_days, &QSpinBox::valueChanged, this, [this] { days(); });
        connect(site, &QToolButton::clicked, this, [] { QDesktopServices::openUrl(QUrl(Tailnet::page("settings/keys"))); });
        connect(m_makeKey, &QPushButton::clicked, this, [this] {
            AskDialog* d = tsdialogs::authKey(m_net, this);
            connect(d, &AskDialog::worked, this, [this](const QString& key) {
                tsdialogs::once(QStringLiteral("Your New Auth Key"), QStringLiteral("Copy it now: Tailscale shows it only this once. On the new machine: tailscale up --auth-key=<the key>"), key, this)->open();
            });
            open(d, QStringLiteral("The auth key is made."));
        });
        connect(m_removeKey, &QPushButton::clicked, this, [this] { removeKey(); });
        connect(m_keys->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] { keyButtons(); });
        connect(m_keys, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
            if (rowFor(m_keys, pos) < 0) return;
            QMenu m(this);
            m.setToolTipsVisible(true);
            const QString why = whyNotRemove();
            menus::setAvailable(m.addAction(QStringLiteral("Remove…"), this, [this] { removeKey(); }), why.isEmpty(), why);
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
        const int was = o.value(QLatin1String("devicesKeyDurationDays")).toInt(180);
        if (was != m_wasDays) {
            const QSignalBlocker quiet(m_days);
            m_wasDays = was;
            m_days->setValue(was);
        }
        may(m_days, why("feature_settings"));
        days();

        QList<QList<QStandardItem*>> rows;
        const QString own = m_net.key().section(QLatin1Char('-'), 2, 2);
        for (const core::ts::Key& k : m_net.keys()) {
            QStandardItem* kind = cell(k.kindText() + (k.id == own ? QStringLiteral(" (This App's)") : QString()));
            kind->setData(k.id, kIdRole);
            rows << QList<QStandardItem*>{kind, cell(k.description), cell(dayOf(k.created), dateKey(k.created)),
                                          cell(k.over() ? QStringLiteral("Ended") : k.expires.isValid() ? dayOf(k.expires) : QStringLiteral("Never"), k.expires.isValid() ? dateKey(k.expires) : QStringLiteral("9")), cell(k.traits())};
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
                b->addWidget(c);
                b->addWidget(note(o.about));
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
            m_wasDays = -1;          // as Tailscale has it again
            fill();
        });
        fill();
    }
    void days()
    {
        const QString no = why("feature_settings");
        may(m_saveDays, !no.isEmpty() ? no : m_days->value() == m_wasDays ? QStringLiteral("Nothing was changed.") : QString());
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
        while (QLayoutItem* it = m_hookRows->layout()->takeAt(0)) {
            if (it->widget()) {
                it->widget()->setParent(nullptr);
                it->widget()->deleteLater();
            }
            delete it;
        }
        const QString no = m_net.whyNot("webhooks"), problem = m_net.problem(Tailnet::Webhooks);
        may(m_addHook, no);
        const QList<core::ts::Webhook> all = m_net.webhooks();
        if (all.isEmpty()) m_hookRows->layout()->addWidget(note(problem.isEmpty() ? QStringLiteral("None yet.") : problem));
        for (const core::ts::Webhook& w : all) {
            auto* one = new QWidget;
            auto* h = new QHBoxLayout(one);
            h->setContentsMargins(0, 0, 0, 0);
            h->setSpacing(12);
            auto* text = new QLabel(QStringLiteral("%1, %2").arg(w.host(), core::fmt::countOf(w.events.size(), QStringLiteral("kind of event"), QStringLiteral("kinds of events"))));
            text->setToolTip(w.events.join(QStringLiteral(", ")));
            h->addWidget(text);
            auto* test = new QToolButton;
            test->setObjectName(QStringLiteral("link"));
            test->setText(QStringLiteral("Send a Test"));
            auto* gone = new QToolButton;
            gone->setObjectName(QStringLiteral("link"));
            gone->setText(QStringLiteral("Remove"));
            may(test, no);
            may(gone, no);
            connect(test, &QToolButton::clicked, this, [this, w] { m_net.testWebhook(w.id, told(QStringLiteral("A test message is on its way to %1.").arg(w.host()))); });
            connect(gone, &QToolButton::clicked, this, [this, w] {
                open(tsdialogs::sure(core::ts::askRemove(w), [this, id = w.id](Tailnet::Done done) { m_net.removeWebhook(id, done); }, this),
                     QStringLiteral("The webhook is removed."));
            });
            h->addWidget(test);
            h->addWidget(gone);
            h->addStretch();
            m_hookRows->layout()->addWidget(one);
        }
    }

    QList<Box> m_boxes;
    QList<Choice> m_choices;
    QSpinBox* m_days;
    QPushButton* m_saveDays;
    ListTable* m_keys;
    QStandardItemModel* m_keyModel;
    EmptyText* m_keysEmpty;
    QPushButton *m_makeKey, *m_removeKey, *m_addHook;
    QWidget* m_hookRows;
    int m_wasDays = -1;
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
