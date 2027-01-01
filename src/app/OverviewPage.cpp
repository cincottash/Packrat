#include "OverviewPage.h"

#include "CardSnap.h"
#include "Alerts.h"
#include "AppData.h"
#include "ReadOnly.h"
#include "DashParts.h"
#include "Dashboard.h"
#include "HealthView.h"
#include "MenuHelp.h"
#include "Net.h"
#include "Notice.h"
#include "PathCombo.h"
#include "ScrollArea.h"
#include "ServerDialog.h"
#include "SshConnection.h"
#include "core/Format.h"
#include "core/Ssh.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyle>
#include <QTabBar>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <utility>

using namespace core::facts;
using dash::Number;
using dash::Rows;

namespace {

constexpr int kSampleEvery = 4000, kFactsEvery = 60000, kOwnEvery = 1500;

void setTone(QLabel* l, const QString& tone)
{
    if (l->property("tone").toString() == tone) return;
    l->setProperty("tone", tone);
    l->style()->unpolish(l);
    l->style()->polish(l);
}

QString percent(double v) { return core::fmt::percent(v, v > 0 && v < 0.95 ? 1 : 0); }
QString degrees(double v) { return QStringLiteral("%1 °C").arg(qRound(v)); }
QString heatTone(double v) { return v >= 90 ? QStringLiteral("err") : v >= 80 ? QStringLiteral("warn") : QString(); }

// Runs on the connection's thread.
QString ask(core::SshSession& s, const QString& command)
{
    QByteArray out;
    QString e;
    s.look(command, &out, nullptr, nullptr, &e);
    return QString::fromUtf8(out);
}

// "rsync" as said to somebody who didn't start it.
QString program(const Moving& m)
{
    static const QHash<QString, QString> h = {
        {QStringLiteral("sftp-server"), QStringLiteral("Upload")}, {QStringLiteral("scp"), QStringLiteral("Copying")},     {QStringLiteral("cp"), QStringLiteral("Copying")},
        {QStringLiteral("mv"), QStringLiteral("Moving")},          {QStringLiteral("curl"), QStringLiteral("Downloading")}, {QStringLiteral("wget"), QStringLiteral("Downloading")},
        {QStringLiteral("wget2"), QStringLiteral("Downloading")},  {QStringLiteral("aria2c"), QStringLiteral("Downloading")}, {QStringLiteral("yt-dlp"), QStringLiteral("Downloading")},
        {QStringLiteral("ffmpeg"), QStringLiteral("Converting")},  {QStringLiteral("rsync"), QStringLiteral("rsync")},      {QStringLiteral("rclone"), QStringLiteral("rclone")},
        {QStringLiteral("unzip"), QStringLiteral("Unpacking")},    {QStringLiteral("unrar"), QStringLiteral("Unpacking")},  {QStringLiteral("7z"), QStringLiteral("Unpacking")},
        {QStringLiteral("7za"), QStringLiteral("Unpacking")},      {QStringLiteral("7zz"), QStringLiteral("Unpacking")},    {QStringLiteral("tar"), QStringLiteral("Packing or Unpacking")}};
    if (m.program == QLatin1String("sftp-server") && !m.in) return QStringLiteral("Download");
    return h.value(m.program, m.program);
}

}  // namespace

