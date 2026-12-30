#include "VpnPage.h"

#include "AppData.h"
#include "Bubble.h"
#include "Dashboard.h"
#include "MenuHelp.h"
#include "NetAdapters.h"
#include "OwnVpnView.h"
#include "OwnVpns.h"
#include "VpnClients.h"
#include "VpnSample.h"
#include "VpnView.h"

#include <QComboBox>
#include <QDate>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStyle>
#include <QTime>
#include <QUrl>
#include <QVBoxLayout>

using core::vpn::Phase;

namespace {

constexpr int kCountMs = 30000, kKeepLines = 300, kSwitchMs = 30000;
const QString kExpress = QStringLiteral("express"), kWindscribe = QStringLiteral("windscribe"), kOwn = QStringLiteral("own");
const QString kActivity = QStringLiteral("activity");

QString q(const char* s) { return QString::fromUtf8(s); }

// Add a VPN: where it comes from.
class AddDialog : public QDialog {
public:
    // files: known already, one or more; kind: of the only one.
    explicit AddDialog(QWidget* parent, const QStringList& files = {}, const QString& kind = {}) : QDialog(parent)
    {
        setWindowTitle(q("Add a VPN"));
        setObjectName(q("ask"));
        auto* v = new QVBoxLayout(this);
        v->setContentsMargins(20, 18, 20, 16);
        v->setSpacing(16);
        QStringList names;
        for (const QString& f : files) names << QFileInfo(f).fileName();
        if (files.isEmpty())
            file = line(v, q("From a File"), q("A WireGuard (.conf) or OpenVPN (.ovpn) file, as most VPN services and routers make them."), q("Choose the File…"));
        else if (files.size() == 1)
            file = line(v, names.first(), QStringLiteral("A file for %1. It is in the list as “%2” then, and can be renamed there.").arg(OwnVpns::kindName(kind), QFileInfo(files.first()).completeBaseName()), q("Add"));
        else
            file = line(v, QStringLiteral("%1 Files").arg(files.size()), names.join(QStringLiteral(", ")), q("Add All"));
        file->setObjectName(q("primary"));
#ifdef Q_OS_WIN
        system = line(v, q("Set Up in Windows"), q("With an address, a name and a password, in Windows' own settings. It shows up in the list by itself."), q("Open Windows' Settings"));
#else
        system = line(v, q("Set Up in the System"), q("In your desktop's network settings. It shows up in the list by itself."), QString());
        system->hide();
#endif
        proton = line(v, q("Proton VPN's Free Plan"), q("It has no data limit, but no torrents. Sign in on Proton's page, make a WireGuard file there, then add it here."), q("Open Proton's Page"));
        auto* box = new QDialogButtonBox(QDialogButtonBox::Cancel);
        v->addWidget(box);
        connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    }
    QPushButton *file, *system, *proton;

private:
    QPushButton* line(QVBoxLayout* into, const QString& title, const QString& note, const QString& button)
    {
        auto* h = new QHBoxLayout;
        h->setSpacing(20);
        auto* text = new QVBoxLayout;
        text->setSpacing(2);
        auto* t = new QLabel(title);
        t->setObjectName(q("value"));
        auto* n = new QLabel(note);
        n->setObjectName(q("muted"));
        n->setWordWrap(true);
        n->setMinimumWidth(330);
        text->addWidget(t);
        text->addWidget(n);
        h->addLayout(text, 1);
        auto* b = new QPushButton(button);
        b->setMinimumWidth(180);
        h->addWidget(b, 0, Qt::AlignVCenter);
        into->addLayout(h);
        return b;
    }
};

}  // namespace

