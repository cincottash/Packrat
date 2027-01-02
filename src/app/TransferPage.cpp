#include "TransferPage.h"

#include "CardSnap.h"
#include "ActivityLog.h"
#include "ReadOnly.h"
#include "AppData.h"
#include "Asks.h"
#include "Cards.h"
#include "FileDialogs.h"
#include "FileDrop.h"
#include "FlowView.h"
#include "FolderFlow.h"
#include "HalfFiles.h"
#include "Jobs.h"
#include "ListTable.h"
#include "PathCells.h"
#include "MediaInfoDialog.h"
#include "MenuHelp.h"
#include "PageTable.h"
#include "PathCombo.h"
#include "PathField.h"
#include "ScrollArea.h"
#include "ServerDialog.h"
#include "SentFiles.h"
#include "SshConnection.h"
#include "StagingPage.h"
#include "SyncFolders.h"
#include "Themes.h"
#include "TargetDialog.h"
#include "core/FileKinds.h"
#include "core/Folders.h"
#include "core/Format.h"
#include "core/MediaFolders.h"
#include "core/Unfinished.h"
#include "core/RemoteOps.h"
#include "core/Rsync.h"
#include "core/SshKeys.h"
#include "core/Staging.h"
#include "core/SyncDisk.h"
#include "core/SyncPlan.h"
#include "core/Library.h"

#include <QButtonGroup>
#include <QTabBar>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QPointer>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHostAddress>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSet>
#include <QSortFilterProxyModel>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QApplication>
#include <QPainter>
#include <QTime>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace {
const QString kFolders = QStringLiteral("FOLDERS");
const QString kTransfer = QStringLiteral("TRANSFER");
const QString kFiles = QStringLiteral("FILES TO SEND");
const QString kProgress = QStringLiteral("PROGRESS");
const QString kActivity = QStringLiteral("ACTIVITY");
constexpr int kSortRole = Qt::UserRole + 1;   // what the list sorts by: sizes by value, names and states by text
enum Columns { kFileColumn, kSizeColumn, kTargetColumn, kStatusColumn, kColumnCount };

QLabel* note(const QString& text)
{
    auto* l = new QLabel(text);
    l->setObjectName(QStringLiteral("muted"));
    l->setWordWrap(true);
    return l;
}

const QString kSent = QStringLiteral("✓ Sent"), kThere = QStringLiteral("✓ Already There"), kFailed = QStringLiteral("✕ Failed"),
              kWaiting = QStringLiteral("Waiting"), kSending = QStringLiteral("Sending"), kStopped = QStringLiteral("Stopped");
const QString kHalf = QStringLiteral("Still Downloading"), kPartOnly = QStringLiteral("Not Complete");
bool hasArrived(const QString& status) { return status == kSent || status == kThere; }
bool isHalf(const QString& status) { return status == kHalf || status == kPartOnly; }   // never sent
const QString kTaken = QStringLiteral("✕ Name Is Taken");   // another file is there under its name: never replaced without a word
bool waits(const QString& status) { return !hasArrived(status) && !isHalf(status) && status != kTaken; }
QString files(qsizetype n) { return core::fmt::countOf(n, QStringLiteral("file"), QStringLiteral("files")); }

// The target's cell: what it says, and an arrow where there is something to choose.
class TargetCell : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    static constexpr int kChoices = Qt::UserRole + 3;
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        QStyleOptionViewItem left(o);
        const bool some = i.data(kChoices).toInt() > 1;
        QStyledItemDelegate::paint(p, left, i);
        if (!some) return;
        QStyleOption arrow;
        arrow.rect = QRect(o.rect.right() - 18, o.rect.center().y() - 5, 11, 11);
        arrow.palette = o.palette;
        arrow.state = QStyle::State_Enabled;
        (o.widget ? o.widget->style() : QApplication::style())->drawPrimitive(QStyle::PE_IndicatorArrowDown, &arrow, p, o.widget);
    }

protected:
    void initStyleOption(QStyleOptionViewItem* o, const QModelIndex& i) const override
    {
        QStyledItemDelegate::initStyleOption(o, i);
        if (i.data(kChoices).toInt() > 1) o->text = o->fontMetrics.elidedText(o->text, Qt::ElideMiddle, qMax(20, o->rect.width() - 34));
    }
};

struct Copied {                               // what came of the built-in copy
    QStringList errors;
    QString halt;                             // why it ended before the last file
    int replaced = 0;                         // what was there under a name went to the Trash
    FolderFlow::Room room;                    // what is free there now
};
}  // namespace

bool TransferPage::wslAvailable()
{
#ifdef Q_OS_WIN
    return !QStandardPaths::findExecutable(QStringLiteral("wsl.exe")).isEmpty();
#else
    return !QStandardPaths::findExecutable(QStringLiteral("rsync")).isEmpty();
#endif
}

TransferPage::TransferPage(Settings& s, QWidget* parent) : Page(parent), m_s(s)
{
    m_conn = new SshConnection(this);
    m_cards = new Cards(s, key(), this);
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(400);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] { m_s.save(appdata::settingsFile()); });
    connect(m_cards, &Cards::changed, this, &TransferPage::saveSettingsSoon);
    connect(m_cards, &Cards::toggled, this, [this](const QString& t, bool open) { if (t == kActivity) emit activityToggled(open); });

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* columns = new QWidget;
    auto* h = new QHBoxLayout(columns);
    gaps::page(h);
    QWidget* left = buildLeft();
    QWidget* right = buildRight();
    h->addWidget(left, 0);
    h->addWidget(right, 1);
    auto* send = new QWidget;
    auto* sv = new QVBoxLayout(send);
    sv->setContentsMargins(0, 0, 0, 0);
    sv->setSpacing(0);
    m_flow = new FlowView(s, this);
    m_foldersCard = m_cards->makeTop(kFolders, m_flow, sv);
    sv->addWidget(columns, 1);
    sv->addWidget(buildBottom());
    m_sync = new SyncFolders(s, this);
    m_tabs = new QTabBar;
    m_tabs->setDrawBase(false);
    m_tabs->setExpanding(false);
    m_tabs->setUsesScrollButtons(true);
    m_tabs->setElideMode(Qt::ElideNone);
    m_tabs->addTab(QStringLiteral("Send Files"));
    m_tabs->addTab(QString());
    nameTabs();
    auto* top = new QHBoxLayout;
    top->setContentsMargins(12, 10, 12, 0);
    top->addWidget(m_tabs);
    v->addLayout(top);
    m_stack = new QStackedWidget;
    m_stack->addWidget(send);
    m_stack->addWidget(m_sync);
    v->addWidget(m_stack, 1);
    m_tabs->setCurrentIndex(qBound(0, s.transferTab, 1));
    m_stack->setCurrentIndex(m_tabs->currentIndex());
    connect(m_tabs, &QTabBar::currentChanged, this, [this](int i) {
        m_stack->setCurrentIndex(i);
        m_s.transferTab = i;
        saveSettingsSoon();
    });
    connect(m_sync, &SyncFolders::changed, this, &TransferPage::saveSettingsSoon);
    connect(m_sync, &SyncFolders::serversWanted, this, &TransferPage::serversWanted);
    connect(m_sync, &SyncFolders::wanted, this, [this] { showTab(1); });
    connect(m_sync, &SyncFolders::stateChanged, this, [this] {
        nameTabs();
        emit statusChanged();
    });
    buildMenu();
    new FileDrop(this, [this](const QPoint& at, const QStringList& paths) {
        if (m_tabs->currentIndex() != SendFiles || paths.size() != 1 || !QFileInfo(paths.first()).isDir() || !FileDrop::on(this, m_foldersCard).contains(at)) return QRect();
        const QRect column = m_flow->takes(mapToGlobal(at));
        return column.isNull() ? QRect() : QRect(mapFromGlobal(column.topLeft()), column.size());
    }, [this](const QPoint& at, const QStringList& paths) { dropped(at, paths); });
    m_cards->setup(qobject_cast<QVBoxLayout*>(m_leftScroll->widget()->layout()), m_leftScroll->widget(), m_leftScroll, {kTransfer},
                   &m_s.transferLeftCards, qobject_cast<QVBoxLayout*>(right->layout()), right, {kFiles, kProgress, kActivity},
                   &m_s.transferRightCards, {kFiles, kActivity});
    connect(&ReadOnly::all(), &ReadOnly::changed, this, &TransferPage::updateButtons);
    ReadOnly::all().addWork(this, [this](const QString& name) {
        return m_running && !m_dryRun && std::any_of(m_legs.cbegin() + m_at, m_legs.cend(), [&name](const Leg& l) { return l.to.server == name; }) ? QStringLiteral("files are being sent to it") : QString();
    });
    connect(&HalfFiles::all(), &HalfFiles::changed, this, &TransferPage::look);   // complete now: its size is another too
    connect(&SentFiles::all(), &SentFiles::changed, this, [this] {                // On the Way to Jellyfin sent one of them
        if (m_running) return;
        markKnown();
        updateButtons();
    }, Qt::QueuedConnection);
    connect(&FolderFlow::it(), &FolderFlow::changed, this, &TransferPage::linksChanged);
    connect(&FolderFlow::it(), &FolderFlow::edited, this, &TransferPage::saveSettingsSoon);
    connect(&FolderFlow::it(), &FolderFlow::chosenChanged, this, [this] {
        if (m_running) return;
        findTargets();
        markKnown();
        updateButtons();
    });
    connect(m_flow, &FlowView::said, this, [this](const QString& text, const QString& button, const std::function<void()>& then) { tell(text, QStringLiteral("ok"), button, then); });
    connect(m_flow, &FlowView::refused, this, [this](const QString& text) { tell(text, QStringLiteral("warn")); });
    connect(m_flow, &FlowView::serversWanted, this, &TransferPage::serversWanted);
    m_links = FolderFlow::of(s);
    serversChanged();
    listFiles();
    updateButtons();
}

TransferPage::~TransferPage()
{
    if (m_proc && m_proc->state() != QProcess::NotRunning) {
        m_proc->disconnect(this);
        m_proc->kill();
        m_proc->waitForFinished(3000);
    }
}

QWidget* TransferPage::buildLeft()
{
    auto* col = new CardColumn;
    auto* lay = new CardStack(col);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(gaps::kCards);
    QVBoxLayout* b = nullptr;
    lay->addWidget(m_cards->make(kTransfer, &b));
    auto* methodName = new QLabel(QStringLiteral("Method"));
    b->addWidget(methodName);
    m_method = new QComboBox;
    methodName->setBuddy(m_method);
#ifdef Q_OS_WIN
    const QString rsyncName = QStringLiteral("rsync (Through WSL)");
#else
    const QString rsyncName = QStringLiteral("rsync");
#endif
    m_method->addItem(rsyncName, QStringLiteral("rsync"));
    m_method->addItem(QStringLiteral("Built-In Copy (SFTP)"), QStringLiteral("sftp"));
    m_method->setCurrentIndex(qMax(0, m_method->findData(m_s.transferMethod)));
    b->addWidget(m_method);
    m_methodNote = note(QString());
    b->addWidget(m_methodNote);
    auto methodChanged = [this] {
        m_s.transferMethod = m_method->currentData().toString();
        m_methodNote->setText(methodNote());
        saveSettingsSoon();
        updateButtons();
    };
    connect(m_method, &QComboBox::currentIndexChanged, this, methodChanged);
    m_remove = new QCheckBox(QStringLiteral("Take Sent Files Out of the Source Folder"));
    m_remove->setChecked(m_s.transferRemoveAfter);
    m_remove->setToolTip(QStringLiteral("After each file arrives, it's removed from the source folder. Source folders hold "
                                        "hard links, so the downloads themselves stay."));
    connect(m_remove, &QCheckBox::toggled, this, [this](bool on) { m_s.transferRemoveAfter = on; saveSettingsSoon(); updateButtons(); });
    b->addWidget(m_remove);
    methodChanged();
    m_fields = {m_remove};
    lay->addStretch(1);

    m_leftScroll = new ScrollArea;
    m_leftScroll->setWidget(col);
    m_leftScroll->setWidgetResizable(true);
    m_leftScroll->setFrameShape(QFrame::NoFrame);
    m_leftScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_leftScroll->setFixedWidth(360);
    return m_leftScroll;
}

