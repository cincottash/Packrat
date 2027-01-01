#include "NetworkPage.h"

#include "ActivityLog.h"
#include "FilesChrome.h"
#include "ReadOnly.h"
#include "AppData.h"
#include "Cards.h"
#include "DashParts.h"
#include "Fields.h"
#include "ListTable.h"
#include "MenuHelp.h"
#include "Net.h"
#include "PageTable.h"
#include "RowList.h"
#include "RunTool.h"
#include "ScrollArea.h"
#include "core/Format.h"
#include "core/Services.h"
#include "core/Tailscale.h"

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHostInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSortFilterProxyModel>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QStyle>
#include <QTime>
#include <QToolButton>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>

#include <algorithm>

using namespace pagetable;

namespace {
const QString kTailscale = QStringLiteral("TAILSCALE");
const QString kDuck = QStringLiteral("DUCKDNS");
const QString kNpm = QStringLiteral("NGINX PROXY MANAGER");
const QString kDevices = QStringLiteral("TAILSCALE DEVICES");
const QString kHosts = QStringLiteral("PROXY HOSTS");
const QString kActivity = QStringLiteral("ACTIVITY");

// Why something at an address of the user's own didn't answer, in plain words.
QString whyNoAnswer(const QNetworkReply* r)
{
    const int status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    switch (r->error()) {
    case QNetworkReply::ConnectionRefusedError: return QStringLiteral("Nothing answers at this address. Is it running there, and is the port right?");
    case QNetworkReply::HostNotFoundError: return QStringLiteral("There is no computer with this address.");
    case QNetworkReply::TimeoutError:
    case QNetworkReply::OperationCanceledError: return QStringLiteral("No answer came. Is the server on, and can it be reached from here?");
    case QNetworkReply::SslHandshakeFailedError: return QStringLiteral("The secure connection didn't come up. Try the address with http://.");
    case QNetworkReply::RemoteHostClosedError: return QStringLiteral("It ended the connection without an answer.");
    default: return status > 0 ? QStringLiteral("Something else answers at this address (error %1). Nginx Proxy Manager is usually at port 81.").arg(status) : QStringLiteral("It can't be reached from here.");
    }
}

bool isPhone(const core::TailscaleDevice& d)
{
    static const QStringList phones{QStringLiteral("android"), QStringLiteral("ios"), QStringLiteral("ipados"), QStringLiteral("tvos")};
    return phones.contains(d.os.toLower());
}

// Under a form: what came of its buttons. Its place is there from the start, so the cards below don't move.
QLabel* stateLine(const QString& text, int lines)
{
    auto* l = note(text);
    l->setTextFormat(Qt::PlainText);
    l->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    l->setMinimumHeight(l->fontMetrics().lineSpacing() * lines);
    return l;
}

}  // namespace

static QString g_tailscaleTool;   // tests: a stand-in; "-": none is installed

void NetworkPage::setTailscaleTool(const QString& path) { g_tailscaleTool = path; }

QString NetworkPage::tailscaleTool()
{
    if (!g_tailscaleTool.isEmpty()) return g_tailscaleTool == QLatin1String("-") ? QString() : g_tailscaleTool;
    if (QFileInfo::exists(QStringLiteral("C:/Program Files/Tailscale/tailscale.exe"))) return QStringLiteral("C:/Program Files/Tailscale/tailscale.exe");
    return QStandardPaths::findExecutable(QStringLiteral("tailscale"));
}

NetworkPage::NetworkPage(Settings& s, QWidget* parent) : Page(parent), m_s(s)
{
    m_net = new QNetworkAccessManager(this);
    m_cards = new Cards(s, key(), this);
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(400);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] { m_s.save(appdata::settingsFile()); });
    connect(m_cards, &Cards::changed, this, &NetworkPage::saveSettingsSoon);
    connect(m_cards, &Cards::toggled, this, [this](const QString& t, bool open) { if (t == kActivity) emit activityToggled(open); });

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* columns = new QWidget;
    auto* h = new QHBoxLayout(columns);
    h->setContentsMargins(12, 12, 12, 12);
    h->setSpacing(12);
    QWidget* left = buildLeft();
    QWidget* right = buildRight();
    h->addWidget(left, 0);
    h->addWidget(right, 1);
    v->addWidget(columns, 1);
    v->addWidget(buildBottom());
    m_cards->setup(qobject_cast<QVBoxLayout*>(m_leftScroll->widget()->layout()), m_leftScroll->widget(), m_leftScroll,
                   {kTailscale, kDuck, kNpm}, &m_s.networkLeftCards, qobject_cast<QVBoxLayout*>(right->layout()), right,
                   {kDevices, kHosts, kActivity}, &m_s.networkRightCards, {kDevices, kHosts, kActivity});

    m_menu = new QMenu(QStringLiteral("&Network"), this);
    m_menu->addAction(QStringLiteral("&Refresh"), this, [this] { refreshAll(true); })->setShortcut(QKeySequence(Qt::Key_F5));
    m_menu->addSeparator();
    m_menu->addAction(QStringLiteral("&Update DuckDNS Now"), this, &NetworkPage::duckUpdate);
    // Greyed-out commands say why (hovered); they work again when the menu closes.
    connect(m_menu, &QMenu::aboutToShow, this, [this] {
        const QList<QAction*> a = m_menu->actions();
        menus::setAvailable(a.at(2), !m_duckDomains->text().trimmed().isEmpty() && !m_duckToken->text().trimmed().isEmpty(),
                            QStringLiteral("Type the domain and the token in the DuckDNS card first."));
    });
}

NetworkPage::~NetworkPage() { *m_here = false; }