VpnPage::VpnPage(Settings& s, QWidget* parent)
    : Page(parent), m_s(s), m_express(new ExpressVpn(this)), m_windscribe(new Windscribe(this)), m_own(new OwnVpns(s, this))
{
    setProperty("thin", true);
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(400);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] { m_s.save(appdata::settingsFile()); });

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(12, 12, 12, 12);
    v->setSpacing(10);
    auto* top = new QHBoxLayout;
    top->setSpacing(10);
    top->addWidget(new QLabel(q("VPN")));
    m_which = new QComboBox;
    m_which->addItem(q("ExpressVPN"), kExpress);
    m_which->addItem(q("Windscribe (Free)"), kWindscribe);
    m_which->addItem(q("My VPNs"), kOwn);
    m_which->setToolTip(q("Which VPN this page is about."));
    m_which->setAccessibleName(q("VPN"));
    top->addWidget(m_which);
    auto* add = new QPushButton(q("Add a VPN…"));
    add->setToolTip(q("A WireGuard or OpenVPN file, or one that is set up in the system."));
    top->addWidget(add);
    top->addStretch(1);
    m_pill = new QLabel;
    m_pill->setObjectName(q("pill"));
    m_pill->setProperty("tone", q("warn"));
    m_pill->setTextFormat(Qt::PlainText);
    m_pill->setToolTip(q("Two VPNs at once often leave a computer without internet."));
    m_pill->hide();
    top->addWidget(m_pill);
    m_othersOff = new QPushButton;
    m_othersOff->hide();
    top->addWidget(m_othersOff);
    connect(m_othersOff, &QPushButton::clicked, this, [this] {
        const QList<Other> all = more();
        for (const Other& one : all) one.off();
        if (!all.isEmpty()) tell(QStringLiteral("Disconnecting %1.").arg(namesOf(all)));
        showTop();
    });
    m_customize = new QPushButton(q("Customize"));
    m_customize->setToolTip(q("Choose which cards there are, and move and size them."));
    top->addWidget(m_customize);
    v->addLayout(top);
    m_stack = new QStackedWidget;
    v->addWidget(m_stack, 1);

    connect(m_which, &QComboBox::activated, this, [this] { choose(m_which->currentData().toString()); });
    connect(add, &QPushButton::clicked, this, [this] { addVpn(); });
    connect(m_customize, &QPushButton::clicked, this, [this] { board()->setCustomizing(!board()->customizing()); });

    for (VpnClient* c : {static_cast<VpnClient*>(m_express), static_cast<VpnClient*>(m_windscribe)}) {
        connect(c, &VpnClient::changed, this, &VpnPage::showTop);
        connect(c, &VpnClient::message, this, [this, c](const QString& text, bool detailed, bool bad) { heard(c->key(), text, detailed, bad); });
    }
    connect(m_own, &OwnVpns::changed, this, &VpnPage::showTop);
    connect(m_own, &OwnVpns::message, this, [this](const QString& text, bool detailed, bool bad) { heard(kOwn, text, detailed, bad); });
    connect(m_own, &OwnVpns::programMissing, this, [this](const QString& kind) {
        const QString program = OwnVpns::kindName(kind);
        tell(QStringLiteral("%1's own free program does the connecting, and it isn't installed on this computer.").arg(program), q("warn"), QStringLiteral("Get %1").arg(program),
             [kind] { QDesktopServices::openUrl(QUrl(OwnVpns::download(kind))); });
    });

    m_menu = new QMenu(q("&VPN"), this);
    m_menu->addAction(q("&Refresh"), this, &VpnPage::look)->setShortcut(QKeySequence(Qt::Key_F5));
    m_menu->addSeparator();
    m_menu->addAction(q("&Connect"), this, [this] { power(true); });
    m_menu->addAction(q("&Disconnect"), this, [this] { power(false); });
    m_menu->addSeparator();
    m_menu->addAction(q("&Add a VPN…"), this, [this] { addVpn(); });
    m_menu->addSeparator();
    m_menu->addAction(q("C&ustomize Cards"), this, [this] { if (m_customize->isEnabled()) m_customize->click(); });
    m_menu->addAction(q("Reset &Layout"), this, [this] { board()->grid()->reset(); });
    connect(m_menu, &QMenu::aboutToShow, this, [this] {
        const QList<QAction*> a = m_menu->actions();
        const VpnClient* c = client(chosen());
        const Now n = now();
        const QString name = m_which->currentText().section(QStringLiteral(" ("), 0, 0);
        // The view as far as there is one: building it here, while the menu opens, ended the program (the page not looked at yet).
        const VpnView* v = !c ? nullptr : chosen() == kExpress ? m_expressView : m_windscribeView;
        const OwnVpns::Vpn* one = m_ownView ? m_own->find(m_ownView->chosenKey()) : nullptr;
        QString why, notOff;
        if (c) {
            const VpnClient::State& s = c->state();
            why = !s.installed ? QStringLiteral("%1 isn't installed on this computer.").arg(name) : !s.running ? QStringLiteral("The %1 app isn't running.").arg(name) : !s.signedIn ? q("Sign in first.") : c->isBusy() ? q("The VPN is changing right now.") : n.on ? q("Already connected.") : QString();
            notOff = !n.on && !c->isBusy() ? q("Not connected.") : QString();
        } else {
            why = !one ? q("Choose one in the list first.") : one->phase != Phase::Off ? q("Already connected.") : QString();
            notOff = !one || one->phase == Phase::Off ? q("Not connected.") : QString();
        }
        menus::setAvailable(a.at(2), why.isEmpty(), why);
        menus::setAvailable(a.at(3), notOff.isEmpty(), notOff);
        const Dashboard* cards = v ? v->board() : !c && m_ownView ? m_ownView->board() : nullptr;   // (nullptr: as at the start)
        const bool on = cards && cards->customizing(), any = !c || (v ? v->hasCards() : c->state().installed);
        const QString none = QStringLiteral("There are no cards here until %1 is installed.").arg(name);
        a.at(7)->setText(on ? q("Done C&ustomizing") : q("C&ustomize Cards"));
        menus::setAvailable(a.at(7), any, none);
        menus::setAvailable(a.at(8), any && (!cards || !cards->grid()->isUsual()), !any ? none : q("The cards are as they were at the start."));
    });
    menus::releaseOnHide(m_menu);

    m_countTimer.setInterval(kCountMs);
    connect(&m_countTimer, &QTimer::timeout, this, &VpnPage::count);
    m_countTimer.start();
    m_counted.start();
    m_saved.start();
    if (client(chosen()) == nullptr && chosen() != kOwn) m_s.vpn.clear();
    m_which->setCurrentIndex(qMax(0, m_which->findData(chosen())));
    showTop();
}