OverviewPage::OverviewPage(Settings& s, QWidget* parent) : Page(parent), m_s(s), m_conn(new SshConnection(this))
{
    setProperty("thin", true);
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(400);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] { m_s.save(appdata::settingsFile()); });

    auto* all = new QVBoxLayout(this);
    all->setContentsMargins(0, 0, 0, 0);
    all->setSpacing(0);
    m_tabs = new QTabBar;
    m_tabs->setDrawBase(false);
    m_tabs->setExpanding(false);
    m_tabs->setUsesScrollButtons(true);
    m_tabs->setElideMode(Qt::ElideNone);
    m_tabs->addTab(QStringLiteral("Dashboard"));
    m_tabs->addTab(QStringLiteral("Health and Alerts"));
    m_health = new HealthView(s, this);
    auto* tabs = new QHBoxLayout;
    tabs->setContentsMargins(12, 10, 12, 0);
    tabs->addWidget(m_tabs, 1);
    tabs->addWidget(m_health->chooser());
    all->addLayout(tabs);
    m_stack = new QStackedWidget;
    all->addWidget(m_stack, 1);
    auto* first = new QWidget;
    m_stack->addWidget(first);
    m_stack->addWidget(m_health);

    auto* b = new QVBoxLayout(first);
    gaps::page(b);

    auto* top = new QFrame;
    top->setObjectName(QStringLiteral("card"));
    auto* h = new QHBoxLayout(top);
    h->setContentsMargins(14, 9, 10, 9);
    h->setSpacing(8);
    m_dot = new QLabel(QStringLiteral("●"));
    m_name = new QLabel;
    m_name->setObjectName(QStringLiteral("value"));
    m_name->setTextFormat(Qt::PlainText);
    m_about = new QLabel;
    m_about->setObjectName(QStringLiteral("muted"));
    m_about->setTextFormat(Qt::PlainText);
    m_about->setWordWrap(true);
    const auto pill = [] {
        auto* l = new QPushButton;
        l->setObjectName(QStringLiteral("pill"));
        l->setProperty("tone", QStringLiteral("warn"));
        l->setCursor(Qt::PointingHandCursor);
        l->hide();
        return l;
    };
    m_failed = pill();
    m_failed->setProperty("tone", QStringLiteral("err"));
    m_restart = pill();
    m_restart->setText(QStringLiteral("Restart needed"));
    m_restart->setToolTip(QStringLiteral("An update that was installed only counts after the server restarts. A click types the command for it into the Console; it runs when you press Enter there."));
    m_updates = pill();
    connect(m_failed, &QPushButton::clicked, this, &OverviewPage::failedMenu);
    connect(m_restart, &QPushButton::clicked, this, [this] { emit consoleWanted(QStringLiteral("sudo reboot")); });
    connect(m_updates, &QPushButton::clicked, this, [this] { emit consoleWanted(QStringLiteral("sudo apt update && sudo apt upgrade")); });
    m_servers = new PathCombo(18);
    m_servers->setToolTip(QStringLiteral("Which of your servers."));
    m_customize = new QPushButton(QStringLiteral("Customize"));
    m_customize->setToolTip(QStringLiteral("Choose which cards there are, and move and size them."));
    m_refresh = new QPushButton(QStringLiteral("Refresh"));
    m_refresh->setToolTip(QStringLiteral("Asks the server again (F5). The page also does this automatically while it's open."));
    h->addWidget(m_dot);
    h->addWidget(m_name);
    h->addWidget(m_about, 1);
    h->addWidget(m_failed);
    h->addWidget(m_restart);
    h->addWidget(m_updates);
    h->addWidget(m_servers);
    h->addWidget(m_customize);
    h->addWidget(m_refresh);
    b->addWidget(top);
    connect(m_customize, &QPushButton::clicked, this, [this] { m_board->setCustomizing(!m_board->customizing()); });
    connect(m_refresh, &QPushButton::clicked, this, &OverviewPage::refresh);
    connect(m_servers, &QComboBox::activated, this, [this] {
        const QString name = m_servers->currentData().toString();
        if (name == m_s.overviewServer && m_connectedHere) return;
        disconnectNow();
        m_s.overviewServer = name;
        m_facts = {};
        m_meter.clear();
        saveSettingsSoon();
        connectNow(true);
    });

    m_banner = new QFrame;
    m_banner->setObjectName(QStringLiteral("card"));
    auto* bh = new QHBoxLayout(m_banner);
    bh->setContentsMargins(14, 9, 14, 9);
    m_bannerText = new QLabel;
    m_bannerText->setWordWrap(true);
    m_bannerText->setTextFormat(Qt::PlainText);
    setTone(m_bannerText, QStringLiteral("warn"));
    bh->addWidget(m_bannerText, 1);
    b->addWidget(m_banner);

    m_notice = new Notice;
    b->addWidget(m_notice, 1);

    m_board = new Dashboard(s, QStringLiteral("overview"));
    m_board->grid()->setWidens(true);
    m_board->grid()->setRowHeights(78, 96);   // two rows hold four lines: in a small window the page scrolls, not each card
    addCards();
    m_board->start();
    b->addWidget(m_board, 1);
    LineUp::with(this, {top});
    connect(m_board, &Dashboard::changed, this, &OverviewPage::saveSettingsSoon);
    connect(m_board, &Dashboard::customizingChanged, this, [this](bool on) {
        m_customize->setText(on ? QStringLiteral("Done") : QStringLiteral("Customize"));
        m_customize->setToolTip(on ? QStringLiteral("Puts the list of cards away. The cards stay as they are now.") : QStringLiteral("Choose which cards there are, and move and size them."));
        m_customize->setObjectName(on ? QStringLiteral("primary") : QString());
        m_customize->style()->unpolish(m_customize);
        m_customize->style()->polish(m_customize);
    });
    connect(m_board->grid(), &DashGrid::shownChanged, this, [this](const QString& id) {
        showParts(id);
        showCards();
    });
    connect(m_board->grid(), &DashGrid::partsChanged, this, [this](const QString& id) {
        showParts(id);
        showCards();
        if (m_connectedHere) askSample();
    });
    for (const DashGrid::Kind& k : m_board->grid()->kinds()) showParts(k.id);

    m_menu = new QMenu(QStringLiteral("&Overview"), this);
    m_menu->addAction(QStringLiteral("&Refresh"), this, &OverviewPage::refresh)->setShortcut(QKeySequence(Qt::Key_F5));
    m_menu->addAction(QStringLiteral("C&ustomize Cards"), this, [this] { m_customize->click(); });
    m_menu->addSeparator();
    m_menu->addAction(QStringLiteral("&Connect"), this, [this] { connectNow(); });
    m_menu->addAction(QStringLiteral("&Disconnect"), this, &OverviewPage::disconnectNow);
    connect(m_menu, &QMenu::aboutToShow, this, [this] {
        const QList<QAction*> a = m_menu->actions();
        if (tab() == HealthTab) {                     // its cards are moved, not chosen; and F5 is Look Now
            const Alerts* al = Alerts::it();
            a.at(1)->setText(QStringLiteral("C&ustomize Cards"));
            menus::setAvailable(a.at(0), al->isOn() && al->watchedServers() > 0 && !al->isLooking(), al->isLooking() ? QStringLiteral("A look is under way.") : QStringLiteral("No server is watched."), QStringLiteral("Asks the watched servers now."));
            const QString there = QStringLiteral("That is for the Dashboard tab.");
            for (const int i : {1, 3, 4}) menus::setAvailable(a.at(i), false, there);
            return;
        }
        a.at(1)->setText(m_board->customizing() ? QStringLiteral("Done C&ustomizing") : QStringLiteral("C&ustomize Cards"));
        const bool board = m_board->isVisibleTo(this);
        menus::setAvailable(a.at(0), m_connectedHere, QStringLiteral("Connect to the server first."));
        menus::setAvailable(a.at(1), board, QStringLiteral("Connect to the server first."));
        menus::setAvailable(a.at(3), server() && !m_connectedHere && !m_connecting, !server() ? QStringLiteral("Add a server on the Files page first.") : QStringLiteral("Already connected."));
        menus::setAvailable(a.at(4), m_connectedHere, QStringLiteral("Not connected."));
    });
    menus::releaseOnHide(m_menu);

    m_factsTimer.setInterval(kFactsEvery);
    connect(&m_factsTimer, &QTimer::timeout, this, &OverviewPage::askFacts);
    m_sampleTimer.setInterval(kSampleEvery);
    connect(&m_sampleTimer, &QTimer::timeout, this, &OverviewPage::askSample);
    m_ownTimer.setInterval(kOwnEvery);   // what the app does itself needs no server
    connect(&m_ownTimer, &QTimer::timeout, this, [this] {
        const DashGrid* g = m_board->grid();
        if (!m_sample && (g->isShown(QStringLiteral("watching")) || g->isShown(QStringLiteral("jellyfin")) || (g->isShown(QStringLiteral("now")) && g->partShown(QStringLiteral("now"), QStringLiteral("watching"))))) emit watchingWanted();
        showCards();
    });
    m_lost.setSingleShot(true);
    connect(&m_lost, &QTimer::timeout, this, [this] {
        if (isVisible() && !m_connecting) connectNow(true);
    });
    // The password was typed on another page: the one this page waits for too.
    connect(&SignIns::all(), &SignIns::worked, this, [this](const QString& name) {
        const core::SshProfile* p = server();
        if (!p || p->name != name || !m_asksSecret || m_connecting || m_sample) return;
        m_asksSecret = false;
        m_signedIn = true;                          // out of sight: as soon as the page is opened
        m_error.clear();
        if (isVisible()) connectNow(true);
        else showAll();
    });
    const auto open = [this](int i) {
        m_stack->setCurrentIndex(i);
        m_health->chooser()->setVisible(i == HealthTab);
    };
    m_tabs->setCurrentIndex(s.overviewTab == QLatin1String("health") ? HealthTab : DashboardTab);
    open(m_tabs->currentIndex());
    connect(m_tabs, &QTabBar::currentChanged, this, [this, open](int i) {
        untell();
        open(i);
        m_s.overviewTab = i == HealthTab ? QStringLiteral("health") : QStringLiteral("dashboard");
        saveSettingsSoon();
        lookAtServer();
        emit statusChanged();
    });
    connect(m_health, &HealthView::changed, this, &OverviewPage::saveSettingsSoon);
    connect(m_health, &HealthView::serverEdited, this, &OverviewPage::serverEdited);
    connect(m_health, &HealthView::serversWanted, this, &OverviewPage::serversWanted);
    connect(m_health, &HealthView::pageWanted, this, &OverviewPage::pageWanted);
    connect(m_health, &HealthView::guideWanted, this, &OverviewPage::guideWanted);
    connect(m_health, &HealthView::consoleWanted, this, &OverviewPage::consoleOnWanted);
    connect(m_health, &HealthView::spaceWanted, this, &OverviewPage::spaceWanted);
    connect(m_health, &HealthView::dashboardWanted, this, [this](const QString& name) {
        showTab(DashboardTab);
        const int i = m_servers->findData(name);
        if (i < 0 || i == m_servers->currentIndex()) return;
        m_servers->setCurrentIndex(i);
        emit m_servers->activated(i);
    });
    connect(Alerts::it(), &Alerts::changed, this, &OverviewPage::alertsChanged);
    serversChanged();
    alertsChanged();
}

OverviewPage::~OverviewPage()
{
    m_conn->stop();
    m_conn->cut();
}

// ---------------------------------------------------------------------------------------------------------------
// The cards there are

Rows* OverviewPage::rowsCard(QVBoxLayout* into, int look, const QString& empty)
{
    auto* r = new Rows(Rows::Look(look));
    r->setEmptyText(empty);
    connect(r, &Rows::opened, this, &OverviewPage::pageWanted);
    into->addWidget(dash::scrolled(r), 1);
    return r;
}

