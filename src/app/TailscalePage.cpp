#include "TailscalePage.h"

#include "CardSnap.h"
#include "AppData.h"
#include "Asks.h"
#include "FilesChrome.h"
#include "ListTable.h"
#include "MenuHelp.h"
#include "Net.h"
#include "NetworkPage.h"
#include "RunTool.h"
#include "ScrollArea.h"
#include "TailnetSample.h"
#include "TailscaleDialogs.h"
#include "TailscaleStart.h"
#include "TailscaleTabs.h"
#include "core/Format.h"

#include <QDesktopServices>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QStackedWidget>
#include <QStyle>
#include <QTabBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

namespace {
const QString kSecret = QStringLiteral("tailscale-key");
constexpr int kKeySoon = 14;     // days before a key's end that the page says so

// Without a tone a label is muted (or as it always is, with muted off).
void setTone(QLabel* l, const char* tone, bool muted = true)
{
    const QString name = *tone || !muted ? QString() : QStringLiteral("muted");
    if (l->property("tone").toString() == QLatin1String(tone) && l->objectName() == name) return;
    l->setProperty("tone", QLatin1String(tone));
    l->setObjectName(name);
    l->style()->unpolish(l);
    l->style()->polish(l);
}

QString ago(const QDateTime& t)
{
    const qint64 s = t.secsTo(QDateTime::currentDateTime());
    if (s < 60) return QStringLiteral("just now");
    if (s < 120) return QStringLiteral("a minute ago");
    if (s < 3600) return QStringLiteral("%1 minutes ago").arg(s / 60);
    if (s < 7200) return QStringLiteral("an hour ago");
    return QStringLiteral("%1 hours ago").arg(s / 3600);
}
}  // namespace

