#include "BackupPage.h"

#include "CardSnap.h"
#include "Asks.h"
#include "BackupDialogs.h"
#include "BackupParts.h"
#include "BackupSample.h"
#include "DashParts.h"
#include "Dashboard.h"
#include "Fields.h"
#include "FileDialogs.h"
#include "FileIcons.h"
#include "FilesChrome.h"
#include "JellyfinClient.h"
#include "Jobs.h"
#include "ListTable.h"
#include "MenuHelp.h"
#include "Net.h"
#include "Notice.h"
#include "PageTable.h"
#include "RepeatDialog.h"
#include "PathCombo.h"
#include "PathField.h"
#include "ReadOnly.h"
#include "ServerDialog.h"
#include "SshConnection.h"
#include "TextWindow.h"
#include "Themes.h"
#include "WrapRow.h"
#include "core/Format.h"
#include "core/SealedBox.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QThreadPool>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

using namespace core::backup;
namespace fmt = core::fmt;

namespace {

// The drive, or the shared folder, that a folder is on; empty: it isn't there.
QString driveOf(const QString& folder)
{
    const QString f = QDir::fromNativeSeparators(folder);
    const QString root = f.startsWith(QLatin1String("//")) ? f.section(QLatin1Char('/'), 0, 3) : f.section(QLatin1Char('/'), 0, 0) + QLatin1Char('/');
    return QFileInfo(root).isDir() ? root : QString();
}

QString q(const char* s) { return QString::fromUtf8(s); }

constexpr int kColumns = 240, kNarrow = 640;
constexpr int kMade = 0, kFiles = 1, kSize = 2, kAgainst = 3, kHow = 4;   // the list of backups

void showFolder(const QString& folder) { QDesktopServices::openUrl(QUrl::fromLocalFile(folder)); }

QString nameOf(const File& f) { return f.name.isEmpty() ? f.path : f.name; }

}  // namespace

BackupPage::BackupPage(Settings& s, QWidget* parent) : Page(parent), m_s(s), m_runner(new BackupRunner(s, this))
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* body = new QWidget;
    auto* b = new QVBoxLayout(body);
    gaps::page(b);
    v->addWidget(body, 1);
    m_notice = new Notice;
    b->addWidget(m_notice, 1);
    makeBoard();
    b->addWidget(m_board, 1);

    m_bottomBar = new QFrame;
    m_bottomBar->setObjectName(q("bottomBar"));
    auto* bb = new QHBoxLayout(m_bottomBar);
    bb->setContentsMargins(14, 10, 14, 10);
    bb->setSpacing(10);
    m_bottom = new ElideLabel;
    m_bottom->setObjectName(q("muted"));
    m_restore = new QPushButton(q("Restore…"));
    m_restore->setToolTip(q("Shows every file that would change on the server, each with a tick. Nothing is written before that."));
    m_now = new QPushButton(q("Back Up Now"));
    m_now->setObjectName(q("primary"));
    bb->addWidget(m_bottom, 1);
    bb->addWidget(m_restore);
    bb->addWidget(m_now);
    v->addWidget(m_bottomBar);
    connect(m_restore, &QPushButton::clicked, this, [this] { restoreFrom(m_id, picked()); });
    connect(m_now, &QPushButton::clicked, this, [this] {
        untell();
        m_runner->work() == BackupRunner::Work::BackingUp ? m_runner->stop() : m_runner->backUp();
    });
    makeMenu();

    connect(m_runner, &BackupRunner::stateChanged, this, [this] {
        showAll();
        emit statusChanged();
        if (!m_adding || m_runner->isConnecting()) return;
        m_adding = false;
        if (m_runner->isOpen()) addFiles();
        else if (!m_runner->problem().isEmpty()) fail(m_runner->problem());
    });
    connect(m_runner, &BackupRunner::listChanged, this, [this] {
        fillBackups();
        showAgainst();
        showBottom();
        emit statusChanged();
    });
    connect(m_runner, &BackupRunner::nowChanged, this, &BackupPage::showAgainst);
    connect(m_runner, &BackupRunner::told, this, [this](const QString& text, const QString& tone, const QString& details) {
        if (tone == q("err")) return fail(text);
        if (details.isEmpty()) return tell(text, tone);
        tell(text, tone, q("Details"), [this, details] { showDetails(q("Not in the Backup"), details); });
    });
    connect(m_runner, &BackupRunner::serverEdited, this, &BackupPage::serverEdited);
    connect(&ReadOnly::all(), &ReadOnly::changed, this, &BackupPage::showBottom);
    m_day.setInterval(60 * 1000);
    connect(&m_day, &QTimer::timeout, this, [this] {
        showWhen();
        emit statusChanged();
    });
    m_day.start();
    serversChanged();
    m_runner->listAgain();
}

// ---------------------------------------------------------------------------------------------------------------
// The cards

