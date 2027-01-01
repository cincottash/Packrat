#include "TransferPage.h"

#include "ActivityLog.h"
#include "ReadOnly.h"
#include "AppData.h"
#include "Asks.h"
#include "Cards.h"
#include "FileDialogs.h"
#include "FileDrop.h"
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
#include "core/FileKinds.h"
#include "core/Folders.h"
#include "core/Format.h"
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
#include <QStyle>
#include <QTime>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace {
const QString kTransfer = QStringLiteral("TRANSFER");
const QString kFiles = QStringLiteral("FILES TO SEND");
const QString kProgress = QStringLiteral("PROGRESS");
const QString kActivity = QStringLiteral("ACTIVITY");
constexpr int kSortRole = Qt::UserRole + 1;   // what the list sorts by: sizes by value, names and states by text
constexpr int kPathRole = Qt::UserRole + 2;   // the file's path inside the Send From folder

QLabel* note(const QString& text)
{
    auto* l = new QLabel(text);
    l->setObjectName(QStringLiteral("muted"));
    l->setWordWrap(true);
    return l;
}

QLabel* redLine()                             // what is wrong with a field, right under it
{
    auto* l = new QLabel;
    l->setProperty("tone", QStringLiteral("err"));
    l->setWordWrap(true);
    l->hide();
    return l;
}

void sayAt(QLabel* line, const QString& text)
{
    line->setText(core::fmt::breakable(text));
    line->setVisible(!text.isEmpty());
}

const QString kSent = QStringLiteral("✓ Sent"), kThere = QStringLiteral("✓ Already There"), kFailed = QStringLiteral("✕ Failed"),
              kWaiting = QStringLiteral("Waiting"), kSending = QStringLiteral("Sending"), kStopped = QStringLiteral("Stopped");
const QString kHalf = QStringLiteral("Still Downloading"), kPartOnly = QStringLiteral("Not Complete");
bool hasArrived(const QString& status) { return status == kSent || status == kThere; }
bool isHalf(const QString& status) { return status == kHalf || status == kPartOnly; }   // never sent
const QString kTaken = QStringLiteral("✕ Name Is Taken");   // another file is there under its name: never replaced without a word
bool waits(const QString& status) { return !hasArrived(status) && !isHalf(status) && status != kTaken; }
QString files(qsizetype n) { return core::fmt::countOf(n, QStringLiteral("file"), QStringLiteral("files")); }

// A typed folder as Windows names it (D:\\Media); one of WSL (/mnt/d/Media) stays as it is.
QString asShown(const QString& folder)
{
    return folder.startsWith(QLatin1Char('/')) && !folder.startsWith(QLatin1String("//")) ? folder : QDir::toNativeSeparators(folder);
}

