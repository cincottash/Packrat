#include "OwnVpnView.h"

#include "ActivityLog.h"
#include "Asks.h"
#include "CardBoard.h"
#include "DockerTabs.h"
#include "Fields.h"
#include "MenuHelp.h"
#include "RowList.h"
#include "WrapRow.h"
#include "core/Format.h"

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QHeaderView>
#include <QMenu>
#include <QPushButton>
#include <QShortcut>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

using namespace pagetable;
using core::vpn::Phase;

namespace {

const QString kList = QStringLiteral("MY VPNS"), kDetails = QStringLiteral("DETAILS"), kActivity = QStringLiteral("ACTIVITY");
enum Column { Name, Kind, Server, Status, Go, Dots };

QString q(const char* s) { return QString::fromUtf8(s); }

QString stateOf(const OwnVpns::Vpn& v)
{
    switch (v.phase) {
    case Phase::On: return q("Connected");
    case Phase::Connecting: return q("Connecting…");
    case Phase::Disconnecting: return q("Disconnecting…");
    case Phase::Interrupted: return q("Interrupted");
    case Phase::Off: break;
    }
    return v.problem.isEmpty() ? q("Off") : q("Problem");
}
QString toneOf(const OwnVpns::Vpn& v)
{
    if (v.phase == Phase::On) return q("ok");
    if (v.phase != Phase::Off) return q("warn");
    return v.problem.isEmpty() ? q("idle") : q("err");
}
QString buttonOf(const OwnVpns::Vpn& v) { return v.phase == Phase::Off ? q("Connect") : v.phase == Phase::Connecting ? q("Cancel") : q("Disconnect"); }

// Where one is set up that wasn't added here.
QString homeOf(const OwnVpns::Vpn& v) { return v.id.isEmpty() ? q("Windows") : q("the system's network settings"); }

#ifdef Q_OS_WIN
void openSystemSettings() { QDesktopServices::openUrl(QUrl(QStringLiteral("ms-settings:network-vpn"))); }
#endif

}  // namespace