void BackupPage::makeBoard()
{
    m_board = new Dashboard(m_s, q("backup"));
    m_board->setProperty("thin", true);
    m_board->grid()->setFine(kColumns, kNarrow);
    m_board->grid()->setRowHeights(7.5 - DashGrid::kGap, 26 - DashGrid::kGap, 8);
    connect(m_board, &Dashboard::changed, this, [this] { m_runner->changed(); });
    m_inHead = new backupparts::HeadText;
    m_againstHead = new backupparts::HeadText;

    m_backups = pagetable::table(this, {q("Made"), q("Files"), q("Size"), q("Against the One Before"), q("How")}, &m_backupRows);
    m_backups->setObjectName(q("backups"));
    m_backups->setAccessibleName(q("Backups"));
    m_backups->setItemDelegate(new backupparts::ToneCell(m_backups));
    m_backups->verticalHeader()->setDefaultSectionSize(30);
    m_backups->setMinimumHeight(70);
    for (const int c : {kFiles, kSize}) m_backupRows->setHeaderData(c, Qt::Horizontal, int(Qt::AlignRight | Qt::AlignVCenter), Qt::TextAlignmentRole);
    ListColumns c;
    c.key = q("backup_list");
    c.widths = {300, 60, 80, 190, 110};
    c.fill = kMade;
    c.fillMin = 250;
    c.sortColumn = kMade;
    c.sortOrder = Qt::DescendingOrder;
    c.goFirst = {kFiles, kHow, kSize, kAgainst};
    m_backups->setColumns(c, &m_s.listStates[c.key], &m_s.tablesKeepWidths);
    m_noBackups = new pagetable::EmptyText(m_backups);

    m_changes = pagetable::table(this, {QString(), q("File"), q("State")}, &m_changeRows);
    m_changes->setObjectName(q("backupChanges"));
    m_changes->setAccessibleName(q("Changed Files"));
    m_changes->setItemDelegate(new backupparts::ToneCell(m_changes));
    m_changes->verticalHeader()->setDefaultSectionSize(29);
    m_changes->setMinimumHeight(70);
    ListColumns d;
    d.key = q("backup_changes");
    d.widths = {34, 170, 100};
    d.fill = 1;
    d.fillMin = 140;
    d.minWidth = 32;
    d.sortColumn = -1;                                            // the changed ones first, until a heading is clicked
    d.goFirst = {2};
    d.longest = {{2, backupparts::wordOf(State::Gone)}};
    m_changes->setColumns(d, &m_s.listStates[d.key], &m_s.tablesKeepWidths);

    for (ListTable* t : {m_backups, m_changes}) {
        connect(t, &ListTable::columnsChanged, this, [this] { m_runner->changed(); });
        t->installEventFilter(this);
        t->viewport()->installEventFilter(this);
        t->setContextMenuPolicy(Qt::CustomContextMenu);
        t->setTabKeyNavigation(false);
    }

    m_board->add({.id = q("in"), .name = q("What Goes In"), .usual = QRect(0, 0, 82, 51), .least = QSize(54, 24), .fill = [this](QVBoxLayout* b) { makeIn(b); },
                  .tip = q("What is copied from the server, and what is left out of it."), .folds = true, .beside = [this] { return m_inHead; }});
    m_board->add({.id = q("backups"), .name = q("Backups"), .usual = QRect(82, 0, 158, 32), .least = QSize(70, 18), .fill = [this](QVBoxLayout* b) { b->addWidget(m_backups); },
                  .tip = q("Every backup in the folder on this PC."), .folds = true});
    m_board->add({.id = q("when"), .name = q("Where and When"), .usual = QRect(0, 51, 82, 45), .least = QSize(54, 24), .fill = [this](QVBoxLayout* b) { makeWhen(b); },
                  .tip = q("The server, the folder for the backups, and when they are made."), .folds = true});
    m_board->add({.id = q("against"), .name = q("Against Now"), .usual = QRect(82, 32, 158, 64), .least = QSize(70, 26), .fill = [this](QVBoxLayout* b) { makeAgainst(b); },
                  .tip = q("What changed on the server since the chosen backup, line by line."), .folds = true, .beside = [this] { return m_againstHead; }});
    m_board->start();
    for (const QString& id : {q("in"), q("when"), q("against")})  // taken away: its parts are needed all the same
        if (!m_board->grid()->card(id)) {
            m_board->grid()->setShown(id, true);
            m_board->grid()->setShown(id, false);
        }

    connect(m_backups->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        if (m_filling) return;
        const QStringList ids = pagetable::selectedIds(m_backups);
        const QString now = m_backups->currentIndex().siblingAtColumn(0).data(pagetable::kIdRole).toString();
        if (!ids.isEmpty()) m_id = ids.contains(now) ? now : ids.first();
        m_chosen = !m_runner->backups().isEmpty() && m_id != m_runner->backups().first().id();
        m_byHand = false;
        m_runner->lookIfOlder(10);                                // (compared with the server as it is now)
        showAgainst();
        showBottom();
    });
    connect(m_backups, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        const QModelIndex i = m_backups->indexAt(at);
        if (!i.isValid()) return;
        const QString id = i.siblingAtColumn(0).data(pagetable::kIdRole).toString();
        const QStringList ids = chosenOnes();
        const bool one = ids.size() == 1;
        const QString single = q("Only one at a time.");
        const Backup* b = m_runner->backup(id);
        if (!b) return;
        auto* m = new PopMenu(this);
        m->setAttribute(Qt::WA_DeleteOnClose);
        menus::setAvailable(m->add(q("folder"), q("Show in Folder"), [folder = b->folder] { showFolder(folder); }), one, single);
        menus::setAvailable(m->add(q("space"), q("Compare with Now"), [this, id] {
            choose(id);
            if (!m_runner->isOpen()) m_runner->connectNow(false);
            else m_runner->lookAgain();
        }), one && !m_runner->isReading() && !m_runner->isConnecting(), one ? q("The server is being read.") : single);
        const QString no = whyNoRestore();
        menus::setAvailable(m->add(q("restore"), q("Restore…"), [this, id] { restoreFrom(id, id == m_id ? picked() : QStringList{}); }), one && no.isEmpty(), one ? no : single);
        menus::setAvailable(m->add(q("check"), q("Check It"), [this, id] { checkIt(id); }), one, single);
        const bool locked = std::any_of(b->manifest.files.cbegin(), b->manifest.files.cend(), [](const File& f) { return f.part == kLocked; });
        menus::setAvailable(m->add(q("lock"), q("Save Passwords and Keys…"), [this, id] { saveKeys(id); }), one && locked, one ? q("They aren't in this backup.") : single);
        m->addSeparator();
        m->add(q("trash"), q("Move to Recycle Bin…"), [this, ids] { remove(ids); }, QKeySequence::Delete);
        m->popup(m_backups->viewport()->mapToGlobal(at));
    });
    connect(m_backups, &QAbstractItemView::doubleClicked, this, [this](const QModelIndex& i) {
        if (const Backup* b = m_runner->backup(i.siblingAtColumn(0).data(pagetable::kIdRole).toString())) showFolder(b->folder);
    });

    connect(m_changes->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        if (m_filling) return;
        m_byHand = !m_changes->selectionModel()->selectedRows().isEmpty();
        showLines();
        showBottom();
    });
    connect(m_changes, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        if (!m_changes->indexAt(at).isValid()) return;
        const QStringList paths = pagetable::selectedIds(m_changes);
        auto* m = new PopMenu(this);
        m->setAttribute(Qt::WA_DeleteOnClose);
        const QString no = whyNoRestore();
        const bool any = std::any_of(m_against.files.cbegin(), m_against.files.cend(), [&](const Pair& p) { return paths.contains(p.file().path) && !p.then.path.isEmpty() && p.then.canGoBack(); });
        menus::setAvailable(m->add(q("restore"), q("Restore…"), [this, paths] { restoreFrom(m_id, paths); }), no.isEmpty() && any, no.isEmpty() ? q("It isn't in this backup.") : no);
        m->add(q("link"), paths.size() == 1 ? q("Copy Path") : q("Copy Paths"), [paths] { QApplication::clipboard()->setText(paths.join(QLatin1Char('\n'))); });
        m->popup(m_changes->viewport()->mapToGlobal(at));
    });
    connect(m_changes, &QAbstractItemView::doubleClicked, this, [this] { if (whyNoRestore().isEmpty()) restoreFrom(m_id, picked()); });
}

void BackupPage::makeIn(QVBoxLayout* b)
{
    auto* rows = new QWidget;
    auto* v = new QVBoxLayout(rows);
    v->setContentsMargins(0, 0, 4, 0);
    v->setSpacing(4);
    for (const QString& key : allParts()) {
        auto* r = new backupparts::PartRow(partName(key));
        r->setObjectName(q("part_") + key);
        m_parts.insert(key, r);
        v->addWidget(r);
        connect(r, &QCheckBox::clicked, this, [this, key](bool on) { m_runner->setOn(key, on); });
    }
    v->addStretch(1);
    b->addWidget(dash::scrolled(rows), 1);
    m_add = new QPushButton(q("Add Files…"));
    m_password = new QPushButton(q("Set Backup Password…"));
    auto* row = new WrapRow(8);
    row->addWidget(m_add);
    row->addWidget(m_password);
    b->addSpacing(6);
    b->addLayout(row);
    connect(m_add, &QPushButton::clicked, this, &BackupPage::addFiles);
    connect(m_password, &QPushButton::clicked, this, &BackupPage::setPassword);
}