void OverviewPage::addCards()
{
    using Kind = DashGrid::Kind;
    const QString server = QStringLiteral("Server"), activity = QStringLiteral("Activity"), services = QStringLiteral("Services");
    const auto number = [this](Number** n) {
        return [this, n](QVBoxLayout* l) { l->addWidget(*n = new Number, 1); };
    };
    const auto list = [this](Rows** r, Rows::Look look, const char* empty = "") {
        return [this, r, look, empty](QVBoxLayout* l) { *r = rowsCard(l, look, QString::fromUtf8(empty)); };
    };
    const auto q = [](const char* t) { return QString::fromUtf8(t); };
    const auto page = [this](const char* key) { return [this, key = QString::fromLatin1(key)] { emit pageWanted(key); }; };

    // Server
    m_board->add(Kind{.id = q("drives"), .name = q("Drives"), .group = server, .usual = QRect(0, 0, 6, 2), .least = QSize(3, 2), .fill = list(&m_drives, Rows::Bars),
                      .tip = q("Every drive in the server with its free space. A new one shows up automatically."), .opens = page("server"), .page = q("Files")});
    m_board->add(Kind{.id = q("cpu"), .name = q("Processor"), .group = server, .usual = QRect(6, 0, 3, 2), .fill = [this](QVBoxLayout* l) {
                          l->addWidget(m_cpu = new Number, 1);
                          m_busiest = rowsCard(l, Rows::Facts);
                      },
                      .parts = {{q("past"), q("The Last Minutes")}, {q("load"), q("Load")}, {q("programs"), q("Busiest Programs")}}, .partsOff = {q("load"), q("programs")},
                      .tip = q("How busy the processor is.")});
    m_board->add(Kind{.id = q("memory"), .name = q("Memory"), .group = server, .usual = QRect(9, 0, 3, 2), .fill = [this](QVBoxLayout* l) {
                          l->addWidget(m_memory = new Number, 1);
                          m_largest = rowsCard(l, Rows::Facts);
                      },
                      .parts = {{q("past"), q("The Last Minutes")}, {q("swap"), q("Swap")}, {q("programs"), q("Largest Programs")}}, .partsOff = {q("swap"), q("programs")},
                      .tip = q("How much of the memory is in use.")});
    m_board->add(Kind{.id = q("temperature"), .name = q("Temperature"), .group = server, .usual = QRect(8, 4, 2, 2), .fill = [this](QVBoxLayout* l) {
                          l->addWidget(m_heat = new Number, 1);
                          m_heatRows = rowsCard(l, Rows::Facts);
                      },
                      .parts = {{q("others"), q("Every Sensor")}}, .partsOff = {q("others")}, .tip = q("The processor's temperature, and the other sensors'.")});
    m_board->add(Kind{.id = q("speed"), .name = q("Network Speed"), .group = server, .usual = QRect(0, 0, 4, 3), .atStart = false, .fill = number(&m_speed), .tip = q("What comes in and goes out, in one card.")});
    m_board->add(Kind{.id = q("in"), .name = q("Coming In"), .group = server, .usual = QRect(4, 2, 4, 2), .fill = number(&m_in), .tip = q("How fast data arrives at the server.")});
    m_board->add(Kind{.id = q("out"), .name = q("Going Out"), .group = server, .usual = QRect(8, 2, 4, 2), .fill = number(&m_out), .tip = q("How fast data leaves the server.")});
    m_board->add(Kind{.id = q("hardware"), .name = q("Hardware"), .group = server, .usual = QRect(0, 4, 4, 2), .least = QSize(3, 2), .fill = list(&m_hardware, Rows::Facts),
                      .parts = {{q("processor"), q("Processor")}, {q("graphics"), q("Graphics")}, {q("memory"), q("Memory")}, {q("board"), q("Board")}, {q("system"), q("System")}, {q("kernel"), q("Kernel")}},
                      .tip = q("What is built in, and the system it runs.")});
    m_board->add(Kind{.id = q("up"), .name = q("Up For"), .group = server, .usual = QRect(10, 4, 2, 2), .fill = number(&m_up), .tip = q("How long it has been running since its last restart.")});
    m_board->add(Kind{.id = q("updates"), .name = q("Updates"), .group = server, .usual = QRect(0, 0, 4, 3), .atStart = false, .least = QSize(3, 2), .fill = [this](QVBoxLayout* l) {
                          l->addWidget(m_updateNumber = new Number);
                          m_updateNumber->setMaximumHeight(m_updateNumber->minimumSizeHint().height() + 4);   // the rest is for the rows under it
                          m_updateRows = rowsCard(l, Rows::Facts);
                          m_updateButton = new QPushButton(QStringLiteral("Update in the Console…"));
                          m_updateButton->setToolTip(QStringLiteral("Types the command that installs them into the Console. It runs when you press Enter there."));
                          connect(m_updateButton, &QPushButton::clicked, this, [this] { emit consoleWanted(QStringLiteral("sudo apt update && sudo apt upgrade")); });
                          l->addWidget(m_updateButton, 0, Qt::AlignLeft);
                      },
                      .tip = q("Updates that are waiting for the server's system.")});
    // Activity
    m_board->add(Kind{.id = q("now"), .name = q("Happening Now"), .group = activity, .usual = QRect(0, 2, 4, 2), .least = QSize(3, 2),
                      .fill = list(&m_now, Rows::Table, "Nothing is being downloaded, copied, watched or updated right now."),
                      .parts = {{q("app"), q("What Packrat Does")}, {q("server"), q("Copies on the Server")}, {q("watching"), q("Who Is Watching")}, {q("upkeep"), q("Updates and Backups")}},
                      .tip = q("Downloads, uploads, copies, updates, and what is being watched.")});
    m_board->add(Kind{.id = q("transfers"), .name = q("Transfers"), .group = activity, .usual = QRect(0, 0, 6, 3), .atStart = false, .least = QSize(3, 2),
                      .fill = list(&m_transfers, Rows::Table, "No files are on their way."), .tip = q("Files on their way to the server, from it, and inside it."), .opens = page("transfer"), .page = q("Transfer")});
    m_board->add(Kind{.id = q("torrents"), .name = q("Torrents"), .group = activity, .usual = QRect(0, 0, 6, 3), .atStart = false, .least = QSize(3, 2),
                      .fill = list(&m_torrents, Rows::Table, "No torrent is downloading."), .tip = q("The torrents that are downloading."), .opens = page("torrents"), .page = q("Torrents")});
    m_board->add(Kind{.id = q("watching"), .name = q("Who Is Watching"), .group = activity, .usual = QRect(0, 0, 6, 3), .atStart = false, .least = QSize(3, 2),
                      .fill = list(&m_watching, Rows::Table, "Nobody is watching right now."), .tip = q("What Jellyfin is playing, and for whom."), .opens = page("jellyfin"), .page = q("Jellyfin")});
    m_board->add(Kind{.id = q("people"), .name = q("Signed In"), .group = activity, .usual = QRect(0, 0, 4, 3), .atStart = false, .least = QSize(3, 2),
                      .fill = list(&m_people, Rows::Table, "Nobody is signed in on the server's console."), .tip = q("Who has a console open on the server, and from where.")});
    // Services
    m_board->add(Kind{.id = q("connections"), .name = q("Connections"), .group = services, .usual = QRect(4, 4, 4, 2), .least = QSize(3, 2), .fill = list(&m_connections, Rows::Facts),
                      .parts = {{q("way"), q("Reached By")}, {q("tailscale"), q("Tailscale")}, {q("internet"), q("Internet")}, {q("jellyfin"), q("Jellyfin")}, {q("docker"), q("Docker")}, {q("sharing"), q("File Sharing")}},
                      .tip = q("How this PC reaches the server, and which of its services run.")});
    m_board->add(Kind{.id = q("containers"), .name = q("Docker Containers"), .group = services, .usual = QRect(0, 0, 6, 3), .atStart = false, .least = QSize(3, 2),
                      .fill = list(&m_containers, Rows::Table, "No containers."), .tip = q("Every container and whether it runs."), .opens = page("docker"), .page = q("Docker")});
    m_board->add(Kind{.id = q("jellyfin"), .name = q("Jellyfin"), .group = services, .usual = QRect(0, 0, 4, 3), .atStart = false, .least = QSize(3, 2), .fill = list(&m_jellyfinRows, Rows::Facts), .tip = q("The media server: whether it runs, and what it holds."), .opens = page("jellyfin"), .page = q("Jellyfin")});
    m_board->add(Kind{.id = q("tailscale"), .name = q("Tailscale"), .group = services, .usual = QRect(0, 0, 4, 3), .atStart = false, .least = QSize(3, 2), .fill = list(&m_tailscaleRows, Rows::Facts), .tip = q("The private network, on this PC and on the server."), .opens = page("tailscale"), .page = q("Tailscale")});
    m_board->add(Kind{.id = q("vpn"), .name = q("VPN"), .group = services, .usual = QRect(0, 0, 4, 3), .atStart = false, .least = QSize(3, 2), .fill = [this](QVBoxLayout* l) {
                          l->addWidget(m_vpnState = new Number, 1);
                          m_vpnButton = new QPushButton;
                          connect(m_vpnButton, &QPushButton::clicked, this, [this] {
                              if (const Side v = m_vpn ? m_vpn() : Side(); v.known) emit vpnWanted(!v.on);
                          });
                          l->addWidget(m_vpnButton, 0, Qt::AlignLeft);
                      },
                      .tip = q("This PC's VPN, with its switch."), .opens = page("vpn"), .page = q("VPN")});
}