QWidget* NetworkPage::buildLeft()
{
    auto* col = new CardColumn;
    auto* lay = new CardStack(col);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(12);
    QVBoxLayout* b = nullptr;
    // A card whose name is cut at its end when it doesn't fit: it is the same every time, not a file's.
    const auto card = [this, &b](const QString& title) {
        QLabel* label = nullptr;
        QFrame* f = m_cards->make(title, &b, &label);
        static_cast<CardTitle*>(label)->cut = Qt::ElideRight;
        if (title == kNpm) {                               // the longest one says how narrow the column gets: none is cut
            label->ensurePolished();
            label->setMinimumWidth(label->sizeHint().width());
        }
        return f;
    };

    // Tailscale
    lay->addWidget(card(kTailscale));
    m_tsState = stateLine(QStringLiteral("Asking Tailscale…"), 3);
    b->addWidget(m_tsState);
    m_tsUp = new QPushButton(QStringLiteral("Connect"));
    m_tsDown = new QPushButton(QStringLiteral("Disconnect"));
    auto* r3 = new QHBoxLayout;
    r3->addWidget(m_tsUp);
    r3->addWidget(m_tsDown);
    r3->addStretch();
    b->addLayout(r3);
    m_tsService = new QPushButton(QStringLiteral("Start the Tailscale Service"));
    m_tsService->setToolTip(QStringLiteral("Starts Tailscale's Windows service and lets it start with Windows. Windows asks for permission."));
    m_tsService->setObjectName(QStringLiteral("primary"));
    m_tsService->hide();
    b->addWidget(m_tsService, 0, Qt::AlignLeft);
    m_tsServer = note(QString());
    b->addWidget(m_tsServer);
    m_tsUse = new QToolButton;
    m_tsUse->setObjectName(QStringLiteral("tool"));
    m_tsUse->setText(QStringLiteral("Use for Server"));
    m_tsUse->setPopupMode(QToolButton::InstantPopup);
    m_tsUse->setMenu(new QMenu(m_tsUse));
    m_tsUse->menu()->setToolTipsVisible(true);
    m_tsUse->setToolTip(QStringLiteral("Says which of the Tailscale machines is the server. Its Tailscale address is then used whenever the "
                                       "home address doesn't answer: by the Files page, the Console, Transfer and the phone app."));
    auto* r3b = new QHBoxLayout;
    r3b->addWidget(m_tsUse);
    r3b->addStretch();
    b->addLayout(r3b);
    connect(m_tsService, &QPushButton::clicked, this, &NetworkPage::tailscaleStartService);
    connect(m_tsUse->menu(), &QMenu::aboutToShow, this, [this, m = m_tsUse->menu()] {
        m->clear();
        for (QMenu* old : m->findChildren<QMenu*>(Qt::FindDirectChildrenOnly)) old->deleteLater();
        if (m_s.servers.size() == 1) fillMachines(m, m_s.servers.first());
        else
            for (const core::SshProfile& p : std::as_const(m_s.servers)) {
                QMenu* of = m->addMenu(p.name);
                ReadOnly::mark(of->menuAction(), p.name);
                fillMachines(of, p);
            }
    });
    connect(m_tsUp, &QPushButton::clicked, this, [this] { tailscaleUpDown(true); });
    connect(m_tsDown, &QPushButton::clicked, this, [this] { tailscaleUpDown(false); });
    sayTailscale(QStringLiteral("Asking Tailscale…"), QStringLiteral("Tailscale hasn't answered yet."));
    showServerLink();

    // DuckDNS
    const auto row = [this](QFormLayout* form, const QString& text, QWidget* field) {
        auto* l = new QLabel(text);
        l->setBuddy(field);
        m_formLabels << l;
        form->addRow(l, field);
    };
    lay->addWidget(card(kDuck));
    auto* f = new QFormLayout;
    m_duckDomains = new QLineEdit(m_s.duckDomains);
    m_duckDomains->setPlaceholderText(QStringLiteral("myhome"));
    m_duckDomains->setToolTip(QStringLiteral("The name before .duckdns.org; several with commas."));
    m_duckToken = new QLineEdit(secrets::load(QStringLiteral("duckdns-token")));
    m_duckToken->setEchoMode(QLineEdit::Password);
    m_duckToken->setPlaceholderText(QStringLiteral("From duckdns.org"));
    row(f, QStringLiteral("Domains"), m_duckDomains);
    row(f, QStringLiteral("Token"), m_duckToken);
    b->addLayout(f);
    auto* duckUpd = new QPushButton(QStringLiteral("Update Now"));
    duckUpd->setToolTip(QStringLiteral("Points the name at this network's public address."));
    auto* duckChk = new QPushButton(QStringLiteral("Check"));
    duckChk->setToolTip(QStringLiteral("Compares this network's public address with where the DuckDNS name points."));
    auto* r4 = new QHBoxLayout;
    r4->addWidget(duckUpd);
    r4->addWidget(duckChk);
    r4->addStretch();
    b->addLayout(r4);
    // Until something was asked it says what the buttons are for.
    m_duckState = stateLine(QStringLiteral("Update Now points the name at this network's public address. If the server keeps DuckDNS "
                                           "updated itself, Check is enough."), 3);
    b->addWidget(m_duckState);
    connect(duckUpd, &QPushButton::clicked, this, &NetworkPage::duckUpdate);
    connect(duckChk, &QPushButton::clicked, this, &NetworkPage::duckCheck);
    connect(m_duckDomains, &QLineEdit::returnPressed, this, &NetworkPage::duckCheck);
    connect(m_duckDomains, &QLineEdit::editingFinished, this, [this] { m_s.duckDomains = m_duckDomains->text().trimmed(); saveSettingsSoon(); });
    connect(m_duckToken, &QLineEdit::editingFinished, this, [this] {
        const QString t = m_duckToken->text().trimmed();
        if (t.isEmpty()) secrets::remove(QStringLiteral("duckdns-token"));
        else secrets::save(QStringLiteral("duckdns-token"), t);
    });

    // Nginx Proxy Manager
    lay->addWidget(card(kNpm));
    auto* f2 = new QFormLayout;
    m_npmUrl = new QLineEdit(m_s.npmUrl);
    m_npmUrl->setPlaceholderText(QStringLiteral("http://192.168.1.20:81"));
    m_npmEmail = new QLineEdit(m_s.npmEmail);
    m_npmEmail->setPlaceholderText(QStringLiteral("Admin Email"));
    m_npmPassword = new QLineEdit(secrets::load(QStringLiteral("npm")));
    m_npmPassword->setEchoMode(QLineEdit::Password);
    m_npmPassword->setPlaceholderText(QStringLiteral("Admin Password"));
    row(f2, QStringLiteral("Address"), m_npmUrl);
    row(f2, QStringLiteral("Email"), m_npmEmail);
    row(f2, QStringLiteral("Password"), m_npmPassword);
    b->addLayout(f2);
    m_npmButton = new QPushButton(QStringLiteral("Load Proxy Hosts"));
    auto* r5 = new QHBoxLayout;
    r5->addWidget(m_npmButton);
    r5->addStretch();
    b->addLayout(r5);
    m_npmState = stateLine(QStringLiteral("Lists its proxy hosts, where they go to, and until when their certificates are good."), 2);
    b->addWidget(m_npmState);
    connect(m_npmButton, &QPushButton::clicked, this, [this] { npmLoad(true); });
    for (QLineEdit* e : {m_npmUrl, m_npmEmail, m_npmPassword}) connect(e, &QLineEdit::returnPressed, this, [this] { npmLoad(true); });
    alignForms();

    lay->addStretch(1);
    m_leftScroll = new ScrollArea;
    m_leftScroll->setWidget(col);
    m_leftScroll->setWidgetResizable(true);
    m_leftScroll->setFrameShape(QFrame::NoFrame);
    m_leftScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_leftScroll->setFixedWidth(360);
    return m_leftScroll;
}

