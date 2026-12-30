#include "DockerPage.h"

#include "AppData.h"
#include "DockerDialogs.h"
#include "DockerSample.h"
#include "DockerTabs.h"
#include "MenuHelp.h"
#include "Net.h"
#include "PathCombo.h"
#include "ServerDialog.h"
#include "core/Format.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyle>
#include <QTabBar>
#include <QVBoxLayout>

using namespace core::docker;

namespace {

void setTone(QLabel* l, const QString& tone)
{
    if (l->property("tone").toString() == tone) return;
    l->setProperty("tone", tone);
    l->style()->unpolish(l);
    l->style()->polish(l);
}

constexpr int kLookEvery = 10000, kLoadEvery = 5000;

}  // namespace

DockerPage::DockerPage(Settings& s, QWidget* parent) : Page(parent), m_s(s), m_conn(new SshConnection(this)), m_docker(new DockerHost(this))
{
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(400);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] { m_s.save(appdata::settingsFile()); });

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* body = new QWidget;
    auto* b = new QVBoxLayout(body);
    b->setContentsMargins(12, 12, 12, 12);
    b->setSpacing(10);
    v->addWidget(body, 1);

    // The server
    auto* top = new QFrame;
    top->setObjectName(QStringLiteral("card"));
    auto* h = new QHBoxLayout(top);
    h->setContentsMargins(14, 9, 10, 9);
    h->setSpacing(8);
    m_dot = new QLabel(QStringLiteral("●"));
    m_state = new QLabel;
    m_state->setObjectName(QStringLiteral("value"));
    m_facts = new QLabel;
    m_facts->setObjectName(QStringLiteral("muted"));
    m_facts->setTextFormat(Qt::PlainText);
    m_facts->setWordWrap(true);
    m_facts->setToolTip(QStringLiteral("CPU: 100% is one processor core, so a server with 8 of them goes up to 800%."));
    m_servers = new PathCombo(18);
    m_servers->setToolTip(QStringLiteral("Which of your servers."));
    m_connect = new QPushButton(QStringLiteral("Connect"));
    m_connect->setObjectName(QStringLiteral("primary"));
    m_disconnect = new QPushButton(QStringLiteral("Disconnect"));
    h->addWidget(m_dot);
    h->addWidget(m_state);
    h->addWidget(m_facts, 1);
    h->addWidget(m_servers);
    h->addWidget(m_connect);
    h->addWidget(m_disconnect);
    b->addWidget(top);
    connect(m_connect, &QPushButton::clicked, this, [this] { connectNow(); });
    connect(m_disconnect, &QPushButton::clicked, this, &DockerPage::disconnectNow);
    connect(m_servers, &QComboBox::activated, this, [this] {
        const QString name = m_servers->currentData().toString();
        const bool was = m_connectedHere;
        if (name == m_s.dockerServer && was) return;
        disconnectNow();
        m_s.dockerServer = name;
        saveSettingsSoon();
        if (was) connectNow(true);
    });

    // The connection broke, or Docker stopped answering, while there is something to see
    m_banner = new QFrame;
    m_banner->setObjectName(QStringLiteral("card"));
    auto* bh = new QHBoxLayout(m_banner);
    bh->setContentsMargins(14, 9, 14, 9);
    m_bannerText = new QLabel;
    m_bannerText->setWordWrap(true);
    m_bannerText->setTextFormat(Qt::PlainText);
    bh->addWidget(m_bannerText, 1);
    b->addWidget(m_banner);

    // Nothing to see yet, and what to do about it
    m_notice = new QWidget;
    auto* n = new QVBoxLayout(m_notice);
    n->setSpacing(14);
    n->addStretch(2);
    m_noticeText = new QLabel;
    m_noticeText->setObjectName(QStringLiteral("emptyText"));
    m_noticeText->setAlignment(Qt::AlignCenter);
    m_noticeText->setWordWrap(true);
    m_noticeText->setTextFormat(Qt::PlainText);
    m_noticeText->setTextInteractionFlags(Qt::TextSelectableByMouse);
    n->addWidget(m_noticeText);
    auto* nb = new QHBoxLayout;
    m_noticeButton = new QPushButton;
    m_noticeButton->setObjectName(QStringLiteral("primary"));
    m_noticeConsole = new QPushButton(QStringLiteral("Open Console"));
    nb->addStretch();
    nb->addWidget(m_noticeButton);
    nb->addWidget(m_noticeConsole);
    nb->addStretch();
    n->addLayout(nb);
    n->addStretch(3);
    b->addWidget(m_notice, 1);
    connect(m_noticeButton, &QPushButton::clicked, this, [this] {
        if (!server()) emit serversWanted();
        else if (m_connectedHere) m_docker->look();
        else connectNow();
    });
    connect(m_noticeConsole, &QPushButton::clicked, this, [this] {
        if (const core::SshProfile* p = server()) emit openConsole(*p, QString());
    });

    m_work = new QWidget;
    auto* w = new QVBoxLayout(m_work);
    w->setContentsMargins(0, 0, 0, 0);
    w->setSpacing(10);
    m_bar = new QTabBar;
    m_bar->setDrawBase(false);
    m_bar->setExpanding(false);
    m_bar->setUsesScrollButtons(true);
    m_bar->setElideMode(Qt::ElideNone);
    for (const char* t : {"Containers", "Stacks", "Images", "Volumes", "Networks"}) m_bar->addTab(QLatin1String(t));
    w->addWidget(m_bar);
    m_stack = new QStackedWidget;
    m_containers = new ContainersTab(*m_docker, s);
    m_stacks = new StacksTab(*m_docker, s);
    m_tabs = {m_containers, m_stacks, new ImagesTab(*m_docker, s), new VolumesTab(*m_docker, s), new NetworksTab(*m_docker, s)};
    for (DockerTab* t : std::as_const(m_tabs)) {
        m_stack->addWidget(t);
        connect(t, &DockerTab::said, this, &DockerPage::say);
        connect(t, &DockerTab::settingsChanged, this, &DockerPage::saveSettingsSoon);
        connect(t, &DockerTab::fileWanted, this, &DockerPage::editFile);
        connect(t, &DockerTab::consoleWanted, this, [this](const QString& folder) {
            if (const core::SshProfile* p = server()) emit openConsole(*p, folder);
        });
        connect(t, &DockerTab::insideWanted, this, [this](const QString& container) {
            if (const core::SshProfile* p = server()) emit openInside(*p, container, insideCommand(m_docker->host().cli, container));
        });
        connect(t, &DockerTab::containerWanted, this, [this](const QString& id) {
            showTab(Containers);
            m_containers->choose(id);
        });
    }
    connect(m_stacks->newButton(), &QPushButton::clicked, this, &DockerPage::newStack);
    w->addWidget(m_stack, 1);
    b->addWidget(m_work, 1);
    connect(m_bar, &QTabBar::currentChanged, m_stack, &QStackedWidget::setCurrentIndex);

    auto* bar = new QFrame;
    bar->setObjectName(QStringLiteral("bottomBar"));
    auto* bb = new QHBoxLayout(bar);
    bb->setContentsMargins(14, 10, 14, 10);
    bb->setSpacing(10);
    m_bottom = new QLabel;
    m_bottom->setObjectName(QStringLiteral("muted"));
    m_bottom->setTextFormat(Qt::PlainText);
    m_bottom->setWordWrap(true);
    m_bottom->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_stop = new QPushButton(QStringLiteral("Stop"));
    m_stop->setToolTip(QStringLiteral("Ends it, unless that would leave something half done: then it goes on to its end."));
    m_clean = new QPushButton(QStringLiteral("Clean Up…"));
    m_clean->setToolTip(QStringLiteral("Shows what nothing uses any more, and removes what you tick."));
    m_check = new QPushButton(QStringLiteral("Check for Updates"));
    m_check->setObjectName(QStringLiteral("primary"));
    m_check->setToolTip(QStringLiteral("Asks the images' registries whether there are newer ones. Nothing is downloaded or changed."));
    m_refresh = new QPushButton(QStringLiteral("Refresh"));
    m_refresh->setToolTip(QStringLiteral("Asks Docker again (F5). The page also does by itself while it's open."));
    bb->addWidget(m_bottom, 1);
    bb->addWidget(m_stop);
    bb->addWidget(m_clean);
    bb->addWidget(m_refresh);
    bb->addWidget(m_check);
    v->addWidget(bar);
    connect(m_stop, &QPushButton::clicked, this, [this] { m_docker->stopChange(); });
    connect(m_clean, &QPushButton::clicked, this, &DockerPage::cleanUp);
    connect(m_refresh, &QPushButton::clicked, this, &DockerPage::refreshAll);
    connect(m_check, &QPushButton::clicked, this, [this] {
        m_checkedHere = true;
        m_docker->checkForUpdates();
    });

    m_menu = new QMenu(QStringLiteral("&Docker"), this);
    m_menu->addAction(QStringLiteral("&Refresh"), this, &DockerPage::refreshAll)->setShortcut(QKeySequence(Qt::Key_F5));
    m_menu->addAction(QStringLiteral("Check for &Updates"), this, [this] { if (m_check->isEnabled()) m_check->click(); });
    m_menu->addAction(QStringLiteral("Clean U&p…"), this, [this] { if (m_clean->isEnabled()) cleanUp(); });
    m_menu->addSeparator();
    m_menu->addAction(QStringLiteral("&New Stack…"), this, [this] {
        showTab(Stacks);
        if (m_stacks->newButton()->isEnabled()) newStack();
    });
    m_menu->addAction(QStringLiteral("Download &Image…"), this, [this] {
        showTab(Images);
        static_cast<ImagesTab*>(m_tabs.at(Images))->download();
    });
    m_menu->addSeparator();
    m_menu->addAction(QStringLiteral("&Connect"), this, [this] { connectNow(); });
    m_menu->addAction(QStringLiteral("&Disconnect"), this, &DockerPage::disconnectNow);
    connect(m_menu, &QMenu::aboutToShow, this, [this] {
        const QList<QAction*> a = m_menu->actions();
        const QString no = m_docker->host().version.isEmpty() ? QStringLiteral("Connect to Docker first.") : QString();
        for (const int i : {0, 1, 2, 4, 5}) menus::setAvailable(a.at(i), no.isEmpty(), no);
        if (no.isEmpty() && !m_stacks->newButton()->isEnabled()) menus::setAvailable(a.at(4), false, m_stacks->newButton()->toolTip());
        menus::setAvailable(a.at(7), server() && !m_connectedHere && !m_connecting, !server() ? QStringLiteral("Add a server on the Files page first.") : QStringLiteral("Already connected."));
        menus::setAvailable(a.at(8), m_connectedHere, QStringLiteral("Not connected."));
    });
    menus::releaseOnHide(m_menu);

    m_saidTimer.setSingleShot(true);
    connect(&m_saidTimer, &QTimer::timeout, this, [this] {
        m_said.clear();
        showBottom();
    });
    // While the page is looked at: what there is every 10 seconds, how busy it is every 5.
    m_again.setInterval(kLookEvery);
    connect(&m_again, &QTimer::timeout, m_docker, &DockerHost::look);
    m_loadTimer.setInterval(kLoadEvery);
    connect(&m_loadTimer, &QTimer::timeout, this, [this] {
        if (m_bar->currentIndex() == Containers) m_docker->lookAtLoad();
    });
    // A connection that broke (the server restarted, the PC slept): tried again, without a question.
    m_lost.setSingleShot(true);
    connect(&m_lost, &QTimer::timeout, this, [this] {
        if (isVisible() && !m_connecting) connectNow(true);
    });
    connect(m_docker, &DockerHost::changed, this, [this] {
        const Host& d = m_docker->host();
        const qsizetype counts[TabCount] = {d.containers.size(), d.stacks.size(), d.images.size(), d.volumes.size(), d.networks.size()};
        static const char* const names[TabCount] = {"Containers", "Stacks", "Images", "Volumes", "Networks"};
        for (int i = 0; i < TabCount; ++i) m_bar->setTabText(i, counts[i] ? QStringLiteral("%1 %2").arg(QLatin1String(names[i])).arg(counts[i]) : QLatin1String(names[i]));
        if (m_connectedHere && !m_docker->looking() && !m_docker->problem().isEmpty() && d.problem != m_docker->problem() && !m_lost.isActive()) m_lost.start(3000);
        if (isVisible() && !m_docker->looking() && m_docker->load().isEmpty() && d.running()) m_docker->lookAtLoad();
        showAll();
        emit statusChanged();
        emit badgeChanged();
    });
    connect(m_docker, &DockerHost::loadChanged, this, &DockerPage::showAll);
    connect(m_docker, &DockerHost::working, this, &DockerPage::showBottom);
    connect(m_docker, &DockerHost::sizesChanged, this, &DockerPage::showBottom);
    connect(m_docker, &DockerHost::knownChanged, this, &DockerPage::keepStacks);
    connect(m_docker, &DockerHost::updatesChecked, this, [this] {
        if (!m_docker->checking() && m_checkedHere) {
            m_checkedHere = false;
            say(m_docker->updatesText(), !m_docker->checkedForUpdates());
        }
        showBottom();
    });
    serversChanged();
}

