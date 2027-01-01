#include "SpacePage.h"

#include "CardSnap.h"
#include "AppData.h"
#include "Asks.h"
#include "Dashboard.h"
#include "FilesChrome.h"
#include "Jobs.h"
#include "ListTable.h"
#include "MenuHelp.h"
#include "Notice.h"
#include "PageTable.h"
#include "PathCombo.h"
#include "ReadOnly.h"
#include "RemoteProperties.h"
#include "ScrollArea.h"
#include "ServerDialog.h"
#include "SpaceLists.h"
#include "SpaceSample.h"
#include "SshConnection.h"
#include "TextWindow.h"
#include "Themes.h"
#include "core/Format.h"
#include "core/MediaFolders.h"

#include <QApplication>
#include <QBoxLayout>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMutex>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTabBar>
#include <QThreadPool>
#include <QToolButton>

using namespace core::space;
using core::facts::Drive;
namespace remote = core::remote;
namespace fmt = core::fmt;

// ---------------------------------------------------------------------------------------------------------------
// Small parts

// How full the drive is.
class SpaceBar : public QWidget {
public:
    SpaceBar() { setFixedHeight(10); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed); setMaximumWidth(300); setMinimumWidth(40); }
    void set(double share) { m_share = share; update(); }
    double share() const { return m_share; }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        const themes::Theme* t = themes::now();
        const auto c = [&](const char* key, QPalette::ColorRole role) { return t ? QColor(t->c(QLatin1String(key))) : palette().color(role); };
        const QRectF all = QRectF(rect()).adjusted(0, 0.5, 0, -0.5);
        p.setBrush(c("track", QPalette::Mid));
        p.drawRoundedRect(all, 4.5, 4.5);
        if (m_share <= 0) return;
        // The colors of the drives on the Overview page.
        p.setBrush(m_share > 0.93 ? dash::dot(palette(), QStringLiteral("err")) : m_share > 0.85 ? dash::dot(palette(), QStringLiteral("warn")) : c("accent", QPalette::Highlight));
        p.drawRoundedRect(QRectF(all.left(), all.top(), qMax<qreal>(9, all.width() * qMin(1.0, m_share)), all.height()), 4.5, 4.5);
    }

private:
    double m_share = 0;
};

// The line beside a card's title: a path, shortened in its middle where there is no room, and a quiet word after it.
class SpaceHead : public QWidget {
public:
    SpaceHead() { setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred); setAttribute(Qt::WA_TransparentForMouseEvents); }
    void set(const QString& text, const QString& quiet)
    {
        if (text == m_text && quiet == m_quiet) return;
        m_text = text;
        m_quiet = quiet;
        setAccessibleName(quiet.isEmpty() ? text : text.isEmpty() ? quiet : text + QStringLiteral(", ") + quiet);
        update();
    }
    QString text() const { return m_text; }
    QString quiet() const { return m_quiet; }
    QSize sizeHint() const override { return {60, 20}; }
    QSize minimumSizeHint() const override { return {20, 20}; }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        const QFontMetrics fm(font());
        const int quiet = m_quiet.isEmpty() ? 0 : fm.horizontalAdvance(m_quiet), gap = m_text.isEmpty() || !quiet ? 0 : 14;
        const bool both = m_text.isEmpty() || width() - quiet - gap > 60;
        const QString text = fm.elidedText(m_text, Qt::ElideMiddle, width() - (both ? quiet + gap : 0));
        p.setPen(palette().color(QPalette::WindowText));
        p.drawText(rect(), int(Qt::AlignLeft | Qt::AlignVCenter), text);
        if (!both || !quiet) return;
        p.setPen(palette().color(QPalette::PlaceholderText));
        const int at = m_text.isEmpty() ? 0 : fm.horizontalAdvance(text) + gap;
        p.drawText(rect().adjusted(at, 0, 0, 0), int(Qt::AlignLeft | Qt::AlignVCenter), fm.elidedText(m_quiet, Qt::ElideRight, width() - at));
    }

private:
    QString m_text, m_quiet;
};

namespace {

constexpr int kColumns = 240, kRows = 96, kNarrow = 640;
constexpr int kDetailRole = Qt::UserRole + 5;    // in the list of places: "412 GB free"
constexpr int kFolderRole = Qt::UserRole + 6;    // ... Choose Folder…

// A place in the drop-down list, and at its right how much is free there.
class PlaceRow : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        if (isLine(i)) return QSize(1, 9);
        QSize s = QStyledItemDelegate::sizeHint(o, i);
        if (const QString more = i.data(kDetailRole).toString(); !more.isEmpty()) s.rwidth() += 28 + o.fontMetrics.horizontalAdvance(more);
        return s;
    }

protected:
    static bool isLine(const QModelIndex& i) { return i.data(Qt::AccessibleDescriptionRole).toString() == QLatin1String("separator"); }   // (QComboBox::insertSeparator)
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        if (isLine(i)) {
            QColor line = o.palette.color(QPalette::Text);
            line.setAlphaF(0.16f);
            p->fillRect(QRect(o.rect.left() + 8, o.rect.center().y(), o.rect.width() - 16, 1), line);
            return;
        }
        QStyledItemDelegate::paint(p, o, i);
        const QString more = i.data(kDetailRole).toString();
        if (more.isEmpty()) return;
        const bool on = o.state & QStyle::State_Selected;
        QColor c = o.palette.color(on ? QPalette::HighlightedText : QPalette::PlaceholderText);
        if (on) c.setAlphaF(0.8f);
        p->save();
        p->setFont(o.font);
        p->setPen(c);
        p->drawText(o.rect.adjusted(0, 0, -10, 0), int(Qt::AlignRight | Qt::AlignVCenter), more);
        p->restore();
    }
};