QWidget* NetworkPage::buildRight()
{
    auto* col = new CardColumn;
    auto* lay = new CardStack(col);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(12);
    QVBoxLayout* b = nullptr;
    QLabel* label = nullptr;
    // (The words of the Tailscale page. The card's own name stays: its place is kept under it.)
    lay->addWidget(m_cards->make(kDevices, &b, &label), 2);
    label->setText(QStringLiteral("TAILSCALE MACHINES"));
    static_cast<CardTitle*>(label)->cut = Qt::ElideRight;
    // Machine takes the spare width (until its own edge is dragged); the address, system and status keep theirs.
    m_devices = table(this, {QStringLiteral("Machine"), QStringLiteral("Address"), QStringLiteral("System"), QStringLiteral("Status")},
                      &m_deviceModel);
    m_devices->setColumns({QStringLiteral("network_devices"), {240, 150, 110, 160}, 0, 200, 50, 0, Qt::AscendingOrder, {0, 0, 0, 0}, {2, 1}, {{3, QStringLiteral("Not Connected")}}},
                          &m_s.networkDevicesTableState, &m_s.tablesKeepWidths);
    m_devices->setItemDelegateForColumn(0, new RowDelegate(m_devices, m_s, {RowDelegate::Name}));   // (with its labels, as on the Tailscale page)
    m_devices->setItemDelegateForColumn(3, new DotDelegate(m_devices));
    connect(m_devices, &ListTable::columnsChanged, this, &NetworkPage::saveSettingsSoon);
    m_devices->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_devices, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        const QModelIndex at = m_devices->indexAt(pos);
        const int viewRow = at.isValid() ? at.row() : m_devices->rowAt(pos.y());
        if (viewRow < 0) return;
        if (!m_devices->selectionModel()->isRowSelected(viewRow, {})) m_devices->selectRow(viewRow);   // the right-clicked row becomes the selection
        auto* sort = static_cast<QSortFilterProxyModel*>(m_devices->model());
        const int row = sort->mapToSource(sort->index(viewRow, 0)).row();
        const QString ip = m_deviceModel->item(row, 1)->text(), name = m_deviceModel->item(row, 0)->data(kIdRole).toString(), full = m_deviceModel->item(row, 0)->toolTip();
        const auto copy = [this](const QString& text, const QString& says) {
            QApplication::clipboard()->setText(text);
            tell(says, QStringLiteral("ok"));
        };
        QMenu m(this);
        m.setToolTipsVisible(true);
        m.addAction(QStringLiteral("Copy Address"), this, [copy, ip] { copy(ip, QStringLiteral("The address is copied.")); });
        m.addAction(QStringLiteral("Copy Name"), this, [copy, name] { copy(name, QStringLiteral("The name is copied.")); });
        if (!full.isEmpty() && full != name) m.addAction(QStringLiteral("Copy Full Name"), this, [copy, full] { copy(full, QStringLiteral("The full name is copied.")); })->setToolTip(full);
        for (const core::TailscaleDevice& d : couldBeServers()) {
            if (d.ip != ip || m_s.servers.isEmpty()) continue;
            m.addSeparator();
            const bool one = m_s.servers.size() == 1;
            QMenu* in = &m;
            if (!one) {
                in = new PopMenu(&m);
                in->setTitle(QStringLiteral("Use for Server"));
                m.addMenu(in);
            }
            for (const core::SshProfile& p : std::as_const(m_s.servers)) {
                const bool now = p.tailscaleHost == d.ip;
                QAction* a = in->addAction(one ? QStringLiteral("Use for Server") : p.name, this, [this, now, server = p.name, d] {
                    if (now) useForServer(server, {}, {});
                    else useForServer(server, d.name, d.ip);
                });
                a->setCheckable(true);
                a->setChecked(now);
                ReadOnly::mark(a, p.name);
            }
            break;
        }
        menus::giveIcons(&m);
        m.exec(m_devices->viewport()->mapToGlobal(pos));
    });
    b->addWidget(m_devices, 1);
    m_devicesEmpty = new EmptyText(m_devices);
    lay->addWidget(m_cards->make(kHosts, &b, &label), 2);
    static_cast<CardTitle*>(label)->cut = Qt::ElideRight;
    // Domains takes the spare width (until its own edge is dragged); Status keeps its own.
    m_hosts = table(this, {QStringLiteral("Domains"), QStringLiteral("Goes To"), QStringLiteral("Certificate"), QStringLiteral("Status")}, &m_hostModel);
    m_hosts->setColumns({QStringLiteral("network_hosts"), {280, 220, 180, 90}, 0, 200, 50, 0, Qt::AscendingOrder, {0, 130, 0, 0}},
                        &m_s.networkHostsTableState, &m_s.tablesKeepWidths);
    for (int c : {2, 3}) m_hosts->setItemDelegateForColumn(c, new DotDelegate(m_hosts));
    connect(m_hosts, &QAbstractItemView::activated, this, [this](const QModelIndex& i) {   // Enter, or a double-click
        const QString first = i.siblingAtColumn(0).data().toString().section(QStringLiteral(", "), 0, 0).trimmed();
        if (!first.isEmpty()) QDesktopServices::openUrl(QUrl((i.siblingAtColumn(2).data().toString() != QLatin1String("None") ? QStringLiteral("https://") : QStringLiteral("http://")) + first));
    });
    connect(m_hosts, &ListTable::columnsChanged, this, &NetworkPage::saveSettingsSoon);
    m_hosts->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_hosts, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        const int viewRow = m_hosts->rowAt(pos.y());
        if (viewRow < 0) return;
        if (!m_hosts->selectionModel()->isRowSelected(viewRow, {})) m_hosts->selectRow(viewRow);   // the right-clicked row becomes the selection
        // The view's rows are sorted: each is mapped to the model's row first.
        auto* sort = static_cast<QSortFilterProxyModel*>(m_hosts->model());
        auto cell = [this, sort](int view, int col) -> QStandardItem* {
            return m_hostModel->item(sort->mapToSource(sort->index(view, 0)).row(), col);
        };
        QList<int> rows;
        for (const QModelIndex& i : m_hosts->selectionModel()->selectedRows()) rows << i.row();
        std::sort(rows.begin(), rows.end());
        QStringList domains, addresses;
        for (int r : std::as_const(rows)) {
            const QString d = cell(r, 0) ? cell(r, 0)->text() : QString();
            for (const QString& one : d.split(QStringLiteral(", "), Qt::SkipEmptyParts)) domains << one.trimmed();
            if (cell(r, 1)) addresses << cell(r, 1)->text();
        }
        // The right-clicked host's first domain, with https when it has a certificate.
        const QString first = cell(viewRow, 0) ? cell(viewRow, 0)->text().section(QStringLiteral(", "), 0, 0).trimmed() : QString();
        const bool ssl = cell(viewRow, 2) && cell(viewRow, 2)->text() != QLatin1String("None");
        QMenu m(this);
        m.setToolTipsVisible(true);
        menus::setAvailable(m.addAction(domains.size() == 1 ? QStringLiteral("Copy Domain") : QStringLiteral("Copy Domains"), this,
                                        [this, domains] {
                                            QApplication::clipboard()->setText(domains.join(QLatin1Char('\n')));
                                            tell(domains.size() == 1 ? QStringLiteral("The domain is copied.") : QStringLiteral("%1 domains are copied.").arg(domains.size()), QStringLiteral("ok"));
                                        }),
                            !domains.isEmpty(), QStringLiteral("No domain listed."));
        menus::setAvailable(m.addAction(addresses.size() == 1 ? QStringLiteral("Copy Address") : QStringLiteral("Copy Addresses"), this,
                                        [this, addresses] {
                                            QApplication::clipboard()->setText(addresses.join(QLatin1Char('\n')));
                                            tell(addresses.size() == 1 ? QStringLiteral("The address is copied.") : QStringLiteral("%1 addresses are copied.").arg(addresses.size()), QStringLiteral("ok"));
                                        }),
                            !addresses.isEmpty(), QStringLiteral("No address listed."));
        m.addSeparator();
        QAction* open = m.addAction(QStringLiteral("Open in Browser"), this, [first, ssl] {
            QDesktopServices::openUrl(QUrl((ssl ? QStringLiteral("https://") : QStringLiteral("http://")) + first));
        });
        menus::setAvailable(open, !first.isEmpty(), QStringLiteral("No domain listed."),
                            first.isEmpty() ? QString() : (ssl ? QStringLiteral("https://") : QStringLiteral("http://")) + first);
        menus::giveIcons(&m);
        m.exec(m_hosts->viewport()->mapToGlobal(pos));
    });
    b->addWidget(m_hosts, 1);
    m_hostsEmpty = new EmptyText(m_hosts);
    m_devicesEmpty->show(QStringLiteral("No Machines Yet"), true);
    m_hostsEmpty->show(QStringLiteral("No Proxy Hosts Yet\n\nFill in the card Nginx Proxy Manager and press Load Proxy Hosts."), true);
    lay->addWidget(m_cards->make(kActivity, &b), 1);
    m_log = new ActivityLog;
    m_log->setMinimumHeight(60);
    b->addWidget(m_log, 1);
    lay->addStretch(0);
    return col;
}