DockerPage::~DockerPage()
{
    m_conn->stop();
    m_conn->cut();
}

// ---------------------------------------------------------------------------------------------------------------
// The server

const core::SshProfile* DockerPage::server() const
{
    for (const QString& name : {m_s.dockerServer, m_s.currentServer})
        for (const core::SshProfile& p : m_s.servers)
            if (!name.isEmpty() && p.name == name) return &p;
    return m_s.servers.isEmpty() ? nullptr : &m_s.servers.first();
}

void DockerPage::serversChanged()
{
    const QSignalBlocker quiet(m_servers);
    m_servers->clear();
    for (const core::SshProfile& p : m_s.servers) m_servers->addItem(p.name, p.name);
    const core::SshProfile* p = server();
    if (p) m_servers->setCurrentIndex(m_servers->findData(p->name));
    // The server it is connected to was removed or renamed.
    if (m_connectedHere && !m_sample && (!p || p->name != m_docker->profile().name)) disconnectNow();
    showAll();
}

void DockerPage::connectNow(bool quiet)
{
    const core::SshProfile* chosen = server();
    if (!chosen || m_connecting || m_sample) return;
    const core::SshProfile p = *chosen;
    m_connecting = true;
    m_error.clear();
    showAll();
    if (quiet) {
        m_conn->open(p, secrets::load(serverSecretName(p)), knownHostsFile(), false, [this, p](const SshConnection::Opened& o) {
            connected(o.ok, o.error, p);
        });
        return;
    }
    connectServer(m_conn, p, this, [this, p](bool ok, const QString& error) { connected(ok, error, p); }, [this](const core::SshProfile& changed) {
        storeServer(m_s.servers, changed);
        saveSettingsSoon();
        emit serverEdited();
    });
}

