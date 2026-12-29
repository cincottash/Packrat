#include "TailscaleTabs.h"

#include "FileDialogs.h"
#include "MenuHelp.h"
#include "NetworkPage.h"
#include "PageTable.h"
#include "RunTool.h"
#include "TailscaleDialogs.h"
#include "Themes.h"
#include "WrapRow.h"
#include "core/Format.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

using namespace pagetable;
using core::ts::Machine;

namespace {

enum Column { Name, Address, Version, Status, More, ColumnCount };
constexpr int kStateRole = Qt::UserRole + 4;      // the first cell, for the filter: "online", "attention"
constexpr int kTextRole = Qt::UserRole + 5;       // ... and all it can be found by
constexpr int kDetailsFrom = 960;                 // narrower than this the details are in a window of their own

class Filter : public QSortFilterProxyModel {
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;

    void look(const QString& text, const QString& show)
    {
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
        beginFilterChange();
#endif
        m_text = text;
        m_show = show;
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
        endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
        invalidateFilter();
#endif
    }

protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override
    {
        const QModelIndex i = sourceModel()->index(row, 0, parent);
        const QStringList state = i.data(kStateRole).toStringList();
        if (m_show == QLatin1String("online") && !state.contains(QLatin1String("online"))) return false;
        if (m_show == QLatin1String("offline") && state.contains(QLatin1String("online"))) return false;
        if (m_show == QLatin1String("attention") && !state.contains(QLatin1String("attention"))) return false;
        const QString all = i.data(kTextRole).toString();
        for (const QString& word : m_text.split(QLatin1Char(' '), Qt::SkipEmptyParts))
            if (!all.contains(word, Qt::CaseInsensitive)) return false;
        return true;
    }

private:
    QString m_text, m_show = QStringLiteral("all");
};

// "1.106.6" after "1.94.2"
QString versionKey(const QString& v)
{
    QString key;
    for (const QString& n : v.split(QLatin1Char('.'))) key += n.rightJustified(6, QLatin1Char('0')) + QLatin1Char('.');
    return key;
}

// Two lines in a row: the name with its labels, the version over the system, the status with its dot, and the three dots
// that open the machine's menu.
class MachineDelegate : public HoverDelegate {
public:
    MachineDelegate(ListTable* t, const Settings& s) : HoverDelegate(t), m_s(s) {}

    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        QSize z = HoverDelegate::sizeHint(o, i);
        const QFontMetrics fm(o.font), small(smaller(o.font));
        if (i.column() == Version) z.setWidth(qMax(fm.horizontalAdvance(i.data().toString()), small.horizontalAdvance(i.data(kMoreRole).toString())) + 24);
        if (i.column() == Status) z.setWidth(fm.horizontalAdvance(i.data().toString()) + 40);
        if (i.column() == More) z.setWidth(44);
        return z;
    }

protected:
    void paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        QStyleOptionViewItem opt(o);
        initStyleOption(&opt, i);
        const QString text = i.data().toString();
        opt.text.clear();
        o.widget->style()->drawControl(QStyle::CE_ItemViewItem, &opt, p, o.widget);
        const themes::Theme& t = themes::forChoice(m_s.theme);
        const bool chosen = o.state & QStyle::State_Selected;
        const QColor ink = o.palette.color(chosen ? QPalette::HighlightedText : QPalette::Text);
        const QColor faint = chosen ? ink : QColor(t.c(QStringLiteral("muted")));
        const QRect r = o.rect.adjusted(10, 0, -8, 0);
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        p->setPen(ink);
        switch (i.column()) {
        case Name: {
            QFont bold(o.font);
            bold.setWeight(QFont::DemiBold);
            p->setFont(bold);
            const QFontMetrics fm(bold);
            const int width = qMin(fm.horizontalAdvance(text) + 2, r.width());
            p->drawText(r, Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(text, Qt::ElideRight, r.width()));
            const QFont small = smaller(o.font);
            p->setFont(small);
            const QFontMetrics sm(small);
            int x = r.left() + width + 8;
            for (const QString& one : i.data(kMoreRole).toStringList()) {      // "tone|text"
                const QString tone = one.section(QLatin1Char('|'), 0, 0), label = one.section(QLatin1Char('|'), 1);
                const int w = sm.horizontalAdvance(label) + 16;
                if (x + w > r.right()) {                                       // no room for it: the tooltip has them all
                    p->setPen(faint);
                    if (x + 12 < r.right()) p->drawText(QRect(x, r.top(), r.right() - x, r.height()), Qt::AlignVCenter | Qt::AlignLeft, QStringLiteral("…"));
                    break;
                }
                const bool info = tone == QLatin1String("info");
                QColor bg(info ? t.c(QStringLiteral("accent")) : tone == QLatin1String("idle") ? t.c(QStringLiteral("track")) : t.c(tone + QStringLiteral("_bg")));
                const QColor fg(info ? t.c(QStringLiteral("accent_text")) : tone == QLatin1String("idle") ? t.c(QStringLiteral("muted")) : t.c(tone));
                const QRect box(x, r.center().y() - sm.height() / 2 - 1, w, sm.height() + 4);
                p->setPen(Qt::NoPen);
                p->setBrush(bg);
                p->drawRoundedRect(box, box.height() / 2.0, box.height() / 2.0);
                p->setPen(fg);
                p->drawText(box, Qt::AlignCenter, label);
                x += w + 6;
            }
            break;
        }
        case Version: {
            const QFontMetrics fm(o.font);
            const QFont small = smaller(o.font);
            const QFontMetrics sm(small);
            const QString system = i.data(kMoreRole).toString();
            if (text.isEmpty() || system.isEmpty()) {
                p->drawText(r, Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(text.isEmpty() ? system : text, Qt::ElideRight, r.width()));
                break;
            }
            const int top = r.top() + (r.height() - fm.height() - sm.height()) / 2;
            p->drawText(QRect(r.left(), top, r.width(), fm.height()), Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(text, Qt::ElideRight, r.width()));
            p->setFont(small);
            p->setPen(faint);
            p->drawText(QRect(r.left(), top + fm.height(), r.width(), sm.height()), Qt::AlignVCenter | Qt::AlignLeft, sm.elidedText(system, Qt::ElideRight, r.width()));
            break;
        }
        case Status: {
            // (On the selected row's strong color the green alone is hard to see.)
            p->setPen(chosen ? QPen(ink, 1.4) : QPen(Qt::NoPen));
            p->setBrush(i.data(kMoreRole).toBool() ? QColor(t.c(QStringLiteral("ok"))) : chosen ? QColor(Qt::transparent) : faint);
            p->drawEllipse(QPointF(r.left() + 4, r.center().y() + 0.5), 4, 4);
            p->setPen(ink);
            p->drawText(r.adjusted(16, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, o.fontMetrics.elidedText(text, Qt::ElideRight, r.width() - 16));
            break;
        }
        case More: {
            const QPointF c = QRectF(o.rect).center();
            if (i.row() == m_table->hoverRow()) {
                p->setPen(Qt::NoPen);
                p->setBrush(QColor(t.c(QStringLiteral("track"))));
                p->drawRoundedRect(QRectF(c.x() - 15, c.y() - 11, 30, 22), 6, 6);
                p->setBrush(QColor(t.c(QStringLiteral("text"))));
            } else {
                p->setPen(Qt::NoPen);
                p->setBrush(ink);
            }
            for (int d = -1; d <= 1; ++d) p->drawEllipse(QPointF(c.x() + d * 6, c.y()), 1.7, 1.7);
            break;
        }
        default: p->drawText(r, Qt::AlignVCenter | Qt::AlignLeft, o.fontMetrics.elidedText(text, Qt::ElideRight, r.width()));
        }
        p->restore();
    }

private:
    static QFont smaller(QFont f)
    {
        f.setPointSizeF(f.pointSizeF() > 0 ? f.pointSizeF() * 0.88 : 9);
        return f;
    }
    const Settings& m_s;
};

}  // namespace