// Choose Folder…: the folders of the server, to look into and to choose from.
class FolderDialog : public QDialog {
public:
    FolderDialog(SshConnection* conn, const QString& start, QWidget* parent) : QDialog(parent), m_conn(conn)
    {
        setWindowTitle(QStringLiteral("Choose a Folder"));
        resize(480, 460);
        auto* v = new QVBoxLayout(this);
        v->setContentsMargins(16, 14, 16, 14);
        v->setSpacing(8);
        auto* row = new QHBoxLayout;
        row->setSpacing(6);
        m_up = new ToolIcon(QStringLiteral("up"), QStringLiteral("Folder Above"));
        m_path = new QLineEdit;
        m_path->setToolTip(QStringLiteral("The folder to scan. Enter opens the one typed here."));
        row->addWidget(m_up);
        row->addWidget(m_path, 1);
        v->addLayout(row);
        m_list = new QListWidget;
        m_list->setAlternatingRowColors(false);
        v->addWidget(m_list, 1);
        m_empty = new pagetable::EmptyText(m_list);
        auto* buttons = new QDialogButtonBox;
        m_ok = buttons->addButton(QStringLiteral("Choose"), QDialogButtonBox::AcceptRole);
        m_ok->setObjectName(QStringLiteral("primary"));
        buttons->addButton(QStringLiteral("Cancel"), QDialogButtonBox::RejectRole);
        m_ok->setAutoDefault(false);
        v->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(m_up, &QToolButton::clicked, this, [this] { open(core::parentRemote(m_now)); });
        connect(m_path, &QLineEdit::returnPressed, this, [this] { open(m_path->text().trimmed()); });
        connect(m_list, &QListWidget::itemActivated, this, [this](QListWidgetItem* i) { open(i->data(Qt::UserRole).toString()); });
        connect(m_list, &QListWidget::itemSelectionChanged, this, [this] {
            const auto sel = m_list->selectedItems();
            m_path->setText(sel.isEmpty() ? m_now : sel.first()->data(Qt::UserRole).toString());
        });
        open(start);
    }
    QString chosen() const { const QString p = m_path->text().trimmed(); return p.size() > 1 && p.endsWith(QLatin1Char('/')) ? p.chopped(1) : p; }

private:
    void open(const QString& path)
    {
        if (path.isEmpty()) return;
        m_ok->setEnabled(false);
        struct Found { bool ok = false; QString error; QList<core::RemoteEntry> in; };
        m_conn->run<Found>([path](core::SshSession& s) {
            Found f;
            f.ok = s.list(path, &f.in, &f.error);
            return f;
        }, [self = QPointer<FolderDialog>(this), path](const Found& f) {
            if (self) self->show(path, f.ok, f.error, f.in);
        });
    }
    void show(const QString& path, bool ok, const QString& error, QList<core::RemoteEntry> in)
    {
        m_ok->setEnabled(true);
        if (!ok) {
            m_empty->show(QStringLiteral("Couldn't Open This Folder\n%1").arg(error), true);
            m_list->clear();
            return;
        }
        m_now = path;
        m_up->setEnabled(path != QLatin1String("/"));
        in.removeIf([](const core::RemoteEntry& e) { return !e.isDir || e.name.startsWith(QLatin1Char('.')); });
        std::sort(in.begin(), in.end(), [](const auto& a, const auto& b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
        m_list->clear();
        for (const core::RemoteEntry& e : std::as_const(in)) {
            auto* i = new QListWidgetItem(PopMenu::picture(QStringLiteral("folder")), e.name, m_list);
            i->setData(Qt::UserRole, (path == QLatin1String("/") ? QString() : path) + QLatin1Char('/') + e.name);
        }
        m_path->setText(path);
        m_empty->show(QStringLiteral("There is no folder in here."), in.isEmpty());
    }
    SshConnection* m_conn;
    ToolIcon* m_up;
    QLineEdit* m_path;
    QListWidget* m_list;
    pagetable::EmptyText* m_empty;
    QPushButton* m_ok;
    QString m_now = QStringLiteral("/");
};

QString clockText(qint64 ms)
{
    return fmt::length(int(ms / 1000));
}

QString ageText(qint64 when)
{
    const qint64 minutes = (QDateTime::currentMSecsSinceEpoch() - when) / 60000;
    const QDateTime then = QDateTime::fromMSecsSinceEpoch(when);
    if (minutes < 1) return QStringLiteral("Scanned just now");
    if (minutes < 60) return QStringLiteral("Scanned %1 ago").arg(fmt::countOf(minutes, QStringLiteral("minute"), QStringLiteral("minutes")));
    const qint64 days = then.date().daysTo(QDate::currentDate());
    if (days < 1 || minutes < 12 * 60) return QStringLiteral("Scanned %1 ago").arg(fmt::countOf(minutes / 60, QStringLiteral("hour"), QStringLiteral("hours")));
    if (days == 1) return QStringLiteral("Scanned yesterday");
    if (days < 60) return QStringLiteral("Scanned %1 days ago").arg(days);
    return QStringLiteral("Scanned on %1").arg(QLocale::system().toString(then.date(), QLocale::ShortFormat));
}

// The folders of the system: nothing in them is moved from here.
bool isSystemFolder(const QString& top)
{
    static const QStringList all{QStringLiteral("bin"), QStringLiteral("boot"), QStringLiteral("dev"), QStringLiteral("etc"), QStringLiteral("home"), QStringLiteral("lib"),
                                 QStringLiteral("lib32"), QStringLiteral("lib64"), QStringLiteral("libx32"), QStringLiteral("lost+found"), QStringLiteral("opt"), QStringLiteral("proc"),
                                 QStringLiteral("root"), QStringLiteral("run"), QStringLiteral("sbin"), QStringLiteral("snap"), QStringLiteral("sys"), QStringLiteral("tmp"), QStringLiteral("usr"), QStringLiteral("var")};
    return all.contains(top);
}

bool isBelow(const QString& path, const QString& folder)
{
    return !folder.isEmpty() && (folder == QLatin1String("/") ? path.size() > 1 : path.startsWith(folder + QLatin1Char('/')));
}

QMutex& keeping()
{
    static QMutex m;
    return m;
}

}  // namespace

struct SpacePage::Scan {
    TreePtr tree;
    QString error;
    bool stopped = false, lost = false;
    QList<Drive> drives;
};

// ---------------------------------------------------------------------------------------------------------------

SpacePage::SpacePage(Settings& s, QWidget* parent) : Page(parent), m_s(s), m_conn(new SshConnection(this))
{
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(400);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] { m_s.save(appdata::settingsFile()); });

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* body = new QWidget;
    auto* b = new QVBoxLayout(body);
    gaps::page(b);
    v->addWidget(body, 1);

    auto* top = new QFrame;
    top->setObjectName(QStringLiteral("card"));
    auto* h = new QHBoxLayout(top);
    h->setContentsMargins(12, 9, 16, 9);
    h->setSpacing(10);
    m_servers = new PathCombo(14);
    m_servers->setAccessibleName(QStringLiteral("Server"));
    m_places = new PathCombo(13);
    m_places->setAccessibleName(QStringLiteral("What to Scan"));
    m_places->setItemDelegate(new PlaceRow(m_places));
    m_scan = new QPushButton(QStringLiteral("Scan"));
    m_scan->setObjectName(QStringLiteral("primary"));
    m_age = new ElideLabel;
    m_age->setObjectName(QStringLiteral("muted"));
    m_closed = new QToolButton;
    m_closed->setObjectName(QStringLiteral("link"));
    m_closed->setCursor(Qt::PointingHandCursor);
    m_closed->setToolTip(QStringLiteral("The user you sign in as may not look into them, so what is in them isn't counted. A click lists them."));
    m_used = new QLabel;
    m_room = new SpaceBar;
    m_free = new QLabel;
    m_total = new QLabel;
    m_total->setObjectName(QStringLiteral("muted"));
    h->addWidget(m_servers);
    h->addWidget(m_places);
    h->addWidget(m_scan);
    h->addSpacing(4);
    h->addWidget(m_age);
    h->addWidget(m_closed);
    h->addStretch(1);
    h->addWidget(m_used);
    h->addWidget(m_room, 8);
    h->addWidget(m_free);
    h->addWidget(m_total);
    b->addWidget(top);
    LineUp::with(this, {top});
    connect(m_servers, &QComboBox::activated, this, [this] {
        const QString name = m_servers->currentData().toString();
        if (const core::SshProfile* p = server(); p && p->name == name) return;
        const bool was = m_open;
        m_conn->stop();
        m_conn->close();
        m_open = m_firstTime = m_asksSecret = false;
        m_then = {};
        m_error.clear();
        m_drives.clear();
        m_drivesOf.clear();
        m_s.spaceServer = name;
        saveSettingsSoon();
        fillPlaces();
        loadKept();
        if (was) connectNow(true);
        emit statusChanged();
    });
    connect(m_places, &QComboBox::activated, this, [this](int i) {
        if (m_places->itemData(i, kFolderRole).toBool()) {
            fillPlaces();   // (the box says what is chosen, not "Choose Folder…")
            chooseFolder();
            return;
        }
        choosePlace(m_places->itemData(i).toString(), m_places->itemText(i));
    });
    connect(m_scan, &QPushButton::clicked, this, [this] { m_scanning ? stopScan() : scan(); });
    connect(m_closed, &QToolButton::clicked, this, [this] {
        if (!m_tree) return;
        const About& a = m_tree->about();
        auto* w = new TextWindow(QStringLiteral("Folders That Couldn't Be Read"), placeOnServer(), this);
        w->setAttribute(Qt::WA_DeleteOnClose);
        w->setText(a.closed.join(QLatin1Char('\n')), a.closedCount > a.closed.size() ? QStringLiteral("The first %1 of %2.").arg(a.closed.size()).arg(fmt::count(a.closedCount)) : QString());
        w->show();
    });

    m_notice = new Notice;
    b->addWidget(m_notice, 1);
    m_work = new QWidget;
    m_work->setObjectName(QStringLiteral("spaceWork"));
    auto* w = new QVBoxLayout(m_work);
    w->setContentsMargins(0, 0, 0, 0);
    w->setSpacing(10);
    m_bar = new QTabBar;
    m_bar->setDrawBase(false);
    m_bar->setExpanding(false);
    m_bar->setElideMode(Qt::ElideNone);
    m_bar->addTab(QStringLiteral("Tree View"));
    m_bar->addTab(QStringLiteral("File View"));
    w->addWidget(m_bar);
    m_stack = new QStackedWidget;
    w->addWidget(m_stack, 1);
    b->addWidget(m_work, 1);
    makeBoards();
    connect(m_bar, &QTabBar::currentChanged, this, [this](int i) {
        if (i < m_stack->count()) m_stack->setCurrentIndex(i);
        if (m_s.spaceTab != i) {
            m_s.spaceTab = i;
            saveSettingsSoon();
        }
        showBottom();
    });

    m_bottomBar = new QFrame;
    m_bottomBar->setObjectName(QStringLiteral("bottomBar"));
    auto* bb = new QHBoxLayout(m_bottomBar);
    bb->setContentsMargins(14, 10, 14, 10);
    bb->setSpacing(10);
    m_bottom = new ElideLabel(Qt::ElideMiddle);
    m_bottom->setObjectName(QStringLiteral("muted"));
    m_show = new QPushButton(QStringLiteral("Show in Files"));
    m_show->setToolTip(QStringLiteral("Opens the folder it is in on the Files page, with it chosen."));
    m_trash = new QPushButton(QStringLiteral("Move to Trash…"));
    m_trash->setToolTip(QStringLiteral("Asks first. What is in the Trash can be put back."));
    bb->addWidget(m_bottom, 1);
    bb->addWidget(m_show);
    bb->addWidget(m_trash);
    v->addWidget(m_bottomBar);
    connect(m_show, &QPushButton::clicked, this, [this] { run(QStringLiteral("show")); });
    connect(m_trash, &QPushButton::clicked, this, [this] { run(QStringLiteral("trash")); });
    makeMenu();

    m_tick.setInterval(250);
    connect(&m_tick, &QTimer::timeout, this, &SpacePage::showTop);
    connect(&m_tick, &QTimer::timeout, this, &SpacePage::reportJob);
    m_ageTimer.setInterval(20000);
    connect(&m_ageTimer, &QTimer::timeout, this, &SpacePage::showTop);
    m_ageTimer.start();
    m_findTimer.setSingleShot(true);
    m_findTimer.setInterval(180);
    connect(&m_findTimer, &QTimer::timeout, this, &SpacePage::findFiles);
    connect(&SignIns::all(), &SignIns::worked, this, [this](const QString& name) {
        const core::SshProfile* p = server();
        if (!p || p->name != name || !m_asksSecret || m_connecting || m_sample) return;
        m_asksSecret = false;
        m_signedIn = true;
        m_error.clear();
        if (isVisible()) connectNow(true);
        else showAll();
    });
    connect(&ReadOnly::all(), &ReadOnly::changed, this, &SpacePage::showBottom);
    connect(&ReadOnly::all(), &ReadOnly::renamed, this, [](const QString& from, const QString& to) {   // its scans go with it
        const QMutexLocker lock(&keeping());
        const QDir dir(keptFolder());
        for (const QString& f : dir.entryList({QStringLiteral("*.space")}, QDir::Files)) {
            QFile file(dir.filePath(f));
            if (!file.open(QIODevice::ReadOnly)) continue;
            const About a = loadAbout(&file);
            file.close();
            if (a.when && f == keptName(from, a.place)) QFile::rename(file.fileName(), dir.filePath(keptName(to, a.place)));
        }
    });
    ReadOnly::all().addWork(this, [this](const QString& name) {
        const core::SshProfile* p = server();
        return p && p->name == name && m_moving ? m_doing : QString();
    });
    m_bar->setCurrentIndex(m_s.spaceTab == 1);   // (2 is Storage Cleanup: StoragePage opens it)
    serversChanged();
}

SpacePage::~SpacePage()
{
    if (m_stopScan) *m_stopScan = true;
    m_conn->stop();
    m_conn->cut();
}

void SpacePage::saveSettingsSoon()
{
    if (!m_sample) m_saveTimer.start();
}

QString SpacePage::keptFolder() { return QDir(appdata::folder()).filePath(QStringLiteral("space")); }