QWidget* TransferPage::buildRight()
{
    auto* col = new CardColumn;
    auto* lay = new CardStack(col);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(gaps::kCards);
    QVBoxLayout* b = nullptr;
    lay->addWidget(m_filesCard = m_cards->make(kFiles, &b), 4);
    // The files in the source folders, in the folders' order in the model (the statuses are found by row there);
    // the list shows them sorted by the heading clicked.
    m_fileModel = new QStandardItemModel(0, kColumnCount, this);
    m_fileModel->setHorizontalHeaderLabels({QStringLiteral("File"), QStringLiteral("Size"), QStringLiteral("Target Folder"), QStringLiteral("Status")});
    // Headings line up with their values (text left, sizes right); the first click sorts the largest first.
    m_fileModel->setHeaderData(0, Qt::Horizontal, int(Qt::AlignLeft | Qt::AlignVCenter), Qt::TextAlignmentRole);
    m_fileModel->setHeaderData(1, Qt::Horizontal, int(Qt::AlignRight | Qt::AlignVCenter), Qt::TextAlignmentRole);
    for (const int c : {int(kTargetColumn), int(kStatusColumn)}) m_fileModel->setHeaderData(c, Qt::Horizontal, int(Qt::AlignLeft | Qt::AlignVCenter), Qt::TextAlignmentRole);
    m_fileModel->setHeaderData(1, Qt::Horizontal, int(Qt::DescendingOrder), Qt::InitialSortOrderRole);
    m_fileSort = new QSortFilterProxyModel(this);
    m_fileSort->setSourceModel(m_fileModel);
    m_fileSort->setSortRole(kSortRole);
    m_files = new ListTable;
    m_files->setModel(m_fileSort);
    m_files->setTextElideMode(Qt::ElideMiddle);
    m_files->setMinimumHeight(140);
    // File takes the spare width (until its own edge is dragged); Size and Status keep theirs.
    ListColumns columns{QStringLiteral("transfer"), {520, 100, 190, 130}, 0, 220, 50, 0, Qt::AscendingOrder};
    columns.goFirst = {1};
    columns.longest = {{kStatusColumn, kThere}};
    m_files->setColumns(columns, &m_s.transferTableState, &m_s.tablesKeepWidths);
    m_files->setItemDelegateForColumn(kTargetColumn, new TargetCell(m_files));
    m_files->setItemDelegateForColumn(kStatusColumn, new pathcells::StateCell(m_files));
    m_files->installEventFilter(this);   // Delete
    connect(m_files, &ListTable::columnsChanged, this, &TransferPage::saveSettingsSoon);
    m_files->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_files, &QWidget::customContextMenuRequested, this, &TransferPage::fileMenu);
    // One click on where it goes: the other target folders there are for it.
    connect(m_files, &QAbstractItemView::clicked, this, [this](const QModelIndex& i) {
        const int row = m_fileSort->mapToSource(i).row();
        if (i.column() != kTargetColumn || m_running || row < 0 || row >= m_rows.size() || m_rows.at(row).choices < 2) return;
        auto* m = new QMenu(this);
        m->setAttribute(Qt::WA_DeleteOnClose);
        targetChoices(m, {row});
        m->popup(m_files->viewport()->mapToGlobal(m_files->visualRect(i).bottomLeft()));
    });
    b->addWidget(m_files, 1);
    m_emptyText = new pagetable::EmptyText(m_files);
    m_summary = note(QString());
    b->addWidget(m_summary);

    lay->addWidget(m_cards->make(kProgress, &b), 0);
    // Nothing is sent: what waits, in the middle of the card, as on the YouTube page.
    m_progressPages = new QStackedWidget;
    auto* idlePage = new QWidget;
    auto* ip = new QVBoxLayout(idlePage);
    ip->setContentsMargins(0, 0, 0, 0);
    ip->setSpacing(4);
    m_idleTitle = new QLabel;
    m_idleLine = note(QString());
    for (QLabel* l : {m_idleTitle, m_idleLine}) {
        l->setAlignment(Qt::AlignCenter);
        l->setWordWrap(true);
    }
    ip->addStretch(1);
    ip->addWidget(m_idleTitle);
    ip->addWidget(m_idleLine);
    ip->addStretch(1);
    auto* runPage = new QWidget;
    auto* rp = new QVBoxLayout(runPage);
    rp->setContentsMargins(0, 0, 0, 0);
    rp->setSpacing(b->spacing());
    m_progressPages->addWidget(idlePage);
    m_progressPages->addWidget(runPage);
    b->addWidget(m_progressPages);
    m_current = new QLabel(QStringLiteral("Not sending."));
    m_current->setWordWrap(true);
    rp->addWidget(m_current);
    m_bar = new QProgressBar;
    m_bar->setRange(0, 100);
    m_bar->setTextVisible(false);
    rp->addWidget(m_bar);
    m_stats = note(QStringLiteral(" "));   // (its line is there from the start)
    rp->addWidget(m_stats);

    lay->addWidget(m_cards->make(kActivity, &b), 1);
    m_log = new ActivityLog;
    m_log->setMinimumHeight(40);
    b->addWidget(m_log, 1);
    lay->addStretch(0);
    return col;
}

QWidget* TransferPage::buildBottom()
{
    auto* bar = new QFrame;
    bar->setObjectName(QStringLiteral("bottomBar"));
    auto* h = new QHBoxLayout(bar);
    h->setContentsMargins(14, 10, 14, 10);
    h->setSpacing(10);
    m_refreshBtn = new QPushButton(QStringLiteral("Refresh"));
    m_refreshBtn->setToolTip(QStringLiteral("Lists the files in the source folders again."));
    m_previewBtn = new QPushButton(QStringLiteral("Preview"));
    m_previewBtn->setToolTip(QStringLiteral("Asks rsync what it would send, without sending anything."));
    h->addWidget(m_refreshBtn);
    h->addWidget(m_previewBtn);
    h->addStretch();
    m_note = note(QString());   // wraps before it makes the window wider
    m_note->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    h->addWidget(m_note, 1);
    m_startBtn = new QPushButton(QStringLiteral("Start Transfer"));
    m_startBtn->setObjectName(QStringLiteral("primary"));
    m_stopBtn = new QPushButton(QStringLiteral("Stop Transfer"));
    m_stopBtn->setToolTip(QStringLiteral("Stops now. What's half-sent is kept, and the next run carries on from it."));
    h->addWidget(m_startBtn);
    h->addWidget(m_stopBtn);
    connect(m_refreshBtn, &QPushButton::clicked, this, &TransferPage::listFiles);
    connect(m_previewBtn, &QPushButton::clicked, this, [this] { start(true, false); });
    connect(m_startBtn, &QPushButton::clicked, this, [this] { start(false, true); });
    connect(m_stopBtn, &QPushButton::clicked, this, &TransferPage::stop);
    return bar;
}

void TransferPage::buildMenu()
{
    m_menu = new QMenu(QStringLiteral("&Transfer"), this);
    m_menu->addAction(QStringLiteral("&Refresh"), this, &TransferPage::listFiles)->setShortcut(QKeySequence(Qt::Key_F5));
    m_menu->addAction(QStringLiteral("&Preview"), this, [this] { start(true, false); });
    m_menu->addAction(QStringLiteral("&Start Transfer"), this, [this] { start(false, true); })->setShortcut(QKeySequence(QStringLiteral("Ctrl+Return")));
    m_menu->addAction(QStringLiteral("S&top Transfer"), this, &TransferPage::stop);
    m_menu->addSeparator();
    m_menu->addAction(QStringLiteral("&Add Pair…"), this, [this] {
        showTab(SyncTab);
        m_sync->addPair();
    })->setToolTip(QStringLiteral("Two folders for Sync Folders, one on this PC and one on a server."));
    m_menu->addAction(QStringLiteral("&Compare All…"), this, [this] {
        showTab(SyncTab);
        m_sync->compareAll();
    });
    // Greyed-out commands say why (hovered); they work again when the menu closes.
    connect(m_menu, &QMenu::aboutToShow, this, [this] {
        const QList<QAction*> a = m_menu->actions();
        const QString running = QStringLiteral("Wait for the transfer to end, or stop it.");
        const QString startWhy = m_running ? running : m_startBtn->toolTip();
        menus::setAvailable(a.at(0), m_refreshBtn->isEnabled(), running);
        menus::setAvailable(a.at(1), m_previewBtn->isEnabled(),
                            m_running ? running : m_method->currentData().toString() != QLatin1String("rsync") ? m_previewBtn->toolTip() : startWhy);
        menus::setAvailable(a.at(2), m_startBtn->isEnabled(), startWhy);
        menus::setAvailable(a.at(3), m_stopBtn->isEnabled(), QStringLiteral("Nothing is being sent."));
        menus::setAvailable(a.at(5), !m_s.servers.isEmpty(), QStringLiteral("Add a server first."), a.at(5)->toolTip());
        const QString none = m_sync->whyNotAll();
        menus::setAvailable(a.at(6), none.isEmpty(), none, QStringLiteral("Lists what differs in every pair of Sync Folders."));
    });
}

void TransferPage::fileMenu(const QPoint& pos)
{
    const QModelIndex at = m_files->indexAt(pos);
    if (!at.isValid()) return;
    if (!m_files->selectionModel()->isRowSelected(at.row(), {}))   // the right-clicked file becomes the selection
        m_files->selectionModel()->select(at, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    if (m_files->selectionModel()->selectedRows().isEmpty()) return;
    const QString running = QStringLiteral("Wait for the transfer to end, or stop it.");
    QMenu m(this);
    m.setToolTipsVisible(true);
    QAction* leave = m.addAction(QStringLiteral("Leave Out"), this, &TransferPage::leaveOutSelected);
    leave->setShortcut(QKeySequence(Qt::Key_Delete));
    leave->setShortcutVisibleInContextMenu(true);
    menus::setAvailable(leave, !m_running, running, QStringLiteral("It isn't sent, and stays in the folder. Refresh lists it again."));
    QList<int> chosen;
    for (const QModelIndex& i : m_files->selectionModel()->selectedRows()) chosen << m_fileSort->mapToSource(i).row();
    QMenu* to = m.addMenu(QStringLiteral("Target Folder"));
    targetChoices(to, chosen);
    menus::setAvailable(to->menuAction(), !m_running && !to->isEmpty(), m_running ? running : QStringLiteral("There is only one target folder for it. Link another one in the card Folders."));
    bool arrived = false;
    for (const QModelIndex& i : m_files->selectionModel()->selectedRows()) {
        const QString st = statusOf(m_fileSort->mapToSource(i).row());
        arrived = arrived || hasArrived(st) || st == kTaken;
    }
    menus::setAvailable(m.addAction(QStringLiteral("Send Again"), this, &TransferPage::sendAgain), arrived && !m_running,
                        m_running ? running : QStringLiteral("It hasn't been sent yet."), QStringLiteral("The next transfer writes it once more, for example when the copy there is damaged. Once the new one is complete, the one there goes to %1.").arg(trashName(onServer(m_fileSort->mapToSource(at).row()))));
    const QString local = fileOf(m_fileSort->mapToSource(at).row());   // the list is sorted: the model's row
    if (const auto kind = core::files::kindOf(local, false); kind == core::files::Kind::Video || kind == core::files::Kind::Music)
        menus::setAvailable(m.addAction(QStringLiteral("Media Info…"), this, [this, local] { MediaInfoDialog::openLocal(local, m_tools, this); }), QFileInfo::exists(local),
                            QStringLiteral("The file isn't in the folder any more."));
    QAction* show = m.addAction(QStringLiteral("Show in Folder"), this, [local] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(local).absolutePath()));
    });
    menus::setAvailable(show, QFileInfo::exists(local), QStringLiteral("The file isn't in the folder any more."));
    m.addSeparator();
    menus::setAvailable(m.addAction(QStringLiteral("Refresh"), this, &TransferPage::listFiles), !m_running, running);
    menus::giveIcons(&m);
    m.exec(m_files->viewport()->mapToGlobal(pos));
}

void TransferPage::leaveOutSelected()
{
    if (m_running) return;
    // The model's rows of the chosen files (the list is sorted), removed from the last one up.
    QList<int> rows;
    for (const QModelIndex& i : m_files->selectionModel()->selectedRows()) rows << m_fileSort->mapToSource(i).row();
    std::sort(rows.begin(), rows.end(), std::greater<int>());
    for (int r : rows) {
        m_leftOut << fileOf(r);
        m_total -= sizeOf(r);
        m_fileModel->removeRow(r);
        m_rows.removeAt(r);
    }
    m_total = qMax<qint64>(0, m_total);
    markKnown();
    showSummary();
    updateEmptyText();
    idle();
    updateButtons();
    emit badgeChanged();
}

void TransferPage::showSummary()
{
    bool any = false;
    QStringList names;
    for (const core::links::Source& s : std::as_const(m_links.sources)) {
        any |= QFileInfo(s.path).isDir();
        names << core::fmt::breakable(QDir::toNativeSeparators(s.path));
    }
    if (!any) {
        m_summary->setText(names.size() == 1 && !names.first().isEmpty() ? QStringLiteral("%1 doesn't exist yet: the Staging page's Add to Source Folder makes it.").arg(names.first()) : QString());
        return;
    }
    QString text = QStringLiteral("%1 · %2 · in %3").arg(files(m_fileModel->rowCount()), core::fmt::size(m_total),
                                                         names.size() == 1 ? names.first() : QStringLiteral("%1 source folders").arg(core::fmt::count(names.size())));
    if (!m_leftOut.isEmpty()) text += QStringLiteral(" (%1 left out: Refresh lists them again)").arg(files(m_leftOut.size()));
    else if (const qsizetype half = halves().size(); half > 0)
        text += half == 1 ? QStringLiteral(". 1 is still being downloaded and isn't sent.") : QStringLiteral(". %1 are still being downloaded and aren't sent.").arg(core::fmt::count(half));
    else if (m_fileModel->rowCount() > 0) text += QStringLiteral(". The Delete key leaves out the chosen ones.");
    m_summary->setText(text);
}

void TransferPage::unitsChanged()
{
    Page::unitsChanged();
    for (int i = 0; i < m_fileModel->rowCount(); ++i)
        if (QStandardItem* sz = m_fileModel->item(i, kSizeColumn)) sz->setText(core::fmt::size(sz->data(kSortRole).toLongLong()));
    if (m_fileModel->rowCount() > 0 || !m_leftOut.isEmpty()) showSummary();
}

void TransferPage::applyLook()
{
    for (int i = 0; i < m_fileModel->rowCount(); ++i) {       // the statuses' colors
        const QString st = statusOf(i), tip = m_fileModel->item(i, kStatusColumn)->toolTip();
        m_fileModel->item(i, kStatusColumn)->setText(QString());
        setStatus(i, st, tip);
    }
    m_sync->applyLook();
}

