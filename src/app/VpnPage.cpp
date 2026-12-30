#include "VpnPage.h"

#include "AppData.h"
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
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStyle>
#include <QTime>
#include <QUrl>
#include <QVBoxLayout>

using core::vpn::Phase;

namespace {

constexpr int kCountMs = 30000, kKeepLines = 300;
const QString kExpress = QStringLiteral("express"), kWindscribe = QStringLiteral("windscribe"), kOwn = QStringLiteral("own");

QString q(const char* s) { return QString::fromUtf8(s); }

// Add a VPN: where it comes from.
class AddDialog : public QDialog {
public:
    explicit AddDialog(QWidget* parent) : QDialog(parent)
    {
        setWindowTitle(q("Add a VPN"));
        auto* v = new QVBoxLayout(this);
        v->setContentsMargins(20, 18, 20, 16);
        v->setSpacing(16);
        file = line(v, q("From a File"), q("A WireGuard (.conf) or OpenVPN (.ovpn) file, as most VPN services and routers make them."), q("Choose the File…"));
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
    auto* name = new QLabel(q("VPN"));
    name->setObjectName(q("muted"));
    top->addWidget(name);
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
    m_said = new QLabel;
    m_said->setObjectName(q("muted"));
    m_said->setTextFormat(Qt::PlainText);
    m_said->setWordWrap(true);
    m_said->setTextInteractionFlags(Qt::TextSelectableByMouse);
    top->addWidget(m_said, 1);
    m_pill = new QLabel;
    m_pill->setObjectName(q("pill"));
    m_pill->setProperty("tone", q("ok"));
    m_pill->setTextFormat(Qt::PlainText);
    m_pill->hide();
    top->addWidget(m_pill);
    m_customize = new QPushButton(q("Customize"));
    m_customize->setToolTip(q("Choose which cards there are, and move and size them."));
    top->addWidget(m_customize);
    v->addLayout(top);
    m_stack = new QStackedWidget;
    v->addWidget(m_stack, 1);

    connect(m_which, &QComboBox::activated, this, [this] { choose(m_which->currentData().toString()); });
    connect(add, &QPushButton::clicked, this, &VpnPage::addVpn);
    connect(m_customize, &QPushButton::clicked, this, [this] {
        if (chosen() != kOwn) view(chosen())->board()->setCustomizing(!view(chosen())->board()->customizing());
    });

    for (VpnClient* c : {static_cast<VpnClient*>(m_express), static_cast<VpnClient*>(m_windscribe)}) {
        connect(c, &VpnClient::changed, this, &VpnPage::showTop);
        connect(c, &VpnClient::message, this, [this](const QString& text, bool detailed) { log(text, detailed); });
    }
    connect(m_own, &OwnVpns::changed, this, &VpnPage::showTop);
    connect(m_own, &OwnVpns::message, this, [this](const QString& text, bool detailed) {
        log(text, detailed);
        if (!detailed) say(text);
    });
    connect(m_own, &OwnVpns::programMissing, this, [this](const QString& kind) {
        const QString program = OwnVpns::kindName(kind);
        auto* box = new QMessageBox(QMessageBox::Question, program, QStringLiteral("%1's own free program does the connecting, and it isn't installed on this computer. Open its download page?").arg(program), QMessageBox::Cancel, this);
        box->setAttribute(Qt::WA_DeleteOnClose);
        QPushButton* open = box->addButton(q("Open the Page"), QMessageBox::AcceptRole);
        box->setDefaultButton(open);
        connect(open, &QPushButton::clicked, this, [kind] { QDesktopServices::openUrl(QUrl(OwnVpns::download(kind))); });
        box->open();
    });

    m_menu = new QMenu(q("&VPN"), this);
    m_menu->addAction(q("&Refresh"), this, &VpnPage::look)->setShortcut(QKeySequence(Qt::Key_F5));
    m_menu->addSeparator();
    m_menu->addAction(q("&Connect"), this, [this] { power(true); });
    m_menu->addAction(q("&Disconnect"), this, [this] { power(false); });
    m_menu->addSeparator();
    m_menu->addAction(q("&Add a VPN…"), this, &VpnPage::addVpn);
    m_menu->addSeparator();
    m_menu->addAction(q("C&ustomize Cards"), this, [this] { if (m_customize->isEnabled()) m_customize->click(); });
    m_menu->addAction(q("Reset &Layout"), this, [this] {
        if (chosen() == kOwn) ownView()->resetView();
        else view(chosen())->board()->grid()->reset();
    });
    connect(m_menu, &QMenu::aboutToShow, this, [this] {
        const QList<QAction*> a = m_menu->actions();
        const VpnClient* c = client(chosen());
        const Now n = now();
        const QString name = m_which->currentText().section(QStringLiteral(" ("), 0, 0);
        QString why, notOff;
        if (c) {
            const VpnClient::State& s = c->state();
            why = !s.installed ? QStringLiteral("%1 isn't installed on this computer.").arg(name) : !s.running ? QStringLiteral("The %1 app isn't running.").arg(name) : !s.signedIn ? q("Sign in first.") : c->isBusy() ? q("The VPN is changing right now.") : n.on ? q("Already connected.") : QString();
            notOff = !n.on && !c->isBusy() ? q("Not connected.") : QString();
        } else {
            why = !m_own->find(ownView()->chosenKey()) ? q("Choose one in the list first.") : m_own->find(ownView()->chosenKey())->phase != Phase::Off ? q("Already connected.") : QString();
            notOff = !m_own->find(ownView()->chosenKey()) || m_own->find(ownView()->chosenKey())->phase == Phase::Off ? q("Not connected.") : QString();
        }
        menus::setAvailable(a.at(2), why.isEmpty(), why);
        menus::setAvailable(a.at(3), notOff.isEmpty(), notOff);
        const bool on = c && view(chosen())->board()->customizing();
        a.at(7)->setText(on ? q("Done C&ustomizing") : q("C&ustomize Cards"));
        menus::setAvailable(a.at(7), c != nullptr, q("Its two cards are dragged and folded, but there are no others."));
    });
    menus::releaseOnHide(m_menu);

    m_saidTimer.setSingleShot(true);
    connect(&m_saidTimer, &QTimer::timeout, m_said, &QLabel::clear);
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
    v->setLines(m_lines);
    showWeek();
    return v;
}

OwnVpnView* VpnPage::ownView()
{
    if (m_ownView) return m_ownView;
    m_ownView = new OwnVpnView(m_s, *m_own);
    m_stack->addWidget(m_ownView);
    connect(m_ownView, &OwnVpnView::settingsChanged, this, &VpnPage::saveSettingsSoon);
    return m_ownView;
}

void VpnPage::choose(const QString& which)
{
    if (which != chosen()) {
        if (chosen() != kOwn) view(chosen())->board()->setCustomizing(false);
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
    showTop();
}

void VpnPage::look()
{
    if (m_sample) return;
    if (VpnClient* c = client(chosen())) c->look(true);
    else m_own->look();
}

void VpnPage::power(bool on)
{
    if (chosen() == kOwn) {
        const OwnVpns::Vpn* v = m_own->find(ownView()->chosenKey());
        if (!on) v = m_own->connected() ? m_own->connected() : v;
        if (!v) return;
        const QString key = v->key();
        if (on) m_own->connectTo(key);
        else m_own->disconnectFrom(key);
        return;
    }
    VpnView* w = view(chosen());
    if (on != (w->client()->state().phase != Phase::Off)) w->power();
}

// ---------------------------------------------------------------------------------------------------------------
// The top row

QString VpnPage::onNow(QString* name) const
{
    for (const VpnClient* c : {static_cast<const VpnClient*>(m_express), static_cast<const VpnClient*>(m_windscribe)}) {
        if (!c->state().known || c->state().phase != Phase::On) continue;
        if (name) *name = c->name();
        return c->key();
    }
    if (const OwnVpns::Vpn* v = m_own->connected()) {
        if (name) *name = v->name;
        return kOwn;
    }
    return {};
}

void VpnPage::showTop()
{
    // Which one is on: said for My VPNs, and when it is another one than the page is about.
    QString name;
    const QString on = onNow(&name);
    m_pill->setText(QStringLiteral("Connected: %1").arg(name));
    m_pill->setVisible(!on.isEmpty() && (on != chosen() || on == kOwn));
    const bool own = chosen() == kOwn;
    m_customize->setVisible(!own);
    const VpnView* v = own ? nullptr : chosen() == kExpress ? m_expressView : m_windscribeView;
    const bool customizing = v && v->board() && v->board()->customizing();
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

void VpnPage::say(const QString& text)
{
    m_said->setText(text);
    m_saidTimer.start(20000);
}

void VpnPage::keepLine(const QString& text)
{
    m_lines << QLocale::system().toString(QTime::currentTime(), QLocale::ShortFormat) + QStringLiteral("  ") + text;
    if (m_lines.size() > kKeepLines) m_lines.remove(0, m_lines.size() - kKeepLines);
    for (VpnView* v : {m_expressView, m_windscribeView})
        if (v) v->setLines(m_lines);
}

void VpnPage::log(const QString& text, bool detailed)
{
    if (detailed && !m_s.detailedLog) return;
    keepLine(text);
}

VpnPage::Now VpnPage::now() const
{
    Now n;
    if (const VpnClient* c = client(chosen())) {
        const VpnClient::State& s = c->state();
        n.name = c->name();
        n.known = s.known && s.installed;
        n.on = s.phase == Phase::On;
        n.busy = c->isBusy();
        n.place = n.on && !s.hereName.isEmpty() ? s.hereName : c->placeName(s.chosen);
        n.state = !s.installed ? q("Not Installed") : !s.running ? q("Its App Isn't Running") : !s.signedIn ? q("Not Signed In") : s.phase == Phase::Connecting ? q("Connecting…") : s.phase == Phase::Disconnecting ? q("Disconnecting…")
                  : s.phase == Phase::Interrupted ? q("Interrupted") : n.on ? q("Protected") : q("Not Protected");
        return n;
    }
    const OwnVpns::Vpn* v = m_own->connected();
    n.known = !m_own->all().isEmpty();
    n.on = v;
    n.name = q("My VPNs");
    n.place = v ? v->name : QString();
    n.state = v ? q("Connected") : q("Not Connected");
    return n;
}

QString VpnPage::statusText() const
{
    const Now n = now();
    return n.known ? QStringLiteral("● ") + n.state : QStringLiteral("● VPN");
}

QString VpnPage::statusTone() const
{
    const Now n = now();
    return n.busy ? q("warn") : n.on ? q("ok") : q("idle");
}

// ---------------------------------------------------------------------------------------------------------------
// How long it was on

void VpnPage::count()
{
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

void VpnPage::addVpn()
{
    auto* d = new AddDialog(this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    connect(d->file, &QPushButton::clicked, this, [this, d] {
        d->accept();
        auto* f = new QFileDialog(window(), q("Add a VPN"), QStandardPaths::writableLocation(QStandardPaths::DownloadLocation), q("VPN Files (*.conf *.ovpn);;All Files (*)"));
        f->setAttribute(Qt::WA_DeleteOnClose);
        f->setFileMode(QFileDialog::ExistingFile);
        connect(f, &QFileDialog::fileSelected, this, [this](const QString& path) {
            const QString why = addFile(path);
            if (why.isEmpty()) return;
            auto* box = new QMessageBox(QMessageBox::Warning, q("Add a VPN"), why, QMessageBox::Ok, this);
            box->setAttribute(Qt::WA_DeleteOnClose);
            box->open();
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