QWidget* NetworkPage::buildBottom()
{
    auto* bar = new QFrame;
    bar->setObjectName(QStringLiteral("bottomBar"));
    auto* h = new QHBoxLayout(bar);
    h->setContentsMargins(14, 10, 14, 10);
    m_refresh = new QPushButton(QStringLiteral("Refresh"));
    m_refresh->setToolTip(QStringLiteral("Asks Tailscale, DuckDNS and Nginx Proxy Manager again, those that are set up (F5)."));
    h->addStretch();
    h->addWidget(m_refresh);
    connect(m_refresh, &QPushButton::clicked, this, [this] { refreshAll(true); });
    return bar;
}

// The fields of the two forms begin at the same place, in any font.
void NetworkPage::alignForms()
{
    int w = 0;
    for (QLabel* l : std::as_const(m_formLabels)) {
        l->ensurePolished();
        w = qMax(w, l->fontMetrics().horizontalAdvance(l->text()) + 2);
    }
    for (QLabel* l : std::as_const(m_formLabels)) l->setMinimumWidth(w);
}

std::shared_ptr<void> NetworkPage::asking()
{
    ++m_asking;
    return std::shared_ptr<void>(nullptr, [this, here = m_here](void*) {
        if (!*here) return;                                // the page is gone
        --m_asking;
        showAsking();
    });
}

void NetworkPage::showAsking()
{
    if (m_refreshing && m_asking == 0) {
        m_refreshing = false;
        if (std::exchange(m_refreshWanted, false) && isVisible()) tell(QStringLiteral("Everything is refreshed."), QStringLiteral("ok"));
    }
    m_refresh->setText(m_refreshing ? QStringLiteral("Refreshing…") : QStringLiteral("Refresh"));
    m_refresh->setEnabled(!m_refreshing);
}

void NetworkPage::logError(const QString& text) { m_log->add(text, QStringLiteral("err")); }

void NetworkPage::run(const QString& program, const QStringList& args, int timeoutMs, std::function<void(int, QString, QString)> done)
{
    runTool(this, program, args, timeoutMs, std::move(done));
}

// ---------------------------------------------------------------------------------------------------------------

void NetworkPage::tailscaleStatus()
{
    const QString tool = tailscaleTool();
    if (tool.isEmpty()) {
        sayTailscale(QStringLiteral("Tailscale isn't installed on this computer. It makes the server reachable from anywhere, without opening "
                                    "it to the internet: tailscale.com/download."), QStringLiteral("Tailscale isn't installed on this computer."));
        m_devicesEmpty->show(QStringLiteral("No Machines Yet\n\nThey are listed here once Tailscale is installed on this computer."), true);
        showServerLink();
        return;
    }
    run(tool, {QStringLiteral("status"), QStringLiteral("--json")}, 15000, [this, busy = asking()](int, const QString& out, const QString& err) {
        showTailscale(core::parseTailscaleStatus((out.isEmpty() ? err : out).toUtf8()));
    });
}