void TransferPage::showTab(int tab) { m_tabs->setCurrentIndex(qBound(0, tab, m_tabs->count() - 1)); }

void TransferPage::nameTabs()
{
    const int n = m_sync->count();
    const QString text = n > 0 ? QStringLiteral("Sync Folders %1").arg(core::fmt::count(n)) : QStringLiteral("Sync Folders");
    if (m_tabs->tabText(SyncTab) != text) m_tabs->setTabText(SyncTab, text);
}

QStringList TransferPage::sources() const
{
    QStringList l;
    for (const core::links::Source& s : m_links.sources) l << s.path;
    return l;
}

// The servers' names, or their media folders, are others now.
void TransferPage::serversChanged()
{
    linksChanged();
    m_sync->serversChanged();
}

// Other folders or lines. A run goes on to where it was started for; the list follows when it has ended.
void TransferPage::linksChanged()
{
    if (m_running) return;
    const core::links::Links was = std::exchange(m_links, FolderFlow::of(m_s));
    if (!(was == m_links)) read(true);
    findTargets();
    markKnown();
    showSummary();
    updateButtons();
    emit goalChanged();
}

// Where each file goes, and what it is called there.
void TransferPage::findTargets()
{
    struct Way {
        core::links::Source from;
        QList<core::links::Target> all;
    };
    QHash<QString, Way> ways;                                  // by source folder and kind: the same for most files
    for (int i = 0; i < m_rows.size(); ++i) {
        Row& r = m_rows[i];
        const int s = m_links.source(r.source);
        const QString key = r.source + QLatin1Char('|') + core::links::kindOf(r.rel);
        if (!ways.contains(key)) {
            Way w;
            if (s >= 0) w.from = m_links.sources.at(s);
            w.all = FolderFlow::targetsFor(m_s, w.from, r.rel);
            ways.insert(key, w);
        }
        const Way& w = ways[key];
        r.full = core::links::fullName(w.from, r.rel);
        r.item = core::links::itemOf(r.full);
        r.choices = int(w.all.size());
        r.to.reset();
        if (w.all.size() == 1) r.to = w.all.first();
        else if (const auto t = FolderFlow::chosen(m_s, r.source, r.item); t && w.all.contains(*t)) r.to = t;
        const auto nameAt = [&](const core::links::Target& t) { return core::links::nameAt(w.from, r.rel, FolderFlow::holds(m_s, t)); };
        for (const core::links::Target& t : w.all) {           // it went to one of them before
            if (r.to) break;
            if (SentFiles::all().sentTo(t.placeOf(nameAt(t)), sizeOf(i))) r.to = t;
        }
        r.name = r.to ? nameAt(*r.to) : r.rel;
        r.place = r.to ? r.to->placeOf(r.name) : QString();
        QStandardItem* it = m_fileModel->item(i, kTargetColumn);
        const bool many = std::any_of(m_links.targets.cbegin(), m_links.targets.cend(), [&r](const core::links::Target& t) { return r.to && t.server != r.to->server; });
        const QString text = !r.to ? (r.choices > 1 ? QStringLiteral("Choose…") : QStringLiteral("No Target Folder")) : many && !r.to->server.isEmpty() ? QStringLiteral("%1: %2").arg(r.to->server, r.to->path) : FolderFlow::shown(*r.to);
        it->setText(text);
        it->setData(text.toLower(), kSortRole);
        it->setData(r.choices, TargetCell::kChoices);
        it->setToolTip(r.to ? QStringLiteral("It goes to %1.").arg(r.to->server.isEmpty() ? QDir::toNativeSeparators(r.place) : QStringLiteral("%1 on %2").arg(r.place.mid(r.to->server.size() + 1), r.to->server))
                       : r.choices > 1 ? QStringLiteral("It can go to %1 folders. Choose one here, or when the transfer starts.").arg(r.choices)
                                       : QStringLiteral("No target folder takes it. Link one to its source folder in the card Folders."));
    }
    colorTargets();
}

void TransferPage::colorTargets()
{
    const themes::Theme& t = themes::now() ? *themes::now() : themes::forChoice(m_s.theme);
    for (int i = 0; i < m_rows.size(); ++i)
        if (QStandardItem* it = m_fileModel->item(i, kTargetColumn))
            it->setData(isHalf(statusOf(i)) ? QVariant(QColor(t.c(QStringLiteral("muted")))) : m_rows.at(i).to || hasArrived(statusOf(i)) ? QVariant() : QVariant(QColor(t.c(m_rows.at(i).choices > 1 ? QStringLiteral("accent") : QStringLiteral("warn")))), Qt::ForegroundRole);
}

// The target folders these files can go to, as a menu: all of a show or a film goes to one.
void TransferPage::targetChoices(QMenu* menu, const QList<int>& rows)
{
    QList<core::links::Target> all;
    for (const int r : rows) {
        const int s = m_links.source(m_rows.value(r).source);
        if (s < 0 || m_rows.at(r).choices < 2) continue;
        for (const core::links::Target& t : FolderFlow::targetsFor(m_s, m_links.sources.at(s), m_rows.at(r).rel))
            if (!all.contains(t)) all << t;
    }
    for (const core::links::Target& t : std::as_const(all)) {
        const FolderFlow::Room room = FolderFlow::it().room(m_s, t);
        QAction* a = menu->addAction(room.free < 0 ? FolderFlow::longName(t) : QStringLiteral("%1, %2 free").arg(FolderFlow::longName(t), core::fmt::size(room.free)), this, [this, t, rows] { setTarget(rows, t); });
        a->setCheckable(true);
        a->setChecked(std::all_of(rows.cbegin(), rows.cend(), [&](int r) { return m_rows.value(r).to == t; }));
    }
}

void TransferPage::setTarget(const QList<int>& rows, const core::links::Target& t)
{
    if (m_running) return;
    QList<std::pair<QString, QString>> items;
    for (const int r : rows) {
        const int s = m_links.source(m_rows.value(r).source);
        if (s >= 0 && FolderFlow::targetsFor(m_s, m_links.sources.at(s), m_rows.at(r).rel).contains(t) && !items.contains(std::pair(m_rows.at(r).source, m_rows.at(r).item)))
            items << std::pair(m_rows.at(r).source, m_rows.at(r).item);
    }
    for (const auto& [source, item] : std::as_const(items)) FolderFlow::it().choose(m_s, source, item, t);
}

void TransferPage::listFiles()
{
    if (m_running) return;
    m_leftOut.clear();   // everything in the folder is listed again
    idle();
    read(false);
}

void TransferPage::look()
{
    if (!m_running) read(true);   // (after a transfer it is read again anyway)
}

void TransferPage::showEvent(QShowEvent* e)
{
    Page::showEvent(e);
    look();
}

// quiet: files that are listed already keep their status, and an unchanged list stays as it is.
void TransferPage::read(bool quiet)
{
    struct Found {
        QString source, rel;
        qint64 size;
        QString key() const { return source + QLatin1Char('/') + rel + QLatin1Char('|') + QString::number(size); }
    };
    QList<Found> found;
    for (const core::links::Source& s : std::as_const(m_links.sources)) {
        if (s.path.isEmpty() || !core::folderProblem(s.path).isEmpty() || !QFileInfo(s.path).isDir()) continue;
        const QDir base(s.path);
        QDirIterator it(s.path, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QFileInfo f = it.nextFileInfo();
            // (source folders can lie in each other: a file belongs to the inner one)
            if (const int own = m_links.sourceOf(f.filePath()); own >= 0 && !(m_links.sources.at(own) == s)) continue;
            if (!m_leftOut.contains(base.filePath(base.relativeFilePath(f.filePath())))) found << Found{s.path, base.relativeFilePath(f.filePath()), f.size()};
        }
    }
    std::stable_sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.rel.compare(b.rel, Qt::CaseInsensitive) < 0; });
    QHash<QString, QPair<QString, QString>> before;           // path -> its status and tip
    QStringList listed, now;
    for (int i = 0; i < m_rows.size(); ++i) {
        const QString k = Found{m_rows.at(i).source, m_rows.at(i).rel, sizeOf(i)}.key();
        listed << k;
        if (quiet) before.insert(k, {statusOf(i), m_fileModel->item(i, kStatusColumn)->toolTip()});
    }
    for (const Found& f : std::as_const(found)) now << f.key();
    if (!quiet || listed != now) {
        m_fileModel->setRowCount(0);
        m_rows.clear();
        m_total = 0;
        for (const Found& f : std::as_const(found)) {
            m_total += f.size;
            auto* name = new QStandardItem(QDir::toNativeSeparators(f.rel));
            name->setData(f.rel.toLower(), kSortRole);
            if (m_links.sources.size() > 1) name->setToolTip(QDir::toNativeSeparators(QDir(f.source).filePath(f.rel)));
            auto* sz = new QStandardItem(core::fmt::size(f.size));
            sz->setData(f.size, kSortRole);   // by value: "2.1 GB" above "900 MB"; shown again in other units (View > Units)
            sz->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            Row r;
            r.source = f.source;
            r.rel = f.rel;
            m_rows << r;
            m_fileModel->appendRow(QList<QStandardItem*>{name, sz, new QStandardItem, new QStandardItem});
            const auto was = before.value(f.key(), {kWaiting, QString()});
            setStatus(m_fileModel->rowCount() - 1, was.first, was.second);
        }
        findTargets();
        m_files->resortNow();
        markHalves();
        markKnown();
    } else {
        markHalves();
    }
    showSummary();
    updateEmptyText();
    updateButtons();
    emit badgeChanged();
}

// What went to this place before, with the same size. (What failed or was stopped says so until something changes.)
void TransferPage::markKnown(bool onlyWaiting)
{
    if (m_running || !m_fileModel || !m_remove) return;
    for (int i = 0; i < m_fileModel->rowCount(); ++i) {
        if (onlyWaiting && statusOf(i) != kWaiting) continue;
        if (onlyWaiting && m_wereTaken.contains(fileOf(i))) {
            setStatus(i, kTaken, takenTip(onServer(i)));
            continue;
        }
        if (isHalf(statusOf(i)) || (statusOf(i) == kTaken && !SentFiles::all().wantsAgain(placeOf(i)))) continue;
        const SentFiles::One* one = SentFiles::all().sentTo(placeOf(i), sizeOf(i));
        if (one) setStatus(i, statusOf(i) == kThere ? kThere : kSent, QStringLiteral("Sent on %1.").arg(core::fmt::moment(one->when)));
        else if (SentFiles::all().wantsAgain(placeOf(i))) setStatus(i, statusOf(i) == kFailed || statusOf(i) == kStopped ? statusOf(i) : kWaiting, QStringLiteral("It is sent once more, also when it is there already."));
        else if (hasArrived(statusOf(i))) setStatus(i, kWaiting);
    }
    emit badgeChanged();
}

// Half a film never goes to the server, by whatever name it is in this folder.
void TransferPage::markHalves()
{
    if (m_running) return;
    QHash<QString, bool> own;                                  // (asking a share for every file would take long)
    for (int i = 0; i < m_fileModel->rowCount(); ++i) {
        QString why;
        const QString source = m_rows.at(i).source;
        if (!own.contains(source)) own.insert(source, core::onOwnDrive(source));
        if (const QString half = halfStatus(i, own.value(source), &why); !half.isEmpty()) setStatus(i, half, why);
        else if (isHalf(statusOf(i))) setStatus(i, kWaiting);
    }
}

// A file whose download isn't complete, and why; empty: it can be sent. Files that were whole once aren't looked at again
// until they change.
QString TransferPage::halfStatus(int row, bool own, QString* why)
{
    const QString file = fileOf(row);
    if (core::half::saysSo(file)) {
        *why = QStringLiteral("Its name says that it is still being downloaded. It isn't sent.");
        return kHalf;
    }
    if (const auto h = own ? HalfFiles::all().ofLink(file) : HalfFiles::all().of(file)) {
        *why = HalfFiles::all().why(*h);
        return h->cutOff ? kPartOnly : kHalf;
    }
    if (!own) return {};
    const QFileInfo f(file);
    const QString known = file + QLatin1Char('|') + QString::number(f.size()) + QLatin1Char('|') + QString::number(f.lastModified().toMSecsSinceEpoch());
    if (m_whole.contains(known)) return {};
    if (core::half::hasGaps(file)) {
        *why = QStringLiteral("Parts of this file are missing: its download was never finished. It isn't sent.");
        return kPartOnly;
    }
    m_whole.insert(known);
    return {};
}

int TransferPage::waiting() const
{
    int n = 0;
    for (int i = 0; i < m_fileModel->rowCount(); ++i) n += waits(statusOf(i));
    return n;
}

QStringList TransferPage::halves() const
{
    QStringList out;
    for (int i = 0; i < m_fileModel->rowCount(); ++i)
        if (isHalf(statusOf(i))) out << fileOf(i);
    return out;
}

void TransferPage::sendAgain()
{
    if (m_running) return;
    QList<SentFiles::One> again;
    for (const QModelIndex& i : m_files->selectionModel()->selectedRows()) {
        const int row = m_fileSort->mapToSource(i).row();
        if ((hasArrived(statusOf(row)) || statusOf(row) == kTaken) && m_rows.at(row).to) again << SentFiles::One{placeOf(row), m_rows.at(row).full, 0, QDateTime::currentDateTime()};
    }
    if (again.isEmpty()) return;
    SentFiles::all().sendAgain(again);
    idle();
    markKnown();
    updateButtons();
    tell(again.size() == 1 ? QStringLiteral("The next transfer sends %1 once more.").arg(core::fmt::breakable(again.first().name.section(QLatin1Char('/'), -1)))
                           : QStringLiteral("The next transfer sends these %1 once more.").arg(files(again.size())),
         QString(), QStringLiteral("Start Transfer"), [this] { start(false, true); });
}

