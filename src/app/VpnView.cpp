#include "VpnView.h"

#include "DashParts.h"
#include "Dashboard.h"
#include "VpnParts.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHostAddress>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QStackedWidget>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

using namespace vpnparts;
using core::vpn::Phase;
using core::vpn::Place;
using dash::Number;
using dash::Rows;

namespace {

constexpr int kRecent = 8, kTests = 20;

QString q(const char* s) { return QString::fromUtf8(s); }

QLabel* muted(const QString& text)
{
    auto* l = new QLabel(text);
    l->setObjectName(QStringLiteral("muted"));
    l->setWordWrap(true);
    return l;
}

QString mbps(double v) { return v < 0 ? QStringLiteral("–") : QStringLiteral("%1 Mbit/s").arg(QLocale::system().toString(v, 'f', v < 10 ? 1 : 0)); }
QString ms(double v) { return v < 0 ? QStringLiteral("–") : QStringLiteral("%1 ms").arg(QLocale::system().toString(v, 'f', v < 10 ? 1 : 0)); }

}  // namespace

VpnView::VpnView(Settings& s, VpnClient* client, QWidget* parent) : QWidget(parent), m_s(s), m_c(client)
{
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* frame = new QFrame;
    frame->setObjectName(QStringLiteral("vpnFrame"));
    outer->addWidget(frame);
    auto* h = new QHBoxLayout(frame);
    h->setContentsMargins(1, 1, 1, 1);
    h->setSpacing(0);
    auto* rail = new QFrame;
    rail->setObjectName(QStringLiteral("vpnRail"));
    rail->setFixedWidth(88);
    m_rail = new QVBoxLayout(rail);
    m_rail->setContentsMargins(2, 8, 2, 8);
    m_rail->setSpacing(2);
    h->addWidget(rail);
    m_stack = new QStackedWidget;
    h->addWidget(m_stack, 1);

    addMain();
    addLocations();
    if (express()) {
        addSpeed();
        addProtection();
    }
    addAccount();
    addSettings();
    m_rail->addStretch(1);
    showTab(QStringLiteral("vpn"));

    connect(m_c, &VpnClient::changed, this, &VpnView::refresh);
    connect(m_c, &VpnClient::placesChanged, this, &VpnView::showPlaces);
    connect(m_c, &VpnClient::connectedTo, this, &VpnView::rememberPlace);
    showPlaces();
    refresh();
}

QString VpnView::key(const QString& tab) const
{
    const QString base = express() ? QStringLiteral("vpn") : m_c->key();
    return tab == QLatin1String("vpn") ? base : base + QLatin1Char('_') + tab;
}

Dashboard* VpnView::addTab(const QString& id, const QString& icon, const QString& name, QWidget* above)
{
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    if (above) v->addWidget(above);
    auto* in = new QVBoxLayout;
    v->addLayout(in, 1);
    m_margins << in;
    auto* d = new Dashboard(m_s, key(id));
    if (id != QLatin1String("vpn") && id != QLatin1String("locations")) d->grid()->setRowHeights(52, 56);   // a few lines each: as high as those need
    in->addWidget(d);
    m_boards << d;
    m_tabs << id;
    m_stack->addWidget(page);
    auto* b = new RailButton(icon, name);
    m_rail->addWidget(b);
    m_railButtons.insert(id, b);
    connect(b, &QAbstractButton::clicked, this, [this, id] { showTab(id); });
    connect(d, &Dashboard::changed, this, &VpnView::settingsChanged);
    connect(d, &Dashboard::customizingChanged, this, &VpnView::customizingChanged);
    connect(d->grid(), &DashGrid::shownChanged, this, [this] {
        showPlaces();
        refresh();
    });
    return d;
}

Dashboard* VpnView::board() const { return m_boards.value(int(m_tabs.indexOf(m_tab))); }

void VpnView::showTab(const QString& id)
{
    const int i = int(m_tabs.indexOf(id));
    if (i < 0 || id == m_tab) return;
    if (Dashboard* was = board()) was->setCustomizing(false);
    m_tab = id;
    m_stack->setCurrentIndex(i);
    m_railButtons.value(id)->setChecked(true);
    refresh();
    emit tabChanged();
}

void VpnView::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    // As in ExpressVPN's window the cards stay away from the edges, where there is room for that, and together in a very
    // wide one. (From the page's own width: what is in it is laid out after this.)
    const int room = width() - 90;
    for (int i = 0; i < m_margins.size(); ++i) {
        const int side = m_tabs.at(i) == QLatin1String("vpn") && room > 860 ? qMax(40, (room - 1280) / 2) : 14;
        m_margins.at(i)->setContentsMargins(side, 12, side, 14);
    }
}

void VpnView::focusSearch()
{
    showTab(QStringLiteral("locations"));
    if (m_search) {
        m_search->setFocus();
        m_search->selectAll();
    }
}

// ---------------------------------------------------------------------------------------------------------------
// VPN