MachinesTab::MachinesTab(Tailnet& net, Settings& s, QWidget* parent) : TailTab(net, s, QString(), {Tailnet::Machines}, parent)
{
    auto* h = new QHBoxLayout(content());
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(12);
    auto* left = new QVBoxLayout;
    left->setSpacing(10);
    h->addLayout(left, 1);

    auto* top = new QHBoxLayout;
    m_search = new QLineEdit;
    m_search->setPlaceholderText(QStringLiteral("Search by name, address, system"));
    m_search->setClearButtonEnabled(true);
    m_search->setMinimumWidth(220);
    m_search->setMaximumWidth(560);
    m_search->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_show = new QComboBox;
    m_show->addItem(QStringLiteral("All Machines"), QStringLiteral("all"));
    m_show->addItem(QStringLiteral("Connected"), QStringLiteral("online"));
    m_show->addItem(QStringLiteral("Not Connected"), QStringLiteral("offline"));
    m_show->addItem(QStringLiteral("Needs Attention"), QStringLiteral("attention"));
    m_show->setItemData(3, QStringLiteral("A sign-in that ended or ends soon, an update, an approval or routes that wait for you."), Qt::ToolTipRole);
    top->addWidget(m_search, 1000);
    top->addWidget(m_show);
    top->addStretch(1);
    left->addLayout(top);

    auto* filter = new Filter(this);
    m_table = table(this, {QStringLiteral("Machine"), QStringLiteral("Address"), QStringLiteral("Version"), QStringLiteral("Status"), QString()}, &m_model, filter);
    m_table->setItemDelegate(new MachineDelegate(m_table, s));
    m_table->verticalHeader()->setDefaultSectionSize(48);
    m_table->setColumns({QStringLiteral("tailscale_machines"), {380, 140, 150, 150, 48}, Name, 240, 44, Name, Qt::AscendingOrder, {0, 0, 90, 0, 44}},
                        &s.tailscaleMachinesTableState, &s.tablesKeepWidths);
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    keep(m_table);
    m_empty = new EmptyText(m_table);
    left->addWidget(m_table, 1);
    auto look = [this, filter] {
        filter->look(m_search->text().trimmed(), m_show->currentData().toString());
        fill();
    };
    connect(m_search, &QLineEdit::textChanged, this, look);
    connect(m_show, &QComboBox::currentIndexChanged, this, look);
    auto menuFor = [this](int row, const QPoint& at) {
        if (row < 0) return;
        if (!m_table->selectionModel()->isRowSelected(row, {})) m_table->selectRow(row);   // the right-clicked row becomes the selection
        const QStringList ids = selectedIds(m_table);
        QMenu* m = nullptr;
        if (ids.size() > 1) {
            m = new QMenu(this);
            QStringList names, addresses;
            for (const QString& id : ids) {
                const Machine one = m_net.machine(id);
                names << one.name;
                addresses << one.ip;
            }
            m->addAction(QStringLiteral("Copy Addresses"), this, [addresses] { QApplication::clipboard()->setText(addresses.join(QLatin1Char('\n'))); });
            m->addAction(QStringLiteral("Copy Names"), this, [names] { QApplication::clipboard()->setText(names.join(QLatin1Char('\n'))); });
        } else {
            m = machineMenu(m_net.machine(m_table->model()->index(row, 0).data(kIdRole).toString()), this);
        }
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->popup(at);
    };
    connect(m_table, &QWidget::customContextMenuRequested, this, [this, menuFor](const QPoint& pos) {
        menuFor(m_table->rowAt(pos.y()), m_table->viewport()->mapToGlobal(pos));
    });
    connect(m_table, &QAbstractItemView::clicked, this, [this, menuFor](const QModelIndex& i) {
        if (i.column() != More) return;
        m_table->selectRow(i.row());
        const QRect r = m_table->visualRect(i);
        menuFor(i.row(), m_table->viewport()->mapToGlobal(QPoint(r.left(), r.bottom())));
    });
    connect(m_table, &QAbstractItemView::doubleClicked, this, [this](const QModelIndex& i) {
        if (i.column() == More) return;
        const Machine m = m_net.machine(i.siblingAtColumn(0).data(kIdRole).toString());
        tsdialogs::details(m, serverOf(m) ? serverOf(m)->name : QString(), this)->open();
    });
    connect(m_table->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] { showDetails(); });

    // The chosen machine
    m_details = new QFrame;
    m_details->setObjectName(QStringLiteral("card"));
    m_details->setFixedWidth(380);
    auto* outer = new QVBoxLayout(m_details);
    outer->setContentsMargins(1, 1, 1, 1);
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    outer->addWidget(scroll);
    auto* inner = new QWidget;
    scroll->setWidget(inner);
    scroll->viewport()->setAutoFillBackground(false);
    inner->setAutoFillBackground(false);
    auto* v = new QVBoxLayout(inner);
    v->setContentsMargins(14, 12, 14, 14);
    v->setSpacing(12);
    m_title = new QLabel;
    m_title->setObjectName(QStringLiteral("cardTitle"));
    v->addWidget(m_title);
    m_factsHolder = new QWidget;
    m_factsHolder->setLayout(new QVBoxLayout);
    m_factsHolder->layout()->setContentsMargins(0, 0, 0, 0);
    v->addWidget(m_factsHolder);
    m_never = new QCheckBox(QStringLiteral("Key Never Expires"));
    v->addWidget(m_never);
    m_neverNote = note(QString());
    v->addWidget(m_neverNote);
    m_test = new QLabel;
    m_test->setWordWrap(true);
    m_test->setTextInteractionFlags(Qt::TextSelectableByMouse);
    v->addWidget(m_test);
    auto* buttons = new WrapRow;
    m_console = new QPushButton(QStringLiteral("Open in Console"));
    m_console->setObjectName(QStringLiteral("primary"));
    m_copy = new QPushButton(QStringLiteral("Copy Address"));
    m_ping = new QPushButton(QStringLiteral("Test the Connection"));
    m_ping->setToolTip(QStringLiteral("Asks the machine through Tailscale and says how long the answer took, and by which way it came."));
    m_rename = new QPushButton(QStringLiteral("Rename…"));
    m_more = new QToolButton;
    m_more->setObjectName(QStringLiteral("tool"));
    m_more->setText(QStringLiteral("More"));
    m_more->setPopupMode(QToolButton::InstantPopup);
    m_remove = new QPushButton(QStringLiteral("Remove…"));
    m_remove->setObjectName(QStringLiteral("record"));
    for (QWidget* w : std::initializer_list<QWidget*>{m_console, m_copy, m_ping, m_rename, m_more, m_remove}) buttons->addWidget(w);
    v->addLayout(buttons);
    v->addStretch(1);
    h->addWidget(m_details);
    connect(m_console, &QPushButton::clicked, this, [this] {
        if (const core::SshProfile* p = serverOf(chosen())) emit openConsole(*p);
    });
    connect(m_copy, &QPushButton::clicked, this, [this] {
        QApplication::clipboard()->setText(chosen().ip);
        emit said(QStringLiteral("%1 copied.").arg(chosen().ip), false);
    });
    connect(m_ping, &QPushButton::clicked, this, [this] { testConnection(chosen()); });
    connect(m_rename, &QPushButton::clicked, this, [this] { rename(chosen()); });
    connect(m_remove, &QPushButton::clicked, this, [this] { removeMachine(chosen()); });
    connect(m_never, &QCheckBox::clicked, this, [this](bool on) { setNeverExpires(chosen(), on); });
    auto* more = new QMenu(m_more);
    more->setToolTipsVisible(true);
    m_more->setMenu(more);
    connect(more, &QMenu::aboutToShow, this, [this, more] {
        more->clear();
        QMenu* m = machineMenu(chosen(), more);
        const QList<QAction*> all = m->actions();
        for (QAction* a : all) more->addAction(a);     // (they stay the inner menu's, which goes with `more`)
    });
    refresh();
}