struct Copied {                               // what came of the built-in copy
    QStringList errors;
    QString halt;                             // why it ended before the last file
    int replaced = 0;                         // what was there under a name went to the Trash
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
    h->setContentsMargins(12, 12, 12, 12);
    h->setSpacing(12);
    QWidget* left = buildLeft();
    QWidget* right = buildRight();
    h->addWidget(left, 0);
    h->addWidget(right, 1);
    auto* send = new QWidget;
    auto* sv = new QVBoxLayout(send);
    sv->setContentsMargins(0, 0, 0, 0);
    sv->setSpacing(0);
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
        if (m_tabs->currentIndex() != SendFiles || m_running || paths.size() != 1 || !QFileInfo(paths.first()).isDir() || FileDrop::on(this, m_onServer).contains(at)) return QRect();
        if (overSendTo(at)) return fieldAt(m_to, m_toBrowse);
        const QRect from = fieldAt(m_from, m_fromBrowse);
        return from.isEmpty() ? FileDrop::on(this, m_filesCard) : from;
    }, [this](const QPoint& at, const QStringList& paths) { dropped(at, paths); });
    m_cards->setup(qobject_cast<QVBoxLayout*>(m_leftScroll->widget()->layout()), m_leftScroll->widget(), m_leftScroll, {kTransfer},
                   &m_s.transferLeftCards, qobject_cast<QVBoxLayout*>(right->layout()), right, {kFiles, kProgress, kActivity},
                   &m_s.transferRightCards, {kFiles, kActivity});
    connect(&ReadOnly::all(), &ReadOnly::changed, this, &TransferPage::updateButtons);
    ReadOnly::all().addWork(this, [this](const QString& name) {
        const core::SshProfile* p = server();
        return m_running && !m_dryRun && m_toServer->isChecked() && p && p->name == name ? QStringLiteral("files are being sent to it") : QString();
    });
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
    lay->setSpacing(12);
    QVBoxLayout* b = nullptr;
    lay->addWidget(m_cards->make(kTransfer, &b));

    b->addWidget(new QLabel(QStringLiteral("Send From")));
    const QString chooseText = QStringLiteral("Choose…");
    m_from = new PathField(QDir::toNativeSeparators(m_s.transferFrom));
    m_from->setUsual(QDir::toNativeSeparators(readyFolder()));
    m_from->setToolTip(QStringLiteral("Its contents are sent, keeping their folders. Empty: the Staging page's Ready folder."));
    auto* fromBrowse = m_fromBrowse = new QPushButton(chooseText);
    fromBrowse->setToolTip(QStringLiteral("Chooses the folder whose files are sent."));
    auto* r1 = new QHBoxLayout;
    r1->addWidget(m_from, 1);
    r1->addWidget(fromBrowse);
    b->addLayout(r1);
    b->addWidget(m_fromLine = redLine());
    connect(m_from, &QLineEdit::editingFinished, this, [this] {
        const QString typed = QDir::fromNativeSeparators(m_from->typed());
        if (!typed.isEmpty() && m_from->text() != asShown(typed)) m_from->setText(asShown(typed));
        if (typed == m_s.transferFrom) return;
        m_s.transferFrom = typed;
        saveSettingsSoon();
        listFiles();
    });
    connect(fromBrowse, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getExistingDirectory(this, QStringLiteral("Send From"), source(), filedialogs::options(QFileDialog::ShowDirsOnly));
        if (f.isEmpty()) return;
        m_from->setText(QDir::toNativeSeparators(f));
        m_s.transferFrom = QDir::cleanPath(f);
        saveSettingsSoon();
        listFiles();
    });

    b->addWidget(new QLabel(QStringLiteral("Send To")));
    m_toServer = new QRadioButton(QStringLiteral("A Server"));
    m_toFolder = new QRadioButton(QStringLiteral("A Folder (a Mounted Share or Drive)"));
    auto* group = new QButtonGroup(this);
    group->addButton(m_toServer);
    group->addButton(m_toFolder);
    (m_s.transferTarget == QLatin1String("folder") ? m_toFolder : m_toServer)->setChecked(true);
    // One folder was kept for both targets until 0.1.4.
    if (m_s.transferTarget == QLatin1String("folder") && m_s.transferFolder.isEmpty()) m_s.transferFolder = std::exchange(m_s.transferTo, QString());
    static const QRegularExpression ofWindows(QStringLiteral("^([A-Za-z]:|\\\\\\\\)"));   // (taken over from the other choice: never a folder on the server)
    if (ofWindows.match(m_s.transferTo).hasMatch()) m_s.transferTo.clear();
    // What belongs to a target is right under it, and only seen while it is the one chosen.
    b->addWidget(m_toServer);
    m_serverPart = new QWidget;
    auto* sv = new QVBoxLayout(m_serverPart);
    sv->setContentsMargins(0, 0, 0, 6);          // (away from the other choice below)
    m_serverCombo = new PathCombo(16);
    m_serverCombo->setToolTip(QStringLiteral("The servers set up on the Files page."));
    sv->addWidget(m_serverCombo);
    m_addServer = new QPushButton(QStringLiteral("Add a Server…"));
    m_addServer->setToolTip(QStringLiteral("Its address, user name, and a password or key"));
    connect(m_addServer, &QPushButton::clicked, this, &TransferPage::serversWanted);
    sv->addWidget(m_addServer);
    m_onServerName = new QLabel(QStringLiteral("Folder on the Server"));
    sv->addWidget(m_onServerName);
    m_onServer = new PathField(m_s.transferTo);
    m_onServer->setToolTip(QStringLiteral("The folder on the server that holds your Movies and TV folders. Empty: the one from the server's settings."));
    m_onServerName->setBuddy(m_onServer);
    sv->addWidget(m_onServer);
    sv->addWidget(m_serverLine = redLine());
    sv->addWidget(m_serverLands = note(QString()));
    b->addWidget(m_serverPart);
    b->addWidget(m_toFolder);
    m_folderPart = new QWidget;
    auto* fv = new QVBoxLayout(m_folderPart);
    fv->setContentsMargins(0, 0, 0, 0);
    auto* r2 = new QHBoxLayout;
    fv->addLayout(r2);
    fv->addWidget(m_folderLine = redLine());
    fv->addWidget(m_folderLands = note(QString()));
    m_to = new PathField(QDir::toNativeSeparators(m_s.transferFolder));
    m_to->setPlaceholderText(QStringLiteral("The Folder"));
    m_toBrowse = new QPushButton(chooseText);
    m_toBrowse->setToolTip(QStringLiteral("Chooses the folder the files go to."));
    r2->addWidget(m_to, 1);
    r2->addWidget(m_toBrowse);
    b->addWidget(m_folderPart);
    auto targetChanged = [this] {
        m_s.transferTarget = m_toFolder->isChecked() ? QStringLiteral("folder") : QStringLiteral("server");
        m_serverPart->setVisible(m_toServer->isChecked());
        m_folderPart->setVisible(m_toFolder->isChecked());
        {   // Into a folder, rsync does it; the choice for servers is kept.
            const QSignalBlocker quiet(m_method);
            m_method->setCurrentIndex(qMax(0, m_method->findData(m_toFolder->isChecked() ? QStringLiteral("rsync") : m_s.transferMethod)));
        }
        m_methodNote->setText(methodNote());
        saveSettingsSoon();
        idle();
        markKnown();
        updateButtons();
    };
    connect(&HalfFiles::all(), &HalfFiles::changed, this, &TransferPage::look);   // complete now: its size is another too
    connect(&SentFiles::all(), &SentFiles::changed, this, [this] {                // On the Way to Jellyfin sent one of them
        if (m_running) return;
        markKnown();
        updateButtons();
    }, Qt::QueuedConnection);
    m_serverPart->setVisible(m_toServer->isChecked());
    m_folderPart->setVisible(m_toFolder->isChecked());
    connect(m_onServer, &QLineEdit::editingFinished, this, [this] { m_s.transferTo = m_onServer->typed(); saveSettingsSoon(); updateButtons(); });
    for (QLineEdit* e : std::initializer_list<QLineEdit*>{m_onServer, m_to})
        connect(e, &QLineEdit::textChanged, this, [this] {
            idle();
            markKnown();
            updateButtons();
        });
    connect(m_to, &QLineEdit::editingFinished, this, [this] {
        if (const QString own = asShown(m_to->text().trimmed()); own != m_to->text()) m_to->setText(own);
        m_s.transferFolder = QDir::fromNativeSeparators(m_to->text().trimmed()); saveSettingsSoon(); updateButtons(); });
    connect(m_toBrowse, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getExistingDirectory(this, QStringLiteral("Send To"), m_to->text(), filedialogs::options(QFileDialog::ShowDirsOnly));
        if (f.isEmpty()) return;
        m_to->setText(QDir::toNativeSeparators(f));
        m_s.transferFolder = QDir::cleanPath(f);
        saveSettingsSoon();
        updateButtons();
    });
    connect(m_serverCombo, &QComboBox::currentIndexChanged, this, [this, targetChanged] {
        m_s.transferServer = m_serverCombo->currentData().toString();
        targetChanged();
    });

    b->addSpacing(4);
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
        if (m_toServer->isChecked()) m_s.transferMethod = m_method->currentData().toString();
        m_methodNote->setText(methodNote());
        saveSettingsSoon();
        updateButtons();
    };
    connect(m_method, &QComboBox::currentIndexChanged, this, methodChanged);
    m_remove = new QCheckBox(QStringLiteral("Take Sent Files Out of the Folder"));
    m_remove->setChecked(m_s.transferRemoveAfter);
    m_remove->setToolTip(QStringLiteral("After each file arrives, it's removed from the Send From folder. The Ready folder holds "
                                        "hard links, so the downloads themselves stay."));
    connect(m_remove, &QCheckBox::toggled, this, [this](bool on) { m_s.transferRemoveAfter = on; saveSettingsSoon(); updateButtons(); });
    b->addWidget(m_remove);
    connect(m_toServer, &QRadioButton::toggled, this, targetChanged);
    methodChanged();
    m_fields = {m_from, fromBrowse, m_toServer, m_toFolder, m_serverPart, m_folderPart, m_remove};
    lay->addStretch(1);
    QTimer::singleShot(0, this, targetChanged);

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
    lay->setSpacing(12);
    QVBoxLayout* b = nullptr;
    lay->addWidget(m_filesCard = m_cards->make(kFiles, &b), 4);
    // The files in the Send From folder, in the folder's order in the model (the statuses are found by row there);
    // the list shows them sorted by the heading clicked.
    m_fileModel = new QStandardItemModel(0, 3, this);
    m_fileModel->setHorizontalHeaderLabels({QStringLiteral("File"), QStringLiteral("Size"), QStringLiteral("Status")});
    // Headings line up with their values (text left, sizes right); the first click sorts the largest first.
    m_fileModel->setHeaderData(0, Qt::Horizontal, int(Qt::AlignLeft | Qt::AlignVCenter), Qt::TextAlignmentRole);
    m_fileModel->setHeaderData(1, Qt::Horizontal, int(Qt::AlignRight | Qt::AlignVCenter), Qt::TextAlignmentRole);
    m_fileModel->setHeaderData(2, Qt::Horizontal, int(Qt::AlignLeft | Qt::AlignVCenter), Qt::TextAlignmentRole);
    m_fileModel->setHeaderData(1, Qt::Horizontal, int(Qt::DescendingOrder), Qt::InitialSortOrderRole);
    m_fileSort = new QSortFilterProxyModel(this);
    m_fileSort->setSourceModel(m_fileModel);
    m_fileSort->setSortRole(kSortRole);
    m_files = new ListTable;
    m_files->setModel(m_fileSort);
    m_files->setTextElideMode(Qt::ElideMiddle);
    m_files->setMinimumHeight(150);
    // File takes the spare width (until its own edge is dragged); Size and Status keep theirs.
    ListColumns columns{QStringLiteral("transfer"), {520, 100, 130}, 0, 220, 50, 0, Qt::AscendingOrder};
    columns.goFirst = {1};
    columns.longest = {{2, kThere}};
    m_files->setColumns(columns, &m_s.transferTableState, &m_s.tablesKeepWidths);
    m_files->setItemDelegateForColumn(2, new pathcells::StateCell(m_files));
    m_files->installEventFilter(this);   // Delete
    connect(m_files, &ListTable::columnsChanged, this, &TransferPage::saveSettingsSoon);
    m_files->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_files, &QWidget::customContextMenuRequested, this, &TransferPage::fileMenu);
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
    m_log->setMinimumHeight(60);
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
    m_refreshBtn->setToolTip(QStringLiteral("Lists the files in the Send From folder again."));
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
    bool arrived = false;
    for (const QModelIndex& i : m_files->selectionModel()->selectedRows()) {
        const QString st = statusOf(m_fileSort->mapToSource(i).row());
        arrived = arrived || hasArrived(st) || st == kTaken;
    }
    menus::setAvailable(m.addAction(QStringLiteral("Send Again"), this, &TransferPage::sendAgain), arrived && !m_running,
                        m_running ? running : QStringLiteral("It hasn't been sent yet."), QStringLiteral("The next transfer writes it once more, for example when the copy there is damaged. Once the new one is complete, the one there goes to %1.").arg(trashName()));
    const QString local = QDir(source()).filePath(pathOf(m_fileSort->mapToSource(at).row()));   // the list is sorted: the model's row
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
        const QString rel = pathOf(r);
        m_leftOut << rel;
        m_total -= QFileInfo(QDir(source()).filePath(rel)).size();
        m_fileModel->removeRow(r);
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
    const QString from = source();
    if (!m_fromBad.isEmpty() || !QFileInfo(from).isDir()) {
        m_summary->setText(m_fromBad.isEmpty() && !from.isEmpty() ? QStringLiteral("%1 doesn't exist yet: the Staging page's Add to Ready Folder makes it.")
                                                                        .arg(core::fmt::breakable(QDir::toNativeSeparators(from)))
                                                                  : QString());
        return;
    }
    QString text = QStringLiteral("%1 · %2 · in %3").arg(files(m_fileModel->rowCount()), core::fmt::size(m_total), core::fmt::breakable(QDir::toNativeSeparators(from)));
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
        if (QStandardItem* sz = m_fileModel->item(i, 1)) sz->setText(core::fmt::size(sz->data(kSortRole).toLongLong()));
    if (m_fileModel->rowCount() > 0 || !m_leftOut.isEmpty()) showSummary();
}