TailscalePage::TailscalePage(Settings& s, QWidget* parent) : Page(parent), m_s(s), m_net(new Tailnet(this))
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

    // This computer
    auto* top = new QFrame;
    top->setObjectName(QStringLiteral("card"));
    auto* h = new QHBoxLayout(top);
    h->setContentsMargins(14, 9, 10, 9);
    h->setSpacing(8);
    m_dot = new QLabel(QStringLiteral("●"));
    m_state = new QLabel(QStringLiteral("Not checked yet"));
    m_state->setObjectName(QStringLiteral("value"));
    m_me = new ElideLabel;
    m_me->setObjectName(QStringLiteral("muted"));
    m_me->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_exit = new QPushButton;
    m_shields = new QPushButton(QStringLiteral("Incoming Connections Off ✕"));
    m_shields->setToolTip(QStringLiteral("Your other machines can't reach this computer. A click allows it again."));
    m_shields->setProperty("tone", QStringLiteral("idle"));
    for (QPushButton* pill : {m_exit, m_shields}) {
        pill->setObjectName(QStringLiteral("pill"));
        pill->setCursor(Qt::PointingHandCursor);
        pill->hide();
    }
    m_start = new QPushButton(QStringLiteral("Start Tailscale"));
    m_start->setObjectName(QStringLiteral("primary"));
    m_start->hide();
    m_up = new QPushButton(QStringLiteral("Connect"));
    m_up->setObjectName(QStringLiteral("primary"));
    m_up->setToolTip(QStringLiteral("Turns Tailscale on, on this computer."));
    m_down = new QPushButton(QStringLiteral("Disconnect"));
    m_down->setToolTip(QStringLiteral("Turns Tailscale off, on this computer only."));
    m_mine = new QToolButton;
    m_mine->setObjectName(QStringLiteral("tool"));
    m_mine->setText(QStringLiteral("This Computer"));
    m_mine->setPopupMode(QToolButton::InstantPopup);
    m_mine->setMenu(new QMenu(m_mine));
    m_mine->menu()->setToolTipsVisible(true);
    m_site = new QPushButton(QStringLiteral("Open the Website"));
    m_site->setToolTip(QStringLiteral("Tailscale's own page for your network, in the browser."));
    h->addWidget(m_dot);
    h->addWidget(m_state);
    h->addWidget(m_me, 1);
    h->addWidget(m_exit);
    h->addWidget(m_shields);
    h->addWidget(m_start);
    h->addWidget(m_up);
    h->addWidget(m_down);
    h->addWidget(m_mine);
    h->addWidget(m_site);
    b->addWidget(top);
    connect(m_start, &QPushButton::clicked, this, &TailscalePage::startOrStop);
    connect(TailscaleStart::it(), &TailscaleStart::changed, this, [this] {
        if (!m_sample) showTop();
    });
    connect(TailscaleStart::it(), &TailscaleStart::ended, this, [this](bool ok, const QString& why) {
        if (std::exchange(m_startedHere, false)) {
            if (ok) say(QStringLiteral("Tailscale is connected."), false);
            else if (!why.isEmpty()) say(why, true);
        }
        if (isVisible()) lookHere();
    });
    connect(m_up, &QPushButton::clicked, this, [this] { upDown(true); });
    connect(m_down, &QPushButton::clicked, this, [this] { upDown(false); });
    connect(m_exit, &QPushButton::clicked, this, [this] { setPref(QStringLiteral("--exit-node="), QStringLiteral("This computer goes to the internet directly.")); });
    connect(m_shields, &QPushButton::clicked, this, [this] { setPref(QStringLiteral("--shields-up=false"), QStringLiteral("Your other machines can reach this computer.")); });
    connect(m_mine->menu(), &QMenu::aboutToShow, this, &TailscalePage::fillMine);
    connect(m_site, &QPushButton::clicked, this, [this] {
        static const char* const pages[TabCount] = {"machines", "services", "dns", "users", "acls", "logs", "settings/general"};
        QDesktopServices::openUrl(QUrl(Tailnet::page(pages[m_bar->currentIndex()])));
    });

    // What a key would bring, or what's wrong with it
    m_banner = new QFrame;
    m_banner->setObjectName(QStringLiteral("card"));
    auto* bh = new QHBoxLayout(m_banner);
    bh->setContentsMargins(14, 9, 10, 9);
    m_bannerText = new QLabel;
    m_bannerText->setWordWrap(true);
    m_bannerText->setTextFormat(Qt::PlainText);
    m_bannerButton = new QPushButton;
    m_bannerButton->setObjectName(QStringLiteral("primary"));
    bh->addWidget(m_bannerText, 1);
    bh->addWidget(m_bannerButton);
    connect(m_bannerButton, &QPushButton::clicked, this, [this] {
        if (m_bannerButton->property("again").toBool()) refreshAll();
        else connectWithKey();
    });

    m_bar = new QTabBar;
    m_bar->setDrawBase(false);
    m_bar->setExpanding(false);
    m_bar->setUsesScrollButtons(true);
    m_bar->setElideMode(Qt::ElideNone);
    for (const char* t : {"Machines", "Services", "DNS", "Users", "Access Rules", "Change Log", "Settings"}) m_bar->addTab(QLatin1String(t));
    b->addWidget(m_bar);
    b->addWidget(m_banner);                // below the tabs: they stay where they are, whatever it has to say
    LineUp::with(this, {top, m_banner});
    m_stack = new QStackedWidget;
    m_machines = new MachinesTab(*m_net, s);
    m_tabs = {m_machines, tailtabs::services(*m_net, s), tailtabs::dns(*m_net, s), tailtabs::users(*m_net, s), tailtabs::rules(*m_net, s), tailtabs::log(*m_net, s), tailtabs::settings(*m_net, s)};
    for (TailTab* t : std::as_const(m_tabs)) {
        m_stack->addWidget(t);
        connect(t, &TailTab::said, this, &TailscalePage::say);
        connect(t, &TailTab::keyWanted, this, &TailscalePage::connectWithKey);
        connect(t, &TailTab::settingsChanged, this, &TailscalePage::saveSettingsSoon);
    }
    b->addWidget(m_stack, 1);
    connect(m_bar, &QTabBar::currentChanged, this, [this](int i) {
        m_stack->setCurrentIndex(i);
        if (isVisible()) m_tabs.at(i)->opened();
        if (m_saidProblem) m_said.clear();               // the next step
        showTop();
        showBottom();
    });
    connect(m_machines, &MachinesTab::serverEdited, this, &TailscalePage::serverEdited);
    connect(m_machines, &MachinesTab::openConsole, this, [this](const core::SshProfile& p) { emit openConsole(p, QString()); });
    connect(m_machines, &MachinesTab::lookAgain, this, &TailscalePage::lookHere);

    auto* bar = new QFrame;
    bar->setObjectName(QStringLiteral("bottomBar"));
    auto* bb = new QHBoxLayout(bar);
    bb->setContentsMargins(14, 10, 14, 10);
    bb->setSpacing(12);
    m_read = new QLabel;
    m_read->setObjectName(QStringLiteral("muted"));
    m_read->setTextFormat(Qt::PlainText);
    m_read->setWordWrap(true);
    m_keyButton = new QToolButton;
    m_keyButton->setObjectName(QStringLiteral("tool"));
    m_keyButton->setPopupMode(QToolButton::InstantPopup);
    m_refresh = new QPushButton(QStringLiteral("Refresh"));   // (not in blue: a tab has its own main button)
    m_refresh->setToolTip(QStringLiteral("Asks Tailscale again (F5)."));
    bb->addWidget(m_read, 1);
    bb->addWidget(m_keyButton);
    bb->addWidget(m_refresh);
    v->addWidget(bar);
    auto* keyMenu = new QMenu(m_keyButton);
    keyMenu->addAction(QStringLiteral("Use Another Key…"), this, &TailscalePage::connectWithKey);
    keyMenu->addAction(QStringLiteral("Look at the Keys on the Website"), this,
                       [this] { QDesktopServices::openUrl(QUrl(Tailnet::page(m_net->isPersonal() ? "settings/keys" : "settings/trust-credentials"))); });
    keyMenu->addSeparator();
    keyMenu->addAction(QStringLiteral("Forget the Key…"), this, &TailscalePage::takeKeyAway);
    m_keyButton->setMenu(keyMenu);
    connect(m_refresh, &QPushButton::clicked, this, [this] {
        m_said.clear();
        refreshAll();
        showBottom();
    });

    m_menu = new QMenu(QStringLiteral("&Tailscale"), this);
    m_menu->addAction(QStringLiteral("&Refresh"), this, &TailscalePage::refreshAll)->setShortcut(QKeySequence(Qt::Key_F5));
    m_menu->addSeparator();
    m_menu->addAction(QStringLiteral("&Connect"), this, [this] {
        if (TailscaleStart::canStart(TailscaleStart::of(m_net->here()))) startOrStop();
        else upDown(true);
    });
    m_menu->addAction(QStringLiteral("&Disconnect"), this, [this] { upDown(false); });
    m_menu->addSeparator();
    m_menu->addAction(QStringLiteral("Connect With a &Key…"), this, &TailscalePage::connectWithKey);
    m_menu->addAction(QStringLiteral("Open the &Website"), this, [this] { m_site->click(); });
    connect(m_menu, &QMenu::aboutToShow, this, [this] {
        const QList<QAction*> a = m_menu->actions();
        const bool tool = !NetworkPage::tailscaleTool().isEmpty();
        const QString none = QStringLiteral("Tailscale isn't installed on this computer.");
        const bool starts = TailscaleStart::it()->isWaiting();
        menus::setAvailable(a.at(2), !starts && ((m_up->isEnabled() && m_up->isVisibleTo(this)) || m_start->isVisibleTo(this)),
                            starts ? QStringLiteral("Tailscale is starting.") : tool ? QStringLiteral("Already connected, or not signed in.") : none);
        menus::setAvailable(a.at(3), m_down->isEnabled() && m_down->isVisibleTo(this), tool ? QStringLiteral("Not connected.") : none);
    });
    menus::releaseOnHide(m_menu);

    m_saidTimer.setSingleShot(true);
    connect(&m_saidTimer, &QTimer::timeout, this, [this] {
        m_said.clear();
        showBottom();
    });
    // While the page is looked at: the machines and the open tab again each minute, and "a minute ago" as time goes by.
    m_again.setInterval(60000);
    connect(&m_again, &QTimer::timeout, this, [this] {
        lookHere();
        m_net->load(Tailnet::Machines);
        if (m_bar->currentIndex() != Machines) m_tabs.at(m_bar->currentIndex())->load();
    });
    m_minute.setInterval(15000);
    connect(&m_minute, &QTimer::timeout, this, &TailscalePage::showBottom);
    connect(m_net, &Tailnet::changed, this, [this](int part) {
        if (part == Tailnet::Machines) {
            const qsizetype n = m_net->machines().size();
            m_bar->setTabText(Machines, n ? QStringLiteral("Machines %1").arg(n) : QStringLiteral("Machines"));
        }
        // (Both parts at once, so that the number on the tab doesn't grow when the tab is opened.)
        if ((part == Tailnet::Users || part == Tailnet::Invites) && !(m_net->isLoading(Tailnet::Invites) && !m_net->has(Tailnet::Invites))) {
            const qsizetype n = m_net->users().size() + m_net->invites().size();   // (as many as there are rows)
            m_bar->setTabText(Users, n ? QStringLiteral("Users %1").arg(n) : QStringLiteral("Users"));
        }
        showTop();
        showBottom();
        emit statusChanged();
    });
    connect(m_net, &Tailnet::keyChanged, this, [this] {
        showTop();
        showBottom();
    });
    showStatus({});
}

