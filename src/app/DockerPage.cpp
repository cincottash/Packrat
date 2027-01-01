#include "DockerPage.h"

#include "CardSnap.h"
#include "Alerts.h"
#include "AppData.h"
#include "ReadOnly.h"
#include "Asks.h"
#include "DockerDialogs.h"
#include "DockerSample.h"
#include "DockerTabs.h"
#include "FilesChrome.h"
#include "Jobs.h"
#include "MenuHelp.h"
#include "Net.h"
#include "Notice.h"
#include "PathCombo.h"
#include "ScrollArea.h"
#include "ServerDialog.h"
#include "core/Format.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyle>
#include <QTabBar>
#include <QVBoxLayout>

#include <utility>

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

// What's known about the server, in one line: as many of the parts as there's room for, the most important first; the tip has
// all of them.
class FactsLine : public QLabel {
public:
    FactsLine()
    {
        setObjectName(QStringLiteral("muted"));
        setTextFormat(Qt::PlainText);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    }
    void setParts(const QStringList& parts, const QString& tip)
    {
        m_parts = parts;
        setToolTip(parts.isEmpty() ? QString() : parts.join(QLatin1Char('\n')) + tip);
        fit();
    }

protected:
    void resizeEvent(QResizeEvent* e) override
    {
        QLabel::resizeEvent(e);
        fit();
    }

private:
    void fit()
    {
        QStringList some = m_parts;
        auto line = [&some] { return some.join(QStringLiteral("  ·  ")); };
        while (some.size() > 1 && fontMetrics().horizontalAdvance(line()) > width()) some.removeLast();
        if (text() != line()) setText(line());
    }
    QStringList m_parts;
};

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
    gaps::page(b);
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
    m_facts = new FactsLine;
    m_servers = new PathCombo(18);
    m_connect = new QPushButton(QStringLiteral("Connect"));        // (the blue one is in the middle of the page)
    m_disconnect = new QPushButton(QStringLiteral("Disconnect"));
    for (QPushButton* one : {m_connect, m_disconnect}) one->setMinimumWidth(m_disconnect->sizeHint().width());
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
    LineUp::with(this, {top, m_banner});

    // Nothing to see yet, and what to do about it
    m_notice = new Notice;
    b->addWidget(m_notice, 1);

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
    m_wrongGoes.setSingleShot(true);
    connect(&m_wrongGoes, &QTimer::timeout, this, [this] {
        if (!isVisible()) return m_wrongGoes.start(2000);      // (nobody has seen it yet)
        m_wrong.clear();
        showBottom();
    });
    m_stack = new QStackedWidget;
    m_containers = new ContainersTab(*m_docker, s);
    m_stacks = new StacksTab(*m_docker, s);
    m_tabs = {m_containers, m_stacks, new ImagesTab(*m_docker, s), new VolumesTab(*m_docker, s), new NetworksTab(*m_docker, s)};
    for (DockerTab* t : std::as_const(m_tabs)) {
        m_stack->addWidget(t);
        connect(t, &DockerTab::said, this, &DockerPage::say);
        connect(t, &DockerTab::saidWith, this, [this](const QString& text, const QString& action, std::function<void()> run) {
            sayWrong(text);
            tell(text, QStringLiteral("err"), action, std::move(run));
            showBottom();
        });
        connect(t, &DockerTab::settingsChanged, this, &DockerPage::saveSettingsSoon);
        connect(t, &DockerTab::fileWanted, this, &DockerPage::editFile);
        connect(t, &DockerTab::checkWanted, this, [this] { if (m_check->isEnabled()) m_check->click(); });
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
    connect(m_docker, &DockerHost::stopping, this, [this](const QStringList& names) { Alerts::it()->meant(m_docker->profile().name, names); });
    connect(m_stacks->newButton(), &QPushButton::clicked, this, &DockerPage::newStack);
    w->addWidget(m_stack, 1);
    b->addWidget(m_work, 1);
    connect(m_bar, &QTabBar::currentChanged, m_stack, &QStackedWidget::setCurrentIndex);

    auto* bar = new QFrame;
    bar->setObjectName(QStringLiteral("bottomBar"));
    auto* bb = new QHBoxLayout(bar);
    bb->setContentsMargins(14, 10, 14, 10);
    bb->setSpacing(10);
    m_bottom = new ElideLabel;
    m_bottom->setObjectName(QStringLiteral("muted"));
    m_stop = new QPushButton(QStringLiteral("Cancel"));
    m_stop->setToolTip(QStringLiteral("Ends it, unless that would leave something half done: then it goes on to its end."));
    m_clean = new QPushButton(QStringLiteral("Clean Up…"));
    m_clean->setProperty("tip", QStringLiteral("Shows what nothing uses any more, and removes what you tick."));
    m_check = new QPushButton(QStringLiteral("Check for Updates"));
    m_check->setProperty("tip", QStringLiteral("Asks the images' registries whether there are newer ones. Nothing is downloaded or changed."));
    m_refresh = new QPushButton(QStringLiteral("Refresh"));
    m_refresh->setProperty("tip", QStringLiteral("Asks Docker again (F5). The page also does this automatically while it's open."));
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
        m_wrong.clear();
        untell();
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
        if (const QString locked = m_docker->locked(); no.isEmpty() && !locked.isEmpty())
            for (const int i : {2, 4, 5}) menus::setAvailable(a.at(i), false, locked);
        menus::setAvailable(a.at(7), server() && !m_connectedHere && !m_connecting, !server() ? QStringLiteral("Add a server on the Files page first.") : QStringLiteral("Already connected."));
        menus::setAvailable(a.at(8), m_connectedHere, QStringLiteral("Not connected."));
    });
    menus::releaseOnHide(m_menu);

    // While the page is looked at: what there is every 10 seconds, how busy it is every 5.
    m_again.setInterval(kLookEvery);
    connect(&m_again, &QTimer::timeout, m_docker, &DockerHost::look);
    m_loadTimer.setInterval(kLoadEvery);
    connect(&m_loadTimer, &QTimer::timeout, this, [this] {
        if (m_bar->currentIndex() == Containers) m_docker->lookAtLoad();
    });
    // The password was typed on another page: the one this page waits for too.
    connect(&SignIns::all(), &SignIns::worked, this, [this](const QString& name) {
        const core::SshProfile* p = server();
        if (!p || p->name != name || !m_asksSecret || m_connecting || m_sample) return;
        m_asksSecret = false;
        m_signedIn = true;                    // out of sight: as soon as the page is opened
        m_error.clear();
        if (isVisible()) connectNow(true);
        else showAll();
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
        if (m_refreshing && !m_docker->looking()) {
            m_refreshing = false;
            if (m_docker->problem().isEmpty()) tell(QStringLiteral("Refreshed."), QStringLiteral("ok"));
        }
        showAll();
        emit statusChanged();
        emit badgeChanged();
    });
    connect(m_docker, &DockerHost::loadChanged, this, &DockerPage::showAll);
    connect(m_docker, &DockerHost::working, this, &DockerPage::showBottom);
    connect(m_docker, &DockerHost::working, this, &DockerPage::reportJobs);
    connect(m_docker, &DockerHost::ending, this, [this](const QString& key, bool ok, bool stopped, const QString& why) {
        const QString id = QStringLiteral("docker/%1/%2").arg(m_docker->profile().name, key);
        const core::jobs::Job* job = Jobs::it()->book().find(id);
        const QString what = job ? job->title : QString();
        if (ok) Jobs::it()->done(id, (what.startsWith(QLatin1String("Updating")) ? QStringLiteral("Done, %1 has the newest image") : what.startsWith(QLatin1String("Downloading")) ? QStringLiteral("Done, the image is on %1")
                                                                                                                             : QStringLiteral("Done on %1")).arg(m_docker->profile().name));
        else if (stopped) Jobs::it()->drop(id);
        else Jobs::it()->failed(id, why);
    });
    connect(m_docker, &DockerHost::sizesChanged, this, &DockerPage::showBottom);
    connect(m_docker, &DockerHost::knownChanged, this, &DockerPage::keepStacks);
    connect(m_docker, &DockerHost::updatesChecked, this, [this] {
        if (!m_docker->checking() && m_checkedHere) {
            m_checkedHere = false;
            say(m_docker->updatesText(), !m_docker->checkedForUpdates());
        }
        showBottom();
    });
    connect(&ReadOnly::all(), &ReadOnly::changed, this, &DockerPage::showBottom);
    ReadOnly::all().addWork(this, [this](const QString& name) { return m_docker->profile().name == name ? m_docker->doingNow() : QString(); });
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
    ReadOnly::mark(m_servers);
    const core::SshProfile* p = server();
    if (p) m_servers->setCurrentIndex(m_servers->findData(p->name));
    // The server it is connected to was removed or renamed.
    if (m_connectedHere && !m_sample && (!p || p->name != m_docker->profile().name)) disconnectNow();
    if ((m_asksSecret || m_firstTime) && !m_connecting) {   // its password may be saved now, or it's another one
        m_asksSecret = m_firstTime = false;
        m_signedIn = true;
        m_error.clear();
        if (isVisible()) return connectNow(true);
    }
    showAll();
}