const core::SshProfile* MachinesTab::serverOf(const Machine& m) const
{
    for (const core::SshProfile& p : m_s.servers)
        if (m.isAt(p.tailscaleHost) || m.isAt(p.host)) return &p;
    return nullptr;
}

QString MachinesTab::serverText(const Machine& m) const
{
    const core::SshProfile* p = serverOf(m);
    return p ? QStringLiteral("%1 in " APP_NAME).arg(p->name) : QString();
}

void MachinesTab::fill()
{
    const QList<Machine> all = m_net.machines();
    QList<QList<QStandardItem*>> rows;
    for (const Machine& m : all) {
        QStringList chips, tips;
        for (const core::ts::Chip& c : core::ts::chips(m, serverText(m), QStringLiteral("This Computer"))) {
            chips << c.tone + QLatin1Char('|') + c.text;
            tips << c.text;
        }
        // This computer first in A to Z order; the others by name.
        QStandardItem* name = cell(m.name, QStringLiteral("%1%2").arg(m.self ? 0 : 1).arg(m.name.toLower()));
        name->setData(m.key(), kIdRole);
        name->setData(chips, kMoreRole);
        name->setToolTip(((m.dnsName.isEmpty() ? QStringList{m.name} : QStringList{m.dnsName}) << tips).join(QLatin1Char('\n')));
        QStringList state;
        if (m.online) state << QStringLiteral("online");
        if (m.needsAttention()) state << QStringLiteral("attention");
        name->setData(state, kStateRole);
        name->setData(QStringList{m.name, m.dnsName, m.hostname, m.ip, m.ip6, m.system, m.version, m.user, chips.join(QLatin1Char(' '))}.join(QLatin1Char(' ')), kTextRole);
        QStandardItem* version = cell(m.version, versionKey(m.version));
        version->setData(m.system, kMoreRole);
        // Connected first, then the most recently seen.
        const QString seen = m.lastSeen.isValid() ? QStringLiteral("%1").arg(9999999999LL - m.lastSeen.toSecsSinceEpoch(), 10, 10, QLatin1Char('0')) : QStringLiteral("9999999999");
        QStandardItem* status = cell(m.statusText(), (m.online ? QStringLiteral("0") : QStringLiteral("1")) + seen);
        status->setData(m.online, kMoreRole);
        rows << QList<QStandardItem*>{name, cell(m.ip, addressKey(m.ip)), version, status, cell(QString(), 0)};
    }
    // The filter's own facts aren't in the cells refill() compares: they go in first.
    for (int r = 0; r < qMin<int>(rows.size(), m_model->rowCount()); ++r)
        if (m_model->item(r, 0)->data(kIdRole) == rows.at(r).at(0)->data(kIdRole))
            for (const int role : {kStateRole, kTextRole})
                if (m_model->item(r, 0)->data(role) != rows.at(r).at(0)->data(role)) m_model->item(r, 0)->setData(rows.at(r).at(0)->data(role), role);
    refill(m_table, m_model, rows);
    const bool none = m_table->model()->rowCount() == 0;
    QString why = QStringLiteral("No Machines Found");
    if (all.isEmpty()) {
        const core::TailscaleStatus& here = m_net.here();
        why = m_net.isLoading(Tailnet::Machines) ? QStringLiteral("Reading Your Machines…")
              : !m_net.hasKey() && !here.error.isEmpty() ? here.error
              : !m_net.hasKey() && here.state == QLatin1String("NeedsLogin") ? QStringLiteral("Sign in to Tailscale on this computer, or connect with a key.")
                                                                              : QStringLiteral("No Machines Yet");
    }
    static_cast<EmptyText*>(m_empty)->show(why, none);
    if (!none && m_table->selectionModel()->selectedRows().isEmpty()) m_table->selectRow(0);
    showDetails();
}

