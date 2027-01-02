#include "RoomPage.h"

#include "AppData.h"
#include "Asks.h"
#include "BackupParts.h"
#include "DashParts.h"
#include "Dashboard.h"
#include "FileIcons.h"
#include "FilesChrome.h"
#include "Jobs.h"
#include "JellyfinClient.h"
#include "LibraryCheckPage.h"
#include "LibraryCheckParts.h"
#include "LibraryChecker.h"
#include "ListTable.h"
#include "MenuHelp.h"
#include "Notice.h"
#include "PageTable.h"
#include "PathCells.h"
#include "PathCombo.h"
#include "ReadOnly.h"
#include "RoomParts.h"
#include "RoomSample.h"
#include "RowList.h"
#include "ScrollArea.h"
#include "Settings.h"
#include "SpaceLists.h"
#include "Themes.h"
#include "core/Format.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QStyle>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

using namespace core::room;
namespace fmt = core::fmt;
using roomparts::RoomBar;
using roomparts::day;
using roomparts::ExactList;
using roomparts::KindRow;

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }

constexpr int kColumns = 240, kNarrow = 640;
enum Column { Tick, Name, When, Worth, Size, ColumnCount };

// "today at 9:14 AM", "December 3 at 9:14 AM"
QString whenText(const QDateTime& t, const QDateTime& now)
{
    const QDate d = t.toLocalTime().date(), today = now.toLocalTime().date();
    return q("%1 at %2").arg(d == today ? q("today") : d == today.addDays(-1) ? q("yesterday") : day(d, today), QLocale::system().toString(t.toLocalTime().time(), QLocale::ShortFormat));
}

QString files(int n) { return fmt::countOf(n, q("file"), q("files")); }

QString iconOf(Kind k) { return k == Kind::LeftOver ? q("file") : q("copy"); }

constexpr int kPlaceRole = Qt::UserRole + 47;

// Off: gray, all of the row. The columns beside the name are quiet.
class Cell : public HoverDelegate {
public:
    using HoverDelegate::HoverDelegate;

protected:
    void paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        QStyleOptionViewItem opt(o);
        initStyleOption(&opt, i);
        const bool off = i.siblingAtColumn(0).data(pagetable::kToneRole).toString() == QLatin1String("off");
        if (off || i.column() == When || i.column() == Worth) {
            QColor ink = o.palette.color(QPalette::Active, o.state & QStyle::State_Selected ? QPalette::HighlightedText : QPalette::PlaceholderText);
            for (const QPalette::ColorRole role : {QPalette::Text, QPalette::HighlightedText})
                for (const QPalette::ColorGroup g : {QPalette::Active, QPalette::Inactive}) opt.palette.setColor(g, role, ink);
        }
        o.widget->style()->drawControl(QStyle::CE_ItemViewItem, &opt, p, o.widget);
        // Behind the name, as far as there is room: where it lies. Two copies of a film have the same title.
        const QString place = i.data(kPlaceRole).toString();
        if (place.isEmpty()) return;
        const QRect r = o.widget->style()->subElementRect(QStyle::SE_ItemViewItemText, &opt, o.widget);
        const QFontMetrics fm(opt.font);
        const int left = r.left() + o.widget->style()->pixelMetric(QStyle::PM_FocusFrameHMargin, &opt, o.widget) + 1 + fm.horizontalAdvance(opt.text) + 12, room = opt.rect.right() - 8 - left;
        if (room < pathcells::kFolderLeast) return;
        p->save();
        p->setFont(opt.font);
        p->setPen(pathcells::quiet(opt, o.widget));
        p->drawText(QRect(left, opt.rect.top(), room, opt.rect.height()), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(place, Qt::ElideMiddle, room));
        p->restore();
    }
};

}  // namespace

RoomPage::RoomPage(Settings& s, LibraryCheckPage* checks, QWidget* parent) : Page(parent), m_s(s), m_checks(checks), m_run(new RoomRunner(s, checks->connection(), checks->checker(), this))
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* body = new QWidget;
    auto* b = new QVBoxLayout(body);
    b->setContentsMargins(gaps::kCards, gaps::kCards, gaps::kCards, gaps::kCards);
    b->setSpacing(0);
    v->addWidget(body, 1);
    m_notice = new Notice;
    b->addWidget(m_notice, 1);
    m_content = new QWidget;
    auto* c = new QVBoxLayout(m_content);
    c->setContentsMargins(0, 0, 0, 0);
    c->setSpacing(gaps::kCards);
    b->addWidget(m_content, 1);
    makeTop();
    c->addWidget(m_top);
    makeBoard();
    c->addWidget(m_board, 1);
    LineUp::with(this, {m_top});

    m_bottomBar = new QFrame;
    m_bottomBar->setObjectName(q("bottomBar"));
    auto* bb = new QHBoxLayout(m_bottomBar);
    bb->setContentsMargins(14, 10, 14, 10);
    bb->setSpacing(10);
    m_bottom = new ElideLabel;
    m_bottom->setObjectName(q("muted"));
    m_none = new QPushButton(q("Choose None"));
    m_go = new QPushButton(q("Free Up…"));
    m_go->setObjectName(q("primary"));
    bb->addWidget(m_bottom, 1);
    bb->addWidget(m_none);
    bb->addWidget(m_go);
    v->addWidget(m_bottomBar);
    connect(m_none, &QPushButton::clicked, this, [this] {
        m_chosen.clear();
        showTicks();
    });
    connect(m_go, &QPushButton::clicked, this, [this] {
        untell();
        if (m_run->work() != RoomRunner::Work::None && m_run->work() != RoomRunner::Work::Looking) m_run->stop();
        else freeUp();
    });
    makeMenu();

    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(600);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] { m_s.save(appdata::settingsFile()); });
    connect(m_run, &RoomRunner::changed, this, [this] {
        fillDrives();
        // What isn't there any more, or can't go now, isn't chosen any more either.
        QSet<QString> can;
        for (const Offer& o : m_run->found().offers)
            if (o.cannot.isEmpty()) can << o.id;
        m_chosen.removeIf([&can](const QString& id) { return !can.contains(id); });
        if (!m_kindChosen) {
            qint64 most = 0;
            for (const Kind k : kinds())
                if (const qint64 all = m_run->found().size(k); all > most) {
                    most = all;
                    m_kind = k;
                }
        }
        showAll();
        lookSoon();
    });
    connect(m_run, &RoomRunner::progress, this, [this] {
        showNotice();
        showTop();
        showTrash();
        showBottom();
        tellJob();
        emit statusChanged();
    });
    connect(m_checks, &Page::statusChanged, this, &RoomPage::connected);
    connect(m_checks, &LibraryCheckPage::connectionChanged, this, &RoomPage::connected);
    connect(m_checks->checker(), &LibraryChecker::progress, this, [this] {
        showNotice();
        showTop();
        showTrash();
        showBottom();
        lookSoon();                                               // (a check has ended)
    });
    connect(&ReadOnly::all(), &ReadOnly::changed, this, &RoomPage::showBottom);
    // Days go by while it is open: what can go for good is counted again. Nothing is done by itself.
    m_day.setInterval(60 * 1000);
    connect(&m_day, &QTimer::timeout, this, [this] {
        showTrash();
        emit badgeChanged();
    });
    m_day.start();
    m_run->choose(QString());
    m_run->checked();
    showAll();
}