OwnVpnView::OwnVpnView(Settings& s, OwnVpns& own, QWidget* parent) : QWidget(parent), m_s(s), m_own(own), m_board(new CardBoard(s, QStringLiteral("vpn_own")))
{
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(m_board);
    connect(m_board, &CardBoard::changed, this, &OwnVpnView::settingsChanged);
    connect(m_board->cards(), &Cards::toggled, this, [this](const QString& title, bool open) { if (title == kActivity) emit activityToggled(open); });

    QVBoxLayout* left = nullptr;
    m_board->add(CardBoard::Left, kList, &left);
    m_table = table(this, {q("Name"), q("Kind"), q("Server"), q("Status"), QString(), QString()}, &m_model);
    m_table->setItemDelegate(new RowDelegate(m_table, s, {RowDelegate::Name, RowDelegate::Text, RowDelegate::Text, RowDelegate::Pill, RowDelegate::Button, RowDelegate::Menu}));
    m_table->verticalHeader()->setDefaultSectionSize(RowDelegate::kRowHeight);
    // In a small window the server and the kind go away (the details have them) before anything is cut.
    m_table->setColumns({q("vpn_own"), {200, 110, 190, 130, 126, 48}, Name, 130, 44, Name, Qt::AscendingOrder, {0, 0, 120, 0, 0, 44}, {Server, Kind}, {{Status, q("Disconnecting…")}, {Go, q("Disconnect")}}},
                        &s.ownVpnsTableState, &s.tablesKeepWidths);
    m_table->setMinimumHeight(150);
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_table, &ListTable::columnsChanged, this, &OwnVpnView::settingsChanged);
    m_empty = new EmptyText(m_table);
    left->addWidget(m_table, 1);

    const auto popup = [this](int row, const QPoint& at) {
        if (row < 0) return;
        if (!m_table->selectionModel()->isRowSelected(row, {})) m_table->selectRow(row);
        QMenu* m = menuFor(chosenKey());
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->popup(at);
    };
    connect(m_table, &QWidget::customContextMenuRequested, this, [this, popup](const QPoint& pos) { popup(m_table->rowAt(pos.y()), m_table->viewport()->mapToGlobal(pos)); });
    connect(m_table, &QAbstractItemView::clicked, this, [this, popup](const QModelIndex& i) {
        if (i.column() == Dots) {
            const QRect r = m_table->visualRect(i);
            popup(i.row(), m_table->viewport()->mapToGlobal(QPoint(r.left(), r.bottom())));
        } else if (i.column() == Go) {
            toggle(i.siblingAtColumn(0).data(kIdRole).toString());
        }
    });
    connect(m_table, &QAbstractItemView::activated, this, [this](const QModelIndex& i) {      // Enter, or a double-click
        if (i.column() < Go) toggle(i.siblingAtColumn(0).data(kIdRole).toString());
    });
    connect(m_table->selectionModel(), &QItemSelectionModel::selectionChanged, this, &OwnVpnView::showDetails);
    auto* gone = new QShortcut(QKeySequence(Qt::Key_Delete), m_table);
    gone->setContext(Qt::WidgetShortcut);
    connect(gone, &QShortcut::activated, this, [this] { remove(chosenKey()); });

    QVBoxLayout* a = nullptr;
    m_board->add(CardBoard::Left, kActivity, &a);
    m_activity = new ActivityLog;
    m_activity->setMinimumHeight(60);
    a->addWidget(m_activity, 1);

    QVBoxLayout* b = nullptr;
    QLabel* title = nullptr;
    m_board->add(CardBoard::Right, kDetails, &b, &title);
    m_details = new DetailsCard(title);
    b->addWidget(m_details);
    auto* row = new WrapRow;
    m_go = new QPushButton;
    m_go->setObjectName(q("primary"));
    row->addWidget(m_go);
    m_more = menus::moreButton(row, [this] { return menuFor(chosenKey()); });
    m_log = new QPushButton(q("Open Log"));
    m_log->setToolTip(q("What OpenVPN wrote down while it was connecting."));
    row->addWidget(m_log);
    m_details->below()->addLayout(row);
    m_note = note({});
    m_note->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_details->below()->addWidget(m_note);
    connect(m_go, &QPushButton::clicked, this, [this] { toggle(chosenKey()); });
    connect(m_log, &QPushButton::clicked, this, [this] { openLog(chosenKey()); });
    connect(&m_own, &OwnVpns::changed, this, &OwnVpnView::refresh);
    refresh();
}

void OwnVpnView::choose(const QString& key) { selectId(m_table, key); }
QString OwnVpnView::chosenKey() const { return selectedIds(m_table).value(0); }

void OwnVpnView::toggle(const QString& key)
{
    const OwnVpns::Vpn* v = m_own.find(key);
    if (!v || v->phase == Phase::Disconnecting) return;
    if (key == m_last && m_since.isValid() && m_since.elapsed() < QApplication::doubleClickInterval()) return;
    m_last = key;
    m_since.start();
    if (v->phase == Phase::Off) connectTo(key);
    else m_own.disconnectFrom(key);
}

void OwnVpnView::connectTo(const QString& key)
{
    const OwnVpns::Vpn* v = m_own.find(key);
    if (!v) return;
    const auto go = [this, key] { m_own.connectTo(key); };
    if (m_gate) m_gate(key, v->name, go);
    else go();
}

void OwnVpnView::refresh()
{
    QList<QList<QStandardItem*>> rows;
    for (const OwnVpns::Vpn& v : m_own.all()) {
        QStandardItem* name = cell(v.name);
        name->setData(v.key(), kIdRole);
        name->setToolTip(v.file.isEmpty() ? v.name : v.name + QLatin1Char('\n') + QDir::toNativeSeparators(v.file));
        QStandardItem* state = cell(stateOf(v), QStringLiteral("%1").arg(v.phase == Phase::On ? 0 : v.phase == Phase::Off ? 2 : 1));
        state->setData(toneOf(v), kMoreRole);
        state->setToolTip(v.problem);
        QStandardItem* server = cell(v.server);
        server->setToolTip(v.server);
        rows << QList<QStandardItem*>{name, cell(OwnVpns::kindName(v.kind)), server, state, cell(v.phase == Phase::Disconnecting ? QString() : buttonOf(v)), cell(QString(), 0)};
    }
    refill(m_table, m_model, rows);
    const bool empty = rows.isEmpty();
#ifdef Q_OS_WIN
    m_empty->show(q("No VPNs Here Yet\n\n“Add a VPN…” takes a WireGuard or OpenVPN file. A VPN that is set up in Windows shows up here by itself."), empty);
#else
    m_empty->show(q("No VPNs Here Yet\n\n“Add a VPN…” takes a WireGuard or OpenVPN file. A VPN that is set up in the system's network settings shows up here by itself."), empty);
#endif
    if (!empty && chosenKey().isEmpty()) m_table->selectRow(0);
    showDetails();
}