void NetworkPage::showTailscale(const core::TailscaleStatus& status)
{
    m_ts = status;
    const bool noService = !m_ts.ok && m_ts.error.contains(QLatin1String("isn't running"));
#ifdef Q_OS_WIN
    m_tsService->setVisible(noService);
#endif
    if (noService && m_serviceTries > 0) {   // it was just started: it takes a few seconds
        --m_serviceTries;
        QTimer::singleShot(2000, this, &NetworkPage::tailscaleStatus);
    } else {
        m_serviceTries = 0;
    }
    if (!m_ts.ok) {
        const QString why = m_serviceTries > 0 ? QStringLiteral("Starting Tailscale's service…")
                            : noService        ? QStringLiteral("Tailscale's service isn't running on this computer.")
                                               : m_ts.error;
        sayTailscale(why, why);
        m_tsService->setEnabled(m_serviceTries == 0);
        m_deviceModel->setRowCount(0);
        m_devicesEmpty->show(QStringLiteral("No Machines Yet\n\nThey are listed here once Tailscale answers."), true);
        showServerLink();
        emit statusChanged();
        return;
    }
    const bool running = m_ts.state == QLatin1String("Running");
    const bool signIn = m_ts.state == QLatin1String("NeedsLogin");
    QStringList lines;
    m_tsTone = running ? QStringLiteral("ok") : signIn ? QStringLiteral("warn") : QStringLiteral("muted");
    lines << (running ? QStringLiteral("Connected")
              : signIn ? QStringLiteral("Not signed in: open the Tailscale app and sign in.")
              : m_ts.state == QLatin1String("Stopped") ? QStringLiteral("Disconnected") : m_ts.state);
    if (!m_ts.self.ip.isEmpty()) lines << QStringLiteral("This computer: %1 (%2)").arg(m_ts.self.name, m_ts.self.ip);
    int online = 0;
    for (const core::TailscaleDevice& d : m_ts.peers) online += d.online;
    if (running) lines << QStringLiteral("%1, %2 connected").arg(core::fmt::countOf(m_ts.peers.size(), QStringLiteral("other machine"), QStringLiteral("other machines"))).arg(online);
    m_tsLines = lines;
    applyLook();
    m_tsUp->setEnabled(!running && !signIn);
    m_tsUp->setToolTip(running ? QStringLiteral("Tailscale is connected already.") : signIn ? QStringLiteral("Sign in to the Tailscale app first.") : QString());
    m_tsDown->setEnabled(running);
    m_tsDown->setToolTip(running ? QString() : QStringLiteral("Tailscale isn't connected."));
    // As the Tailscale page writes them. While this computer isn't connected, nothing is known of the others.
    QList<QList<QStandardItem*>> rows;
    for (const core::ts::Machine& m : core::ts::fromStatus(m_ts)) {
        // This computer first in A to Z order; the others by name.
        QStandardItem* name = cell(m.name, QStringLiteral("%1%2").arg(m.self ? 0 : 1).arg(m.name.toLower()));
        name->setData(m.name, kIdRole);
        if (m.self) name->setData(QStringList{QStringLiteral("info|This Computer")}, kMoreRole);
        name->setToolTip(m.dnsName.isEmpty() ? m.name : m.dnsName);
        const bool on = running && m.online;
        const QString st = on || !m.online ? m.statusText() : m.self ? QStringLiteral("Not Connected") : QStringLiteral("Not Known");
        // Connected first, then the most recently seen.
        const QString seen = m.lastSeen.isValid() ? QStringLiteral("%1").arg(9999999999LL - m.lastSeen.toSecsSinceEpoch(), 10, 10, QLatin1Char('0'))
                                                  : QStringLiteral("9999999999");
        QStandardItem* status = cell(st, (on ? QStringLiteral("0") : QStringLiteral("1")) + seen);
        status->setData(on ? QStringLiteral("ok") : QStringLiteral("muted"), kToneRole);
        if (!m.online && m.lastSeen.isValid()) status->setToolTip(QStringLiteral("Last seen %1").arg(QLocale::system().toString(m.lastSeen.toLocalTime(), QLocale::ShortFormat)));
        rows << QList<QStandardItem*>{name, cell(m.ip, addressKey(m.ip)), cell(m.system), status};
    }
    const bool none = rows.isEmpty();
    refill(m_devices, m_deviceModel, rows);
    m_devicesEmpty->show(signIn ? QStringLiteral("No Machines Yet\n\nSign in to the Tailscale app first.") : QStringLiteral("No Machines Yet"), none);
    showServerLink();
    emit statusChanged();
}

// Something is in the way: what, and why Connect and Disconnect are greyed out.
void NetworkPage::sayTailscale(const QString& text, const QString& whyNot)
{
    m_tsLines.clear();
    m_tsState->setTextFormat(Qt::PlainText);
    m_tsState->setText(text);
    for (QPushButton* b : {m_tsUp, m_tsDown}) {
        b->setEnabled(false);
        b->setToolTip(whyNot);
    }
}

// Tailscale's state with a dot in its color, in the theme of the moment.
void NetworkPage::applyLook()
{
    alignForms();
    if (m_tsLines.isEmpty()) return;
    QStringList lines;
    for (const QString& l : std::as_const(m_tsLines)) lines << l.toHtmlEscaped();
    m_tsState->setTextFormat(Qt::RichText);
    m_tsState->setText(QStringLiteral("<span style=\"color:%1\">●</span> %2").arg(dash::tone(window()->palette(), m_tsTone).name(), lines.join(QStringLiteral("<br>"))));
}