void TransferPage::applyLook()
{
    for (int i = 0; i < m_fileModel->rowCount(); ++i) {       // the statuses' colors
        const QString st = statusOf(i), tip = m_fileModel->item(i, 2)->toolTip();
        m_fileModel->item(i, 2)->setText(QString());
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

QString TransferPage::source() const
{
    return m_s.transferFrom.isEmpty() ? readyFolder() : m_s.transferFrom;
}

QString TransferPage::readyFolder() const
{
    if (!m_s.readyFolder.isEmpty()) return m_s.readyFolder;
    QString staging = m_s.stagingFolder;
    if (staging.isEmpty()) {
        const QStringList qb = StagingPage::qbittorrentFolders();
        staging = qb.isEmpty() ? QString() : qb.first();
    }
    return staging.isEmpty() ? QString() : QDir(QFileInfo(QDir::cleanPath(staging)).absolutePath()).filePath(QStringLiteral("Ready for Jellyfin"));
}

const core::SshProfile* TransferPage::server() const
{
    const QString name = m_serverCombo ? m_serverCombo->currentData().toString() : m_s.transferServer;
    for (const core::SshProfile& p : m_s.servers)
        if (p.name == name) return &p;
    return nullptr;
}

void TransferPage::serversChanged()
{
    const QSignalBlocker b(m_serverCombo);
    m_serverCombo->clear();
    for (const core::SshProfile& p : m_s.servers) m_serverCombo->addItem(QStringLiteral("%1 (%2)").arg(p.name, p.address()), p.name);
    const bool any = !m_s.servers.isEmpty();   // none: the button to add one is at the drop-down's place
    m_serverCombo->setVisible(any);
    m_onServer->setVisible(any);
    m_onServerName->setVisible(any);
    m_addServer->setVisible(!any);
    ReadOnly::mark(m_serverCombo);
    const int i = m_serverCombo->findData(m_s.transferServer);
    m_serverCombo->setCurrentIndex(qMax(0, i));
    m_s.transferServer = m_serverCombo->currentData().toString();
    markKnown();
    updateButtons();
    m_sync->serversChanged();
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
    m_from->setUsual(QDir::toNativeSeparators(readyFolder()));
    const QString from = source();
    m_fromBad = m_s.transferFrom.isEmpty() ? QString() : core::folderProblem(from);
    const bool there = !from.isEmpty() && m_fromBad.isEmpty() && QFileInfo(from).isDir();
    if (!there && m_fromBad.isEmpty() && !m_s.transferFrom.isEmpty()) m_fromBad = QStringLiteral("This folder isn't there now.");
    QList<QPair<QString, qint64>> found;
    QStringList tops;
    if (there) {
        const QDir base(from);
        QDirIterator it(from, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QFileInfo f = it.nextFileInfo();
            const QString rel = base.relativeFilePath(f.filePath());
            if (const QString top = rel.section(QLatin1Char('/'), 0, 0); top != rel && !tops.contains(top)) tops << top;
            if (!m_leftOut.contains(rel)) found << qMakePair(rel, f.size());
        }
    }
    tops.sort(Qt::CaseInsensitive);
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first.compare(b.first, Qt::CaseInsensitive) < 0; });
    QHash<QString, QPair<QString, QString>> before;           // path -> its status and tip
    QList<QPair<QString, qint64>> listed;
    for (int i = 0; i < m_fileModel->rowCount(); ++i) {
        const qint64 size = m_fileModel->item(i, 1)->data(kSortRole).toLongLong();
        listed << qMakePair(pathOf(i), size);
        if (quiet) before.insert(pathOf(i) + QLatin1Char('|') + QString::number(size), {statusOf(i), m_fileModel->item(i, 2)->toolTip()});
    }
    if (!quiet || listed != found) {
        m_fileModel->setRowCount(0);
        m_total = 0;
        m_tops = tops;
        for (const auto& [f, size] : std::as_const(found)) {
            m_total += size;
            auto* name = new QStandardItem(QDir::toNativeSeparators(f));
            name->setData(f, kPathRole);
            name->setData(f.toLower(), kSortRole);
            auto* sz = new QStandardItem(core::fmt::size(size));
            sz->setData(size, kSortRole);   // by value: "2.1 GB" above "900 MB"; shown again in other units (View > Units)
            sz->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            m_fileModel->appendRow(QList<QStandardItem*>{name, sz, new QStandardItem});
            const auto was = before.value(f + QLatin1Char('|') + QString::number(size), {kWaiting, QString()});
            setStatus(m_fileModel->rowCount() - 1, was.first, was.second);
        }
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
        if (onlyWaiting && m_wereTaken.contains(pathOf(i))) {
            setStatus(i, kTaken, takenTip());
            continue;
        }
        if (isHalf(statusOf(i)) || (statusOf(i) == kTaken && !SentFiles::all().wantsAgain(placeOf(pathOf(i))))) continue;
        const SentFiles::One* one = SentFiles::all().sentTo(placeOf(pathOf(i)), m_fileModel->item(i, 1)->data(kSortRole).toLongLong());
        if (one) setStatus(i, statusOf(i) == kThere ? kThere : kSent, QStringLiteral("Sent on %1.").arg(core::fmt::moment(one->when)));
        else if (SentFiles::all().wantsAgain(placeOf(pathOf(i)))) setStatus(i, statusOf(i) == kFailed || statusOf(i) == kStopped ? statusOf(i) : kWaiting, QStringLiteral("It is sent once more, also when it is there already."));
        else if (hasArrived(statusOf(i))) setStatus(i, kWaiting);
    }
    emit badgeChanged();
}

// Half a film never goes to the server, by whatever name it is in this folder.
void TransferPage::markHalves()
{
    if (m_running) return;
    const bool own = core::onOwnDrive(source());               // (asking a share for every file would take long)
    for (int i = 0; i < m_fileModel->rowCount(); ++i) {
        QString why;
        if (const QString half = halfStatus(i, own, &why); !half.isEmpty()) setStatus(i, half, why);
        else if (isHalf(statusOf(i))) setStatus(i, kWaiting);
    }
}