void BackupPage::makeWhen(QVBoxLayout* b)
{
    auto* in = new QWidget;
    auto* v = new QVBoxLayout(in);
    v->setContentsMargins(0, 0, 4, 0);
    v->setSpacing(10);
    auto* f = new QFormLayout;
    f->setContentsMargins(0, 0, 0, 0);
    f->setHorizontalSpacing(16);
    f->setVerticalSpacing(9);
    f->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    f->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_server = new PathCombo(10);
    m_server->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_server->setAccessibleName(q("Server"));
    m_folder = new PathField(this);
    m_folder->setAccessibleName(q("Folder"));
    m_folder->setPlaceholderText(q("No folder yet"));
    m_folder->setToolTip(q("A folder on this PC. Each backup is a folder of its own in it."));
    m_choose = new QPushButton(q("Choose…"));
    auto* folder = new QHBoxLayout;
    folder->setSpacing(8);
    folder->addWidget(m_folder, 1);
    folder->addWidget(m_choose);
    m_when = new QComboBox;
    m_keep = new QComboBox;
    m_tell = new QComboBox;
    const QList<QPair<QComboBox*, QString>> boxes{{m_when, q("When")}, {m_keep, q("Keep")}, {m_tell, q("Tell")}};
    for (const auto& [box, name] : boxes) {
        box->setAccessibleName(name);
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(10);
    }
    m_when->setToolTip(q("Packrat makes them while it runs, also from its icon beside the clock. One that was missed is made at the next start."));
    m_keep->setToolTip(q("How many of those that were made automatically stay, of this server."));
    m_tell->setToolTip(q("When a message in the corner of the screen says how a backup went."));
    f->addRow(q("Server"), m_server);
    f->addRow(q("Folder"), folder);
    f->addRow(q("When"), m_when);
    f->addRow(q("Keep"), m_keep);
    f->addRow(q("Tell"), m_tell);
    v->addLayout(f);
    m_note = new QLabel;
    m_next = new QLabel;
    for (QLabel* l : {m_next, m_note}) {
        l->setObjectName(q("muted"));
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
    }
    v->addSpacing(2);
    v->addWidget(m_note);
    v->addWidget(m_next);
    v->addStretch(1);
    b->addWidget(dash::scrolled(in), 1);

    connect(m_server, &QComboBox::activated, this, [this] {
        m_id.clear();
        m_runner->chooseServer(m_server->currentData().toString());
        showAll();
    });
    connect(m_choose, &QPushButton::clicked, this, &BackupPage::chooseFolder);
    connect(m_folder, &QLineEdit::editingFinished, this, [this] {
        const QString t = m_folder->text().trimmed(), was = QDir::toNativeSeparators(m_runner->folder());
        if (t == was) return;
        const auto before = [this, was] {                         // (showWhen() leaves a field alone that is being typed in)
            m_folder->setText(was);
            showWhen();
        };
        if (!t.isEmpty() && !QDir::isAbsolutePath(QDir::fromNativeSeparators(t))) {
            before();
            return fail(q("A folder on this PC starts with its drive, as in C:\\Backups."));
        }
        // One that isn't there yet is created, after a question: a slip in the name would make one, too.
        const QString f = QDir::cleanPath(QDir::fromNativeSeparators(t));
        if (!t.isEmpty() && !m_runner->sample() && !QFileInfo(f).isDir() && !driveOf(f).isEmpty()) {
            const QString shown = QDir::toNativeSeparators(f);
            if (QFileInfo::exists(f)) {
                before();
                return fail(q("“%1” is a file, not a folder.").arg(shown));
            }
            if (!asks::sure(this, {q("Create the folder %1?").arg(core::fmt::breakable(shown)), q("It isn't there yet."), q("Create"), false, q("Create Folder")})) return before();
            if (!QDir().mkpath(f)) {
                before();
                static const QRegularExpression never(q("[<>\"|?*]"));
                return fail(q("“%1” couldn't be created.").arg(shown) + (shown.mid(2).contains(never) ? q(" A name can't have any of these signs: < > \" | ? *") : QString()));
            }
        }
        m_id.clear();
        m_runner->setFolder(t);
    });
    m_custom = new CustomWhen(m_when, q("Packrat makes a backup while it's open; one that was missed is made at the next start."));
    connect(m_custom, &CustomWhen::picked, this, [this](const QString& when, const core::Repeat& r) { m_runner->setWhen(whenOf(when, r)); });
    connect(m_keep, &QComboBox::activated, this, [this] {
        m_s.backupKeep = m_keep->currentData().toInt();
        m_runner->changed();
    });
    connect(m_tell, &QComboBox::activated, this, [this] {
        m_s.backupTell = m_tell->currentData().toString();
        m_runner->changed();
    });
}

void BackupPage::makeAgainst(QVBoxLayout* b)
{
    m_againstStack = new QStackedWidget;
    m_both = new QWidget;
    m_bothRow = new QBoxLayout(QBoxLayout::LeftToRight, m_both);
    m_bothRow->setContentsMargins(0, 0, 0, 0);
    m_bothRow->setSpacing(12);
    m_lines = new backupparts::LinesView;
    m_bothRow->addWidget(m_changes, 40);
    m_bothRow->addWidget(m_lines, 60);
    m_againstNotice = new Notice;
    m_againstStack->addWidget(m_both);
    m_againstStack->addWidget(m_againstNotice);
    m_both->installEventFilter(this);
    b->addWidget(m_againstStack, 1);
}

// Beside each other, or in a narrow card one above the other.
void BackupPage::placeAgainst()
{
    const bool narrow = m_both->width() < 480;
    const QBoxLayout::Direction d = narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
    if (m_bothRow->direction() != d) m_bothRow->setDirection(d);
}