void TransferPage::setStatus(int row, const QString& text, const QString& tip)
{
    QStandardItem* st = m_fileModel->item(row, kStatusColumn);
    if (!st) return;
    st->setToolTip(tip);
    if (st->text() == text) return;
    st->setText(text);
    st->setData(text.toLower(), kSortRole);
    const themes::Theme& t = themes::now() ? *themes::now() : themes::forChoice(m_s.theme);   // (the one pointed at, in a preview)
    const QString color = hasArrived(text) ? QStringLiteral("ok") : text == kFailed ? QStringLiteral("err") : text == kSending ? QStringLiteral("accent") : text == kTaken ? QStringLiteral("warn")
                        : text == kWaiting || isHalf(text) ? QStringLiteral("muted") : QString();
    st->setData(color.isEmpty() ? QVariant() : QVariant(QColor(t.c(color))), Qt::ForegroundRole);
    for (int c : {0, 1})                                       // (what isn't sent is quiet as a whole, as on Staging)
        if (QStandardItem* it = m_fileModel->item(row, c)) it->setData(isHalf(text) ? QVariant(QColor(t.c(QStringLiteral("muted")))) : QVariant(), Qt::ForegroundRole);
}

QString TransferPage::statusOf(int row) const
{
    const QStandardItem* st = m_fileModel->item(row, kStatusColumn);
    return st ? st->text() : QString();
}

QString TransferPage::pathOf(int row) const { return m_rows.value(row).rel; }
QString TransferPage::fileOf(int row) const { return QDir(m_rows.value(row).source).filePath(m_rows.value(row).rel); }
qint64 TransferPage::sizeOf(int row) const
{
    const QStandardItem* it = m_fileModel->item(row, kSizeColumn);
    return it ? it->data(kSortRole).toLongLong() : 0;
}
bool TransferPage::onServer(int row) const { return !m_rows.value(row).to || !m_rows.at(row).to->server.isEmpty(); }

void TransferPage::updateEmptyText()
{
    const bool empty = m_fileModel->rowCount() == 0;
    m_emptyText->show(!m_leftOut.isEmpty() ? QStringLiteral("Every File Is Left Out\n\nRefresh lists them again.")
                                          : QStringLiteral("Nothing to Send\n\nOn the Staging page, Add to Source Folder puts named films and shows here."), empty);
}

bool TransferPage::eventFilter(QObject* watched, QEvent* e)
{
    if (watched == m_files && e->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Delete) {
        leaveOutSelected();
        return true;
    }
    return Page::eventFilter(watched, e);
}

QString TransferPage::methodNote() const
{
    if (!withRsync()) return QStringLiteral("The app copies the files itself with the server's sign-in from the Files page. What is there already stays as it is.");
#ifdef Q_OS_WIN
    return QStringLiteral("rsync runs in WSL and signs in with WSL's own SSH key, as when it's run manually. "
                          "It sends what isn't there yet, and carries on where a stopped run ended.");
#else
    return QStringLiteral("rsync signs in with the server's SSH key, as when it's run manually. "
                          "It sends what isn't there yet, and carries on where a stopped run ended.");
#endif
}

bool TransferPage::withRsync() const { return m_method->currentData().toString() == QLatin1String("rsync"); }
// (Folders of this PC are always written by rsync.)
bool TransferPage::rsyncFor(const core::links::Target& t) const { return t.server.isEmpty() || withRsync(); }

// ---------------------------------------------------------------------------------------------------------------
// Dropped from the file manager

void TransferPage::dropped(const QPoint& at, const QStringList& paths)
{
    const auto no = [this](const QString& why) { tell(why, QStringLiteral("warn")); };
    if (paths.isEmpty()) return;
    const bool folder = QFileInfo(paths.first()).isDir();
    if (!FileDrop::on(this, m_foldersCard).contains(at))
        return no(folder ? QStringLiteral("Drop the folder on the card Folders, in the column it belongs to.") : QStringLiteral("Transfer sends what is in the source folders. Videos are dropped on the Staging page."));
    if (paths.size() > 1 || !folder) return no(QStringLiteral("Drop one folder here."));
    m_flow->take(mapToGlobal(at), QDir::cleanPath(paths.first()));
}

bool TransferPage::takesOut() const { return m_remove->isChecked(); }

// After each part of a run, before the list is read again: what has arrived is remembered, whether it stays here or was
// taken out. Once all of a show has arrived, the folder that was chosen for it isn't kept: the next one is asked about.
void TransferPage::keepSent()
{
    const QDateTime now = QDateTime::currentDateTime();
    QList<SentFiles::One> sent;
    QStringList emptied;
    for (int i = 0; i < m_rows.size(); ++i) {
        if (!inLeg(i) || !hasArrived(statusOf(i))) continue;
        sent << SentFiles::One{m_rows.at(i).place, m_rows.at(i).full, sizeOf(i), now};
        const QString folder = QFileInfo(fileOf(i)).path();
        if (m_takesOut && !emptied.contains(folder) && !QFileInfo::exists(fileOf(i))) emptied << folder;
    }
    SentFiles::all().add(sent);
    // The folders of the files taken out, when nothing at all is left in them. Only in a source folder that Staging fills:
    // another one is somebody's own, with its folders as they want them.
    const int s = m_links.source(leg().source);
    bool fed = false;
    for (int i = 0; i < m_links.staging.size(); ++i) fed |= m_links.feeds(i, s);
    if (!fed) return;
    for (const QString& f : std::as_const(emptied)) core::removeEmptyFolders(f, QDir::cleanPath(leg().source));
}

void TransferPage::idle()
{
    if (m_running || !m_current) return;
    untell();
    for (int i = 0; i < m_fileModel->rowCount(); ++i)          // (what came of the last run was about another folder, or is over)
        if (const QString st = statusOf(i); st != kWaiting && !hasArrived(st) && !isHalf(st)) setStatus(i, kWaiting);
    m_current->setText(QStringLiteral("Not sending."));
    m_stats->setText(QStringLiteral(" "));
    m_bar->setValue(0);
}

void TransferPage::saySpeed(qint64 done, double speed, qint64 left)
{
    m_sent = done;
    m_speed = speed;
    QString text = QStringLiteral("%1 of %2").arg(core::fmt::size(done), core::fmt::size(m_goal));
    if (speed > 0) text += QStringLiteral(" · %1").arg(core::fmt::speed(speed));
    if (speed > 0 && left >= 0) text += QStringLiteral(" · %1 left").arg(core::fmt::timeLeft(left));
    m_stats->setText(text);
    reportJob(left);
}

// A preview isn't a job: it only looks. There is no Pause either: Stop, and the next run goes on from there.
void TransferPage::reportJob(qint64 left)
{
    if (!m_running || m_dryRun) return;
    QStringList all;
    int there = 0;
    for (int i = 0; i < m_rows.size(); ++i) {
        if (m_rows.at(i).leg < 0) continue;
        all << m_rows.at(i).full;
        there += hasArrived(statusOf(i));
    }
    const core::links::Target& to = leg().to;
    const bool oneServer = std::all_of(m_legs.cbegin(), m_legs.cend(), [&to](const Leg& l) { return l.to.server == to.server; });
    Jobs::Job j;
    j.id = m_jobId;
    j.page = key();
    j.icon = to.server.isEmpty() ? QStringLiteral("copy") : QStringLiteral("upload");
    j.title = core::jobs::titleOf(all);
    if (const QString from = QFileInfo(QDir::cleanPath(leg().source)).fileName(); all.size() > 1 && j.title == files(all.size()) && !from.isEmpty())
        j.title = QStringLiteral("%1, %2").arg(from, j.title);  // "13 files" says nothing: "Holiday, 13 files"
    const QString folder = QFileInfo(to.path).fileName().isEmpty() ? QDir::toNativeSeparators(to.path) : QFileInfo(to.path).fileName();
    const QString where = !to.server.isEmpty() && (oneServer || m_legs.size() == 1) ? to.server : m_legs.size() == 1 ? folder : to.server.isEmpty() ? folder : to.server;
    QStringList l{all.size() == 1 ? QStringLiteral("To %1").arg(where) : QStringLiteral("%1 of %2 to %3").arg(core::fmt::count(there), files(all.size()), where)};
    if (m_speed > 0) l << core::fmt::speed(m_speed);
    j.detail = l.join(QStringLiteral(", "));
    j.share = m_goal > 0 ? qBound(0.0, double(m_sent) / double(m_goal), 1.0) : -1;
    j.left = m_speed > 0 ? left : -1;
    QStringList names;
    for (int i = 0; i < m_rows.size(); ++i)
        if (inLeg(i)) names << m_rows.at(i).name;
    const QString common = core::jobs::commonFolder(names);
    j.server = to.server;
    j.place = to.server.isEmpty() ? QDir::cleanPath(to.path + QLatin1Char('/') + common) : core::joinRemote(to.path, common);
    j.stop = [this] { stop(); };
    j.stopTip = QStringLiteral("Stop. Start Transfer goes on from there.");
    // The same once more, and asked as with Start Transfer. If other folders are linked by now, the page says so.
    j.again = [this, links = m_links] {
        emit Jobs::it()->wanted(key(), QString(), QString());
        showTab(0);
        if (m_links == links) start(false, true);
    };
    Jobs::it()->set(this, j);
}

QString TransferPage::problem(bool complete) const
{
    if (m_fileModel->rowCount() == 0) return QStringLiteral("Nothing to send.");
    if (const qsizetype half = halves().size(); half > 0 && half == m_fileModel->rowCount())
        return half == 1 ? QStringLiteral("This file isn't completely downloaded yet.") : QStringLiteral("These files aren't completely downloaded yet.");
    struct Way {
        QString from;
        core::links::Target to;
        QStringList files;
    };
    QList<Way> ways;
    int lost = 0, open = 0;
    int taken = 0;
    for (int i = 0; i < m_rows.size(); ++i) {
        const Row& r = m_rows.at(i);
        const QString st = statusOf(i);
        taken += st == kTaken;
        if (isHalf(st)) continue;
        if (!r.to) {
            lost += r.choices == 0;
            open += r.choices > 0;
            continue;
        }
        auto it = std::find_if(ways.begin(), ways.end(), [&r](const Way& w) { return w.from == r.source && w.to == *r.to; });
        if (it == ways.end()) it = ways.insert(ways.end(), {r.source, *r.to, {}});
        if (complete && r.to->server.isEmpty()) it->files << r.name;
    }
    if (ways.isEmpty() && open == 0 && lost > 0)
        return m_s.servers.isEmpty() && m_links.targets.isEmpty() ? QStringLiteral("Add a server first, or a target folder in the card Folders.") : QStringLiteral("No target folder takes these files. Link one to their source folder in the card Folders.");
    for (const Way& w : std::as_const(ways))
        if (const QString p = goalProblem(complete, w.from, w.to, w.files); !p.isEmpty()) return p;
    const bool rsync = (open > 0 && withRsync()) || std::any_of(ways.cbegin(), ways.cend(), [this](const Way& w) { return rsyncFor(w.to); });
    if (waiting() == 0 && !(takesOut() && rsync))
        return taken == 1 ? QStringLiteral("What is left has a name that another file has there. To replace that one, right-click the file here and choose Send Again.")
               : taken    ? QStringLiteral("The %1 files that are left have names that other files have there. To replace those, right-click the files here and choose Send Again.").arg(taken)
                     : QStringLiteral("Everything has been sent. To send a file again, right-click it.");
    return methodProblem(rsync);
}

QString TransferPage::goalProblem(bool complete, const QString& from, const core::links::Target& t, const QStringList& files) const
{
    const QString& to = t.path;
    const bool toServer = !t.server.isEmpty();
    // A share is only looked at right before the start (one that is away takes seconds).
    const bool share = to.startsWith(QLatin1String("//")) || from.startsWith(QLatin1String("//"));
    if (toServer || complete || !share)
        if (const QString p = FolderFlow::problem(m_s, t); !p.isEmpty()) return p;
    if (!toServer && (complete || !share)) {
        if (const QString p = core::sendProblem(from, to, files); !p.isEmpty()) return p;
#ifdef Q_OS_WIN
        if (takesOut() && to.startsWith(QLatin1Char('/')) && !share && !to.startsWith(QLatin1String("/mnt/")))
            return QStringLiteral("With Take Sent Files Out of the Source Folder, the target folder needs its Windows name (D:\\Media).");
#endif
    }
    if (toServer && takesOut()) {
        // Sent onto itself and then taken out, a file would be gone: the folder here can be the server's own, by its share.
        const core::SshProfile* p = FolderFlow::server(m_s, t.server);
        const QString host = p ? p->host.trimmed() : QString();
        if (host.compare(QLatin1String("localhost"), Qt::CaseInsensitive) == 0 || QHostAddress(host).isLoopback())
            return QStringLiteral("The server's address is this computer's own: untick Take Sent Files Out of the Source Folder.");
        if (share || !core::onOwnDrive(from))
            return QStringLiteral("The source folder is on a network drive, which can be the server's own folder: untick Take Sent Files Out of the Source Folder.");
    }
    return {};
}