void OverviewPage::showParts(const QString& id)
{
    DashGrid* g = m_board->grid();
    const auto area = [](Rows* r) { return r->parentWidget()->parentWidget(); };   // its scroll area
    if (id == QLatin1String("cpu") && m_busiest) area(m_busiest)->setVisible(g->partShown(id, QStringLiteral("programs")));
    if (id == QLatin1String("memory") && m_largest) area(m_largest)->setVisible(g->partShown(id, QStringLiteral("programs")));
    if (id == QLatin1String("temperature") && m_heatRows) area(m_heatRows)->setVisible(g->partShown(id, QStringLiteral("others")));
}

// ---------------------------------------------------------------------------------------------------------------
// The server

const core::SshProfile* OverviewPage::server() const
{
    for (const QString& name : {m_s.overviewServer, m_s.currentServer})
        for (const core::SshProfile& p : m_s.servers)
            if (!name.isEmpty() && p.name == name) return &p;
    return m_s.servers.isEmpty() ? nullptr : &m_s.servers.first();
}

void OverviewPage::serversChanged()
{
    Alerts::it()->serversChanged();
    const QSignalBlocker quiet(m_servers);
    m_servers->clear();
    for (const core::SshProfile& p : m_s.servers) m_servers->addItem(p.name, p.name);
    ReadOnly::mark(m_servers);
    const core::SshProfile* p = server();
    if (p) m_servers->setCurrentIndex(m_servers->findData(p->name));
    if (m_connectedHere && !m_sample && (!p || p->name != m_conn->profile().name)) disconnectNow();
    if ((m_asksSecret || m_firstTime) && !m_connecting) {   // its password may be saved now, or it's another one
        m_asksSecret = m_firstTime = false;
        m_signedIn = true;
        m_error.clear();
        if (isVisible()) return connectNow(true);
    }
    showAll();
}

void OverviewPage::connectNow(bool quiet)
{
    const core::SshProfile* chosen = server();
    if (!chosen || m_connecting || m_sample) return;
    const core::SshProfile p = *chosen;
    m_connecting = true;
    m_firstTime = m_asksSecret = m_signedIn = false;
    m_error.clear();
    showAll();
    emit statusChanged();
    if (quiet) {
        connectQuietly(m_conn, p, [this, p](bool ok, const QString& error) { connected(ok, error, p); });
        return;
    }
    connectServer(m_conn, p, this, [this, p](bool ok, const QString& error) { connected(ok, error, p); }, [this](const core::SshProfile& changed) {
        storeServer(m_s.servers, changed);
        saveSettingsSoon();
        emit serverEdited();
    }, true);
}

void OverviewPage::connected(bool ok, const QString& error, const core::SshProfile& p)
{
    m_connecting = false;
    if (!ok) {
        m_firstTime = error == notTrusted();
        m_asksSecret = wantsSecret(p, error);
        m_error = wasCancelled(error) ? QString() : error;
        if (m_asksSecret || m_firstTime) m_connectedHere = false;   // only its user can help now: trying again by itself would be refused each time
        if (m_connectedHere) m_lost.start(20000);   // it was connected a moment ago: tried again as long as the page is open
        showAll();
        emit statusChanged();
        return;
    }
    const core::SshProfile* now = server();
    if (!now || now->name != p.name) {              // another one was chosen meanwhile
        m_conn->close();
        connectNow(true);
        return;
    }
    m_connectedHere = true;
    m_lost.stop();
    if (!m_s.overviewConnects || m_s.overviewServer != p.name) {
        m_s.overviewConnects = true;
        m_s.overviewServer = p.name;
        saveSettingsSoon();
    }
    m_askedFacts = m_askedSample = false;
    showAll();
    emit statusChanged();
    askFacts();
    askSample();
}

void OverviewPage::disconnectNow()
{
    if (m_sample) return;
    m_lost.stop();
    m_connectedHere = m_askedFacts = m_askedSample = false;
    m_firstTime = m_asksSecret = m_signedIn = false;
    m_error.clear();
    m_facts = {};
    m_meter.clear();
    m_conn->stop();
    m_conn->close();
    if (m_s.overviewConnects) {
        m_s.overviewConnects = false;   // asked for by hand: the page doesn't connect by itself next time
        saveSettingsSoon();
    }
    m_board->setCustomizing(false);
    showAll();
    emit statusChanged();
}

void OverviewPage::askFacts()
{
    if (!m_connectedHere || m_askedFacts || m_sample || m_connecting) return;
    m_askedFacts = true;
    m_conn->run<QString>([](core::SshSession& s) { return ask(s, factsCommand()); }, [this, name = m_conn->profile().name](const QString& out) {
        if (!m_connectedHere || m_conn->profile().name != name) return;
        m_askedFacts = false;
        const bool byHand = std::exchange(m_refreshing, false);
        const Facts f = parseFacts(out);
        if (f.ok) {
            m_error.clear();
            take(f);
            if (byHand) tell(QStringLiteral("Asked %1 again.").arg(name), QStringLiteral("ok"));
        } else if (!m_connecting && !m_lost.isActive()) {   // the server restarted, or the PC slept
            m_error = QStringLiteral("The server didn't answer.");
            m_lost.start(3000);
            showAll();
        }
    });
}

void OverviewPage::askSample()
{
    if (!m_connectedHere || m_askedSample || m_sample || m_connecting) return;
    const DashGrid* g = m_board->grid();
    const bool programs = (g->isShown(QStringLiteral("cpu")) && g->partShown(QStringLiteral("cpu"), QStringLiteral("programs"))) ||
                          (g->isShown(QStringLiteral("memory")) && g->partShown(QStringLiteral("memory"), QStringLiteral("programs")));
    m_askedSample = true;
    m_conn->run<QString>([programs](core::SshSession& s) { return ask(s, sampleCommand(programs)); }, [this, name = m_conn->profile().name](const QString& out) {
        if (!m_connectedHere || m_conn->profile().name != name) return;
        m_askedSample = false;
        const Sample s = parseSample(out);
        if (s.ok) take(s);
    });
}

void OverviewPage::take(const Facts& f)
{
    m_facts = f;
    m_lastFacts.start();
    // What the cards can show depends on what there is.
    QList<QPair<QString, QString>> drives;
    for (const Drive& d : f.drives) drives << qMakePair(d.mount, d.title());
    m_board->grid()->setParts(QStringLiteral("drives"), drives.size() > 1 ? drives : QList<QPair<QString, QString>>());
    showAll();
    emit statusChanged();
}