void DockerPage::connected(bool ok, const QString& error, const core::SshProfile& p)
{
    m_connecting = false;
    if (!ok) {
        m_error = error;
        // It was connected a moment ago: tried again after a while, as long as the page is open.
        if (m_connectedHere) m_lost.start(20000);
        showAll();
        return;
    }
    const core::SshProfile* now = server();
    if (!now || now->name != p.name) {        // another one was chosen meanwhile
        m_conn->close();
        connectNow(true);
        return;
    }
    m_connectedHere = true;
    m_lost.stop();
    if (!m_s.dockerConnects || m_s.dockerServer != p.name) {
        m_s.dockerConnects = true;
        m_s.dockerServer = p.name;
        saveSettingsSoon();
    }
    m_docker->setKnown(knownStacks(p.name));
    m_docker->setServer(DockerHost::through(m_conn), *now, secrets::load(serverSecretName(*now)), m_conn->route());
    showAll();
}

void DockerPage::disconnectNow()
{
    if (m_sample) return;
    m_lost.stop();
    m_connectedHere = false;
    m_error.clear();
    m_docker->setServer({});
    m_conn->stop();
    m_conn->close();
    if (m_s.dockerConnects) {
        m_s.dockerConnects = false;           // asked for by hand: the page doesn't connect by itself next time
        saveSettingsSoon();
    }
    showAll();
    emit statusChanged();
    emit badgeChanged();
}