void BackupPage::makeMenu()
{
    m_menu = new QMenu(q("Set-Up &Backup"), this);
    m_menu->setToolTipsVisible(true);
    QAction* now = m_menu->addAction(q("&Back Up Now"), this, [this] { m_runner->backUp(); });
    QAction* stop = m_menu->addAction(q("S&top"), this, [this] { m_runner->stop(); });
    m_menu->addSeparator();
    QAction* restore = m_menu->addAction(q("&Restore…"), this, [this] { restoreFrom(m_id, picked()); });
    QAction* check = m_menu->addAction(q("C&heck It"), this, [this] { checkIt(m_id); });
    QAction* show = m_menu->addAction(q("Show in &Folder"), this, [this] { if (const Backup* b = m_runner->backup(m_id)) showFolder(b->folder); });
    QAction* away = m_menu->addAction(q("&Move to Recycle Bin…"), this, [this] { remove(chosenOnes()); });
    m_menu->addSeparator();
    QAction* add = m_menu->addAction(q("&Add Files…"), this, &BackupPage::addFiles);
    QAction* password = m_menu->addAction(q("Set Backup &Password…"), this, &BackupPage::setPassword);
    QAction* forget = m_menu->addAction(q("F&orget Backup Password…"), this, [this] {
        if (asks::sure(this, {.text = q("Forget the backup password?"), .more = q("Passwords and keys don't go into backups any more. Those that are in one already still open only with this password."), .yes = q("Forget It")})) m_runner->setPassword({}, false);
    });
    QAction* choose = m_menu->addAction(q("Choose Fol&der…"), this, &BackupPage::chooseFolder);
    m_menu->addSeparator();
    QAction* look = m_menu->addAction(q("&Look Again"), this, [this] {
        m_runner->listAgain();
        m_runner->lookAgain();
    });
    QAction* cards = m_menu->addAction(q("C&ustomize Cards"), this, [this] { m_board->setCustomizing(!m_board->customizing()); });
    cards->setCheckable(true);
    m_menu->addSeparator();
    QAction* on = m_menu->addAction(q("&Connect"), this, [this] { m_runner->connectNow(false); });
    QAction* off = m_menu->addAction(q("D&isconnect"), this, [this] { m_runner->disconnectNow(); });
    connect(m_menu, &QMenu::aboutToShow, this, [this, now, stop, restore, check, show, away, add, password, forget, choose, look, cards, on, off] {
        const bool idle = m_runner->work() == BackupRunner::Work::None;
        const QString none = !m_runner->server() && !m_runner->sample() ? q("Add a server on the Files page first.") : QString();
        const QString busy = idle ? QString() : m_runner->whyNoBackup(), first = q("Choose a backup in the list first.");
        const QString no = m_runner->whyNoBackup().isEmpty() ? m_runner->whyNoFolder() : m_runner->whyNoBackup(), noRestore = whyNoRestore();
        menus::setAvailable(now, no.isEmpty(), no);
        menus::setAvailable(stop, !idle && !m_runner->stopping(), idle ? q("Nothing is running.") : q("It is being stopped."));
        menus::setAvailable(restore, noRestore.isEmpty(), noRestore);
        const bool has = m_runner->backup(m_id);
        menus::setAvailable(check, has, first);
        menus::setAvailable(show, has, first);
        menus::setAvailable(away, has, first);
        menus::setAvailable(add, none.isEmpty() && idle, none.isEmpty() ? busy : none);
        password->setText(m_runner->password().isEmpty() ? q("Set Backup &Password…") : q("Change Backup &Password…"));
        menus::setAvailable(password, idle, busy);
        menus::setAvailable(forget, idle && !m_runner->password().isEmpty(), idle ? q("There is none.") : busy);
        menus::setAvailable(choose, idle, busy);
        menus::setAvailable(look, idle && m_runner->isOpen(), idle ? q("Connect to the server first.") : busy);
        cards->setChecked(m_board->customizing());
        menus::setAvailable(cards, !m_board->isHidden(), none);
        menus::setAvailable(on, none.isEmpty() && !m_runner->isOpen() && !m_runner->isConnecting(), none.isEmpty() ? q("Already connected.") : none);
        menus::setAvailable(off, m_runner->isOpen() && idle, m_runner->isOpen() ? busy : q("Not connected."));
    });
    menus::releaseOnHide(m_menu);
}

// ---------------------------------------------------------------------------------------------------------------
// What is shown

void BackupPage::setJellyfin(JellyfinClient* c)
{
    m_jelly = c;
    m_runner->setJellyfin(c);
}

void BackupPage::serversChanged()
{
    if (m_runner->sample()) return;
    m_runner->serversChanged();
    showAll();
}

void BackupPage::showAll()
{
    const bool none = !m_runner->server() && !m_runner->sample();
    m_notice->setVisible(none);
    m_board->setVisible(!none);
    m_bottomBar->setVisible(!none);
    if (none) {
        Notice::Server n;
        n.what = q("Server Config Backup copies the files that make a server what it is, its Docker stacks and its settings, to a folder on this PC, and shows what changed since.");
        n.add = [this] { emit serversWanted(); };
        n.guide = [this] { emit guideWanted(q("server")); };
        return m_notice->sayServer(n);
    }
    showIn();
    showWhen();
    showAgainst();
    showBottom();
}

void BackupPage::showIn()
{
    const bool idle = m_runner->work() == BackupRunner::Work::None;
    for (auto it = m_parts.cbegin(); it != m_parts.cend(); ++it) {
        const BackupRunner::Part p = m_runner->part(it.key());
        backupparts::PartRow* r = it.value();
        r->setUnder(p.whyOff.isEmpty() ? p.under : p.whyOff, p.look && p.whyOff.isEmpty());
        r->setChecked(m_runner->isOn(it.key()) && p.whyOff.isEmpty());
        r->setEnabled(p.whyOff.isEmpty() && idle);
        // (The reason stands in its line already; the tip says it whole, where that is cut off.)
        r->setToolTip(!p.whyOff.isEmpty() ? p.whyOff : p.tip);
    }
    m_inHead->setText(m_runner->amount());
    const QString busy = idle ? QString() : m_runner->whyNoBackup();
    menus::setAvailable(m_add, idle, busy);
    if (idle) m_add->setToolTip(q("Other files of the server that belong to its set-up: scripts, config files."));
    m_password->setText(m_runner->password().isEmpty() ? q("Set Backup Password…") : q("Change Backup Password…"));
    menus::setAvailable(m_password, idle, busy);
    if (idle) m_password->setToolTip(q("With one, passwords and keys go in too, in a part that only this password opens."));
    if (const themes::Theme* t = themes::now()) m_add->setIcon(icons::icon(q("plus"), QColor(t->c(idle ? q("text") : q("muted"))), 15));
}

void BackupPage::showWhen()
{
    const QSignalBlocker a(m_server), b(m_when), c(m_keep), d(m_tell), e(m_folder);
    const bool idle = m_runner->work() == BackupRunner::Work::None;
    const QString busy = idle ? QString() : m_runner->whyNoBackup();
    if (!m_runner->sample()) {
        QStringList names;
        for (const core::SshProfile& p : m_s.servers) names << p.name;
        QStringList now;
        for (int i = 0; i < m_server->count(); ++i) now << m_server->itemData(i).toString();
        if (names != now) {
            m_server->clear();
            for (const QString& n : std::as_const(names)) m_server->addItem(n, n);
            ReadOnly::mark(m_server);
        }
        if (const core::SshProfile* p = m_runner->server()) m_server->setCurrentIndex(m_server->findData(p->name));
        if (!m_folder->hasFocus()) m_folder->setText(QDir::toNativeSeparators(m_runner->folder()));
    }
    for (QWidget* w : QList<QWidget*>{m_server, m_folder, m_choose}) menus::setAvailable(w, idle, busy);

    const When when = m_runner->when();
    QList<When> usual{When{-1, QTime(4, 0)}, When{0, QTime(4, 0)}, When{7, QTime(4, 0)}};
    if (!when.byHand() && !when.isCustom() && !usual.contains(when)) usual << when;
    m_when->clear();
    for (const When& w : std::as_const(usual)) m_when->addItem(textOf(w), keyOf(w));
    m_custom->show(when.byHand() ? keyOf(usual.first()) : keyOf(when), m_s.backupRepeat);

    QList<int> keeps{4, 8, 12, 26, 52};
    if (m_s.backupKeep > 0 && !keeps.contains(m_s.backupKeep)) {
        keeps << m_s.backupKeep;
        std::sort(keeps.begin(), keeps.end());
    }
    m_keep->clear();
    for (const int n : std::as_const(keeps)) m_keep->addItem(q("The Newest %1").arg(n), n);
    m_keep->addItem(q("All of Them"), 0);
    m_keep->setCurrentIndex(qMax(0, m_keep->findData(m_s.backupKeep)));
    m_tell->clear();
    m_tell->addItem(q("Only When It Fails"), q("failed"));
    m_tell->addItem(q("Every Time"), q("always"));
    m_tell->addItem(q("Never"), q("never"));
    m_tell->setCurrentIndex(qMax(0, m_tell->findData(m_s.backupTell)));

    m_note->setText(m_s.backupKeep > 0 ? q("Older ones go to the Recycle Bin. Backups made with Back Up Now stay until you remove them.") : q("No backup is removed automatically."));
    QString next, tone;
    const QDateTime now = m_runner->now();
    if (!m_runner->sample() && !m_runner->folder().isEmpty() && !QFileInfo(m_runner->folder()).isDir()) {
        next = driveOf(m_runner->folder()).isEmpty() ? q("This folder isn't there now, and neither is its drive. Connect that first.") : q("This folder isn't there now. Choose another one.");
        tone = q("warn");
    } else if (!m_runner->sample() && !when.byHand() && m_runner->folder().isEmpty()) {
        next = q("None is made before a folder is chosen.");
        tone = q("warn");
    } else if (!m_runner->whyOlderStay().isEmpty()) {
        next = q("Older ones stay where they are. %1").arg(m_runner->whyOlderStay());
        tone = q("warn");
    } else if (!when.byHand() && !m_runner->sample()) {
        const QDateTime then = nextAfter(when, now);
        next = then.isValid() ? q("The next one: %1.").arg(momentText(then, now)) : q("This schedule is over. Choose another one for more backups.");
        if (!then.isValid()) tone = q("warn");
    }
    fields::say(m_next, next, tone);
    m_next->setVisible(!next.isEmpty());
}