Machine MachinesTab::chosen() const { return m_net.machine(selectedIds(m_table).value(0)); }

void MachinesTab::choose(const QString& nameOrId)
{
    const Machine m = m_net.machine(nameOrId);
    if (!m.name.isEmpty()) selectId(m_table, m.key());
}

void MachinesTab::showDetails()
{
    const Machine m = chosen();
    m_details->setVisible(width() >= kDetailsFrom && !m.name.isEmpty());
    if (m.name.isEmpty()) return;
    m_title->setText(m.name.toUpper());
    const QList<QPair<QString, QString>> facts = core::ts::facts(m, serverText(m), false);
    if (facts != m_facts) {
        m_facts = facts;
        while (QLayoutItem* it = m_factsHolder->layout()->takeAt(0)) {
            if (it->widget()) {
                it->widget()->setParent(nullptr);
                it->widget()->deleteLater();
            }
            delete it;
        }
        auto* w = new QWidget;
        auto* f = new QFormLayout(w);
        f->setContentsMargins(0, 0, 0, 0);
        f->setHorizontalSpacing(14);
        f->setVerticalSpacing(7);
        for (const auto& one : facts) {
            auto* k = new QLabel(one.first);
            k->setObjectName(QStringLiteral("muted"));
            auto* l = new QLabel(one.second);
            l->setTextFormat(Qt::PlainText);
            l->setWordWrap(true);
            l->setTextInteractionFlags(Qt::TextSelectableByMouse);
            if (one.first == QLatin1String("Status") && m.online) l->setProperty("tone", QStringLiteral("ok"));
            if (one.first == QLatin1String("Sign-In Ends") && (m.expired() || m.expiresSoon())) l->setProperty("tone", QStringLiteral("warn"));
            f->addRow(k, l);
        }
        m_factsHolder->layout()->addWidget(w);
    }
    const QString why = m.external ? core::ts::kTheirs : m_net.whyNot("devices:core");
    auto may = [](QWidget* w, bool on, const QString& reason, const QString& usual = QString()) {
        w->setEnabled(on);
        w->setToolTip(on ? usual : reason);
    };
    const QSignalBlocker quiet(m_never);
    m_never->setChecked(m.keyNeverExpires);
    m_never->setVisible(m.keyKnown && m.tags.isEmpty());
    may(m_never, why.isEmpty(), why);
    m_neverNote->setVisible(m_never->isVisibleTo(m_details) && !m.external);
    m_neverNote->setText(core::ts::neverText(m));
    const core::SshProfile* p = serverOf(m);
    may(m_console, p != nullptr, QStringLiteral("It isn't one of your servers. More > Use for Server makes it one's Tailscale address."),
        p ? QStringLiteral("Opens a session on %1 (%2).").arg(p->name, p->user) : QString());
    may(m_ping, !m.self && !NetworkPage::tailscaleTool().isEmpty(), m.self ? QStringLiteral("It's this computer.") : QStringLiteral("Tailscale isn't installed on this computer."),
        QStringLiteral("Asks the machine through Tailscale and says how long the answer took, and by which way it came."));
    may(m_rename, why.isEmpty(), why);
    may(m_remove, why.isEmpty(), why);
    if (m_testOf != m.key()) m_test->clear();
    m_test->setVisible(!m_test->text().isEmpty());
}