TailscalePage::~TailscalePage() = default;

// ---------------------------------------------------------------------------------------------------------------
// This computer

void TailscalePage::lookHere()
{
    if (m_sample) return;
    const QString tool = NetworkPage::tailscaleTool();
    if (tool.isEmpty()) {
        TailscaleStart::it()->saw({});
        core::TailscaleStatus none;
        none.error = QStringLiteral("Tailscale isn't installed on this computer: tailscale.com/download.");
        showStatus(none);
        return;
    }
    runTool(this, tool, {QStringLiteral("status"), QStringLiteral("--json")}, 15000, [this](int, const QString& out, const QString& err) {
        if (m_sample) return;
        const core::TailscaleStatus s = core::parseTailscaleStatus((out.isEmpty() ? err : out).toUtf8());
        TailscaleStart::it()->saw(s);
        showStatus(s);
    });
    runTool(this, tool, {QStringLiteral("debug"), QStringLiteral("prefs")}, 15000, [this](int, const QString& out, const QString&) {
        if (m_sample) return;
        m_prefs = QJsonDocument::fromJson(out.toUtf8()).object();
        m_machines->setPrefs(m_prefs);
        showTop();
    });
}

void TailscalePage::lookForGuide()
{
    if (m_guideLooked.isValid() && m_guideLooked.elapsed() < 15000) return;
    m_guideLooked.start();
    lookHere();
}