RoomPage::~RoomPage() = default;

// ---------------------------------------------------------------------------------------------------------------
// The drive, and how much of what can go is chosen

void RoomPage::makeTop()
{
    m_top = new QFrame;
    m_top->setObjectName(q("card"));
    auto* v = new QVBoxLayout(m_top);
    v->setContentsMargins(14, 11, 14, 11);
    v->setSpacing(12);
    auto* h = new QHBoxLayout;
    h->setSpacing(9);
    m_drive = new PathCombo(16, nullptr, Qt::ElideRight);
    m_drive->setAccessibleName(q("Drive"));
    m_server = new PathCombo(14, nullptr, Qt::ElideRight);
    m_server->setAccessibleName(q("Server"));
    m_facts = new ElideLabel;
    m_facts->setObjectName(q("muted"));
    m_sum = new QLabel;
    m_sum->setObjectName(q("value"));
    m_left = new QLabel;
    m_left->setObjectName(q("muted"));
    h->addWidget(m_drive);
    h->addWidget(m_server);
    h->addSpacing(4);
    h->addWidget(m_facts, 1);
    h->addSpacing(4);
    h->addWidget(m_sum);
    h->addWidget(m_left);
    v->addLayout(h);
    m_bar = new RoomBar;
    v->addWidget(m_bar);
    connect(m_drive, &QComboBox::activated, this, [this] {
        const QString mount = m_drive->currentData().toString();
        if (mount == m_run->input().drive) return;
        m_s.roomDrive = m_run->input().server + QLatin1Char('\t') + mount;
        saveSoon();
        m_chosen.clear();
        m_run->choose(mount);
    });
    connect(m_server, &QComboBox::activated, this, [this] {
        m_chosen.clear();
        m_kindChosen = false;
        m_checks->useServer(m_server->currentData().toString());
    });
}

QString RoomPage::driveName() const
{
    const core::facts::Drive* d = m_run->drive();
    return d ? d->title() : q("the drive");
}

void RoomPage::fillDrives()
{
    const auto& all = m_run->drives();
    const QSignalBlocker quiet(m_drive);
    QStringList now, then;
    for (const auto& d : all) now << d.mount;
    for (int i = 0; i < m_drive->count(); ++i) then << m_drive->itemData(i).toString();
    if (now != then) {
        m_drive->clear();
        for (const auto& d : all) m_drive->addItem(d.title(), d.mount);
    }
    if (all.isEmpty() || m_filling) return;
    if (!now.contains(m_run->input().drive)) {
        // The one that was chosen for this server, else the fullest
        QString mount = m_s.roomDrive.section(QLatin1Char('\t'), 0, 0) == m_run->input().server ? m_s.roomDrive.section(QLatin1Char('\t'), 1) : QString();
        if (!now.contains(mount)) mount = std::max_element(all.cbegin(), all.cend(), [](const auto& a, const auto& b) { return a.used() < b.used(); })->mount;
        m_filling = true;
        m_run->choose(mount);
        m_filling = false;
    }
    m_drive->setCurrentIndex(m_drive->findData(m_run->input().drive));
}

void RoomPage::showTop()
{
    const Input& in = m_run->input();
    const core::facts::Drive* d = m_run->drive();
    QStringList facts;
    if (d) facts << q("%1, %2 free of %3.").arg(in.server, fmt::size(d->free), fmt::size(d->total));
    else facts << in.server + QLatin1Char('.');
    if (m_run->isSample()) facts << q("Looked through today at 9:14 AM.");
    else if (m_checks->checker()->isChecked()) facts << q("Looked through %1.").arg(whenText(m_checks->checker()->report().at, m_run->now()));
    m_facts->setText(facts.join(QLatin1Char(' ')));
    m_facts->setToolTip(m_run->problem().isEmpty() ? facts.join(QLatin1Char('\n')) : m_run->problem());

    const QList<Offer> l = chosen();
    qint64 all = 0;
    QHash<int, qint64> of;
    for (const Offer& o : l) {
        all += o.size();
        of[int(o.kind)] += o.size();
    }
    qint64 can = 0;
    for (const Kind k : kinds()) can += m_run->found().size(k);
    m_sum->setText(all ? q("%1 chosen").arg(fmt::size(all)) : can ? q("%1 can go").arg(fmt::size(can)) : QString());
    m_left->setText(all ? q("of %1").arg(fmt::size(can)) : QString());
    m_left->setVisible(all > 0);                              // empty it would keep its gap, and the sum would stand off the edge
    QList<RoomBar::Part> parts;
    for (const Kind k : kinds())
        if (of.value(int(k))) parts << RoomBar::Part{shortTitle(k), core::room::title(k), q("%1: %2").arg(core::room::title(k), fmt::size(of.value(int(k)))), of.value(int(k))};
    m_bar->show(parts, can, can ? q("Nothing is ticked yet") : QString());

    const QSignalBlocker quiet(m_server);
    QStringList now, then;
    for (const core::SshProfile& p : m_s.servers) now << p.name;
    for (int i = 0; i < m_server->count(); ++i) then << m_server->itemData(i).toString();
    if (now != then) {
        m_server->clear();
        for (const QString& n : std::as_const(now)) m_server->addItem(n, n);
        ReadOnly::mark(m_server);
    }
    m_server->setCurrentIndex(m_server->findData(in.server));
    m_server->setVisible(now.size() > 1);
    const bool busy = m_run->isBusy() || m_checks->checker()->isBusy() || m_checks->isConnecting() || m_preparing;
    m_server->setEnabled(!busy);
    m_server->setToolTip(busy ? q("Something is still being done on this server.") : q("Which of your servers."));
    m_drive->setEnabled(m_drive->count() > 0 && !busy);
    m_drive->setToolTip(!m_drive->count() ? q("The drives aren't known yet.") : busy ? q("Something is still being done on this server.") : q("Only what is on this drive is offered: files on another one give it no room."));
}

// ---------------------------------------------------------------------------------------------------------------
// The cards

