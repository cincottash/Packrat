#include "VpnView.h"

#include "CardSnap.h"

#include "ActivityLog.h"
#include "Asks.h"
#include "DashParts.h"
#include "Dashboard.h"
#include "Fields.h"
#include "ListTable.h"
#include "MenuHelp.h"
#include "Notice.h"
#include "PageTable.h"
#include "VpnParts.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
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
#include <QPushButton>
#include <QRadioButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QShortcut>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

using namespace vpnparts;
using core::vpn::Phase;
using core::vpn::Place;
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
    if (id == QLatin1String("vpn") || id == QLatin1String("account")) {
        in->addWidget(d);
    } else {
        auto* either = new QStackedWidget;
        auto* why = new Notice;
        either->addWidget(d);
        either->addWidget(why);
        in->addWidget(either);
        m_missing.insert(id, {either, why});
    }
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

bool VpnView::hasCards() const
{
    const QStackedWidget* s = m_missing.value(m_tab).first;
    return !s || s->currentIndex() == 0;
}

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
    for (QLayout* l : std::as_const(m_margins)) l->setContentsMargins(gaps::kCards, gaps::kCards, gaps::kCards, gaps::kCards);   // as on every page
    m_hero->setCompact(height() < 640);                   // in a low window the cards get the room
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
    // Two rows are as high as a card with two lines of text needs, in any font.
    const int lines = PlaceCard(q("A")).minimumSizeHint().height() + 4;
    d->grid()->setRowHeights(qMax(26, (lines + 24 - DashGrid::kGap + 1) / 2), qMax(34, lines / 2 + 14), 2);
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
                lockLine(l)->layout()->setContentsMargins(0, 0, 12, 0);   // (the card's corner is there)
            }, .plain = true});
    d->add({.id = q("map"), .name = q("Map"), .usual = QRect(6, 0, 6, ex ? 9 : 10), .least = QSize(3, 5), .fill = [this](QVBoxLayout* l) {
                m_map = new WorldMap;
                l->addWidget(m_map, 1);
                auto* facts = new QHBoxLayout;
                facts->setSpacing(16);
                m_address = new PlaceCard(q("Address"));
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
                m_log = new ActivityLog;
                m_log->setMinimumHeight(40);
                l->addWidget(m_log, 1);
                setLines(m_lines);
            }, .tip = q("What was done, and what the VPN's own tool said.")});
    connect(d->grid(), &DashGrid::cardClicked, this, [this](const QString& id) {
        const VpnClient::State& s = m_c->state();
        if (id == QLatin1String("location")) showTab(q("locations"));
        const bool smart = id == QLatin1String("smart");
        const QString to = smart ? m_c->bestId() : id == QLatin1String("recent") && m_recent ? m_recent->property("place").toString() : QString();
        if (to.isEmpty()) return;
        if (s.phase == Phase::On && (smart ? s.best : s.here == to)) tell(QStringLiteral("Connected there already: %1.").arg(s.hereName));
        else connectTo(to);
    });
    d->start();
}

void VpnView::setLines(const QStringList& lines)
{
    m_lines = lines;
    if (!m_log) return;
    m_log->setLines(lines);
}

void VpnView::addLine(const QStringList& all, const QString& text, const QString& tone)
{
    m_lines = all;                                         // (for a card that is put there later)
    if (m_log) m_log->add(text, tone);
}

void VpnView::power()
{
    const VpnClient::State& s = m_c->state();
    if (s.starting) return;
    if (s.installed && !s.running && !m_c->app().isEmpty()) return pass([this] { m_c->startAndConnect(); });
    if (!s.installed || !s.running || !s.signedIn || s.expired) {
        act();
        return;
    }
    if (s.phase != Phase::Off) m_c->disconnectNow();
    else if (m_leaving) m_gate({});
    else pass([this] { m_c->connectTo({}); });
}

void VpnView::pass(std::function<void()> go)
{
    if (m_gate && m_c->state().phase == Phase::Off) m_gate(std::move(go));
    else go();
}

void VpnView::setOthers(const QString& names, bool leaving)
{
    if (names == m_others && leaving == m_leaving) return;
    m_others = names;
    m_leaving = leaving;
    refresh();
}

void VpnView::connectTo(const QString& id)
{
    const VpnClient::State& s = m_c->state();
    const QString name = m_c->name();
    if (!s.installed) {
        tell(QStringLiteral("%1 isn't installed on this computer.").arg(name), q("warn"), QStringLiteral("Get %1").arg(name), [this] { act(); });
    } else if (s.known && !s.signedIn) {
        showTab(q("account"));
        for (QLineEdit* e : {m_code, m_user})
            if (e && e->isVisibleTo(this)) {
                e->setFocus();
                break;
            }
        tell(QStringLiteral("Sign in to %1 first.").arg(name), q("warn"));
    } else if (s.expired) {
        tell(QStringLiteral("The %1 subscription has ended.").arg(name), q("warn"), q("Open the Account Page"), [this] { act(); });
    } else {
        pass([this, id, name] {
            m_c->connectTo(id);
            if (!m_c->state().running) tell(QStringLiteral("The %1 app isn't running, and it does the connecting.").arg(name), q("warn"), QStringLiteral("Start %1").arg(name), [this] { m_c->startApp(); });
        });
    }
}

void VpnView::select(const QString& id)
{
    m_c->choose(id);
    if (m_c->state().phase == Phase::On) tell(QStringLiteral("%1 is selected for the next connection.").arg(m_c->placeName(id)), q("ok"), q("Connect Now"), [this, id] { connectTo(id); });
}

void VpnView::act()
{
    const VpnClient::State& s = m_c->state();
    if (!s.installed) QDesktopServices::openUrl(QUrl(m_c->site()));
    else if (s.starting) m_c->stopStarting();
    else if (!s.running) m_c->startApp();
    else if (!s.signedIn) showTab(q("account"));
    else if (s.expired) QDesktopServices::openUrl(QUrl(m_c->account()));
}