QStringList DockerPage::knownStacks(const QString& name) const
{
    QStringList l;
    for (const QString& line : m_s.dockerStacks)
        if (line.section(QLatin1Char('\t'), 0, 0) == name) l << line.section(QLatin1Char('\t'), 1);
    return l;
}

void DockerPage::keepStacks()
{
    const QString name = m_docker->profile().name;
    if (m_sample || name.isEmpty()) return;
    QStringList l;
    for (const QString& line : std::as_const(m_s.dockerStacks))
        if (line.section(QLatin1Char('\t'), 0, 0) != name) l << line;
    for (const QString& line : m_docker->known()) l << name + QLatin1Char('\t') + line;
    m_s.dockerStacks = l;
    saveSettingsSoon();
}

// ---------------------------------------------------------------------------------------------------------------
// Bigger things to do

void DockerPage::editFile(const Stack& s)
{
    auto* e = new ComposeEditor(*m_docker, m_conn, s, this);
    connect(e, &ComposeEditor::said, this, &DockerPage::say);
    connect(e, &ComposeEditor::startWanted, m_stacks, &StacksTab::start);
    e->open();
}

void DockerPage::newStack()
{
    const core::SshProfile& p = m_docker->profile();
    const QString home = !m_conn->home().isEmpty() ? m_conn->home() : p.user == QLatin1String("root") ? QStringLiteral("/root") : QStringLiteral("/home/") + p.user;
    auto* e = new ComposeEditor(*m_docker, home, this);
    connect(e, &ComposeEditor::said, this, &DockerPage::say);
    connect(e, &ComposeEditor::startWanted, m_stacks, &StacksTab::start);
    e->open();
}