void SpacePage::makeBoards()
{
    const auto board = [this](const QString& key) {
        auto* d = new Dashboard(m_s, key);
        d->setProperty("thin", true);
        d->grid()->setFine(kColumns, kNarrow);
        d->grid()->setRowHeights(5.7 - DashGrid::kGap, 26 - DashGrid::kGap, 10);
        connect(d, &Dashboard::changed, this, &SpacePage::saveSettingsSoon);
        m_stack->addWidget(d);
        return d;
    };
    m_treeBoard = board(QStringLiteral("space_tree"));
    m_fileBoard = board(QStringLiteral("space_files"));
    m_fileBoard->grid()->setWindowRows(96);               // (one card as high as the window: its corner makes it lower and higher, not the rows)

    // The lists and the map live from the start, also while their cards aren't there.
    m_folderRows = new spacelist::TreeModel(this);
    m_folders = new ListTable;
    m_folders->setObjectName(QStringLiteral("spaceFolders"));
    m_folders->setAccessibleName(QStringLiteral("Folders"));
    m_folders->setModel(m_folderRows);
    m_folders->setItemDelegateForColumn(spacelist::TreeModel::Name, new spacelist::NameCell(m_folders));
    m_folders->setItemDelegateForColumn(spacelist::TreeModel::Share, new spacelist::BarCell(m_folders));
    m_folders->verticalHeader()->setDefaultSectionSize(32);
    m_folders->setMinimumHeight(70);
    ListColumns folders;
    folders.key = QStringLiteral("space_folders");
    folders.widths = {260, 160, 84, 88, 70, 66, 70, 96};
    folders.fill = spacelist::TreeModel::Name;
    folders.fillMin = 210;
    folders.sortColumn = spacelist::TreeModel::Size;
    folders.sortOrder = Qt::DescendingOrder;
    folders.least = {0, 100};
    folders.goFirst = {spacelist::TreeModel::Disk, spacelist::TreeModel::Folders, spacelist::TreeModel::Items, spacelist::TreeModel::Modified, spacelist::TreeModel::Files};
    m_folders->setColumns(folders, &m_s.listStates[folders.key], &m_s.tablesKeepWidths);

    m_typeRows = new spacelist::TypesModel(this);
    m_types = new ListTable;
    m_types->setObjectName(QStringLiteral("spaceTypes"));
    m_types->setAccessibleName(QStringLiteral("File Types"));
    m_types->setModel(m_typeRows);
    m_types->setSelectionMode(QAbstractItemView::SingleSelection);
    m_types->setItemDelegateForColumn(spacelist::TypesModel::Ending, new spacelist::SwatchCell(m_types));
    m_types->verticalHeader()->setDefaultSectionSize(32);
    m_types->setMinimumHeight(70);
    ListColumns types;
    types.key = QStringLiteral("space_types");
    types.widths = {110, 90, 84, 66};
    types.fill = spacelist::TypesModel::Ending;
    types.fillMin = 90;
    types.sortColumn = spacelist::TypesModel::Size;
    types.sortOrder = Qt::DescendingOrder;
    types.goFirst = {spacelist::TypesModel::Share, spacelist::TypesModel::Files};
    m_types->setColumns(types, &m_s.listStates[types.key], &m_s.tablesKeepWidths);

    m_map = new SpaceMap;

    m_fileRows = new spacelist::FilesModel(this);
    m_files = new ListTable;
    m_files->setObjectName(QStringLiteral("spaceFiles"));
    m_files->setAccessibleName(QStringLiteral("Biggest Files"));
    m_files->setModel(m_fileRows);
    m_files->setItemDelegateForColumn(spacelist::FilesModel::Tick, new spacelist::TickCell(m_files));
    m_files->setItemDelegateForColumn(spacelist::FilesModel::Share, new spacelist::BarCell(m_files));
    m_files->setItemDelegateForColumn(spacelist::FilesModel::Type, new spacelist::SwatchCell(m_files));
    m_files->verticalHeader()->setDefaultSectionSize(33);
    m_files->setMinimumHeight(70);
    ListColumns files;
    files.key = QStringLiteral("space_files");
    files.widths = {38, 330, 84, 160, 90, 96, 320};
    files.fill = spacelist::FilesModel::Name;
    files.fillMin = 220;
    files.minWidth = 38;
    files.sortColumn = spacelist::FilesModel::Size;
    files.sortOrder = Qt::DescendingOrder;
    files.least = {0, 0, 0, 100, 0, 0, 120};
    files.goFirst = {spacelist::FilesModel::Folder, spacelist::FilesModel::Modified, spacelist::FilesModel::Type, spacelist::FilesModel::Share};
    m_files->setColumns(files, &m_s.listStates[files.key], &m_s.tablesKeepWidths);
    m_noFiles = new pagetable::EmptyText(m_files);

    // The box in the heading of the ticks: all of the list, or none.
    m_tickAll = new QCheckBox(m_files->horizontalHeader()->viewport());
    m_tickAll->setTristate(true);
    m_tickAll->setFocusPolicy(Qt::NoFocus);
    m_tickAll->setToolTip(QStringLiteral("Ticks every file in the list, or none."));
    const auto placeTick = [this] {
        const QHeaderView* hh = m_files->horizontalHeader();
        const QSize box = m_tickAll->sizeHint();
        m_tickAll->setVisible(!hh->isSectionHidden(0));
        m_tickAll->setGeometry(hh->sectionViewportPosition(0) + 9, (hh->height() - box.height()) / 2, qMin(box.width(), hh->sectionSize(0) - 10), box.height());
    };
    connect(m_files->horizontalHeader(), &QHeaderView::sectionResized, this, placeTick);
    connect(m_files->horizontalHeader(), &QHeaderView::sectionMoved, this, placeTick);
    connect(m_files->horizontalHeader(), &QHeaderView::geometriesChanged, this, placeTick);
    connect(m_files->horizontalScrollBar(), &QScrollBar::valueChanged, this, placeTick);
    connect(m_tickAll, &QCheckBox::clicked, this, [this] { m_fileRows->tickAll(m_fileRows->ticked().size() < size_t(m_fileRows->rowCount())); });

    for (ListTable* t : {m_folders, m_types, m_files}) {
        connect(t, &ListTable::columnsChanged, this, &SpacePage::saveSettingsSoon);
        t->installEventFilter(this);
        t->viewport()->installEventFilter(this);
        t->setContextMenuPolicy(Qt::CustomContextMenu);
        t->setTabKeyNavigation(false);
    }
    m_map->installEventFilter(this);

    // The cards
    m_mapHead = new SpaceHead;
    m_mapHead->setObjectName(QStringLiteral("spaceMapHead"));
    m_filesHead = new SpaceHead;
    m_filesHead->setObjectName(QStringLiteral("spaceFilesHead"));
    DashGrid::Kind k{.id = QStringLiteral("folders"), .name = QStringLiteral("Folders"), .usual = QRect(0, 0, 167, 52), .least = QSize(70, 24),
                     .fill = [this](QVBoxLayout* b) { b->addWidget(m_folders); }, .tip = QStringLiteral("Every folder and file with its size, as a tree."), .folds = true};
    m_treeBoard->add(k);
    m_treeBoard->add({.id = QStringLiteral("types"), .name = QStringLiteral("File Types"), .usual = QRect(167, 0, 73, 52), .least = QSize(48, 24),
                      .fill = [this](QVBoxLayout* b) { b->addWidget(m_types); }, .tip = QStringLiteral("What the films, pictures and backups take up, each type with its color in the map."), .folds = true});
    m_treeBoard->add({.id = QStringLiteral("map"), .name = QStringLiteral("Tree Map"), .usual = QRect(0, 52, 240, 44), .least = QSize(70, 18),
                      .fill = [this](QVBoxLayout* b) { b->addWidget(m_map); }, .tip = QStringLiteral("Every file as a block: as large as it is, in the color of its type."),
                      .link = QString(), .linked = [this] { goUp(); }, .folds = true, .beside = [this] { return m_mapHead; }});
    m_fileBoard->add({.id = QStringLiteral("files"), .name = QStringLiteral("Biggest Files"), .usual = QRect(0, 0, 240, 96), .least = QSize(100, 30),
                      .fill = [this](QVBoxLayout* b) {
                          auto* row = new QHBoxLayout;
                          row->setSpacing(8);
                          m_filter = new SearchBox;
                          m_filter->setPlaceholderText(QStringLiteral("Filter by Name or Folder"));
                          m_filter->setToolTip(QStringLiteral("Only files whose name, or a folder around them, has these words. Esc clears it."));
                          m_filter->setKeyHint(QStringLiteral("Ctrl+F"));
                          m_filter->installEventFilter(this);
                          auto* only = new QLabel(QStringLiteral("Only"));
                          only->setObjectName(QStringLiteral("muted"));
                          m_only = new QComboBox;
                          m_only->setMinimumContentsLength(15);
                          m_only->setMaxVisibleItems(16);
                          m_only->setAccessibleName(QStringLiteral("File Type"));
                          only->setBuddy(m_only);
                          row->addWidget(m_filter, 1);
                          row->addSpacing(8);
                          row->addWidget(only);
                          row->addWidget(m_only);
                          b->addLayout(row);
                          b->addSpacing(2);
                          b->addWidget(m_files, 1);
                          connect(m_filter, &QLineEdit::textChanged, this, [this] { m_findTimer.start(); });
                          connect(m_only, &QComboBox::activated, this, &SpacePage::findFiles);
                      },
                      .tip = QStringLiteral("The 1,000 biggest files, wherever they are."), .folds = true, .beside = [this] { return m_filesHead; }});
    m_treeBoard->start();
    m_fileBoard->start();
    if (!m_fileBoard->grid()->card(QStringLiteral("files"))) {   // taken away: its parts are needed all the same
        m_fileBoard->grid()->setShown(QStringLiteral("files"), true);
        m_fileBoard->grid()->setShown(QStringLiteral("files"), false);
    }

    // What is chosen in one of them is chosen in the others.
    connect(m_folders->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        if (m_choosing) return;
        const QModelIndex now = m_folders->currentIndex();
        const QModelIndexList rows = m_folders->selectionModel()->selectedRows();
        choose(rows.isEmpty() ? kNone : m_folderRows->node(rows.contains(now.siblingAtColumn(0)) ? now.row() : rows.first().row()), m_folders);
    });
    connect(m_map, &SpaceMap::clicked, this, [this](quint32 n) {
        m_map->setFocus();
        choose(n, m_map);
    });
    connect(m_map, &SpaceMap::into, this, &SpacePage::goInto);
    connect(m_map, &SpaceMap::up, this, &SpacePage::goUp);
    connect(m_map, &SpaceMap::hoverChanged, this, &SpacePage::showHead);
    connect(m_map, &SpaceMap::drawn, this, &SpacePage::showHead);
    const auto popUp = [this](const std::vector<quint32>& nodes, const QPoint& at) {
        if (nodes.empty()) return;
        QMenu* m = menuFor(nodes);
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->popup(at);
    };
    connect(m_map, &SpaceMap::menuWanted, this, [this, popUp](quint32, const QPoint& at) { popUp(chosen(), at); });
    connect(m_folders, &QWidget::customContextMenuRequested, this, [this, popUp](const QPoint& at) {
        if (m_folders->indexAt(at).isValid()) popUp(chosen(), m_folders->viewport()->mapToGlobal(at));
    });
    connect(m_files, &QWidget::customContextMenuRequested, this, [this, popUp](const QPoint& at) {
        const QModelIndex i = m_files->indexAt(at);
        if (!i.isValid()) return;
        // On a file without a tick: that file (or the chosen rows), not the ticked ones somewhere else.
        std::vector<quint32> nodes;
        if (m_fileRows->isTicked(m_fileRows->node(i.row()))) nodes = m_fileRows->ticked();
        else
            for (const QModelIndex& r : m_files->selectionModel()->selectedRows()) nodes.push_back(m_fileRows->node(r.row()));
        popUp(nodes, m_files->viewport()->mapToGlobal(at));
    });
    connect(m_types->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        const QModelIndexList rows = m_types->selectionModel()->selectedRows();
        m_map->setLit(rows.isEmpty() ? -1 : m_typeRows->type(rows.first().row()));
    });
    connect(m_files->selectionModel(), &QItemSelectionModel::selectionChanged, this, &SpacePage::showBottom);
    connect(m_fileRows, &spacelist::FilesModel::ticksChanged, this, [this] {
        const size_t on = m_fileRows->ticked().size();
        m_tickAll->setCheckState(!on ? Qt::Unchecked : on == size_t(m_fileRows->rowCount()) ? Qt::Checked : Qt::PartiallyChecked);
        m_tickAll->setEnabled(m_fileRows->rowCount() > 0);
        showBottom();
    });
}

void SpacePage::makeMenu()
{
    m_menu = new QMenu(QStringLiteral("&Storage Analyzer"), this);
    m_menu->setToolTipsVisible(true);
    QAction* scanNow = m_menu->addAction(QStringLiteral("&Scan"), this, &SpacePage::scan);
    QAction* stop = m_menu->addAction(QStringLiteral("S&top"), this, &SpacePage::stopScan);
    QAction* folder = m_menu->addAction(QStringLiteral("Choose &Folder…"), this, &SpacePage::chooseFolder);
    m_menu->addSeparator();
    QAction* into = m_menu->addAction(QStringLiteral("Go &Into"), this, [this] { run(QStringLiteral("into")); });
    QAction* up = m_menu->addAction(QStringLiteral("Go &Up"), this, &SpacePage::goUp);
    m_menu->addSeparator();
    QAction* all = m_menu->addAction(QStringLiteral("Show in Fi&les"), this, [this] { run(QStringLiteral("show")); });
    QAction* trash = m_menu->addAction(QStringLiteral("&Move to Trash…"), this, [this] { run(QStringLiteral("trash")); });
    m_menu->addSeparator();
    QAction* cards = m_menu->addAction(QStringLiteral("C&ustomize Cards"), this, [this] {
        Dashboard* d = board(tab());
        d->setCustomizing(!d->customizing());
    });
    cards->setCheckable(true);
    m_menu->addSeparator();
    QAction* on = m_menu->addAction(QStringLiteral("&Connect"), this, [this] { connectNow(); });
    QAction* off = m_menu->addAction(QStringLiteral("&Disconnect"), this, [this] {
        stopScan();
        m_conn->stop();
        m_conn->close();
        m_open = false;
        m_then = {};
        if (m_s.spaceConnects) {
            m_s.spaceConnects = false;
            saveSettingsSoon();
        }
        showAll();
        emit statusChanged();
    });
    connect(m_menu, &QMenu::aboutToShow, this, [this, scanNow, stop, folder, into, up, all, trash, cards, on, off] {
        const QString none = !server() ? QStringLiteral("Add a server on the Files page first.") : QString();
        const QString busy = m_scanning ? QStringLiteral("A scan is running.") : waits() ? QStringLiteral("It is being connected.") : m_moving ? m_doing + QStringLiteral(".") : QString();
        const QString no = none.isEmpty() ? busy : none;
        menus::setAvailable(scanNow, no.isEmpty(), no);
        menus::setAvailable(stop, m_scanning, QStringLiteral("No scan is running."));
        menus::setAvailable(folder, no.isEmpty(), no);
        const std::vector<quint32> now = chosen();
        const bool one = now.size() == 1 && m_tree && m_tree->at(now.front()).isFolder() && now.front() != m_map->root() && tab() == 0;
        menus::setAvailable(into, one, QStringLiteral("Choose a folder first."));
        menus::setAvailable(up, m_tree && m_map->root() != 0, QStringLiteral("The map shows all of it already."));
        menus::setAvailable(all, !now.empty(), QStringLiteral("Choose something first."));
        const QString kept = whyNoTrash(now);
        menus::setAvailable(trash, kept.isEmpty(), kept);
        const Dashboard* d = board(tab());
        cards->setChecked(d->customizing());
        menus::setAvailable(cards, !m_work->isHidden(), QStringLiteral("There is nothing to show yet: scan first."));
        menus::setAvailable(on, server() && !m_open && !m_connecting && !m_sample, none.isEmpty() ? QStringLiteral("Already connected.") : none);
        menus::setAvailable(off, m_open, QStringLiteral("Not connected."));
    });
    menus::releaseOnHide(m_menu);
}