void OverviewPage::take(const Sample& s)
{
    if (m_lastSample.isValid() && m_lastSample.elapsed() > 5 * kSampleEvery) m_meter.clear();   // the page was closed: a line with a hole in it would be wrong
    m_lastSample.start();
    m_meter.add(s);
    if (!m_meter.ready()) QTimer::singleShot(1000, this, &OverviewPage::askSample);   // how busy it is takes two looks: not a whole turn of "…"
    showHead();
    showCards();
}

void OverviewPage::refresh()
{
    if (m_sample) return;
    if (tab() == HealthTab) return Alerts::it()->lookNow();
    if (!m_connectedHere) return connectNow();
    m_refreshing = true;
    askFacts();
    askSample();
    emit lookWanted();
}

// ---------------------------------------------------------------------------------------------------------------
// What's shown

void OverviewPage::setPages(const QList<Page*>& pages)
{
    m_pages.clear();
    for (Page* p : pages) m_pages << p;
}

void OverviewPage::showAll()
{
    const bool there = m_facts.ok && (m_connectedHere || m_sample);
    const core::SshProfile* p = server();
    m_banner->setVisible(there && !m_error.isEmpty());
    m_bannerText->setText(m_connecting ? QStringLiteral("The connection broke. Connecting again…") : QStringLiteral("%1 What's shown is from before; it's tried again automatically.").arg(m_error));
    m_board->setVisible(there);
    m_notice->setVisible(!there);
    m_name->parentWidget()->setVisible(p || m_sample);   // (without a server the page says so once, in its middle)
    m_customize->setVisible(there);
    m_refresh->setVisible(there);
    if (!there) {
        Notice::Server s;
        s.server = p;
        s.connecting = m_connecting;
        s.firstTime = m_firstTime;
        s.asksSecret = m_asksSecret;
        s.error = m_error;
        s.what = QStringLiteral("How your server is doing, at a glance: its drives, how busy it is, what is being copied and who is watching.");
        if (p) s.what += QStringLiteral(" It only reads there.");
        s.connectNow = [this] { connectNow(); };
        s.add = [this] { emit serversWanted(); };
        s.edit = [this] { if (const core::SshProfile* q = server()) emit serverEditWanted(q->name); };
        s.guide = [this] { emit guideWanted(QStringLiteral("server")); };
        if (m_connectedHere && !m_connecting && m_error.isEmpty()) m_notice->say(QStringLiteral("Asking %1…").arg(p ? p->name : QString()), QString());
        else m_notice->sayServer(s);
    }
    showHead();
    if (there) showCards();
}

void OverviewPage::showHead()
{
    const bool there = m_facts.ok && (m_connectedHere || m_sample);
    const core::SshProfile* p = server();
    m_name->setText(p ? p->name : QStringLiteral("No Server"));
    setTone(m_dot, m_connecting ? QStringLiteral("busy") : there ? (m_error.isEmpty() ? QStringLiteral("ok") : QStringLiteral("warn")) : QString());
    QStringList about;
    if (there) {
        QString system = m_facts.system;
        if (system.endsWith(QLatin1String(" LTS"))) system.chop(4);
        about << system;
        if (m_meter.last().ok) about << QStringLiteral("up %1").arg(upText(m_meter.last().up).replace(QLatin1String(", "), QLatin1String(" ")));
    } else {
        about << (m_connecting ? QStringLiteral("Connecting…") : m_connectedHere ? QStringLiteral("Asking…") : p ? QStringLiteral("Not Connected") : QString());
    }
    m_about->setText(about.join(QStringLiteral(", ")));
    m_restart->setVisible(there && m_facts.restartNeeded);
    m_updates->setVisible(there && m_facts.updates > 0);
    m_updates->setText(m_facts.updates == 1 ? QStringLiteral("1 update waiting") : QStringLiteral("%1 updates waiting").arg(core::fmt::count(m_facts.updates)));
    m_updates->setToolTip((m_facts.securityUpdates > 0 ? QStringLiteral("%1 for security. ").arg(core::fmt::countOf(m_facts.securityUpdates, QStringLiteral("of them is"), QStringLiteral("of them are"))) : QString()) +
                          QStringLiteral("A click types the command that installs them into the Console; it runs when you press Enter there."));
    const qsizetype failed = m_facts.failedServices.size();
    m_failed->setVisible(there && failed > 0);
    m_failed->setText(failed == 1 ? QStringLiteral("%1 failed").arg(m_facts.failedServices.value(0)) : QStringLiteral("%1 services failed").arg(failed));
    m_failed->setToolTip(QStringLiteral("Services of the server that stopped with an error: %1. A click shows what can be done.").arg(m_facts.failedServices.join(QStringLiteral(", "))));
    m_servers->setVisible(m_servers->count() > 1);
    m_servers->setEnabled(!m_connecting);
}

void OverviewPage::failedMenu()
{
    auto* m = new QMenu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    const bool one = m_facts.failedServices.size() == 1;
    for (const QString& name : std::as_const(m_facts.failedServices)) {
        QMenu* to = one ? m : m->addMenu(QString(name).replace(QLatin1Char('&'), QLatin1String("&&")));
        const QString unit = core::shellQuote(name);
        to->addAction(QStringLiteral("Show Why in the Console"), this, [this, unit] { emit consoleWanted(QStringLiteral("systemctl status --no-pager --lines=30 %1").arg(unit)); });
        to->addAction(QStringLiteral("Start It Again in the Console"), this, [this, unit] { emit consoleWanted(QStringLiteral("sudo systemctl restart %1").arg(unit)); });
    }
    m->popup(m_failed->mapToGlobal(QPoint(0, m_failed->height() + 4)));
}

// At the start the first row is as high as the server's drives need: two or three of them left it half empty before.
void OverviewPage::fitDrives()
{
    const int n = int(m_facts.drives.size()), more = n <= 3 ? 0 : n <= 6 ? 1 : 2;
    const int by = more - std::exchange(m_driveRows, more);
    if (by == 0) return;
    DashGrid* g = m_board->grid();
    for (const DashGrid::Kind& k : QList<DashGrid::Kind>(g->kinds())) {
        if (!k.atStart) continue;
        g->setUsual(k.id, k.usual.y() == 0 ? k.usual.adjusted(0, 0, 0, by) : k.usual.translated(0, by));
    }
}