void DockerPage::cleanUp()
{
    auto* d = new CleanDialog(*m_docker, this);
    d->setWork([this, d](Tailnet::Done done) {
        const DockerHost::Clean what = d->chosen();
        done(true, QString());
        m_docker->clean(what, [this](bool ok, const QString& text) { say(text, !ok); });
    });
    d->open();
}

void DockerPage::refreshAll()
{
    if (m_sample) return;
    if (!m_connectedHere) return connectNow();
    m_docker->look();
    m_docker->lookAtLoad();
}

// ---------------------------------------------------------------------------------------------------------------
// What's shown

void DockerPage::showAll()
{
    const Host& d = m_docker->host();
    const bool there = !d.version.isEmpty() && (m_connectedHere || m_sample);
    const QString problem = m_docker->problem();
    const bool broken = m_connectedHere && there && !problem.isEmpty();
    const core::SshProfile* p = server();

    m_state->setText(m_connecting ? QStringLiteral("Connecting…") : broken ? QStringLiteral("No Answer") : there ? QStringLiteral("Connected") : m_connectedHere && problem.isEmpty() ? QStringLiteral("Asking Docker…")
                     : m_connectedHere ? QStringLiteral("No Docker") : QStringLiteral("Not Connected"));
    setTone(m_dot, m_connecting ? QStringLiteral("warn") : broken || (m_connectedHere && !problem.isEmpty()) ? QStringLiteral("warn") : there ? QStringLiteral("ok") : QString());
    QStringList f;
    if (there) {
        f << d.summary();
        if (!m_docker->load().isEmpty()) f << QStringLiteral("%1% CPU").arg(m_docker->cpu(), 0, 'f', m_docker->cpu() < 9.95 ? 1 : 0) << QStringLiteral("%1 memory").arg(core::fmt::size(m_docker->memory()));
        f << QStringLiteral("Docker %1").arg(d.version);
        if (m_docker->throughTailscale()) f << QStringLiteral("through Tailscale");
    }
    m_facts->setText(f.join(QStringLiteral("  ·  ")));
    m_servers->setVisible(m_servers->count() > 0);
    m_servers->setEnabled(!m_connecting && !m_docker->busy());
    m_connect->setVisible(p && !m_connectedHere && !m_sample && !m_connecting);
    m_disconnect->setVisible(m_connectedHere || m_sample);

    m_banner->setVisible(broken);
    if (broken) {
        m_bannerText->setText(m_connecting ? QStringLiteral("The connection broke. Connecting again…") : QStringLiteral("%1 What's shown is from before; it's tried again by itself.").arg(m_error.isEmpty() ? problem : m_error));
        setTone(m_bannerText, QStringLiteral("warn"));
    }

    m_work->setVisible(there);
    m_notice->setVisible(!there);
    if (!there) {
        QString text, button;
        const bool asking = m_connecting || (m_connectedHere && problem.isEmpty());
        if (!p) {
            text = QStringLiteral("Your server's containers, here: start, stop and update them, read their logs, change their files.\n\nAdd the server on the Files page first.");
            button = QStringLiteral("Open the Files Page");
        } else if (asking) {
            text = m_connecting ? QStringLiteral("Connecting to %1…").arg(p->name) : QStringLiteral("Asking Docker on %1…").arg(p->name);
        } else if (m_connectedHere) {
            text = problem;
            button = QStringLiteral("Try Again");
        } else if (!m_error.isEmpty()) {
            text = m_error;
            button = QStringLiteral("Try Again");
        } else {
            text = QStringLiteral("The containers on %1, here: start, stop and update them, read their logs, change their files.\n\nIt works over the SSH connection the Files page uses, so nothing has to be opened or installed on the server.").arg(p->name);
            button = QStringLiteral("Connect to %1").arg(p->name);
        }
        m_noticeText->setText(text);
        m_noticeButton->setText(button);
        m_noticeButton->setVisible(!button.isEmpty());
        // Docker itself says no (no rights, not running, not installed): what helps is typed in the console.
        m_noticeConsole->setVisible(m_connectedHere && !problem.isEmpty());
    }
    showBottom();
}