QMenu* MachinesTab::machineMenu(const Machine& m, QWidget* parent)
{
    auto* menu = new QMenu(parent);
    menu->setToolTipsVisible(true);
    const QString theirs = m.external ? core::ts::kTheirs : QString();
    const QString core = !theirs.isEmpty() ? theirs : m_net.whyNot("devices:core");
    const QString routes = !theirs.isEmpty() ? theirs : m_net.whyNot("devices:routes");
    const QString tool = NetworkPage::tailscaleTool().isEmpty() ? QStringLiteral("Tailscale isn't installed on this computer.") : QString();
    auto add = [this, menu](const QString& text, const QString& whyNot, std::function<void()> run) {
        QAction* a = menu->addAction(text, this, std::move(run));
        menus::setAvailable(a, whyNot.isEmpty(), whyNot);
        return a;
    };
    add(QStringLiteral("Copy Address"), QString(), [m] { QApplication::clipboard()->setText(m.ip); })->setToolTip(m.ip);
    if (!m.dnsName.isEmpty()) add(QStringLiteral("Copy Name"), QString(), [m] { QApplication::clipboard()->setText(m.dnsName); })->setToolTip(m.dnsName);
    const core::SshProfile* p = serverOf(m);
    add(QStringLiteral("Open in Console"), p ? QString() : QStringLiteral("It isn't one of your servers: Use for Server makes it one's Tailscale address."),
        [this, m] { if (const core::SshProfile* s = serverOf(m)) emit openConsole(*s); });
    QMenu* use = menu->addMenu(QStringLiteral("Use for Server"));
    for (const core::SshProfile& s : m_s.servers) {
        QAction* a = use->addAction(s.name, this, [this, name = s.name, m] { useForServer(name, m); });
        a->setCheckable(true);
        a->setChecked(s.tailscaleHost == m.ip);
    }
    menus::setAvailable(use->menuAction(), !m_s.servers.isEmpty() && !m.self, m.self ? QStringLiteral("It's this computer.") : QStringLiteral("Add a server on the Server page first."),
                        QStringLiteral("Says that this machine is one of your servers. Its Tailscale address is then used whenever the home address doesn't answer."));
    menu->addSeparator();
    const QString away = m.self ? QStringLiteral("It's this computer.") : !tool.isEmpty() ? tool : QString();
    add(QStringLiteral("Test the Connection"), away, [this, m] { choose(m.key()); testConnection(m); });
    add(QStringLiteral("Send Files…"), !away.isEmpty() ? away : !m.online ? QStringLiteral("It isn't connected right now.") : QString(), [this, m] { sendFiles(m); });
    add(QStringLiteral("Share…"), !theirs.isEmpty() ? theirs : !m_net.hasKey() ? m_net.whyNot("devices:core") : m_net.isPersonal() ? QString()
            : QStringLiteral("Tailscale lets only an access token share a machine, not a trust credential."),
        [this, m] {
            AskDialog* d = tsdialogs::share(m_net, m, this);
            connect(d, &AskDialog::worked, this, [this, m](const QString& link) {
                tsdialogs::once(QStringLiteral("Share %1").arg(m.name), QStringLiteral("Send this link to the person who should reach %1. It works once.").arg(m.name), link, this)->open();
            });
            open(d, QStringLiteral("The link for %1 is made.").arg(m.name));
        });
    menu->addSeparator();
    if (!m.authorized)
        add(QStringLiteral("Approve"), core, [this, m] { m_net.setAuthorized(m.id, true, told(QStringLiteral("%1 may join the network.").arg(m.name))); });
    add(QStringLiteral("Rename…"), core, [this, m] { rename(m); });
    const QString key = !core.isEmpty() ? core : !m.tags.isEmpty() ? QStringLiteral("A tagged machine's sign-in never ends.") : QString();
    add(m.keyNeverExpires ? QStringLiteral("Enable Key Expiry") : QStringLiteral("Disable Key Expiry"), key, [this, m] { setNeverExpires(m, !m.keyNeverExpires); });
    add(QStringLiteral("Review Routes…"), routes, [this, m] { open(tsdialogs::routes(m_net, m, this), QStringLiteral("The routes of %1 are saved.").arg(m.name)); });
    add(QStringLiteral("Tags…"), core, [this, m] { open(tsdialogs::tags(m_net, m, this), QStringLiteral("The tags of %1 are saved.").arg(m.name)); });
    add(QStringLiteral("Change Address…"), core, [this, m] { open(tsdialogs::address(m_net, m, this), QStringLiteral("%1 has its new address.").arg(m.name)); });
    menu->addSeparator();
    add(QStringLiteral("All Details…"), QString(), [this, m] { tsdialogs::details(m, serverOf(m) ? serverOf(m)->name : QString(), this)->open(); });
    menu->addSeparator();
    add(QStringLiteral("End Its Sign-In…"), key, [this, m] { open(tsdialogs::endSignIn(m_net, m, this), QStringLiteral("%1 is signed out.").arg(m.name)); });
    add(QStringLiteral("Remove From Tailscale…"), core, [this, m] { removeMachine(m); });
    return menu;
}