void RoomPage::makeBoard()
{
    m_board = new Dashboard(m_s, key());
    m_board->setProperty("thin", true);
    m_board->grid()->setFine(kColumns, kNarrow);
    m_board->grid()->setRowHeights(7.5 - DashGrid::kGap, 26 - DashGrid::kGap, 8);
    connect(m_board, &Dashboard::changed, this, &RoomPage::saveSoon);
    m_listHead = new backupparts::HeadText;
    m_board->add({.id = q("from"), .name = q("Recoverable Space"), .usual = QRect(0, 0, 240, 18), .least = QSize(80, 18), .fill = [this](QVBoxLayout* b) { makeFrom(b); },
                  .tip = q("Each kind of thing that could go, and how much of it is chosen."), .folds = true});
    m_board->add({.id = q("list"), .name = q("What Could Go"), .usual = QRect(0, 18, 240, 45), .least = QSize(80, 30), .fill = [this](QVBoxLayout* b) { makeList(b); },
                  .tip = q("The files of the chosen kind. A tick chooses one."), .folds = true, .beside = [this] { return m_listHead; }});
    m_board->add({.id = q("trash"), .name = q("In the Trash"), .usual = QRect(0, 63, 240, 15), .least = QSize(70, 13), .fill = [this](QVBoxLayout* b) { makeTrash(b); },
                  .tip = q("What this page moved to the Trash, and what of it can go for good."), .folds = true});
    m_board->start();
    for (const QString& id : {q("from"), q("list"), q("trash")})  // taken away: its parts are needed all the same
        if (!m_board->grid()->card(id)) {
            m_board->grid()->setShown(id, true);
            m_board->grid()->setShown(id, false);
        }
}

void RoomPage::makeFrom(QVBoxLayout* b)
{
    auto* rows = new QWidget;
    auto* h = new QHBoxLayout(rows);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(8);
    for (const Kind k : kinds()) {
        auto* r = new KindRow(iconOf(k), core::room::title(k));
        m_kinds.insert(int(k), r);
        connect(r, &QAbstractButton::clicked, this, [this, k] { openKind(k); });
        h->addWidget(r, 1);
    }
    b->addWidget(dash::scrolled(rows), 1);
}

void RoomPage::makeList(QVBoxLayout* b)
{
    m_search = new SearchBox;
    m_search->setPlaceholderText(q("Search"));
    m_search->setClearButtonEnabled(true);
    m_filter = new pagetable::RowFilter(this);
    m_table = pagetable::table(this, {QString(), q("Film"), q("Added"), q("Worth Knowing"), q("Size")}, &m_model, m_filter);
    m_table->setObjectName(q("roomFiles"));
    m_table->setAccessibleName(q("What Could Go"));
    m_table->setItemDelegate(new Cell(m_table));
    m_table->setItemDelegateForColumn(Tick, new spacelist::TickCell(m_table));
    m_table->verticalHeader()->setDefaultSectionSize(31);
    m_table->setMinimumHeight(70);
    m_table->setTabKeyNavigation(false);
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    m_model->setHeaderData(Size, Qt::Horizontal, int(Qt::AlignRight | Qt::AlignVCenter), Qt::TextAlignmentRole);
    ListColumns c;
    c.key = q("room_list");
    c.widths = {38, 262, 116, 330, 86};
    c.least = {0, 150, 0, 110, 0};
    c.fill = Name;
    c.fillMin = 190;
    c.minWidth = 38;
    c.sortColumn = Size;
    c.sortOrder = Qt::DescendingOrder;
    c.goFirst = {When, Worth};
    m_table->setColumns(c, &m_s.listStates[c.key], &m_s.tablesKeepWidths);
    m_empty = new pagetable::EmptyText(m_table);
    m_all = new librarycheck::AllBox(m_table->horizontalHeader());
    m_all->setTristate(true);
    m_all->setFocusPolicy(Qt::NoFocus);
    m_all->setAccessibleName(q("Tick All"));
    m_all->setCursor(Qt::ArrowCursor);
    const auto place = [this] {
        QHeaderView* h = m_table->horizontalHeader();
        const QSize z = m_all->sizeHint();
        m_all->setGeometry(h->sectionViewportPosition(Tick) + 9, (h->height() - z.height()) / 2, qMin(z.width(), 20), z.height());
        m_all->raise();
    };
    connect(m_table->horizontalHeader(), &QHeaderView::sectionResized, this, place);
    connect(m_table->horizontalHeader(), &QHeaderView::sectionMoved, this, place);
    connect(m_table->horizontalHeader(), &QHeaderView::geometriesChanged, this, place);
    connect(m_table->horizontalScrollBar(), &QScrollBar::valueChanged, this, place);
    connect(m_all, &QCheckBox::clicked, this, [this] {
        const bool on = m_all->checkState() == Qt::Checked;
        QStringList ids;                                          // those that are seen, as the list has them
        for (int r = 0; r < m_filter->rowCount(); ++r) ids << m_filter->index(r, 0).data(pagetable::kIdRole).toString();
        tick(ids, on);
    });
    connect(m_table, &ListTable::columnsChanged, this, &RoomPage::saveSoon);
    connect(m_table, &QWidget::customContextMenuRequested, this, &RoomPage::rowMenu);
    m_table->installEventFilter(this);
    m_table->viewport()->installEventFilter(this);
    connect(m_search, &QLineEdit::textChanged, this, [this] {
        m_filter->look(m_search->text(), q("all"));
        showTicks();
    });
    b->addWidget(m_search);
    b->addWidget(m_table, 1);
}

void RoomPage::makeTrash(QVBoxLayout* b)
{
    m_trashText = new QLabel;
    m_trashText->setObjectName(q("value"));
    m_trashText->setTextFormat(Qt::PlainText);
    m_trashMore = pagetable::note({});
    m_trashMore->setTextFormat(Qt::PlainText);
    m_back = new QPushButton(q("Put Back…"));
    m_emptyButton = new QPushButton(q("Empty…"));
    auto* h = new QHBoxLayout;
    h->setSpacing(8);
    auto* words = new QVBoxLayout;
    words->setSpacing(3);
    words->addWidget(m_trashText);
    words->addWidget(m_trashMore);
    h->addLayout(words, 1);
    h->addWidget(m_back, 0, Qt::AlignVCenter);
    h->addWidget(m_emptyButton, 0, Qt::AlignVCenter);
    b->addStretch(1);
    b->addLayout(h);
    b->addStretch(1);
    connect(m_emptyButton, &QPushButton::clicked, this, &RoomPage::emptyDue);
    connect(m_back, &QPushButton::clicked, this, &RoomPage::putBack);
}