QString TransferPage::methodProblem(bool rsync)
{
    if (rsync && !wslAvailable())
#ifdef Q_OS_WIN
        return QStringLiteral("WSL isn't installed: choose Built-In Copy, or install WSL with rsync.");
#else
        return QStringLiteral("rsync isn't installed: choose Built-In Copy, or install rsync.");
#endif
    return {};
}

void TransferPage::updateButtons()
{
    if (!m_files || !m_startBtn || !m_method || !m_remove) return;   // still being built
    const QString why = m_running ? QString() : problem(false);
    for (QWidget* w : std::as_const(m_fields)) w->setEnabled(!m_running);
    m_method->setEnabled(!m_running);
    // (Preview only asks the server, so it goes on.)
    QString locked;
    for (const Row& r : std::as_const(m_rows))
        if (r.to && !r.to->server.isEmpty() && locked.isEmpty()) locked = ReadOnly::why(r.to->server);
    // Files without a place yet, or none read yet: locked when every target folder is.
    if (locked.isEmpty() && std::none_of(m_rows.cbegin(), m_rows.cend(), [](const Row& r) { return r.to.has_value(); })) {
        for (const core::links::Target& t : std::as_const(m_links.targets)) {
            locked = t.server.isEmpty() ? QString() : ReadOnly::why(t.server);
            if (locked.isEmpty()) break;
        }
    }
    m_startBtn->setEnabled(!m_running && why.isEmpty() && locked.isEmpty());
    m_previewBtn->setEnabled(!m_running && why.isEmpty() && withRsync());
    m_previewBtn->setToolTip(withRsync() ? QStringLiteral("Asks rsync what it would send, without sending anything.") : QStringLiteral("Preview works with rsync."));
    m_refreshBtn->setEnabled(!m_running);
    m_stopBtn->setEnabled(m_running);
    m_startBtn->setToolTip(m_running ? QStringLiteral("Files are being sent.") : !why.isEmpty() ? why : !locked.isEmpty() ? locked : QStringLiteral("Sends the files."));
    m_note->setText(!why.isEmpty() ? why : locked);
    m_progressPages->setCurrentIndex(m_running ? 1 : 0);
    m_idleTitle->setText(m_current->text());
    const int fresh = waiting();
    m_idleLine->setText(!m_stats->text().trimmed().isEmpty() ? m_stats->text()
                        : fresh > 0 ? (fresh == 1 ? QStringLiteral("1 file waits.") : QStringLiteral("%1 files wait.").arg(core::fmt::count(fresh)))
                        : m_fileModel->rowCount() == 0 ? QStringLiteral("There is nothing to send yet.") : QStringLiteral("No file waits."));
    emit statusChanged();
}

QString TransferPage::Goal::placeOf(const QString& relative) const
{
    return folder ? QDir::cleanPath(root + QLatin1Char('/') + relative) : server.name + QLatin1Char(':') + QDir::cleanPath(core::joinRemote(root, relative));
}

TransferPage::Goal TransferPage::goal(const core::links::Source& from, const core::links::Target& to) const
{
    Goal g;
    g.folder = to.server.isEmpty();
    g.rsync = rsyncFor(to);
    g.takeOut = takesOut();
    if (const core::SshProfile* p = g.folder ? nullptr : FolderFlow::server(m_s, to.server)) g.server = *p;
    g.root = to.path;
    g.to = to;
    g.name = g.folder ? QDir::toNativeSeparators(g.root) : g.server.name;
    g.problem = goalProblem(false, from.path, to, {});
    if (g.problem.isEmpty()) g.problem = methodProblem(g.rsync);
    return g;
}

core::rsync::Options TransferPage::toServer(const core::SshProfile& p, const QString& host, const QString& folder)
{
    core::rsync::Options o;
    o.destination = QStringLiteral("%1@%2:%3").arg(p.user, host, folder);
    o.port = p.port;
#ifdef Q_OS_WIN
    if (p.wslKey) o.identity = core::sshkeys::wslIdentity();   // copied there by Set Up Key Sign-In
#else
    if (p.auth == QLatin1String("key")) o.identity = p.keyFile;   // the same key as the app's own sign-in
#endif
    return o;
}

// What is sent, and where: one part of the run for each source folder and target folder.
QList<TransferPage::Leg> TransferPage::makeLegs()
{
    QList<Leg> legs;
    QHash<QString, int> places;                                // source folder -> how many parts it has
    bool open = false;
    for (int i = 0; i < m_rows.size(); ++i) {
        Row& r = m_rows[i];
        r.leg = -1;
        if (isHalf(statusOf(i))) continue;
        if (!r.to) {
            open = true;
            continue;
        }
        // "Movies" of a folder that takes both, for a target folder that only holds films: what is in it is sent.
        const QString inner = r.rel.left(r.rel.size() - r.name.size());
        const QString from = QDir::cleanPath(r.source + QLatin1Char('/') + inner);
        for (int k = 0; k < legs.size() && r.leg < 0; ++k)
            if (legs.at(k).from == from && legs.at(k).to == *r.to) r.leg = k;
        if (r.leg < 0) {
            Leg l;
            l.source = r.source;
            l.from = from;
            l.to = *r.to;
            if (const core::SshProfile* p = FolderFlow::server(m_s, l.to.server)) l.server = *p;
            l.whole = inner.isEmpty();
            r.leg = int(legs.size());
            legs << l;
            ++places[r.source];
        }
        legs[r.leg].size += sizeOf(i);
    }
    // rsync looks through the whole folder itself only when all of it goes to one place.
    for (Leg& l : legs) {
        const int s = m_links.source(l.source);
        l.whole = l.whole && !open && places.value(l.source) == 1 && s >= 0 && m_links.sources.at(s).targets.size() == 1;
        for (const core::links::Source& o : std::as_const(m_links.sources))
            if (o.path != l.source && m_links.sourceOf(o.path + QStringLiteral("/x")) != s && o.path.startsWith(l.source + QLatin1Char('/'), Qt::CaseInsensitive)) l.whole = false;
    }
    return legs;
}

QString TransferPage::legText(const Leg& l) { return FolderFlow::longName(l.to); }

// "Films land in /srv/media/Movies, shows in /srv/media/TV."
QString TransferPage::landsText(const Leg& l) const
{
    bool films = false, shows = false, others = false;
    for (const Row& r : m_rows) {
        if (r.leg < 0 || !(r.to == l.to) || r.source != l.source) continue;
        const QString kind = core::links::kindOf(r.name);
        films |= kind == QLatin1String("movies");
        shows |= kind == QLatin1String("tv");
        others |= kind.isEmpty();
    }
    if (others || !(films || shows)) return {};
    const auto at = [&l](const char* name) { return core::fmt::breakable(l.to.server.isEmpty() ? QDir::toNativeSeparators(l.to.path + QLatin1Char('/') + QLatin1String(name)) : core::joinRemote(l.to.path, QLatin1String(name))); };
    return films && shows ? QStringLiteral("Films land in %1, shows in %2.").arg(at("Movies"), at("TV")) : films ? QStringLiteral("Films land in %1.").arg(at("Movies")) : QStringLiteral("Shows land in %1.").arg(at("TV"));
}

// The shows and films that wait and can go to several folders. Asked about in one window; false: it was closed.
bool TransferPage::askTargets(bool dryRun, const QString& note, bool* asked)
{
    QList<TargetDialog::Item> items;
    QHash<QString, int> known;
    QList<std::pair<core::links::Target, qint64>> also;        // what goes somewhere without a question
    bool missing = false;
    for (int i = 0; i < m_rows.size(); ++i) {
        const Row& r = m_rows.at(i);
        if (!waits(statusOf(i)) || r.choices == 0) continue;
        if (r.choices == 1) {
            also << std::pair(*r.to, sizeOf(i));
            continue;
        }
        const QString key = r.source + QLatin1Char('|') + r.item;
        if (!known.contains(key)) {
            TargetDialog::Item it;
            it.source = m_links.sources.value(m_links.source(r.source));
            it.item = r.item;
            it.targets = FolderFlow::targetsFor(m_s, it.source, r.rel);
            it.chosen = FolderFlow::chosen(m_s, r.source, r.item);
            if (it.chosen && !it.targets.contains(*it.chosen)) it.chosen.reset();
            known.insert(key, int(items.size()));
            items << it;
        }
        TargetDialog::Item& it = items[known.value(key)];
        it.names << r.rel;
        it.bytes += sizeOf(i);
        missing |= !it.chosen;
    }
    *asked = missing;
    if (!missing) return true;
    TargetDialog d(m_s, items, also, note, dryRun ? QStringLiteral("Preview") : QStringLiteral("Start Transfer"), this);
    if (d.exec() != QDialog::Accepted) return false;
    for (const TargetDialog::Item& it : d.items())
        if (it.chosen) FolderFlow::it().choose(m_s, it.source.path, it.item, *it.chosen);
    findTargets();
    return true;
}

void TransferPage::start(bool dryRun, bool ask)
{
    if (m_running || !(m_startBtn->isEnabled() || (dryRun && m_previewBtn->isEnabled()))) return;
    const auto no = [this](const QString& why) {
        fail(QStringLiteral("Nothing was sent. %1").arg(why));
        emit finished(false);
    };
    markHalves();                                              // (a download may have begun or ended since the list was read)
    QString why = problem(true);                               // the disks may have changed since the buttons were set
    if (why.isEmpty() && !dryRun)
        for (const Row& r : std::as_const(m_rows))
            if (why.isEmpty() && r.to && !r.to->server.isEmpty()) why = ReadOnly::why(r.to->server);
    if (why.isEmpty() && !dryRun && m_other) why = m_other();
    if (!why.isEmpty()) return no(why);

    QStringList more;                                          // what is said before it starts, whichever way it is asked
    int again = 0;
    for (int i = 0; i < m_rows.size(); ++i) again += !isHalf(statusOf(i)) && m_rows.at(i).to && SentFiles::all().wantsAgain(placeOf(i));
    const int fresh = waiting();
    if (!dryRun) {
        if (takesOut()) more << QStringLiteral("Each file is taken out of its source folder once it has arrived.");
        else if (again < fresh || fresh == 0) more << QStringLiteral("What is there already stays as it is, also another file of the same name.");
        if (again > 0) {
            bool server = false;
            for (int i = 0; i < m_rows.size(); ++i) server |= m_rows.at(i).to && onServer(i) && SentFiles::all().wantsAgain(placeOf(i));
            more << (again == fresh ? QStringLiteral("What is there now goes to %1 once the new file is complete.").arg(trashName(server))
                                    : QStringLiteral("%2 sent once more; what is there now goes to %1 once the new file is complete.").arg(trashName(server),
                                          again == 1 ? QStringLiteral("1 of them is") : QStringLiteral("%1 of them are").arg(core::fmt::count(again))));
        }
        if (const qsizetype half = halves().size(); half > 0)
            more << (half == 1 ? QStringLiteral("1 file is still being downloaded and isn't sent.") : QStringLiteral("%1 files are still being downloaded and aren't sent.").arg(core::fmt::count(half)));
        int lost = 0;
        for (int i = 0; i < m_rows.size(); ++i) lost += waits(statusOf(i)) && m_rows.at(i).choices == 0;
        if (lost > 0) more << (lost == 1 ? QStringLiteral("1 file has no target folder and isn't sent.") : QStringLiteral("%1 files have no target folder and aren't sent.").arg(core::fmt::count(lost)));
    }
    bool asked = false;
    const bool open = std::any_of(m_rows.cbegin(), m_rows.cend(), [](const Row& r) { return !r.to && r.choices > 1; });
    if (ask || dryRun) {
        if (open && !askTargets(dryRun, more.join(QLatin1Char('\n')), &asked)) return;
        if (m_running) return;
    } else if (open) {
        bool waitsFor = false;
        for (int i = 0; i < m_rows.size(); ++i) waitsFor |= waits(statusOf(i)) && !m_rows.at(i).to && m_rows.at(i).choices > 1;
        if (waitsFor) return no(QStringLiteral("Choose a target folder first."));
    }
    QList<Leg> legs = makeLegs();
    // Room for it, before anything is sent. (A server is asked when its part begins.)
    QHash<QString, std::pair<qint64, qint64>> rooms;           // drive -> needed, free
    for (int i = 0; i < m_rows.size() && !dryRun; ++i) {
        const Row& r = m_rows.at(i);
        if (r.leg < 0 || onServer(i)) continue;
        const QString drive = QStorageInfo(r.to->path).rootPath();
        if (!rooms.contains(drive)) rooms.insert(drive, {0, core::freeSpace(r.to->path)});
        if (!QFileInfo::exists(r.place) || SentFiles::all().wantsAgain(r.place)) rooms[drive].first += sizeOf(i);
    }
    for (auto it = rooms.cbegin(); it != rooms.cend(); ++it)
        if (it->second >= 0 && it->first > it->second)
            return no(QStringLiteral("%1 are needed on %2, and only %3 are free.").arg(core::fmt::size(it->first), QDir::toNativeSeparators(it.key()), core::fmt::size(it->second)));
    if (legs.isEmpty()) return no(QStringLiteral("No target folder takes these files."));
    if (ask && !dryRun && !asked) {
        QStringList parts;
        qint64 bytes = 0;
        for (int k = 0; k < legs.size(); ++k) {
            qint64 own = 0;
            int n = 0;
            for (int i = 0; i < m_rows.size(); ++i)
                if (m_rows.at(i).leg == k && waits(statusOf(i))) {
                    own += sizeOf(i);
                    ++n;
                }
            bytes += own;
            if (n > 0) parts << QStringLiteral("%1 (%2) to %3").arg(files(n), core::fmt::size(own), core::fmt::breakable(legText(legs.at(k))));
        }
        int going = 0;
        for (int i = 0; i < m_rows.size(); ++i) going += m_rows.at(i).leg >= 0 && waits(statusOf(i));
        if (parts.size() > 1) more.prepend(parts.join(QLatin1Char('\n')));
        else if (const QString lands = landsText(legs.first()); !lands.isEmpty()) more.prepend(lands);
        const QString to = parts.size() > 1 ? QStringLiteral("%1 folders").arg(parts.size()) : core::fmt::breakable(legText(legs.first()));
        if (!asks::sure(this, {going > 0 ? QStringLiteral("Send %1 (%2) to %3?").arg(files(going), core::fmt::size(bytes), to) : QStringLiteral("Send the files to %1 again?").arg(to),
                               more.join(QStringLiteral("\n\n")), QStringLiteral("Start Transfer"), false, QStringLiteral("Start Transfer")}))
            return;
        if (m_running || !m_startBtn->isEnabled()) return;     // (something changed while the question was open)
        legs = makeLegs();
    }
    untell();
    m_legs = legs;
    m_at = 0;
    m_running = true;
    m_dryRun = dryRun;
    m_takesOut = takesOut() && !dryRun;
    QStringList ids;
    for (const Leg& l : std::as_const(m_legs)) ids << l.source + QLatin1Char('>') + l.to.placeOf({});
    m_jobId = QStringLiteral("transfer/") + ids.join(QLatin1Char('|')).left(300);
    m_sum = {};
    m_kept = 0;
    m_keptBeside.clear();
    m_replaced = 0;
    m_sending.clear();
    m_speed = 0;
    m_sent = m_moved = m_base = 0;
    m_goal = 0;
    for (const Leg& l : std::as_const(m_legs)) m_goal += l.size;
    m_clock.start();
    m_bar->setValue(0);
    m_stats->setText(QStringLiteral(" "));
    m_wereTaken.clear();
    m_sentAlready.clear();
    for (int i = 0; i < m_rows.size(); ++i) {
        if (!waits(statusOf(i))) m_sentAlready.insert(fileOf(i));
        if (statusOf(i) == kTaken && !SentFiles::all().wantsAgain(placeOf(i))) m_wereTaken.insert(fileOf(i));
        if (m_rows.at(i).leg >= 0) setStatus(i, dryRun ? QStringLiteral("Checking") : kWaiting);
    }
    startLeg();
}