void OwnVpnView::showDetails()
{
    if (!m_finished) {
        m_finished = true;
        m_board->finish({kList, kActivity});
    }
    const OwnVpns::Vpn* v = m_own.find(chosenKey());
    m_board->setCardShown(kDetails, v);
    if (!v) return;
    m_details->setTitle(v->name);
    // The same lines in every state, so that the buttons under them stay where they are.
    const auto or0 = [](const QString& t) { return t.isEmpty() ? q("–") : t; };
    const bool on = v->phase == Phase::On;
    const qint64 up = on && v->since.isValid() ? v->since.secsTo(QDateTime::currentDateTime()) : -1;
    const QString tone = toneOf(*v);
    m_details->setFacts({{q("Status"), up >= 60 ? QStringLiteral("Connected for %1").arg(core::vpn::hours(up)) : stateOf(*v)},
                         {q("Server"), or0(v->server)},
                         {q("Address"), or0(v->address)},
                         {q("Received"), on ? core::fmt::size(qint64(v->received)) : q("–")},
                         {q("Sent"), on ? core::fmt::size(qint64(v->sent)) : q("–")},
                         v->file.isEmpty() ? qMakePair(q("Set Up In"), v->id.isEmpty() ? q("Windows") : q("NetworkManager")) : qMakePair(q("File"), QFileInfo(v->file).fileName())},
                        {{q("Status"), tone == QLatin1String("idle") ? QString() : tone}});
    if (m_go->minimumWidth() == 0) {                       // as wide as its longest word: what is beside it stays where it is
        m_go->setText(q("Disconnect"));
        m_go->ensurePolished();
        m_go->setMinimumWidth(m_go->sizeHint().width());
    }
    m_go->setText(buttonOf(*v));
    m_go->setEnabled(v->phase != Phase::Disconnecting);
    m_go->setToolTip(m_go->isEnabled() ? QString() : q("It's being disconnected already."));
    const bool slow = v->phase == Phase::Connecting && v->slow, bad = v->phase == Phase::Off && !v->problem.isEmpty();
    m_log->setVisible((slow || bad) && !OwnVpns::logFile(*v).isEmpty());
    if (bad) fields::say(m_note, v->problem, q("err"));
    else if (slow) fields::say(m_note, QStringLiteral("%1 hasn't connected yet. Its server may be off, or it can't be reached from here.").arg(v->name), q("warn"));
    else if (v->system) fields::say(m_note, QStringLiteral("It's set up in %1, and changed there.").arg(homeOf(*v)));
    else fields::say(m_note, QStringLiteral("%1's own free program does the connecting. " APP_NAME " offers its download page when it's missing.").arg(OwnVpns::kindName(v->kind)));
}

QMenu* OwnVpnView::menuFor(const QString& key)
{
    auto* m = new QMenu(this);
    m->setToolTipsVisible(true);
    const OwnVpns::Vpn* found = m_own.find(key);
    if (!found) return m;
    const OwnVpns::Vpn v = *found;
    const QString own = v.system ? QStringLiteral("It's set up in %1: change it there.").arg(homeOf(v)) : QString();
    if (v.phase == Phase::Off) m->addAction(q("Connect"), this, [this, key] { connectTo(key); });
    else menus::setAvailable(m->addAction(v.phase == Phase::Connecting ? q("Cancel Connecting") : q("Disconnect"), this, [this, key] { m_own.disconnectFrom(key); }), v.phase != Phase::Disconnecting, q("It's being disconnected already."));
    m->addSeparator();
    menus::setAvailable(m->addAction(q("Copy Address"), this, [this, a = v.address] {
        QApplication::clipboard()->setText(a);
        tell(q("The address is copied."), q("ok"));
    }), !v.address.isEmpty(), q("Its address isn't known yet."));
    if (!v.system)
        menus::setAvailable(m->addAction(q("Show File in Folder"), this, [f = v.file] { QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(f).absolutePath())); }), QFileInfo::exists(v.file), q("The file isn't there any more."), QDir::toNativeSeparators(v.file));
    if (v.kind == QLatin1String("openvpn")) menus::setAvailable(m->addAction(q("Open Log"), this, [this, key] { openLog(key); }), !OwnVpns::logFile(v).isEmpty(), q("OpenVPN hasn't written one yet."));