void DockerPage::showBottom()
{
    const bool there = !m_docker->host().version.isEmpty() && (m_connectedHere || m_sample);
    const QString doing = m_docker->doingNow();
    QString text = !doing.isEmpty() ? doing + QStringLiteral("…") : m_docker->checking() ? QStringLiteral("Asking for newer images…") : m_said;
    if (text.isEmpty() && there) {
        const auto bad = std::count_if(m_docker->host().containers.begin(), m_docker->host().containers.end(), [](const Container& c) { return c.needsAttention(); });
        if (bad) text = bad == 1 ? QStringLiteral("1 container needs attention.") : QStringLiteral("%1 containers need attention.").arg(bad);
    }
    m_bottom->setText(text);
    setTone(m_bottom, doing.isEmpty() && !m_docker->checking() && !m_said.isEmpty() && m_saidProblem ? QStringLiteral("err") : QString());
    m_stop->setVisible(!doing.isEmpty());
    const QString no = there ? QString() : QStringLiteral("Connect to Docker first.");
    m_clean->setEnabled(there && m_docker->doing(QStringLiteral("clean")).isEmpty());
    m_check->setEnabled(there && !m_docker->checking());
    m_refresh->setEnabled(there);
    m_servers->setEnabled(!m_connecting && !m_docker->busy());
}