void RoomPage::makeMenu()
{
    m_menu = new QMenu(title(), this);
    m_menu->setToolTipsVisible(true);
    QAction* go = m_menu->addAction(q("&Free Up…"), this, &RoomPage::freeUp);
    QAction* none = m_menu->addAction(q("Choose &None"), m_none, &QPushButton::click);
    QAction* stop = m_menu->addAction(q("S&top"), this, [this] { m_run->stop(); });
    QAction* undo = m_menu->addAction(q("&Undo Move to Trash"), this, &RoomPage::undo);
    undo->setShortcut(QKeySequence::Undo);
    undo->setProperty("undo", true);                           // (Edit > Undo is this one)
    m_menu->addSeparator();
    QAction* empty = m_menu->addAction(q("&Empty What Can Go for Good…"), this, &RoomPage::emptyDue);
    QAction* back = m_menu->addAction(q("&Put Back…"), this, &RoomPage::putBack);
    m_menu->addSeparator();
    QAction* look = m_menu->addAction(q("&Look Again"), this, [this] {
        untell();
        m_run->look();
    });
    QAction* check = m_menu->addAction(q("New Library &Check"), this, [this] { m_checks->checkNow(); });
    QAction* cards = m_menu->addAction(q("Cu&stomize Cards"), this, [this] { m_board->setCustomizing(!m_board->customizing()); });
    cards->setCheckable(true);
    m_menu->addSeparator();
    QAction* on = m_menu->addAction(q("C&onnect"), this, [this] { m_checks->connectHere(false, this); });
    connect(m_menu, &QMenu::aboutToShow, this, [this, go, none, stop, undo, empty, back, look, check, cards, on] {
        const QString no = whyNoFreeUp(), busy = m_run->whyNot();
        const bool usable = isUsable(), moving = m_run->isBusy() && m_run->work() != RoomRunner::Work::Looking;
        menus::setAvailable(go, no.isEmpty(), no);
        menus::setAvailable(none, !m_chosen.isEmpty(), q("Nothing is chosen."));
        menus::setAvailable(stop, moving && !m_run->isStopping(), moving ? q("It is being stopped.") : q("Nothing is running."));
        menus::setAvailable(undo, m_undo && busy.isEmpty(), m_undo ? busy : q("Nothing was moved since Packrat was started."));
        menus::setAvailable(empty, !m_run->due().isEmpty() && busy.isEmpty(), m_run->due().isEmpty() ? q("Nothing can go for good yet.") : busy);
        menus::setAvailable(back, !m_run->kept().isEmpty() && busy.isEmpty(), m_run->kept().isEmpty() ? q("Nothing of this page is in the Trash.") : busy);
        menus::setAvailable(look, m_checks->isConnected() && busy.isEmpty(), m_checks->isConnected() ? busy : q("Connect to the server first."));
        const bool idle = !m_checks->checker()->isBusy() && !m_run->isBusy() && !m_checks->isConnecting() && !m_run->isSample();
        menus::setAvailable(check, idle && m_checks->server(), m_checks->server() ? q("Something else is still being done on this server.") : q("Add a server on the Files page first."));
        cards->setChecked(m_board->customizing());
        menus::setAvailable(cards, usable, q("The cards aren't shown now."));
        menus::setAvailable(on, m_checks->server() && !m_checks->isConnected() && !m_checks->isConnecting(), m_checks->server() ? q("Already connected.") : q("Add a server on the Files page first."));
    });
    menus::releaseOnHide(m_menu);
}

// ---------------------------------------------------------------------------------------------------------------
// What is shown

bool RoomPage::isUsable() const { return m_run->isSample() || (m_checks->isConnected() && m_checks->checker()->isChecked()); }

void RoomPage::connected()
{
    const bool open = m_checks->isConnected();
    if (open != m_wasOpen) {
        m_wasOpen = open;
        if (open) {
            QTimer::singleShot(0, this, [this] { if (isVisible() && m_checks->isConnected()) m_run->lookIfOlder(10); });
        } else {
            m_undo.reset();
            m_run->forgetLook();
        }
    }
    showNotice();
    showTop();
    showBottom();
    emit statusChanged();
}

// A check brought files that weren't looked at yet: as soon as nothing else is being done, and only while the page is seen.
void RoomPage::lookSoon()
{
    if (!m_run->isStale() || !isVisible()) return;
    QTimer::singleShot(0, this, [this] { if (m_run->isStale() && isVisible() && m_checks->isConnected()) m_run->look(); });
}

void RoomPage::showAll()
{
    showNotice();
    showTop();
    showKinds();
    showList();
    showTrash();
    showBottom();
    emit badgeChanged();
    emit statusChanged();
}

void RoomPage::showNotice()
{
    const bool usable = isUsable();
    m_notice->setVisible(!usable);
    m_content->setVisible(usable);
    m_bottomBar->setVisible(usable);
    if (usable) return;
    const LibraryChecker* c = m_checks->checker();
    if (!m_checks->isConnected() && c->work() != LibraryChecker::Checking)
        return m_checks->showWay(m_notice, q("Finds what can go from a full drive without losing a film: half downloads, samples and second copies. Nothing is ticked beforehand, and what goes waits in the Trash for 7 days."),
                                 [this] { emit guideWanted(q("storage-cleanup")); });
    if (c->work() == LibraryChecker::Checking)
        return m_notice->say(q("The Library Is Being Checked"), c->doing() + q("\n\nA check only reads. What could go is listed here when it is done."), {{q("Open Media Inspection"), [this] { emit pageWanted(m_checks->key()); }}});
    m_notice->say(q("The Library Wasn't Checked Yet"), q("%1 works with what a Media Inspection finds on %2. A check only reads, and it takes a few minutes at most.").arg(title(), c->server()),
                  {{q("Check Now"), [this] { m_checks->checkNow(); }}, {q("Open Media Inspection"), [this] { emit pageWanted(m_checks->key()); }}});
}

QList<Offer> RoomPage::chosen() const
{
    QHash<QString, const Offer*> by;
    for (const Offer& o : m_run->found().offers) by.insert(o.id, &o);
    QList<Offer> l;
    for (const QString& id : m_chosen)
        if (const Offer* o = by.value(id)) l << *o;
    return l;
}

void RoomPage::tick(const QStringList& ids, bool on)
{
    QHash<QString, const Offer*> by;
    for (const Offer& o : m_run->found().offers) by.insert(o.id, &o);
    if (on) {
        Taken taken;
        for (const QString& id : std::as_const(m_chosen))
            if (const Offer* o = by.value(id)) taken.add(*o);
        const QSet<QString> had(m_chosen.cbegin(), m_chosen.cend());
        for (const QString& id : ids) {
            const Offer* o = by.value(id);
            if (!o || had.contains(id) || !o->cannot.isEmpty() || !taken.why(*o).isEmpty()) continue;
            m_chosen << id;
            taken.add(*o);
        }
    } else {
        const QSet<QString> off(ids.cbegin(), ids.cend());
        m_chosen.removeIf([&off](const QString& id) { return off.contains(id); });
    }
    untell();
    showTicks();
}

void RoomPage::showTicks()
{
    showTop();
    showKinds();
    showList();
    showBottom();
}