void MachinesTab::rename(const Machine& m) { open(tsdialogs::rename(m_net, m, this), QStringLiteral("%1 has its new name.").arg(m.name)); }

void MachinesTab::removeMachine(const Machine& m)
{
    const core::SshProfile* p = serverOf(m);
    open(tsdialogs::remove(m_net, m, p ? p->name : QString(), this), QStringLiteral("%1 is removed from Tailscale.").arg(m.name));
}

void MachinesTab::setNeverExpires(const Machine& m, bool never)
{
    m_never->setEnabled(false);      // until Tailscale has answered: then the machines are read again
    m_net.setKeyNeverExpires(m.id, never, [this, say = told(never ? QStringLiteral("%1 stays signed in for good.").arg(m.name)
                                                                  : QStringLiteral("%1's sign-in ends again.").arg(m.name))](bool ok, const QString& text) {
        say(ok, text);
        if (!ok) showDetails();      // the box back to how it is
    });
}

void MachinesTab::useForServer(const QString& server, const Machine& m)
{
    for (core::SshProfile& p : m_s.servers) {
        if (p.name != server) continue;
        p.tailscaleHost = m.ip;      // the address, not the name: it works without Tailscale's own DNS too
        emit settingsChanged();
        emit serverEdited();
        emit said(QStringLiteral("%1 is %2 in Tailscale (%3): used when its home address doesn't answer.").arg(server, m.name, m.ip), false);
        fill();
        return;
    }
}