void DockerPage::connectNow(bool quiet)
{
    const core::SshProfile* chosen = server();
    if (!chosen || m_connecting || m_sample) return;
    const core::SshProfile p = *chosen;
    m_connecting = true;
    m_firstTime = m_asksSecret = m_signedIn = false;
    m_error.clear();
    m_wrong.clear();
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

void DockerPage::connected(bool ok, const QString& error, const core::SshProfile& p)
{
    m_connecting = false;
    if (!ok) {
        m_firstTime = error == notTrusted();
        m_asksSecret = wantsSecret(p, error);
        m_error = wasCancelled(error) ? QString() : error;
        if (m_connectedHere && (m_asksSecret || m_firstTime)) {   // only its user can help now: trying again by itself would be refused each time
            m_connectedHere = false;
            m_docker->setServer({});
        }
        // It was connected a moment ago: tried again after a while, as long as the page is open.
        if (m_connectedHere) m_lost.start(20000);
        showAll();
        emit statusChanged();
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
    m_docker->setServer(DockerHost::through(m_conn), *now, serverSecret(*now), m_conn->route());
    showAll();
    emit statusChanged();
}

void DockerPage::disconnectNow()
{
    if (m_sample) return;
    m_lost.stop();
    m_firstTime = m_asksSecret = m_signedIn = false;
    m_connectedHere = false;
    m_refreshing = false;
    m_error.clear();
    m_wrong.clear();
    untell();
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

void DockerPage::openEditor(ComposeEditor* e)
{
    connect(e, &ComposeEditor::said, this, &DockerPage::say);
    connect(e, &ComposeEditor::startWanted, m_stacks, [this](const Stack& s, const ComposeEditor::Ended& ended) { m_stacks->start(s, ended); });
    connect(e, &ComposeEditor::made, m_stacks, &StacksTab::chooseWhenThere);
    e->open();
}

void DockerPage::editFile(const Stack& s) { openEditor(new ComposeEditor(*m_docker, m_conn, s, this)); }

void DockerPage::newStack()
{
    const core::SshProfile& p = m_docker->profile();
    const QString home = !m_conn->home().isEmpty() ? m_conn->home() : p.user == QLatin1String("root") ? QStringLiteral("/root") : QStringLiteral("/home/") + p.user;
    openEditor(new ComposeEditor(*m_docker, m_conn, home, this));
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
    m_wrong.clear();
    m_refreshing = true;                      // asked for by hand: it says when it's done
    m_docker->look();
    m_docker->lookAtLoad();
    showBottom();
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
                     : m_connectedHere ? QStringLiteral("No Docker") : p ? QStringLiteral("Not Connected") : QStringLiteral("No Server"));
    setTone(m_dot, m_connecting ? QStringLiteral("warn") : broken || (m_connectedHere && !problem.isEmpty()) ? QStringLiteral("warn") : there ? QStringLiteral("ok") : QString());
    QStringList f;
    if (there) {
        f << d.summary();
        if (!m_docker->load().isEmpty()) f << QStringLiteral("%1% CPU").arg(m_docker->cpu(), 0, 'f', m_docker->cpu() < 9.95 ? 1 : 0) << QStringLiteral("%1 memory").arg(core::fmt::size(m_docker->memory()));
        if (m_docker->throughTailscale()) f << QStringLiteral("through Tailscale");
        f << QStringLiteral("Docker %1").arg(d.version);
    }
    m_facts->setParts(f, QStringLiteral("\n\nCPU: 100% is one processor core, so a server with 8 of them goes up to 800%."));
    // One of the two buttons is always there, so the line keeps its height and the servers their place.
    const bool on = m_connectedHere || m_sample;
    m_servers->setVisible(m_servers->count() > 0);
    m_connect->setVisible(p && !on);
    m_connect->setEnabled(!m_connecting);
    m_connect->setToolTip(m_connecting ? QStringLiteral("It is being connected.") : QString());
    m_disconnect->setVisible(on);

    m_banner->setVisible(broken);
    if (broken) {
        m_bannerText->setText(m_connecting ? QStringLiteral("The connection broke. Connecting again…") : QStringLiteral("%1 What's shown is from before; it's tried again automatically.").arg(m_error.isEmpty() ? problem : m_error));
        setTone(m_bannerText, QStringLiteral("warn"));
    }

    m_work->setVisible(there);
    m_notice->setVisible(!there);
    if (!there) {
        if (m_connectedHere && !m_connecting && problem.isEmpty()) {
            m_notice->say(QStringLiteral("Asking Docker on %1…").arg(p ? p->name : QString()), QString());
        } else if (m_connectedHere && !m_connecting) {
            // Docker itself says no (no rights, not running, not installed): what helps is typed in the console.
            m_notice->say(QStringLiteral("Docker Doesn't Answer"), problem, {{QStringLiteral("Try Again"), [this] { m_docker->look(); }},
                {QStringLiteral("Open Console"), [this] { if (const core::SshProfile* q = server()) emit openConsole(*q, QString()); }}}, true);
        } else {
            Notice::Server s;
            s.server = p;
            s.connecting = m_connecting;
            s.firstTime = m_firstTime;
            s.asksSecret = m_asksSecret;
            s.error = m_error;
            s.what = QStringLiteral("Start, stop and update the containers on %1, read their logs and change their files here.").arg(p ? p->name : QStringLiteral("your server"));
            if (p) s.what += QStringLiteral(" It works over SSH, so nothing has to be opened or installed on the server.");
            s.connectNow = [this] { connectNow(); };
            s.add = [this] { emit serversWanted(); };
            s.edit = [this] { if (const core::SshProfile* q = server()) emit serverEditWanted(q->name); };
            s.guide = [this] { emit guideWanted(QStringLiteral("server")); };
            m_notice->sayServer(s);
        }
    }
    showBottom();
}

void DockerPage::showBottom()
{
    const bool there = !m_docker->host().version.isEmpty() && (m_connectedHere || m_sample);
    // What's under way, or what went wrong, or else what's worth knowing. What worked is told in a bubble above this line.
    const QString doing = m_docker->doingNow();
    const bool wrong = doing.isEmpty() && !m_docker->checking() && !m_wrong.isEmpty();
    QString text = !doing.isEmpty() ? doing + QStringLiteral("…") : m_docker->checking() ? QStringLiteral("Asking for newer images…") : wrong ? m_wrong : m_refreshing ? QStringLiteral("Refreshing…") : QString();
    if (text.isEmpty() && there) {
        const auto bad = std::count_if(m_docker->host().containers.begin(), m_docker->host().containers.end(), [](const Container& c) { return c.needsAttention(); });
        QStringList l;
        if (bad) l << (bad == 1 ? QStringLiteral("1 container needs attention") : QStringLiteral("%1 containers need attention").arg(bad));
        if (const int n = m_docker->newer()) l << (n == 1 ? QStringLiteral("1 update is available") : QStringLiteral("%1 updates are available").arg(n));
        text = l.join(QStringLiteral("  ·  "));
    }
    const QString look = wrong ? QString() : QStringLiteral("muted");        // (the rule of a name wins over that of a tone)
    if (m_bottom->objectName() != look) {
        m_bottom->setObjectName(look);
        m_bottom->setProperty("tone", wrong ? QStringLiteral("err") : QString());
        m_bottom->style()->unpolish(m_bottom);
        m_bottom->style()->polish(m_bottom);
    }
    // The reason stands in the card beside the list already: here only what didn't work, and all of it in the tooltip.
    const qsizetype end = wrong ? text.indexOf(QLatin1String(". ")) : -1;
    const DockerTab* shown = tab(m_bar->currentIndex());
    const bool twice = end > 0 && shown && shown->says(text.mid(end + 2));
    m_bottom->setToolTip(twice ? text : QString());
    m_bottom->setText((twice ? text.left(end + 1) : text).replace(QLatin1Char('\n'), QLatin1String("  ")));
    m_stop->setVisible(!doing.isEmpty());
    const QString no = there ? QString() : QStringLiteral("Connect to Docker first.");
    const QString locked = there ? m_docker->locked() : QString();
    m_clean->setEnabled(there && locked.isEmpty() && m_docker->doing(QStringLiteral("clean")).isEmpty());
    m_check->setEnabled(there && !m_docker->checking());
    m_refresh->setEnabled(there);
    for (QPushButton* one : {m_clean, m_check, m_refresh}) one->setToolTip(!no.isEmpty() ? no : one == m_clean && !locked.isEmpty() ? locked : one->property("tip").toString());
    m_servers->setEnabled(!m_connecting && !m_docker->busy());
    m_servers->setToolTip(m_docker->busy() ? QStringLiteral("Something is still being done on this server.") : QStringLiteral("Which of your servers."));
}

void DockerPage::sayWrong(const QString& text)
{
    m_wrong = text;
    if (text.isEmpty()) m_wrongGoes.stop();
    else m_wrongGoes.start(kWrongStays);
}

void DockerPage::say(const QString& text, bool problem)
{
    const bool wrong = problem && !text.endsWith(QLatin1String("It was cancelled."));      // (that's what was asked for)
    sayWrong(wrong ? text : QString());
    tell(text, wrong ? QStringLiteral("err") : problem ? QString() : QStringLiteral("ok"));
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
    if (m_connectedHere) {
        m_docker->look();
        m_docker->lookAtLoad();
    } else if (!m_connecting && !m_asksSecret && !m_firstTime && (m_signedIn || m_s.dockerConnects || (m_error.isEmpty() && server() && m_inUse && m_inUse(server()->name)))) connectNow(true);
    m_again.start();
    m_loadTimer.start();
}

void DockerPage::hideEvent(QHideEvent* e)
{
    Page::hideEvent(e);
    m_again.stop();
    m_loadTimer.stop();
}

// What takes its time. Starting and stopping a container is over in a moment, and its row says it.
void DockerPage::reportJobs()
{
    static const QRegularExpression parts(QStringLiteral("^(\\d+) of (\\d+) parts"));
    const QString server = m_docker->profile().name;
    QList<Jobs::Job> l;
    bool first = true;
    for (const DockerHost::Line& d : m_docker->line()) {
        const bool runs = d.over || std::exchange(first, false);
        if (!d.doing.startsWith(QLatin1String("Updating")) && !d.doing.startsWith(QLatin1String("Downloading")) && !d.doing.startsWith(QLatin1String("Cleaning"))) continue;
        Jobs::Job j;
        j.id = QStringLiteral("docker/%1/%2").arg(server, d.key);
        j.page = key();
        j.icon = d.doing.startsWith(QLatin1String("Cleaning")) ? QStringLiteral("trash") : d.doing.startsWith(QLatin1String("Updating")) ? QStringLiteral("refresh") : QStringLiteral("download");
        j.title = d.doing;
        if (runs) {
            j.detail = d.state.isEmpty() ? QStringLiteral("On %1").arg(server) : QStringLiteral("On %1, %2").arg(server, d.state);
            if (const auto m = parts.match(d.state); m.hasMatch() && m.captured(2).toInt() > 0) j.share = m.captured(1).toDouble() / m.captured(2).toDouble();
            if (!d.over) j.stop = [this] { m_docker->stopChange(); };
            j.stopTip = QStringLiteral("Cancel, unless it would be left half done.");
        } else {
            j.state = Jobs::State::Waiting;
            j.detail = QStringLiteral("Starts when Docker is done with the one before it");
        }
        l << j;
    }
    Jobs::it()->all(this, QStringLiteral("docker/"), l);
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
    if (m_connecting) return QStringLiteral("● Connecting");
    if (d.version.isEmpty() && m_connectedHere && !m_docker->problem().isEmpty()) return QStringLiteral("● No Docker");
    if (d.version.isEmpty()) return server() ? QStringLiteral("● Not Connected") : QStringLiteral("● No Server");
    if (const QString n = badge(); !n.isEmpty()) return n == QLatin1String("1") ? QStringLiteral("● 1 Needs Attention") : QStringLiteral("● %1 Need Attention").arg(n);
    return QStringLiteral("● %1 of %2 Running").arg(d.running()).arg(d.containers.size());
}
QString DockerPage::statusTone() const { return m_connecting ? QStringLiteral("busy") : m_docker->host().version.isEmpty() ? QStringLiteral("idle") : badge().isEmpty() ? QStringLiteral("ok") : QStringLiteral("warn"); }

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

std::optional<Page::Unfinished> DockerPage::unfinished()
{
    const QString doing = m_docker->doingNow();
    if (doing.isEmpty()) return std::nullopt;
    return Unfinished{QStringLiteral("Quit while Docker is working?"), QStringLiteral("%1 isn't finished. What Docker had begun may be left half done.").arg(doing), QStringLiteral("Quit Anyway")};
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