void RoomPage::showKinds()
{
    const Found& f = m_run->found();
    Taken taken;
    const QList<Offer> l = chosen();
    for (const Offer& o : l) taken.add(o);
    const QSet<QString> on(m_chosen.cbegin(), m_chosen.cend());
    for (const Kind k : kinds()) {
        KindRow* r = m_kinds.value(int(k));
        if (!r) continue;
        r->setChecked(k == m_kind);
        qint64 all = 0, some = 0;
        int offers = 0, things = 0, left = 0, gray = 0;
        QSet<QString> titles;
        for (const Offer& o : f.offers) {
            if (o.kind != k) continue;
            if (!o.cannot.isEmpty()) {
                ++gray;
                continue;
            }
            all += o.size();
            ++offers;
            titles << o.name;
            things += o.files();
            if (on.contains(o.id)) some += o.size();
            else if (taken.why(o).isEmpty()) ++left;
        }
        const QString films = fmt::countOf(titles.size(), q("title"), q("titles"));
        const QString under = k == Kind::LeftOver ? q("%1, half downloads and samples").arg(files(things))
                                                     : offers > titles.size() ? q("%1 of %2").arg(fmt::countOf(offers, q("copy"), q("copies")), films) : q("The second copy of %1").arg(films);
        const bool looked = m_run->isSample() || m_run->lookedAt().isValid();
        r->show(offers ? under : !looked ? q("The files are being looked at…") : gray ? q("%1, none can go right now").arg(k == Kind::LeftOver ? fmt::countOf(gray, q("file"), q("files")) : fmt::countOf(gray, q("title"), q("titles"))) : k == Kind::LeftOver ? q("Nothing is left over") : q("Nothing is there twice"),
                offers ? fmt::size(all) : QString(), !offers ? QString() : !some ? q("Nothing chosen") : !left ? q("All chosen") : q("%1 chosen").arg(fmt::size(some)), all ? double(some) / double(all) : 0, !offers);
    }
}

void RoomPage::openKind(Kind k)
{
    m_kindChosen = true;
    if (k == m_kind) return showKinds();
    m_kind = k;
    {
        const QSignalBlocker quiet(m_search);
        m_search->clear();
        m_filter->look({}, q("all"));
    }
    m_table->clearSelection();
    showKinds();
    showList();
    m_table->scrollToTop();
}

void RoomPage::showList()
{
    const Found& f = m_run->found();
    m_board->grid()->setTitle(q("list"), core::room::title(m_kind));
    const bool film = m_kind != Kind::LeftOver;
    m_model->setHeaderData(Name, Qt::Horizontal, film ? q("Title") : q("File"));
    m_model->setHeaderData(When, Qt::Horizontal, film ? q("Added") : q("Changed"));

    Taken taken;
    for (const Offer& o : chosen()) taken.add(o);
    const QSet<QString> on(m_chosen.cbegin(), m_chosen.cend());
    const QDate today = m_run->now().date();
    QList<QList<QStandardItem*>> rows;
    QList<QPair<int, bool>> states;
    int can = 0, some = 0;
    qint64 size = 0, of = 0;
    for (const Offer& o : f.offers) {
        if (o.kind != m_kind) continue;
        const bool ticked = on.contains(o.id);
        const QString why = !o.cannot.isEmpty() ? o.cannot : ticked ? QString() : taken.why(o);
        if (o.cannot.isEmpty()) {
            ++can;
            of += o.size();
        }
        if (ticked) {
            ++some;
            size += o.size();
        }
        auto* box = new QStandardItem;
        box->setData(ticked ? Qt::Checked : Qt::Unchecked, Qt::CheckStateRole);
        box->setData(ticked ? 0 : 1, pagetable::kSortRole);
        box->setData(o.id, pagetable::kIdRole);
        box->setData(why.isEmpty() ? QString() : q("off"), pagetable::kToneRole);
        box->setData(o.name + QLatin1Char(' ') + o.place + QLatin1Char(' ') + o.note, pagetable::kTextRole);
        box->setEnabled(why.isEmpty());
        auto* sizeCell = pagetable::cell(fmt::size(o.size()), o.size());
        sizeCell->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        const QList<QStandardItem*> row{box, pagetable::cell(o.name), pagetable::cell(o.when.isValid() ? day(o.when.toLocalTime().date(), today) : QString(), o.when), pagetable::cell(why.isEmpty() ? o.note : why), sizeCell};
        row.at(Name)->setData(o.place, kPlaceRole);
        QStringList tip;
        for (const Thing& t : o.things.first(qMin(o.things.size(), qsizetype(6)))) tip << t.path;
        if (o.things.size() > 6) tip << q("and %1").arg(files(int(o.things.size()) - 6));
        if (!why.isEmpty()) tip << why;
        else if (!o.note.isEmpty()) tip << o.note;
        for (QStandardItem* i : row) i->setToolTip(tip.join(QLatin1Char('\n')));
        rows << row;
        states << qMakePair(ticked ? int(Qt::Checked) : int(Qt::Unchecked), why.isEmpty());
    }
    const bool any = !rows.isEmpty();
    pagetable::refill(m_table, m_model, rows);
    for (int r = 0; r < states.size(); ++r) {                     // (its ticks aren't refill()'s)
        QStandardItem* box = m_model->item(r, Tick);
        if (box->data(Qt::CheckStateRole).toInt() != states.at(r).first) box->setData(states.at(r).first, Qt::CheckStateRole);
        if (box->isEnabled() != states.at(r).second) box->setEnabled(states.at(r).second);
    }
    m_listHead->setText(can ? q("%1 of %2 chosen, %3 of %4").arg(fmt::count(some), fmt::count(can), fmt::size(size), fmt::size(of)) : QString());

    int seen = 0, seenOn = 0;
    for (int r = 0; r < m_filter->rowCount(); ++r) {
        const QModelIndex i = m_filter->index(r, 0);
        if (i.data(pagetable::kToneRole).toString() == QLatin1String("off")) continue;
        ++seen;
        seenOn += i.data(Qt::CheckStateRole).toInt() == Qt::Checked;
    }
    m_all->setCheckState(!seenOn ? Qt::Unchecked : seenOn < seen ? Qt::PartiallyChecked : Qt::Checked);
    m_all->setEnabled(seen > 0);
    m_all->setToolTip(!seen ? q("There is nothing here that can be ticked.") : seenOn == seen ? q("Takes all ticks off.") : m_search->text().isEmpty() ? q("Ticks everything in this list.") : q("Ticks everything that was found."));
    const bool looked = m_run->isSample() || m_run->lookedAt().isValid();
    const QString none = any && !m_filter->rowCount() ? q("Nothing Found\nNo name here has “%1” in it.").arg(m_search->text().trimmed())
                         : !looked                    ? q("Looking at the Files\nHow large they are now, and whether something works on them.")
                         : m_kind == Kind::LeftOver   ? q("Nothing Is Left Over\nThe last Media Inspection found no half downloads, samples or empty films on this drive.")
                                                      : q("Nothing Is There Twice\nThe last Media Inspection found one copy of each film and show on this drive.");
    m_empty->show(none, !m_filter->rowCount());
}