bool TailscalePage::keepsKey()
{
    if (m_net->hasKey()) return true;
    if (m_shownOnce || m_sample) return false;
    if (m_keyKept < 0) m_keyKept = secrets::load(kSecret).isEmpty() ? 0 : 1;
    return m_keyKept == 1;
}

void TailscalePage::showStatus(const core::TailscaleStatus& s)
{
    m_net->setHere(s);       // (says changed(Machines), so the top and the bottom are shown again)
}

void TailscalePage::showTop()
{
    const core::TailscaleStatus& s = m_net->here();
    using State = TailscaleStart::State;
    const State state = TailscaleStart::of(s);
    const bool running = state == State::On;
    const bool signIn = state == State::SignIn;
    const bool asked = s.ok || !s.error.isEmpty(), starts = TailscaleStart::it()->isWaiting() && !m_sample;
    m_state->setText(starts ? QStringLiteral("Starting…") : !asked ? QStringLiteral("Not Checked Yet")
                     : !s.ok && state == State::Unknown ? QStringLiteral("Not Running") : TailscaleStart::words(state));
    setTone(m_dot, starts ? "" : running ? "ok" : signIn || state == State::Approval || !s.error.isEmpty() ? "warn" : "");
    const QString more = asked ? TailscaleStart::more(state) : QString();
    m_me->setText(starts ? TailscaleStart::waitingText() : !more.isEmpty() ? more : !s.ok ? s.error
                  : s.self.ip.isEmpty() ? QString() : QStringLiteral("This computer is %1, %2").arg(s.self.name, s.self.ip));
    m_start->setVisible(starts || (asked && TailscaleStart::canStart(state)));
    m_start->setText(starts ? QStringLiteral("Stop Waiting") : QStringLiteral("Start Tailscale"));
    m_start->setToolTip(starts ? QStringLiteral("Tailscale goes on starting.") : TailscaleStart::tip(state));
    m_up->setVisible(!starts && s.ok && (state == State::Off || state == State::Unknown));
    m_down->setVisible(running);
    m_mine->setVisible(s.ok && !signIn);
    // What was switched on once and is easily forgotten: all traffic through another machine, or nobody let in.
    QString through;
    const QString exitId = m_prefs.value(QLatin1String("ExitNodeID")).toString();
    for (const core::TailscaleDevice& d : s.peers)
        if (d.exitNodeUsed || (!exitId.isEmpty() && d.id == exitId)) through = m_net->machine(d.id).name.isEmpty() ? d.name : m_net->machine(d.id).name;
    if (!through.isEmpty()) {
        m_exit->setText(QStringLiteral("Internet Through %1 ✕").arg(through));
        m_exit->setToolTip(QStringLiteral("All of this computer's internet traffic goes through %1. A click sends it directly again.").arg(through));
    }
    m_exit->setVisible(running && !through.isEmpty());
    m_shields->setVisible(running && m_prefs.value(QLatin1String("ShieldsUp")).toBool());

    // The key
    QString text, button;
    const char* tone = "";
    bool again = false;
    const QString problem = m_net->problem(Tailnet::Machines);
    if (!m_net->hasKey()) {
        text = QStringLiteral("These are the machines this computer knows. With a key from Tailscale's website, this page does what the website does: rename and remove machines, let a sign-in "
                              "never end, change DNS, users and rules.");
        button = QStringLiteral("Connect With a Key…");
    } else if (!problem.isEmpty()) {
        text = problem;
        tone = "err";
        again = !problem.contains(QLatin1String("key"));
        button = again ? QStringLiteral("Try Again") : QStringLiteral("Use Another Key…");
    } else if (m_net->keyEnds().isValid()) {
        const qint64 days = QDateTime::currentDateTimeUtc().daysTo(m_net->keyEnds());
        if (days <= kKeySoon) {
            text = days < 1 ? QStringLiteral("The key this app uses ends today. Make a new one, so this page goes on working.")
                            : QStringLiteral("The key this app uses ends in %1. Make a new one, so this page goes on working.").arg(core::fmt::countOf(days, QStringLiteral("day"), QStringLiteral("days")));
            tone = "warn";
            button = QStringLiteral("Use Another Key…");
        }
    }
    m_bannerText->setText(text);
    setTone(m_bannerText, tone, false);
    m_bannerButton->setText(button);
    m_bannerButton->setProperty("again", again);
    // (A tab that has nothing to show yet says why in its middle, with a button of its own: one of them is enough.)
    m_banner->setVisible(!text.isEmpty() && !m_tabs.at(m_bar->currentIndex())->showsNotice());
}