VpnPage::~VpnPage() = default;

QString VpnPage::chosen() const { return m_s.vpn == kWindscribe || m_s.vpn == kOwn ? m_s.vpn : kExpress; }

VpnClient* VpnPage::client(const QString& which) const
{
    if (which == kExpress) return m_express;
    if (which == kWindscribe) return m_windscribe;
    return nullptr;
}

VpnView* VpnPage::view(const QString& which)
{
    VpnView*& v = which == kWindscribe ? m_windscribeView : m_expressView;
    if (v) return v;
    v = new VpnView(m_s, client(which));
    m_stack->addWidget(v);
    connect(v, &VpnView::settingsChanged, this, &VpnPage::saveSettingsSoon);
    connect(v, &VpnView::tabChanged, this, &VpnPage::showTop);
    connect(v, &VpnView::customizingChanged, this, &VpnPage::showTop);
    connect(v, &VpnView::told, this, [this](const QString& text, const QString& tone, const QString& action, std::function<void()> run) { tell(text, tone, action, std::move(run)); });
    connect(v->boards().first()->grid(), &DashGrid::shownChanged, this, [this, which](const QString& id) {
        if (id == kActivity && which == chosen()) emit activityToggled(activityShown());
    });
    v->setLines(m_lines);
    v->setGate([this, which, v](std::function<void()> go) {
        if (go) {
            oneAtATime(which, {}, v->client()->name(), std::move(go));
        } else {                                           // the large button, while the one before is still on its way out
            delete m_switch;
            showTop();
        }
    });
    showWeek();
    return v;
}

OwnVpnView* VpnPage::ownView()
{
    if (m_ownView) return m_ownView;
    m_ownView = new OwnVpnView(m_s, *m_own);
    m_stack->addWidget(m_ownView);
    connect(m_ownView, &OwnVpnView::settingsChanged, this, &VpnPage::saveSettingsSoon);
    connect(m_ownView, &OwnVpnView::filesDropped, this, &VpnPage::addVpn);
    connect(m_ownView->board(), &Dashboard::customizingChanged, this, &VpnPage::showTop);
    connect(m_ownView, &OwnVpnView::told, this, [this](const QString& text, const QString& tone, const QString& action, std::function<void()> run) { tell(text, tone, action, std::move(run)); });
    connect(m_ownView, &OwnVpnView::activityToggled, this, [this](bool on) {
        if (chosen() == kOwn) emit activityToggled(on);
    });
    m_ownView->setLines(m_lines);
    m_ownView->setGate([this](const QString& key, const QString& name, std::function<void()> go) { oneAtATime(kOwn, key, name, std::move(go)); });
    return m_ownView;
}

Dashboard* VpnPage::board() { return chosen() == kOwn ? ownView()->board() : view(chosen())->board(); }

void VpnPage::choose(const QString& which)
{
    if (which != chosen()) {
        board()->setCustomizing(false);
        m_s.vpn = which;
        saveSettingsSoon();
    }
    const QSignalBlocker quiet(m_which);
    m_which->setCurrentIndex(qMax(0, m_which->findData(chosen())));
    if (isVisible() || m_sample) showChosen();
    emit vpnChanged();
}