void RoomPage::showTrash()
{
    const QList<Kept> all = m_run->kept(), due = m_run->due();
    QList<Kept> rest = all;
    rest.removeIf([&due](const Kept& k) { return due.contains(k); });
    const QDate today = m_run->now().date();
    m_trashText->setText(!due.isEmpty() ? (filesOf(due) == 1 ? q("1 file can go for good (%1)").arg(fmt::size(sizeOf(due))) : q("%1 can go for good (%2)").arg(files(filesOf(due)), fmt::size(sizeOf(due))))
                         : !all.isEmpty() ? q("%1 in the Trash (%2)").arg(files(filesOf(all)), fmt::size(sizeOf(all)))
                                          : q("Nothing yet"));
    QString more;
    if (!rest.isEmpty()) {
        const QDate first = std::min_element(rest.cbegin(), rest.cend(), [](const Kept& a, const Kept& b) { return a.due() < b.due(); })->due();
        more = due.isEmpty() ? q("From %1 on they can be deleted for good. Before that they can be put back.").arg(day(first, today)) : q("%1 more, %2, can go from %3 on.").arg(files(filesOf(rest)), fmt::size(sizeOf(rest)), day(first, today));
        if (due.isEmpty() && filesOf(rest) == 1) more = q("From %1 on it can be deleted for good. Before that it can be put back.").arg(day(first, today));
    } else if (all.isEmpty()) {
        more = q("What goes from here waits in the Trash of its drive for %1 days. Then it can be deleted for good here. Nothing is deleted automatically.").arg(kDays);
    } else {
        more = q("They have been in the Trash for %1 days. Nothing is deleted automatically.").arg(kDays);
    }
    m_trashMore->setText(more);
    const QString busy = m_run->isSample() ? QString() : m_run->whyNot();
    menus::setAvailable(m_emptyButton, !due.isEmpty() && busy.isEmpty(), !due.isEmpty() ? busy : all.isEmpty() ? q("Nothing of this page is in the Trash.") : q("Nothing has been in the Trash for %1 days yet. The Trash on the Files page can be emptied sooner.").arg(kDays));
    if (m_emptyButton->isEnabled()) m_emptyButton->setToolTip(q("Shows everything that would be deleted. Nothing is before a yes."));
    menus::setAvailable(m_back, !all.isEmpty() && busy.isEmpty(), !all.isEmpty() ? busy : q("Nothing of this page is in the Trash."));
    if (m_back->isEnabled()) m_back->setToolTip(q("Shows everything that would go back to where it was."));
}

QString RoomPage::whyNoFreeUp() const
{
    if (!isUsable()) return q("Connect to the server and check the library first.");
    if (m_preparing) return q("The files are being looked at once more.");
    if (!m_run->isSample())
        if (const QString why = m_run->whyNot(); !why.isEmpty()) return why;
    if (m_chosen.isEmpty()) return q("Tick something first.");
    return {};
}

void RoomPage::showBottom()
{
    const RoomRunner::Work w = m_run->work();
    const bool moving = m_run->isBusy() && w != RoomRunner::Work::Looking;
    qint64 all = 0;
    for (const Offer& o : chosen()) all += o.size();
    const core::facts::Drive* d = m_run->drive();
    const QString ro = m_run->isSample() ? QString() : ReadOnly::why(m_checks->checker()->server());
    m_bottom->setText(m_run->isStopping() && moving ? q("Stopping…")
                      : moving || w == RoomRunner::Work::Looking ? m_run->doing()
                      : m_checks->checker()->isBusy()            ? m_checks->checker()->doing()
                      : !m_run->problem().isEmpty()              ? m_run->problem()
                      : !ro.isEmpty()                            ? ro
                      : all && d                                 ? q("Once the chosen files are deleted from the Trash, %1 are free on %2.").arg(fmt::size(d->free + all), d->title())
                                                                 : q("Nothing is ticked beforehand. Every file is listed first, and nothing is moved without a yes."));
    m_go->setText(moving ? q("Stop") : all ? q("Free Up %1…").arg(fmt::size(all)) : q("Free Up…"));
    const QString no = moving ? (m_run->isStopping() ? q("It is being stopped.") : QString()) : whyNoFreeUp();
    menus::setAvailable(m_go, no.isEmpty(), no);
    if (no.isEmpty()) m_go->setToolTip(moving ? q("Stops after the few that are being worked on. What is done stays done, and can be taken back.") : q("Shows every file first. Nothing is moved before a yes."));
    menus::setAvailable(m_none, !m_chosen.isEmpty() && !moving && !m_preparing, m_chosen.isEmpty() ? q("Nothing is chosen.") : q("Something is still being done."));
}

// ---------------------------------------------------------------------------------------------------------------
// The list's keys and its menu

QStringList RoomPage::marked() const { return pagetable::selectedIds(m_table); }

void RoomPage::rowMenu(const QPoint& at)
{
    const QModelIndex i = m_table->indexAt(at);
    if (!i.isValid()) return;
    const QStringList ids = marked();
    QList<const Offer*> l;
    for (const Offer& o : m_run->found().offers)
        if (ids.contains(o.id)) l << &o;
    if (l.isEmpty()) return;
    QStringList paths;
    for (const Offer* o : std::as_const(l))
        for (const Thing& t : o->things) paths << t.path;
    const bool on = std::any_of(ids.cbegin(), ids.cend(), [this](const QString& id) { return m_chosen.contains(id); });
    const QString off = l.size() == 1 ? i.siblingAtColumn(0).data(pagetable::kToneRole).toString() == q("off") ? i.siblingAtColumn(Worth).data().toString() : QString() : QString();
    auto* m = new PopMenu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    if (on) m->add(q("minus"), q("Take the Tick Off"), [this, ids] { tick(ids, false); }, Qt::Key_Space);
    else menus::setAvailable(m->add(q("check"), q("Tick"), [this, ids] { tick(ids, true); }, Qt::Key_Space), off.isEmpty(), off);
    m->addSeparator();
    menus::setAvailable(m->add(q("folder"), q("Show in Files"), [this, path = paths.first()] { emit fileWanted(m_run->input().server, path); }), l.size() == 1, q("Only one at a time."));
    m->add(q("link"), paths.size() == 1 ? q("Copy Path") : q("Copy Paths"), [paths] { QApplication::clipboard()->setText(paths.join(QLatin1Char('\n'))); });
    m->popup(m_table->viewport()->mapToGlobal(at));
}

bool RoomPage::eventFilter(QObject* o, QEvent* e)
{
    if (m_table && o == m_table->viewport() && (e->type() == QEvent::MouseButtonPress || e->type() == QEvent::MouseButtonDblClick)) {
        auto* m = static_cast<QMouseEvent*>(e);
        const QModelIndex i = m_table->indexAt(m->position().toPoint());
        if (m->button() == Qt::LeftButton && i.isValid() && (i.column() == Tick || e->type() == QEvent::MouseButtonDblClick) && !(m->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier))) {
            const QString id = i.siblingAtColumn(0).data(pagetable::kIdRole).toString();
            m_table->setFocus(Qt::MouseFocusReason);
            tick({id}, !m_chosen.contains(id));
            return true;
        }
    }
    if (m_table && o == m_table && (e->type() == QEvent::KeyPress || e->type() == QEvent::ShortcutOverride)) {
        const int k = static_cast<QKeyEvent*>(e)->key();
        if (k == Qt::Key_Space || k == Qt::Key_Return || k == Qt::Key_Enter) {
            const QStringList ids = marked();
            if (e->type() == QEvent::KeyPress && !ids.isEmpty()) {
                const bool all = std::all_of(ids.cbegin(), ids.cend(), [this](const QString& id) { return m_chosen.contains(id); });
                tick(ids, !all);
            }
            e->accept();
            return true;
        }
    }
    return Page::eventFilter(o, e);
}