void MachinesTab::testConnection(const Machine& m)
{
    const QString tool = NetworkPage::tailscaleTool();
    if (tool.isEmpty() || m.self || m.ip.isEmpty()) return;
    m_testOf = m.key();
    auto show = [this, id = m.key()](const QString& text, const char* tone) {
        if (m_testOf != id) return;
        m_test->setText(text);
        m_test->setProperty("tone", QLatin1String(tone));
        m_test->style()->unpolish(m_test);
        m_test->style()->polish(m_test);
        m_test->setVisible(true);
    };
    show(QStringLiteral("Asking %1…").arg(m.name), "");
    m_ping->setEnabled(false);
    runTool(this, tool, {QStringLiteral("ping"), QStringLiteral("--c"), QStringLiteral("5"), QStringLiteral("--timeout"), QStringLiteral("3s"), m.ip}, 25000,
            [this, show, m](int, const QString& out, const QString& err) {
                const QString text = core::ts::pingText(out + QLatin1Char('\n') + err);
                m_ping->setEnabled(true);
                const QString words = text.isEmpty() ? QStringLiteral("%1 doesn't answer. Is it on, and is Tailscale connected on it?").arg(m.name)
                                                    : QStringLiteral("%1 answers. %2.").arg(m.name, text);
                show(words, text.isEmpty() ? "err" : "ok");
                if (!m_details->isVisible()) emit said(words, text.isEmpty());
                emit lookAgain();
            });
}