// One source folder's files to one target folder.
void TransferPage::startLeg()
{
    Leg& l = m_legs[m_at];
    m_errors.clear();
    m_wouldSend.clear();
    m_told.clear();
    m_named.clear();
    m_taken.clear();
    m_otherDate.clear();
    m_unseen.clear();
    // rsync looks at every file, or, when some are written once more, only at those that are still to be sent.
    m_again.clear();
    m_only.clear();
    m_legFiles.clear();
    m_passed = m_legMoved = m_moved;
    qint64 fresh = 0;
    for (int i = 0; i < m_rows.size(); ++i) {
        if (!inLeg(i)) continue;
        const QString name = m_rows.at(i).name;
        m_legFiles << name;
        const bool once = SentFiles::all().wantsAgain(placeOf(i));
        if (once) m_again.insert(name);
        if (!once && m_sentAlready.contains(fileOf(i))) continue;
        m_only << name;
        fresh += sizeOf(i);
    }
    // On a server, what Send Again replaces goes to the Trash there: only the built-in copy can do that.
    m_rsyncNow = rsyncFor(l.to) && (m_dryRun || l.to.server.isEmpty() || m_again.isEmpty());
    if (m_again.isEmpty() || !m_rsyncNow) {
        m_only.clear();
    } else {
        m_goal += fresh - l.size;
        l.size = fresh;
    }
    if (m_only.isEmpty() && !l.whole) m_only = m_legFiles;
    m_current->setText(m_dryRun ? QStringLiteral("Asking rsync what it would send…") : m_legs.size() > 1 ? QStringLiteral("Starting with %1…").arg(core::fmt::breakable(placeName())) : QStringLiteral("Starting…"));
    updateButtons();
    reportJob();
    if (!m_rsyncNow) startSftp();
    else if (l.server.routes().size() > 1) findRoute(m_dryRun);
    else startRsync(m_dryRun, l.to.server.isEmpty() ? QString() : l.server.routes().value(0).host);
}

// A server with two addresses (home and Tailscale): rsync gets the one that answers now, after the app has seen by its
// key that it's really this server.
void TransferPage::findRoute(bool dryRun)
{
    const core::SshProfile p = leg().server;
    m_current->setText(QStringLiteral("Looking for %1…").arg(p.name));
    m_stop = std::make_shared<std::atomic_bool>(false);
    auto stop = m_stop;
    QPointer<TransferPage> self(this);
    connectServer(m_conn, p, this, [this, self, stop, dryRun, name = p.name](bool ok, const QString& error) {
        if (!self) return;
        const core::SshRoute route = m_conn->route();
        m_conn->close();
        if (*stop) return done(false, QStringLiteral("Stopped."), dryRun);
        m_unreached = !ok;
        if (!ok) return done(false, error, dryRun);
        log(route.tailscale ? QStringLiteral("%1 answers through Tailscale (%2).").arg(name, route.host)
                            : QStringLiteral("%1 answers at home (%2).").arg(name, route.host));
        startRsync(dryRun, route.host);
    }, [this, self](const core::SshProfile& np) {   // Set Up Key Sign-In ran: the server's settings changed
        if (!self) return;
        storeServer(m_s.servers, np);
        saveSettingsSoon();
        log(QStringLiteral("Key sign-in set up for %1.").arg(np.name));
    });
}

void TransferPage::startRsync(bool dryRun, const QString& host)
{
    m_host = host;
    m_replacedAs = QStringLiteral(".replaced-") + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    m_stop = std::make_shared<std::atomic_bool>(false);
    m_clock.start();
    log(dryRun ? QStringLiteral("Preview: what rsync would send to %1…").arg(placeName())
               : QStringLiteral("Sending to %1 with rsync…").arg(placeName()));
    const bool others = m_again.isEmpty() || std::any_of(m_only.cbegin(), m_only.cend(), [this](const QString& f) { return !m_again.contains(f); });
    runRsync(dryRun ? Pass::Preview : others ? Pass::New : Pass::Again);
}

void TransferPage::runRsync(Pass pass)
{
    m_pass = pass;
    const bool dryRun = pass == Pass::Preview;
    const Leg& l = leg();
    core::rsync::Options o;
    if (!l.to.server.isEmpty()) o = TransferPage::toServer(l.server, m_host, l.to.path);
    else o.destination = l.to.path;
    o.source = l.from;
    o.dryRun = dryRun || pass == Pass::Look;
    o.removeSent = m_takesOut && pass != Pass::Look;
    if (l.whole) {                       // taken out of the list, or not complete
        const QDir from(l.from);
        for (const QString& f : m_leftOut + halves())
            if (const QString rel = from.relativeFilePath(f); !rel.startsWith(QLatin1String(".."))) o.leaveOut << rel;
    }
    switch (pass) {
    case Pass::Preview:
        o.again = !m_again.isEmpty();
        o.only = m_only;
        break;
    case Pass::New:
        o.keepThere = true;
        for (const QString& f : std::as_const(m_only))
            if (!m_again.contains(f)) o.only << f;
        break;
    case Pass::Again:
        o.again = true;
        o.replacedAs = m_replacedAs;
        for (const QString& f : std::as_const(m_only))
            if (m_again.contains(f)) o.only << f;
        break;
    case Pass::Look:
        o.only = leftAlone();
        m_current->setText(QStringLiteral("Looking at what is there already…"));
        break;
    }
    const QStringList args = core::rsync::programArgs(o);
    log(core::rsync::program() + QLatin1Char(' ') + args.join(QLatin1Char(' ')), true);
    m_proc = new QProcess(this);
    m_buf.clear();
    connect(m_proc, &QProcess::readyReadStandardOutput, this, &TransferPage::onRsyncOutput);
    connect(m_proc, &QProcess::readyReadStandardError, this, [this] {
        const QStringList lines = QString::fromUtf8(m_proc->readAllStandardError()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        for (const QString& l : lines) {
            const QString t = l.trimmed();
            log(QStringLiteral("rsync: ") + t, true);
            // WSL's own notes ("wsl: Failed to start the systemd user session...") aren't rsync's errors.
            if (!t.startsWith(QLatin1String("wsl:")) && m_errors.size() < 200) m_errors << t;
        }
    });
    connect(m_proc, &QProcess::finished, this, [this, dryRun](int code, QProcess::ExitStatus st) {
        onRsyncOutput();
        m_proc->deleteLater();
        m_proc = nullptr;
        if (st != QProcess::NormalExit) code = -2;             // (killed: whatever number that gives)
        if (m_pass == Pass::Again) putReplacedAway();
        if (m_pass == Pass::Look) {                            // (all that was to be sent has been sent)
            sortOut(code == 0 && !*m_stop);
            done(true, QString(), false);
        } else if (*m_stop) done(false, QStringLiteral("Stopped."), dryRun);
        else if (code == 0) passDone();
        else {
            QString why = core::rsync::explain(code, core::rsync::tellingLine(m_errors));
            if (why.contains(QLatin1String("is full")) && m_goal > m_sent)
                why = QStringLiteral("The drive the files go to is full: %1 more are needed there.").arg(core::fmt::size(m_goal - m_sent));
            m_unreached = code == 255;                         // (ssh's own number)
            done(false, why, dryRun);
        }
    });
    connect(m_proc, &QProcess::errorOccurred, this, [this, dryRun](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart) return;
        m_proc->deleteLater();
        m_proc = nullptr;
        done(false, core::rsync::explain(-1, QString()), dryRun);
    });
    m_proc->start(core::rsync::program(), args);
    if (!o.only.isEmpty()) {
        m_proc->write(core::rsync::onlyList(o));
        m_proc->closeWriteChannel();
    }
}

void TransferPage::passDone()
{
    if (m_pass == Pass::Preview) return done(true, QString(), true);
    m_passed = m_moved;
    if (m_pass == Pass::New && !m_again.isEmpty()) return runRsync(Pass::Again);
    leftAlone().isEmpty() ? done(true, QString(), false) : runRsync(Pass::Look);
}

QStringList TransferPage::leftAlone() const
{
    const QSet<QString> named(m_named.cbegin(), m_named.cend());
    const QDir from(leg().from);
    QStringList out;
    for (const QString& f : m_legFiles)
        if (!named.contains(f) && QFileInfo::exists(from.filePath(f))) out << f;
    return out;
}

// After the look: m_taken has the names another file has there, m_wouldSend what isn't there at all.
void TransferPage::sortOut(bool seen)
{
    const QDir from(leg().from);
    const QSet<QString> missing(m_wouldSend.cbegin(), m_wouldSend.cend());
    for (const QString& f : leftAlone()) {
        if (!seen || missing.contains(f) || !m_told.contains(f)) {   // (silence isn't "it is there")
            m_taken.remove(f);
            m_unseen.insert(f);
        } else if (!m_taken.contains(f) && m_takesOut) {
            // There with its size and date, as rsync sees it: an earlier run sent it, and it only wasn't taken out yet.
            if (m_otherDate.contains(f) || !QFile::remove(from.filePath(f))) ++m_kept;
        }
    }
    m_wouldSend.clear();
}

// rsync kept what it replaced beside the new file. It goes to the Recycle Bin, or stays there under a name with its date.
void TransferPage::putReplacedAway()
{
    const QDir to(core::rsync::windowsPath(leg().to.path));
    qint64 binned = 0;
    for (const QString& f : std::as_const(m_again)) {
        const QString now = to.filePath(f), old = now + m_replacedAs;
        const QFileInfo was(old);
        if (!was.isFile()) continue;
        if (!QFileInfo::exists(now)) {                         // stopped just between the two
            core::sync::giveName(old, now);
            continue;
        }
        QString name = old;
        for (int n = 1; n < 1000; ++n) {
            const QString dated = core::sync::datedPath(now, was.lastModified(), n);
            if (QFileInfo::exists(dated)) continue;
            if (core::sync::giveName(old, dated)) name = dated;
            break;
        }
        const qint64 size = QFileInfo(name).size(), room = core::sync::binRoom()(name);
        if ((room < 0 || binned + size <= room) && core::remover()(name, false) && !QFileInfo::exists(name)) {
            binned += size;
            ++m_replaced;
        } else {
            m_keptBeside << name;
        }
    }
}

QString TransferPage::placeName() const { return legText(leg()); }

QString TransferPage::trashName(bool server)
{
#ifdef Q_OS_WIN
    return server ? QStringLiteral("the server's Trash") : QStringLiteral("the Recycle Bin");
#else
    return server ? QStringLiteral("the server's Trash") : QStringLiteral("the Trash");
#endif
}

QString TransferPage::takenTip(bool server)
{
    return QStringLiteral("Another file is there under its name, with another size. It stays, and this one isn't sent. To replace it, right-click this one and choose Send Again: "
                          "the one there then goes to %1.").arg(trashName(server));
}

QString TransferPage::namesTaken(int n, bool before)
{
    if (n == 1) {
        return QStringLiteral("1 file %1 sent, because another one has its name there. To replace that one, right-click the file and choose Send Again.")
            .arg(before ? QStringLiteral("won't be") : QStringLiteral("wasn't"));
    }
    return QStringLiteral("%1 files %2 sent, because others have their names there. To replace those, right-click the files and choose Send Again.")
        .arg(core::fmt::count(n), before ? QStringLiteral("won't be") : QStringLiteral("weren't"));
}