// ---------------------------------------------------------------------------------------------------------------
// Moving, putting back, emptying

void RoomPage::freeUp()
{
    if (!whyNoFreeUp().isEmpty()) return;
    const auto ask = [this](const QStringList& lost) {
        const Plan plan = m_run->plan(chosen());
        QStringList names = lost;                                 // what was chosen and can't go now
        for (const auto& [path, why] : plan.left) names << q("“%1”: %2").arg(path.section(QLatin1Char('/'), -1), why);
        if (plan.steps.isEmpty()) return fail(names.isEmpty() ? q("Nothing of what was chosen can go now.") : q("Nothing of what was chosen can go now. %1").arg(names.first()));
        const QString drive = driveName();
        const int n = plan.files();
        QList<ExactList::Group> groups;
        for (const Kind k : kinds()) {
            ExactList::Group g{core::room::title(k), {}};
            for (const Step& s : plan.steps) {
                if (s.kind != k) continue;
                g.rows << ExactList::Row{s.thing.path, s.why, s.thing.size, s.thing.isDir ? s.thing.count : 1, s.thing.isDir, s.keeps};
            }
            if (!g.rows.isEmpty()) groups << g;
        }
        ExactList::Words w;
        w.title = q("Free Up %1 on %2?").arg(fmt::size(plan.size()), drive);
        w.ok = q("Move %1 to Trash").arg(fmt::countOf(n, q("File"), q("Files")));
        w.text = n == 1 ? q("This is everything that will happen. 1 file, %1, goes to the Trash of %2 on %3.").arg(fmt::size(plan.size()), drive, plan.server)
                        : q("This is everything that will happen. %1, %2, go to the Trash of %3 on %4.").arg(files(n), fmt::size(plan.size()), drive, plan.server);
        w.lines << q("There is more room only when the Trash is emptied. From %1 on that can be done on this page; nothing is deleted automatically. Until then everything can be put back.").arg(day(m_run->now().date().addDays(kDays), m_run->now().date()));
        if (!names.isEmpty()) w.lines << (names.size() == 1 ? q("One stays where it is. %1").arg(names.first()) : q("%1 stay where they are. The first is %2").arg(files(int(names.size())), names.first()));
        int texts = 0;
        for (const Offer& o : chosen())
            if (std::any_of(plan.steps.cbegin(), plan.steps.cend(), [&o](const Step& s) { return s.film == o.name; })) texts += o.texts;
        if (texts > 0) w.warn << librarycheck::textsText(texts);
        w.warn += m_run->blind();
        auto* d = new ExactList(w, groups, m_s, this);
        connect(d, &QDialog::accepted, this, [this, plan] {
            if (m_run->isSample()) return;
            m_run->move(plan, [this](const RoomRunner::Outcome& o) { moved(o); });
        });
        d->open();
    };
    if (m_run->isSample()) return ask({});
    // As it was a while ago isn't good enough: looked at again, and Jellyfin asked again who is watching.
    m_preparing = true;
    showTop();
    showBottom();
    m_run->look([this, ask, before = m_chosen](bool ok) {
        m_preparing = false;
        showTop();
        showBottom();
        if (!ok) return fail(m_run->problem().isEmpty() ? q("The files couldn't be looked at once more, so nothing was moved.") : m_run->problem());
        if (m_chosen.isEmpty() && !before.isEmpty()) return fail(q("Nothing of what was chosen can go now. The list says why."));
        QStringList lost;                                         // (somebody began to watch it, say)
        for (const Offer& o : m_run->found().offers)
            if (before.contains(o.id) && !m_chosen.contains(o.id)) lost << q("“%1”: %2").arg(o.name, o.cannot);
        if (isVisible()) ask(lost);
    });
}

void RoomPage::told(const RoomRunner::Outcome& o, const QString& text, const QString& stayedTitle)
{
    if (!o.error.isEmpty()) return fail(o.error);
    const int stayed = int(o.done.stayed.size());
    if (stayed) roomparts::showStayed(stayedTitle, stayed == 1 ? q("It wasn't as it should be right before, so it was left alone.") : q("They weren't as they should be right before, so they were left alone."), o.done.stayed, m_s, window());
    if (!o.files()) {
        if (!stayed) fail(o.done.lost ? LibraryChecker::lost(m_checks->checker()->server()) : q("Nothing was changed."));
        return;
    }
    tell(text, o.done.lost || stayed ? q("warn") : q("ok"));
}

void RoomPage::moved(const RoomRunner::Outcome& o)
{
    if (o.error.isEmpty() && o.files()) offerUndo(o);
    const QString text = (o.files() == 1 ? q("1 file is in the Trash, %1.").arg(fmt::size(o.size())) : q("%1 are in the Trash, %2.").arg(files(o.files()), fmt::size(o.size())))
                         + (o.done.stopped ? q(" It was stopped there.") : o.done.lost ? q(" Then the connection was lost.") : QString());
    told(o, text, q("Some Files Stayed"));
    if (o.error.isEmpty() && o.files()) {
        tell(text, o.done.stayed.isEmpty() && !o.done.lost ? q("ok") : q("warn"), q("Undo"), [this] { undo(); });
    }
    showTrash();
}

void RoomPage::offerUndo(const RoomRunner::Outcome& o) { m_undo = o; }

void RoomPage::undo()
{
    if (!m_undo) return;
    if (const QString why = m_run->whyNot(); !why.isEmpty()) return fail(why);
    const RoomRunner::Outcome o = *std::exchange(m_undo, std::nullopt);
    m_run->undo(o, [this, o](const RoomRunner::Outcome& r) {
        if (!r.error.isEmpty() && !m_undo) m_undo = o;           // nothing was begun: it can be asked for again
        told(r, r.files() == 1 ? q("1 file is back where it was.") : q("%1 are back where they were.").arg(files(r.files())), q("Some Files Are Still in the Trash"));
    });
}

void RoomPage::emptyDue()
{
    const QList<Kept> l = m_run->due();
    if (l.isEmpty() || (!m_run->isSample() && !m_run->whyNot().isEmpty())) return;
    const int n = filesOf(l);
    ExactList::Words w;
    w.title = q("Delete %1 for Good?").arg(fmt::countOf(n, q("File"), q("Files")));
    w.ok = q("Delete %1 for Good").arg(fmt::countOf(n, q("File"), q("Files")));
    w.text = q("This is everything that will be deleted: %1, %2, in the Trash on %3. Each was put there by this page %4 days ago or longer.").arg(files(n), fmt::size(sizeOf(l)), m_run->input().server).arg(kDays);
    w.lines << q("Other things in the Trash stay. So does what was put back, changed or replaced since then: each is looked at once more right before.");
    w.warn << q("This can't be undone.");
    auto* d = new ExactList(w, roomparts::byDay(l, m_run->now().date()), m_s, this);
    connect(d, &QDialog::accepted, this, [this, l] {
        if (m_run->isSample()) return;
        m_undo.reset();                                           // (it may be among them)
        m_run->empty(l, [this](const RoomRunner::Outcome& o) {
            told(o, q("%1 deleted for good, %2.").arg(files(o.files()), fmt::size(o.size())), q("Some Files Weren't Deleted"));
        });
    });
    d->open();
}