void MachinesTab::sendFiles(const Machine& m)
{
    const QStringList files = QFileDialog::getOpenFileNames(this, QStringLiteral("Send Files to %1").arg(m.name), QDir::homePath(), QString(), nullptr, filedialogs::options());
    if (files.isEmpty()) return;
    const QString what = files.size() == 1 ? QFileInfo(files.first()).fileName() : core::fmt::countOf(files.size(), QStringLiteral("file"), QStringLiteral("files"));
    emit said(QStringLiteral("Sending %1 to %2…").arg(what, m.name), false);
    QStringList args{QStringLiteral("file"), QStringLiteral("cp")};
    for (const QString& f : files) args << QDir::toNativeSeparators(f);
    args << m.ip + QLatin1Char(':');
    runTool(this, NetworkPage::tailscaleTool(), args, 6 * 3600 * 1000, [this, what, m](int code, const QString& out, const QString& err) {
        if (code == 0) emit said(QStringLiteral("%1 sent to %2. It's in Tailscale's own folder there until it's saved.").arg(what, m.name), false);
        else emit said(QStringLiteral("%1 wasn't sent to %2: %3").arg(what, m.name, (err + out).trimmed().right(300)), true);
    });
}

void MachinesTab::resizeEvent(QResizeEvent* e)
{
    TailTab::resizeEvent(e);
    m_details->setVisible(width() >= kDetailsFrom && !chosen().name.isEmpty());
}

void MachinesTab::resetView()
{
    m_table->resetColumns();
    m_show->setCurrentIndex(0);
    m_search->clear();
}

void MachinesTab::saveState() { m_table->keepState(); }
void MachinesTab::focusSearch() { m_search->setFocus(Qt::ShortcutFocusReason); }
void MachinesTab::applyLook() { m_table->viewport()->update(); }