void TailscalePage::startOrStop()
{
    if (m_sample) return;
    TailscaleStart* t = TailscaleStart::it();
    if (t->isWaiting()) return t->stopWaiting();
    m_startedHere = true;
    t->start();
}

void TailscalePage::upDown(bool up)
{
    const QString tool = NetworkPage::tailscaleTool();
    if (tool.isEmpty() || m_sample) return;
    (up ? m_up : m_down)->setEnabled(false);
    progress(up ? QStringLiteral("Connecting…") : QStringLiteral("Disconnecting…"));
    runTool(this, tool, {up ? QStringLiteral("up") : QStringLiteral("down")}, 30000, [this, up](int code, const QString& out, const QString& err) {
        m_up->setEnabled(true);
        m_down->setEnabled(true);
        if (code == 0) say(up ? QStringLiteral("Tailscale is connected.") : QStringLiteral("Tailscale is disconnected on this computer."), false);
        else say((up ? QStringLiteral("Tailscale couldn't be connected. It said: %1") : QStringLiteral("Tailscale couldn't be disconnected. It said: %1")).arg((err + out).trimmed().left(300)), true);
        lookHere();
    });
}

void TailscalePage::setPref(const QString& flag, const QString& done)
{
    const QString tool = NetworkPage::tailscaleTool();
    if (tool.isEmpty() || m_sample) return;
    runTool(this, tool, {QStringLiteral("set"), flag}, 30000, [this, done](int code, const QString& out, const QString& err) {
        if (code == 0) say(done, false);
        else say(QStringLiteral("Nothing was changed. Tailscale said: %1").arg((err + out).trimmed().left(300)), true);
        lookHere();
    });
}