void VpnView::addMain()
{
    m_hero = new Hero;
    connect(m_hero, &Hero::pressed, this, &VpnView::power);
    connect(m_hero, &Hero::actionWanted, this, &VpnView::act);
    Dashboard* d = addTab(q("vpn"), q("power"), q("VPN"), m_hero);
    d->grid()->setRowHeights(23, 34, 2);
    const bool ex = express();
    const auto card = [this](QVBoxLayout* l, PlaceCard*& into, const QString& label, const QString& id) {
        into = new PlaceCard(label);
        into->setAccent(id != QLatin1String("location"));
        into->setArrow(id == QLatin1String("location"));
        into->setClickable(true);
        l->addWidget(into, 1);
        connect(into, &PlaceCard::activated, this, [this, id] { emit m_boards.first()->grid()->cardClicked(id); });
    };
    d->add({.id = q("location"), .name = q("Selected Location"), .usual = QRect(0, 0, 6, 2), .least = QSize(3, 2), .fill = [=, this](QVBoxLayout* l) { card(l, m_place, q("Selected Location"), q("location")); }, .plain = true});
    d->add({.id = q("smart"), .name = m_c->bestName(), .usual = ex ? QRect(0, 2, 3, 2) : QRect(0, 0, 3, 2), .atStart = ex, .least = QSize(2, 2), .fill = [=, this](QVBoxLayout* l) { card(l, m_smart, m_c->bestName(), q("smart")); },
            .tip = q("Where it connects fastest; a click connects there."), .plain = true});
    d->add({.id = q("recent"), .name = q("Recent Location"), .usual = ex ? QRect(3, 2, 3, 2) : QRect(0, 0, 3, 2), .atStart = ex, .least = QSize(2, 2), .fill = [=, this](QVBoxLayout* l) { card(l, m_recent, q("Recent Location"), q("recent")); },
            .tip = q("The one before; a click connects there."), .plain = true});
    if (!ex)
        d->add({.id = q("data"), .name = q("Data Left This Month"), .usual = QRect(0, 2, 6, 3), .least = QSize(3, 3), .fill = [this](QVBoxLayout* l) { l->addWidget(m_data = new DataCard, 1); }, .plain = true});
    d->add({.id = q("time"), .name = q("Time Protected This Week"), .usual = ex ? QRect(0, 4, 6, 3) : QRect(0, 5, 6, 3), .least = QSize(3, 3), .fill = [this](QVBoxLayout* l) {
                l->addWidget(m_week = new WeekCard, 1);
                m_week->setDays(m_days, m_dayNames, m_today);
            }, .plain = true});
    d->add({.id = q("lock"), .name = m_c->lockName(), .usual = ex ? QRect(0, 7, 6, 2) : QRect(0, 8, 6, 2), .least = QSize(3, 2), .fill = [this](QVBoxLayout* l) {
                m_lock = new SwitchLine(m_c->lockName(), q("No internet if the VPN drops"));
                l->addWidget(m_lock, 1);
                connect(m_lock, &SwitchLine::switched, m_c, &VpnClient::setLock);
            }, .plain = true});
    d->add({.id = q("map"), .name = q("Map"), .usual = QRect(6, 0, 6, ex ? 9 : 10), .least = QSize(3, 5), .fill = [this](QVBoxLayout* l) {
                m_map = new WorldMap;
                l->addWidget(m_map, 1);
                auto* facts = new QHBoxLayout;
                facts->setSpacing(16);
                m_address = new PlaceCard(q("Your Address"));
                m_protocol = new PlaceCard(q("Protocol"));
                facts->addWidget(m_address, 3);
                facts->addWidget(m_protocol, 2);
                l->addLayout(facts);
                connect(m_map, &WorldMap::chosen, this, [this](const QStringList& ids, const QString& name) {
                    showTab(q("locations"));
                    if (m_list) m_list->showOnly(ids, name);
                    showPlaces();
                });
            }, .plain = true});
    d->add({.id = q("activity"), .name = q("Activity"), .usual = QRect(0, 0, 6, 5), .atStart = false, .least = QSize(3, 3), .fill = [this](QVBoxLayout* l) {
                m_log = new QPlainTextEdit;
                m_log->setReadOnly(true);
                m_log->setMinimumHeight(40);
                l->addWidget(m_log, 1);
                setLines(m_lines);
            }, .tip = q("What was done, and what the VPN's own tool said.")});
    connect(d->grid(), &DashGrid::cardClicked, this, [this](const QString& id) {
        if (id == QLatin1String("location")) showTab(q("locations"));
        if (!m_c->state().signedIn || m_c->isBusy()) return;
        if (id == QLatin1String("smart") && m_c->state().installed && !(m_c->state().phase == Phase::On && m_c->state().chosen == m_c->bestId())) m_c->connectTo(m_c->bestId());
        if (id == QLatin1String("recent") && m_recent && !m_recent->property("place").toString().isEmpty()) m_c->connectTo(m_recent->property("place").toString());
    });
    d->start();
}

void VpnView::setLines(const QStringList& lines)
{
    m_lines = lines;
    if (!m_log) return;
    m_log->setPlainText(lines.join(QLatin1Char('\n')));
    m_log->moveCursor(QTextCursor::End);
}

void VpnView::power()
{
    const VpnClient::State& s = m_c->state();
    if (!s.installed || !s.running || !s.signedIn || s.expired) {
        act();
        return;
    }
    if (s.phase == Phase::Off) m_c->connectTo({});
    else m_c->disconnectNow();
}