// ---------------------------------------------------------------------------------------------------------------
// The server

const core::SshProfile* SpacePage::server() const
{
    for (const QString& name : {m_s.spaceServer, m_s.currentServer})
        for (const core::SshProfile& p : m_s.servers)
            if (!name.isEmpty() && p.name == name) return &p;
    return m_s.servers.isEmpty() ? nullptr : &m_s.servers.first();
}

QString SpacePage::home() const
{
    const core::SshProfile* p = server();
    if (!m_conn->home().isEmpty() && p && m_conn->profile().name == p->name) return m_conn->home();
    return !p ? QString() : p->user == QLatin1String("root") ? QStringLiteral("/root") : QStringLiteral("/home/") + p->user;
}

void SpacePage::serversChanged()
{
    if (m_sample) return;
    const QSignalBlocker quiet(m_servers);
    m_servers->clear();
    for (const core::SshProfile& p : m_s.servers) m_servers->addItem(p.name, p.name);
    ReadOnly::mark(m_servers);
    const core::SshProfile* p = server();
    if (p) m_servers->setCurrentIndex(m_servers->findData(p->name));
    if (m_open && (!p || p->name != m_conn->profile().name)) {   // removed or renamed
        stopScan();
        m_conn->close();
        m_open = false;
    }
    fillPlaces();
    loadKept();
    if ((m_asksSecret || m_firstTime) && !m_connecting) {
        m_asksSecret = m_firstTime = false;
        m_signedIn = true;
        m_error.clear();
        if (isVisible()) return connectNow(true);
    }
    showAll();
}

void SpacePage::connectNow(bool quiet)
{
    const core::SshProfile* chosen = server();
    if (!chosen || m_connecting || m_sample) return;
    const core::SshProfile p = *chosen;
    m_connecting = true;
    m_quiet = quiet;
    m_firstTime = m_asksSecret = m_signedIn = false;
    m_error.clear();
    showAll();
    emit statusChanged();
    if (quiet) {
        connectQuietly(m_conn, p, [this, p](bool ok, const QString& error) { connected(ok, error, p); });
        return;
    }
    connectServer(m_conn, p, this, [this, p](bool ok, const QString& error) { connected(ok, error, p); }, [this](const core::SshProfile& changed) {
        storeServer(m_s.servers, changed);
        saveSettingsSoon();
        emit serverEdited();
    }, true);
}

void SpacePage::connected(bool ok, const QString& error, const core::SshProfile& p)
{
    m_connecting = false;
    std::function<void()> then = std::exchange(m_then, {});
    const core::SshProfile* now = server();
    if (!ok && m_quiet && then && now && now->name == p.name && (error == notTrusted() || wantsSecret(p, error)))   // Scan was pressed meanwhile: now it may ask
        return withConnection(std::move(then));
    if (ok && (!now || now->name != p.name)) {   // another one was chosen meanwhile
        m_conn->close();
        showAll();
        return;
    }
    m_open = ok;
    if (!ok) {
        m_firstTime = error == notTrusted();
        m_asksSecret = wantsSecret(p, error);
        m_error = wasCancelled(error) ? QString() : error;
        if (then && m_tree && !m_error.isEmpty()) fail(m_error);
    } else {
        m_conn->clearStop();
        if (!m_s.spaceConnects || m_s.spaceServer != p.name) {
            m_s.spaceConnects = true;
            m_s.spaceServer = p.name;
            saveSettingsSoon();
        }
        lookAtDrives();
        if (then) then();
    }
    showAll();
    emit statusChanged();
}

void SpacePage::withConnection(std::function<void()> then)
{
    if (m_open && m_conn->isOpen()) return then();
    m_then = std::move(then);
    if (!m_connecting) return connectNow();
    showTop();
}

void SpacePage::lookAtDrives()
{
    const QString name = m_conn->profile().name;
    m_conn->run<QList<Drive>>([](core::SshSession& s) {
        QByteArray out;
        QString error;
        s.look(core::facts::drivesCommand(), &out, nullptr, nullptr, &error);
        return core::facts::parseDrives(QString::fromUtf8(out));
    }, [this, name](const QList<Drive>& drives) {
        const core::SshProfile* p = server();
        if (drives.isEmpty() || !p || p->name != name) return;
        m_drives = drives;
        m_drivesOf = name;
        fillPlaces();
        showTop();
    });
}

// ---------------------------------------------------------------------------------------------------------------
// The place

SpacePage::Place SpacePage::place() const
{
    const core::SshProfile* p = server();
    if (m_sample) return {m_tree->about().place, m_tree->about().title};
    if (p)
        for (const QString& line : m_s.spacePlaces) {
            const QStringList f = line.split(QLatin1Char('\t'));
            if (f.size() == 3 && f.at(0) == p->name && !f.at(1).isEmpty()) return {f.at(1), f.at(2)};
        }
    return {kWhole, QStringLiteral("Whole Server")};
}

void SpacePage::choosePlace(const QString& path, const QString& title)
{
    const core::SshProfile* p = server();
    if (!p || m_sample || path.isEmpty() || path == place().path) return;
    m_s.spacePlaces.removeIf([p](const QString& line) { return line.section(QLatin1Char('\t'), 0, 0) == p->name; });
    m_s.spacePlaces.prepend(QStringList{p->name, path, title}.join(QLatin1Char('\t')));
    saveSettingsSoon();
    fillPlaces();
    loadKept();
    showAll();
}

void SpacePage::showDrive(const QString& name, const QString& folder, const QString& title)
{
    if (m_bar->currentIndex() > 1) showTab(0);        // (Storage Cleanup is open)
    if (isBusy() || m_sample) return;                 // what runs goes on: the page shows it
    const int i = m_servers->findData(name);
    if (i < 0) return;
    if (i != m_servers->currentIndex()) {
        m_servers->setCurrentIndex(i);
        emit m_servers->activated(i);
    }
    choosePlace(folder, title);
}

void SpacePage::fillPlaces()
{
    const QSignalBlocker quiet(m_places);
    m_places->clear();
    if (!server() && !m_sample) return;
    const Place now = place();
    m_places->addItem(QStringLiteral("Whole Server"), kWhole);
    for (const Drive& d : std::as_const(m_drives)) {
        m_places->addItem(m_sample ? m_tree->about().title : d.title(), d.mount);
        const int i = m_places->count() - 1;
        m_places->setItemData(i, QStringLiteral("%1 free of %2").arg(fmt::size(d.free), fmt::size(d.total)), kDetailRole);
        m_places->setItemData(i, d.mount, Qt::ToolTipRole);
    }
    if (const core::SshProfile* p = m_sample ? nullptr : server()) {
        const QStringList all = p->mediaPaths();
        for (const core::MediaFolder& m : p->media()) {
            if (m_places->findData(m.path) >= 0) continue;            // (a whole drive)
            m_places->addItem(core::mediafolders::title(m.path, all), m.path);
            m_places->setItemData(m_places->count() - 1, core::mediafolders::holdsText(m.holds), kDetailRole);
            m_places->setItemData(m_places->count() - 1, m.path, Qt::ToolTipRole);
        }
    }
    if (m_places->findData(now.path) < 0) {   // a folder, or a drive while it isn't known yet
        m_places->addItem(now.title, now.path);
        m_places->setItemData(m_places->count() - 1, now.path, Qt::ToolTipRole);
    }
    m_places->insertSeparator(m_places->count());
    m_places->addItem(QStringLiteral("Choose Folder…"));
    m_places->setItemData(m_places->count() - 1, true, kFolderRole);
    m_places->setCurrentIndex(m_places->findData(now.path));
    m_places->setToolTip(now.path == kWhole ? QStringLiteral("All drives of the server.") : now.path);
    int wide = 0;
    for (int i = 0; i < m_places->count(); ++i) {
        const QString more = m_places->itemData(i, kDetailRole).toString();
        wide = qMax(wide, m_places->fontMetrics().horizontalAdvance(m_places->itemText(i)) + (more.isEmpty() ? 0 : 28 + m_places->fontMetrics().horizontalAdvance(more)));
    }
    m_places->view()->setMinimumWidth(wide + 44);
}

void SpacePage::chooseFolder()
{
    if (!server() || m_sample || m_scanning) return;
    withConnection([this] {
        const Place now = place();
        FolderDialog d(m_conn, now.path == kWhole ? home() : now.path, this);
        if (d.exec() != QDialog::Accepted || !d.chosen().startsWith(QLatin1Char('/'))) return;
        QString title = d.chosen();
        for (const Drive& one : std::as_const(m_drives))
            if (one.mount == title) title = one.title();
        choosePlace(d.chosen(), title);
    });
}

// ---------------------------------------------------------------------------------------------------------------
// The scan

void SpacePage::scan()
{
    if (!server() || m_scanning || waits() || m_moving || m_sample) return;
    if (!m_open || !m_conn->isOpen()) {
        m_open = false;
        return withConnection([this] { scan(); });
    }
    untell();
    const Place what = place();
    const QString name = server()->name;
    m_scanning = true;
    m_stopScan = std::make_shared<std::atomic_bool>(false);
    m_found = std::make_shared<std::atomic<qint64>>(0);
    m_since.start();
    m_tick.start();
    reportJob();
    showAll();
    emit statusChanged();
    m_conn->clearStop();
    m_conn->run<Scan>([what, name, stop = m_stopScan, found = m_found](core::SshSession& s) {
        Scan r;
        QByteArray out, err;
        QString error;
        int code = 0;
        QElapsedTimer clock;
        clock.start();
        const auto stopped = [&stop] { return stop->load(); };
        if (!s.look(core::facts::drivesCommand(), &out, nullptr, nullptr, &error, stopped)) {
            r.stopped = *stop;
            r.lost = !r.stopped;
            r.error = error;
            return r;
        }
        r.drives = core::facts::parseDrives(QString::fromUtf8(out));
        QStringList from{what.path};
        if (what.path == kWhole) {
            from = {QStringLiteral("/")};
            for (const Drive& d : std::as_const(r.drives))
                if (!from.contains(d.mount)) from << d.mount;
        }
        out.clear();
        Reader reader(from);
        const bool ok = s.look(scanCommand(from), &out, &err, &code, &error, [&] {
            reader.feed(out);
            out.truncate(0);
            *found = reader.files();
            return stop->load();
        });
        r.stopped = *stop;
        r.lost = !ok && !r.stopped;
        r.error = error;
        if (!ok) return r;
        reader.feed(out);
        Tree t = reader.finish(err);
        if (t.isEmpty() || code > 1) {
            r.error = t.isEmpty() ? whyNoScan(err, what.path == kWhole ? QStringList{QStringLiteral("/"), QString()} : from) : QStringLiteral("The server ended the scan before it was done (exit code %1).").arg(code);
            return r;
        }
        About a = t.about();
        a.server = name;
        a.place = what.path;
        a.title = what.title;
        a.when = QDateTime::currentMSecsSinceEpoch();
        a.seconds = int(clock.elapsed() / 1000);
        if (what.path == kWhole) {
            for (const Drive& d : std::as_const(r.drives)) {
                a.total += d.total;
                a.free += d.free;
            }
        } else if (const int d = core::facts::driveOf(r.drives, what.path); d >= 0) {
            a.total = r.drives.at(d).total;
            a.free = r.drives.at(d).free;
        }
        t.setAbout(a);
        r.tree = std::make_shared<const Tree>(std::move(t));
        return r;
    }, [this](const Scan& r) { scanned(r); });
}