void VpnPage::showChosen()
{
    m_stack->setCurrentWidget(chosen() == kOwn ? static_cast<QWidget*>(ownView()) : view(chosen()));
    for (VpnClient* c : {static_cast<VpnClient*>(m_express), static_cast<VpnClient*>(m_windscribe)}) c->setWatched(isVisible() && c == client(chosen()));
    m_own->setWatched(isVisible() && chosen() == kOwn);
    look();
    if (isVisible() && !m_sample) {                        // the others too: is one of them on?
        for (VpnClient* c : {static_cast<VpnClient*>(m_express), static_cast<VpnClient*>(m_windscribe)})
            if (c != client(chosen())) c->look(false);
        if (chosen() != kOwn) m_own->look();
    }
    showTop();
    emit activityToggled(activityShown());
}

void VpnPage::look()
{
    if (m_sample) return;
    if (VpnClient* c = client(chosen())) c->look(true);
    else m_own->look();
}

void VpnPage::power(bool on)
{
    if (!on && current() != chosen()) {
        const QList<Other> all = others(chosen(), ownView()->chosenKey());
        if (!all.isEmpty()) all.first().off();
        return;
    }
    if (chosen() == kOwn) {
        const OwnVpns::Vpn* v = m_own->find(ownView()->chosenKey());
        if (!on) v = m_own->connected() ? m_own->connected() : v;
        if (v && on == (v->phase == Phase::Off)) ownView()->toggle(v->key());
        return;
    }
    VpnView* w = view(chosen());
    if (on != (w->client()->state().phase != Phase::Off)) w->power();
}

// ---------------------------------------------------------------------------------------------------------------
// One at a time

QString VpnPage::current() const
{
    if (const VpnClient* c = client(chosen()); c && c->state().phase != Phase::Off) return chosen();
    if (chosen() == kOwn && std::any_of(m_own->all().cbegin(), m_own->all().cend(), [](const OwnVpns::Vpn& v) { return v.phase != Phase::Off; })) return kOwn;
    for (const VpnClient* c : {static_cast<const VpnClient*>(m_express), static_cast<const VpnClient*>(m_windscribe)})
        if (c->state().known && c->state().phase == Phase::On) return c->key();
    return m_own->connected() ? kOwn : chosen();
}

QList<VpnPage::Other> VpnPage::others(const QString& which, const QString& ownKey) const
{
    QList<Other> l;
    for (VpnClient* c : {static_cast<VpnClient*>(m_express), static_cast<VpnClient*>(m_windscribe)}) {
        const Phase p = c->state().phase;
        if (c->key() != which && c->state().known && p != Phase::Off && p != Phase::Disconnecting) l << Other{c->name(), [c] { c->disconnectNow(); }, [c] { return c->state().phase == Phase::Off; }};
    }
    for (const OwnVpns::Vpn& v : m_own->all()) {
        const QString key = v.key();
        if (v.phase == Phase::Off || v.phase == Phase::Disconnecting || (which == kOwn && key == ownKey)) continue;
        l << Other{v.name, [this, key] { m_own->disconnectFrom(key); }, [this, key] {
                       const OwnVpns::Vpn* now = m_own->find(key);
                       return !now || now->phase == Phase::Off;
                   }};
    }
    return l;
}

QString VpnPage::namesOf(const QList<Other>& all)
{
    QStringList names;
    for (const Other& one : all) names << one.name;
    return QLocale(QLocale::English).createSeparatedList(names);
}