void OverviewPage::showCards()
{
    if (!m_facts.ok) return;
    fitDrives();
    const DashGrid* g = m_board->grid();
    const auto part = [g](const char* card, const QString& p) { return g->partShown(QString::fromLatin1(card), p); };
    const auto q = [](const char* t) { return QString::fromUtf8(t); };
    const Sample& now = m_meter.last();
    const QString none = QStringLiteral("…");
    using Row = Rows::Row;

    if (m_drives) {
        QList<Row> l;
        for (const Drive& d : std::as_const(m_facts.drives))
            if (part("drives", d.mount))
                l << Row{.name = d.title(), .text = d.about(), .right = QStringLiteral("%1 free of %2").arg(core::fmt::size(d.free), core::fmt::size(d.total)),
                         .tone = d.nearlyFull() ? QStringLiteral("err") : d.used() > 0.85 ? QStringLiteral("warn") : QString(), .share = d.used(),
                         .tip = QStringLiteral("%1\n%2% in use%3").arg(d.mount).arg(qRound(d.used() * 100)).arg(d.model.isEmpty() ? QString() : QLatin1Char('\n') + d.model)};
        m_drives->setEmptyText(m_facts.drives.isEmpty() ? QStringLiteral("This server doesn't say what drives it has.") : QStringLiteral("No drive is chosen. What It Shows, in this card's menu, has them all."));
        m_drives->setRows(l);
    }
    // Numbers
    const auto line = [](const char* tone, const QList<double>& v) { return QList<Number::Line>{{QString(), v, QString::fromLatin1(tone)}}; };
    const double every = kSampleEvery / 1000.0;
    if (m_cpu) {
        const QString load = part("cpu", q("load")) ? QStringLiteral("load %1").arg(now.load1, 0, 'f', 2) : QString();
        m_cpu->setNumber(m_meter.ready() ? percent(m_meter.cpu()) : none, load);
        m_cpu->setPast(part("cpu", q("past")) ? line("accent", m_meter.cpuPast()) : QList<Number::Line>(), 100, every, percent);
        QList<Row> l;
        for (const Meter::Busy& b : m_meter.busiest(5)) l << Row{.name = b.name, .text = percent(b.percent)};
        if (m_busiest) m_busiest->setRows(l);
    }
    if (m_memory) {
        const auto used = [](qint64 total, qint64 free) { return QStringLiteral("%1 of %2").arg(core::fmt::size(total - free), core::fmt::size(total)); };
        QString about = now.ok ? used(now.memoryTotal, now.memoryFree) : QString();
        if (part("memory", q("swap")) && now.swapTotal > 0) about += QStringLiteral(", swap %1").arg(used(now.swapTotal, now.swapFree));
        m_memory->setNumber(now.ok ? percent(m_meter.memory()) : none, about);
        m_memory->setPast(part("memory", q("past")) ? line("purple", m_meter.memoryPast()) : QList<Number::Line>(), 100, every, percent);
        QList<Row> l;
        for (const Meter::Busy& b : m_meter.largest(5)) l << Row{.name = b.name, .text = core::fmt::size(b.memory)};
        if (m_largest) m_largest->setRows(l);
    }
    if (m_heat) {
        QList<Temperature> all = now.temperatures;
        if (m_facts.graphicsTemperature > 0) all << Temperature{QStringLiteral("Graphics Card"), m_facts.graphicsTemperature};
        QStringList others;
        QList<Row> l;
        for (qsizetype i = 0; i < all.size(); ++i) {
            if (i) others << QStringLiteral("%1 %2").arg(all.at(i).name, degrees(all.at(i).celsius));
            l << Row{.name = all.at(i).name, .text = degrees(all.at(i).celsius), .tone = heatTone(all.at(i).celsius)};
        }
        const bool rows = part("temperature", q("others"));
        m_heat->setNumber(all.isEmpty() ? (now.ok ? QStringLiteral("Unknown") : none) : degrees(all.first().celsius), all.isEmpty() ? QString() : all.first().name, all.isEmpty() ? q("muted") : heatTone(all.first().celsius));
        m_heat->setToolTip(all.isEmpty() ? QStringLiteral("This server's sensors don't say.") : others.join(QLatin1Char('\n')));
        if (m_heatRows) m_heatRows->setRows(rows ? l : QList<Row>());
    }
    const auto speed = [](double v) { return core::fmt::speed(v); };
    const auto rate = [&](double v) { return v < 0 ? none : speed(v); };
    if (m_in) {
        m_in->setNumber(rate(m_meter.in()));
        m_in->setPast(line("ok", m_meter.inPast()), 0, every, speed);
    }
    if (m_out) {
        m_out->setNumber(rate(m_meter.out()));
        m_out->setPast(line("warn", m_meter.outPast()), 0, every, speed);
    }
    if (m_speed) {
        m_speed->setNumber(QStringLiteral("↓ %1   ↑ %2").arg(rate(m_meter.in()), rate(m_meter.out())));
        m_speed->setPast({{QStringLiteral("In:"), m_meter.inPast(), QStringLiteral("ok")}, {QStringLiteral("Out:"), m_meter.outPast(), QStringLiteral("warn")}}, 0, every, speed);
    }
    if (m_up) m_up->setNumber(now.ok ? upShort(now.up) : none, now.ok && upText(now.up).contains(QLatin1Char(',')) ? upText(now.up).section(QStringLiteral(", "), 1) : QString());

    if (m_hardware) {
        QList<Row> l;
        const auto add = [&](const char* id, const QString& name, const QString& text) {
            if (part("hardware", QString::fromLatin1(id)) && !text.isEmpty()) l << Row{.name = name, .text = text};
        };
        add("processor", q("Processor"), m_facts.threads > 0 ? QStringLiteral("%1, %2 threads").arg(m_facts.processor).arg(m_facts.threads) : m_facts.processor);
        for (qsizetype i = 0; i < m_facts.graphics.size(); ++i) add("graphics", i ? q("Graphics 2") : q("Graphics"), m_facts.graphics.at(i));
        add("memory", q("Memory"), now.memoryTotal > 0 ? QStringLiteral("%1 GB").arg(memoryBuiltIn(now.memoryTotal)) : QString());
        add("board", q("Board"), m_facts.board);
        add("system", q("System"), m_facts.system);
        add("kernel", q("Kernel"), m_facts.kernel);
        m_hardware->setRows(l);
    }
    if (m_updateNumber) {
        const int n = m_facts.updates;
        m_updateNumber->setNumber(n < 0 ? QStringLiteral("Unknown") : n == 0 ? QStringLiteral("None") : core::fmt::count(n), n > 0 ? (n == 1 ? QStringLiteral("update waiting") : QStringLiteral("updates waiting")) : n == 0 ? QStringLiteral("It's up to date.") : QStringLiteral("This system doesn't say."), n < 0 ? q("muted") : QString());
        QList<Row> l;
        if (m_facts.securityUpdates > 0) l << Row{.name = q("For Security"), .text = core::fmt::count(m_facts.securityUpdates)};
        if (m_facts.restartNeeded) l << Row{.name = q("Restart"), .text = q("Needed"), .tone = q("warn")};
        m_updateRows->setRows(l);
        m_updateButton->setVisible(n > 0 || m_facts.system.contains(QLatin1String("Ubuntu")) || m_facts.system.contains(QLatin1String("Debian")));
    }

    // What is going on: the app's own pages, then the server's.
    const Jellyfin jf = m_jellyfin ? m_jellyfin() : Jellyfin();
    QList<Row> own, copies, torrents, server;
    const auto addOwn = [&](const QString& page, const QList<Doing>& does) {
        for (const Doing& d : does) {
            const Row r{.name = d.what, .text = d.name, .right = d.speed > 0 ? speed(d.speed) : d.share >= 0 ? percent(d.share * 100) : QString(), .share = d.share, .key = page,
                        .tip = d.share >= 0 ? QStringLiteral("%1\n%2 done").arg(d.name, percent(d.share * 100)) : QString()};
            own << r;
            if (page == QLatin1String("torrents")) torrents << r;
            else if (page == QLatin1String("transfer") || page == QLatin1String("server")) copies << r;
        }
    };
    for (const QPointer<Page>& p : std::as_const(m_pages))
        if (p) addOwn(p->key(), p->doing());
    if (m_sample && own.isEmpty()) {
        addOwn(q("server"), {{q("Upload"), q("Bonanza - S02E03.mkv"), 0.64, 88.0 * 1048576}});
        addOwn(q("torrents"), {{q("Torrent"), q("Night of the Living Dead (1968)"), 0.23, 6.2 * 1048576}});
    }
    for (const Moving& m : now.moving) {
        const double share = m.size > 0 && m.at >= 0 && !m.in ? double(m.at) / double(m.size) : -1;
        server << Row{.name = program(m), .text = m.name(), .right = m.in ? core::fmt::size(qMax(m.size, m.at)) : core::fmt::size(m.size), .share = share, .key = q("server"),
                      .tip = QStringLiteral("%1 on the server, by %2:\n%3").arg(m.in ? QStringLiteral("Written") : QStringLiteral("Read"), m.program, m.path)};
    }
    if (m_now) {
        QList<Row> l;
        if (part("now", q("app"))) l << own;
        if (part("now", q("server"))) l << server;
        if (part("now", q("watching"))) {
            for (const Watcher& w : jf.watching) l << Row{.name = q("Jellyfin"), .text = QStringLiteral("%1, %2").arg(w.title, w.who), .right = w.paused ? q("Paused") : QString(), .share = w.share, .key = q("jellyfin"), .tip = w.detail};
        }
        if (part("now", q("upkeep")))
            for (const QString& u : now.upkeep) l << Row{.name = q("On the Server"), .text = QStringLiteral("%1 is running").arg(u)};
        m_now->setRows(l);
    }
    if (m_transfers) m_transfers->setRows(copies + server);
    if (m_torrents) m_torrents->setRows(torrents);
    if (m_watching) {
        QList<Row> l;
        for (const Watcher& w : jf.watching) l << Row{.name = w.title, .text = w.who, .right = w.paused ? q("Paused") : QString(), .share = w.share, .key = q("jellyfin"), .tip = w.detail};
        if (jf.known) m_watching->setEmptyText(QStringLiteral("Nobody is watching right now."));
        else m_watching->setEmptyText(jf.hint);
        m_watching->setRows(l);
    }
    if (m_people) {
        QList<Row> l;
        for (const Person& p : std::as_const(m_facts.people)) l << Row{.name = p.name, .text = p.from.isEmpty() ? QStringLiteral("at the server") : QStringLiteral("from %1").arg(p.from), .right = p.since, .tone = q("ok"), .dot = true};
        m_people->setRows(l);
    }

    // Services
    const Side ts = m_tailscale ? m_tailscale() : Side();
    if (m_connections) {
        QList<Row> l;
        const auto add = [&](const char* id, const QString& name, const QString& text, const QString& tone, const QString& key = {}, const QString& tip = {}) {
            if (part("connections", QString::fromLatin1(id)) && !text.isEmpty()) l << Row{.name = name, .text = text, .tone = tone, .key = key, .tip = tip};
        };
        const QString ok = q("ok"), warn = q("warn"), err = q("err");
        add("way", q("Reached By"), m_sample ? q("Home network") : m_conn->route().tailscale ? q("Tailscale") : q("Home network"), ok, {}, m_sample ? QString() : m_conn->route().host);
        add("tailscale", q("Tailscale"), m_facts.tailscale.isEmpty() ? QString() : m_facts.tailscale == QLatin1String("off") ? q("Off") : q("On"), m_facts.tailscale == QLatin1String("off") ? warn : ok, q("tailscale"));
        add("internet", q("Internet"), !m_facts.internetAsked ? QString() : m_facts.internet < 0 ? q("No answer") : QStringLiteral("%1 ms").arg(m_facts.internet, 0, 'f', m_facts.internet < 10 ? 1 : 0), m_facts.internet < 0 ? err : ok, {},
            QStringLiteral("From the server, not from this PC."));
        bool runs = false;
        const QString jellyfin = m_facts.jellyfin(&runs);
        add("jellyfin", q("Jellyfin"), jellyfin, runs ? ok : err, q("jellyfin"));
        const int n = m_facts.running();
        add("docker", q("Docker"), m_facts.dockerDenied ? q("Not allowed for this user name") : !m_facts.docker ? QString() : m_facts.containers.isEmpty() ? q("No containers") : QStringLiteral("%1 of %2 running").arg(n).arg(m_facts.containers.size()),
            m_facts.dockerDenied || n < m_facts.containers.size() ? warn : ok, q("docker"));
        const QString sharing = m_facts.fileSharing(&runs);
        add("sharing", q("File Sharing"), sharing, runs ? ok : err);
        m_connections->setRows(l);
    }
    if (m_containers) {
        QList<Row> l;
        for (const Container& c : std::as_const(m_facts.containers)) {
            const bool sick = c.status.contains(QLatin1String("unhealthy")) || c.state == QLatin1String("restarting") || c.state == QLatin1String("dead");
            // Where the image is from is said by the tip: "public.ecr.aws/docker/library/nginx:1.27" is nginx:1.27 here.
            l << Row{.name = c.name, .text = c.image.section(QLatin1Char('/'), -1), .right = c.status, .tone = sick ? q("err") : c.state == QLatin1String("running") ? q("ok") : q("muted"), .dot = true, .key = q("docker"),
                     .tip = QStringLiteral("%1\n%2\n%3").arg(c.name, c.image, c.status)};
        }
        if (m_facts.dockerDenied) m_containers->setEmptyText(QStringLiteral("Docker is there, but this user name may not ask it. The Docker page says how."), QStringLiteral("Open the Docker Page"), q("docker"));
        else m_containers->setEmptyText(m_facts.docker ? QStringLiteral("No containers.") : QStringLiteral("There is no Docker on this server."));
        m_containers->setRows(l);
    }
    if (m_jellyfinRows) {
        bool runs = false;
        const QString state = m_facts.jellyfin(&runs);
        QList<Row> l{{.name = q("State"), .text = state.isEmpty() ? q("Not found on this server") : state, .tone = runs ? q("ok") : q("err"), .key = q("jellyfin")}};
        const QString version = jf.version.isEmpty() ? m_facts.jellyfinVersion : jf.version;
        if (!version.isEmpty()) l << Row{.name = q("Version"), .text = version};
        if (!jf.libraries.isEmpty()) l << Row{.name = q("Libraries"), .text = jf.libraries};
        if (jf.known) l << Row{.name = q("Watching"), .text = jf.watching.isEmpty() ? q("Nobody") : core::fmt::countOf(jf.watching.size(), q("person"), q("people"))};
        m_jellyfinRows->setRows(l);
    }
    if (m_tailscaleRows) {
        QList<Row> l;
        l << Row{.name = q("This PC"), .text = !ts.known ? q("Not checked yet") : ts.state, .tone = ts.on ? q("ok") : QString(), .key = q("tailscale")};
        l << Row{.name = q("Server"), .text = m_facts.tailscale.isEmpty() ? q("Not installed") : m_facts.tailscale == QLatin1String("off") ? q("Off") : m_facts.tailscale, .tone = m_facts.tailscale.isEmpty() || m_facts.tailscale == QLatin1String("off") ? QString() : q("ok"), .key = q("tailscale")};
        if (!ts.detail.isEmpty()) l << Row{.name = q("Machines"), .text = ts.detail, .key = q("tailscale")};
        m_tailscaleRows->setRows(l);
    }
    if (m_vpnState) {
        const Side v = m_vpn ? m_vpn() : Side();
        m_vpnState->setNumber(v.known ? v.state : q("Not Set Up"), v.detail, v.on ? q("ok") : QString());
        m_vpnButton->setText(v.on ? q("Disconnect") : q("Connect"));
        m_vpnButton->setVisible(v.known);
        m_vpnButton->setEnabled(!v.busy);
    }
}