// A file whose download isn't complete, and why; empty: it can be sent. Files that were whole once aren't looked at again
// until they change.
QString TransferPage::halfStatus(int row, bool own, QString* why)
{
    const QString file = QDir(source()).filePath(pathOf(row));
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
        if (isHalf(statusOf(i))) out << pathOf(i);
    return out;
}

void TransferPage::sendAgain()
{
    if (m_running) return;
    QList<SentFiles::One> again;
    for (const QModelIndex& i : m_files->selectionModel()->selectedRows()) {
        const int row = m_fileSort->mapToSource(i).row();
        if (hasArrived(statusOf(row)) || statusOf(row) == kTaken) again << SentFiles::One{placeOf(pathOf(row)), pathOf(row), 0, QDateTime::currentDateTime()};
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
    QStandardItem* st = m_fileModel->item(row, 2);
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
    const QStandardItem* st = m_fileModel->item(row, 2);
    return st ? st->text() : QString();
}

QString TransferPage::pathOf(int row) const
{
    const QStandardItem* it = m_fileModel->item(row, 0);
    return it ? it->data(kPathRole).toString() : QString();
}

void TransferPage::updateEmptyText()
{
    const bool empty = m_fileModel->rowCount() == 0;
    const bool ready = m_s.transferFrom.isEmpty();
    m_emptyText->show(!m_leftOut.isEmpty() ? QStringLiteral("Every File Is Left Out\n\nRefresh lists them again.")
                      : ready ? QStringLiteral("Nothing to Send\n\nOn the Staging page, Add to Ready Folder puts named films and shows here.")
                              : QStringLiteral("Nothing to Send\n\nThere are no files in the folder under Send From."), empty);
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
    if (m_toServer->isChecked())
        return QStringLiteral("rsync runs in WSL and signs in with WSL's own SSH key, as when it's run by hand. "
                              "It sends what isn't there yet, and carries on where a stopped run ended.");
#else
    if (m_toServer->isChecked())
        return QStringLiteral("rsync signs in with the server's SSH key, as when it's run by hand. "
                              "It sends what isn't there yet, and carries on where a stopped run ended.");
#endif
    return QStringLiteral("rsync sends what isn't there yet, and carries on where a stopped run ended.");
}

bool TransferPage::withRsync() const { return !m_toServer->isChecked() || m_method->currentData().toString() == QLatin1String("rsync"); }

// The server's media folder. When that is the Movies folder itself and a folder Movies is sent, the one above it: the films
// would land in Movies/Movies otherwise.
QString TransferPage::usualOnServer() const
{
    if (!server()) return {};
    return usualFor(server()->mediaFolder, !m_tops.isEmpty() ? m_tops : m_s.transferFrom.isEmpty() ? QStringList{QStringLiteral("Movies"), QStringLiteral("TV")} : QStringList());
}

QString TransferPage::usualFor(QString folder, const QStringList& tops)
{
    while (folder.size() > 1 && folder.endsWith(QLatin1Char('/'))) folder.chop(1);
    return folder.startsWith(QLatin1Char('/')) && tops.contains(folder.section(QLatin1Char('/'), -1)) ? core::parentRemote(folder) : folder;
}

// Where the files go: a folder on the server (its usual one when none is typed), or one on this computer.
QString TransferPage::target() const
{
    if (!m_toServer->isChecked()) return QDir::fromNativeSeparators(m_to->text().trimmed());
    const QString typed = m_onServer->typed();
    return typed.isEmpty() ? usualOnServer() : typed;
}

QString TransferPage::placeOf(const QString& relative) const
{
    if (!m_toServer->isChecked()) return QDir::cleanPath(target() + QLatin1Char('/') + relative);
    return server() ? server()->name + QLatin1Char(':') + QDir::cleanPath(core::joinRemote(target(), relative)) : QString();
}

QString TransferPage::placeName() const
{
    return m_toServer->isChecked() && server() ? QStringLiteral("%1 on %2").arg(target(), server()->name) : QDir::toNativeSeparators(target());
}

QString TransferPage::landsText(bool going) const
{
    const QStringList tops = this->tops(going);
    if (target().isEmpty() || m_fileModel->rowCount() == 0) return {};
    const auto at = [this](const QString& top) {
        const QString path = m_toServer->isChecked() ? core::joinRemote(target(), top) : QDir::toNativeSeparators(QFileInfo(QDir::cleanPath(target())).fileName() + QLatin1Char('/') + top);   // (all of it is in the field)
        if (path.size() > 34 || path.isEmpty()) return core::fmt::breakable(path);
        QString whole = path;                                  // a short one stays in one line
        for (const QChar c : {QLatin1Char('/'), QLatin1Char('\\')}) whole.replace(c, QString(c) + QChar(0x2060));
        return whole.replace(QLatin1Char(' '), QChar(0xA0));
    };
    if (tops.isEmpty()) return going ? QString() : QStringLiteral("The files land in %1.").arg(core::fmt::breakable(m_toServer->isChecked() ? target() : QDir::toNativeSeparators(target())));
    bool loose = false;                                        // files beside the folders: where they land is told too
    for (int i = 0; i < m_fileModel->rowCount() && !loose; ++i)
        loose = !pathOf(i).contains(QLatin1Char('/')) && !(going && !waits(statusOf(i)));
    const QString into = core::fmt::breakable(m_toServer->isChecked() ? target() : QDir::toNativeSeparators(target()));
    const QString others = loose ? QStringLiteral(" Loose files land in %1.").arg(into) : QString();
    const bool films = tops.contains(QLatin1String("Movies")), shows = tops.contains(QLatin1String("TV"));
    if (films && shows) return QStringLiteral("Films land in %1, shows in %2.").arg(at(QStringLiteral("Movies")), at(QStringLiteral("TV"))) + others;
    if (films || shows) return (films ? QStringLiteral("Films land in %1.") : QStringLiteral("Shows land in %1.")).arg(at(films ? QStringLiteral("Movies") : QStringLiteral("TV"))) + others;
    if (loose)
        return tops.size() == 1 ? QStringLiteral("The files land in %1 and in its folder %2.").arg(into, core::fmt::breakable(tops.first()))
                                : QStringLiteral("The files land in %1 and in %2 folders there.").arg(into, core::fmt::count(tops.size()));
    return tops.size() == 1 ? QStringLiteral("The files land in %1.").arg(at(tops.first()))
                            : QStringLiteral("The files land in %1 and %2 beside it.").arg(at(tops.first()), core::fmt::countOf(tops.size() - 1, QStringLiteral("folder"), QStringLiteral("folders")));
}

QStringList TransferPage::tops(bool going) const
{
    QStringList out;
    for (int i = 0; i < m_fileModel->rowCount(); ++i) {
        if (going && !waits(statusOf(i))) continue;
        const QString path = pathOf(i), top = path.section(QLatin1Char('/'), 0, 0);
        if (top != path && !out.contains(top)) out << top;
    }
    return out;
}

// ---------------------------------------------------------------------------------------------------------------
// Dropped from the file manager

QRect TransferPage::fieldAt(const QWidget* field, const QWidget* button) const
{
    const QRect r = FileDrop::on(this, field).united(FileDrop::on(this, button));
    return r.isEmpty() ? r : r.adjusted(-6, -6, 6, 6);
}

bool TransferPage::overSendTo(const QPoint& at) const { return m_folderPart->isVisible() && fieldAt(m_to, m_toBrowse).contains(at); }

void TransferPage::dropped(const QPoint& at, const QStringList& paths)
{
    const auto no = [this](const QString& why) { tell(why, QStringLiteral("warn")); };
    if (m_running) return no(QStringLiteral("Wait for the transfer to end, or stop it."));
    if (paths.isEmpty()) return;
    const bool folder = QFileInfo(paths.first()).isDir();
    if (paths.size() > 1 || !folder)
        return no(folder ? QStringLiteral("Drop one folder at a time: Transfer sends what is in it.")
                         : QStringLiteral("Transfer sends a whole folder. Drop the folder that the files are in."));
    if (FileDrop::on(this, m_onServer).contains(at)) return no(QStringLiteral("This is a folder on the server. Drop the folder on Send From to send what is in it."));
    const QString path = QDir::cleanPath(paths.first()), shown = QDir::toNativeSeparators(path);
    const bool sendTo = overSendTo(at);
    if (sendTo) {
        m_to->setText(shown);
        m_s.transferFolder = path;
        updateButtons();
    } else {
        m_from->setText(shown);
        m_s.transferFrom = path;
        listFiles();
    }
    saveSettingsSoon();
    const QString now = (sendTo ? QStringLiteral("Send To is now %1.") : QStringLiteral("Send From is now %1.")).arg(core::fmt::breakable(shown));
    const QString lands = landsText();                         // (a folder of pictures may be aimed at the films' folder)
    tell(lands.isEmpty() ? now : now + QLatin1Char(' ') + lands, QStringLiteral("ok"));
}

bool TransferPage::takesOut() const { return m_remove->isChecked(); }

// After a run, before the list is read again: what has arrived is remembered, whether it stays here or was taken out.
void TransferPage::keepSent(const QString& from)
{
    const QDir base(from);
    const QDateTime now = QDateTime::currentDateTime();
    QList<SentFiles::One> sent;
    QStringList emptied;
    for (int i = 0; i < m_fileModel->rowCount(); ++i) {
        if (!hasArrived(statusOf(i))) continue;
        const QString rel = pathOf(i);
        sent << SentFiles::One{m_runTo + (m_runTo.endsWith(QLatin1Char('/')) ? QString() : QStringLiteral("/")) + rel, rel,
                               m_fileModel->item(i, 1)->data(kSortRole).toLongLong(), now};
        const QString folder = QFileInfo(base.filePath(rel)).path();
        if (m_takesOut && !emptied.contains(folder) && !QFileInfo::exists(base.filePath(rel))) emptied << folder;
    }
    SentFiles::all().add(sent);
    // The folders of the files taken out, when nothing at all is left in them. Only below the Ready folder: another folder
    // is somebody's own, with its folders as they want them.
    const QString ready = QDir::cleanPath(readyFolder());
    if (ready.isEmpty() || !core::sameFolder(ready, from)) return;
    for (const QString& f : std::as_const(emptied)) core::removeEmptyFolders(f, QDir::cleanPath(from));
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
    for (int i = 0; i < m_fileModel->rowCount(); ++i) {
        const QString st = statusOf(i);
        if (isHalf(st)) continue;
        all << pathOf(i);
        there += hasArrived(st);
    }
    const bool toServer = m_toServer->isChecked();
    Jobs::Job j;
    j.id = jobId();
    j.page = key();
    j.icon = toServer ? QStringLiteral("upload") : QStringLiteral("copy");
    j.title = core::jobs::titleOf(all);
    if (const QString from = QFileInfo(QDir::cleanPath(m_runFrom)).fileName(); all.size() > 1 && j.title == files(all.size()) && !from.isEmpty())
        j.title = QStringLiteral("%1, %2").arg(from, j.title);  // "13 files" says nothing: "Holiday, 13 files"
    const QString to = toServer && server() ? server()->name : QFileInfo(target()).fileName().isEmpty() ? QDir::toNativeSeparators(target()) : QFileInfo(target()).fileName();
    QStringList l{all.size() == 1 ? QStringLiteral("To %1").arg(to) : QStringLiteral("%1 of %2 to %3").arg(core::fmt::count(there), files(all.size()), to)};
    if (m_speed > 0) l << core::fmt::speed(m_speed);
    j.detail = l.join(QStringLiteral(", "));
    j.share = m_goal > 0 ? qBound(0.0, double(m_sent) / double(m_goal), 1.0) : -1;
    j.left = m_speed > 0 ? left : -1;
    const QString folder = core::jobs::commonFolder(all);
    j.server = toServer && server() ? server()->name : QString();
    j.place = toServer ? core::joinRemote(target(), folder) : QDir::cleanPath(target() + QLatin1Char('/') + folder);
    j.stop = [this] { stop(); };
    j.stopTip = QStringLiteral("Stop. Start Transfer goes on from there.");
    // The same once more, and asked as with Start Transfer. If something else is chosen on the page by now, the page says so.
    j.again = [this, from = m_runFrom, toWhere = m_runTo] {
        emit Jobs::it()->wanted(key(), QString(), QString());
        showTab(0);
        if (source() == from && placeOf(QString()) == toWhere) start(false, true);
    };
    Jobs::it()->set(this, j);
}

QString TransferPage::problem(bool complete, At* at) const
{
    At page = At::Page;
    At& where = at ? *at : page;
    where = At::From;
    if (!m_fromBad.isEmpty()) return m_fromBad;
    where = At::Page;
    if (m_fileModel->rowCount() == 0) return QStringLiteral("Nothing to send.");
    QStringList files;
    if (complete && !m_toServer->isChecked()) for (int i = 0; i < m_fileModel->rowCount(); ++i) files << pathOf(i);
    if (const QString p = goalProblem(complete, source(), target(), files, &where); !p.isEmpty()) return p;
    where = At::Page;
    QStringList rows;
    for (int i = 0; i < m_fileModel->rowCount(); ++i) rows << statusOf(i);
    if (const qsizetype half = halves().size(); half > 0 && half == m_fileModel->rowCount())
        return half == 1 ? QStringLiteral("This file isn't completely downloaded yet.") : QStringLiteral("These files aren't completely downloaded yet.");
    if (waiting() == 0 && !(takesOut() && withRsync()))
        return rows.contains(kTaken) ? QStringLiteral("What is left has a name that another file has there. To replace that one, right-click the file here and choose Send Again.")
                                     : QStringLiteral("Everything has been sent. To send a file again, right-click it.");
    return methodProblem(withRsync());
}

QString TransferPage::goalProblem(bool complete, const QString& from, const QString& to, const QStringList& files, At* at) const
{
    At page = At::Page;
    At& where = at ? *at : page;
    where = At::Page;
    const bool toServer = m_toServer->isChecked();
    if (toServer && !server()) return QStringLiteral("Add a server first.");
    if (toServer && to.isEmpty()) return QStringLiteral("Type the folder on the server to send to.");
    if (toServer && !to.startsWith(QLatin1Char('/'))) {
        where = At::Server;
        return QStringLiteral("A folder on the server starts with a /, such as /srv/media.");
    }
    if (!toServer && to.isEmpty()) return QStringLiteral("Choose the folder to send to.");
    // A folder of this computer is looked at while it is typed; a share only at the start (one that is away takes seconds).
    const bool share = to.startsWith(QLatin1String("//")) || from.startsWith(QLatin1String("//"));
    if (!toServer && (complete || !share)) {
        where = At::Folder;
        if (const QString p = core::folderProblem(to); !p.isEmpty()) return p;
        if (const QString p = core::sendProblem(from, to, files); !p.isEmpty()) return p;
#ifdef Q_OS_WIN
        if (takesOut() && to.startsWith(QLatin1Char('/')) && !share && !to.startsWith(QLatin1String("/mnt/")))
            return QStringLiteral("With Take Sent Files Out of the Folder, type the folder as Windows names it (D:\\Media).");
#endif
        where = At::Page;
    }
    if (toServer && takesOut()) {
        // Sent onto itself and then taken out, a file would be gone: the folder here can be the server's own, by its share.
        const QString host = server()->host.trimmed();
        if (host.compare(QLatin1String("localhost"), Qt::CaseInsensitive) == 0 || QHostAddress(host).isLoopback())
            return QStringLiteral("The server's address is this computer's own: untick Take Sent Files Out of the Folder.");
        if (share || !core::onOwnDrive(from))
            return QStringLiteral("Send From is on a network drive, which can be the server's own folder: untick Take Sent Files Out of the Folder.");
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
    if (!m_files || !m_startBtn || !m_method || !m_toServer || !m_remove) return;   // still being built
    At at = At::Page;
    const QString why = m_running ? QString() : problem(false, &at);
    sayAt(m_fromLine, at == At::From ? why : QString());
    sayAt(m_serverLine, at == At::Server ? why : QString());
    sayAt(m_folderLine, at == At::Folder ? why : QString());
    m_onServer->setUsual(usualOnServer());
    if (usualOnServer().isEmpty()) m_onServer->setPlaceholderText(QStringLiteral("/srv/media"));
    const bool toServer = m_toServer->isChecked();
    // Where it all lands. A folder named like one that is sent is most likely the wrong one, one too deep.
    const QString last = QDir::cleanPath(target()).section(QLatin1Char('/'), -1);
    const bool twice = !last.isEmpty() && tops().contains(last, Qt::CaseInsensitive);
    const QString above = toServer ? core::parentRemote(QDir::cleanPath(target())) : QDir::toNativeSeparators(QFileInfo(QDir::cleanPath(target())).path());
    for (QLabel* l : {m_serverLands, m_folderLands}) {
        const QString text = at == At::Server || at == At::Folder ? QString() : landsText();
        l->setText(text.isEmpty() || !twice ? text : QStringLiteral("%1 Most likely %2 is the right folder here.").arg(text, core::fmt::breakable(above)));
        l->setVisible(!text.isEmpty());
        if (l->property("tone").toString() != (twice ? QLatin1String("warn") : QLatin1String(""))) {
            l->setProperty("tone", twice ? QStringLiteral("warn") : QString());
            l->setObjectName(twice ? QString() : QStringLiteral("muted"));
            l->style()->unpolish(l);
            l->style()->polish(l);
        }
    }
    for (QWidget* w : std::as_const(m_fields)) w->setEnabled(!m_running);
    for (QRadioButton* b : {m_toServer, m_toFolder}) b->setToolTip(m_running ? QStringLiteral("Wait for the transfer to end, or stop it.") : QString());
    m_method->setEnabled(!m_running && m_toServer->isChecked());
    // (Preview only asks the server, so it goes on.)
    const core::SshProfile* p = toServer ? server() : nullptr;
    const QString locked = p ? ReadOnly::why(p->name) : QString();
    m_startBtn->setEnabled(!m_running && why.isEmpty() && locked.isEmpty());
    m_previewBtn->setEnabled(!m_running && why.isEmpty() && withRsync());
    m_previewBtn->setToolTip(withRsync() ? QStringLiteral("Asks rsync what it would send, without sending anything.") : QStringLiteral("Preview works with rsync."));
    m_refreshBtn->setEnabled(!m_running);
    m_stopBtn->setEnabled(m_running);
    m_startBtn->setToolTip(m_running ? QStringLiteral("Files are being sent.") : !why.isEmpty() ? why : !locked.isEmpty() ? locked : QStringLiteral("Sends the files."));
    m_note->setText(at == At::Page && !why.isEmpty() ? why : why.isEmpty() ? locked : QString());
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

// The Ready folder's files, wherever Send From points now.
TransferPage::Goal TransferPage::goal() const
{
    Goal g;
    g.folder = !m_toServer->isChecked();
    g.rsync = withRsync();
    g.takeOut = takesOut();
    if (const core::SshProfile* p = g.folder ? nullptr : server()) g.server = *p;
    const QString typed = g.folder ? QDir::fromNativeSeparators(m_to->text().trimmed()) : m_onServer->typed();
    g.root = !typed.isEmpty() || g.folder ? typed : usualFor(g.server.mediaFolder, {QStringLiteral("Movies"), QStringLiteral("TV")});
    g.name = g.folder ? QDir::toNativeSeparators(g.root) : g.server.name;
    g.problem = goalProblem(false, readyFolder(), g.root, {});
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

void TransferPage::start(bool dryRun, bool ask)
{
    if (m_running || !(m_startBtn->isEnabled() || (dryRun && m_previewBtn->isEnabled()))) return;
    const bool toServer = m_toServer->isChecked();
    const core::SshProfile* p = server();
    markHalves();                                              // (a download may have begun or ended since the list was read)
    QString why = problem(true);                               // the disks may have changed since the buttons were set
    if (why.isEmpty() && toServer && !dryRun && p) why = ReadOnly::why(p->name);
    if (why.isEmpty() && !dryRun && m_other) why = m_other();
    if (why.isEmpty() && !toServer && !dryRun) {               // room for it, before anything is sent
        qint64 needs = 0;
        for (int i = 0; i < m_fileModel->rowCount(); ++i) {
            if (isHalf(statusOf(i))) continue;
            const QString place = placeOf(pathOf(i));
            if (!QFileInfo::exists(place) || SentFiles::all().wantsAgain(place)) needs += m_fileModel->item(i, 1)->data(kSortRole).toLongLong();
        }
        if (const qint64 free = core::freeSpace(target()); free >= 0 && needs > free)
            why = QStringLiteral("%1 are needed in %2, and only %3 are free.").arg(core::fmt::size(needs), QDir::toNativeSeparators(target()), core::fmt::size(free));
    }
    if (!why.isEmpty()) {
        fail(QStringLiteral("Nothing was sent. %1").arg(why));
        emit finished(false);
        return;
    }
    // rsync looks at every file, or, when some are written once more, only at those that are still to be sent.
    m_again.clear();
    m_only.clear();
    m_goal = 0;
    m_halves = halves();
    qint64 all = 0;
    for (int i = 0; i < m_fileModel->rowCount(); ++i) {
        if (isHalf(statusOf(i))) continue;
        all += m_fileModel->item(i, 1)->data(kSortRole).toLongLong();
        if (SentFiles::all().wantsAgain(placeOf(pathOf(i)))) m_again.insert(pathOf(i));
        if (!waits(statusOf(i))) continue;
        m_only << pathOf(i);
        m_goal += m_fileModel->item(i, 1)->data(kSortRole).toLongLong();
    }
    // On a server, what Send Again replaces goes to the Trash there: only the built-in copy can do that.
    m_rsyncNow = withRsync() && (dryRun || !toServer || m_again.isEmpty());
    if (m_again.isEmpty() || !m_rsyncNow) {
        m_only.clear();
        m_goal = all;
    }
    if (ask && !dryRun) {
        qint64 bytes = 0;
        for (int i = 0; i < m_fileModel->rowCount(); ++i)
            if (waits(statusOf(i))) bytes += m_fileModel->item(i, 1)->data(kSortRole).toLongLong();
        const int fresh = waiting();
        QStringList more;
        if (const QString lands = landsText(true); !lands.isEmpty()) more << lands;
        if (takesOut()) more << QStringLiteral("Each file is taken out of %1 once it has arrived.").arg(core::fmt::breakable(QDir::toNativeSeparators(source())));
        else if (m_again.size() < fresh || fresh == 0) more << QStringLiteral("What is there already stays as it is, also another file of the same name.");
        if (!m_again.isEmpty())
            more << (m_again.size() == fresh ? QStringLiteral("What is there now goes to %1 once the new file is complete.").arg(trashName())
                                             : QStringLiteral("%2 sent once more; what is there now goes to %1 once the new file is complete.").arg(trashName(),
                                                   m_again.size() == 1 ? QStringLiteral("1 of them is") : QStringLiteral("%1 of them are").arg(core::fmt::count(m_again.size()))));
        if (!m_halves.isEmpty())
            more << (m_halves.size() == 1 ? QStringLiteral("1 file is still being downloaded and isn't sent.") : QStringLiteral("%1 files are still being downloaded and aren't sent.").arg(core::fmt::count(m_halves.size())));
        if (!asks::sure(this, {fresh > 0 ? QStringLiteral("Send %1 (%2) to %3?").arg(files(fresh), core::fmt::size(bytes), core::fmt::breakable(placeName()))
                                         : QStringLiteral("Send the files to %1 again?").arg(core::fmt::breakable(placeName())),
                               more.join(QStringLiteral("\n\n")), QStringLiteral("Start Transfer"), false, QStringLiteral("Start Transfer")}))
            return;
        if (m_running || !m_startBtn->isEnabled()) return;     // (something changed while the question was open)
    }
    untell();
    m_running = true;
    m_dryRun = dryRun;
    m_takesOut = takesOut() && !dryRun;
    m_runFrom = source();
    m_runTo = placeOf(QString());
    m_kept = 0;
    m_errors.clear();
    m_wouldSend.clear();
    m_told.clear();
    m_named.clear();
    m_taken.clear();
    m_otherDate.clear();
    m_unseen.clear();
    m_keptBeside.clear();
    m_replaced = 0;
    m_passed = 0;
    m_sending.clear();
    m_speed = 0;
    m_sent = m_moved = 0;
    m_clock.start();
    m_bar->setValue(0);
    m_current->setText(dryRun ? QStringLiteral("Asking rsync what it would send…") : QStringLiteral("Starting…"));
    m_stats->setText(QStringLiteral(" "));
    m_wereTaken.clear();
    for (int i = 0; i < m_fileModel->rowCount(); ++i) {
        if (statusOf(i) == kTaken && !m_again.contains(pathOf(i))) m_wereTaken.insert(pathOf(i));
        if (!isHalf(statusOf(i))) setStatus(i, dryRun ? QStringLiteral("Checking") : kWaiting);
    }
    updateButtons();
    reportJob();
    if (!m_rsyncNow) startSftp();
    else if (toServer && p->routes().size() > 1) findRoute(dryRun);
    else startRsync(dryRun, toServer ? p->routes().value(0).host : QString());
}

// A server with two addresses (home and Tailscale): rsync gets the one that answers now, after the app has seen by its
// key that it's really this server.
void TransferPage::findRoute(bool dryRun)
{
    const core::SshProfile p = *server();
    m_current->setText(QStringLiteral("Looking for %1…").arg(p.name));
    m_stop = std::make_shared<std::atomic_bool>(false);
    auto stop = m_stop;
    QPointer<TransferPage> self(this);
    connectServer(m_conn, p, this, [this, self, stop, dryRun, name = p.name](bool ok, const QString& error) {
        if (!self) return;
        const core::SshRoute route = m_conn->route();
        m_conn->close();
        if (*stop) return done(false, QStringLiteral("Stopped."), dryRun);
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
    const bool others = std::any_of(m_only.cbegin(), m_only.cend(), [this](const QString& f) { return !m_again.contains(f); });
    runRsync(dryRun ? Pass::Preview : m_again.isEmpty() || others ? Pass::New : Pass::Again);
}

void TransferPage::runRsync(Pass pass)
{
    m_pass = pass;
    const bool dryRun = pass == Pass::Preview;
    const bool toServer = m_toServer->isChecked();
    const core::SshProfile* p = server();
    core::rsync::Options o;
    if (toServer) o = TransferPage::toServer(*p, m_host, target());
    else o.destination = target();
    o.source = source();
    o.dryRun = dryRun || pass == Pass::Look;
    o.removeSent = m_takesOut && pass != Pass::Look;
    o.leaveOut = m_leftOut + m_halves;   // taken out of the list, or not complete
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
    const QDir from(m_runFrom);
    QStringList out;
    for (int i = 0; i < m_fileModel->rowCount(); ++i)
        if (!isHalf(statusOf(i)) && !named.contains(pathOf(i)) && QFileInfo::exists(from.filePath(pathOf(i)))) out << pathOf(i);
    return out;
}

// After the look: m_taken has the names another file has there, m_wouldSend what isn't there at all.
void TransferPage::sortOut(bool seen)
{
    const QDir from(m_runFrom);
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
    const QDir to(core::rsync::windowsPath(target()));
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

QString TransferPage::trashName() const
{
#ifdef Q_OS_WIN
    return m_toServer->isChecked() ? QStringLiteral("the server's Trash") : QStringLiteral("the Recycle Bin");
#else
    return m_toServer->isChecked() ? QStringLiteral("the server's Trash") : QStringLiteral("the Trash");
#endif
}

QString TransferPage::takenTip() const
{
    return QStringLiteral("Another file is there under its name, with another size. It stays, and this one isn't sent. To replace it, right-click this one and choose Send Again: "
                          "the one there then goes to %1.").arg(trashName());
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
            m_bar->setValue(m_passed == 0 || m_goal <= 0 ? pr.percent : int(qMin<qint64>(100, m_moved * 100 / m_goal)));
            saySpeed(m_moved, core::rsync::speedOf(pr.speed), core::rsync::secondsOf(pr.timeLeft));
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
        if (statusOf(i) == kSending) setStatus(i, kSent);
        if (pathOf(i) == relative) setStatus(i, kSending);
    }
}

void TransferPage::startSftp()
{
    const core::SshProfile p = *server();
    const QString folder = target();
    const QString from = source();
    const bool remove = m_takesOut;
    QStringList files;
    QList<int> rows;                                           // their rows in the list
    QSet<int> again;                                           // written once more, whatever is there
    for (int i = 0; i < m_fileModel->rowCount(); ++i) {
        if (isHalf(statusOf(i))) continue;
        if (m_again.contains(pathOf(i))) again.insert(int(files.size()));
        files << pathOf(i);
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
            done(false, *stop ? QStringLiteral("Stopped.") : error, false);
            return;
        }
        m_clock.start();                                       // (the questions of signing in aren't sending)
        const qint64 total = m_goal;
        m_current->setText(QStringLiteral("Looking at what is there already…"));
        m_conn->run<Copied>([self, files, rows, again, from, folder, remove, stop, total, place](core::SshSession& s) {
            Copied out;
            const auto freeNow = [&s, folder] { return core::remote::freeSpace(s, folder); };   // -1: not known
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
                        const qint64 done = before + d, sofar = moved + own;
                        const double speed = sofar / qMax(0.001, clock.elapsed() / 1000.0);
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
                    self->setStatus(row, stopped ? kStopped : !ok ? kFailed : taken ? kTaken : sent ? kThere : kSent, taken && ok ? self->takenTip() : ok || stopped ? QString() : err);
                }, Qt::QueuedConnection);
                if (!ok && !stopped) out.errors << QStringLiteral("%1: %2").arg(rel, err);
                if (!out.halt.isEmpty()) break;
            }
            return out;
        }, [this, self, stop](const Copied& c) {
            if (!self) return;
            m_conn->close();
            m_replaced = c.replaced;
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

void TransferPage::done(bool ok, const QString& message, bool dryRun)
{
    if (dryRun && ok && m_told.isEmpty() && m_fileModel->rowCount() > m_halves.size())
        return done(false, QStringLiteral("rsync said nothing about the files, so what is there already isn't known. Start Transfer looks at each one before it is sent."), true);
    m_running = false;
    if (dryRun) {
        const QSet<QString> would(m_wouldSend.cbegin(), m_wouldSend.cend());
        int n = 0, unknown = 0;
        const qsizetype all = m_fileModel->rowCount() - m_halves.size();
        for (int i = 0; i < m_fileModel->rowCount(); ++i) {
            if (isHalf(statusOf(i))) continue;
            const bool sends = would.contains(pathOf(i));
            const bool taken = ok && !sends && m_taken.contains(pathOf(i));
            const bool known = ok && m_told.contains(pathOf(i));
            unknown += ok && !known;
            setStatus(i, !known ? kWaiting : sends ? QStringLiteral("Would Send") : taken ? kTaken : kThere, taken ? takenTip() : QString());
            n += sends;
        }
        const qsizetype names = m_taken.size();
        m_current->setText(!ok ? QStringLiteral("Preview failed.") : n == 0 ? (names > 0 ? QStringLiteral("Preview: nothing would be sent.") : unknown > 0 ? QStringLiteral("Preview: nothing new was found.") : QStringLiteral("Preview: everything is there already."))
                           : n + names + unknown == all ? QStringLiteral("Preview: %1 would be sent.").arg(files(n))
                                                          : QStringLiteral("Preview: %1 would be sent; the rest is already there.").arg(files(n)));
        if (unknown > 0) m_current->setText(m_current->text() + (unknown == 1 ? QStringLiteral(" rsync said nothing about 1 file.") : QStringLiteral(" rsync said nothing about %1 files.").arg(core::fmt::count(unknown))));
        if (ok && names > 0) m_current->setText(m_current->text() + QLatin1Char(' ') + namesTaken(int(names), true));
        m_bar->setValue(0);
        if (ok) log(m_current->text());
        else if (message == QLatin1String("Stopped.")) log(QStringLiteral("The preview was stopped."));
        else fail(QStringLiteral("The preview didn't work. %1").arg(message));
        if (!ok) markKnown(true);
    } else {
        const bool stopped = message == QLatin1String("Stopped.");
        const QSet<QString> named(m_named.cbegin(), m_named.cend());
        const QDir from(m_runFrom), to(m_runTo);
        int sent = 0, there = 0, failed = 0, taken = 0;
        for (int i = 0; i < m_fileModel->rowCount(); ++i) {
            const QString st = statusOf(i), rel = pathOf(i);
            if (ok && (st == kSending || st == kWaiting)) {
                if (!m_rsyncNow || named.contains(rel)) setStatus(i, kSent);
                else if (m_taken.contains(rel)) setStatus(i, kTaken, takenTip());
                else if (m_unseen.contains(rel)) setStatus(i, kWaiting, QStringLiteral("Something may have its name there. The next run looks again."));
                else setStatus(i, kThere);
            } else if (st == kSending) {
                setStatus(i, stopped ? kStopped : kFailed, stopped ? QString() : message);
            } else if (!ok && m_rsyncNow && st == kSent) {
                // rsync only names the file it begins with. After an error or a stop, a file has arrived for sure when rsync
                // took it out of the folder here, or when it is seen in the folder it went to.
                const bool sure = (m_takesOut && !QFileInfo::exists(from.filePath(rel))) ||
                                  (!m_toServer->isChecked() && QFileInfo(to.filePath(rel)).size() == m_fileModel->item(i, 1)->data(kSortRole).toLongLong());
                if (!sure) setStatus(i, kWaiting, QStringLiteral("The next run looks whether it has arrived."));
            }
            const QString now = statusOf(i);
            sent += now == kSent;
            there += now == kThere;
            failed += now == kFailed;
            taken += now == kTaken;
        }
        const int all = m_fileModel->rowCount() - int(m_halves.size());
        const core::jobs::Job* job = Jobs::it()->book().find(jobId());
        const QString what = job ? job->title : QString(), where = job && !job->server.isEmpty() ? QStringLiteral("Uploaded to %1").arg(job->server) : QStringLiteral("Copied to %1").arg(QDir::toNativeSeparators(target()));
        keepSent(m_runFrom);
        read(true);                                            // without what was taken out, with what came meanwhile
        if (!ok) markKnown(true);                              // (what an earlier run sent is still sent)
        QString said, brief;                                   // brief: for the Progress card, when the message explains more
        if (ok) {
            m_bar->setValue(100);
            const QString already = there == 1 ? QStringLiteral("1 was there already") : QStringLiteral("%1 were there already").arg(core::fmt::count(there));
            said = taken > 0 ? (sent > 0 ? QStringLiteral("Done: %1 sent").arg(files(sent)) + (there > 0 ? QStringLiteral(", ") + already : QString()) + QLatin1Char('.') : QStringLiteral("Nothing was sent."))
                   : !m_unseen.isEmpty() ? (sent > 0 ? QStringLiteral("Done: %1 sent. The others couldn't be looked at.").arg(files(sent)) : QStringLiteral("Nothing was sent, and what is there couldn't be looked at."))
                   : sent == 0 ? QStringLiteral("Everything was there already.")
                   : there == 0 ? QStringLiteral("Done: everything has arrived.")
                                : QStringLiteral("Done: %1 sent, %2 there already.").arg(files(sent), there == 1 ? QStringLiteral("1 was") : QStringLiteral("%1 were").arg(core::fmt::count(there)));
            if (taken > 0) {
                brief = said + QLatin1Char(' ') + (taken == 1 ? QStringLiteral("The name of 1 is taken there.") : QStringLiteral("The names of %1 are taken there.").arg(core::fmt::count(taken)));
                said += QLatin1Char(' ') + namesTaken(taken);
            }
            if (m_takesOut && taken == 0 && m_unseen.isEmpty())
                said = m_fileModel->rowCount() == 0 ? QStringLiteral("Done: everything has arrived and was taken out of the folder.")
                     : m_kept > 0 ? QStringLiteral("Done: everything has arrived. %1 stayed in the folder: the server had a file of that name and size already.").arg(files(m_kept))
                                  : QStringLiteral("Done. The files still listed weren't taken out of the folder.");
            if (m_replaced > 0) said += (m_replaced == 1 ? QStringLiteral(" The one it replaced is in %1.") : QStringLiteral(" The ones they replaced are in %1.")).arg(trashName());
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
        const QString id = jobId();
        if (stopped) Jobs::it()->drop(id);
        else if (ok && taken > 0) Jobs::it()->failed(id, said, sent + there == 0 ? QStringLiteral("%1 wasn't sent").arg(what) : QStringLiteral("%1 wasn't sent completely").arg(what));
        else if (ok) Jobs::it()->done(id, sent == 0 ? QStringLiteral("Everything was there already") : what.endsWith(files(sent)) ? QStringLiteral("%1, %2").arg(where, core::fmt::size(m_moved)) : QStringLiteral("%1, %2, %3").arg(where, files(sent), core::fmt::size(m_moved)), QStringLiteral("%1 has arrived").arg(what));
        else Jobs::it()->failed(id, (m_toServer->isChecked() ? QStringLiteral("Upload: %1") : QStringLiteral("Copy: %1")).arg(said), all == 1 || failed == all || sent + there == 0 ? QStringLiteral("%1 wasn't sent").arg(what) : QStringLiteral("%1 wasn't sent completely").arg(what));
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
    updateButtons();
    emit badgeChanged();
    emit finished(ok);
}

QList<Page::Doing> TransferPage::doing() const
{
    if (!m_running || m_dryRun) return m_sync->doing();
    return QList<Doing>{{QStringLiteral("Transfer"), m_sending.isEmpty() ? QStringLiteral("Starting") : m_sending.section(QLatin1Char('/'), -1), m_bar->value() / 100.0, m_speed}} + m_sync->doing();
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