QStringList VpnView::recent() const
{
    const auto it = m_s.vpnRecent.find(m_c->key());
    return it == m_s.vpnRecent.end() ? QStringList() : it->second;
}

void VpnView::rememberPlace(const QString& chosen)
{
    // Through the best location: the one that is.
    const QString id = chosen == m_c->bestId() ? m_c->state().here : chosen;
    if (id.isEmpty() || id == m_c->bestId()) return;
    QStringList& l = m_s.vpnRecent[m_c->key()];
    l.removeAll(id);
    l.prepend(id);
    if (l.size() > kRecent) l.resize(kRecent);
    emit settingsChanged();
    showPlaces();
    refresh();
}

void VpnView::forgetPlace(const QString& id)
{
    const QStringList before = recent();
    m_s.vpnRecent[m_c->key()].removeAll(id);
    const auto show = [this] {
        emit settingsChanged();
        showPlaces();
        refresh();
    };
    show();
    tell(QStringLiteral("%1 is out of the recent locations.").arg(m_c->placeName(id)), q("ok"), q("Undo"), [this, before, show] {
        m_s.vpnRecent[m_c->key()] = before;
        show();
    });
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
    const auto takes = [this](PlaceList* l) {
        connect(l, &PlaceList::connectWanted, this, &VpnView::connectTo);
        connect(l, &PlaceList::chooseWanted, this, &VpnView::select);
        connect(l, &PlaceList::disconnectWanted, m_c, &VpnClient::disconnectNow);
        connect(l, &PlaceList::copied, this, [this] { tell(q("The name is copied."), q("ok")); });
        connect(l, &PlaceList::refused, this, [this](const QString& why, bool paid) {
            if (paid) tell(why, q("warn"), q("Open the Account Page"), [this] { QDesktopServices::openUrl(QUrl(m_c->account())); });
            else tell(why, q("warn"));
        });
    };
    d->add({.id = q("list"), .name = q("All Locations"), .usual = QRect(0, 0, 5, 9), .least = QSize(3, 4), .fill = [this, takes](QVBoxLayout* l) {
                auto* in = new QWidget;
                auto* v = new QVBoxLayout(in);
                v->setContentsMargins(0, 0, 0, 0);
                auto* row = new QHBoxLayout;
                row->setSpacing(8);
                m_search = new QLineEdit;
                m_search->setPlaceholderText(q("Search for a Country or a City"));
                m_search->setClearButtonEnabled(true);
                row->addWidget(m_search, 1);
                m_only = new QPushButton;                  // a dot of the map was clicked: its locations only
                m_only->setToolTip(q("Show all locations again"));
                m_only->hide();
                row->addWidget(m_only);
                v->addLayout(row);
                m_list = new PlaceList;
                v->addWidget(m_list, 1);
                m_noPlaces = new Notice;
                m_places = new QStackedWidget;
                m_places->addWidget(in);
                m_places->addWidget(m_noPlaces);
                l->addWidget(m_places, 1);
                connect(m_search, &QLineEdit::textChanged, m_list, &PlaceList::find);
                connect(m_only, &QPushButton::clicked, this, [this] {
                    m_list->showOnly({}, {});
                    showPlaces();
                });
                takes(m_list);
            }});
    d->add({.id = q("map"), .name = q("Map"), .usual = QRect(5, 0, 7, 6), .least = QSize(3, 3), .fill = [this](QVBoxLayout* l) {
                m_bigMap = new WorldMap;
                l->addWidget(m_bigMap, 1);
                connect(m_bigMap, &WorldMap::chosen, this, [this](const QStringList& ids, const QString& name) {
                    if (m_list) m_list->showOnly(ids, name);
                    showPlaces();
                });
            }});
    d->add({.id = q("recent"), .name = q("Recent Locations"), .usual = QRect(5, 6, 7, 3), .least = QSize(3, 2), .fill = [this, takes](QVBoxLayout* l) {
                m_recentList = new PlaceList;
                m_recentList->setFlat(true);
                m_recentList->setRemovable(true);
                m_recentList->setEmptyText(q("No Recent Locations\n\nThe ones you connect to are kept here."));
                l->addWidget(m_recentList, 1);
                takes(m_recentList);
                connect(m_recentList, &PlaceList::removeWanted, this, &VpnView::forgetPlace);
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
        m_only->setMaximumHeight(m_search->sizeHint().height());   // (the list below stays where it is)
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
                l->setSpacing(14);
                m_figures = new Figures;
                l->addWidget(m_figures);
                auto* under = new QHBoxLayout;
                under->setSpacing(12);
                m_test = new QPushButton(q("Start"));
                m_test->setObjectName(q("primary"));
                under->addWidget(m_test, 0, Qt::AlignVCenter);
                m_testing = muted({});
                under->addWidget(m_testing, 1);
                l->addLayout(under);
                l->addStretch(1);
                connect(m_test, &QPushButton::clicked, this, [ex] {
                    if (ex->isTesting()) ex->stopTest();
                    else ex->testSpeed();
                });
            }});
    d->add({.id = q("past"), .name = q("Earlier Tests"), .usual = QRect(0, 3, 12, 5), .least = QSize(4, 2), .fill = [this](QVBoxLayout* l) {
                m_past = pagetable::table(this, {q("When"), q("Connection"), q("Download"), q("Upload"), q("Reaction Time")}, &m_pastModel);
                m_past->setColumns({q("vpn_tests"), {170, 240, 130, 130, 140}, 1, 150, 50, 0, Qt::DescendingOrder, {0, 110, 0, 0, 0}, {4, 3}}, &m_s.listStates[q("vpn_tests")], &m_s.tablesKeepWidths);
                m_past->setItemDelegateForColumn(1, new pagetable::DotDelegate(m_past));
                m_past->setMinimumHeight(60);
                connect(m_past, &ListTable::columnsChanged, this, &VpnView::settingsChanged);
                m_noTests = new pagetable::EmptyText(m_past);
                l->addWidget(m_past, 1);
                auto* gone = new QShortcut(QKeySequence(Qt::Key_Delete), m_past);
                gone->setContext(Qt::WidgetShortcut);
                connect(gone, &QShortcut::activated, this, [this] { removeTests(pagetable::selectedIds(m_past)); });
                m_past->setContextMenuPolicy(Qt::CustomContextMenu);
                connect(m_past, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
                    const int row = m_past->rowAt(pos.y());
                    if (row < 0) return;
                    if (!m_past->selectionModel()->isRowSelected(row, {})) m_past->selectRow(row);
                    const QStringList chosen = pagetable::selectedIds(m_past);
                    auto* m = new QMenu(m_past);
                    m->setAttribute(Qt::WA_DeleteOnClose);
                    m->addAction(q("Copy"), this, [this, chosen] {
                        QStringList lines;
                        for (int r = 0; r < m_pastModel->rowCount(); ++r) {
                            if (!chosen.contains(m_pastModel->item(r, 0)->data(pagetable::kIdRole).toString())) continue;
                            QStringList cells;
                            for (int c = 0; c < m_pastModel->columnCount(); ++c) cells << (c > 1 ? m_pastModel->horizontalHeaderItem(c)->text() + QLatin1Char(' ') : QString()) + m_pastModel->item(r, c)->text();
                            lines << cells.join(QStringLiteral(", "));
                        }
                        QApplication::clipboard()->setText(lines.join(QLatin1Char('\n')));
                        tell(lines.size() == 1 ? q("The test is copied.") : q("The tests are copied."), q("ok"));
                    });
                    m->addSeparator();
                    QAction* one = m->addAction(q("Remove"), this, [this, chosen] { removeTests(chosen); });
                    one->setShortcut(QKeySequence(Qt::Key_Delete));   // (shown; the list's own does it)
                    one->setShortcutContext(Qt::WidgetShortcut);
                    m->addAction(q("Remove All"), this, [this] { removeTests(m_s.vpnSpeedTests); });
                    m->popup(m_past->viewport()->mapToGlobal(pos));
                });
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

void VpnView::removeTests(const QStringList& which)
{
    if (which.isEmpty()) return;
    const QStringList before = m_s.vpnSpeedTests;
    m_s.vpnSpeedTests.removeIf([&which](const QString& one) { return which.contains(one); });
    const auto show = [this] {
        emit settingsChanged();
        showSpeed();
    };
    show();
    tell(which.size() == 1 ? q("The test is removed.") : QStringLiteral("%1 tests are removed.").arg(which.size()), q("ok"), q("Undo"), [this, before, show] {
        m_s.vpnSpeedTests = before;
        show();
    });
}

void VpnView::showSpeed()
{
    if (!express()) return;
    auto* ex = static_cast<ExpressVpn*>(m_c);
    const core::vpn::Speed& v = ex->speed();
    const VpnClient::State& s = m_c->state();
    if (m_figures) {
        const bool on = ex->isTesting();
        m_figures->set({{mbps(v.down), q("Download"), v.down >= 0 ? q("ok") : QString()}, {mbps(v.up), q("Upload"), v.up >= 0 ? q("accent") : QString()}, {ms(v.latency), q("Reaction Time")}, {ms(v.jitter), q("Jitter")},
                        {v.loss < 0 ? q("–") : QStringLiteral("%1%").arg(QLocale::system().toString(v.loss, 'g', 3)), q("Lost Packets")}});
        m_test->setText(on ? q("Stop") : v.down >= 0 ? q("Test Again") : q("Start"));
        m_test->setEnabled(s.installed);
        const QString way = s.phase == Phase::On ? QStringLiteral("through the VPN (%1)").arg(s.hereName) : q("without the VPN, which is off");
        const QString rated = v.rating.isEmpty() ? QString() : QStringLiteral("ExpressVPN rates this “%1”. ").arg(v.rating);
        fields::say(m_testing, on ? v.doing.isEmpty() ? q("Testing…") : v.doing : !v.error.isEmpty() ? v.error : rated + QStringLiteral("Measures your connection as it is now, %1. It downloads and uploads for about half a minute.").arg(way),
                    !on && !v.error.isEmpty() ? q("err") : QString());
    }
    if (m_past) {
        QList<QList<QStandardItem*>> rows;
        for (const QString& one : std::as_const(m_s.vpnSpeedTests)) {
            const QStringList f = one.split(QLatin1Char('\t'));
            if (f.size() < 5) continue;
            const QDateTime at = QDateTime::fromString(f.at(0), Qt::ISODate);
            QStandardItem* when = pagetable::cell(QLocale::system().toString(at, QLocale::ShortFormat), at);
            when->setData(one, pagetable::kIdRole);
            QStandardItem* where = pagetable::cell(f.at(1).isEmpty() ? q("Without the VPN") : f.at(1));
            where->setData(f.at(1).isEmpty() ? q("muted") : q("ok"), pagetable::kToneRole);
            rows << QList<QStandardItem*>{when, where, pagetable::cell(mbps(f.at(2).toDouble()), f.at(2).toDouble()), pagetable::cell(mbps(f.at(3).toDouble()), f.at(3).toDouble()), pagetable::cell(ms(f.at(4).toDouble()), f.at(4).toDouble())};
        }
        const bool empty = rows.isEmpty();
        pagetable::refill(m_past, m_pastModel, rows);
        m_noTests->show(q("No Tests Yet\n\nThe results of your tests are kept here."), empty);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Protection (ExpressVPN)

SwitchLine* VpnView::option(QVBoxLayout* into, const QString& setting, const QString& title, const QString& note)
{
    auto* line = new SwitchLine(title, note);
    line->layout()->setContentsMargins(0, 0, 0, 0);
    into->addWidget(line);
    m_options[setting] << line;
    connect(line, &SwitchLine::switched, this, [this, setting](bool on) {
        if (setting == ExpressVpn::backgroundKey()) static_cast<ExpressVpn*>(m_c)->setBackground(on);
        else m_c->set(setting, on ? q("true") : q("false"));
    });
    return line;
}

SwitchLine* VpnView::lockLine(QVBoxLayout* into)
{
    auto* line = new SwitchLine(m_c->lockName(), q("No internet if the VPN drops"));
    into->addWidget(line, 1);
    m_locks << line;
    connect(line, &SwitchLine::switched, m_c, &VpnClient::setLock);
    return line;
}

void VpnView::addProtection()
{
    auto* ex = static_cast<ExpressVpn*>(m_c);
    Dashboard* d = addTab(q("protection"), q("shield"), q("Protection"));
    d->add({.id = q("lock"), .name = q("Network Lock"), .usual = QRect(0, 0, 6, 3), .least = QSize(3, 2), .fill = [this](QVBoxLayout* l) {
                l->setSpacing(12);
                option(l, q("networklock"), q("Network Lock"), q("No internet if the VPN drops, so that nothing goes out without it."))->dropTitle();
                option(l, q("allowlan"), q("Allow the Home Network"), q("The server, printers and other devices at home stay reachable."));
                l->addStretch(1);
            }});
    d->add({.id = q("block"), .name = q("Blocking"), .usual = QRect(6, 0, 6, 4), .least = QSize(3, 3), .fill = [this](QVBoxLayout* l) {
                l->setSpacing(10);
                option(l, q("blockAds"), q("Ads"), {});
                option(l, q("blockTrackers"), q("Trackers"), {});
                option(l, q("blockMalicious"), q("Malicious Sites"), {});
                option(l, q("blockAdult"), q("Adult Sites"), {});
                l->addWidget(muted(q("These work while the VPN is on.")));
                l->addStretch(1);
            }});
    d->add({.id = q("split"), .name = q("Split Tunnel"), .usual = QRect(0, 3, 6, 5), .least = QSize(3, 3), .fill = [this, ex](QVBoxLayout* l) {
                l->setSpacing(10);
                option(l, q("splittunnel"), q("Split Tunnel"), q("The programs in this list go around the VPN."))->dropTitle();
                m_apps = new QListWidget;
                m_apps->setMinimumHeight(40);
                m_apps->setAccessibleName(q("Programs That Go Around the VPN"));
                m_noApps = new pagetable::EmptyText(m_apps);
                l->addWidget(m_apps, 1);
                auto* row = new QHBoxLayout;
                row->setSpacing(8);
                auto* add = new QPushButton(q("Add a Program…"));
                m_removeApp = new QPushButton(q("Remove"));
                m_removeApp->setToolTip(q("Choose a program in the list first."));
                row->addWidget(add);
                row->addWidget(m_removeApp);
                row->addStretch(1);
                l->addLayout(row);
                m_removeApp->setEnabled(false);
                connect(m_apps, &QListWidget::itemSelectionChanged, this, [this] {
                    const bool one = !m_apps->selectedItems().isEmpty();
                    m_removeApp->setEnabled(one);
                    m_removeApp->setToolTip(one ? q("It goes through the VPN again.") : q("Choose a program in the list first."));
                });
                const auto open = [this, ex] {
#ifdef Q_OS_WIN
                    const QString start = q("C:/ProgramData/Microsoft/Windows/Start Menu/Programs"), kinds = q("Programs (*.exe *.lnk)");
#else
                    const QString start = q("/usr/bin"), kinds = q("Programs (*)");
#endif
                    const QString path = QFileDialog::getOpenFileName(this, q("Add a Program to Split Tunnel"), start, kinds, nullptr, QFileDialog::DontResolveSymlinks);
                    if (!path.isEmpty()) ex->setApp(path, true);
                };
                const auto remove = [this, ex] {
                    const QListWidgetItem* i = m_apps->selectedItems().value(0);
                    if (!i) return;
                    const QString path = i->data(Qt::UserRole).toString(), name = i->text();
                    ex->setApp(path, false);
                    tell(QStringLiteral("%1 goes through the VPN again.").arg(name), q("ok"), q("Undo"), [ex, path] { ex->setApp(path, true); });
                };
                connect(add, &QPushButton::clicked, this, open);
                connect(m_removeApp, &QPushButton::clicked, this, remove);
                auto* gone = new QShortcut(QKeySequence(Qt::Key_Delete), m_apps);
                gone->setContext(Qt::WidgetShortcut);
                connect(gone, &QShortcut::activated, this, remove);
                m_apps->setContextMenuPolicy(Qt::CustomContextMenu);
                connect(m_apps, &QWidget::customContextMenuRequested, this, [this, open, remove](const QPoint& pos) {
                    auto* m = new QMenu(m_apps);
                    m->setAttribute(Qt::WA_DeleteOnClose);
                    m->setToolTipsVisible(true);
                    if (const QListWidgetItem* i = m_apps->itemAt(pos)) {
                        const QString path = i->data(Qt::UserRole).toString(), folder = QFileInfo(QDir::fromNativeSeparators(path)).absolutePath();
                        menus::setAvailable(m->addAction(q("Show in Folder"), this, [folder] { QDesktopServices::openUrl(QUrl::fromLocalFile(folder)); }), QFileInfo::exists(folder), q("Its folder isn't there any more."));
                        m->addAction(q("Copy Path"), this, [this, path] {
                            QApplication::clipboard()->setText(path);
                            tell(q("The path is copied."), q("ok"));
                        });
                        m->addSeparator();
                        QAction* off = m->addAction(q("Remove"), this, remove);
                        off->setShortcut(QKeySequence(Qt::Key_Delete));   // (shown; the list's own does it)
                        off->setShortcutContext(Qt::WidgetShortcut);
                        m->addSeparator();
                    }
                    m->addAction(q("Add a Program…"), this, open);
                    m->popup(m_apps->viewport()->mapToGlobal(pos));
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
    d->add({.id = q("account"), .name = q("Account"), .usual = QRect(0, 0, 6, 3), .least = QSize(3, 3), .fill = [this, ex](QVBoxLayout* l) {
                l->setSpacing(6);
                m_accountText = new QLabel;
                m_accountText->setObjectName(q("value"));
                m_accountText->setWordWrap(true);
                l->addWidget(m_accountText);
                m_accountNote = muted({});
                l->addWidget(m_accountNote);
                l->addSpacing(6);
                m_signIn = new QWidget;
                auto* v = new QVBoxLayout(m_signIn);
                v->setContentsMargins(0, 0, 0, 0);
                v->setSpacing(10);
                m_form = new QFormLayout;
                m_form->setHorizontalSpacing(12);
                m_form->setVerticalSpacing(8);
                m_user = new QLineEdit;
                m_password = new QLineEdit;
                m_password->setEchoMode(QLineEdit::Password);
                auto* row = new QHBoxLayout;
                row->setSpacing(8);
                m_signInButton = new QPushButton(q("Sign In"));
                m_signInButton->setObjectName(q("primary"));
                row->addWidget(m_signInButton);
                auto* other = new QToolButton;
                other->setObjectName(q("link"));
                other->setCursor(Qt::PointingHandCursor);
                row->addWidget(other);
                row->addStretch(1);
                if (ex) {
                    m_way = new QComboBox;
                    m_way->addItems({q("Activation Code"), q("Email and Password")});
                    m_code = new QLineEdit;                // (to be read: it is long, and typed or pasted once)
                    m_code->setPlaceholderText(q("From expressvpn.com/setup"));
                    m_form->addRow(q("Sign In With"), m_way);
                    m_form->addRow(q("Activation Code"), m_code);
                    m_form->addRow(q("Email"), m_user);
                    m_form->addRow(q("Password"), m_password);
                    const auto show = [this] {
                        const bool code = m_way->currentIndex() == 0;
                        m_form->setRowVisible(m_code, code);
                        m_form->setRowVisible(m_user, !code);
                        m_form->setRowVisible(m_password, !code);
                        fields::say(m_wrong, {});
                        for (QLineEdit* e : {m_code, m_user, m_password}) fields::mark(e, false);
                    };
                    m_wrong = new QLabel;
                    connect(m_way, &QComboBox::currentIndexChanged, this, show);
                    show();
                    other->setText(q("Use ExpressVPN's Window"));
                    other->setToolTip(q("Opens ExpressVPN's own app: it can sign in with the browser too."));
                    connect(other, &QToolButton::clicked, m_c, &VpnClient::openApp);
                } else {
                    m_wrong = new QLabel;
                    m_second = new QLineEdit;
                    m_second->setPlaceholderText(q("Only If You Turned It On"));
                    m_form->addRow(q("User Name"), m_user);
                    m_form->addRow(q("Password"), m_password);
                    m_form->addRow(q("Two-Factor Code"), m_second);
                    other->setText(q("Create a Free Account"));
                    other->setToolTip(q("Opens Windscribe's page in the browser."));
                    connect(other, &QToolButton::clicked, this, [] { QDesktopServices::openUrl(QUrl(q("https://windscribe.com/signup"))); });
                    connect(static_cast<Windscribe*>(m_c), &Windscribe::codeWanted, m_second, qOverload<>(&QWidget::setFocus));
                }
                m_wrong->setWordWrap(true);
                m_wrong->setMinimumHeight(m_wrong->fontMetrics().height());   // (its place is there before it says anything)
                v->addLayout(m_form);
                v->addLayout(row);
                v->addWidget(m_wrong);
                for (QLineEdit* e : {m_code, m_user, m_password, m_second})
                    if (e) connect(e, &QLineEdit::returnPressed, this, &VpnView::signIn);
                connect(m_signInButton, &QPushButton::clicked, this, &VpnView::signIn);
                l->addWidget(m_signIn);
                m_signOut = new QPushButton(q("Sign Out…"));
                l->addWidget(m_signOut, 0, Qt::AlignLeft);
                l->addStretch(1);
                connect(m_signOut, &QPushButton::clicked, this, [this] {
                    if (asks::sure(this, {QStringLiteral("Sign out of %1 on this computer?").arg(m_c->name()),
                                          QStringLiteral("This also disconnects the VPN. Signing in again takes %1.").arg(m_code ? q("the activation code, or the email and password") : q("the user name and password")),
                                          q("Sign Out"), true, m_c->name()}))
                        m_c->signOut();
                });
            }});
    d->add({.id = q("about"), .name = QStringLiteral("About %1").arg(m_c->name()), .usual = QRect(6, 0, 6, 3), .least = QSize(3, 2), .fill = [this](QVBoxLayout* l) {
                m_about = new Rows(Rows::Facts);
                l->addWidget(m_about);
                l->addSpacing(8);
                auto* row = new QHBoxLayout;
                row->setSpacing(8);
                m_openApp = new QPushButton;
                auto* site = new QPushButton(q("Account Page"));
                site->setToolTip(q("Opens the account in the browser."));
                row->addWidget(m_openApp);
                row->addWidget(site);
                row->addStretch(1);
                l->addLayout(row);
                l->addStretch(1);
                connect(m_openApp, &QPushButton::clicked, this, [this] {
                    if (m_c->state().installed) m_c->openApp();
                    else act();
                });
                connect(site, &QPushButton::clicked, this, [this] { QDesktopServices::openUrl(QUrl(m_c->account())); });
            }});
    d->start();
}

void VpnView::signIn()
{
    if (m_c->state().signingIn) return;
    const bool code = m_way && m_way->currentIndex() == 0;
    const QString user = m_user->text().trimmed();
    if (code && m_code->text().trimmed().isEmpty()) wrong(q("Type the activation code first."), m_code);
    else if (code) m_c->signIn({m_code->text().trimmed()});
    else if (user.isEmpty()) wrong(m_way ? q("Type the email first.") : q("Type the user name first."), m_user);
    else if (m_password->text().isEmpty()) wrong(q("Type the password first."), m_password);
    else m_c->signIn(m_second ? QStringList{user, m_password->text(), m_second->text().trimmed()} : QStringList{user, m_password->text()});
}

void VpnView::wrong(const QString& text, QLineEdit* field) { fields::wrong(m_wrong, text, field); }

void VpnView::showAccount()
{
    const VpnClient::State& s = m_c->state();
    if (m_accountText) {
        const bool in = s.known && s.signedIn;
        m_accountText->setText(!s.installed    ? QStringLiteral("%1 isn't installed on this computer.").arg(m_c->name())
                               : s.signingIn   ? q("Signing in…")
                               : s.starting    ? QStringLiteral("Starting %1…").arg(m_c->name())
                               : !s.running    ? QStringLiteral("The %1 app isn't running.").arg(m_c->name())
                               : !s.known      ? QStringLiteral("Asking %1…").arg(m_c->name())
                               : s.expired     ? q("The subscription has ended.")
                               : in            ? QStringLiteral("Signed in to %1.").arg(m_c->name())
                                               : QStringLiteral("Not signed in to %1.").arg(m_c->name()));
        const QString note = !s.installed ? QStringLiteral("Its own app does the connecting. Install it and sign in, and this page controls it.")
                             : !s.running ? q("It does the connecting, and it tells who is signed in.")
                             : in         ? s.unlimited ? q("The plan has no data limit.") : s.dataMost > 0 ? q("The free plan: 10 countries, and an amount of data each month.") : QString()
                                          : QStringLiteral("What you type goes to %1's own program. " APP_NAME " doesn't keep it.").arg(m_c->name());
        m_accountNote->setText(note);
        m_accountNote->setVisible(!note.isEmpty());
        m_signIn->setVisible(s.installed && s.running && s.known && !s.signedIn);
        m_signIn->setEnabled(!s.signingIn);
        // The form needs more room than "Signed in".
        const int rows = s.installed && s.running && s.known && !s.signedIn ? 5 : 3;
        DashGrid* g = m_boards.at(int(m_tabs.indexOf(q("account"))))->grid();
        g->setUsual(q("account"), QRect(0, 0, 6, rows));
        g->setUsual(q("about"), QRect(6, 0, 6, rows));
        m_signInButton->setText(s.signingIn ? q("Signing In…") : q("Sign In"));
        m_signOut->setVisible(in);
        if (s.signingIn) {
            m_tried = true;
            fields::say(m_wrong, {});
        } else if (std::exchange(m_tried, false) && !in && !s.error.isEmpty()) {
            wrong(s.error, m_way && m_way->currentIndex() == 0 ? m_code : m_password);
        }
        if (in)
            for (QLineEdit* e : {m_code, m_password, m_second})
                if (e) e->clear();
    }
    if (m_about) {
        const QString name = m_c->name();
        QList<Rows::Row> l{{.name = q("On This Computer"), .text = !s.installed ? q("Not Installed") : s.version.isEmpty() ? q("Installed") : QStringLiteral("Version %1").arg(s.version)}};
        if (!s.update.isEmpty()) l << Rows::Row{.name = q("Update"), .text = QStringLiteral("Version %1").arg(s.update), .tone = q("warn")};
        if (s.installed) l << Rows::Row{.name = QStringLiteral("%1 App").arg(name), .text = s.starting ? q("Starting…") : s.running ? q("Ready") : q("Not Running"), .tone = s.running ? q("ok") : q("warn")};
        l << Rows::Row{.name = q("Locations"), .text = m_c->places().isEmpty() ? q("–") : QString::number(m_c->places().size())};
        m_about->setRows(l);
        const bool can = !s.installed || !m_c->app().isEmpty() || m_c->isSample();
        m_openApp->setText((s.installed ? QStringLiteral("Open %1") : QStringLiteral("Get %1")).arg(name));
        m_openApp->setEnabled(can);
        m_openApp->setToolTip(!can ? QStringLiteral("The %1 app wasn't found in its usual folder.").arg(name) : s.installed ? QStringLiteral("%1's own window.").arg(name) : q("Opens its download page in the browser."));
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
                                     {"lightwayudp", "Lightway UDP", "Made by ExpressVPN: fast, and it connects quickly."},
                                     {"lightwaytcp", "Lightway TCP", "For networks where the others are blocked."},
                                     {"wireguard", "WireGuard", "Fast, and known from many VPNs."},
                                     {"openvpnudp", "OpenVPN UDP", "Older and slower."},
                                     {"openvpntcp", "OpenVPN TCP", "Older and the slowest; for networks that block a lot."}};
    static const One forWindscribe[] = {{"", "Automatic", "The one that is set in Windscribe's own window. Recommended."},
                                        {"wireguard", "WireGuard", "Fast."},
                                        {"ikev2", "IKEv2", "Built into Windows."},
                                        {"udp", "OpenVPN UDP", "Older and slower."},
                                        {"tcp", "OpenVPN TCP", "For networks that block UDP."},
                                        {"stealth", "Stealth", "Looks like an ordinary web page, for networks that block VPNs."},
                                        {"wstunnel", "WStunnel", "The same, over WebSocket."}};
    d->add({.id = q("protocol"), .name = q("Protocol"), .usual = QRect(0, 0, 7, 6), .least = QSize(3, 4), .fill = [this, ex](QVBoxLayout* l) {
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
                h->addWidget(muted(q("Used from the next connection on.")), 1);
                auto* b = new QPushButton(q("Connect Again"));
                h->addWidget(b);
                l->addWidget(m_again);
                m_again->hide();
                connect(b, &QPushButton::clicked, this, [this] { connectTo(m_c->state().best ? m_c->bestId() : m_c->state().here); });
            }});
    if (ex) {
        d->add({.id = q("turbo"), .name = q("Lightway Turbo"), .usual = QRect(7, 0, 5, 2), .least = QSize(3, 2), .fill = [this](QVBoxLayout* l) {
                    option(l, q("lightwayTurbo"), q("Lightway Turbo"), q("Faster downloads, through two tunnels at once."))->dropTitle();
                    l->addStretch(1);
                }});
        d->add({.id = q("start"), .name = q("With Windows"), .usual = QRect(7, 2, 5, 2), .least = QSize(3, 2), .fill = [this](QVBoxLayout* l) {
                    option(l, q("autoconnect"), q("Connect When the Computer Starts"), q("Needs the card “Without Its App” too."));
                    l->addStretch(1);
                }});
        d->add({.id = q("background"), .name = q("Without Its App"), .usual = QRect(7, 4, 5, 2), .least = QSize(3, 2), .fill = [this](QVBoxLayout* l) {
                    option(l, ExpressVpn::backgroundKey(), q("Connect Without Its App"), q("Lets ExpressVPN connect, and stay connected, while its app is closed."))->dropTitle();
                    l->addStretch(1);
                }});
    } else {
        d->add({.id = q("lock"), .name = m_c->lockName(), .usual = QRect(7, 0, 5, 2), .least = QSize(3, 2), .fill = [this](QVBoxLayout* l) {
                    lockLine(l)->layout()->setContentsMargins(0, 0, 0, 0);
                    l->addStretch(1);
                }});
        d->add({.id = q("app"), .name = q("More Settings"), .usual = QRect(7, 2, 5, 2), .least = QSize(3, 2), .fill = [this](QVBoxLayout* l) {
                    auto* row = new QHBoxLayout;
                    row->setSpacing(12);
                    row->addWidget(muted(q("Everything else is set in Windscribe's own window.")), 1);
                    auto* open = new QPushButton(q("Open Windscribe"));
                    row->addWidget(open);
                    l->addLayout(row);
                    l->addStretch(1);
                    connect(open, &QPushButton::clicked, m_c, &VpnClient::openApp);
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
    // The top. (The line under the words always says something once the VPN has answered, so nothing below moves.)
    const QString target = m_c->placeName(s.chosen);
    const auto capital = [](const QString& t) { return t.left(1).toUpper() + t.mid(1); };
    Hero::Says top{.phase = Phase::Off, .text = q("Not Protected"), .open = true};
    if (!s.installed) {
        top = {.text = q("Not Installed"), .hint = QStringLiteral("%1's own app does the connecting. Install it and sign in, and this page controls it.").arg(name), .action = express() ? q("Get ExpressVPN") : q("Get Windscribe")};
    } else if (s.starting) {
        top = {.phase = Phase::Connecting, .text = QStringLiteral("Starting %1…").arg(name),
               .hint = (QuietStart::isQuiet(m_c->program()) ? q("It starts in the background. That can take up to %1 seconds.") : q("Its window opens too. That can take up to %1 seconds.")).arg(QuietStart::seconds()), .action = q("Stop Waiting")};
    } else if (!s.running) {
        top.hint = !s.error.isEmpty() ? s.error : QStringLiteral("The %1 app isn't running, and it does the connecting.").arg(name);
        top.bad = !s.error.isEmpty();
        if (!m_c->app().isEmpty()) top.action = QStringLiteral("Start %1").arg(name);
    } else if (!s.known) {
        top = {.phase = s.phase, .text = QStringLiteral("Asking %1…").arg(name), .hint = !s.error.isEmpty() ? s.error : s.note, .bad = !s.error.isEmpty()};
    } else if (s.silent) {                                 // (neither "Protected" nor "Not Protected": it isn't known)
        top = {.phase = Phase::Interrupted, .text = q("No Answer"), .hint = s.error, .bad = true};
    } else if (!s.signedIn) {
        top = {.text = q("Not Signed In"), .hint = QStringLiteral("%1 connects once you're signed in.").arg(name), .action = q("Sign In…")};
    } else if (s.expired) {
        top.hint = QStringLiteral("The %1 subscription has ended.").arg(name);
        top.action = q("Open the Account Page");
    } else {
        top.phase = s.phase;
        top.open = s.phase == Phase::Off;
        switch (s.phase) {
        case Phase::On:
            top.text = q("Protected");
            top.hint = s.hereName.isEmpty() ? target : s.hereName;
            break;
        case Phase::Connecting:
            top.text = q("Connecting…");
            top.hint = m_c->placeName(m_c->goingTo());
            break;
        case Phase::Disconnecting:
            top.text = q("Disconnecting…");
            top.hint = s.hereName.isEmpty() ? target : s.hereName;
            break;
        case Phase::Interrupted:
            top.text = q("Interrupted");
            top.hint = QStringLiteral("The connection dropped. %1 is trying again.").arg(name);
            break;
        case Phase::Off:
            if (m_leaving) {
                top = {.phase = Phase::Connecting, .text = q("Connecting…"), .hint = QStringLiteral("Disconnecting %1 first.").arg(m_others)};
            } else if (!m_others.isEmpty()) {              // (not "Not Protected": that other one does it)
                top.text = QStringLiteral("%1 Is Off").arg(name);
                top.hint = QStringLiteral("%1 is on.").arg(m_others);
                top.open = false;
            } else {
                top.hint = target.isEmpty() ? QString() : QStringLiteral("Connects to %1").arg(target);
            }
            break;
        }
        if (!s.note.isEmpty()) top.hint = capital(s.note);
        if (!s.error.isEmpty() && s.phase != Phase::Connecting && s.phase != Phase::Disconnecting && !m_leaving) {
            top.hint = s.error;
            top.bad = true;
        }
    }
    m_hero->set(top);
    m_hero->button()->setEnabled(s.installed);
    for (const auto& [either, why] : std::as_const(m_missing)) {
        either->setCurrentIndex(s.installed ? 0 : 1);
        if (!s.installed) why->say(QStringLiteral("%1 Isn't Installed").arg(name), QStringLiteral("Its own app does the connecting. Install it and sign in, and this page controls it."), {{express() ? q("Get ExpressVPN") : q("Get Windscribe"), [this] { act(); }, q("Opens its download page in the browser.")}});
    }

    const Place chosen = m_c->place(s.chosen), here = m_c->place(s.here);
    if (m_place) m_place->set(chosen.name().isEmpty() ? q("–") : chosen.name(), chosen.code);
    if (m_smart) m_smart->set(s.smart.isEmpty() ? q("Choose for Me") : m_c->placeName(s.smart));
    if (m_recent) {
        // The one before; with only one so far, that one.
        QString last, only;
        for (const QString& id : recent()) {
            if (m_c->place(id).country.isEmpty()) continue;
            if (only.isEmpty()) only = id;
            if (last.isEmpty() && id != s.chosen && id != s.here) last = id;
        }
        if (last.isEmpty()) last = only;
        m_recent->setProperty("place", last);
        m_recent->set(last.isEmpty() ? q("None Yet") : m_c->placeName(last));
        m_recent->setClickable(!last.isEmpty());
        m_recent->setAccent(!last.isEmpty());
    }
    for (SwitchLine* l : std::as_const(m_locks)) {
        l->setWhyNot(s.lock == 2 ? q("Set to Always On in Windscribe's own window.") : QString());
        l->setOn(s.lock > 0, s.lock >= 0);
    }
    if (m_data) m_data->set(s.dataLeft, s.dataMost, s.unlimited);
    for (WorldMap* m : {m_map, m_bigMap})
        if (m) m->setHere(s.phase == Phase::On && !s.silent ? here : Place());
    if (m_address) {
        const QHostAddress a(s.address);
        const bool inside = a.isPrivateUse() || a.isInSubnet(QHostAddress(q("100.64.0.0")), 10);   // the VPN's own network, not what the internet sees
        m_address->setLabel(s.addressIsVpn && inside ? q("Address in the VPN") : s.addressIsVpn || s.address.isEmpty() ? q("Address") : m_others.isEmpty() ? q("Address Without a VPN") : QStringLiteral("Address With %1 On").arg(m_others));
        m_address->set(s.address.isEmpty() ? q("–") : s.address);
        m_protocol->set(s.protocol.isEmpty() ? q("Automatic") : s.protocol);
    }

    // Locations
    PlaceList::State at{.chosen = s.chosen};
    if (s.phase == Phase::On && !s.silent) {
        at.here = s.here;
        at.best = s.best;
    } else if (s.phase == Phase::Connecting) {
        at.going = m_c->goingTo();
        at.goingText = q("Connecting…");
    } else if (s.phase == Phase::Disconnecting) {
        at.going = s.best ? m_c->bestId() : s.here;
        at.goingText = q("Disconnecting…");
    }
    for (PlaceList* l : {m_list, m_recentList})
        if (l) l->setState(at);
    if (m_list) {
        m_list->setSpecial(m_c->bestId(), m_c->bestName(), s.smart.isEmpty() ? QString() : m_c->placeName(s.smart));
        m_list->setEmptyText(q("Asking for the locations…"));
        // Without a list there is nothing to search either: why, and what to do about it.
        const bool none = m_c->places().isEmpty() && (!s.running || (s.known && !s.signedIn));
        if (none && s.starting) m_noPlaces->say(QStringLiteral("Starting %1…").arg(name), q("The locations are listed as soon as it answers."));
        else if (none && !s.running) m_noPlaces->say(QStringLiteral("%1 Isn't Running").arg(name), q("Its app lists the locations, and it does the connecting."), {{QStringLiteral("Start %1").arg(name), [this] { m_c->startApp(); }}});
        else if (none) m_noPlaces->say(q("Not Signed In"), QStringLiteral("Sign in to see %1's locations.").arg(name), {{q("Sign In…"), [this] { act(); }}});
        m_places->setCurrentIndex(none ? 1 : 0);
    }

    // Protection, Settings
    for (auto it = m_options.cbegin(); it != m_options.cend(); ++it)
        for (SwitchLine* l : it.value()) l->setOn(s.values.value(it.key()) == QLatin1String("true"), s.values.contains(it.key()));
    if (express()) {                                      // its tool can't be asked about this one: the settings know what was chosen
        const QString key = ExpressVpn::backgroundKey();
        if (s.values.contains(key) && (s.values.value(key) == QLatin1String("true")) != m_s.vpnBackground) {
            m_s.vpnBackground = !m_s.vpnBackground;
            emit settingsChanged();
        }
        for (SwitchLine* l : m_options.value(key)) l->setOn(m_s.vpnBackground, s.installed);
    }
    for (SwitchLine* l : m_options.value(q("lightwayTurbo"))) {
        const QString protocol = s.values.value(q("protocol"));
        const bool fits = protocol.isEmpty() || protocol == QLatin1String("auto") || protocol == QLatin1String("lightwayudp");
        l->setWhyNot(s.phase != Phase::Off ? q("Disconnect the VPN first to change it.") : !fits ? q("It needs the protocol Automatic or Lightway UDP.") : QString());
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
        m_noApps->show(q("No Programs Yet\n\n“Add a Program…” puts one here."), s.apps.isEmpty());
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