void OverviewPage::resetView()
{
    m_board->resetView();
    m_health->resetView();
}

void OverviewPage::unitsChanged() { showCards(); }

void OverviewPage::log(const QString& text, bool)
{
    if (tab() == DashboardTab) m_about->setText(text);
}

OverviewPage::Tab OverviewPage::tab() const { return Tab(m_tabs->currentIndex()); }

void OverviewPage::showTab(Tab t) { m_tabs->setCurrentIndex(t); }

QString OverviewPage::badge() const
{
    const Alerts* a = Alerts::it();
    const qsizetype n = a->isOn() ? a->open().size() : 0;
    return n ? QString::number(n) : QString();
}

// The state while there is no alert, and its tone.
QPair<QString, QString> OverviewPage::watchText() const
{
    const Alerts* a = Alerts::it();
    if (!a->isOn() || !a->watchedServers()) return {QStringLiteral("● Not Watching"), QStringLiteral("idle")};
    for (const Alerts::Server& s : a->servers())
        if (s.watched && (s.reach == Alerts::Reach::Silent || s.reach == Alerts::Reach::NeedsYou)) return {QStringLiteral("● Not Reached"), QStringLiteral("warn")};
    if (!a->lastLook().isValid()) return {QStringLiteral("● Looking"), QStringLiteral("busy")};
    return {QStringLiteral("● All Well"), QStringLiteral("ok")};
}