// The place can't be changed while it is scanned. How many files there are is known at its end only: no share.
void SpacePage::reportJob()
{
    if (!m_scanning || !server()) return;
    const Place what = place();
    const QString name = server()->name;
    Jobs::Job j;
    j.id = QStringLiteral("space/%1/%2").arg(name, what.path);
    j.page = key();
    j.icon = QStringLiteral("space");
    j.title = QStringLiteral("Storage Analyzer");
    j.detail = QStringLiteral("Scanning %1").arg(what.path == kWhole ? name : what.title);
    if (*m_found > 0) j.detail += QStringLiteral(", %1").arg(fmt::countOf(*m_found, QStringLiteral("file"), QStringLiteral("files")));
    j.stop = [this] { stopScan(); };
    j.stopTip = QStringLiteral("Stop. The last scan stays as it is.");
    j.again = [this, name, path = what.path] {
        emit Jobs::it()->wanted(key(), QString(), QString());
        if (server() && server()->name == name && place().path == path) scan();
    };
    Jobs::it()->set(this, j);
}

void SpacePage::stopScan()
{
    if (!m_scanning || !m_stopScan) return;
    *m_stopScan = true;
    showTop();
    // A server that doesn't answer any more isn't waited for: the connection is cut, and made again by the next scan.
    QTimer::singleShot(3000, this, [this, mine = m_stopScan] {
        if (!m_scanning || mine != m_stopScan) return;
        m_open = false;
        m_conn->cut();
    });
}

void SpacePage::scanned(const Scan& r)
{
    m_scanning = false;
    m_tick.stop();
    if (!r.drives.isEmpty()) {
        m_drives = r.drives;
        fillPlaces();
    }
    if (r.lost) {   // the server is away: the next Scan connects again
        m_conn->close();
        m_open = false;
    }
    const QString before = m_tree ? QStringLiteral(" What is shown is from the scan before.") : QString();
    const QString job = server() ? QStringLiteral("space/%1/%2").arg(server()->name, place().path) : QString();
    if (r.stopped) Jobs::it()->drop(job);
    else if (!r.tree) Jobs::it()->failed(job, r.lost ? QStringLiteral("The connection was lost during the scan.") : r.error, QStringLiteral("The scan of %1 didn't work").arg(place().path == kWhole && server() ? server()->name : place().title));
    else Jobs::it()->done(job, QStringLiteral("%1 scanned, %2").arg(place().path == kWhole && server() ? server()->name : r.tree->about().title, fmt::countOf(r.tree->root().files, QStringLiteral("file"), QStringLiteral("files"))));
    if (r.stopped) {
        tell(QStringLiteral("The scan was stopped.") + before);
    } else if (!r.tree) {
        m_error = r.lost ? QStringLiteral("The connection was lost during the scan.") : r.error;
        if (m_tree) fail(m_error + before);
    } else {
        const bool same = m_tree && m_tree->about().server == r.tree->about().server && m_tree->about().place == r.tree->about().place;
        const QStringList open = same ? m_folderRows->openPaths() : QStringList();
        const QString at = same && m_chosen != kNone ? m_tree->path(m_chosen) : QString(), root = same ? m_tree->path(m_map->root()) : QString();
        ++m_loadNumber;
        m_loading = false;
        m_error.clear();
        setTree(r.tree, false);
        if (same) {
            m_folderRows->openThese(open);
            if (const quint32 n = m_tree->find(root); n != kNone && n) m_map->setRoot(n);
            if (const quint32 n = m_tree->find(at); n != kNone) choose(n, nullptr);
        }
        keep();
        tell(QStringLiteral("%1 scanned: %2 in %3.").arg(r.tree->about().title, fmt::countOf(r.tree->root().files, QStringLiteral("file"), QStringLiteral("files")),
                                                         r.tree->about().seconds < 60 ? fmt::countOf(qMax(1, r.tree->about().seconds), QStringLiteral("second"), QStringLiteral("seconds")) : clockText(r.tree->about().seconds * 1000LL)),
             QStringLiteral("ok"));
    }
    showAll();
    emit statusChanged();
}

// ---------------------------------------------------------------------------------------------------------------
// Kept on this PC

void SpacePage::loadKept()
{
    const core::SshProfile* p = server();
    const Place what = place();
    if (m_tree && p && m_tree->about().server == p->name && m_tree->about().place == what.path) return;
    const quint64 number = ++m_loadNumber;
    setTree(nullptr, false);
    m_loading = false;
    if (!p) return;
    const QString file = QDir(keptFolder()).filePath(keptName(p->name, what.path));
    if (!QFileInfo::exists(file)) return;
    m_loading = true;
    QThreadPool::globalInstance()->start([self = QPointer<SpacePage>(this), file, number] {
        TreePtr t;
        {
            const QMutexLocker lock(&keeping());
            QFile f(file);
            if (f.open(QIODevice::ReadOnly)) t = std::make_shared<const Tree>(load(&f));
        }
        QMetaObject::invokeMethod(qApp, [self, t, number] {
            if (!self || self->m_loadNumber != number) return;
            self->m_loading = false;
            if (t && !t->isEmpty()) self->setTree(t, false);
            self->showAll();
        }, Qt::QueuedConnection);
    });
}

void SpacePage::keep()
{
    if (m_sample || !m_tree) return;
    QThreadPool::globalInstance()->start([tree = m_tree, folder = keptFolder()] {
        const QMutexLocker lock(&keeping());
        if (!QDir().mkpath(folder)) return;
        const QString name = QDir(folder).filePath(keptName(tree->about().server, tree->about().place));
        {
            QFile there(name);   // a newer one was written meanwhile
            if (there.open(QIODevice::ReadOnly) && loadAbout(&there).when > tree->about().when) return;
        }
        QSaveFile f(name);
        if (!f.open(QIODevice::WriteOnly) || !save(*tree, &f) || !f.commit()) return;
        const QFileInfoList all = QDir(folder).entryInfoList({QStringLiteral("*.space")}, QDir::Files, QDir::Time);   // the newest first
        for (qsizetype i = 12; i < all.size(); ++i) QFile::remove(all.at(i).filePath());
    });
}

void SpacePage::setTree(const TreePtr& t, bool same)
{
    m_tree = t;
    if (!same) m_colors = t ? SpaceColors(*t) : SpaceColors();
    m_choosing = true;
    const quint32 chosen = m_chosen;
    if (same) m_folderRows->setSame(t);
    else m_folderRows->setTree(t);
    const int lit = same ? m_map->lit() : -1;
    m_typeRows->set(t, m_colors);
    quint32 root = same ? m_map->root() : 0;
    while (t && root && !t->isThere(root)) root = t->at(root).parent;
    m_map->setTree(t, m_colors, root);
    m_choosing = false;
    if (const int row = m_typeRows->rowOf(lit); row >= 0) m_types->selectRow(row);
    else m_map->setLit(-1);
    m_chosen = kNone;
    if (same && chosen != kNone && t && t->isThere(chosen)) choose(chosen, nullptr);
    else m_folders->clearSelection();

    const QString had = same ? m_only->currentText() : QString();
    m_only->clear();
    m_only->addItem(QStringLiteral("All File Types"), -1);
    if (t)
        for (quint16 type : t->typesBySize()) m_only->addItem(spacelist::endingText(t->types()[type].ending), int(type));
    m_only->setCurrentIndex(qMax(0, m_only->findText(had)));
    if (!same) {
        const QSignalBlocker quiet(m_filter);
        m_filter->clear();
        m_fileRows->set(t, m_colors, {});
    }
    findFiles();
    showHead();
    showBottom();
}

void SpacePage::findFiles()
{
    const quint64 number = ++m_findNumber;
    m_findTimer.stop();
    if (!m_tree) {
        m_biggest = {};
        m_fileRows->set(nullptr, m_colors, {});
        m_filesHead->set({}, {});
        m_noFiles->show({}, false);
        return;
    }
    Wanted w;
    w.text = m_filter->text();
    w.type = m_only->currentData().toInt();
    QThreadPool::globalInstance()->start([self = QPointer<SpacePage>(this), tree = m_tree, w, number] {
        const Biggest b = biggest(*tree, w);
        QMetaObject::invokeMethod(qApp, [self, tree, w, b, number] {
            if (!self || self->m_findNumber != number || self->m_tree != tree) return;
            self->m_biggest = b;
            self->m_fileRows->set(tree, self->m_colors, b);
            const bool all = w.text.trimmed().isEmpty() && w.type < 0;
            const QString files = fmt::countOf(b.matching, QStringLiteral("file"), QStringLiteral("files"));
            const qsizetype shown = qsizetype(b.files.size());
            self->m_filesHead->set({}, shown < b.matching ? QStringLiteral("The %1 biggest of %2%3").arg(fmt::count(shown), files, all ? QString() : QStringLiteral(" that match"))
                                       : all ? QStringLiteral("All %1").arg(files) : b.matching == 1 ? QStringLiteral("1 file matches") : QStringLiteral("%1 match").arg(files));
            self->m_noFiles->show(all ? QStringLiteral("There are no files here.") : QStringLiteral("No File Matches\nOther words, or All File Types, may find it."), b.files.empty());
        }, Qt::QueuedConnection);
    });
}

// ---------------------------------------------------------------------------------------------------------------
// Choosing