void TransferPage::onRsyncOutput()
{
    if (!m_proc) return;
    m_buf += m_proc->readAllStandardOutput();
    // Progress lines end in \r (they're redrawn in place); file names end in \n.
    for (;;) {
        int cut = -1;
        for (int i = 0; i < m_buf.size(); ++i)
            if (m_buf.at(i) == '\r' || m_buf.at(i) == '\n') { cut = i; break; }
        if (cut < 0) break;
        const QString line = QString::fromUtf8(m_buf.left(cut));
        m_buf.remove(0, cut + 1);
        if (line.trimmed().isEmpty()) continue;
        if (m_pass == Pass::Preview || m_pass == Pass::Look) {
            core::rsync::Item it;
            if (!core::rsync::parseItem(line.trimmed(), &it) || it.folder) continue;
            m_told.insert(it.name);
            if (it.isNew || (m_pass == Pass::Preview && m_again.contains(it.name))) m_wouldSend << it.name;
            else if (it.otherSize) m_taken.insert(it.name);
            else if (it.otherDate) m_otherDate.insert(it.name);    // (not one with other rights only: that is the same file)
            continue;
        }
        core::rsync::Progress pr;
        if (core::rsync::parseProgress(line, &pr)) {
            m_moved = m_passed + pr.bytes;
            const qint64 own = m_moved - m_legMoved, size = leg().size;    // of this part of the run
            const int part = m_passed == m_legMoved || size <= 0 ? pr.percent : int(qMin<qint64>(100, own * 100 / size));
            m_bar->setValue(m_legs.size() == 1 || m_goal <= 0 ? part : int(qMin<qint64>(100, (m_base + size * part / 100) * 100 / m_goal)));
            const double speed = core::rsync::speedOf(pr.speed);
            const qint64 later = m_goal - m_base - size;                   // ... and what the other parts need after it
            saySpeed(m_base + own, speed, core::rsync::secondsOf(pr.timeLeft) < 0 ? -1 : core::rsync::secondsOf(pr.timeLeft) + (speed > 0 && later > 0 ? qint64(double(later) / speed) : 0));
            if (pr.after.isEmpty()) continue;
        }
        const QString name = core::rsync::printedName(pr.after.isEmpty() ? line.trimmed() : pr.after);
        if (name.endsWith(QLatin1Char('/')) || name.startsWith(QLatin1String("sending ")) || name.startsWith(QLatin1String("sent "))
            || name.startsWith(QLatin1String("total size")) || name.startsWith(QLatin1String("created directory")))
            continue;
        m_sending = name;
        m_named << name;
        m_current->setText(QStringLiteral("Sending %1 to %2").arg(core::fmt::breakable(name.section(QLatin1Char('/'), -1)), core::fmt::breakable(placeName())));
        markSent(name);
    }
}

void TransferPage::markSent(const QString& relative)
{
    // rsync names the file as it starts it; the one named before is done by then.
    for (int i = 0; i < m_fileModel->rowCount(); ++i) {
        if (!inLeg(i)) continue;
        if (statusOf(i) == kSending) setStatus(i, kSent);
        if (m_rows.at(i).name == relative) setStatus(i, kSending);
    }
}

void TransferPage::startSftp()
{
    const core::SshProfile p = leg().server;
    const QString folder = leg().to.path;
    const QString from = leg().from;
    const bool remove = m_takesOut;
    QStringList files;
    QList<int> rows;                                           // their rows in the list
    QSet<int> again;                                           // written once more, whatever is there
    for (int i = 0; i < m_rows.size(); ++i) {
        if (!inLeg(i)) continue;
        if (m_again.contains(m_rows.at(i).name)) again.insert(int(files.size()));
        files << m_rows.at(i).name;
        rows << i;
    }
    log(withRsync() ? QStringLiteral("Sending to %1 with the built-in copy: it can put what is replaced into the server's Trash…").arg(placeName())
                    : QStringLiteral("Sending to %1 with the built-in copy…").arg(placeName()));
    m_stop = std::make_shared<std::atomic_bool>(false);
    auto stop = m_stop;
    QPointer<TransferPage> self(this);
    connectServer(m_conn, p, this, [this, self, files, rows, again, from, folder, remove, stop, place = core::fmt::breakable(placeName())](bool ok, const QString& error) {
        if (!self) return;
        if (!ok || *stop) {
            m_conn->close();
            m_unreached = true;
            done(false, *stop ? QStringLiteral("Stopped.") : error, false);
            return;
        }
        m_clock.start();                                       // (the questions of signing in aren't sending)
        const qint64 total = m_goal, base = m_base, movedBefore = m_legMoved;   // (of the parts before this one)
        m_current->setText(QStringLiteral("Looking at what is there already…"));
        m_conn->run<Copied>([self, files, rows, again, from, folder, remove, stop, total, base, movedBefore, place](core::SshSession& s) {
            Copied out;
            const auto freeNow = [&s, &out, folder] {          // -1: not known
                out.room = FolderFlow::askRoom(s, folder);
                return out.room.free;
            };
            const auto noRoom = [](qint64 needs, qint64 free) {
                return QStringLiteral("%1 are needed, and only %2 are free on the server's drive.").arg(core::fmt::size(needs), core::fmt::size(free));
            };
            // What has to be sent, and is there room for it? (already: something has its name, the same file or another)
            QSet<int> already;
            qint64 toGo = 0;
            for (int i = 0; i < files.size(); ++i) {
                if (*stop || s.lost()) return out;
                const qint64 size = QFileInfo(QDir(from).filePath(files.at(i))).size();
                core::RemoteEntry e;
                if (!again.contains(i) && s.stat(core::joinRemote(folder, files.at(i)), &e, nullptr)) already.insert(i);
                else toGo += size;
            }
            if (const qint64 free = freeNow(); free >= 0 && toGo > free) {
                qint64 parts = 0;                                  // (an earlier run may have left some of it there)
                for (int i = 0; i < files.size(); ++i) {
                    const QString local = QDir(from).filePath(files.at(i));
                    core::RemoteEntry e;
                    if (!already.contains(i) && s.stat(core::SshSession::uploadPart(local, core::joinRemote(folder, files.at(i))), &e, nullptr)) parts += e.size;
                }
                if (toGo - parts > free) {
                    out.halt = QStringLiteral("Nothing was sent: ") + noRoom(toGo - parts, free);
                    return out;
                }
            }
            qint64 before = 0, moved = 0;
            QElapsedTimer clock, shown;
            clock.start();
            for (int i = 0; i < files.size() && !*stop; ++i) {
                const QString rel = files.at(i);
                const QString local = QDir(from).filePath(rel);
                const QString remote = core::joinRemote(folder, rel);
                const QFileInfo was(local);
                const qint64 size = was.size();
                const QDateTime changed = was.lastModified();
                QMetaObject::invokeMethod(qApp, [self, row = rows.at(i), rel, place] {
                    if (!self) return;
                    self->setStatus(row, kSending);
                    self->m_sending = rel;
                    self->m_current->setText(QStringLiteral("Sending %1 to %2").arg(core::fmt::breakable(rel.section(QLatin1Char('/'), -1)), place));
                }, Qt::QueuedConnection);
                QString err;
                bool ok = was.isFile();
                if (!ok) err = QStringLiteral("It isn't in the folder any more.");
                ok = ok && s.makeFolder(core::parentRemote(remote), &err);
                core::RemoteEntry there;
                const bool any = ok && s.stat(remote, &there, nullptr);                            // something has its name there
                const bool sent = any && !again.contains(i) && !there.isDir && there.size == size;   // there already
                const bool taken = any && !sent && (there.isDir || !again.contains(i));             // another one: it stays
                if (any && !sent && !taken) {                      // Send Again: is there a Trash for the one there?
                    QByteArray said;
                    int code = 0;
                    if (s.look(core::remote::hasTrashCommand(core::parentRemote(remote)), &said, nullptr, &code, &err) && said.contains("TRASH\t0")) {
                        ok = false;
                        err = QStringLiteral("There is no Trash on that drive for the one that is there. Delete that one on the Files page first.");
                    }
                }
                const QString part = core::SshSession::uploadPart(local, remote);
                qint64 start = -1, own = 0;                        // (a part that was there already isn't speed)
                if (ok && !sent && !taken) ok = s.upload(local, part, [&](qint64 d, qint64) {
                    if (start < 0) start = qMax<qint64>(0, d - 256 * 1024);
                    own = d - start;
                    if (!shown.isValid() || shown.elapsed() > 100 || d == size) {
                        shown.start();
                        const qint64 done = base + before + d, sofar = movedBefore + moved + own;
                        const double speed = (moved + own) / qMax(0.001, clock.elapsed() / 1000.0);
                        QMetaObject::invokeMethod(qApp, [self, done, total, sofar, speed] {
                            if (!self) return;
                            self->m_moved = sofar;
                            self->m_bar->setValue(total > 0 ? int(done * 100 / total) : 0);
                            self->saySpeed(done, speed, speed > 0 ? qint64((total - done) / speed) : -1);
                        }, Qt::QueuedConnection);
                    }
                    return !*stop;
                }, &err);
                moved += own;
                // Its real name once it's whole. What came there meanwhile stays; what Send Again replaces goes to the Trash.
                if (ok && !sent && !taken && !any) {
                    ok = s.rename(part, remote, &err);
                } else if (ok && !sent && !taken) {
                    QByteArray moved, said;
                    int code = 0;
                    ok = s.exec(core::remote::movePairsCommand({{part, remote}}, {remote}), &moved, &said, &code, &err);
                    if (ok && code != 0) {
                        ok = false;
                        err = QString::fromUtf8(said).trimmed().section(QLatin1Char('\n'), 0, 0);
                        if (err.isEmpty()) err = QStringLiteral("It is there whole, but couldn't take the place of the old one.");
                    }
                    out.replaced += ok;
                }
                bool kept = false;
                if (ok && remove && !taken) {
                    // Taken out only when the server has the whole file, sent just now. One that was there already was only
                    // compared by its size: it stays.
                    core::RemoteEntry arrived;
                    const QFileInfo now(local);
                    kept = sent || !s.stat(remote, &arrived, nullptr) || arrived.isDir || arrived.size != size ||
                           now.size() != size || now.lastModified() != changed || !QFile::remove(local);
                }
                before += size;
                if (ok && !already.contains(i)) toGo -= size;
                const bool stopped = !ok && *stop;
                if (!ok && !stopped) {
                    // What stops every other file too ends the run, instead of failing file by file.
                    if (s.lost()) {
                        out.halt = QStringLiteral("The connection to the server was lost. Start Transfer goes on from there.");
                    } else if (err.endsWith(QLatin1String("Permission denied."))) {
                        out.halt = QStringLiteral("Your user may not write to %1 on the server.").arg(core::parentRemote(remote));
                    } else {
                        core::RemoteEntry e;
                        const qint64 half = s.stat(part, &e, nullptr) ? e.size : 0, free = freeNow();
                        if (free >= 0 && free < size - half) out.halt = QStringLiteral("The server's drive is full: ") + noRoom(toGo - half, free);
                    }
                    if (!out.halt.isEmpty()) err = out.halt;
                }
                QMetaObject::invokeMethod(qApp, [self, row = rows.at(i), ok, sent, taken, kept, stopped, err] {
                    if (!self) return;
                    self->m_kept += kept;
                    self->setStatus(row, stopped ? kStopped : !ok ? kFailed : taken ? kTaken : sent ? kThere : kSent, taken && ok ? self->takenTip(true) : ok || stopped ? QString() : err);
                }, Qt::QueuedConnection);
                if (!ok && !stopped) out.errors << QStringLiteral("%1: %2").arg(rel, err);
                if (!out.halt.isEmpty()) break;
            }
            if (moved > 0 && !s.lost()) freeNow();             // (the card Folders shows it)
            return out;
        }, [this, self, stop](const Copied& c) {
            if (!self) return;
            m_conn->close();
            FolderFlow::it().setRoom(m_s, leg().to, c.room);
            m_replaced += c.replaced;
            if (c.halt.isEmpty())
                for (const QString& e : c.errors.mid(0, 10)) log(QStringLiteral("Couldn't send %1").arg(e));
            const bool ok = c.errors.isEmpty() && c.halt.isEmpty() && !*stop;
            done(ok, *stop ? QStringLiteral("Stopped.") : c.halt, false);
        });
    }, [this, self](const core::SshProfile& np) {   // Set Up Key Sign-In ran: the server's settings changed
        if (!self) return;
        storeServer(m_s.servers, np);
        saveSettingsSoon();
        log(QStringLiteral("Key sign-in set up for %1.").arg(np.name));
    });
}

void TransferPage::stop()
{
    if (!m_running) return;
    if (m_stop) *m_stop = true;
    if (m_proc) m_proc->kill();
    m_current->setText(QStringLiteral("Stopping…"));
    m_stopBtn->setEnabled(false);
}