void TailscalePage::fillMine()
{
    QMenu* m = m_mine->menu();
    m->clear();
    const QString why = m_prefs.isEmpty() ? QStringLiteral("Tailscale hasn't said yet how it's set up here.") : QString();
    auto flag = [&](const QString& text, bool on, const QString& tip, const QString& name, const QString& whenOn, const QString& whenOff) {
        QAction* a = m->addAction(text, this, [this, on, name, whenOn, whenOff] {
            setPref(QStringLiteral("--%1=%2").arg(name, on ? QStringLiteral("false") : QStringLiteral("true")), on ? whenOff : whenOn);
        });
        a->setCheckable(true);
        a->setChecked(on);
        menus::setAvailable(a, why.isEmpty(), why, tip);
    };
    const QStringList routes = m_prefs.value(QLatin1String("AdvertiseRoutes")).toVariant().toStringList();
    // "Allow incoming": the switch is written the other way round (shields up: nothing comes in).
    const bool allow = !m_prefs.value(QLatin1String("ShieldsUp")).toBool();
    QAction* in = m->addAction(QStringLiteral("Allow Incoming Connections"), this, [this, allow] {
        setPref(allow ? QStringLiteral("--shields-up=true") : QStringLiteral("--shields-up=false"),
                allow ? QStringLiteral("Your other machines can't reach this computer any more.") : QStringLiteral("Your other machines can reach this computer."));
    });
    in->setCheckable(true);
    in->setChecked(allow);
    menus::setAvailable(in, why.isEmpty(), why, QStringLiteral("May your other machines reach this computer?"));
    flag(QStringLiteral("Use Tailscale's DNS"), m_prefs.value(QLatin1String("CorpDNS")).toBool(), QStringLiteral("Machines are reached by their names."), QStringLiteral("accept-dns"),
         QStringLiteral("This computer uses Tailscale's DNS."), QStringLiteral("This computer uses its own DNS only."));
    flag(QStringLiteral("Use the Networks Others Offer"), m_prefs.value(QLatin1String("RouteAll")).toBool(), QStringLiteral("Reach the networks behind your other machines (subnet routes)."),
         QStringLiteral("accept-routes"), QStringLiteral("This computer uses the routes your other machines offer."), QStringLiteral("This computer doesn't use the routes your other machines offer."));
    flag(QStringLiteral("Update Tailscale Automatically"), m_prefs.value(QLatin1String("AutoUpdate")).toObject().value(QLatin1String("Apply")).toBool(), QString(), QStringLiteral("auto-update"),
         QStringLiteral("Tailscale updates itself on this computer."), QStringLiteral("Tailscale doesn't update itself on this computer."));
    m->addSeparator();
    flag(QStringLiteral("Offer to Be an Exit Node"), routes.contains(core::ts::kExitV4), QStringLiteral("Your other machines may then send their internet traffic through this computer, once it's allowed in the list."),
         QStringLiteral("advertise-exit-node"), QStringLiteral("This computer offers to be an exit node: allow it with Review Routes."), QStringLiteral("This computer isn't an exit node any more."));
    QMenu* use = m->addMenu(QStringLiteral("Use an Exit Node"));
    use->setToolTipsVisible(true);
    const QString now = m_prefs.value(QLatin1String("ExitNodeID")).toString();
    const bool any = !now.isEmpty() || !m_prefs.value(QLatin1String("ExitNodeIP")).toString().isEmpty();
    QAction* none = use->addAction(QStringLiteral("None"), this, [this] { setPref(QStringLiteral("--exit-node="), QStringLiteral("This computer goes to the internet directly.")); });
    none->setCheckable(true);
    none->setChecked(!any);
    int offered = 0;
    for (const core::TailscaleDevice& d : m_net->here().peers) {
        if (!d.exitNode) continue;
        ++offered;
        const QString known = m_net->machine(d.id).name, name = known.isEmpty() ? d.name : known;     // (renamed on the website)
        QAction* a = use->addAction(name, this, [this, ip = d.ip, name] { setPref(QStringLiteral("--exit-node=") + ip, QStringLiteral("This computer goes to the internet through %1.").arg(name)); });
        a->setCheckable(true);
        a->setChecked(d.exitNodeUsed || (!now.isEmpty() && now == d.id));
    }
    menus::setAvailable(use->menuAction(), why.isEmpty() && (offered || any), !why.isEmpty() ? why : QStringLiteral("None of your other machines is an exit node."),
                        QStringLiteral("Sends all of this computer's internet traffic through another machine."));
}