void SpacePage::choose(quint32 node, QObject* from)
{
    if (m_choosing) return;
    m_choosing = true;
    m_chosen = node;
    if (m_tree && node != kNone && !m_tree->isIn(node, m_map->root())) m_map->setRoot(0);
    m_map->setChosen(node);
    if (from != m_folders) {
        if (node == kNone) {
            m_folders->clearSelection();
        } else if (const int row = m_folderRows->reveal(node); row >= 0) {
            const QModelIndex i = m_folderRows->index(row, 0);
            m_folders->selectionModel()->setCurrentIndex(i, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
            m_folders->scrollTo(i);
        }
    }
    m_choosing = false;
    showHead();
    showBottom();
}

std::vector<quint32> SpacePage::chosen() const
{
    std::vector<quint32> out;
    if (!m_tree) return out;
    if (tab() == 1) {
        out = m_fileRows->ticked();
        if (out.empty())
            for (const QModelIndex& i : m_files->selectionModel()->selectedRows()) out.push_back(m_fileRows->node(i.row()));
        return out;
    }
    for (const QModelIndex& i : m_folders->selectionModel()->selectedRows()) out.push_back(m_folderRows->node(i.row()));
    // What is in a folder that is chosen too goes with it.
    std::sort(out.begin(), out.end());
    std::vector<quint32> tops;
    for (quint32 n : out)
        if (std::none_of(tops.begin(), tops.end(), [&](quint32 t) { return m_tree->isIn(n, t); })) tops.push_back(n);
    return tops;
}

void SpacePage::goInto(quint32 folder)
{
    if (!m_tree || folder >= m_tree->size() || !m_tree->at(folder).isFolder() || !m_tree->isThere(folder)) return;
    m_map->setRoot(folder);
    choose(folder, nullptr);
    if (const int row = m_folderRows->rowOf(folder); row >= 0) m_folderRows->setOpen(row, true);
}

void SpacePage::goUp()
{
    if (!m_tree || !m_map->root()) return;
    const quint32 was = m_map->root();
    m_map->setRoot(m_tree->at(was).parent);
    choose(was, nullptr);
}

QString SpacePage::nameOf(quint32 node) const
{
    return spacelist::shownName(node || m_tree->about().title.isEmpty() ? m_tree->name(node) : m_tree->about().title);
}

QString SpacePage::named(const std::vector<quint32>& nodes) const
{
    if (nodes.size() == 1) return nameOf(nodes.front());
    const bool files = std::none_of(nodes.begin(), nodes.end(), [this](quint32 n) { return m_tree->at(n).isFolder(); });
    return fmt::countOf(qint64(nodes.size()), QStringLiteral("item"), files ? QStringLiteral("files") : QStringLiteral("items"));
}

QString SpacePage::placeOnServer() const
{
    return !m_tree ? QString() : QStringLiteral("%1 on %2").arg(m_tree->about().title, m_tree->about().server);
}

// ---------------------------------------------------------------------------------------------------------------
// The commands

bool SpacePage::commandKey(QKeyEvent* e, bool tryOnly)
{
    const auto is = [e](Qt::KeyboardModifiers m, std::initializer_list<int> keys) {
        return (e->modifiers() & ~Qt::KeypadModifier) == m && std::find(keys.begin(), keys.end(), e->key()) != keys.end();
    };
    QString what;
    if (is(Qt::NoModifier, {Qt::Key_Delete})) what = QStringLiteral("trash");
    else if (is(Qt::AltModifier, {Qt::Key_Return, Qt::Key_Enter})) what = QStringLiteral("properties");
    else if (is(Qt::ControlModifier | Qt::ShiftModifier, {Qt::Key_C})) what = QStringLiteral("copy");
    else if (tab() == 0 && is(Qt::NoModifier, {Qt::Key_Return, Qt::Key_Enter})) what = QStringLiteral("into");
    else if (tab() == 0 && is(Qt::NoModifier, {Qt::Key_Backspace})) what = QStringLiteral("up");
    else return false;
    if (!tryOnly) run(what);
    return true;
}

void SpacePage::run(const QString& what)
{
    if (what == QLatin1String("up")) return goUp();
    const std::vector<quint32> nodes = chosen();
    if (nodes.empty()) return;
    if (what == QLatin1String("into")) goInto(nodes.front());
    else if (what == QLatin1String("show")) emit filesWanted(m_tree->about().server, m_tree->path(nodes.front()));
    else if (what == QLatin1String("copy")) {
        QStringList paths;
        for (quint32 n : nodes) paths << m_tree->path(n);
        QApplication::clipboard()->setText(paths.join(QLatin1Char('\n')));
        tell(nodes.size() == 1 ? QStringLiteral("The path is copied.") : QStringLiteral("%1 paths are copied.").arg(nodes.size()), QStringLiteral("ok"));
    } else if (what == QLatin1String("properties")) showProperties(nodes);
    else if (what == QLatin1String("trash")) moveToTrash(nodes);
}

QMenu* SpacePage::menuFor(const std::vector<quint32>& nodes)
{
    auto* m = new PopMenu(this);
    const bool one = nodes.size() == 1, folder = one && m_tree->at(nodes.front()).isFolder(), files = tab() == 1;
    QAction* show = m->add(QStringLiteral("folder"), QStringLiteral("Show in Files"), [this, nodes] { emit filesWanted(m_tree->about().server, m_tree->path(nodes.front())); });
    menus::setAvailable(show, one, QStringLiteral("Only one at a time."));
    if (!files) {
        QAction* into = m->add(QStringLiteral("into"), QStringLiteral("Go Into"), [this, nodes] { goInto(nodes.front()); }, QKeySequence(Qt::Key_Return));
        menus::setAvailable(into, folder && nodes.front() != m_map->root(), folder ? QStringLiteral("The map shows this folder already.") : QStringLiteral("Only a folder can be gone into."));
        QAction* up = m->add(QStringLiteral("up"), QStringLiteral("Go Up"), [this] { goUp(); }, QKeySequence(Qt::Key_Backspace));
        menus::setAvailable(up, m_map->root() != 0, QStringLiteral("The map shows all of it already."));
    }
    m->addSeparator();
    m->add(QStringLiteral("link"), one ? QStringLiteral("Copy Path") : QStringLiteral("Copy Paths"), [this, nodes] {
        QStringList paths;
        for (quint32 n : nodes) paths << m_tree->path(n);
        QApplication::clipboard()->setText(paths.join(QLatin1Char('\n')));
    }, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_C));
    QAction* props = m->add(QStringLiteral("info"), QStringLiteral("Properties"), [this, nodes] { showProperties(nodes); }, QKeySequence(Qt::ALT | Qt::Key_Return));
    menus::setAvailable(props, !m_scanning && !m_sample, m_sample ? QStringLiteral("This is a made-up server.") : QStringLiteral("A scan is running: when it is done, or stopped."));
    m->addSeparator();
    QAction* trash = m->add(QStringLiteral("trash"), QStringLiteral("Move to Trash…"), [this, nodes] { moveToTrash(nodes); }, QKeySequence(Qt::Key_Delete), true);
    const QString no = whyNoTrash(nodes);
    menus::setAvailable(trash, no.isEmpty(), no);
    return m;
}

QString SpacePage::whyNoTrash(const std::vector<quint32>& nodes) const
{
    if (!m_tree || nodes.empty()) return QStringLiteral("Choose something first.");
    const QString locked = ReadOnly::why(m_tree->about().server);
    if (!locked.isEmpty()) return locked;
    if (m_scanning) return QStringLiteral("A scan is running: when it is done, or stopped.");
    if (m_moving || m_changing) return QStringLiteral("Something is being moved right now.");
    const core::SshProfile* p = server();
    const QString own = home();
    const QStringList media = p ? p->mediaPaths() : QStringList();
    for (quint32 n : nodes) {
        const QString path = m_tree->path(n), name = nameOf(n);
        if (!m_tree->isThere(n)) return QStringLiteral("It isn't there any more.");
        if (!n && nodes.size() == 1) return QStringLiteral("This is the whole place that was scanned.");
        if (m_tree->at(n).flags & IsOdd) return QStringLiteral("The name of %1 has signs in it that can't be sent to the server.").arg(name);
        for (const QString& part : {QStringLiteral("/.Trash-"), QStringLiteral("/.Trash/"), QStringLiteral("/.local/share/Trash")})
            if ((path + QLatin1Char('/')).contains(part)) return QStringLiteral("%1 is in the Trash already. The Files page empties it, or puts it back.").arg(name);
        if (path == own || isBelow(own, path)) return QStringLiteral("The home folder is in %1.").arg(path).replace(QStringLiteral("is in %1.").arg(own), QStringLiteral("itself stays where it is."));
        for (const QString& m : media)
            if (path == m || isBelow(m, path)) return path == m ? QStringLiteral("The media folder itself stays where it is.") : QStringLiteral("The media folder %1 is in %2.").arg(m, path);
        if (std::any_of(m_drives.begin(), m_drives.end(), [&](const Drive& d) { return d.mount == path || isBelow(d.mount, path); })) return QStringLiteral("%1 is a drive, not a folder on one.").arg(name);
        if (isBelow(path, own) || std::any_of(media.cbegin(), media.cend(), [&path](const QString& m) { return isBelow(path, m); })) continue;
        const QString top = path.section(QLatin1Char('/'), 1, 1);
        if (isSystemFolder(top)) return QStringLiteral("%1 belongs to the server's system and stays where it is.").arg(name);
        if (path.count(QLatin1Char('/')) < 2) return QStringLiteral("%1 is at the very top of the server and stays where it is.").arg(name);
    }
    return {};
}

void SpacePage::moveToTrash(const std::vector<quint32>& nodes)
{
    if (const QString no = whyNoTrash(nodes); !no.isEmpty() || m_sample) {
        tell(m_sample && no.isEmpty() ? QStringLiteral("This is a made-up server.") : no, QStringLiteral("warn"));
        return;
    }
    withConnection([this, nodes, tree = m_tree] {
        if (tree != m_tree) return;                               // another place was chosen meanwhile
        QStringList paths;
        qint64 bytes = 0, files = 0;
        for (quint32 n : nodes) {
            paths << m_tree->path(n);
            bytes += m_tree->at(n).size;
            files += m_tree->at(n).isFolder() ? m_tree->at(n).files : 1;
        }
        if (const QString no = whyNoTrash(nodes); !no.isEmpty()) return tell(no, QStringLiteral("warn"));   // (the drives are known now)
        if (const QString held = m_held ? m_held(m_tree->about().server, paths) : QString(); !held.isEmpty()) return tell(held, QStringLiteral("warn"));
        const QString what = named(nodes);
        QString more;
        if (nodes.size() > 1) {
            for (size_t i = 0; i < nodes.size() && i < 5; ++i) more += QStringLiteral("%1 (%2)\n").arg(nameOf(nodes[i]), fmt::size(m_tree->at(nodes[i]).size));
            if (nodes.size() > 5) more += QStringLiteral("and %1 more\n").arg(fmt::count(qint64(nodes.size()) - 5));
            more += QLatin1Char('\n');
        }
        more += nodes.size() == 1 && !m_tree->at(nodes.front()).isFolder() ? QStringLiteral("%1 in %2.").arg(fmt::size(bytes), m_tree->folderOf(nodes.front()))
                                                                          : QStringLiteral("%1 in %2.").arg(fmt::size(bytes), fmt::countOf(files, QStringLiteral("file"), QStringLiteral("files")));
        more += QStringLiteral(" It can be put back: with Undo, or from the Trash on the Files page. The room on the drive is free once the Trash is emptied.");
        m_question = QStringLiteral("Move %1 to the Trash?").arg(what) + QLatin1Char('\n') + more;
        const bool yes = m_answer ? *m_answer : asks::sure(this, {QStringLiteral("Move %1 to the Trash?").arg(what), more, QStringLiteral("Move to Trash"), false, QStringLiteral("Move to Trash")});
        if (!yes || tree != m_tree || m_moving) return;
        m_moving = true;
        m_doing = QStringLiteral("Moving %1 to the Trash").arg(what);
        showBottom();
        emit statusChanged();
        struct Moved {
            QByteArray out, err;
            QString error;
            int code = -1;
        };
        m_conn->clearStop();
        m_conn->run<Moved>([paths](core::SshSession& s) {
            Moved r;
            s.exec(remote::stoppable(remote::trashCommand(paths)), &r.out, &r.err, &r.code, &r.error);
            return r;
        }, [this, nodes, paths, what, tree](const Moved& r) {
            m_moving = false;
            m_doing.clear();
            const remote::Trashed t = remote::parseTrashed(QString::fromUtf8(r.out));
            std::vector<quint32> gone;
            for (const remote::TrashItem& one : t.moved)
                for (size_t i = 0; i < nodes.size(); ++i)
                    if (paths.at(qsizetype(i)) == one.originalPath) gone.push_back(nodes[i]);
            QString wrong;
            if (!t.stayed.isEmpty()) wrong = QStringLiteral("Its drive has no Trash, and none could be made there. The Files page can copy it to another drive's Trash.");
            else if (gone.size() < nodes.size()) {
                wrong = !r.error.isEmpty() ? r.error : remote::plainWhy(QString::fromUtf8(r.err).trimmed().section(QLatin1Char('\n'), 0, 0));
                if (wrong.isEmpty()) wrong = QStringLiteral("The server gave no reason (exit code %1).").arg(r.code);
            }
            if (tree == m_tree && !gone.empty()) change(gone, true);
            if (!wrong.isEmpty()) {
                fail(gone.empty() ? QStringLiteral("Couldn't move %1 to the Trash. %2").arg(what, wrong)
                                  : QStringLiteral("Moved %1 of %2 to the Trash. %3").arg(gone.size()).arg(nodes.size()).arg(wrong));
            } else {
                tell(QStringLiteral("Moved %1 to the Trash.").arg(what), QStringLiteral("ok"), QStringLiteral("Undo"), [this, items = t.moved, gone, what] { undoTrash(items, gone, what); });
            }
            showBottom();
            emit statusChanged();
        });
    });
}