// Which servers have a Tailscale address, under the card's buttons.
void NetworkPage::showServerLink()
{
    QStringList lines;
    bool missing = false;
    for (const core::SshProfile& p : m_s.servers) {
        if (p.tailscaleHost.isEmpty()) {
            missing = true;
            lines << QStringLiteral("%1 has no Tailscale address yet, so it's reached at %2 only.").arg(p.name, p.address());
            continue;
        }
        QString name;
        for (const core::TailscaleDevice& d : m_ts.peers)
            if (d.ip == p.tailscaleHost || (!d.dnsName.isEmpty() && d.dnsName.compare(p.tailscaleHost, Qt::CaseInsensitive) == 0))
                name = d.online ? d.name : d.name + QStringLiteral(", offline now");
        lines << QStringLiteral("%1 through Tailscale: %2%3.").arg(p.name, p.tailscaleHost, name.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(name));
    }
    m_tsServer->setText(lines.join(QLatin1Char('\n')));
    m_tsServer->setVisible(!lines.isEmpty());
    const bool can = !m_s.servers.isEmpty() && !couldBeServers().isEmpty();
    m_tsUse->setVisible(can);
    m_tsUse->setObjectName(can && missing ? QStringLiteral("primary") : QStringLiteral("tool"));
    m_tsUse->style()->unpolish(m_tsUse);
    m_tsUse->style()->polish(m_tsUse);
}

void NetworkPage::serversChanged() { showServerLink(); }

QList<core::TailscaleDevice> NetworkPage::couldBeServers() const
{
    QList<core::TailscaleDevice> l;
    for (const core::TailscaleDevice& d : m_ts.peers)
        if (!isPhone(d)) l << d;
    return l;
}

void NetworkPage::fillMachines(QMenu* m, const core::SshProfile& server)
{
    m->setToolTipsVisible(true);
    bool any = false;
    for (const core::TailscaleDevice& d : couldBeServers()) {
        QAction* a = m->addAction(QStringLiteral("%1 (%2)").arg(d.name, d.ip), this, [this, server = server.name, d] { useForServer(server, d.name, d.ip); });
        a->setCheckable(true);
        a->setChecked(!server.tailscaleHost.isEmpty() && (d.ip == server.tailscaleHost || d.dnsName.compare(server.tailscaleHost, Qt::CaseInsensitive) == 0));
        any = any || a->isChecked();
    }
    if (!server.tailscaleHost.isEmpty() && !any) {         // typed in by hand, or a machine that is gone
        QAction* a = m->addAction(server.tailscaleHost);
        a->setCheckable(true);
        a->setChecked(true);
    }
    m->addSeparator();
    QAction* none = m->addAction(QStringLiteral("Don't Use Tailscale"), this, [this, server = server.name] { useForServer(server, {}, {}); });
    none->setToolTip(QStringLiteral("The server is then reached at its home address only."));
    none->setCheckable(true);
    none->setChecked(server.tailscaleHost.isEmpty());
}

void NetworkPage::useForServer(const QString& server, const QString& machine, const QString& address)
{
    const auto set = [this, server](const QString& to) {
        for (core::SshProfile& p : m_s.servers)
            if (p.name == server) p.tailscaleHost = to;     // the address, not the name: it works without Tailscale's own DNS too
        m_s.save(appdata::settingsFile());
        emit serverEdited();
        showServerLink();
    };
    for (const core::SshProfile& p : std::as_const(m_s.servers)) {
        if (p.name != server) continue;
        const QString before = p.tailscaleHost;
        if (before == address) return;
        set(address);
        const QString says = address.isEmpty() ? QStringLiteral("%1 isn't reached through Tailscale any more.").arg(server)
                                               : QStringLiteral("%1 is %2 in Tailscale: used when its home address doesn't answer.").arg(server, machine);
        log(says);
        tell(says, QStringLiteral("ok"), QStringLiteral("Undo"), [this, set, before, server] {
            set(before);
            log(QStringLiteral("%1 is reached as before.").arg(server));
        });
        return;
    }
}

void NetworkPage::tailscaleStartService()
{
    const bool started = runElevated(QStringLiteral("C:/Windows/System32/WindowsPowerShell/v1.0/powershell.exe"),
                                     {QStringLiteral("-NoProfile"), QStringLiteral("-Command"),
                                      QStringLiteral("Set-Service Tailscale -StartupType Automatic; Start-Service Tailscale")});
    if (!started) {
        fail(QStringLiteral("Tailscale's service wasn't started: Windows' permission is needed for it."));
        return;
    }
    log(QStringLiteral("Starting Tailscale's service…"));
    m_serviceTries = 10;
    m_tsService->setEnabled(false);
    sayTailscale(QStringLiteral("Starting Tailscale's service…"), QStringLiteral("Tailscale's service is starting."));
    QTimer::singleShot(1500, this, &NetworkPage::tailscaleStatus);
}

void NetworkPage::tailscaleUpDown(bool up)
{
    const QString tool = tailscaleTool();
    if (tool.isEmpty()) return;
    const QString doing = up ? QStringLiteral("Connecting…") : QStringLiteral("Disconnecting…");
    sayTailscale(doing, doing);
    run(tool, {up ? QStringLiteral("up") : QStringLiteral("down")}, 30000, [this, up](int code, const QString& out, const QString& err) {
        const QString why = (err + out).simplified().left(300);
        if (code == 0) log(up ? QStringLiteral("Tailscale is connected.") : QStringLiteral("Tailscale is disconnected."));
        else fail((up ? QStringLiteral("Tailscale didn't connect. ") : QStringLiteral("Tailscale didn't disconnect. ")) + (why.isEmpty() ? QStringLiteral("Its own window may say why.") : QStringLiteral("It says: %1").arg(why)));
        tailscaleStatus();
    });
}