void VpnView::act()
{
    const VpnClient::State& s = m_c->state();
    if (!s.installed) QDesktopServices::openUrl(QUrl(m_c->site()));
    else if (!s.running) m_c->startApp();
    else if (!s.signedIn) showTab(q("account"));
    else if (s.expired) QDesktopServices::openUrl(QUrl(m_c->account()));
}

QStringList VpnView::recent() const
{
    const auto it = m_s.vpnRecent.find(m_c->key());
    return it == m_s.vpnRecent.end() ? QStringList() : it->second;
}

void VpnView::rememberPlace(const QString& id)
{
    if (id.isEmpty() || id == m_c->bestId()) return;
    QStringList& l = m_s.vpnRecent[m_c->key()];
    l.removeAll(id);
    l.prepend(id);
    if (l.size() > kRecent) l.resize(kRecent);
    emit settingsChanged();
    showPlaces();
    refresh();
}

void VpnView::setDays(const QList<qint64>& seconds, const QStringList& names, int today)
{
    m_days = seconds;
    m_dayNames = names;
    m_today = today;
    if (m_week) m_week->setDays(seconds, names, today);
}

// ---------------------------------------------------------------------------------------------------------------
// Locations

void VpnView::addLocations()
{
    Dashboard* d = addTab(q("locations"), q("network"), q("Locations"));
    d->add({.id = q("list"), .name = q("All Locations"), .usual = QRect(0, 0, 5, 9), .least = QSize(3, 4), .fill = [this](QVBoxLayout* l) {
                auto* row = new QHBoxLayout;
                m_search = new QLineEdit;
                m_search->setPlaceholderText(q("Search for a country or a city"));
                m_search->setClearButtonEnabled(true);
                row->addWidget(m_search, 1);
                m_only = new QToolButton;                  // a dot of the map was clicked: its locations only
                m_only->setObjectName(q("tool"));
                m_only->setToolTip(q("Shows all locations again."));
                m_only->hide();
                row->addWidget(m_only);
                l->addLayout(row);
                m_list = new PlaceList;
                l->addWidget(m_list, 1);
                connect(m_search, &QLineEdit::textChanged, m_list, &PlaceList::find);
                connect(m_only, &QToolButton::clicked, this, [this] {
                    m_list->showOnly({}, {});
                    showPlaces();
                });
                connect(m_list, &PlaceList::connectWanted, m_c, &VpnClient::connectTo);
                connect(m_list, &PlaceList::chooseWanted, m_c, &VpnClient::choose);
            }});
    d->add({.id = q("map"), .name = q("Map"), .usual = QRect(5, 0, 7, 6), .least = QSize(3, 3), .fill = [this](QVBoxLayout* l) {
                m_bigMap = new WorldMap;
                l->addWidget(m_bigMap, 1);
                connect(m_bigMap, &WorldMap::chosen, this, [this](const QStringList& ids, const QString& name) {
                    if (m_list) m_list->showOnly(ids, name);
                    showPlaces();
                });
            }});
    d->add({.id = q("recent"), .name = q("Recent Locations"), .usual = QRect(5, 6, 7, 3), .least = QSize(3, 2), .fill = [this](QVBoxLayout* l) {
                m_recentList = new PlaceList;
                m_recentList->setFlat(true);
                m_recentList->setEmptyText(q("The locations you connect to are kept here."));
                l->addWidget(m_recentList, 1);
                connect(m_recentList, &PlaceList::connectWanted, m_c, &VpnClient::connectTo);
                connect(m_recentList, &PlaceList::chooseWanted, m_c, &VpnClient::choose);
            }});
    d->start();
}