void SpacePage::undoTrash(const QList<remote::TrashItem>& items, const std::vector<quint32>& nodes, const QString& what)
{
    const TreePtr tree = m_tree;
    if (!tree || m_moving) return;
    withConnection([this, items, nodes, what] {
        m_moving = true;
        m_doing = QStringLiteral("Putting %1 back").arg(what);
        showBottom();
        struct Back {
            QByteArray err;
            QString error;
            int code = -1;
        };
        const QString server = m_tree ? m_tree->about().server : QString(), place = m_tree ? m_tree->about().place : QString();
        const qint64 when = m_tree ? m_tree->about().when : 0;
        m_conn->clearStop();
        m_conn->run<Back>([items](core::SshSession& s) {
            Back r;
            s.exec(remote::stoppable(remote::restoreCommand(items)), nullptr, &r.err, &r.code, &r.error);
            return r;
        }, [this, nodes, what, server, place, when](const Back& r) {
            m_moving = false;
            m_doing.clear();
            if (r.code != 0) {
                const QString why = !r.error.isEmpty() ? r.error : remote::plainWhy(QString::fromUtf8(r.err).trimmed().section(QLatin1Char('\n'), 0, 0));
                fail(QStringLiteral("Couldn't put %1 back. %2 It is still in the Trash, on the Files page.").arg(what, why));
            } else {
                // (Its numbers are only good in the scan that they are from.)
                if (m_tree && m_tree->about().server == server && m_tree->about().place == place && m_tree->about().when == when) change(nodes, false);
                tell(QStringLiteral("%1 is back where it was.").arg(what), QStringLiteral("ok"));
            }
            showBottom();
            emit statusChanged();
        });
    });
}

// The sums without what went to the Trash, or with it again: worked out by another thread.
void SpacePage::change(const std::vector<quint32>& nodes, bool gone)
{
    m_changing = true;
    QThreadPool::globalInstance()->start([self = QPointer<SpacePage>(this), tree = m_tree, nodes, gone] {
        const TreePtr t = std::make_shared<const Tree>(gone ? tree->without(nodes) : tree->with(nodes));
        QMetaObject::invokeMethod(qApp, [self, tree, t, nodes, gone] {
            if (!self) return;
            self->m_changing = false;
            if (self->m_tree != tree) return self->showBottom();
            quint32 next = kNone;                                 // chosen afterwards: the folder it was in
            if (gone && self->m_chosen != kNone && !t->isThere(self->m_chosen)) {
                next = self->m_chosen;
                while (next && !t->isThere(next)) next = t->at(next).parent;
            }
            self->setTree(t, true);
            if (next != kNone) self->choose(next, nullptr);
            else if (!gone && nodes.size() == 1) self->choose(nodes.front(), nullptr);
            self->keep();
            self->showBottom();
        }, Qt::QueuedConnection);
    });
}

void SpacePage::showProperties(const std::vector<quint32>& nodes)
{
    if (!m_tree || nodes.empty() || m_sample || m_scanning) return;
    withConnection([this, nodes, tree = m_tree] {
        if (tree != m_tree) return;
        QList<core::RemoteEntry> items;
        QStringList paths;
        for (quint32 n : nodes) {
            core::RemoteEntry e;
            e.name = m_tree->name(n);
            e.isDir = m_tree->at(n).isFolder();
            e.isLink = m_tree->at(n).flags & IsLink;
            e.size = m_tree->at(n).size;
            e.modified = QDateTime::fromSecsSinceEpoch(m_tree->at(n).modified);
            items << e;
            paths << m_tree->path(n);
        }
        RemoteProperties d(items, m_tree->folderOf(nodes.front()), this);
        const QPointer<RemoteProperties> open(&d);
        m_conn->run<QString>([paths](core::SshSession& s) {
            QByteArray out;
            int code = 0;
            QString error;
            s.look(remote::propsCommand(paths), &out, nullptr, &code, &error);
            return QString::fromUtf8(out);
        }, [open](const QString& out) {
            if (open) open->setProps(remote::parseProps(out));
        });
        const QString locked = ReadOnly::why(m_tree->about().server);
        d.setReadOnly(!locked.isEmpty() ? locked : QStringLiteral("Rights and owners are changed on the Files page."));
        d.exec();
    });
}

// ---------------------------------------------------------------------------------------------------------------
// What is shown

void SpacePage::showHead()
{
    const Block* b = m_map->block(m_map->hovered());
    quint32 n = b ? b->node : m_chosen != kNone ? m_chosen : m_map->root();
    if (!m_tree) return m_mapHead->set({}, {});
    if (n >= m_tree->size()) n = 0;
    if (b && b->kind == Block::Small) {
        qint64 bytes = 0;
        const quint32* end = m_tree->end(n);
        for (const quint32* k = end - std::min<qptrdiff>(b->count, end - m_tree->begin(n)); k < end; ++k) bytes += m_tree->at(*k).size;
        m_mapHead->set(m_tree->path(n), QStringLiteral("%1 small items, %2 together").arg(fmt::count(b->count), fmt::size(bytes)));
    } else {
        m_mapHead->set(spacelist::shownName(m_tree->path(n)), fmt::size(m_tree->at(n).size));
    }
    m_treeBoard->grid()->setLink(QStringLiteral("map"), m_map->root() ? QStringLiteral("Go Up") : QString());
    if (QToolButton* up = m_treeBoard->grid()->link(QStringLiteral("map"))) up->setToolTip(QStringLiteral("The map shows the folder around this one again (Backspace)."));
}

void SpacePage::showTop()
{
    const bool there = server() || m_sample;
    m_servers->setVisible(there);
    m_places->setVisible(there);
    m_scan->setVisible(there);
    const QString busy = QStringLiteral("A scan is running: when it is done, or stopped.");
    menus::setAvailable(m_servers, !m_scanning && !m_moving, m_moving ? QStringLiteral("Something is being moved right now.") : busy);
    menus::setAvailable(m_places, !m_scanning && !m_moving, m_moving ? QStringLiteral("Something is being moved right now.") : busy);
    const bool stopping = m_scanning && m_stopScan && *m_stopScan;
    m_scan->setText(m_scanning ? QStringLiteral("Stop") : QStringLiteral("Scan"));
    if (const QString look = m_scanning ? QString() : QStringLiteral("primary"); m_scan->objectName() != look) {
        m_scan->setObjectName(look);
        m_scan->style()->unpolish(m_scan);
        m_scan->style()->polish(m_scan);
    }
    m_scan->setEnabled(!stopping && !waits() && !m_moving);
    m_scan->setToolTip(m_scanning ? QStringLiteral("Ends the scan. The last one stays as it is.") : waits() ? QStringLiteral("It is being connected.")
                                  : QStringLiteral("Adds up every file in %1. It only reads: nothing on the server is changed.").arg(place().path == kWhole ? QStringLiteral("all drives") : place().title));
    QString age;
    if (waits()) age = QStringLiteral("Connecting…");
    else if (stopping) age = QStringLiteral("Stopping…");
    else if (m_scanning) age = QStringLiteral("%1  ·  %2").arg(fmt::countOf(*m_found, QStringLiteral("file"), QStringLiteral("files")), clockText(m_since.elapsed()));
    else if (m_tree) age = m_sample ? QStringLiteral("Scanned 3 minutes ago") : ageText(m_tree->about().when);
    m_age->setText(age);
    m_age->setToolTip(m_tree && !m_scanning && !waits() && !m_sample ? QLocale::system().toString(QDateTime::fromMSecsSinceEpoch(m_tree->about().when), QLocale::ShortFormat) : QString());
    const int closed = m_tree && !m_scanning ? m_tree->about().closedCount : 0;
    m_closed->setVisible(closed > 0);
    m_closed->setText(QStringLiteral("%1 couldn't be read").arg(fmt::countOf(closed, QStringLiteral("folder"), QStringLiteral("folders"))));

    // The drive as it is now, or as it was at the scan.
    const Place what = there ? place() : Place{};
    qint64 total = 0, free = 0;
    if (m_drives.isEmpty() || m_sample) {
        if (m_tree) {
            total = m_tree->about().total;
            free = m_tree->about().free;
        }
    } else if (what.path == kWhole) {
        for (const Drive& d : std::as_const(m_drives)) {
            total += d.total;
            free += d.free;
        }
    } else if (const int d = core::facts::driveOf(m_drives, what.path); d >= 0) {
        total = m_drives.at(d).total;
        free = m_drives.at(d).free;
    }
    m_room->setProperty("known", total > 0);
    m_room->set(total > 0 ? double(total - free) / double(total) : 0);
    m_used->setText(QStringLiteral("%1 used").arg(fmt::size(total - free)));
    m_free->setText(QStringLiteral("%1 free").arg(fmt::size(free)));
    m_total->setText(QStringLiteral("of %1").arg(fmt::size(total)));
    m_room->setToolTip(QStringLiteral("%1 of %2 used, %3 free").arg(fmt::size(total - free), fmt::size(total), fmt::size(free)));
    fitTop();
}

// In a narrow window the words around the bar go first, then the bar; how much is free stays longest.
void SpacePage::fitTop()
{
    const bool known = m_room->property("known").toBool();
    int room = width() - 24 - 28 - 30;
    for (const QWidget* w : QList<QWidget*>{m_servers, m_places, m_scan, m_closed})
        if (!w->isHidden()) room -= w->sizeHint().width() + 10;
    room -= m_age->text().isEmpty() ? 0 : m_age->sizeHint().width() + 10;
    const auto takes = [&room, known](QWidget* w, int wide) {
        const bool fits = known && room >= wide + 10;
        w->setVisible(fits);
        if (fits) room -= wide + 10;
        return fits;
    };
    takes(m_free, m_free->sizeHint().width());
    takes(m_room, 90);
    takes(m_used, m_used->sizeHint().width());
    takes(m_total, m_total->sizeHint().width());
}