void BackupPage::showBottom()
{
    const bool backing = m_runner->work() == BackupRunner::Work::BackingUp, restoring = m_runner->work() == BackupRunner::Work::Restoring;
    m_bottom->setText(m_runner->stopping() ? q("Stopping…")
                      : backing            ? q("Backing up. %1…").arg(m_runner->doing())
                      : restoring          ? q("Restoring. %1…").arg(m_runner->doing())
                      : m_planning         ? q("Looking at how the server is now…")
                                           : q("A backup only reads from the server. Films and music aren't in it."));
    m_now->setText(backing ? q("Stop") : q("Back Up Now"));
    const QString no = backing ? (m_runner->stopping() ? q("It is being stopped.") : QString()) : m_runner->whyNoBackup().isEmpty() ? m_runner->whyNoFolder() : m_runner->whyNoBackup();
    menus::setAvailable(m_now, no.isEmpty(), no);
    if (no.isEmpty()) m_now->setToolTip(backing ? q("Nothing of it is kept. The backups made before stay.") : QString());
    const QString noRestore = whyNoRestore();
    menus::setAvailable(m_restore, noRestore.isEmpty(), noRestore);
}

void BackupPage::fillBackups()
{
    m_filling = true;
    const QList<Backup>& all = m_runner->backups();
    QList<QList<QStandardItem*>> rows;
    const QDateTime now = m_runner->now();
    for (int i = 0; i < all.size(); ++i) {
        const Backup& b = all.at(i);
        auto* made = pagetable::cell(momentText(b.manifest.made, now), b.manifest.made);
        made->setData(b.id(), pagetable::kIdRole);
        auto* files = pagetable::cell(fmt::count(b.manifest.files.size()), qint64(b.manifest.files.size()));
        auto* size = pagetable::cell(fmt::size(b.manifest.size()), b.manifest.size());
        for (QStandardItem* n : {files, size}) n->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        // The one before: of the same server, and of whole backups only.
        QString against = q("The first one");
        for (int k = i + 1; k < all.size(); ++k)
            if (all.at(k).manifest.server == b.manifest.server) {
                against = compare(all.at(k).manifest, b.manifest).shortText();
                break;
            }
        QString tone = q("muted"), tip = QDir::toNativeSeparators(b.folder);
        if (!b.good) {
            against = q("Files are missing");
            tone = q("err");
            tip += q("\nSome of its files are gone, or aren't as big as they were. Check It says which.");
        } else if (!b.manifest.missed.isEmpty()) {
            QStringList l;
            for (const Missed& m : b.manifest.missed) l << q("%1: %2").arg(m.path.isEmpty() ? m.name : m.path, m.why);
            tip += q("\nNot in it:\n") + l.join(QLatin1Char('\n'));
        }
        auto* what = pagetable::cell(against);
        what->setData(tone, pagetable::kToneRole);
        auto* how = pagetable::cell(howText(b.manifest.how));
        how->setData(q("muted"), pagetable::kToneRole);
        QList<QStandardItem*> row{made, files, size, what, how};
        for (QStandardItem* it : std::as_const(row)) it->setToolTip(tip);
        rows << row;
    }
    pagetable::refill(m_backups, m_backupRows, rows);
    // The newest one is looked at until another one is chosen.
    if (!m_chosen || !m_runner->backup(m_id)) {
        const QString newest = all.isEmpty() ? QString() : all.first().id();
        if (newest != m_id) m_byHand = false;
        m_id = newest;
        m_chosen = false;
        pagetable::selectId(m_backups, m_id);
    } else if (pagetable::selectedIds(m_backups).isEmpty()) {
        pagetable::selectId(m_backups, m_id);
    }
    m_noBackups->show(!m_runner->listed() ? q("Looking into the folder…")
                      : m_runner->folder().isEmpty() ? q("No Backup Yet\nChoose a folder under Where and When, then click Back Up Now.")
                                                     : q("No Backup Yet\nBack Up Now makes the first one."), all.isEmpty());
    m_filling = false;
}

