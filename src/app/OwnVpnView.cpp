#include "OwnVpnView.h"

#include "CardBoard.h"
#include "DockerTabs.h"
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
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

using namespace pagetable;
using core::vpn::Phase;

namespace {

const QString kList = QStringLiteral("MY VPNS"), kDetails = QStringLiteral("DETAILS");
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

}  // namespace

OwnVpnView::OwnVpnView(Settings& s, OwnVpns& own, QWidget* parent) : QWidget(parent), m_s(s), m_own(own), m_board(new CardBoard(s, QStringLiteral("vpn_own")))
{
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(m_board);
    connect(m_board, &CardBoard::changed, this, &OwnVpnView::settingsChanged);

    QVBoxLayout* left = nullptr;
    m_board->add(CardBoard::Left, kList, &left);
    m_table = table(this, {q("Name"), q("Kind"), q("Server"), q("Status"), QString(), QString()}, &m_model);
    m_table->setItemDelegate(new RowDelegate(m_table, s, {RowDelegate::Name, RowDelegate::Text, RowDelegate::Text, RowDelegate::Pill, RowDelegate::Button, RowDelegate::Menu}));
    m_table->verticalHeader()->setDefaultSectionSize(RowDelegate::kRowHeight);
    m_table->setColumns({q("vpn_own"), {200, 110, 190, 130, 126, 48}, Name, 150, 44, Name, Qt::AscendingOrder, {0, 70, 90, 100, 110, 44}}, &s.ownVpnsTableState, &s.tablesKeepWidths);
    m_table->setMinimumHeight(170);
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

    QVBoxLayout* b = nullptr;
    QLabel* title = nullptr;
    m_board->add(CardBoard::Right, kDetails, &b, &title);
    m_details = new DetailsCard(title);
    b->addWidget(m_details);
    auto* row = new WrapRow;
    m_go = new QPushButton;
    m_go->setObjectName(q("primary"));
    m_rename = new QPushButton(q("Rename…"));
    row->addWidget(m_go);
    row->addWidget(m_rename);
    m_more = menus::moreButton(row, [this] { return menuFor(chosenKey()); });
    m_details->below()->addLayout(row);
    m_details->below()->addWidget(note(q("WireGuard and OpenVPN files work through their own free programs. " APP_NAME " offers to open the download page when one is missing.")));
    connect(m_go, &QPushButton::clicked, this, [this] { toggle(chosenKey()); });
    connect(m_rename, &QPushButton::clicked, this, [this] { rename(chosenKey()); });
    connect(&m_own, &OwnVpns::changed, this, &OwnVpnView::refresh);
    refresh();
}

void OwnVpnView::choose(const QString& key) { selectId(m_table, key); }
QString OwnVpnView::chosenKey() const { return selectedIds(m_table).value(0); }

void OwnVpnView::toggle(const QString& key)
{
    const OwnVpns::Vpn* v = m_own.find(key);
    if (!v) return;
    if (key == m_last && m_since.isValid() && m_since.elapsed() < QApplication::doubleClickInterval()) return;
    m_last = key;
    m_since.start();
    if (v->phase == Phase::Off) m_own.connectTo(key);
    else m_own.disconnectFrom(key);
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
        rows << QList<QStandardItem*>{name, cell(OwnVpns::kindName(v.kind)), server, state, cell(buttonOf(v)), cell(QString(), 0)};
    }
    refill(m_table, m_model, rows);
    const bool empty = rows.isEmpty();
#ifdef Q_OS_WIN
    m_empty->show(q("No VPNs Here Yet\n\nAdd a VPN takes a WireGuard or OpenVPN file. A VPN that is set up in Windows shows up here by itself."), empty);
#else
    m_empty->show(q("No VPNs Here Yet\n\nAdd a VPN takes a WireGuard or OpenVPN file. A VPN that is set up in the system's network settings shows up here by itself."), empty);
#endif
    if (!empty && chosenKey().isEmpty()) m_table->selectRow(0);
    showDetails();
}