// ---------------------------------------------------------------------------------------------------------------
// The key and the bottom line

void TailscalePage::connectWithKey()
{
    AskDialog* d = tsdialogs::key(*m_net, this);
    connect(d, &AskDialog::worked, this, [this] {
        const bool kept = secrets::save(kSecret, m_net->key());
        say(!kept ? QStringLiteral("Connected, but the key couldn't be kept: it's needed again after the next start.")
            : m_net->mayChange() ? QStringLiteral("Connected to Tailscale. This page can now make changes.") : QStringLiteral("Connected to Tailscale. This page can only look: the key doesn't let it change anything."), !kept);
        refreshAll();
        if (m_bar->currentIndex() == Machines) m_machines->list()->setFocus();
    });
    d->open();
}

void TailscalePage::takeKeyAway()
{
    AskDialog* d = tsdialogs::sure({QStringLiteral("Forget the Key?"),
                                    QStringLiteral("This page then shows only the machines this computer knows. On Tailscale's website the key goes on working until you remove it there."),
                                    QStringLiteral("Forget")}, [this](Tailnet::Done done) {
                                       secrets::remove(kSecret);
                                       m_net->setKey(QString());
                                       done(true, QString());
                                   }, this);
    connect(d, &AskDialog::worked, this, [this] { say(QStringLiteral("The key is forgotten."), false); });
    d->open();
}

void TailscalePage::say(const QString& text, bool problem)
{
    if (!problem && text.endsWith(QStringLiteral("…"))) return progress(text);
    tell(text, problem ? QStringLiteral("err") : QStringLiteral("ok"));
    m_said = problem ? text : QString();
    m_saidProblem = problem;
    m_saidTimer.stop();
    showBottom();
}

void TailscalePage::progress(const QString& text)
{
    m_said = text;
    m_saidProblem = false;
    m_saidTimer.start(30000);
    showBottom();
}

void TailscalePage::log(const QString& text, bool detailed)
{
    if (!detailed) say(text, false);
}

void TailscalePage::showBottom()
{
    QString text = m_said;
    if (text.isEmpty()) {
        if (!m_net->hasKey()) text = m_net->here().ok ? QStringLiteral("Read from Tailscale on this computer") : QString();
        else if (!m_net->readAt().isValid()) text = m_net->isLoading() ? QStringLiteral("Asking Tailscale…") : QString();
        else text = QStringLiteral("Read from Tailscale %1").arg(ago(m_net->readAt()));
    }
    if (m_read->text() != text) m_read->setText(text);
    setTone(m_read, m_said.isEmpty() || !m_saidProblem ? "" : "err");
    m_keyButton->setVisible(m_net->hasKey());
    const QString key = m_net->mayChange() ? QStringLiteral("Key: Look and Change") : QStringLiteral("Key: Look Only");
    if (m_keyButton->text() != key) m_keyButton->setText(key);
    m_keyButton->setToolTip(m_net->keyEnds().isValid() ? QStringLiteral("What to do with the key this app uses. It ends on %1.").arg(core::fmt::when(m_net->keyEnds())) : QString());
}

// ---------------------------------------------------------------------------------------------------------------

void TailscalePage::refreshAll()
{
    if (m_sample) return;
    lookHere();
    if (!m_net->hasKey()) return;
    m_net->load(Tailnet::Machines);
    m_net->load(Tailnet::Invites);
    m_net->load(Tailnet::Users);          // (the number of both is on the tab)
    if (m_bar->currentIndex() != Machines) m_tabs.at(m_bar->currentIndex())->load();
}