void BackupPage::showAgainst()
{
    const Backup* b = m_runner->backup(m_id);
    const QDateTime now = m_runner->now();
    m_board->grid()->setTitle(q("against"), b ? q("%1 Against Now").arg(dayText(b->manifest.made, now)) : q("Against Now"));
    const auto& snap = m_runner->snapshot();
    if (b && snap) {
        m_against = compare(b->manifest, snap->manifest);
        m_againstHead->setText(m_against.text());
        m_againstHead->setToolTip(q("The server as it was at %1. It is looked at again when a backup is chosen or this page is opened.").arg(QLocale(QLocale::English).toString(snap->manifest.made.time(), q("h:mm AP"))));
    } else {
        m_against = {};
        m_againstHead->setText({});
    }
    const auto notice = [this](const QString& title, const QString& text, const QList<Notice::Button>& buttons = {}, bool bad = false) {
        m_againstNotice->say(title, text, buttons, bad);
        m_againstStack->setCurrentWidget(m_againstNotice);
    };
    if (!b && (snap || m_runner->isReading() || m_runner->isOpen())) return notice(q("Nothing to Compare Yet"), q("Once there is a backup, this shows which files changed on the server since, line by line."));
    if (!snap) {
        if (m_runner->isReading()) return notice(q("Looking at the Server…"), q("Its files are compared with those of the backup. It only reads."));
        if (m_runner->isOpen()) return notice(q("The Server Couldn't Be Read"), m_runner->whyNoSnapshot(), {{q("Look Again"), [this] { m_runner->lookAgain(); }}}, true);
        Notice::Server n;
        n.server = m_runner->server();
        n.connecting = m_runner->isConnecting();
        n.firstTime = m_runner->isFirstTime();
        n.asksSecret = m_runner->asksSecret();
        n.error = m_runner->problem();
        n.what = b ? q("Connected, this shows what changed on the server since the backup, line by line.") : q("Connected, its files can be backed up, and each backup compared with the server line by line.");
        n.connectNow = [this] { m_runner->connectNow(false); };
        n.edit = [this] { if (const core::SshProfile* p = m_runner->server()) emit serverEditWanted(p->name); };
        n.guide = [this] { emit guideWanted(q("server")); };
        m_againstNotice->sayServer(n);
        m_againstStack->setCurrentWidget(m_againstNotice);
        return;
    }
    if (m_against.nothing()) return notice(q("Nothing Changed"), m_against.same ? q("%1 of the server %2 as in this backup.").arg(fmt::countOf(m_against.same, q("file"), q("files")), m_against.same == 1 ? q("is") : q("are"))
                                                                                : q("This backup has no files of the server that could be compared."));
    m_filling = true;
    QList<QList<QStandardItem*>> rows;
    int n = 0;
    for (const Pair& p : std::as_const(m_against.files)) {
        if (p.state == State::Same) continue;
        const QString tone = backupparts::toneOf(p.state);
        auto* icon = pagetable::cell({}, n++);                    // (the changed ones first)
        icon->setData(p.file().path, pagetable::kIdRole);
        icon->setData(backupparts::iconOf(p.state), pagetable::kStateRole);
        icon->setData(tone, pagetable::kToneRole);
        auto* state = pagetable::cell(backupparts::wordOf(p.state));
        state->setData(tone, pagetable::kToneRole);
        QList<QStandardItem*> row{icon, pagetable::cell(nameOf(p.file())), state};
        for (QStandardItem* it : std::as_const(row)) it->setToolTip(p.why.isEmpty() ? p.file().path : p.file().path + QLatin1Char('\n') + p.why);
        rows << row;
    }
    m_changeRows->setRowCount(0);                                 // (what a row looks like is in more roles than refill() compares)
    pagetable::refill(m_changes, m_changeRows, rows);
    m_filling = false;
    m_againstStack->setCurrentWidget(m_both);
    placeAgainst();
    if (pagetable::selectedIds(m_changes).isEmpty()) {
        m_filling = true;
        m_changes->selectRow(0);
        m_filling = false;
        m_byHand = false;
    }
    showLines();
}

const Pair* BackupPage::pair() const
{
    const QStringList ids = pagetable::selectedIds(m_changes);
    const QString now = m_changes->currentIndex().siblingAtColumn(0).data(pagetable::kIdRole).toString();
    const QString path = ids.isEmpty() ? QString() : ids.contains(now) ? now : ids.first();
    const auto it = std::find_if(m_against.files.cbegin(), m_against.files.cend(), [&](const Pair& p) { return p.state != State::Same && p.file().path == path; });
    return path.isEmpty() || it == m_against.files.cend() ? nullptr : &*it;
}

QStringList BackupPage::picked() const { return m_byHand ? pagetable::selectedIds(m_changes) : QStringList(); }

void BackupPage::showLines()
{
    const Backup* b = m_runner->backup(m_id);
    const Pair* p = pair();
    const quint64 number = ++m_linesNumber;
    if (!b || !p) return m_lines->say({}, q("Choose a file in the list."));
    const QString name = nameOf(p->file());
    if (p->state == State::Unknown) return m_lines->say(name, p->why);
    m_runner->compareFile(*b, *p, [this, number, name](const BackupRunner::Shown& s) {
        if (number != m_linesNumber) return;
        if (!s.say.isEmpty()) return m_lines->say(name, s.say);
        const int n = s.lines.different;
        const QString count = fmt::countOf(n, q("line"), q("lines"));
        if (s.onlyNow) return m_lines->show(q("%1, new since then, %2").arg(name, count), s.lines);
        if (s.onlyThen) return m_lines->show(q("%1, gone since then, %2").arg(name, count), s.lines);
        if (s.lines.onlyEnds) return m_lines->say(name, q("Only the ends of its lines differ: they are those of Windows in one, and of Linux in the other."));
        if (s.lines.lines.isEmpty()) return m_lines->say(name, q("Its lines are the same. Only a password that is left out here differs, or its end."));
        m_lines->show(s.lines.tooMuch ? q("%1, most of it differs").arg(name) : q("%1, %2 %3").arg(name, count, n == 1 ? q("differs") : q("differ")), s.lines);
    });
}

QString BackupPage::statusText() const
{
    switch (m_runner->work()) {
    case BackupRunner::Work::BackingUp: return q("● Backing Up");
    case BackupRunner::Work::Restoring: return q("● Restoring");
    case BackupRunner::Work::None: break;
    }
    if (!m_runner->server() && !m_runner->sample()) return q("● No Server");
    if (!m_runner->lastProblem().isEmpty()) return q("● The Last Backup Failed");
    for (const Backup& b : m_runner->backups()) {
        if (b.manifest.how == q("before") || !b.good) continue;
        const qint64 days = b.manifest.made.toLocalTime().date().daysTo(m_runner->now().date());
        return days < 1 ? q("● Last Backup Today") : days == 1 ? q("● Last Backup Yesterday") : q("● Last Backup %1 Days Ago").arg(fmt::count(days));
    }
    return m_runner->listed() ? q("● No Backup Yet") : q("● Ready");
}

QString BackupPage::statusTone() const
{
    if (m_runner->work() != BackupRunner::Work::None) return q("busy");
    if (!m_runner->server() && !m_runner->sample()) return q("idle");
    if (!m_runner->lastProblem().isEmpty()) return q("err");
    for (const Backup& b : m_runner->backups()) {
        if (b.manifest.how == q("before") || !b.good) continue;
        // One that should have been made since is a day late.
        const When w = m_runner->when();
        const QDateTime next = w.byHand() || m_runner->sample() ? QDateTime() : nextAfter(w, b.manifest.made);
        return next.isValid() && next.daysTo(m_runner->now()) >= 1 ? q("warn") : q("ok");
    }
    return q("idle");
}

QList<Page::Doing> BackupPage::doing() const
{
    const core::SshProfile* p = m_runner->server();
    if (m_runner->work() == BackupRunner::Work::None || !p) return {};
    return {Doing{m_runner->work() == BackupRunner::Work::Restoring ? q("Restore") : q("Backup"), p->name}};
}

std::optional<Page::Unfinished> BackupPage::unfinished()
{
    if (m_runner->work() == BackupRunner::Work::Restoring) return Unfinished{q("Quit while files are being restored?"), q("What is written already stays so, the rest stays as it is.")};
    if (m_runner->work() == BackupRunner::Work::BackingUp) return Unfinished{q("Stop the backup and quit?"), q("Nothing of it is kept. The backups made before stay.")};
    return std::nullopt;
}

void BackupPage::stopForQuit() { m_runner->stop(); }
void BackupPage::log(const QString& text, bool) { m_bottom->setText(text); takeTone(); }

void BackupPage::applyLook()
{
    for (ListTable* t : {m_backups, m_changes}) t->viewport()->update();
    m_lines->viewport()->update();
    showIn();
}

void BackupPage::setCardsLocked(bool locked) { m_board->setLocked(locked); }

void BackupPage::resetView()
{
    m_board->resetView();
    for (ListTable* t : {m_backups, m_changes}) t->resetColumns();
}

void BackupPage::saveState()
{
    for (ListTable* t : {m_backups, m_changes}) t->keepState();
}

void BackupPage::unitsChanged()
{
    Page::unitsChanged();
    fillBackups();
    showIn();
}