void OwnVpnView::showDetails()
{
    if (!m_finished) {
        m_finished = true;
        m_board->finish({kList});
    }
    const OwnVpns::Vpn* v = m_own.find(chosenKey());
    m_board->setCardShown(kDetails, v);
    if (!v) return;
    m_details->setTitle(v->name);
    const qint64 up = v->since.isValid() ? v->since.secsTo(QDateTime::currentDateTime()) : -1;
    QString state = stateOf(*v);
    if (v->phase == Phase::On && up >= 60) state = QStringLiteral("%1, %2").arg(state, core::vpn::hours(up));
    if (v->phase == Phase::Off && !v->problem.isEmpty()) state = v->problem;
    const QString tone = toneOf(*v);
    QList<QPair<QString, QString>> f{{q("Status"), state}};
    if (!v->address.isEmpty()) f << qMakePair(q("Address"), v->address);
    if (v->phase == Phase::On) {
        f << qMakePair(q("Received"), core::fmt::size(qint64(v->received)));
        f << qMakePair(q("Sent"), core::fmt::size(qint64(v->sent)));
    }
    if (!v->file.isEmpty()) f << qMakePair(q("File"), QFileInfo(v->file).fileName());
    else if (v->system) f << qMakePair(q("Set Up In"), v->id.isEmpty() ? q("Windows") : q("NetworkManager"));
    m_details->setFacts(f, {{q("Status"), tone == QLatin1String("idle") ? QString() : tone}});
    m_go->setText(buttonOf(*v));
    m_go->setEnabled(v->phase != Phase::Disconnecting);
    m_rename->setVisible(!v->system);
}

QMenu* OwnVpnView::menuFor(const QString& key)
{
    auto* m = new QMenu(this);
    m->setToolTipsVisible(true);
    const OwnVpns::Vpn* found = m_own.find(key);
    if (!found) return m;
    const OwnVpns::Vpn v = *found;
    const QString own = v.system ? QStringLiteral("It's set up in %1: change it there.").arg(v.id.isEmpty() ? q("Windows") : q("the system's network settings")) : QString();
    menus::setAvailable(m->addAction(q("Connect"), this, [this, key] { m_own.connectTo(key); }), v.phase == Phase::Off, q("It's on already."));
    menus::setAvailable(m->addAction(q("Disconnect"), this, [this, key] { m_own.disconnectFrom(key); }), v.phase != Phase::Off && v.phase != Phase::Disconnecting, q("It isn't connected."));
    m->addSeparator();
    menus::setAvailable(m->addAction(q("Copy Address"), this, [a = v.address] { QApplication::clipboard()->setText(a); }), !v.address.isEmpty(), q("Its address isn't known yet."));
    menus::setAvailable(m->addAction(q("Show Its File"), this, [f = v.file] { QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(f).absolutePath())); }), !v.file.isEmpty() && QFileInfo::exists(v.file),
                        v.file.isEmpty() ? q("It has no file.") : q("The file isn't there any more."), QDir::toNativeSeparators(v.file));
    m->addSeparator();
    menus::setAvailable(m->addAction(q("Rename…"), this, [this, key] { rename(key); }), own.isEmpty(), own);
    menus::setAvailable(m->addAction(q("Remove From the List…"), this, [this, key] { remove(key); }), own.isEmpty() && v.phase == Phase::Off, own.isEmpty() ? q("Disconnect it first.") : own);
#ifdef Q_OS_WIN
    if (v.system) m->addAction(q("Open Windows' VPN Settings"), this, [] { QDesktopServices::openUrl(QUrl(QStringLiteral("ms-settings:network-vpn"))); });
#endif
    return m;
}

void OwnVpnView::rename(const QString& key)
{
    const OwnVpns::Vpn* v = m_own.find(key);
    if (!v || v->system) return;
    auto* d = new QInputDialog(this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowTitle(q("Rename"));
    d->setLabelText(QStringLiteral("A new name for %1. Its file keeps its own.").arg(v->name));
    d->setTextValue(v->name);
    connect(d, &QInputDialog::textValueSelected, this, [this, key, kind = v->kind](const QString& name) {
        const QString why = m_own.rename(key, name);
        if (why.isEmpty()) {
            choose(kind + QLatin1Char('/') + name.simplified());
            return;
        }
        auto* box = new QMessageBox(QMessageBox::Warning, q("Rename"), why, QMessageBox::Ok, this);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->open();
    });
    d->open();
}

void OwnVpnView::remove(const QString& key)
{
    const OwnVpns::Vpn* v = m_own.find(key);
    if (!v || v->system) return;
    auto* box = new QMessageBox(QMessageBox::Question, q("Remove From the List"), QStringLiteral("Take %1 out of the list? Its file stays where it is.").arg(v->name), QMessageBox::Cancel, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    QPushButton* yes = box->addButton(q("Remove"), QMessageBox::AcceptRole);
    box->setDefaultButton(QMessageBox::Cancel);
    connect(yes, &QPushButton::clicked, this, [this, key] { m_own.remove(key); });
    box->open();
}

void OwnVpnView::resetView()
{
    m_board->cards()->resetView();
    m_table->resetColumns();
}
void OwnVpnView::saveState() { m_table->keepState(); }
void OwnVpnView::applyLook() { m_table->viewport()->update(); }