// A part of the run is over: what came of its files, then the next part, or the end.
void TransferPage::done(bool ok, const QString& message, bool dryRun)
{
    if (dryRun && ok && m_told.isEmpty() && !m_legFiles.isEmpty())
        return done(false, QStringLiteral("rsync said nothing about the files, so what is there already isn't known. Start Transfer looks at each one before it is sent."), true);
    const bool stopped = message == QLatin1String("Stopped.");
    const bool server = !leg().to.server.isEmpty();
    m_sum.ok &= ok;
    m_sum.stopped |= stopped;
    if (!ok && !stopped && !message.isEmpty() && !m_sum.messages.contains(message)) m_sum.messages << message;
    if (dryRun) {
        const QSet<QString> would(m_wouldSend.cbegin(), m_wouldSend.cend());
        for (int i = 0; i < m_rows.size(); ++i) {
            if (!inLeg(i)) continue;
            const QString name = m_rows.at(i).name;
            const bool sends = would.contains(name);
            const bool taken = ok && !sends && m_taken.contains(name);
            const bool known = ok && m_told.contains(name);
            m_sum.unknown += ok && !known;
            setStatus(i, !known ? kWaiting : sends ? QStringLiteral("Would Send") : taken ? kTaken : kThere, taken ? takenTip(server) : QString());
            m_sum.sent += sends;
            ++m_sum.all;
        }
        m_sum.taken += int(m_taken.size());
    } else {
        const QSet<QString> named(m_named.cbegin(), m_named.cend());
        for (int i = 0; i < m_rows.size(); ++i) {
            if (!inLeg(i)) continue;
            const QString st = statusOf(i), name = m_rows.at(i).name;
            if (ok && (st == kSending || st == kWaiting)) {
                if (!m_rsyncNow || named.contains(name)) setStatus(i, kSent);
                else if (m_taken.contains(name)) setStatus(i, kTaken, takenTip(server));
                else if (m_unseen.contains(name)) setStatus(i, kWaiting, QStringLiteral("Something may have its name there. The next run looks again."));
                else setStatus(i, kThere);
            } else if (st == kSending) {
                setStatus(i, stopped ? kStopped : kFailed, stopped ? QString() : message);
            } else if (!ok && m_rsyncNow && st == kSent) {
                // rsync only names the file it begins with. After an error or a stop, a file has arrived for sure when rsync
                // took it out of the folder here, or when it is seen in the folder it went to.
                const bool sure = (m_takesOut && !QFileInfo::exists(fileOf(i))) || (!server && QFileInfo(m_rows.at(i).place).size() == sizeOf(i));
                if (!sure) setStatus(i, kWaiting, QStringLiteral("The next run looks whether it has arrived."));
            }
            const QString now = statusOf(i);
            m_sum.sent += now == kSent;
            m_sum.there += now == kThere;
            m_sum.failed += now == kFailed;
            m_sum.taken += now == kTaken;
            ++m_sum.all;
        }
        m_sum.unseen |= !m_unseen.isEmpty();
        keepSent();
    }
    // The next part goes on even when this one failed: another drive can have room. Not to a server that can't be reached.
    m_base += leg().size;
    const bool away = std::exchange(m_unreached, false) && !stopped && server;
    const QString gone = leg().to.server;
    while (++m_at < m_legs.size()) {
        if (stopped || (away && m_legs.at(m_at).to.server == gone)) {
            for (int i = 0; i < m_rows.size(); ++i)
                if (inLeg(i)) {
                    setStatus(i, kWaiting);
                    ++m_sum.all;
                }
            continue;
        }
        return startLeg();
    }
    m_at = int(m_legs.size()) - 1;
    finish();
}

void TransferPage::finish()
{
    const bool ok = m_sum.ok, dryRun = m_dryRun, stopped = m_sum.stopped;
    const bool server = !leg().to.server.isEmpty();
    const QString message = m_sum.messages.join(QLatin1Char(' '));
    m_running = false;
    if (dryRun) {
        const int n = m_sum.sent, unknown = m_sum.unknown, names = m_sum.taken;
        m_current->setText(!ok ? QStringLiteral("Preview failed.") : n == 0 ? (names > 0 ? QStringLiteral("Preview: nothing would be sent.") : unknown > 0 ? QStringLiteral("Preview: nothing new was found.") : QStringLiteral("Preview: everything is there already."))
                           : n + names + unknown == m_sum.all ? QStringLiteral("Preview: %1 would be sent.").arg(files(n))
                                                              : QStringLiteral("Preview: %1 would be sent; the rest is already there.").arg(files(n)));
        if (unknown > 0) m_current->setText(m_current->text() + (unknown == 1 ? QStringLiteral(" rsync said nothing about 1 file.") : QStringLiteral(" rsync said nothing about %1 files.").arg(core::fmt::count(unknown))));
        if (ok && names > 0) m_current->setText(m_current->text() + QLatin1Char(' ') + namesTaken(names, true));
        m_bar->setValue(0);
        if (ok) log(m_current->text());
        else if (stopped) log(QStringLiteral("The preview was stopped."));
        else fail(QStringLiteral("The preview didn't work. %1").arg(message));
        if (!ok) markKnown(true);
    } else {
        const int sent = m_sum.sent, there = m_sum.there, failed = m_sum.failed, taken = m_sum.taken, all = m_sum.all;
        const core::jobs::Job* job = Jobs::it()->book().find(m_jobId);
        const QString what = job ? job->title : QString(), where = job && !job->server.isEmpty() ? QStringLiteral("Uploaded to %1").arg(job->server) : QStringLiteral("Copied to %1").arg(QDir::toNativeSeparators(leg().to.path));
        // The folder that was chosen for a show is kept until all of it is there, so the next run goes on to the same one.
        QHash<QString, bool> whole;
        for (int i = 0; i < m_rows.size(); ++i)
            if (m_rows.at(i).choices > 1) {
                const QString k = m_rows.at(i).source + QLatin1Char('|') + m_rows.at(i).item;
                whole.insert(k, whole.value(k, true) && hasArrived(statusOf(i)));
            }
        m_links = FolderFlow::of(m_s);                         // (what was linked meanwhile)
        for (auto it = whole.cbegin(); it != whole.cend(); ++it)
            if (it.value()) FolderFlow::it().forget(m_s, it.key().section(QLatin1Char('|'), 0, 0), it.key().section(QLatin1Char('|'), 1));
        read(true);                                            // without what was taken out, with what came meanwhile
        findTargets();
        if (!ok) markKnown(true);                              // (what an earlier run sent is still sent)
        FolderFlow::it().lookSoon();
        QString said, brief;                                   // brief: for the Progress card, when the message explains more
        if (ok) {
            m_bar->setValue(100);
            const QString already = there == 1 ? QStringLiteral("1 was there already") : QStringLiteral("%1 were there already").arg(core::fmt::count(there));
            said = taken > 0 ? (sent > 0 ? QStringLiteral("Done: %1 sent").arg(files(sent)) + (there > 0 ? QStringLiteral(", ") + already : QString()) + QLatin1Char('.') : QStringLiteral("Nothing was sent."))
                   : m_sum.unseen ? (sent > 0 ? QStringLiteral("Done: %1 sent. The others couldn't be looked at.").arg(files(sent)) : QStringLiteral("Nothing was sent, and what is there couldn't be looked at."))
                   : sent == 0 ? QStringLiteral("Everything was there already.")
                   : there == 0 ? QStringLiteral("Done: everything has arrived.")
                                : QStringLiteral("Done: %1 sent, %2 there already.").arg(files(sent), there == 1 ? QStringLiteral("1 was") : QStringLiteral("%1 were").arg(core::fmt::count(there)));
            if (taken > 0) {
                brief = said + QLatin1Char(' ') + (taken == 1 ? QStringLiteral("The name of 1 is taken there.") : QStringLiteral("The names of %1 are taken there.").arg(core::fmt::count(taken)));
                said += QLatin1Char(' ') + namesTaken(taken);
            }
            if (m_takesOut && taken == 0 && !m_sum.unseen)
                said = m_fileModel->rowCount() == 0 ? QStringLiteral("Done: everything has arrived and was taken out of the source folder.")
                     : m_kept > 0 ? QStringLiteral("Done: everything has arrived. %1 stayed in the source folder: the server had a file of that name and size already.").arg(files(m_kept))
                                  : QStringLiteral("Done. The files still listed weren't taken out of the source folder.");
            if (m_replaced > 0) said += (m_replaced == 1 ? QStringLiteral(" The one it replaced is in %1.") : QStringLiteral(" The ones they replaced are in %1.")).arg(trashName(server));
            if (m_keptBeside.size() == 1) said += QStringLiteral(" The one it replaced couldn't go to the Recycle Bin and is there as %1.").arg(core::fmt::breakable(QFileInfo(m_keptBeside.first()).fileName()));
            else if (!m_keptBeside.isEmpty()) said += QStringLiteral(" %1 that were replaced couldn't go to the Recycle Bin. They are beside the new ones, with their date in the name.").arg(files(m_keptBeside.size()));
        } else if (stopped) {
            said = m_sent > 0 ? QStringLiteral("Stopped at %1 of %2. Start Transfer goes on from there.").arg(core::fmt::size(m_sent), core::fmt::size(m_goal))
                              : QStringLiteral("Stopped before anything was sent.");
        } else {
            said = !message.isEmpty() ? message : failed == all ? QStringLiteral("None of the files could be sent. The Status column says why.")
                                                : QStringLiteral("%1 of %2 couldn't be sent. The Status column says why.").arg(core::fmt::count(failed), files(all));
            if (!message.isEmpty() && sent + there > 0) said += QStringLiteral(" %1 of %2 arrived.").arg(core::fmt::count(sent + there), files(all));
        }
        if (stopped) Jobs::it()->drop(m_jobId);
        else if (ok && taken > 0) Jobs::it()->failed(m_jobId, said, sent + there == 0 ? QStringLiteral("%1 wasn't sent").arg(what) : QStringLiteral("%1 wasn't sent completely").arg(what));
        else if (ok) Jobs::it()->done(m_jobId, sent == 0 ? QStringLiteral("Everything was there already") : what.endsWith(files(sent)) ? QStringLiteral("%1, %2").arg(where, core::fmt::size(m_moved)) : QStringLiteral("%1, %2, %3").arg(where, files(sent), core::fmt::size(m_moved)), QStringLiteral("%1 has arrived").arg(what));
        else Jobs::it()->failed(m_jobId, (server ? QStringLiteral("Upload: %1") : QStringLiteral("Copy: %1")).arg(said), all == 1 || failed == all || sent + there == 0 ? QStringLiteral("%1 wasn't sent").arg(what) : QStringLiteral("%1 wasn't sent completely").arg(what));
        m_current->setText(brief.isEmpty() || !m_keptBeside.isEmpty() ? said : brief);
        m_stats->setText(m_moved > 0 ? QStringLiteral("%1 in %2").arg(core::fmt::size(m_moved), core::fmt::timeLeft(qMax<qint64>(1, m_clock.elapsed() / 1000)).remove(QLatin1Char('~')))
                                     : QStringLiteral(" "));
        if (ok || stopped) {
            log(said);
            tell(said, ok && taken == 0 ? QStringLiteral("ok") : QString());
        } else {
            fail(said);
        }
    }
    m_takesOut = false;
    if (!(FolderFlow::of(m_s) == m_links)) linksChanged();
    else findTargets();
    updateButtons();
    emit badgeChanged();
    emit finished(ok);
}

QList<Page::Doing> TransferPage::doing() const
{
    if (!m_running || m_dryRun) return m_sync->doing();
    return QList<Doing>{{QStringLiteral("Transfer"), m_sending.isEmpty() ? QStringLiteral("Starting") : m_sending.section(QLatin1Char('/'), -1), m_bar->value() / 100.0, m_speed}} + m_sync->doing();
}

QStringList TransferPage::serversAtWork() const
{
    QStringList l = m_sync->serversAtWork();
    if (m_running && !m_dryRun)
        for (const Leg& x : m_legs)
            if (!x.to.server.isEmpty()) l << x.to.server;
    return l;
}

QString TransferPage::badge() const { const int n = waiting(); return n > 0 ? core::fmt::count(n) : QString(); }
QString TransferPage::statusText() const
{
    if (m_running) return m_dryRun ? QStringLiteral("● Previewing") : QStringLiteral("● Sending");
    return m_sync->busy() ? m_sync->statusText() : QStringLiteral("● Ready");
}
QString TransferPage::statusTone() const { return m_running || m_sync->busy() ? QStringLiteral("busy") : QStringLiteral("ok"); }
void TransferPage::setActivityShown(bool shown) { m_cards->setOpen(kActivity, shown); }
bool TransferPage::activityShown() const { return m_cards->isOpen(kActivity); }
void TransferPage::resetView()
{
    m_cards->resetView();
    m_files->resetColumns();   // widths, order and sort as at the start; File fills the list again
    m_sync->resetView();
}
void TransferPage::selectAll() { if (m_tabs->currentIndex() == SendFiles) m_files->selectAll(); }
void TransferPage::saveState() { m_files->keepState(); }

std::optional<Page::Unfinished> TransferPage::unfinished()
{
    if (!m_running && m_sync->running()) return Unfinished{QStringLiteral("Stop the sync and quit?"), QStringLiteral("What's copied stays, and the next sync carries on where this one ended.")};
    if (!m_running) return std::nullopt;
    if (m_sync->running()) return Unfinished{QStringLiteral("Stop the transfer and the sync, and quit?"), QStringLiteral("The next runs carry on where they stopped.")};
    return Unfinished{QStringLiteral("Stop the transfer and quit?"), QStringLiteral("The next run carries on where it stopped.")};
}

void TransferPage::stopForQuit()
{
    if (m_running) stop();
    m_sync->stopAll();
}

void TransferPage::log(const QString& text, bool detailed)
{
    if (detailed && !m_s.detailedLog) return;
    m_log->add(text, takeTone());
}

void TransferPage::saveSettingsSoon()
{
    m_saveTimer.start();
    emit goalChanged();
}