void BackupPage::takeKeyboard()
{
    if (m_backupRows->rowCount()) m_backups->setFocus();
    else m_now->setFocus();
}

void BackupPage::selectAll()
{
    if (m_changes->hasFocus()) m_changes->selectAll();
    else m_backups->selectAll();
}

void BackupPage::showEvent(QShowEvent* e)
{
    Page::showEvent(e);
    if (m_jelly && !m_runner->sample()) m_jelly->wake();
    m_runner->seen();
    m_runner->lookIfOlder(30);
    const core::SshProfile* p = m_runner->server();
    if (!p || m_runner->sample() || m_runner->isOpen() || m_runner->isConnecting() || m_runner->isFirstTime() || m_runner->asksSecret()) return;
    if (m_s.backupConnects || (m_inUse && m_inUse(p->name))) QTimer::singleShot(0, this, [this] { if (isVisible() && !m_runner->isOpen()) m_runner->connectNow(true); });
}

bool BackupPage::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_both && e->type() == QEvent::Resize) placeAgainst();
    if ((o == m_backups || o == m_changes) && (e->type() == QEvent::KeyPress || e->type() == QEvent::ShortcutOverride)) {
        auto* k = static_cast<QKeyEvent*>(e);
        const bool enter = k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter, del = o == m_backups && k->matches(QKeySequence::Delete);
        if (!enter && !del) return Page::eventFilter(o, e);
        if (e->type() == QEvent::KeyPress) {
            if (del) remove(pagetable::selectedIds(m_backups));
            else if (o == m_changes) { if (whyNoRestore().isEmpty()) restoreFrom(m_id, pagetable::selectedIds(m_changes)); }
            else if (const Backup* b = m_runner->backup(m_id)) showFolder(b->folder);
        }
        k->accept();
        return true;
    }
    return Page::eventFilter(o, e);
}

void BackupPage::choose(const QString& id)
{
    if (!m_runner->backup(id)) return;
    pagetable::selectId(m_backups, id);
}

QStringList BackupPage::chosenOnes() const
{
    const QStringList ids = pagetable::selectedIds(m_backups);
    return !ids.isEmpty() ? ids : m_id.isEmpty() ? QStringList() : QStringList{m_id};
}

void BackupPage::showDetails(const QString& title, const QString& text)
{
    auto* w = new TextWindow(title, m_runner->server() ? m_runner->server()->name : QString(), this);
    w->setAttribute(Qt::WA_DeleteOnClose);
    w->setText(text);
    w->show();
}

// ---------------------------------------------------------------------------------------------------------------
// What is asked

void BackupPage::chooseFolder()
{
    const QString f = filedialogs::folder(this, q("Choose the Folder for the Backups"), m_runner->folder().isEmpty() ? QDir::homePath() : m_runner->folder(), filedialogs::options(QFileDialog::ShowDirsOnly));
    if (f.isEmpty()) return;
    m_id.clear();
    m_runner->setFolder(f);
    const QSignalBlocker quiet(m_folder);
    m_folder->setText(QDir::toNativeSeparators(m_runner->folder()));
}