void SpacePage::showAll()
{
    showTop();
    m_work->setVisible(bool(m_tree));
    m_notice->setVisible(!m_tree);
    m_bottomBar->setVisible(bool(m_tree));
    showBottom();
    if (m_tree) return;
    const core::SshProfile* p = server();
    const Place what = p ? place() : Place{};
    const QString name = what.path == kWhole ? QStringLiteral("all drives of %1").arg(p ? p->name : QString()) : what.title;
    if (m_scanning) {
        m_notice->say(QStringLiteral("Adding Up %1…").arg(what.path == kWhole ? p->name : what.title), QStringLiteral("It only reads, at the lowest priority the server has. You can go on with other pages meanwhile."));
    } else if (m_loading) {
        m_notice->say(QStringLiteral("Opening the Last Scan…"), QString());
    } else if (!p || m_connecting || m_firstTime || m_asksSecret || (!m_open && !m_error.isEmpty())) {
        Notice::Server n;
        n.server = p;
        n.connecting = m_connecting;
        n.firstTime = m_firstTime;
        n.asksSecret = m_asksSecret;
        n.error = m_error;
        n.what = QStringLiteral("Storage Analyzer adds up every folder on a server and shows the biggest ones, the file types and a map of all files.");
        n.connectNow = [this] { connectNow(); };
        n.add = [this] { emit serversWanted(); };
        n.edit = [this] { if (const core::SshProfile* q = server()) emit serverEditWanted(q->name); };
        n.guide = [this] { emit guideWanted(QStringLiteral("server")); };
        m_notice->sayServer(n);
    } else if (!m_error.isEmpty()) {
        m_notice->say(QStringLiteral("The Scan Didn't Work"), m_error, {{QStringLiteral("Scan Again"), [this] { scan(); }}}, true);
    } else {
        m_notice->say(QStringLiteral("Not Scanned Yet"), QStringLiteral("Scan adds up every file on %1: the biggest folders, the file types and a map of all files. It only reads, nothing on the server is changed, and it takes from seconds to a few minutes.").arg(name));
    }
}

void SpacePage::showBottom()
{
    const std::vector<quint32> now = chosen();
    const bool files = tab() == 1;
    QString text;
    if (m_moving) {
        text = m_doing + QStringLiteral("…");
    } else if (!m_tree) {
        text = {};
    } else if (now.empty()) {
        text = files ? QStringLiteral("Tick the files to show or to move.") : QStringLiteral("Choose a folder in the list, or a block in the map.");
    } else {
        qint64 bytes = 0;
        for (quint32 n : now) bytes += m_tree->at(n).size;
        if (files && !m_fileRows->ticked().empty()) text = QStringLiteral("%1 of %2 chosen, %3").arg(fmt::count(qint64(now.size())), fmt::count(m_fileRows->rowCount()), fmt::size(bytes));
        else if (now.size() > 1) text = QStringLiteral("%1 chosen, %2").arg(now.size()).arg(fmt::size(bytes));
        else if (const Node& n = m_tree->at(now.front()); n.isFolder()) text = QStringLiteral("%1 chosen, %2 in %3").arg(nameOf(now.front()), fmt::size(bytes), fmt::countOf(n.files, QStringLiteral("file"), QStringLiteral("files")));
        else text = QStringLiteral("%1 chosen, %2").arg(nameOf(now.front()), fmt::size(bytes));
    }
    m_bottom->setText(text);
    menus::setAvailable(m_show, now.size() == 1, now.empty() ? QStringLiteral("Choose something first.") : QStringLiteral("Only one at a time."));
    const QString no = m_sample && !now.empty() ? QString() : whyNoTrash(now);
    menus::setAvailable(m_trash, no.isEmpty(), no);
}

QString SpacePage::statusText() const
{
    if (m_connecting) return QStringLiteral("● Connecting");
    if (m_scanning) return QStringLiteral("● Scanning");
    if (m_moving) return QStringLiteral("● Moving");
    if (m_sample) return QStringLiteral("● Ready");
    return !server() ? QStringLiteral("● No Server") : m_tree ? QStringLiteral("● Ready") : QStringLiteral("● Not Scanned Yet");
}

QString SpacePage::statusTone() const { return m_connecting || m_scanning || m_moving ? QStringLiteral("busy") : m_tree ? QStringLiteral("ok") : QStringLiteral("idle"); }

QList<Page::Doing> SpacePage::doing() const
{
    if (m_scanning) return {Doing{QStringLiteral("Scan"), place().path == kWhole ? server()->name : place().title}};
    if (m_moving) return {Doing{QStringLiteral("Trash"), m_doing}};
    return {};
}

std::optional<Page::Unfinished> SpacePage::unfinished()
{
    if (!m_moving) return std::nullopt;   // (a scan that is cut short loses nothing: the last one is kept)
    return Unfinished{QStringLiteral("Quit while something is being moved?"), QStringLiteral("%1. What isn't moved yet stays where it is.").arg(m_doing)};
}

void SpacePage::stopForQuit()
{
    stopScan();
    m_conn->stop();
}

void SpacePage::log(const QString& text, bool) { m_bottom->setText(text); takeTone(); }

void SpacePage::applyLook()
{
    m_map->applyLook();
    for (ListTable* t : {m_folders, m_types, m_files}) t->viewport()->update();
    showTop();
}

void SpacePage::setCardsLocked(bool locked)
{
    m_treeBoard->setLocked(locked);
    m_fileBoard->setLocked(locked);
}

void SpacePage::resetView()
{
    for (Dashboard* d : {m_treeBoard, m_fileBoard}) d->resetView();
    for (ListTable* t : {m_folders, m_types, m_files}) t->resetColumns();
    m_types->clearSelection();
    showTab(0);
}

void SpacePage::saveState()
{
    for (ListTable* t : {m_folders, m_types, m_files}) t->keepState();
}

void SpacePage::unitsChanged()
{
    Page::unitsChanged();
    fillPlaces();
    for (QAbstractItemModel* m : QList<QAbstractItemModel*>{m_folderRows, m_typeRows, m_fileRows})
        if (m->rowCount() > 0) emit m->dataChanged(m->index(0, 0), m->index(m->rowCount() - 1, m->columnCount() - 1));
    m_map->applyLook();
    showHead();
    showTop();
    showBottom();
}

int SpacePage::tab() const { return m_stack->currentIndex(); }

void SpacePage::showTab(int tab) { m_bar->setCurrentIndex(qBound(0, tab, 1)); }

void SpacePage::focusSearch()
{
    if (!m_tree) return;
    showTab(1);
    m_filter->setFocus();
    m_filter->selectAll();
}

void SpacePage::takeKeyboard()
{
    if (m_tree) (tab() == 1 ? m_files : m_folders)->setFocus();
    else m_scan->setFocus();
}

void SpacePage::selectAll()
{
    if (tab() == 1) m_fileRows->tickAll(true);
}

void SpacePage::showEvent(QShowEvent* e)
{
    Page::showEvent(e);
    fitTop();
    const core::SshProfile* p = server();
    // Only to know the drives: a scan is never started here.
    if (!p || m_sample || m_open || m_connecting || (m_firstTime || (m_asksSecret && !m_signedIn))) return;
    if (m_s.spaceConnects || m_signedIn || (m_inUse && m_inUse(p->name))) QTimer::singleShot(0, this, [this] { if (isVisible() && !m_open) connectNow(true); });
}

void SpacePage::resizeEvent(QResizeEvent* e)
{
    Page::resizeEvent(e);
    fitTop();
}

bool SpacePage::eventFilter(QObject* o, QEvent* e)
{
    const QEvent::Type t = e->type();
    if (t == QEvent::KeyPress || t == QEvent::ShortcutOverride) {
        auto* k = static_cast<QKeyEvent*>(e);
        if (o == m_filter) {
            if (k->key() != Qt::Key_Escape || m_filter->text().isEmpty()) return Page::eventFilter(o, e);
            if (t == QEvent::KeyPress) m_filter->clear();
            k->accept();
            return true;
        }
        if ((o == m_folders || o == m_map || o == m_files) && commandKey(k, t == QEvent::ShortcutOverride)) {
            k->accept();
            return true;
        }
        if (t == QEvent::KeyPress && o == m_folders && k->modifiers() == Qt::NoModifier) {
            const int row = m_folders->currentIndex().row();
            if (row >= 0 && k->key() == Qt::Key_Right) {
                if (m_folderRows->canOpen(row) && !m_folderRows->isOpen(row)) m_folderRows->setOpen(row, true);
                else if (m_folderRows->isOpen(row) && row + 1 < m_folderRows->rowCount()) m_folders->selectRow(row + 1);
                return true;
            }
            if (row >= 0 && k->key() == Qt::Key_Left) {
                if (m_folderRows->canOpen(row) && m_folderRows->isOpen(row)) m_folderRows->setOpen(row, false);
                else if (const quint32 n = m_folderRows->node(row); n != kNone && n) m_folders->selectRow(m_folderRows->rowOf(m_tree->at(n).parent));
                return true;
            }
        }
        if (t == QEvent::KeyPress && o == m_files && k->key() == Qt::Key_Space) {
            QList<int> rows;
            bool all = true;
            for (const QModelIndex& i : m_files->selectionModel()->selectedRows()) {
                rows << i.row();
                all = all && m_fileRows->isTicked(m_fileRows->node(i.row()));
            }
            m_fileRows->setTicked(rows, !all);
            return true;
        }
        if (t == QEvent::KeyPress && o == m_types && k->key() == Qt::Key_Escape) {
            m_types->clearSelection();
            return true;
        }
        return Page::eventFilter(o, e);
    }
    if ((t == QEvent::MouseButtonPress || t == QEvent::MouseButtonDblClick) && static_cast<QMouseEvent*>(e)->button() == Qt::LeftButton) {
        auto* me = static_cast<QMouseEvent*>(e);
        const QPoint at = me->position().toPoint();
        if (o == m_folders->viewport()) {
            const QModelIndex i = m_folders->indexAt(at);
            if (!i.isValid() || i.column() != 0) return Page::eventFilter(o, e);
            const QRect cell = m_folders->visualRect(i);
            const bool arrow = spacelist::NameCell::arrow(cell, m_folderRows->depth(i.row())).contains(at);
            if (m_folderRows->canOpen(i.row()) && (arrow || t == QEvent::MouseButtonDblClick)) {   // (an arrow at every second click too)
                m_folderRows->setOpen(i.row(), !m_folderRows->isOpen(i.row()));
                return true;
            }
        } else if (o == m_files->viewport()) {
            const QModelIndex i = m_files->indexAt(at);
            if (i.isValid() && i.column() == spacelist::FilesModel::Tick) {
                m_fileRows->setTicked({i.row()}, !m_fileRows->isTicked(m_fileRows->node(i.row())));
                return true;
            }
        } else if (o == m_types->viewport()) {   // a second click, or one beside the rows: all types again
            const QModelIndex i = m_types->indexAt(at);
            if (!i.isValid() || (t == QEvent::MouseButtonPress && m_types->selectionModel()->isRowSelected(i.row()))) {
                m_types->clearSelection();
                return true;
            }
            if (t == QEvent::MouseButtonDblClick) return true;
        }
    }
    if (t == QEvent::MouseMove && o == m_types->viewport() && (static_cast<QMouseEvent*>(e)->buttons() & Qt::LeftButton)) return true;   // one type at a time: no box is drawn
    return Page::eventFilter(o, e);
}

void SpacePage::showSampleForScreenshot(int tab)
{
    const TreePtr t = std::make_shared<const Tree>(spacesample::tree());
    ++m_loadNumber;
    m_loading = m_connecting = false;
    m_error.clear();
    m_sample = true;
    m_tree = t;                                                   // (place() reads it)
    {
        const QSignalBlocker quiet(m_servers);
        m_servers->clear();
        m_servers->addItem(t->about().server, t->about().server);
    }
    Drive media;
    media.mount = t->about().place;
    media.total = t->about().total;
    media.free = t->about().free;
    m_drives = {media};
    fillPlaces();
    setTree(t, false);
    m_folderRows->openThese({QStringLiteral("/srv/media/TV"), QStringLiteral("/srv/media/TV/Bonanza (1959)")});
    choose(t->find(QStringLiteral("/srv/media/TV/Bonanza (1959)")), nullptr);
    m_folders->scrollToTop();
    showTab(tab);
    showAll();
    emit statusChanged();
}