void OverviewPage::alertsChanged()
{
    const QString n = badge();
    m_tabs->setTabText(HealthTab, n.isEmpty() ? QStringLiteral("Health and Alerts") : QStringLiteral("Health and Alerts ") + n);
    const QString now = n + statusText() + statusTone();
    if (now == m_told) return;
    m_told = now;
    emit badgeChanged();
    emit statusChanged();
}

QString OverviewPage::statusText() const
{
    if (const QString n = badge(); !n.isEmpty()) return n == QLatin1String("1") ? QStringLiteral("● 1 Alert") : QStringLiteral("● %1 Alerts").arg(n);
    if (tab() == HealthTab) return watchText().first;
    if (m_connecting) return QStringLiteral("● Connecting");
    if (!m_connectedHere && !m_sample) return server() ? QStringLiteral("● Not Connected") : QStringLiteral("● No Server");
    return QStringLiteral("● Connected");
}

QString OverviewPage::statusTone() const
{
    if (!badge().isEmpty()) {
        const QList<core::health::Alert> open = Alerts::it()->open();
        return std::any_of(open.cbegin(), open.cend(), [](const core::health::Alert& a) { return a.f.bad; }) ? QStringLiteral("err") : QStringLiteral("warn");
    }
    if (tab() == HealthTab) return watchText().second;
    return m_connecting ? QStringLiteral("busy") : m_connectedHere || m_sample ? (m_error.isEmpty() ? QStringLiteral("ok") : QStringLiteral("warn")) : QStringLiteral("idle");
}

void OverviewPage::showEvent(QShowEvent* e)
{
    Page::showEvent(e);
    lookAtServer();
}

// While the dashboard is looked at. (Health and Alerts has its own way to ask, and shows none of this.)
void OverviewPage::lookAtServer()
{
    if (!isVisible() || tab() != DashboardTab) {
        m_factsTimer.stop();
        m_sampleTimer.stop();
        m_ownTimer.stop();
        return;
    }
    m_ownTimer.start();
    if (m_sample) return;
    if (m_connectedHere) {
        if (!m_lastFacts.isValid() || m_lastFacts.elapsed() > 20000) askFacts();
        askSample();
    } else if ((m_s.overviewConnects || m_signedIn) && !m_connecting && !m_asksSecret && !m_firstTime && m_error.isEmpty()) {
        connectNow(true);
    }
    emit lookWanted();
    m_factsTimer.start();
    m_sampleTimer.start();
}

void OverviewPage::hideEvent(QHideEvent* e)
{
    Page::hideEvent(e);
    m_factsTimer.stop();
    m_sampleTimer.stop();
    m_ownTimer.stop();
}

void OverviewPage::saveSettingsSoon()
{
    if (!m_sample) m_saveTimer.start();
}

// ---------------------------------------------------------------------------------------------------------------
// A made-up server, for the pictures

void OverviewPage::showSampleForScreenshot()
{
    m_sample = true;
    Facts f;
    f.ok = true;
    f.system = QStringLiteral("Ubuntu 24.04.3 LTS");
    f.kernel = QStringLiteral("6.8.0-45-generic");
    f.machine = QStringLiteral("x86_64");
    f.host = QStringLiteral("media");
    f.processor = QStringLiteral("AMD Ryzen 7 7700");
    f.threads = 16;
    f.board = QStringLiteral("ASUS PRIME B650M-A");
    f.graphics = {QStringLiteral("GeForce RTX 3060")};
    f.graphicsTemperature = 38;
    const auto drive = [](const char* mount, const char* kind, double tb, double total, double free) {
        Drive d;
        d.mount = QString::fromLatin1(mount);
        d.kind = QString::fromLatin1(kind);
        d.diskSize = qint64(tb * 1e12);
        d.total = qint64(total * 1099511627776.0);
        d.free = qint64(free * 1099511627776.0);
        return d;
    };
    f.drives = {drive("/", "NVMe SSD", 0.5, 0.45, 0.27), drive("/srv/Archive", "Hard Disk", 12, 10.9, 1.2), drive("/srv/Media", "Hard Disk", 24, 21.8, 13.5)};
    f.updates = 12;
    f.securityUpdates = 3;
    f.internetAsked = true;
    f.internet = 18;
    f.services = {{QStringLiteral("smbd"), QStringLiteral("active")}, {QStringLiteral("tailscaled"), QStringLiteral("active")}};
    f.docker = true;
    const auto container = [](const char* name, const char* state, const char* status, const char* image) {
        return Container{QString::fromLatin1(name), QString::fromLatin1(state), QString::fromLatin1(status), QString::fromLatin1(image)};
    };
    f.containers = {container("notes", "exited", "Exited 2 days ago", "etherpad/etherpad"), container("jellyfin", "running", "Up 3 weeks (healthy)", "jellyfin/jellyfin"), container("proxy", "running", "Up 3 weeks", "jc21/nginx-proxy-manager"),
                    container("sonarr", "running", "Up 6 days", "linuxserver/sonarr"), container("watchtower", "running", "Up 3 weeks", "containrrr/watchtower"), container("uptime", "running", "Up 12 days", "louislam/uptime-kuma")};
    f.tailscale = QStringLiteral("100.101.102.103");
    f.jellyfinVersion = QStringLiteral("10.11.0");
    f.people = {{QStringLiteral("sam"), QStringLiteral("192.168.1.20"), QStringLiteral("10:12")}};
    // Six minutes of it
    Sample s;
    s.ok = true;
    s.memoryTotal = 32LL * 1024 * 1024 * 1024;
    s.temperatures = {{QStringLiteral("Processor"), 41}, {QStringLiteral("NVMe SSD"), 36}};
    s.load1 = 0.62;
    m_meter.clear();
    for (int i = 0; i <= Meter::kKept; ++i) {
        const double wave = 0.5 + 0.5 * std::sin(i * 0.31) * std::cos(i * 0.12), burst = i > 34 ? 1.0 - std::exp(-(i - 34) / 7.0) : 0.02;
        s.up = 1976400 + i * 4.0;
        s.cpuAll += 6400;
        s.cpuBusy += quint64(6400 * (0.03 + 0.09 * wave + 0.05 * burst));
        s.memoryFree = qint64(double(s.memoryTotal) * (0.62 - 0.02 * wave));
        s.netIn += quint64(4 * 88e6 * burst * (0.93 + 0.07 * wave));
        s.netOut += quint64(4 * 1.1e6 * (0.5 + 0.5 * wave));
        m_meter.add(s);
    }
    m_lastSample.start();
    m_vpn = [] { return Side{true, false, false, QStringLiteral("Disconnected"), QStringLiteral("ExpressVPN")}; };
    m_tailscale = [] { return Side{true, true, false, QStringLiteral("On"), QStringLiteral("4 of 6 connected")}; };
    m_jellyfin = [] {
        Jellyfin j;
        j.known = true;
        j.version = QStringLiteral("10.11.0");
        j.libraries = QStringLiteral("1,204 movies, 86 shows");
        j.watching = {{QStringLiteral("The General"), QStringLiteral("sam on Living Room TV"), QStringLiteral("26:10 of 1:18:00"), 0.34, false}};
        return j;
    };
    m_servers->clear();
    take(f);
}