void VpnView::showPlaces()
{
    const QList<Place>& all = m_c->places();
    // The map has what can be had: with Windscribe's free plan its ten countries.
    QList<Place> had;
    for (const Place& p : all)
        if (!p.paid) had << p;
    if (m_map) m_map->setPlaces(had);
    if (m_bigMap) m_bigMap->setPlaces(had);
    if (m_list) {
        m_list->setPlaces(all);
        m_only->setText(q("%1  ✕").arg(m_list->onlyName()));
        m_only->setVisible(!m_list->onlyName().isEmpty());
    }
    if (m_recentList) {
        QList<Place> l;
        for (const QString& id : recent())
            if (const Place p = m_c->place(id); !p.code.isEmpty() || all.contains(p)) l << p;
        m_recentList->setPlaces(l);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Speed Test (ExpressVPN)

void VpnView::addSpeed()
{
    auto* ex = static_cast<ExpressVpn*>(m_c);
    Dashboard* d = addTab(q("speed"), q("overview"), q("Speed Test"));
    d->add({.id = q("test"), .name = q("Speed Test"), .usual = QRect(0, 0, 12, 3), .least = QSize(4, 3), .fill = [this, ex](QVBoxLayout* l) {
                auto* row = new QHBoxLayout;
                row->setSpacing(24);
                m_down = new Number;
                m_up = new Number;
                m_measured = new Rows(Rows::Facts);
                row->addWidget(m_down, 1);
                row->addWidget(m_up, 1);
                row->addWidget(m_measured, 1);
                l->addLayout(row, 1);
                auto* under = new QHBoxLayout;
                under->setSpacing(12);
                m_test = new QPushButton(q("Start"));
                m_test->setObjectName(q("primary"));
                under->addWidget(m_test, 0, Qt::AlignVCenter);
                m_testing = muted({});
                under->addWidget(m_testing, 1);
                l->addLayout(under);
                connect(m_test, &QPushButton::clicked, this, [ex] {
                    if (ex->isTesting()) ex->stopTest();
                    else ex->testSpeed();
                });
            }});
    d->add({.id = q("past"), .name = q("Earlier Tests"), .usual = QRect(0, 3, 12, 4), .least = QSize(4, 2), .fill = [this](QVBoxLayout* l) {
                m_past = new Rows(Rows::Table);
                m_past->setEmptyText(q("The results of your tests are kept here."));
                l->addWidget(dash::scrolled(m_past), 1);
            }});
    d->start();
    connect(ex, &ExpressVpn::speedChanged, this, &VpnView::showSpeed);
    connect(ex, &ExpressVpn::speedDone, this, [this, ex] {
        const core::vpn::Speed& v = ex->speed();
        const VpnClient::State& s = m_c->state();
        m_s.vpnSpeedTests.prepend(QStringList{QDateTime::currentDateTime().toString(Qt::ISODate), s.phase == Phase::On ? s.hereName : QString(), QString::number(v.down), QString::number(v.up), QString::number(v.latency)}.join(QLatin1Char('\t')));
        if (m_s.vpnSpeedTests.size() > kTests) m_s.vpnSpeedTests.resize(kTests);
        emit settingsChanged();
        showSpeed();
    });
}

void VpnView::showSpeed()
{
    if (!express()) return;
    auto* ex = static_cast<ExpressVpn*>(m_c);
    const core::vpn::Speed& v = ex->speed();
    const VpnClient::State& s = m_c->state();
    if (m_down) {
        m_down->setNumber(mbps(v.down), q("Download"), v.down >= 0 ? q("ok") : QString());
        m_up->setNumber(mbps(v.up), q("Upload"), v.up >= 0 ? q("accent") : QString());
        m_measured->setRows({{.name = q("Reaction Time"), .text = ms(v.latency)}, {.name = q("Jitter"), .text = ms(v.jitter)}, {.name = q("Lost Packets"), .text = v.loss < 0 ? q("–") : QStringLiteral("%1 %").arg(QLocale::system().toString(v.loss, 'g', 3))}});
        const bool on = ex->isTesting();
        m_test->setText(on ? q("Stop") : v.down >= 0 ? q("Test Again") : q("Start"));
        m_test->setEnabled(s.installed);
        const QString way = s.phase == Phase::On ? QStringLiteral("through the VPN (%1)").arg(s.hereName) : q("without the VPN, which is off");
        const QString rated = v.rating.isEmpty() ? QString() : QStringLiteral("ExpressVPN rates this “%1”. ").arg(v.rating);
        m_testing->setText(on ? v.doing.isEmpty() ? q("Testing…") : v.doing : !v.error.isEmpty() ? v.error : rated + QStringLiteral("Measures your connection as it is now, %1. It downloads and uploads for about half a minute.").arg(way));
    }
    if (m_past) {
        QList<Rows::Row> l;
        for (const QString& one : std::as_const(m_s.vpnSpeedTests)) {
            const QStringList f = one.split(QLatin1Char('\t'));
            if (f.size() < 5) continue;
            const QDateTime at = QDateTime::fromString(f.at(0), Qt::ISODate);
            l << Rows::Row{.name = QLocale::system().toString(at, QLocale::ShortFormat), .text = f.at(1).isEmpty() ? q("Without the VPN") : f.at(1),
                           .right = QStringLiteral("↓ %1   ↑ %2   %3").arg(mbps(f.at(2).toDouble()), mbps(f.at(3).toDouble()), ms(f.at(4).toDouble())), .tone = f.at(1).isEmpty() ? q("muted") : q("ok"), .dot = true};
        }
        m_past->setRows(l);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Protection (ExpressVPN)

SwitchLine* VpnView::option(QVBoxLayout* into, const QString& setting, const QString& title, const QString& note)
{
    auto* line = new SwitchLine(title, note);
    into->addWidget(line);
    m_options[setting] << line;
    connect(line, &SwitchLine::switched, this, [this, setting](bool on) { m_c->set(setting, on ? q("true") : q("false")); });
    return line;
}

void VpnView::addProtection()
{
    auto* ex = static_cast<ExpressVpn*>(m_c);
    Dashboard* d = addTab(q("protection"), q("shield"), q("Protection"));
    d->add({.id = q("lock"), .name = q("Network Lock"), .usual = QRect(0, 0, 6, 3), .least = QSize(3, 2), .fill = [this](QVBoxLayout* l) {
                l->setSpacing(12);
                option(l, q("networklock"), q("Network Lock"), q("No internet if the VPN drops, so that nothing goes out without it."));
                option(l, q("allowlan"), q("Allow My Own Network"), q("Your server, printers and other devices at home stay reachable."));
                l->addStretch(1);
            }});
    d->add({.id = q("block"), .name = q("Blocking"), .usual = QRect(6, 0, 6, 4), .least = QSize(3, 3), .fill = [this](QVBoxLayout* l) {
                l->setSpacing(10);
                option(l, q("blockAds"), q("Ads"), {});
                option(l, q("blockTrackers"), q("Trackers"), {});
                option(l, q("blockMalicious"), q("Malicious Sites"), {});
                option(l, q("blockAdult"), q("Adult Sites"), {});
                l->addWidget(muted(q("Works while the VPN is on.")));
                l->addStretch(1);
            }});
    d->add({.id = q("split"), .name = q("Split Tunnel"), .usual = QRect(0, 3, 6, 5), .least = QSize(3, 3), .fill = [this, ex](QVBoxLayout* l) {
                option(l, q("splittunnel"), q("Split Tunnel"), q("The programs in this list go around the VPN."));
                m_apps = new QListWidget;
                m_apps->setMinimumHeight(40);
                l->addWidget(m_apps, 1);
                auto* row = new QHBoxLayout;
                auto* add = new QPushButton(q("Add a Program…"));
                m_removeApp = new QPushButton(q("Remove"));
                row->addWidget(add);
                row->addWidget(m_removeApp);
                row->addStretch(1);
                l->addLayout(row);
                m_removeApp->setEnabled(false);
                connect(m_apps, &QListWidget::itemSelectionChanged, this, [this] { m_removeApp->setEnabled(!m_apps->selectedItems().isEmpty()); });
                connect(add, &QPushButton::clicked, this, [this, ex] {
#ifdef Q_OS_WIN
                    const QString start = q("C:/ProgramData/Microsoft/Windows/Start Menu/Programs"), kinds = q("Programs (*.exe *.lnk)");
#else
                    const QString start = q("/usr/bin"), kinds = q("Programs (*)");
#endif
                    const QString path = QFileDialog::getOpenFileName(this, q("Add a Program to Split Tunnel"), start, kinds, nullptr, QFileDialog::DontResolveSymlinks);
                    if (!path.isEmpty()) ex->setApp(path, true);
                });
                connect(m_removeApp, &QPushButton::clicked, this, [this, ex] {
                    if (const QListWidgetItem* i = m_apps->selectedItems().value(0)) ex->setApp(i->data(Qt::UserRole).toString(), false);
                });
            }});
    d->start();
}

// ---------------------------------------------------------------------------------------------------------------
// Account

void VpnView::addAccount()
{
    const bool ex = express();
    Dashboard* d = addTab(q("account"), q("person"), q("Account"));
    d->add({.id = q("account"), .name = q("Account"), .usual = QRect(0, 0, 6, 5), .least = QSize(3, 3), .fill = [this, ex](QVBoxLayout* l) {
                l->setSpacing(10);
                m_accountText = new QLabel;
                m_accountText->setObjectName(q("value"));
                m_accountText->setWordWrap(true);
                l->addWidget(m_accountText);
                m_accountNote = muted({});
                l->addWidget(m_accountNote);
                m_signIn = new QWidget;
                auto* v = new QVBoxLayout(m_signIn);
                v->setContentsMargins(0, 0, 0, 0);
                v->setSpacing(10);
                // Its tool takes an activation code, or a name and password; the first thing that's missing gets the cursor.
                const auto submit = [this] {
                    if (m_c->state().signingIn) return;
                    const QString code = m_code ? m_code->text().trimmed() : QString(), user = m_user->text().trimmed();
                    if (!code.isEmpty()) m_c->signIn({code});
                    else if (user.isEmpty()) (m_code ? m_code : m_user)->setFocus();
                    else if (m_password->text().isEmpty()) m_password->setFocus();
                    else m_c->signIn(m_second ? QStringList{user, m_password->text(), m_second->text().trimmed()} : QStringList{user, m_password->text()});
                };
                auto* f = new QFormLayout;
                f->setHorizontalSpacing(12);
                m_user = new QLineEdit;
                m_password = new QLineEdit;
                m_password->setEchoMode(QLineEdit::Password);
                auto* row = new QHBoxLayout;
                m_signInButton = new QPushButton(q("Sign In"));
                m_signInButton->setObjectName(q("primary"));
                row->addWidget(m_signInButton);
                auto* other = new QToolButton;
                other->setObjectName(q("link"));
                other->setCursor(Qt::PointingHandCursor);
                row->addWidget(other);
                row->addStretch(1);
                if (ex) {
                    m_code = new QLineEdit;
                    m_code->setEchoMode(QLineEdit::Password);
                    m_code->setPlaceholderText(q("From expressvpn.com/setup"));
                    m_user->setPlaceholderText(q("Instead of the code"));
                    f->addRow(q("Activation code"), m_code);
                    f->addRow(q("Email"), m_user);
                    f->addRow(q("Password"), m_password);
                    other->setText(q("Sign In in Its Own Window"));
                    other->setToolTip(q("ExpressVPN's own app opens: it can sign in with the browser too."));
                    connect(other, &QToolButton::clicked, m_c, &VpnClient::startApp);
                    connect(m_code, &QLineEdit::returnPressed, this, submit);
                } else {
                    m_second = new QLineEdit;
                    m_second->setPlaceholderText(q("Only if you turned that on"));
                    f->addRow(q("User name"), m_user);
                    f->addRow(q("Password"), m_password);
                    f->addRow(q("Two-factor code"), m_second);
                    other->setText(q("Create a Free Account"));
                    connect(other, &QToolButton::clicked, this, [] { QDesktopServices::openUrl(QUrl(q("https://windscribe.com/signup"))); });
                    connect(m_second, &QLineEdit::returnPressed, this, submit);
                    connect(static_cast<Windscribe*>(m_c), &Windscribe::codeWanted, m_second, qOverload<>(&QWidget::setFocus));
                }
                v->addLayout(f);
                v->addLayout(row);
                for (QLineEdit* e : {m_user, m_password}) connect(e, &QLineEdit::returnPressed, this, submit);
                connect(m_signInButton, &QPushButton::clicked, this, submit);
                l->addWidget(m_signIn);
                m_signOut = new QPushButton(q("Sign Out…"));
                l->addWidget(m_signOut, 0, Qt::AlignLeft);
                l->addStretch(1);
                connect(m_signOut, &QPushButton::clicked, this, [this] {
                    if (QMessageBox::question(this, m_c->name(), QStringLiteral("Sign out of %1 on this computer? The VPN is disconnected, and you'll need %2 to sign in again.")
                                                                     .arg(m_c->name(), m_code ? q("your activation code, or your email and password,") : q("your user name and password"))) == QMessageBox::Yes)
                        m_c->signOut();
                });
            }});
    d->add({.id = q("about"), .name = QStringLiteral("About %1").arg(m_c->name()), .usual = QRect(6, 0, 6, 5), .least = QSize(3, 2), .fill = [this](QVBoxLayout* l) {
                m_about = new Rows(Rows::Facts);
                l->addWidget(m_about);
                l->addStretch(1);
                auto* row = new QHBoxLayout;
                auto* app = new QPushButton(QStringLiteral("Open Its Window"));
                app->setToolTip(QStringLiteral("%1's own app.").arg(m_c->name()));
                auto* site = new QPushButton(q("My Account"));
                site->setToolTip(q("Opens your account in the browser."));
                row->addWidget(app);
                row->addWidget(site);
                row->addStretch(1);
                l->addLayout(row);
                connect(app, &QPushButton::clicked, m_c, &VpnClient::startApp);
                connect(site, &QPushButton::clicked, this, [this] { QDesktopServices::openUrl(QUrl(m_c->account())); });
            }});
    d->start();
}

void VpnView::showAccount()
{
    const VpnClient::State& s = m_c->state();
    if (m_accountText) {
        const bool in = s.known && s.signedIn;
        m_accountText->setText(!s.installed    ? QStringLiteral("%1 isn't installed on this computer.").arg(m_c->name())
                               : s.signingIn   ? q("Signing in…")
                               : !s.running    ? QStringLiteral("The %1 app isn't running.").arg(m_c->name())
                               : !s.known      ? QStringLiteral("Asking %1…").arg(m_c->name())
                               : s.expired     ? q("Your subscription has ended.")
                               : in            ? QStringLiteral("Signed in to %1.").arg(m_c->name())
                                               : QStringLiteral("Not signed in to %1.").arg(m_c->name()));
        QString note = in ? s.unlimited ? q("Your plan has no data limit.") : s.dataMost > 0 ? q("The free plan: 10 countries, and an amount of data each month.") : QString()
                       : !s.installed || !s.running ? QString()
                                                    : QStringLiteral("What you type goes to %1's own program. " APP_NAME " doesn't keep it.").arg(m_c->name());
        if (!s.error.isEmpty() && !in) note = s.error;
        m_accountNote->setText(note);
        m_accountNote->setVisible(!note.isEmpty());
        m_signIn->setVisible(s.installed && s.running && s.known && !s.signedIn);
        m_signIn->setEnabled(!s.signingIn);
        m_signOut->setVisible(in);
        if (in)
            for (QLineEdit* e : {m_code, m_password, m_second})
                if (e) e->clear();
    }
    if (m_about) {
        QList<Rows::Row> l{{.name = q("On This Computer"), .text = !s.installed ? q("Not installed") : s.version.isEmpty() ? q("Installed") : QStringLiteral("Version %1").arg(s.version)}};
        if (!s.update.isEmpty()) l << Rows::Row{.name = q("Update"), .text = QStringLiteral("%1 is there").arg(s.update), .tone = q("warn")};
        if (s.installed) l << Rows::Row{.name = q("Its App"), .text = s.running ? q("Ready") : q("Not running"), .tone = s.running ? q("ok") : q("warn")};
        l << Rows::Row{.name = q("Locations"), .text = m_c->places().isEmpty() ? q("Not known yet") : QString::number(m_c->places().size())};
        m_about->setRows(l);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Settings

void VpnView::addSettings()
{
    const bool ex = express();
    Dashboard* d = addTab(q("settings"), q("settings"), q("Settings"));
    struct One {
        const char *id, *name, *note;
    };
    static const One forExpress[] = {{"auto", "Automatic", "The one that works best on your network. Recommended."},
                                     {"lightwayudp", "Lightway UDP", "ExpressVPN's own: fast, and it connects quickly."},
                                     {"lightwaytcp", "Lightway TCP", "For networks where the others are blocked."},
                                     {"wireguard", "WireGuard", "Fast, and known from many VPNs."},
                                     {"openvpnudp", "OpenVPN UDP", "Older and slower."},
                                     {"openvpntcp", "OpenVPN TCP", "Older and the slowest; for networks that block a lot."}};
    static const One forWindscribe[] = {{"", "Automatic", "The one Windscribe's own app is set to. Recommended."},
                                        {"wireguard", "WireGuard", "Fast."},
                                        {"ikev2", "IKEv2", "Built into Windows."},
                                        {"udp", "OpenVPN UDP", "Older and slower."},
                                        {"tcp", "OpenVPN TCP", "For networks that block UDP."},
                                        {"stealth", "Stealth", "Looks like an ordinary web page, for networks that block VPNs."},
                                        {"wstunnel", "WStunnel", "The same, over WebSocket."}};
    d->add({.id = q("protocol"), .name = q("Protocol"), .usual = QRect(0, 0, 7, 7), .least = QSize(3, 4), .fill = [this, ex](QVBoxLayout* l) {
                auto* in = new QWidget;
                auto* v = new QVBoxLayout(in);
                v->setContentsMargins(0, 0, 6, 0);
                v->setSpacing(2);
                const auto add = [&](const One& o) {
                    auto* r = new QRadioButton(QString::fromUtf8(o.name));
                    v->addWidget(r);
                    auto* note = muted(QString::fromUtf8(o.note));
                    note->setContentsMargins(24, 0, 0, 6);
                    v->addWidget(note);
                    const QString id = QString::fromUtf8(o.id);
                    m_protocols.insert(id, r);
                    connect(r, &QRadioButton::clicked, this, [this, id] { m_c->set(q("protocol"), id); });
                };
                if (ex)
                    for (const One& o : forExpress) add(o);
                else
                    for (const One& o : forWindscribe) add(o);
                v->addStretch(1);
                l->addWidget(dash::scrolled(in), 1);
                m_again = new QWidget;
                auto* h = new QHBoxLayout(m_again);
                h->setContentsMargins(0, 4, 0, 0);
                h->addWidget(muted(q("Counts from the next connection.")), 1);
                auto* b = new QPushButton(q("Connect Again"));
                h->addWidget(b);
                l->addWidget(m_again);
                m_again->hide();
                connect(b, &QPushButton::clicked, this, [this] { m_c->connectTo(m_c->state().chosen); });
            }});
    if (ex) {
        d->add({.id = q("turbo"), .name = q("Lightway Turbo"), .usual = QRect(7, 0, 5, 2), .least = QSize(3, 2), .fill = [this](QVBoxLayout* l) {
                    option(l, q("lightwayTurbo"), q("Lightway Turbo"), q("Faster downloads, through two tunnels at once."));
                    l->addStretch(1);
                }});
        d->add({.id = q("start"), .name = q("With Windows"), .usual = QRect(7, 2, 5, 2), .least = QSize(3, 2), .fill = [this](QVBoxLayout* l) {
                    option(l, q("autoconnect"), q("Connect When the Computer Starts"), q("Needs “Without Its App” too."));
                    l->addStretch(1);
                }});
        d->add({.id = q("background"), .name = q("Without Its App"), .usual = QRect(7, 4, 5, 3), .least = QSize(3, 2), .fill = [this](QVBoxLayout* l) {
                    l->addWidget(muted(q("ExpressVPN connects only while its app is open. This lets it connect, and stay connected, without.")));
                    auto* row = new QHBoxLayout;
                    auto* on = new QPushButton(q("Allow"));
                    auto* off = new QPushButton(q("Don't Allow"));
                    off->setToolTip(q("If its app is closed, this disconnects the VPN."));
                    row->addWidget(on);
                    row->addWidget(off);
                    row->addStretch(1);
                    l->addLayout(row);
                    l->addStretch(1);
                    connect(on, &QPushButton::clicked, m_c, [this] { static_cast<ExpressVpn*>(m_c)->setBackground(true); });
                    connect(off, &QPushButton::clicked, m_c, [this] { static_cast<ExpressVpn*>(m_c)->setBackground(false); });
                }});
    }
    d->start();
}

// ---------------------------------------------------------------------------------------------------------------
// What the client knows

void VpnView::refresh()
{
    const VpnClient::State& s = m_c->state();
    const QString name = m_c->name();
    // The top
    const QString target = m_c->placeName(s.chosen);
    if (!s.installed)
        m_hero->set(Phase::Off, q("Not Installed"), QStringLiteral("%1's own app does the connecting. Install it, sign in, and this page controls it.").arg(name), express() ? q("Get ExpressVPN") : q("Get Windscribe (Free)"));
    else if (!s.running)
        m_hero->set(Phase::Off, q("Not Protected"), QStringLiteral("The %1 app isn't running. It does the connecting.").arg(name), m_c->app().isEmpty() ? QString() : QStringLiteral("Start %1").arg(name));
    else if (!s.known)
        m_hero->set(s.phase, QStringLiteral("Asking %1…").arg(name), !s.error.isEmpty() ? s.error : s.note);
    else if (!s.signedIn)
        m_hero->set(Phase::Off, q("Not Signed In"), s.error, q("Sign In…"));
    else if (s.expired)
        m_hero->set(Phase::Off, q("Not Protected"), QStringLiteral("Your %1 subscription has ended.").arg(name), q("Open My Account"));
    else if (s.phase == Phase::On)
        m_hero->set(s.phase, q("Protected"), s.note.isEmpty() ? s.error : s.note.left(1).toUpper() + s.note.mid(1));
    else if (s.phase == Phase::Connecting)
        m_hero->set(s.phase, q("Connecting…"), !s.note.isEmpty() ? s.note : target);
    else if (s.phase == Phase::Disconnecting)
        m_hero->set(s.phase, q("Disconnecting…"));
    else if (s.phase == Phase::Interrupted)
        m_hero->set(s.phase, q("Interrupted"), QStringLiteral("The connection dropped. %1 is trying again.").arg(name));
    else
        m_hero->set(Phase::Off, q("Not Protected"), !s.error.isEmpty() ? s.error : s.note);
    m_hero->button()->setEnabled(s.installed);

    const Place chosen = m_c->place(s.chosen), here = m_c->place(s.here);
    if (m_place) m_place->set(chosen.name().isEmpty() ? q("Not known yet") : chosen.name(), chosen.code);
    if (m_smart) m_smart->set(s.smart.isEmpty() ? q("Choose for Me") : m_c->placeName(s.smart));
    if (m_recent) {
        QString last;
        for (const QString& id : recent())
            if (last.isEmpty() && id != s.chosen && id != s.here && !m_c->place(id).country.isEmpty()) last = id;
        m_recent->setProperty("place", last);
        m_recent->set(last.isEmpty() ? q("None yet") : m_c->placeName(last));
        m_recent->setClickable(!last.isEmpty());
        m_recent->setAccent(!last.isEmpty());
    }
    if (m_lock) {
        m_lock->setWhyNot(s.lock == 2 ? q("Set to Always On in Windscribe's own window.") : QString());
        m_lock->setOn(s.lock > 0, s.lock >= 0);
    }
    if (m_data) m_data->set(s.dataLeft, s.dataMost, s.unlimited);
    for (WorldMap* m : {m_map, m_bigMap})
        if (m) m->setHere(s.phase == Phase::On ? here : Place());
    if (m_address) {
        const QHostAddress a(s.address);
        const bool inside = a.isPrivateUse() || a.isInSubnet(QHostAddress(q("100.64.0.0")), 10);   // the VPN's own network, not what the internet sees
        m_address->setLabel(s.addressIsVpn && inside ? q("Address in the VPN") : s.addressIsVpn || s.address.isEmpty() ? q("Your Address") : q("Your Address, Without a VPN"));
        m_address->set(s.address.isEmpty() ? q("Not known yet") : s.address);
        m_protocol->set(s.protocol.isEmpty() ? q("Automatic") : s.protocol);
    }

    // Locations
    for (PlaceList* l : {m_list, m_recentList})
        if (l) l->setState(s.chosen, s.phase == Phase::On ? s.here : QString());
    if (m_list) {
        m_list->setSpecial(m_c->bestId(), m_c->bestName(), s.smart.isEmpty() ? QString() : m_c->placeName(s.smart));
        m_list->setEmptyText(!s.installed ? QStringLiteral("%1 isn't installed on this computer.").arg(name) : !s.running ? QStringLiteral("The %1 app isn't running.").arg(name) : !s.signedIn ? q("Sign in to see the locations.") : q("Asking for the locations…"));
    }

    // Protection, Settings
    for (auto it = m_options.cbegin(); it != m_options.cend(); ++it)
        for (SwitchLine* l : it.value()) l->setOn(s.values.value(it.key()) == QLatin1String("true"), s.values.contains(it.key()));
    for (SwitchLine* l : m_options.value(q("lightwayTurbo"))) {
        const QString protocol = s.values.value(q("protocol"));
        const bool fits = protocol.isEmpty() || protocol == QLatin1String("auto") || protocol == QLatin1String("lightwayudp");
        l->setWhyNot(s.phase != Phase::Off ? q("Disconnect the VPN first.") : !fits ? q("It needs the protocol Automatic or Lightway UDP.") : QString());
        l->setOn(l->isOn(), s.values.contains(q("lightwayTurbo")));
    }
    if (m_apps) {
        QStringList now;
        for (int i = 0; i < m_apps->count(); ++i) now << m_apps->item(i)->data(Qt::UserRole).toString();
        if (now != s.apps) {
            m_apps->clear();
            const QFileIconProvider icons;
            for (const QString& path : s.apps) {
                auto* i = new QListWidgetItem(icons.icon(QFileInfo(path)), QFileInfo(QDir::fromNativeSeparators(path)).completeBaseName(), m_apps);
                i->setData(Qt::UserRole, path);
                i->setToolTip(path);
            }
        }
    }
    if (!m_protocols.isEmpty()) {
        const QString now = s.values.value(q("protocol"));
        for (auto it = m_protocols.cbegin(); it != m_protocols.cend(); ++it) it.value()->setChecked(it.key() == now);
        m_again->setVisible(s.phase == Phase::On && !now.isEmpty() && now != QLatin1String("auto") && !s.protocol.isEmpty()
                            && core::vpn::expressProtocol(now).compare(s.protocol, Qt::CaseInsensitive) != 0 && express());
    }
    showAccount();
    showSpeed();
}