void NetworkPage::duckUpdate()
{
    const QString token = m_duckToken->text().trimmed();
    if (const QString why = core::duckNameProblem(m_duckDomains->text(), false); !why.isEmpty()) {
        fields::wrong(m_duckState, why, m_duckDomains);
        return;
    }
    if (token.isEmpty()) {
        fields::wrong(m_duckState, QStringLiteral("Type the token first: duckdns.org shows it once you're signed in."), m_duckToken);
        return;
    }
    QStringList names;
    for (const QString& one : m_duckDomains->text().split(QLatin1Char(','))) {
        QString name = one.trimmed();
        if (name.endsWith(QLatin1String(".duckdns.org"), Qt::CaseInsensitive)) name.chop(12);
        if (!name.isEmpty()) names << name;
    }
    m_s.duckDomains = m_duckDomains->text().trimmed();
    secrets::save(QStringLiteral("duckdns-token"), token);
    saveSettingsSoon();
    QUrl url(QStringLiteral("https://www.duckdns.org/update"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("domains"), names.join(QLatin1Char(',')));
    q.addQueryItem(QStringLiteral("token"), token);
    q.addQueryItem(QStringLiteral("ip"), QString());
    url.setQuery(q);
    QNetworkRequest req(url);
    req.setTransferTimeout(15000);
    fields::say(m_duckState, QStringLiteral("Updating…"));
    const int run = ++m_duckRun;
    QNetworkReply* r = m_net->get(req);
    connect(r, &QNetworkReply::finished, this, [this, r, run, busy = asking()] {
        r->deleteLater();
        const QByteArray body = r->readAll().trimmed();
        const int status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        // (Qt's own words name the whole address, and the token is in it.)
        QString why;
        if (r->error() != QNetworkReply::NoError) why = status > 0 ? QStringLiteral("DuckDNS answered with an error (%1). Try again later.").arg(status) : QStringLiteral("DuckDNS didn't answer. Is this computer online?");
        else if (!body.startsWith("OK")) why = QStringLiteral("DuckDNS didn't accept it. Check the domain and the token.");
        const QString done = QStringLiteral("Updated: the name points at this network now.");
        if (why.isEmpty()) log(QStringLiteral("DuckDNS: ") + done);
        else logError(why);
        if (run != m_duckRun) return;
        fields::say(m_duckState, why.isEmpty() ? QStringLiteral("✓ ") + done : why, why.isEmpty() ? QStringLiteral("ok") : QStringLiteral("err"));
        if (why.isEmpty()) QTimer::singleShot(1500, this, &NetworkPage::duckCheck);
    });
}

void NetworkPage::duckCheck()
{
    if (const QString why = core::duckNameProblem(m_duckDomains->text(), true); !why.isEmpty()) {
        fields::wrong(m_duckState, why, m_refreshing ? nullptr : m_duckDomains);
        return;
    }
    const QString first = m_duckDomains->text().split(QLatin1Char(','), Qt::SkipEmptyParts).value(0).trimmed();
    const QString host = first.contains(QLatin1Char('.')) ? first : first + QStringLiteral(".duckdns.org");
    fields::say(m_duckState, QStringLiteral("Checking where %1 points…").arg(host));
    const int run = ++m_duckRun;
    QNetworkRequest req(QUrl(QStringLiteral("https://api.ipify.org")));
    req.setTransferTimeout(10000);
    QNetworkReply* r = m_net->get(req);
    QPointer<NetworkPage> self(this);
    connect(r, &QNetworkReply::finished, this, [this, r, host, run, self, busy = asking()] {
        r->deleteLater();
        const QString publicIp = r->error() == QNetworkReply::NoError ? QString::fromUtf8(r->readAll()).trimmed() : QString();
        QHostInfo::lookupHost(host, this, [self, host, publicIp, run, busy](const QHostInfo& info) {
            if (!self || run != self->m_duckRun) return;
            QString points;
            for (const QHostAddress& a : info.addresses())
                if (a.protocol() == QAbstractSocket::IPv4Protocol) { points = a.toString(); break; }
            const QString ok = QStringLiteral("ok"), err = QStringLiteral("err"), warn = QStringLiteral("warn");
            QLabel* line = self->m_duckState;
            if (points.isEmpty() && publicIp.isEmpty()) fields::say(line, QStringLiteral("Nothing answered. Is this computer online?"), err);
            else if (points.isEmpty()) fields::say(line, QStringLiteral("%1 doesn't point anywhere yet. Update Now makes it point here.").arg(host), warn);
            else if (publicIp.isEmpty()) fields::say(line, QStringLiteral("%1 points at %2. This network's own address couldn't be read.").arg(host, points), warn);
            else if (points == publicIp) fields::say(line, QStringLiteral("✓ %1 points at %2, this network's address.").arg(host, points), ok);
            else fields::say(line, QStringLiteral("✕ %1 points at %2, but this network is at %3. Update Now mends that, if the server is on this network.").arg(host, points, publicIp), err);
        });
    });
}

void NetworkPage::npmLoad(bool asked)
{
    if (!m_npmButton->isEnabled()) return;
    const auto missing = [this, asked](const QString& what, QLineEdit* field) {
        if (asked) fields::wrong(m_npmState, what, field);
    };
    QString base = m_npmUrl->text().trimmed();
    const QString email = m_npmEmail->text().trimmed(), password = m_npmPassword->text();
    if (!base.isEmpty() && !base.contains(QLatin1String("://"))) base.prepend(QStringLiteral("http://"));
    while (base.endsWith(QLatin1Char('/'))) base.chop(1);
    if (base.isEmpty()) return missing(QStringLiteral("Type its address first."), m_npmUrl);
    if (const QUrl url(base, QUrl::StrictMode); !url.isValid() || url.host().isEmpty()) return missing(QStringLiteral("This isn't an address. It looks like http://192.168.1.20:81."), m_npmUrl);
    if (email.isEmpty()) return missing(QStringLiteral("Type the email first."), m_npmEmail);
    if (password.isEmpty()) return missing(QStringLiteral("Type the password first."), m_npmPassword);
    m_s.npmUrl = m_npmUrl->text().trimmed();
    m_s.npmEmail = email;
    secrets::save(QStringLiteral("npm"), password);
    saveSettingsSoon();

    m_npmButton->setEnabled(false);
    m_npmButton->setText(QStringLiteral("Loading…"));
    fields::say(m_npmState, QStringLiteral("Signing in…"));
    for (QLineEdit* e : {m_npmUrl, m_npmEmail, m_npmPassword}) fields::mark(e, false);
    // Whatever comes of it: the button works again, and the answer stands under it.
    QPointer<QWidget> was = window()->focusWidget();
    const auto done = [this, asked, was](const QString& says, const QString& tone, QLineEdit* field) {
        m_npmButton->setEnabled(true);
        m_npmButton->setText(QStringLiteral("Load Proxy Hosts"));
        if (tone == QLatin1String("err")) logError(QStringLiteral("Nginx Proxy Manager: ") + says);
        else log(QStringLiteral("Nginx Proxy Manager: ") + says);
        // (The cursor goes to the field only if nothing else was begun meanwhile.)
        const bool still = asked && window()->focusWidget() == was;
        if (tone == QLatin1String("err")) fields::wrong(m_npmState, says, still ? field : nullptr);
        else fields::say(m_npmState, QStringLiteral("✓ ") + says, tone);
    };
    QNetworkRequest req(QUrl(base + QStringLiteral("/api/tokens")));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setTransferTimeout(15000);
    const QByteArray body = QJsonDocument(QJsonObject{{QStringLiteral("identity"), email}, {QStringLiteral("secret"), password}}).toJson();
    QNetworkReply* r = m_net->post(req, body);
    connect(r, &QNetworkReply::finished, this, [this, r, base, done, busy = asking()] {
        r->deleteLater();
        const QJsonObject o = QJsonDocument::fromJson(r->readAll()).object();
        const QString token = o.value(QLatin1String("token")).toString();
        if (token.isEmpty()) {
            const int status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (o.value(QLatin1String("requires_2fa")).toBool()) done(QStringLiteral("This account asks for a second code, which isn't possible here. Use one without."), QStringLiteral("err"), m_npmEmail);
            else if (status == 400 || status == 401 || status == 403) done(QStringLiteral("The email or the password wasn't accepted."), QStringLiteral("err"), m_npmPassword);
            else done(r->error() == QNetworkReply::NoError ? QStringLiteral("Something else answers at this address. Nginx Proxy Manager is usually at port 81.") : whyNoAnswer(r), QStringLiteral("err"), m_npmUrl);
            return;
        }
        fields::say(m_npmState, QStringLiteral("Loading its proxy hosts…"));
        QNetworkRequest q(QUrl(base + QStringLiteral("/api/nginx/proxy-hosts?expand=certificate")));
        q.setRawHeader("Authorization", "Bearer " + token.toUtf8());
        q.setTransferTimeout(15000);
        QNetworkReply* hosts = m_net->get(q);
        connect(hosts, &QNetworkReply::finished, this, [this, hosts, done, busy] {
            hosts->deleteLater();
            if (hosts->error() != QNetworkReply::NoError) {
                const int status = hosts->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                done(status == 401 || status == 403 ? QStringLiteral("This account may not see the proxy hosts.") : QStringLiteral("It let you in, but didn't list its proxy hosts. Try again."), QStringLiteral("err"), m_npmEmail);
                return;
            }
            showHosts(core::parseNpmProxyHosts(hosts->readAll()));
            done(m_hostModel->rowCount() == 0 ? QStringLiteral("It has no proxy hosts yet.") : QStringLiteral("%1 loaded.").arg(core::fmt::countOf(m_hostModel->rowCount(), QStringLiteral("proxy host"), QStringLiteral("proxy hosts"))), QStringLiteral("ok"), nullptr);
        });
    });
}

void NetworkPage::showHosts(const QList<core::ProxyHost>& list)
{
    QList<QList<QStandardItem*>> rows;
    for (const core::ProxyHost& h : list) {
        QString cert = h.ssl ? QStringLiteral("Yes") : QStringLiteral("None"), tone = h.ssl ? QStringLiteral("ok") : QStringLiteral("muted");
        // By the date it runs out (the soonest first), those without a date after them.
        QString certKey = h.ssl ? QStringLiteral("2") : QStringLiteral("3");
        if (h.certificateExpires.isValid()) {
            const qint64 days = QDateTime::currentDateTime().daysTo(h.certificateExpires);
            const QString day = QLocale::system().toString(h.certificateExpires.date(), QLocale::ShortFormat);
            cert = days < 0 ? QStringLiteral("Expired %1").arg(day) : QStringLiteral("Until %1").arg(day);
            tone = days < 0 ? QStringLiteral("err") : days < 14 ? QStringLiteral("warn") : QStringLiteral("ok");
            certKey = QStringLiteral("1") + h.certificateExpires.toUTC().toString(Qt::ISODate);
        }
        QStandardItem* domains = cell(h.domains.join(QStringLiteral(", ")));
        domains->setData(h.domains.join(QLatin1Char(' ')) + QLatin1Char('\n') + h.forwardTo, kIdRole);
        QStandardItem* certificate = cell(cert, certKey);
        certificate->setData(tone, kToneRole);
        if (tone == QLatin1String("warn")) certificate->setToolTip(QStringLiteral("It ends in less than two weeks."));
        QStandardItem* on = cell(h.enabled ? QStringLiteral("On") : QStringLiteral("Off"));
        on->setData(h.enabled ? QStringLiteral("ok") : QStringLiteral("muted"), kToneRole);
        rows << QList<QStandardItem*>{domains, cell(h.forwardTo), certificate, on};
    }
    refill(m_hosts, m_hostModel, rows);
    m_hostsEmpty->show(QStringLiteral("No Proxy Hosts\n\nNginx Proxy Manager has none yet."), rows.isEmpty());
}

void NetworkPage::refreshAll(bool wanted)
{
    if (m_refreshing) return;
    const std::shared_ptr<void> all = asking();            // (until each has begun)
    m_refreshing = true;
    m_refreshWanted = wanted;
    showAsking();
    tailscaleStatus();
    if (!m_duckDomains->text().trimmed().isEmpty()) duckCheck();
    if (!m_npmUrl->text().trimmed().isEmpty() && !m_npmEmail->text().trimmed().isEmpty() && !m_npmPassword->text().isEmpty()) npmLoad(false);
}

void NetworkPage::showEvent(QShowEvent* e)
{
    Page::showEvent(e);
    if (!m_shownOnce) {   // the first look when the page is opened, not at the app's start
        m_shownOnce = true;
        refreshAll();
    }
}

QString NetworkPage::statusText() const
{
    if (!m_ts.ok) return m_ts.error.isEmpty() ? QStringLiteral("● Tailscale") : QStringLiteral("● Tailscale Off");
    return m_ts.state == QLatin1String("Running") ? QStringLiteral("● Tailscale Connected") : QStringLiteral("● Tailscale Off");
}

QString NetworkPage::statusTone() const { return m_ts.ok && m_ts.state == QLatin1String("Running") ? QStringLiteral("ok") : QStringLiteral("idle"); }
void NetworkPage::setActivityShown(bool shown) { m_cards->setOpen(kActivity, shown); }
bool NetworkPage::activityShown() const { return m_cards->isOpen(kActivity); }
void NetworkPage::resetView()
{
    m_cards->resetView();
    m_devices->resetColumns();   // widths, order and sort as at the start; the wide columns fill the lists again
    m_hosts->resetColumns();
}

void NetworkPage::saveState()
{
    m_devices->keepState();
    m_hosts->keepState();
}

void NetworkPage::log(const QString& text, bool detailed)
{
    if (detailed && !m_s.detailedLog) return;
    m_log->add(text, takeTone());
}

void NetworkPage::saveSettingsSoon() { m_saveTimer.start(); }