void TailscalePage::serversChanged() { m_machines->refresh(); }

void TailscalePage::showTab(int tab) { m_bar->setCurrentIndex(tab); }

void TailscalePage::showEvent(QShowEvent* e)
{
    Page::showEvent(e);
    if (!m_shownOnce) {                   // the first look when the page is opened, not at the app's start
        m_shownOnce = true;
        if (!m_sample) m_net->setKey(secrets::load(kSecret));
        refreshAll();
    } else if (!m_net->readAt().isValid() || m_net->readAt().secsTo(QDateTime::currentDateTime()) > 60) {
        refreshAll();
    }
    m_again.start();
    m_minute.start();
}

void TailscalePage::resizeEvent(QResizeEvent* e)
{
    Page::resizeEvent(e);
    m_site->setVisible(width() >= 760);      // (else it's in the Tools menu only: the state and what can be done about it come first)
}

void TailscalePage::hideEvent(QHideEvent* e)
{
    Page::hideEvent(e);
    m_again.stop();
    m_minute.stop();
}

QString TailscalePage::statusText() const
{
    const core::TailscaleStatus& s = m_net->here();
    const QList<core::ts::Machine> all = m_net->machines();
    qsizetype on = 0;
    for (const core::ts::Machine& m : all) on += m.online;
    if (TailscaleStart::it()->isWaiting() && !m_sample) return QStringLiteral("● Starting");
    if (s.ok && s.state != QLatin1String("Running")) return QStringLiteral("● Tailscale Off");
    if (all.isEmpty()) return QStringLiteral("● Tailscale");
    return QStringLiteral("● %1 of %2 Connected").arg(on).arg(all.size());
}

QString TailscalePage::statusTone() const { return m_net->here().ok && m_net->here().state == QLatin1String("Running") ? QStringLiteral("ok") : QStringLiteral("idle"); }

void TailscalePage::applyLook()
{
    for (TailTab* t : std::as_const(m_tabs)) t->applyLook();
}

void TailscalePage::resetView()
{
    for (TailTab* t : std::as_const(m_tabs)) t->resetView();
}

void TailscalePage::saveState()
{
    for (TailTab* t : std::as_const(m_tabs)) t->saveState();
}

void TailscalePage::focusSearch() { m_tabs.at(m_bar->currentIndex())->focusSearch(); }

std::optional<Page::Unfinished> TailscalePage::unfinished()
{
    if (!m_tabs.at(Rules)->unsaved()) return std::nullopt;
    return Unfinished{QStringLiteral("Quit without saving?"), QStringLiteral("The changes to Tailscale's access rules aren't saved."), QStringLiteral("Quit Without Saving")};
}

void TailscalePage::saveSettingsSoon() { m_saveTimer.start(); }

// ---------------------------------------------------------------------------------------------------------------

void TailscalePage::showSampleForScreenshot(int tab)
{
    m_sample = true;
    core::TailscaleStatus here;
    here.ok = true;
    here.state = QStringLiteral("Running");
    here.suffix = QStringLiteral("example.ts.net");
    here.self.name = QStringLiteral("gaming-pc");
    here.self.ip = QStringLiteral("100.101.5.11");
    here.self.id = QStringLiteral("5");
    here.self.online = true;
    core::TailscaleDevice media;
    media.id = QStringLiteral("6");
    media.ip = QStringLiteral("100.101.5.12");
    media.direct = QStringLiteral("192.168.1.20:41641");
    here.peers << media;
    if (m_s.servers.isEmpty()) {
        core::SshProfile p;
        p.name = QStringLiteral("Media Server");
        p.host = QStringLiteral("192.168.1.20");
        p.user = QStringLiteral("sam");
        m_s.servers << p;
    }
    m_s.servers.first().tailscaleHost = media.ip;     // (the settings of a picture are thrown away)
    m_net->showSample(QStringLiteral("tskey-api-") + QStringLiteral("kSample1"), sampleTailnet());     // (in one piece, scanners take it for a real key)
    showStatus(here);
    m_bar->setCurrentIndex(qBound(0, tab, TabCount - 1));
    m_machines->choose(QStringLiteral("media"));
}