void DockerPage::say(const QString& text, bool problem)
{
    m_said = text;
    m_saidProblem = problem;
    m_saidTimer.start(problem ? 60000 : 15000);
    showBottom();
}

void DockerPage::log(const QString& text, bool detailed)
{
    if (!detailed) say(text, false);
}

void DockerPage::showTab(int tab) { m_bar->setCurrentIndex(tab); }

void DockerPage::showEvent(QShowEvent* e)
{
    Page::showEvent(e);
    if (m_sample) return;
    if (m_connectedHere) refreshAll();
    else if (m_s.dockerConnects && !m_connecting) connectNow(true);
    m_again.start();
    m_loadTimer.start();
}

void DockerPage::hideEvent(QHideEvent* e)
{
    Page::hideEvent(e);
    m_again.stop();
    m_loadTimer.stop();
}

QList<Page::Doing> DockerPage::doing() const
{
    const QString now = m_docker->doingNow();
    if (now.isEmpty()) return {};
    return {Doing{QStringLiteral("Docker"), now, -1, 0}};
}

QString DockerPage::badge() const
{
    const QList<Container>& all = m_docker->host().containers;
    const auto n = std::count_if(all.begin(), all.end(), [](const Container& c) { return c.needsAttention(); });
    return n ? core::fmt::count(n) : QString();
}

bool DockerPage::isConnected() const { return !m_docker->host().version.isEmpty(); }

QString DockerPage::statusText() const
{
    const Host& d = m_docker->host();
    if (d.version.isEmpty()) return QStringLiteral("● Docker");
    return QStringLiteral("● %1 of %2 Running").arg(d.running()).arg(d.containers.size());
}
QString DockerPage::statusTone() const { return m_docker->host().version.isEmpty() ? QStringLiteral("idle") : badge().isEmpty() ? QStringLiteral("ok") : QStringLiteral("warn"); }

void DockerPage::applyLook()
{
    for (DockerTab* t : std::as_const(m_tabs)) {
        t->applyLook();
        t->refresh();        // (the stacks' list of containers has its colors in the text)
    }
}
void DockerPage::resetView()
{
    for (DockerTab* t : std::as_const(m_tabs)) t->resetView();
}
void DockerPage::saveState()
{
    for (DockerTab* t : std::as_const(m_tabs)) t->saveState();
}
void DockerPage::unitsChanged()
{
    for (DockerTab* t : std::as_const(m_tabs)) t->refresh();
    showAll();
}
void DockerPage::focusSearch() { m_tabs.at(m_bar->currentIndex())->focusSearch(); }

bool DockerPage::canClose()
{
    const QString doing = m_docker->doingNow();
    if (doing.isEmpty()) return true;
    return QMessageBox::question(this, QStringLiteral("Docker"), QStringLiteral("%1 isn't finished. Close " APP_NAME " anyway? What Docker had begun may be left half done.").arg(doing),
                                 QMessageBox::Close | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Close;
}

void DockerPage::saveSettingsSoon()
{
    if (!m_sample) m_saveTimer.start();
}

void DockerPage::showSampleForScreenshot(int tab)
{
    m_sample = true;
    sampleDocker(*m_docker);
    m_bar->setCurrentIndex(qBound(0, tab, TabCount - 1));
    for (DockerTab* t : std::as_const(m_tabs)) t->list()->selectRow(0);
    m_containers->choose(QStringLiteral("c1"));
    showAll();
}