void VpnPage::oneAtATime(const QString& which, const QString& ownKey, const QString& name, std::function<void()> go)
{
    const QList<Other> on = others(which, ownKey);
    if (on.isEmpty()) {
        go();
        return;
    }
    const QString names = namesOf(on);
    auto* box = new QMessageBox(QMessageBox::Question, q("VPN"), QStringLiteral("%1 %2 on. Switch to %3?").arg(names, on.size() == 1 ? q("is") : q("are"), name), QMessageBox::NoButton, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setTextFormat(Qt::PlainText);
    box->setInformativeText(QStringLiteral("%1 is disconnected first. Two VPNs at once often leave a computer without internet.").arg(on.size() == 1 ? names : q("Each of them")));
    QPushButton* yes = box->addButton(QStringLiteral("Switch to %1").arg(name), QMessageBox::AcceptRole);
    QPushButton* both = box->addButton(on.size() == 1 ? q("Keep Both On") : q("Keep All On"), QMessageBox::ActionRole);
    QPushButton* no = box->addButton(q("Cancel"), QMessageBox::RejectRole);
    box->setDefaultButton(yes);
    box->setEscapeButton(no);
    connect(yes, &QPushButton::clicked, this, [this, which, on, name, go] {
        m_switchTo = which;
        switchFrom(on, name, go);
    });
    connect(both, &QPushButton::clicked, this, [go] { go(); });
    box->open();
}

void VpnPage::switchFrom(const QList<Other>& on, const QString& name, std::function<void()> go)
{
    delete m_switch;
    m_switch = new QTimer(this);
    m_switch->setInterval(150);
    m_switchFrom = namesOf(on);
    if (m_switchTo == kOwn) tell(QStringLiteral("Disconnecting %1 first.").arg(m_switchFrom));
    QElapsedTimer since;
    since.start();
    connect(m_switch, &QTimer::timeout, this, [this, on, name, go, since] {
        QList<Other> left;
        for (const Other& one : on)
            if (!one.isOff()) left << one;
        if (!left.isEmpty() && since.elapsed() < kSwitchMs) return;
        m_switch->stop();                                  // (it goes when this is done: what runs belongs to it)
        m_switch->deleteLater();
        m_switch.clear();
        if (left.isEmpty()) go();
        else fail(QStringLiteral("%1 is still on, so %2 wasn't connected.").arg(namesOf(left), name));
        showTop();
    });
    m_switch->start();
    for (const Other& one : on) one.off();
    showTop();
}

// ---------------------------------------------------------------------------------------------------------------
// The top row

// Those that are on beside the one that counts.
QList<VpnPage::Other> VpnPage::more() const
{
    const QString counts = current();
    const OwnVpns::Vpn* mine = m_own->connected();
    if (counts == kOwn ? !mine : client(counts)->state().phase != Phase::On) return {};
    return others(counts, counts == kOwn ? mine->key() : QString());
}

void VpnPage::showTop()
{
    // Which one is on is in the window's header. Here: a second one, and a button that ends it. (Never by itself: some want both.)
    const bool own = chosen() == kOwn;
    const QList<Other> also = more();
    m_pill->setText(QStringLiteral("Also On: %1").arg(namesOf(also)));
    m_pill->setVisible(!also.isEmpty());
    m_othersOff->setText(also.size() > 1 ? q("Disconnect the Others") : QStringLiteral("Disconnect %1").arg(namesOf(also)));
    m_othersOff->setToolTip(QStringLiteral("%1 stays on.").arg(current() == kOwn ? (m_own->connected() ? m_own->connected()->name : QString()) : client(current())->name()));
    m_othersOff->setVisible(!also.isEmpty());
    for (VpnView* one : {m_expressView, m_windscribeView}) {
        if (!one) continue;
        const bool next = m_switch && m_switchTo == one->client()->key();
        one->setOthers(next ? m_switchFrom : namesOf(others(one->client()->key())), next);
    }
    const VpnView* v = own ? nullptr : chosen() == kExpress ? m_expressView : m_windscribeView;
    const Dashboard* cards = own ? (m_ownView ? m_ownView->board() : nullptr) : v ? v->board() : nullptr;
    const bool customizing = cards && cards->customizing();
    m_customize->setEnabled(!v || v->hasCards());
    m_customize->setToolTip(!m_customize->isEnabled() ? q("There are no cards here yet.") : customizing ? q("Puts the list of cards away. The cards stay as they are now.") : q("Choose which cards there are, and move and size them."));
    m_customize->setText(customizing ? q("Done") : q("Customize"));
    const QString look = customizing ? q("primary") : QString();
    if (m_customize->objectName() != look) {
        m_customize->setObjectName(look);
        m_customize->style()->unpolish(m_customize);
        m_customize->style()->polish(m_customize);
    }
    emit statusChanged();
    emit vpnChanged();
}

// All of it is kept for Activity. What didn't work is said on the page too, unless the user looks at a place that says it
// itself: the line under the large button, the one at the sign-in, the card of one's own VPN.
void VpnPage::heard(const QString& which, const QString& text, bool detailed, bool bad)
{
    if (detailed && !m_s.detailedLog) return;
    bool there = false;
    if (which == kOwn) {
        const OwnVpns::Vpn* v = m_ownView ? m_own->find(m_ownView->chosenKey()) : nullptr;
        there = v && text.startsWith(v->name + QStringLiteral(": "));
    } else if (const VpnView* v = which == kExpress ? m_expressView : m_windscribeView) {
        there = v->tab() == QLatin1String("vpn") || v->tab() == QLatin1String("account");
    }
    if (bad && isVisible() && which == chosen() && !there) fail(text);
    else keepLine(text, bad ? q("err") : QString());
}

void VpnPage::keepLine(const QString& text, const QString& tone)
{
    m_lines << QLocale::system().toString(QTime::currentTime(), QLocale::ShortFormat) + QStringLiteral("  ") + text;
    if (m_lines.size() > kKeepLines) m_lines.remove(0, m_lines.size() - kKeepLines);
    for (VpnView* v : {m_expressView, m_windscribeView})
        if (v) v->addLine(m_lines, text, tone);
    if (m_ownView) m_ownView->addLine(text, tone);
}

void VpnPage::log(const QString& text, bool detailed)
{
    const QString tone = takeTone();
    if (!detailed || m_s.detailedLog) keepLine(text, tone);
}

bool VpnPage::activityShown() const
{
    if (chosen() == kOwn) return m_ownView && m_ownView->activityShown();
    const VpnView* v = chosen() == kExpress ? m_expressView : m_windscribeView;
    return v && v->boards().first()->grid()->isShown(kActivity);
}

void VpnPage::setActivityShown(bool shown)
{
    if (chosen() == kOwn) {
        ownView()->setActivityShown(shown);
        return;
    }
    VpnView* v = view(chosen());
    Dashboard* first = v->boards().first();
    v->showTab(q("vpn"));
    first->grid()->setShown(kActivity, shown);
    if (shown)                                             // it comes below the others: there it is
        QTimer::singleShot(0, first, [first] {
            if (QFrame* card = first->grid()->card(kActivity)) first->area()->ensureWidgetVisible(card, 0, 12);
        });
}

VpnPage::Now VpnPage::now() const
{
    Now n;
    if (m_switch && m_switchTo == chosen()) {              // the one before is on its way out
        n.known = n.busy = true;
        n.name = m_which->currentText().section(QStringLiteral(" ("), 0, 0);
        n.state = q("Connecting…");
        return n;
    }
    if (const VpnClient* c = client(current())) {
        const VpnClient::State& s = c->state();
        n.name = c->name();
        n.known = s.known && s.installed;
        n.on = s.phase == Phase::On && !s.silent;
        n.busy = c->isBusy();
        n.place = n.on && !s.hereName.isEmpty() ? s.hereName : c->placeName(s.phase == Phase::Connecting ? c->goingTo() : s.chosen);
        n.state = !s.installed ? q("Not Installed") : !s.running ? q("Its App Isn't Running") : !s.known ? q("Checking…") : s.silent ? q("No Answer") : !s.signedIn ? q("Not Signed In") : s.phase == Phase::Connecting ? q("Connecting…") : s.phase == Phase::Disconnecting ? q("Disconnecting…")
                  : s.phase == Phase::Interrupted ? q("Interrupted") : n.on ? q("Protected") : q("Not Protected");
        return n;
    }
    const OwnVpns::Vpn* v = m_own->connected();
    for (const OwnVpns::Vpn& one : m_own->all())
        if (!v && one.phase != Phase::Off) v = &one;
    n.known = !m_own->all().isEmpty();
    n.on = v && v->phase == Phase::On;
    n.busy = v && (v->phase == Phase::Connecting || v->phase == Phase::Disconnecting);
    n.name = q("My VPNs");
    n.place = v ? v->name : QString();
    n.state = !v ? q("Not Connected") : n.on ? q("Connected") : v->phase == Phase::Connecting ? q("Connecting…") : v->phase == Phase::Disconnecting ? q("Disconnecting…") : q("Interrupted");
    return n;
}

QString VpnPage::statusText() const
{
    const Now n = now();
    const QString which = current();
    if (which == kOwn) return !n.known ? q("● No VPN Added") : QStringLiteral("● ") + (n.on ? QStringLiteral("Connected: %1").arg(n.place) : n.state);
    return QStringLiteral("● ") + (which != chosen() && n.on ? QStringLiteral("Protected by %1").arg(n.name) : n.state);
}

QString VpnPage::statusTone() const
{
    const Now n = now();
    return n.busy ? q("busy") : n.state == q("Not Protected") ? q("warn") : n.on ? q("ok") : q("idle");   // (as in the page)
}

// ---------------------------------------------------------------------------------------------------------------
// How long it was on

void VpnPage::count()
{
    // One that isn't shown but was on when it was asked last: is it still?
    if (isVisible() && !m_sample) {
        for (VpnClient* c : {static_cast<VpnClient*>(m_express), static_cast<VpnClient*>(m_windscribe)})
            if (c != client(chosen()) && c->state().phase != Phase::Off) c->look(false);
        if (chosen() != kOwn && m_own->connected()) m_own->look();
    }
    const qint64 seconds = m_counted.restart() / 1000;
    if (m_sample || seconds <= 0 || seconds > 10 * kCountMs / 1000) return;      // (the PC slept meanwhile)
    const QList<netadapters::Adapter> adapters = netadapters::list();
    bool changed = false;
    for (const VpnClient* c : {static_cast<const VpnClient*>(m_express), static_cast<const VpnClient*>(m_windscribe)}) {
        // Its adapter tells it without asking its tool, also while the page was never opened.
        bool on = c->state().known && c->state().phase == Phase::On;
        for (const netadapters::Adapter& a : adapters) on = on || (a.up && !a.addresses.isEmpty() && (a.name + QLatin1Char(' ') + a.description).contains(c->name(), Qt::CaseInsensitive));
        if (!on) continue;
        QStringList& days = m_s.vpnTime[c->key()];
        const QString today = QDate::currentDate().toString(Qt::ISODate);
        qint64 before = 0;
        days.removeIf([&](const QString& one) {
            const QString day = one.section(QLatin1Char('='), 0, 0);
            if (day == today) before = one.section(QLatin1Char('='), 1).toLongLong();
            return day == today || QDate::fromString(day, Qt::ISODate).daysTo(QDate::currentDate()) > 14 || !QDate::fromString(day, Qt::ISODate).isValid();
        });
        days << QStringLiteral("%1=%2").arg(today).arg(before + seconds);
        changed = true;
    }
    if (!changed) return;
    showWeek();
    if (m_saved.elapsed() > 5 * 60 * 1000) {
        m_saved.restart();
        saveSettingsSoon();
    }
}

void VpnPage::showWeek()
{
    const QDate today = QDate::currentDate();
    const int first = QLocale::system().firstDayOfWeek(), at = (today.dayOfWeek() - first + 7) % 7;
    QStringList names;
    for (int i = 0; i < 7; ++i) names << QLocale(QLocale::English).dayName((first - 1 + i) % 7 + 1);
    for (VpnView* v : {m_expressView, m_windscribeView}) {
        if (!v) continue;
        QList<qint64> days(7, 0);
        const auto kept = m_s.vpnTime.find(v->client()->key());
        if (kept != m_s.vpnTime.end())
            for (const QString& one : kept->second) {
                const qint64 ago = QDate::fromString(one.section(QLatin1Char('='), 0, 0), Qt::ISODate).daysTo(today);
                if (ago >= 0 && ago <= at) days[at - int(ago)] = one.section(QLatin1Char('='), 1).toLongLong();
            }
        v->setDays(days, names, at);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Adding one

QString VpnPage::addFile(const QString& file)
{
    QString key;
    const QString why = m_own->add(file, &key);
    if (!why.isEmpty()) return why;
    choose(kOwn);
    ownView()->choose(key);
    return {};
}

void VpnPage::addVpn(const QStringList& dropped)
{
    Bubble::clear(this);                                   // what was said about the one before
    // What isn't a VPN's file is said at once, before anything is asked.
    QStringList files, bad;
    QString kind;
    for (const QString& one : dropped)
        if (const QString why = m_own->fileProblem(one, &kind); why.isEmpty()) files << one;
        else bad << why;
    if (files.isEmpty() && !bad.isEmpty()) return fail(bad.join(QLatin1Char('\n')));
    auto* d = new AddDialog(this, files, kind);
    d->setAttribute(Qt::WA_DeleteOnClose);
    connect(d->file, &QPushButton::clicked, this, [this, d, files, bad] {
        d->accept();
        if (!files.isEmpty()) {
            QStringList problems = bad;
            for (const QString& one : files)
                if (const QString why = addFile(one); !why.isEmpty()) problems << why;
            if (!problems.isEmpty()) fail(problems.join(QLatin1Char('\n')));
            else if (files.size() == 1) tell(QStringLiteral("%1 is in the list.").arg(QFileInfo(files.first()).completeBaseName()), q("ok"));
            else tell(QStringLiteral("%1 VPNs are in the list.").arg(files.size()), q("ok"));
            return;
        }
        auto* f = new QFileDialog(window(), q("Add a VPN"), QStandardPaths::writableLocation(QStandardPaths::DownloadLocation), q("VPN Files (*.conf *.ovpn);;All Files (*)"));
        f->setAttribute(Qt::WA_DeleteOnClose);
        f->setFileMode(QFileDialog::ExistingFile);
        connect(f, &QFileDialog::fileSelected, this, [this](const QString& path) {
            if (const QString why = addFile(path); !why.isEmpty()) fail(why);
        });
        f->open();
    });
    connect(d->system, &QPushButton::clicked, this, [this, d] {
        d->accept();
        QDesktopServices::openUrl(QUrl(q("ms-settings:network-vpn")));
        choose(kOwn);
    });
    connect(d->proton, &QPushButton::clicked, d, [] { QDesktopServices::openUrl(QUrl(q("https://account.protonvpn.com/downloads"))); });
    d->open();
}

// ---------------------------------------------------------------------------------------------------------------

void VpnPage::showEvent(QShowEvent* e)
{
    Page::showEvent(e);
    showChosen();
}

void VpnPage::hideEvent(QHideEvent* e)
{
    Page::hideEvent(e);
    m_express->setWatched(false);
    m_windscribe->setWatched(false);
    m_own->setWatched(false);
}

void VpnPage::resetView()
{
    for (VpnView* v : {m_expressView, m_windscribeView})
        if (v)
            for (Dashboard* d : v->boards()) d->resetView();
    if (m_ownView) m_ownView->resetView();
}

void VpnPage::saveState()
{
    count();
    if (m_ownView) m_ownView->saveState();
}

void VpnPage::applyLook()
{
    if (m_ownView) m_ownView->applyLook();
}

void VpnPage::unitsChanged()
{
    if (m_ownView) m_ownView->refresh();
    for (VpnView* v : {m_expressView, m_windscribeView})
        if (v) v->refresh();
}

void VpnPage::focusSearch()
{
    if (chosen() != kOwn) view(chosen())->focusSearch();
}

void VpnPage::saveSettingsSoon()
{
    if (!m_sample) m_saveTimer.start();
}

void VpnPage::showSampleForScreenshot(const QString& which, const QString& tab, const QString& state)
{
    m_sample = true;
    const bool on = state != QLatin1String("off");
    m_s.vpn = which;
    m_s.vpnRecent[kExpress] = {q("usa-milwaukee"), q("uk-london"), q("japan-tokyo")};
    m_s.vpnRecent[kWindscribe] = {q("Fjord"), q("The 6")};
    const QDate today = QDate::currentDate();
    for (const QString& k : {kExpress, kWindscribe}) m_s.vpnTime[k] = {QStringLiteral("%1=%2").arg(today.toString(Qt::ISODate)).arg(k == kExpress ? 6 * 3600 : 2 * 3600 + 14 * 60)};
    m_s.vpnSpeedTests = {QStringList{today.startOfDay().addSecs(20 * 3600).addDays(-1).toString(Qt::ISODate), q("USA - Washington DC"), q("412"), q("38.6"), q("21")}.join(QLatin1Char('\t')),
                         QStringList{today.startOfDay().addSecs(19 * 3600 + 2400).addDays(-1).toString(Qt::ISODate), QString(), q("486"), q("41"), q("9")}.join(QLatin1Char('\t')),
                         QStringList{today.startOfDay().addSecs(21 * 3600).addDays(-3).toString(Qt::ISODate), q("UK - London"), q("288"), q("35"), q("92")}.join(QLatin1Char('\t'))};
    VpnClient::State express = vpnsample::express(on && which == kExpress), wind = vpnsample::windscribe(on && which == kWindscribe);
    if (state == QLatin1String("missing")) {
        express = {};
        wind = {};
    } else if (state == QLatin1String("signin")) {
        for (VpnClient::State* s : {&express, &wind}) {
            s->signedIn = false;
            s->phase = Phase::Off;
            s->here.clear();
        }
    }
    m_express->setSample(express, state == QLatin1String("missing") ? QList<core::vpn::Place>() : vpnsample::expressPlaces());
    m_express->setSampleSpeed(vpnsample::speed());
    m_windscribe->setSample(wind, state == QLatin1String("missing") ? QList<core::vpn::Place>() : vpnsample::windscribePlaces());
    m_own->setSample(state == QLatin1String("missing") ? QList<OwnVpns::Vpn>() : vpnsample::own(on && which == kOwn));
    choose(which);
    if (chosen() != kOwn && !tab.isEmpty()) view(chosen())->showTab(tab);
    if (chosen() == kOwn && !m_own->all().isEmpty()) ownView()->choose(m_own->all().first().key());
    showWeek();
}