#ifdef Q_OS_WIN
    if (v.system) m->addAction(q("Open Windows' VPN Settings"), this, [] { openSystemSettings(); });
#endif
    m->addSeparator();
    menus::setAvailable(m->addAction(q("Rename…"), this, [this, key] { rename(key); }), own.isEmpty(), own);
    QAction* gone = m->addAction(q("Remove From the List"), this, [this, key] { remove(key); });
    gone->setShortcut(QKeySequence(Qt::Key_Delete));       // (shown; the list's own does it)
    gone->setShortcutContext(Qt::WidgetShortcut);
    menus::setAvailable(gone, own.isEmpty() && v.phase == Phase::Off, own.isEmpty() ? q("Disconnect it first.") : own);
    return m;
}

void OwnVpnView::openLog(const QString& key)
{
    const OwnVpns::Vpn* v = m_own.find(key);
    const QString file = v ? OwnVpns::logFile(*v) : QString();
    if (!file.isEmpty()) QDesktopServices::openUrl(QUrl::fromLocalFile(file));
}

void OwnVpnView::rename(const QString& key)
{
    const OwnVpns::Vpn* v = m_own.find(key);
    if (!v || v->system) return;
    const QString kind = v->kind;
    const std::optional<QString> name = asks::name(this, {.title = q("Rename"), .label = q("New Name"), .start = v->name, .okText = q("Rename"), .about = q("Its file keeps its own name."), .changed = true,
                                                          .problem = [this, key](const QString& n) { return m_own.nameProblem(key, n); }});
    if (!name) return;
    if (const QString why = m_own.rename(key, *name); !why.isEmpty()) tell(why, q("warn"));
    else choose(kind + QLatin1Char('/') + name->simplified());
}

void OwnVpnView::remove(const QString& key)
{
    const OwnVpns::Vpn* v = m_own.find(key);
    if (!v) return;
    const QString name = v->name;
    if (v->system) {
#ifdef Q_OS_WIN
        tell(QStringLiteral("%1 is set up in Windows: remove it there.").arg(name), q("warn"), q("Open Windows' VPN Settings"), [] { openSystemSettings(); });
#else
        tell(QStringLiteral("%1 is set up in the system's network settings: remove it there.").arg(name), q("warn"));
#endif
        return;
    }
    if (v->phase != Phase::Off) {
        tell(QStringLiteral("Disconnect %1 first.").arg(name), q("warn"));
        return;
    }
    const int row = m_table->selectionModel()->selectedRows().value(0).row();
    const QString line = m_own.remove(key);
    if (const int left = m_table->model()->rowCount(); left > 0 && row >= 0) m_table->selectRow(qMin(row, left - 1));
    tell(QStringLiteral("%1 is out of the list. Its file is still there.").arg(name), q("ok"), q("Undo"), [this, line, key] {
        m_own.putBack(line);
        choose(key);
    });
}

void OwnVpnView::setLines(const QStringList& lines) { m_activity->setLines(lines); }
void OwnVpnView::addLine(const QString& text, const QString& tone) { m_activity->add(text, tone); }
bool OwnVpnView::activityShown() const { return m_board->cards()->isOpen(kActivity); }
void OwnVpnView::setActivityShown(bool shown) { m_board->cards()->setOpen(kActivity, shown); }

void OwnVpnView::resetView()
{
    m_board->cards()->resetView();
    m_table->resetColumns();
}
void OwnVpnView::saveState() { m_table->keepState(); }
void OwnVpnView::applyLook()
{
    m_table->viewport()->update();
    m_go->setMinimumWidth(0);                              // another font: measured anew
    showDetails();
}