void RoomPage::putBack()
{
    const QList<Kept> l = m_run->kept();
    if (l.isEmpty() || (!m_run->isSample() && !m_run->whyNot().isEmpty())) return;
    const int n = filesOf(l);
    ExactList::Words w;
    w.title = n == 1 ? q("Put 1 File Back?") : q("Put %1 Files Back?").arg(fmt::count(n));
    w.ok = q("Put %1 Back").arg(fmt::countOf(n, q("File"), q("Files")));
    w.text = q("Everything this page moved to the Trash on %1 goes back to where it was: %2, %3.").arg(m_run->input().server, files(n), fmt::size(sizeOf(l)));
    w.lines << q("To put back only some of them, open the Trash on the Files page.");
    w.harm = false;
    auto* d = new ExactList(w, roomparts::byDay(l, m_run->now().date()), m_s, this);
    connect(d, &QDialog::accepted, this, [this, l] {
        if (m_run->isSample()) return;
        m_undo.reset();
        m_run->putBack(l, [this](const RoomRunner::Outcome& o) {
            told(o, o.files() == 1 ? q("1 file is back where it was.%1").arg(o.listed ? QString() : q(" The next Media Inspection finds it.")) : q("%1 are back where they were.%2").arg(files(o.files()), o.listed ? QString() : q(" The next Media Inspection finds them.")), q("Some Files Are Still in the Trash"));
        });
    });
    d->open();
}

void RoomPage::tellJob()
{
    const RoomRunner::Work w = m_run->work();
    if (m_run->isSample()) return;
    if (w == RoomRunner::Work::None || w == RoomRunner::Work::Looking) {
        if (!m_jobId.isEmpty()) Jobs::it()->drop(std::exchange(m_jobId, QString()));
        return;
    }
    Jobs::Job j;
    j.id = m_jobId = q("room/") + m_checks->checker()->server();
    j.page = key();
    j.icon = key();
    j.title = title();
    j.detail = m_run->doing();
    j.share = m_run->share();
    j.stop = [this] { m_run->stop(); };
    j.stopTip = w == RoomRunner::Work::Emptying ? q("Stop. What is deleted already stays deleted.") : q("Stop. What is done stays done, and can be taken back.");
    Jobs::it()->set(this, j);
}

// ---------------------------------------------------------------------------------------------------------------
// The window's

QString RoomPage::badge() const
{
    const int n = filesOf(m_run->due());
    return n ? fmt::count(n) : QString();
}

QString RoomPage::statusText() const
{
    switch (m_run->work()) {
    case RoomRunner::Work::Moving: return q("● Moving to Trash");
    case RoomRunner::Work::PuttingBack: return q("● Putting Back");
    case RoomRunner::Work::Emptying: return q("● Deleting");
    case RoomRunner::Work::Looking: return q("● Looking");
    case RoomRunner::Work::None: break;
    }
    if (const core::facts::Drive* d = m_run->drive()) return q("● %1 Free").arg(fmt::size(d->free));
    if (m_checks->isConnecting()) return q("● Connecting");
    return !m_checks->server() ? q("● No Server") : m_checks->isConnected() ? q("● Connected") : q("● Not Connected");
}

QString RoomPage::statusTone() const
{
    if (m_run->isBusy() || m_checks->isConnecting()) return q("busy");
    if (const core::facts::Drive* d = m_run->drive()) return d->used() > 0.85 ? q("warn") : q("ok");
    return m_checks->isConnected() ? q("ok") : q("idle");
}

QList<Page::Doing> RoomPage::doing() const
{
    const RoomRunner::Work w = m_run->work();
    if (w == RoomRunner::Work::None || w == RoomRunner::Work::Looking) return {};
    return {Doing{title(), m_run->input().server, m_run->share()}};
}

std::optional<Page::Unfinished> RoomPage::unfinished()
{
    const RoomRunner::Work w = m_run->work();
    if (w == RoomRunner::Work::None || w == RoomRunner::Work::Looking) return std::nullopt;
    return Unfinished{w == RoomRunner::Work::Moving ? q("Stop moving files to the Trash and quit?") : w == RoomRunner::Work::Emptying ? q("Stop deleting and quit?") : q("Stop putting files back and quit?"), q("What is done stays done. The rest stays as it is.")};
}

void RoomPage::stopForQuit() { m_run->stop(); }

void RoomPage::showEvent(QShowEvent* e)
{
    Page::showEvent(e);
    if (m_run->isSample()) return;
    if (JellyfinClient* j = m_checks->checker()->jellyfin()) j->wake();
    if (m_checks->isConnected()) m_run->lookIfOlder(10);
    else if (!m_checks->isConnecting() && m_checks->connectsByItself()) QTimer::singleShot(0, this, [this] { if (isVisible() && !m_checks->isConnected()) m_checks->connectHere(true, this); });
}

void RoomPage::applyLook()
{
    m_table->viewport()->update();
    m_bar->update();
}

void RoomPage::setCardsLocked(bool locked) { m_board->setLocked(locked); }

void RoomPage::resetView()
{
    m_board->resetView();
    m_table->resetColumns();
}

void RoomPage::unitsChanged()
{
    Page::unitsChanged();
    showAll();
}

void RoomPage::focusSearch()
{
    if (!m_search->isVisible()) return;
    m_search->setFocus(Qt::ShortcutFocusReason);
    m_search->selectAll();
}

void RoomPage::takeKeyboard()
{
    if (!isUsable()) return;
    if (m_filter->rowCount()) m_table->setFocus();
    else if (KindRow* r = m_kinds.value(int(m_kind))) r->setFocus();
}

void RoomPage::selectAll() { m_table->selectAll(); }
void RoomPage::saveState() { m_table->keepState(); }
void RoomPage::log(const QString& text, bool) { m_bottom->setText(text); }

void RoomPage::saveSoon()
{
    if (!m_run->isSample()) m_saveTimer.start();
}

void RoomPage::showSampleForScreenshot(const QString& place)
{
    m_run->showSample(roomsample::make());
    if (place == QLatin1String("nothing")) return;
    m_kindChosen = true;
    m_kind = Kind::Twice;
    m_chosen = roomsample::chosen(m_run->found());
    showAll();
    if (place == QLatin1String("list")) freeUp();
    if (place == QLatin1String("empty")) emptyDue();
}