void BackupPage::addFiles()
{
    if (m_runner->sample()) return;
    if (!m_runner->isOpen()) {
        m_adding = true;                                          // once it is connected
        return m_runner->connectNow(false);
    }
    QStringList itself;
    if (const auto& there = m_runner->there())
        for (const Spot& s : there->spots)
            if (s.part != kLocked && s.path.startsWith(QLatin1Char('/')) && !m_runner->extra().contains(s.path)) itself << s.path;
    auto* d = new backupdialogs::FilesDialog(m_runner->connection(), m_runner->connection()->home(), m_runner->extra(), itself, this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    connect(d, &QDialog::accepted, this, [this, d] { m_runner->setExtra(d->added()); });
    d->open();
}

void BackupPage::setPassword()
{
    if (m_runner->sample()) return;
    const bool another = !m_runner->password().isEmpty();
    const auto p = backupdialogs::newPassword(this, another);
    if (!p) return;
    m_runner->setPassword(p->text, p->keep);
    tell(another ? q("Changed. The next backup is locked with the new one.") : q("Set. Passwords and keys go into the next backup, locked with it."), q("ok"));
}

void BackupPage::checkIt(const QString& id)
{
    const Backup* b = m_runner->backup(id);
    if (!b) return;
    const QString day = dayText(b->manifest.made, m_runner->now());
    m_runner->checkFiles(id, [this, day](const Check& c) {
        if (c.good()) return tell(q("The backup of %1 is good. %2").arg(day, c.text()), q("ok"));
        const QString more = QStringList{c.missing.isEmpty() ? QString() : q("Missing:\n%1").arg(c.missing.join(QLatin1Char('\n'))), c.damaged.isEmpty() ? QString() : q("Not as they were:\n%1").arg(c.damaged.join(QLatin1Char('\n')))}.join(q("\n\n")).trimmed();
        tell(q("The backup of %1 isn't whole any more. %2").arg(day, c.text()), q("warn"), q("Details"), [this, more] { showDetails(q("What Is Wrong"), more); });
    });
}

void BackupPage::remove(const QStringList& ids)
{
    if (ids.isEmpty() || m_runner->sample()) return;
    const Backup* b = m_runner->backup(ids.first());
    if (!b) return;
    // Is a good one left?
    const auto left = std::count_if(m_runner->backups().cbegin(), m_runner->backups().cend(), [&](const Backup& one) { return one.good && one.manifest.server == b->manifest.server && !ids.contains(one.id()); });
    const QString what = ids.size() == 1 ? q("the backup of %1").arg(dayText(b->manifest.made, m_runner->now())) : q("%1 backups").arg(ids.size());
    asks::Sure s{.text = q("Move %1 to the Recycle Bin?").arg(what), .more = q("It can be put back from there. Nothing on the server changes."), .yes = q("Move to Recycle Bin"), .title = ids.size() == 1 ? q("Remove Backup") : q("Remove Backups")};
    if (ids.size() > 1) s.more = q("They can be put back from there. Nothing on the server changes.");
    if (!left) s.more += q("\nNo good backup of %1 is left in the folder then.").arg(b->manifest.server);
    if (!asks::sure(this, s)) return;
    m_runner->removeOnes(ids, [this](int gone, const QStringList& stayed) {
        const QString text = q("Moved to the Recycle Bin: %1.").arg(fmt::countOf(gone, q("backup"), q("backups")));
        if (stayed.isEmpty()) return tell(text, q("ok"));
        fail(gone ? text + QLatin1Char(' ') + stayed.first() : stayed.first());
    });
}

void BackupPage::saveKeys(const QString& id)
{
    const Backup* b = m_runner->backup(id);
    if (!b) return;
    const auto f = std::find_if(b->manifest.files.cbegin(), b->manifest.files.cend(), [](const File& one) { return one.part == kLocked; });
    if (f == b->manifest.files.cend()) return;
    QString why;
    const QByteArray locked = read(*b, *f, &why);
    if (locked.isEmpty()) return fail(why);
    const QString day = dayText(b->manifest.made, m_runner->now());
    backupdialogs::unlock(this, locked, q("The files of the backup of %1 with their passwords, and the keys of the certificates, are saved into a new folder. Whoever sees that folder can read them.").arg(day), [this, id](const QByteArray& contents, const QString&) {
        const QString to = filedialogs::folder(this, q("Save Passwords and Keys To"), QDir::homePath(), filedialogs::options(QFileDialog::ShowDirsOnly));
        if (to.isEmpty()) return;
        QString no;
        const QString in = core::backup::saveKeys(contents, to, q("Passwords and Keys %1").arg(id), &no);
        if (in.isEmpty()) return fail(no);
        tell(q("Saved, readable for everybody who sees the folder. Remove it when it isn't needed any more."), q("warn"), q("Show in Folder"), [in] { showFolder(in); });
    });
}

QString BackupPage::whyNoRestore() const
{
    if (!m_runner->server() && !m_runner->sample()) return q("Add a server on the Files page first.");
    if (m_runner->work() == BackupRunner::Work::BackingUp) return q("A backup is being made.");
    if (m_runner->work() == BackupRunner::Work::Restoring) return q("Files are being restored.");
    if (m_planning) return q("The server is being read.");
    if (m_runner->backups().isEmpty()) return q("There is no backup yet.");
    if (!m_runner->backup(m_id)) return q("Choose a backup in the list first.");
    return m_runner->server() ? ReadOnly::why(m_runner->server()->name) : QString();
}

void BackupPage::restoreFrom(const QString& id, const QStringList& paths)
{
    if (const QString no = whyNoRestore(); !no.isEmpty()) return fail(no);
    untell();
    m_planning = true;
    showBottom();
    m_runner->plan(id, [this, paths](std::shared_ptr<BackupRunner::Plan> plan, const QString& why) {
        const auto go = [this, paths, plan](const QHash<QString, QByteArray>& whole) {
            m_planning = false;
            showBottom();
            openRestore(plan, paths, whole);
        };
        if (!plan) {
            m_planning = false;
            showBottom();
            if (!why.isEmpty()) fail(q("The server couldn't be read, so there is nothing to choose from. %1").arg(why));
            return;
        }
        const QString password = m_runner->password();
        if (plan->locked.isEmpty() || password.isEmpty()) return go({});
        // The backup password is known here: nothing has to be typed, if it's the one this backup was made with.
        QThreadPool::globalInstance()->start([self = QPointer<BackupPage>(this), plan, password, go] {
            QByteArray contents;
            const bool open = core::sealed::open(plan->locked, password, &contents) == core::sealed::Answer::Open;
            const QHash<QString, QByteArray> whole = open ? unpackKeys(contents) : QHash<QString, QByteArray>();
            QMetaObject::invokeMethod(qApp, [self, go, whole] { if (self) go(whole); }, Qt::QueuedConnection);
        });
    });
}

void BackupPage::openRestore(const std::shared_ptr<BackupRunner::Plan>& plan, const QStringList& paths, const QHash<QString, QByteArray>& whole)
{
    const QString server = m_runner->server() ? m_runner->server()->name : plan->from.manifest.server;
    auto* d = new backupdialogs::RestoreDialog(plan, server, paths, whole, m_s, this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    connect(d, &QDialog::accepted, this, [this, d, plan, whole] {
        BackupRunner::Choice c;
        c.paths = d->ticked();
        c.start = d->startAgain();
        c.whole = whole;
        const auto missing = d->toType();
        if (missing.isEmpty()) return restoreNow(plan, c);
        askPasswords(plan, c, missing);
    });
    d->open();
}

void BackupPage::askPasswords(const std::shared_ptr<BackupRunner::Plan>& plan, const BackupRunner::Choice& c, const QList<QPair<Row, QList<int>>>& missing)
{
    auto* d = new backupdialogs::PasswordsDialog(missing, q("Restore %1").arg(fmt::countOf(c.paths.size(), q("File"), q("Files"))), !plan->locked.isEmpty(), this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    connect(d, &QDialog::accepted, this, [this, d, plan, c] {
        BackupRunner::Choice now = c;
        now.typed = d->typed();
        restoreNow(plan, now);
    });
    if (QPushButton* b = d->lockedButton())
        connect(b, &QPushButton::clicked, d, [this, d, plan, c, missing] {
            backupdialogs::unlock(d, plan->locked, q("The passwords this backup leaves out are in its locked part."), [this, d = QPointer<QDialog>(d), plan, c, missing](const QByteArray& contents, const QString&) {
                BackupRunner::Choice now = c;
                now.whole = unpackKeys(contents);
                auto rest = missing;
                rest.removeIf([&](const auto& one) { return now.whole.contains(one.first.pair.then.path); });
                if (d) d->reject();
                if (rest.isEmpty()) return restoreNow(plan, now);
                askPasswords(plan, now, rest);
            });
        });
    d->open();
}

void BackupPage::restoreNow(const std::shared_ptr<BackupRunner::Plan>& plan, const BackupRunner::Choice& c)
{
    untell();
    m_runner->restore(plan, c, [this, asked = c.paths.size()](const Restored& r) { restored(r, asked); });
}

void BackupPage::restored(const Restored& r, qsizetype asked)
{
    const qsizetype done = r.written.size();
    if (!done) return fail(r.problems.isEmpty() ? q("Nothing was changed.") : r.problems.first());
    if (!r.problems.isEmpty()) {
        QStringList l{done == asked ? q("Restored: %1.").arg(fmt::countOf(done, q("file"), q("files"))) : q("Restored: %1 of %2 files.").arg(done).arg(asked)};
        l << r.written << QString() << r.problems;
        if (!r.kept.isEmpty()) l << QString() << q("The old ones, with their passwords:") << r.kept;
        if (!r.details.isEmpty()) l << QString() << r.details;
        return tell(q("%1 %2").arg(l.first(), r.problems.first()), q("warn"), q("Details"), [this, l] { showDetails(q("What Happened"), l.join(QLatin1Char('\n'))); });
    }
    QString text = q("Restored: %1.").arg(fmt::countOf(done, q("file"), q("files")));
    if (!r.started.isEmpty()) text += q(" Started again: %1.").arg(r.started.join(q(", ")));
    if (r.kept.size() == 1) text += q(" The old one is beside it as %1.").arg(r.kept.first().section(QLatin1Char('/'), -1).replace(QLatin1Char('-'), QChar(0x2011)));   // (its name isn't broken at a hyphen)
    else if (r.kept.size() > 1) text += q(" The old ones with passwords are beside them, named “before-restore”.");
    // What was replaced can be taken back from the backup made just before. (One that was gone stays: nothing is deleted.)
    QStringList replaced;
    for (const QString& path : r.written)
        if (r.before.manifest.at(path)) replaced << path;
    if (replaced.isEmpty()) return tell(text, q("ok"));
    tell(text, q("ok"), q("Take Back…"), [this, id = r.before.folder.section(QLatin1Char('/'), -1), replaced] { restoreFrom(id, replaced); });
}

void BackupPage::showSampleForScreenshot()
{
    {
        const QSignalBlocker a(m_server), b(m_folder);
        m_server->clear();
        m_server->addItem(q("Media Server"));
        m_folder->setText(q("E:\\Backups\\Set-Up"));
    }
    m_s.backupWhen = keyOf(When{7, QTime(4, 0)});
    m_s.backupParts = QStringList{kDocker, kNpm, kJellyfin, kMore, kPackrat};
    m_id.clear();
    m_runner->showSample(backupsample::make());
    showAll();
    emit statusChanged();
}
