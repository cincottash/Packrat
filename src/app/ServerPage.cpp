#include "ServerPage.h"

#include "AppData.h"
#include "FileDialogs.h"
#include "FileIcons.h"
#include "FilesChrome.h"
#include "MenuHelp.h"
#include "Net.h"
#include "Notice.h"
#include "PathBar.h"
#include "PhoneCodeDialog.h"
#include "RemotePreview.h"
#include "ServerDialog.h"
#include "SidePanels.h"
#include "SshConnection.h"
#include "Thumbs.h"
#include "core/FileKinds.h"
#include "core/Jellyfin.h"
#include "core/Format.h"

#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QDragEnterEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTime>
#include <QUrl>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QWidgetAction>

using core::RemoteEntry;

namespace {
QString baseName(const QString& path) { return path.section(QLatin1Char('/'), -1); }

// What a folder is called on a tab, as the title and in the search box.
QString folderName(const QString& path) { return path == QLatin1String("/") ? QStringLiteral("System Drive") : baseName(path); }

const QString kBusy = QStringLiteral("Wait for the files being copied, or stop them.");

QFrame* upright()   // a thin line between groups of buttons
{
    auto* f = new QFrame;
    f->setObjectName(QStringLiteral("fileLine"));
    f->setFixedSize(1, 20);
    return f;
}

void repolish(QWidget* w)
{
    w->style()->unpolish(w);
    w->style()->polish(w);
}
}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Places

class PlacesDelegate : public QStyledItemDelegate {
public:
    explicit PlacesDelegate(PlacesList* l) : QStyledItemDelegate(l), m_list(l) {}
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        const QFontMetrics fm(o.font);
        if (i.data(PlacesList::UsedRole).isValid()) return QSize(80, fm.height() + 27);   // its bar below the name
        return QSize(80, i.data(PlacesList::HeadingRole).toBool() ? fm.height() + (i.row() == 0 ? 12 : 22) : fm.height() + 17);
    }
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        const QPalette pal = m_list->window()->palette();   // (the list's own has the style sheet's see-through background)
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const QFontMetrics fm(o.font);
        if (i.data(PlacesList::HeadingRole).toBool()) {
            QFont f = o.font;
            f.setPointSizeF(f.pointSizeF() * 0.92);
            p->setFont(f);
            p->setPen(pal.color(QPalette::PlaceholderText));
            p->drawText(o.rect.adjusted(10, 0, -6, -5), Qt::AlignLeft | Qt::AlignBottom, i.data().toString());
            p->restore();
            return;
        }
        const bool on = i.flags() & Qt::ItemIsEnabled, selected = on && (o.state & QStyle::State_Selected);
        const bool target = m_list->m_target && m_list->indexFromItem(m_list->m_target) == i;
        const QRectF r = QRectF(o.rect).adjusted(0, 1, 0, -1);
        if (selected || target || (on && (o.state & QStyle::State_MouseOver))) {
            p->setPen(target ? QPen(pal.color(QPalette::Highlight), 2) : QPen(Qt::NoPen));
            p->setBrush(selected || target ? fileviews::chosenColor(pal) : fileviews::hoverColor(pal));
            p->drawRoundedRect(target ? r.adjusted(1, 1, -1, -1) : r, 7, 7);
        }
        const QColor text = pal.color(on ? QPalette::Text : QPalette::PlaceholderText);
        const QColor accent = icons::colorOf(core::files::Kind::Folder, pal);
        QColor icon = selected ? accent : pal.color(QPalette::PlaceholderText);
        const QVariant used = i.data(PlacesList::UsedRole);
        const QRectF line = used.isValid() ? r.adjusted(0, 3, 0, -10) : r;   // the name's; a drive's bar is under it, in the same highlight
        icons::paint(p, i.data(PlacesList::IconRole).toString(), QRectF(r.left() + 10, line.center().y() - 8.5, 17, 17), icon);
        const QString count = i.data(PlacesList::CountRole).toString();
        // A narrow column: the name counts more than the free space, which is in the tooltip too.
        const int full = fm.horizontalAdvance(count) + 12;
        const bool room = !used.isValid() || r.width() - 46 - full >= qMin(70, fm.horizontalAdvance(i.data().toString()));
        const int cw = count.isEmpty() || !room ? 0 : full;
        p->setFont(o.font);
        p->setPen(pal.color(QPalette::PlaceholderText));
        if (room) p->drawText(line.adjusted(0, 0, -10, 0), Qt::AlignVCenter | Qt::AlignRight, count);
        if (used.isValid()) {
            const double part = qBound(0.0, used.toDouble(), 1.0);
            const QRectF bar(r.left() + 38, r.bottom() - 11, qMax(10.0, r.width() - 48), 5);
            p->setPen(Qt::NoPen);
            p->setBrush(pal.color(QPalette::Mid));
            p->drawRoundedRect(bar, 2.5, 2.5);
            p->setBrush(part > 0.93 ? QColor(0xe5, 0x6b, 0x5c) : accent);   // nearly full: in the color of a warning
            p->drawRoundedRect(QRectF(bar.left(), bar.top(), qMax(5.0, bar.width() * part), bar.height()), 2.5, 2.5);
        }
        p->setPen(text);
        const QRectF t = line.adjusted(38, 0, -8 - cw, 0);
        p->drawText(t, Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(i.data().toString(), Qt::ElideMiddle, int(t.width())));
        p->restore();
    }

private:
    PlacesList* m_list;
};

PlacesList::PlacesList(QWidget* parent) : QListWidget(parent)
{
    setObjectName(QStringLiteral("places"));
    setFrameShape(QFrame::NoFrame);
    setItemDelegate(new PlacesDelegate(this));
    setMouseTracking(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setContextMenuPolicy(Qt::CustomContextMenu);
    setAcceptDrops(true);
    setDropIndicatorShown(false);
}

void PlacesList::mousePressEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton) QListWidget::mousePressEvent(e);
    else e->accept();
}

void PlacesList::setTarget(QListWidgetItem* it)
{
    if (it == m_target) return;
    m_target = it;
    viewport()->update();
}

void PlacesList::dragEnterEvent(QDragEnterEvent* e)
{
    if (onDrop && RemoteMime::droppable(e->mimeData())) e->acceptProposedAction();
    else e->ignore();
}

void PlacesList::dragMoveEvent(QDragMoveEvent* e)
{
    QListWidgetItem* it = itemAt(e->position().toPoint());
    const QString place = it ? it->data(PlaceRole).toString() : QString();
    if (place.isEmpty() && onPin && !RemoteMime::folders(e->mimeData()).isEmpty()) {   // the free space or a heading: pin them
        setTarget(nullptr);
        e->setDropAction(Qt::CopyAction);   // the drag offers Move and Copy only; pinning changes nothing either way
        e->accept();
        return;
    }
    if (!onDrop || !RemoteMime::droppable(e->mimeData()) || place.isEmpty()) {
        setTarget(nullptr);
        e->ignore();
        return;
    }
    setTarget(it);
    e->setDropAction(RemoteMime::actionFor(e->mimeData(), e->modifiers()));
    e->accept();
}

void PlacesList::dragLeaveEvent(QDragLeaveEvent* e)
{
    setTarget(nullptr);
    e->accept();
}

void PlacesList::dropEvent(QDropEvent* e)
{
    setTarget(nullptr);
    QListWidgetItem* it = itemAt(e->position().toPoint());
    const QString place = it ? it->data(PlaceRole).toString() : QString();
    if (place.isEmpty() && onPin) {
        const QStringList folders = RemoteMime::folders(e->mimeData());
        if (!folders.isEmpty()) {
            e->setDropAction(Qt::CopyAction);
            e->accept();
            onPin(folders);
            return;
        }
    }
    if (!onDrop || place.isEmpty()) {
        e->ignore();
        return;
    }
    const Qt::DropAction action = RemoteMime::actionFor(e->mimeData(), e->modifiers());
    e->setDropAction(action);
    e->accept();
    onDrop(e->mimeData(), action, place);
}

// ---------------------------------------------------------------------------------------------------------------
// The page

ServerPage::ServerPage(Settings& s, QWidget* parent) : Page(parent), m_s(s)
{
    qApp->installEventFilter(this);   // the mouse's back and forward buttons, Ctrl+wheel (eventFilter)
    m_conn = new SshConnection(this);
    m_thumbs = new Thumbs(QDir(appdata::folder()).filePath(QStringLiteral("file-pictures")), this);
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(400);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] { m_s.save(appdata::settingsFile()); });
    m_previewTimer.setSingleShot(true);
    m_previewTimer.setInterval(180);
    connect(&m_previewTimer, &QTimer::timeout, this, &ServerPage::loadPreview);
    m_noteTimer.setSingleShot(true);
    connect(&m_noteTimer, &QTimer::timeout, this, [this] {
        m_note->clear();
        m_toast->hide();
    });
    connect(m_thumbs, &Thumbs::arrived, this, [this](const QString& path) {
        if (m_fileView == FileView::Details) m_table->viewport()->update();
        if (path == m_previewPath && previewShown() && !m_preview->showsImage())
            if (const QPixmap pm = m_thumbs->picture(path, Thumbs::kLargest); !pm.isNull()) m_preview->setImage(pm);
        shapeTiles();
    });

    m_model = new RemoteModel(this);
    m_sort = new RemoteSort(this);
    m_sort->setSourceModel(m_model);
    m_sort->setSortRole(RemoteModel::SortRole);
    m_sort->setSortCaseSensitivity(Qt::CaseInsensitive);
    m_sort->setShowHidden(m_s.serverShowHidden);

    setObjectName(QStringLiteral("filesPage"));
    setProperty("thin", true);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    v->addWidget(buildTop());
    m_sides = new SidePanels(m_s, QStringLiteral("server_panels"), this);
    m_split = new QSplitter(Qt::Horizontal);
    m_split->setObjectName(QStringLiteral("filesSplit"));
    m_split->setHandleWidth(1);
    m_split->setChildrenCollapsible(false);
    m_split->addWidget(buildLeft());
    m_split->addWidget(buildMiddle());
    m_split->setStretchFactor(0, 0);
    m_split->setStretchFactor(1, 1);
    m_split->setSizes({214, 1000});
    m_leftLay->insertWidget(0, m_sides->add(QStringLiteral("places"), QStringLiteral("Places"), m_left, m_split));
    m_preview->setStrip(m_sides->add(QStringLiteral("details"), QStringLiteral("the details"), m_preview, m_inner, [this](QMenu* m) {
        m->addAction(QStringLiteral("Hide the Details"), this, &ServerPage::togglePreview);
    }));
    m_sides->start();
    if (!m_s.filesSplit.isEmpty()) m_split->restoreState(m_s.filesSplit);
    if (!m_s.filesInnerSplit.isEmpty()) m_inner->restoreState(m_s.filesInnerSplit);
    for (QSplitter* split : {m_split, m_inner})
        connect(split, &QSplitter::splitterMoved, this, [this] {
            m_s.filesSplit = m_split->saveState();
            m_s.filesInnerSplit = m_inner->saveState();
            saveSettingsSoon();
        });
    connect(m_sides, &SidePanels::changed, this, &ServerPage::saveSettingsSoon);
    connect(m_sides, &SidePanels::moved, this, [this] {
        m_s.filesSplit = m_split->saveState();
        m_s.filesInnerSplit = m_inner->saveState();
        showSides();
        fitPanes();
    });
    showSides();
    v->addWidget(m_split, 1);

    m_activity = new QFrame;
    m_activity->setObjectName(QStringLiteral("fileActivity"));
    auto* a = new QVBoxLayout(m_activity);
    a->setContentsMargins(16, 8, 12, 10);
    a->setSpacing(4);
    auto* head = new QHBoxLayout;
    auto* title = new QLabel(QStringLiteral("Activity"));
    title->setObjectName(QStringLiteral("muted"));
    auto* close = new ToolIcon(QStringLiteral("close"), QStringLiteral("Hide the Activity"));
    close->setSize(14);
    connect(close, &QToolButton::clicked, this, [this] { setActivityShown(false); });
    head->addWidget(title);
    head->addStretch(1);
    head->addWidget(close);
    a->addLayout(head);
    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(5000);
    followEnd(m_log);
    m_log->setFixedHeight(130);
    a->addWidget(m_log);
    m_activity->setVisible(m_s.filesActivity);
    v->addWidget(m_activity);
    v->addWidget(buildBottom());

    buildHooks();
    buildMenu();
    resetTabs();
    m_fileView = usualView();
    setFileView(m_fileView, false);
    arrange();
    refreshServerButtons();
    fillPlaces();
    updateButtons();
}

ServerPage::~ServerPage()
{
    qApp->removeEventFilter(this);
    m_thumbs->stop();
}

QWidget* ServerPage::buildTop()
{
    m_top = new QWidget;
    auto* v = new QVBoxLayout(m_top);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    // Tabs, and the server
    m_tabRow = new QFrame;
    m_tabRow->setObjectName(QStringLiteral("fileTop"));
    auto* t = new QHBoxLayout(m_tabRow);
    t->setContentsMargins(14, 6, 14, 0);
    t->setSpacing(12);
    m_tabBar = new FileTabs;
    t->addWidget(m_tabBar, 1, Qt::AlignBottom);
    m_serverPill = new ServerButton(false);
    t->addWidget(m_serverPill, 0, Qt::AlignVCenter);
    v->addWidget(m_tabRow);
    connect(m_tabBar, &FileTabs::newWanted, this, [this] { newTab(); });
    connect(m_tabBar, &FileTabs::closeWanted, this, &ServerPage::closeTab);
    connect(m_tabBar, &FileTabs::currentChanged, this, [this](int i) { if (!m_tabChanging) showTab(i); });
    connect(m_tabBar, &FileTabs::moved, this, [this](int from, int to) {
        m_tabs.move(from, to);
        m_tab = m_tabBar->current();
        keepTabs();
    });

    // The path and the search
    m_navRow = new QWidget;
    m_navRow->setObjectName(QStringLiteral("fileRow"));
    auto* n = new QHBoxLayout(m_navRow);
    n->setContentsMargins(14, 11, 16, 2);
    n->setSpacing(5);
    m_navLay = n;
    m_backBtn = new ToolIcon(QStringLiteral("back"), QStringLiteral("Back (Alt+Left, or the mouse's back button)"));
    m_forwardBtn = new ToolIcon(QStringLiteral("forward"), QStringLiteral("Forward (Alt+Right, or the mouse's forward button)"));
    m_upBtn = new ToolIcon(QStringLiteral("up"), QStringLiteral("Folder Above (Backspace, or Alt+Up)"));
    m_refreshBtn = new ToolIcon(QStringLiteral("refresh"), QStringLiteral("Look Again (F5)"));
    m_pathBar = new PathBar;
    m_pathBar->setMinimumWidth(120);
    m_pathBar->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_filter = new SearchBox;
    m_filter->setPlaceholderText(QStringLiteral("Search"));
    m_filter->setToolTip(QStringLiteral("Shows the names in this folder that hold this text. Enter searches every folder below this one too; Esc clears it."));
    m_filter->setKeyHint(QStringLiteral("Ctrl+K"));
    m_filter->setMinimumWidth(130);
    m_filter->setMaximumWidth(330);
    m_filter->installEventFilter(this);
    v->addWidget(m_navRow);
    connect(m_backBtn, &QToolButton::clicked, this, &ServerPage::back);
    connect(m_forwardBtn, &QToolButton::clicked, this, &ServerPage::forward);
    connect(m_upBtn, &QToolButton::clicked, this, &ServerPage::up);
    connect(m_refreshBtn, &QToolButton::clicked, this, [this] { showAgain(); });
    connect(m_pathBar, &PathBar::openPath, this, [this](const QString& p) { openFolder(p); });
    connect(m_pathBar, &PathBar::typed, this, &ServerPage::openTyped);
    connect(m_pathBar, &PathBar::suggestionsWanted, this, &ServerPage::suggestFolders);
    connect(m_pathBar, &PathBar::childrenWanted, this, [this](const QString& folder) {
        if (!m_conn->isOpen() || m_transferring) return;
        const bool hidden = m_s.serverShowHidden;
        m_conn->run<QStringList>([folder, hidden](core::SshSession& s) {
            QList<RemoteEntry> e;
            QString err;
            QStringList dirs;
            if (s.list(folder, &e, &err))
                for (const RemoteEntry& x : e)
                    if (x.isDir && (hidden || !x.name.startsWith(QLatin1Char('.')))) dirs << x.name;
            return dirs;
        }, [this, folder](const QStringList& dirs) { m_pathBar->showChildren(folder, dirs); });
    });
    connect(m_pathBar, &PathBar::dropped, this, [this](const QString& folder, const QMimeData* d, Qt::DropAction a) {
        Q_UNUSED(a);
        dropOnFolder(d, QGuiApplication::keyboardModifiers() & Qt::ControlModifier ? Qt::CopyAction : Qt::MoveAction, folder);
    });
    connect(m_filter, &QLineEdit::textChanged, this, [this](const QString& t) {
        if (m_view == View::Search && t.isEmpty()) openFolder(m_path);   // the search cleared: the folder again
        else m_sort->setFilterText(m_view == View::Search ? QString() : t);
        if (m_view == View::Folder && m_conn->isOpen())
            setEmptyText(t.isEmpty() ? QStringLiteral("This Folder Is Empty") : QStringLiteral("No name here holds \"%1\".\nEnter searches the folders below, too.").arg(t),
                         m_model->entries().isEmpty() || (!t.isEmpty() && selectedEntries().isEmpty() && m_sort->rowCount() <= (m_sort->index(0, 0).data(RemoteModel::IsParentRole).toBool() ? 1 : 0)));
        updateStatusLine();
    });
    connect(m_filter, &QLineEdit::returnPressed, this, [this] { searchBelow(m_filter->text().trimmed()); });

    // The commands
    m_commandRow = new QWidget;
    m_commandRow->setObjectName(QStringLiteral("fileRow"));
    auto* c = new QHBoxLayout(m_commandRow);
    c->setContentsMargins(16, 6, 16, 10);
    c->setSpacing(4);
    m_commandLay = c;
    m_newBtn = new ToolIcon(QStringLiteral("plus"), QStringLiteral("A new folder or text file here"));
    m_newBtn->setObjectName(QStringLiteral("primary"));
    m_newBtn->setText(QStringLiteral("New"));
    m_uploadBtn = new ToolIcon(QStringLiteral("upload"), QStringLiteral("Files or a folder of this computer, into the folder shown (or drop them from Explorer onto the list)"));
    m_uploadBtn->setObjectName(QStringLiteral("tool"));
    m_uploadBtn->setText(QStringLiteral("Upload"));
    for (ToolIcon* b : {m_newBtn, m_uploadBtn}) {
        b->setTextBeside(true);
        b->setSize(16);
    }
    m_cutBtn = new ToolIcon(QStringLiteral("cut"), QStringLiteral("Cut (Ctrl+X): then Paste in another folder moves it there"));
    m_copyBtn = new ToolIcon(QStringLiteral("copy"), QStringLiteral("Copy (Ctrl+C)"));
    m_pasteBtn = new ToolIcon(QStringLiteral("paste"), QStringLiteral("Paste (Ctrl+V)"));
    m_renameBtn = new ToolIcon(QStringLiteral("rename"), QStringLiteral("Rename (F2)"));
    m_downloadBtn = new ToolIcon(QStringLiteral("download"), QStringLiteral("Download to this computer (or drag it onto Explorer)"));
    m_trashBtn = new ToolIcon(QStringLiteral("trash"), QStringLiteral("Move to the Trash (Delete)"));
    m_moreBtn = new ToolIcon(QStringLiteral("more"), QStringLiteral("More Commands"));
    m_restoreBtn = new QPushButton(QStringLiteral("Restore"));
    m_restoreBtn->setObjectName(QStringLiteral("primary"));
    m_restoreBtn->setToolTip(QStringLiteral("Puts the chosen items back where they were."));
    m_emptyTrashBtn = new QPushButton(QStringLiteral("Empty Trash…"));
    m_sortBtn = new ToolIcon(QStringLiteral("sort"), QStringLiteral("What the list is sorted by"));
    m_sortBtn->setTextBeside(true);
    m_sortBtn->setMenuArrow(true);
    m_sortBtn->setText(QStringLiteral("Name"));
    m_viewSwitch = new QFrame;
    m_viewSwitch->setObjectName(QStringLiteral("viewSwitch"));
    m_viewSwitch->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    auto* sw = new QHBoxLayout(m_viewSwitch);
    sw->setContentsMargins(2, 2, 2, 2);
    sw->setSpacing(2);
    const struct { const char* icon; const char* tip; } views[] = {
        {"list", "List (Ctrl and the mouse wheel change the size)"},
        {"grid", "Icons and Posters (Ctrl and the mouse wheel change the size)"},
        {"columns", "Columns: the folders above side by side"},
        {"gallery", "Gallery: one large picture over all of them"},
    };
    for (const auto& x : views) {
        auto* b = new ToolIcon(QString::fromLatin1(x.icon), QString::fromLatin1(x.tip));
        b->setCheckable(true);
        sw->addWidget(b);
        m_viewBtns << b;
    }
    connect(m_viewBtns.at(0), &QToolButton::clicked, this, [this] { setFileView(m_s.filesListView == QLatin1String("list") ? FileView::List : FileView::Details); });
    connect(m_viewBtns.at(1), &QToolButton::clicked, this, [this] { setFileView(fileviews::fromKey(m_s.filesIconView, FileView::Large)); });
    connect(m_viewBtns.at(2), &QToolButton::clicked, this, [this] { setFileView(FileView::Columns); });
    connect(m_viewBtns.at(3), &QToolButton::clicked, this, [this] { setFileView(FileView::Gallery); });
    m_detailsBtn = new ToolIcon(QStringLiteral("details"), QStringLiteral("Details of the chosen item (Alt+P)"));
    m_detailsBtn->setCheckable(true);
    connect(m_detailsBtn, &QToolButton::clicked, this, &ServerPage::togglePreview);
    v->addWidget(m_commandRow);
    connect(m_newBtn, &QToolButton::clicked, this, [this] { newMenu(m_newBtn->mapToGlobal(QPoint(0, m_newBtn->height() + 2))); });
    connect(m_uploadBtn, &QToolButton::clicked, this, [this] {
        QMenu m(this);
        m.addAction(QStringLiteral("Files…"), this, &ServerPage::uploadFiles);
        m.addAction(QStringLiteral("Folder…"), this, &ServerPage::uploadFolder);
        m.exec(m_uploadBtn->mapToGlobal(QPoint(0, m_uploadBtn->height() + 2)));
    });
    connect(m_cutBtn, &QToolButton::clicked, this, [this] { copySelection(true); });
    connect(m_copyBtn, &QToolButton::clicked, this, [this] { copySelection(false); });
    connect(m_pasteBtn, &QToolButton::clicked, this, [this] { paste(); });
    connect(m_renameBtn, &QToolButton::clicked, this, &ServerPage::renameSelection);
    connect(m_downloadBtn, &QToolButton::clicked, this, &ServerPage::downloadSelected);
    connect(m_trashBtn, &QToolButton::clicked, this, &ServerPage::trashSelection);
    connect(m_moreBtn, &QToolButton::clicked, this, [this] { moreMenu(m_moreBtn->mapToGlobal(QPoint(0, m_moreBtn->height() + 2))); });
    connect(m_restoreBtn, &QPushButton::clicked, this, &ServerPage::restoreSelection);
    connect(m_emptyTrashBtn, &QPushButton::clicked, this, &ServerPage::emptyTrash);
    connect(m_sortBtn, &QToolButton::clicked, this, [this] {
        QMenu m(this);
        sortMenu(&m);
        m.exec(m_sortBtn->mapToGlobal(QPoint(0, m_sortBtn->height() + 2)));
    });
    auto* line = new QFrame;
    line->setObjectName(QStringLiteral("fileUnder"));
    line->setFixedHeight(1);
    v->addWidget(line);
    return m_top;
}

QWidget* ServerPage::buildLeft()
{
    m_left = new QWidget;
    m_left->setObjectName(QStringLiteral("fileLeft"));
    m_left->setAttribute(Qt::WA_StyledBackground);
    m_left->setMinimumWidth(150);
    m_left->setMaximumWidth(420);
    auto* whole = new QVBoxLayout(m_left);
    whole->setContentsMargins(10, 3, 10, 10);
    whole->setSpacing(0);
    m_leftLay = whole;
    auto* v = new QVBoxLayout;
    v->setSpacing(8);
    whole->addLayout(v, 1);
    m_serverCard = new ServerButton(true);
    v->addWidget(m_serverCard);
    for (ServerButton* b : {m_serverPill, m_serverCard})
        connect(b, &QAbstractButton::clicked, this, [this, b] {
            QMenu m(this);
            m.setToolTipsVisible(true);
            fillServerMenu(&m);
            m.exec(b->mapToGlobal(QPoint(0, b->height() + 3)));
        });
    m_places = new PlacesList;
    m_places->onDrop = [this](const QMimeData* d, Qt::DropAction a, const QString& place) {
        if (place == QLatin1String("trash:")) {   // dropped on the Trash: to the Trash
            if (!d->hasFormat(RemoteMime::internalFormat())) return;
            QStringList paths;
            for (const QString& line : QString::fromUtf8(d->data(RemoteMime::internalFormat())).split(QLatin1Char('\n'), Qt::SkipEmptyParts))
                if (line.size() > 2) paths << line.mid(2);   // "D\t<path>" or "F\t<path>"
            trashPaths(paths);
            return;
        }
        QString folder = place;
        if (place == QLatin1String("home:")) folder = m_home;
        if (!folder.isEmpty()) dropOnFolder(d, a, folder);
    };
    m_places->onPin = [this](const QStringList& folders) {
        for (const QString& f : folders) pinFolder(f, true);
        log(QStringLiteral("Pinned: %1.").arg(folders.join(QStringLiteral(", "))));
    };
    connect(m_places, &QListWidget::itemClicked, this, [this](QListWidgetItem* it) { openPlace(it->data(PlacesList::PlaceRole).toString()); });
    connect(m_places, &QWidget::customContextMenuRequested, this, &ServerPage::placesMenu);
    v->addWidget(m_places, 1);
    m_driveTimer.setInterval(20000);
    connect(&m_driveTimer, &QTimer::timeout, this, [this] { if (isVisible()) lookAtDrives(); });
    m_driveTimer.start();
    return m_left;
}

QWidget* ServerPage::buildMiddle()
{
    auto* box = new QWidget;
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    // The quiet look's row: the folder's name large, its path small under it
    m_titleRow = new QWidget;
    auto* t = new QHBoxLayout(m_titleRow);
    t->setContentsMargins(20, 14, 18, 4);
    t->setSpacing(6);
    m_titleLay = t;
    auto* names = new QVBoxLayout;
    names->setContentsMargins(12, 0, 0, 0);
    names->setSpacing(0);
    m_titleText = names;
    m_folderTitle = new ElideLabel(Qt::ElideMiddle);
    m_folderTitle->setObjectName(QStringLiteral("folderTitle"));
    m_folderTitle->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_folderTitle->setContentsMargins(4, 0, 0, 0);   // flush with the path under it
    names->addWidget(m_folderTitle);
    m_plusBtn = new ToolIcon(QStringLiteral("plus"), QStringLiteral("New folder or file, upload"));
    m_quietMoreBtn = new ToolIcon(QStringLiteral("more"), QStringLiteral("More Commands"));
    connect(m_plusBtn, &QToolButton::clicked, this, [this] { newMenu(m_plusBtn->mapToGlobal(QPoint(0, m_plusBtn->height() + 2))); });
    connect(m_quietMoreBtn, &QToolButton::clicked, this, [this] { moreMenu(m_quietMoreBtn->mapToGlobal(QPoint(0, m_quietMoreBtn->height() + 2))); });
    v->addWidget(m_titleRow);

    m_pages = new QStackedWidget;
    // Nothing connected: what to do
    m_notice = new Notice;
    m_pages->addWidget(m_notice);

    // The folder, in each of its views
    m_views = new QStackedWidget;
    m_table = new RemoteTable;
    m_table->setThumbs(m_thumbs);
    m_table->setModel(m_sort);
    // Name takes the list's spare width (until its own edge is dragged); Modified, Type and Size keep theirs.
    m_table->setColumns({QStringLiteral("server"), {420, 150, 120, 100}, RemoteModel::Name, 220, 50, RemoteModel::Name, Qt::AscendingOrder, {0, 96, 80, 0}},
                        &m_s.serverTableState, &m_s.tablesKeepWidths);
    connect(m_table, &ListTable::columnsChanged, this, [this] {
        saveSettingsSoon();
        updateButtons();
    });
    auto* details = new QWidget;   // a little room round the rows
    auto* dl = new QVBoxLayout(details);
    dl->setContentsMargins(10, 6, 8, 6);
    dl->addWidget(m_table);
    m_grid = new RemoteGrid(m_table, m_thumbs);
    m_columns = new ColumnsView(m_table, m_thumbs);
    m_gallery = new GalleryView(m_table, m_thumbs);
    auto* icons = new QWidget;
    auto* il = new QVBoxLayout(icons);
    il->setContentsMargins(16, 6, 6, 4);
    il->addWidget(m_grid);
    for (RemoteGrid* g : {m_grid, m_columns->active(), m_gallery->strip()}) {
        g->setModel(m_sort);
        g->setSelectionModel(m_table->selectionModel());   // one selection for every view
    }
    for (QWidget* w : QList<QWidget*>{details, icons, m_columns, m_gallery}) m_views->addWidget(w);
    m_pages->addWidget(m_views);
    connect(m_columns, &ColumnsView::wanted, this, &ServerPage::listColumn);
    connect(m_columns, &ColumnsView::picked, this, [this](const QString& folder, const QString& name) {
        m_selectAfter = {name};
        openFolder(folder);
    });
    connect(m_columns, &ColumnsView::opened, this, [this](const QString& path) { openFolder(path); });
    connect(m_gallery, &GalleryView::opened, this, [this] { openChosen(false); });

    m_emptyText = new QLabel(m_views);
    m_emptyText->setObjectName(QStringLiteral("emptyText"));
    m_emptyText->setAlignment(Qt::AlignCenter);
    m_emptyText->setTextFormat(Qt::PlainText);
    m_emptyText->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_emptyText->hide();
    m_views->installEventFilter(this);

    m_chosen = new ChosenBar(m_views);
    m_chosen->add(QStringLiteral("download"), QStringLiteral("Download"), [this] { downloadSelected(); });
    m_chosen->add(QStringLiteral("copy"), QStringLiteral("Copy"), [this] { copySelection(false); });
    m_chosen->add(QStringLiteral("cut"), QStringLiteral("Move"), [this] { copySelection(true); });
    m_chosen->add(QStringLiteral("rename"), QStringLiteral("Rename"), [this] { renameSelection(); });
    m_chosen->add(QStringLiteral("restore"), QStringLiteral("Restore"), [this] { restoreSelection(); });
    m_chosen->add(QStringLiteral("trash"), QStringLiteral("Trash"), [this] { if (m_view == View::Trash) deleteSelectedForever(); else trashSelection(); })->setDanger(true);
    m_chosen->finish([this] { m_table->clearSelection(); });
    m_toast = new QLabel(m_views);
    m_toast->setObjectName(QStringLiteral("toast"));
    m_toast->setTextFormat(Qt::PlainText);
    m_toast->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_toast->hide();

    m_preview = new RemotePreview;
    connect(m_preview, &RemotePreview::openWanted, this, [this] { openChosen(false); });
    connect(m_preview, &RemotePreview::downloadWanted, this, &ServerPage::downloadSelected);
    connect(m_preview, &RemotePreview::moreWanted, this, [this](const QPoint& at) { itemMenu(at, true); });
    connect(m_preview, &RemotePreview::insideOpened, this, [this](const QString& name) {
        const QList<RemoteEntry> sel = selectedEntries();
        if (sel.size() != 1) return;
        m_selectAfter = {name};
        openFolder(pathOf(sel.first()));
    });
    m_inner = new QSplitter(Qt::Horizontal);
    m_inner->setObjectName(QStringLiteral("filesSplit"));
    m_inner->setHandleWidth(1);
    m_inner->setChildrenCollapsible(false);
    m_inner->addWidget(m_pages);
    m_inner->addWidget(m_preview);
    m_inner->setStretchFactor(0, 1);
    m_inner->setStretchFactor(1, 0);
    m_inner->setSizes({800, 312});
    v->addWidget(m_inner, 1);
    return box;
}

QWidget* ServerPage::buildBottom()
{
    m_bar = new QFrame;
    m_bar->setObjectName(QStringLiteral("bottomBar"));
    auto* h = new QHBoxLayout(m_bar);
    h->setContentsMargins(16, 7, 10, 7);
    h->setSpacing(10);
    m_summary = new ElideLabel;
    m_summary->setObjectName(QStringLiteral("muted"));
    m_note = new ElideLabel;
    m_note->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_note->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_workIcon = new QLabel;
    m_workText = new ElideLabel;
    m_progress = new QProgressBar;
    m_progress->setRange(0, 1000);
    m_progress->setTextVisible(false);
    m_progress->setMinimumWidth(60);
    m_progress->setMaximumWidth(150);
    m_workFacts = new QLabel;
    m_workFacts->setObjectName(QStringLiteral("muted"));
    m_stopBtn = new ToolIcon(QStringLiteral("close"), QStringLiteral("Stop"));
    m_stopBtn->setSize(15);
    h->addWidget(m_summary);
    h->addWidget(m_note, 1);
    for (QWidget* w : QList<QWidget*>{m_workIcon, m_workText, m_progress, m_workFacts, m_stopBtn}) {
        h->addWidget(w);
        w->hide();
    }
    connect(m_stopBtn, &QToolButton::clicked, this, [this] { m_conn->stop(); });
    return m_bar;
}

// What every view of the folder does with keys, clicks and drags.
void ServerPage::buildHooks()
{
    FileHooks& t = *m_table;
    t.onOpen = [this] { openChosen(false); };
    t.onOpenInTab = [this] { openChosen(true); };
    t.onUp = [this] { up(); };
    t.onRename = [this] { renameSelection(); };
    t.onDelete = [this] { if (m_view == View::Trash) deleteSelectedForever(); else trashSelection(); };
    t.onDeleteForever = [this] { deleteSelectedForever(); };
    t.onProperties = [this] { showProperties(); };
    t.onEscape = [this] {
        if (!selectedEntries().isEmpty()) m_table->clearSelection();
        else if (!m_filter->text().isEmpty() || m_view == View::Search) m_filter->clear();
    };
    t.isFolderRow = [this](int src) {
        if (m_view == View::Trash) return false;
        if (m_model->isParent(src)) return true;
        const RemoteEntry* e = m_model->at(src);
        return e && e->isDir;
    };
    t.makeDrag = [this]() -> QMimeData* {
        QSet<QString> dirs;
        const QStringList paths = chosenPaths(&dirs);
        if (paths.isEmpty()) return nullptr;
        auto* d = new RemoteMime;
        QStringList lines;   // "D\t<path>" for a folder, "F\t<path>" for a file (ServerFiles.cpp reads them)
        for (const QString& p : paths) lines << (dirs.contains(p) ? QStringLiteral("D\t") : QStringLiteral("F\t")) + p;
        d->setData(RemoteMime::internalFormat(), lines.join(QLatin1Char('\n')).toUtf8());
        QPointer<ServerPage> self(this);
        d->download = [self, paths, dirs]() -> QStringList { return self ? self->downloadForDrag(paths, dirs) : QStringList(); };
        return d;
    };
    t.takesDrops = [this] { return m_view != View::Trash; };   // (what's dropped would go into the folder from before)
    t.onDrop = [this](const QMimeData* d, Qt::DropAction a, int folderRow) {
        QString folder = m_path;
        if (folderRow >= 0) {
            if (m_model->isParent(folderRow)) folder = core::parentRemote(m_path);
            else if (const RemoteEntry* e = m_model->at(folderRow)) folder = pathOf(*e);
        }
        dropOnFolder(d, a, folder);
    };
    t.rowActions = [this]() -> QStringList {
        if (m_transferring || (!m_conn->isOpen() && !m_sample)) return {};
        if (m_view == View::Trash) return {QStringLiteral("restore")};
        return {QStringLiteral("download"), QStringLiteral("rename"), QStringLiteral("trash")};
    };
    t.onRowAction = [this](const QString& what) {
        if (what == QLatin1String("download")) downloadSelected();
        else if (what == QLatin1String("rename")) renameSelection();
        else if (what == QLatin1String("restore")) restoreSelection();
        else if (what == QLatin1String("trash")) trashSelection();
    };
    for (QAbstractItemView* view : QList<QAbstractItemView*>{m_table, m_grid, m_columns->active(), m_gallery->strip()}) {
        view->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(view, &QAbstractItemView::doubleClicked, this, [this](const QModelIndex& i) {
            if (m_model->isParent(m_sort->mapToSource(i).row())) up();
            else openChosen(QGuiApplication::keyboardModifiers() & Qt::ControlModifier);
        });
        connect(view, &QWidget::customContextMenuRequested, this, [this, view](const QPoint& pos) {
            const QModelIndex at = view->indexAt(pos);
            if (at.isValid() && !view->selectionModel()->isRowSelected(at.row(), {}))
                view->selectionModel()->select(at, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
            if (!at.isValid()) m_table->clearSelection();   // the free space: the folder's own menu
            itemMenu(view->viewport()->mapToGlobal(pos), at.isValid());
        });
    }
    connect(m_table->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        updateButtons();
        updateStatusLine();
        schedulePreview();
        lookAtChosen();
    });
    connect(m_table->selectionModel(), &QItemSelectionModel::currentChanged, this, [this] { lookAtChosen(); });
}

// ---------------------------------------------------------------------------------------------------------------
// The two looks, and the views

bool ServerPage::commandRow() const { return m_s.filesCommandRow; }

void ServerPage::setCommandRow(bool on)
{
    if (m_s.filesCommandRow == on) return;
    m_s.filesCommandRow = on;
    if (m_commandRowAct && m_commandRowAct->isChecked() != on) {
        const QSignalBlocker b(m_commandRowAct);
        m_commandRowAct->setChecked(on);
    }
    saveSettingsSoon();
    arrange();
    if (m_s.filesView.isEmpty() && viewFor(m_path).isEmpty()) setFileView(usualView(), false);
    updateButtons();
    updateStatusLine();
    schedulePreview();
}

// The same buttons in either look, put in the rows it has.
void ServerPage::arrange()
{
    const bool row = m_s.filesCommandRow;
    const auto clear = [](QBoxLayout* l, int keep = 0) {
        while (l->count() > keep) {
            QLayoutItem* i = l->takeAt(keep);
            if (!i->layout()) delete i;   // the widgets stay (their page is their parent); a line is made again
        }
    };
    for (QFrame* f : m_commandRow->findChildren<QFrame*>(QStringLiteral("fileLine"))) {
        f->setParent(nullptr);
        f->deleteLater();
    }
    clear(m_navLay);
    clear(m_commandLay);
    clear(m_titleLay);
    m_titleText->removeWidget(m_pathBar);
    m_pathBar->setProperty("quiet", !row);
    m_left->setProperty("quiet", !row);
    repolish(m_left);
    if (row) {
        for (QWidget* w : QList<QWidget*>{m_backBtn, m_forwardBtn, m_upBtn, m_refreshBtn}) m_navLay->addWidget(w);
        m_navLay->addSpacing(3);
        m_navLay->addWidget(m_pathBar, 3);
        m_navLay->addSpacing(1);
        m_navLay->addWidget(m_filter, 1);
        m_commandLay->addWidget(m_newBtn);
        m_commandLay->addSpacing(2);
        m_commandLay->addWidget(m_uploadBtn);
        m_commandLay->addWidget(m_restoreBtn);
        m_commandLay->addWidget(m_emptyTrashBtn);
        m_commandLay->addSpacing(5);
        m_commandLay->addWidget(upright());
        m_commandLay->addSpacing(5);
        for (QWidget* w : QList<QWidget*>{m_cutBtn, m_copyBtn, m_pasteBtn, m_renameBtn, m_downloadBtn, m_trashBtn}) m_commandLay->addWidget(w);
        m_commandLay->addSpacing(5);
        m_commandLay->addWidget(upright());
        m_commandLay->addSpacing(5);
        m_commandLay->addWidget(m_moreBtn);
        m_commandLay->addStretch(1);
        m_commandLay->addWidget(m_sortBtn);
        m_commandLay->addSpacing(4);
        m_commandLay->addWidget(m_viewSwitch);
        m_commandLay->addSpacing(2);
        m_commandLay->addWidget(m_detailsBtn);
    } else {
        m_titleLay->addWidget(m_backBtn);
        m_titleLay->addWidget(m_forwardBtn);
        m_titleLay->addLayout(m_titleText, 3);
        m_titleText->addWidget(m_pathBar);
        m_titleLay->addSpacing(8);
        m_titleLay->addWidget(m_filter, 2);
        m_titleLay->addSpacing(4);
        m_titleLay->addWidget(m_viewSwitch);
        m_titleLay->addSpacing(4);
        m_titleLay->addWidget(m_plusBtn);
        m_titleLay->addWidget(m_quietMoreBtn);
    }
    repolish(m_pathBar);
    m_pathBar->setLook(!row, m_serverPill->name());
    m_pathBar->setMinimumHeight(row ? 34 : 22);
    m_top->setVisible(row);
    m_titleRow->setVisible(!row);
    m_serverCard->setVisible(!row);
    for (QWidget* w : QList<QWidget*>{m_backBtn, m_forwardBtn, m_pathBar, m_filter, m_viewSwitch}) w->show();
    m_bar->setVisible(row || m_transferring);
    if (row) m_chosen->hide();
    m_toast->hide();
    fitPanes();
}

// The button and Alt+P go by what's to be seen: in a narrow window, which has put the pane away, they bring it back.
void ServerPage::togglePreview()
{
    const bool on = !m_preview->isVisibleTo(this);
    m_paneAsked = on;
    setPreviewShown(on);
}

// The Details button shows the side they are at.
void ServerPage::showSides() { m_detailsBtn->setIconName(m_sides->onRight(QStringLiteral("details")) ? QStringLiteral("details") : QStringLiteral("detailsLeft")); }

void ServerPage::setCardsLocked(bool locked)
{
    Page::setCardsLocked(locked);
    m_sides->setLocked(locked);
}

bool ServerPage::previewShown() const { return m_s.filesCommandRow ? m_s.serverPreview : m_s.filesQuietDetails; }

void ServerPage::fitPanes()
{
    // A narrow page keeps the folder: first the details go, then Places. Both come back with the room.
    const int w = width() > 0 ? width() : 1200;
    const bool connected = m_conn->isOpen() || m_sample;
    const bool fits = w >= 980;
    if (fits) m_paneAsked = false;
    const bool pane = previewShown() && connected && (fits || m_paneAsked);
    m_preview->setVisible(pane);
    m_detailsBtn->setChecked(pane);
    if (m_previewAct) m_previewAct->setChecked(connected ? pane : previewShown());
    m_left->setVisible(w >= (m_s.filesCommandRow ? 560 : 790));   // (the quiet look's title row is beside Places)
    const bool texts = w >= 860;
    for (ToolIcon* b : {m_newBtn, m_uploadBtn, m_sortBtn}) b->setTextBeside(texts);
}

void ServerPage::resizeEvent(QResizeEvent* e)
{
    Page::resizeEvent(e);
    fitPanes();
    placeEmptyText();
}

void ServerPage::applyLook()
{
    m_grid->viewport()->update();
    m_places->viewport()->update();
}

QAbstractItemView* ServerPage::currentView() const
{
    switch (m_fileView) {
    case FileView::Details: return m_table;
    case FileView::Columns: return m_columns->active();
    case FileView::Gallery: return m_gallery->strip();
    default: return m_grid;
    }
}

QString ServerPage::viewFor(const QString& folder) const
{
    const QString start = folder + QLatin1Char('\t');
    for (const QString& l : m_s.filesFolderViews)
        if (l.startsWith(start)) return l.mid(start.size());
    return {};
}

FileView ServerPage::usualView() const
{
    // The one chosen last; at first the list, and in the quiet look posters.
    return fileviews::fromKey(m_s.filesView, m_s.filesCommandRow ? FileView::Details : FileView::Large);
}

void ServerPage::setFileView(FileView v, bool chosenHere)
{
    const bool other = v != m_fileView;
    // What was on top stays in sight.
    QPersistentModelIndex keep = m_table->currentIndex();
    if (other && (!keep.isValid() || !currentView()->viewport()->rect().intersects(currentView()->visualRect(keep)))) keep = currentView()->indexAt(QPoint(40, 40));
    const bool focus = currentView()->hasFocus();
    m_fileView = v;
    m_sort->setParentShown(v == FileView::Details || v == FileView::List);
    switch (v) {
    case FileView::Details: m_views->setCurrentIndex(0); break;
    case FileView::Columns:
        m_views->setCurrentIndex(2);
        if (m_view == View::Folder && !m_path.isEmpty()) m_columns->setFolder(m_path);
        break;
    case FileView::Gallery: m_views->setCurrentIndex(3); break;
    default:
        m_grid->setLevel(v);
        m_views->setCurrentIndex(1);
        break;
    }
    if (fileviews::isIcons(v)) m_s.filesIconView = fileviews::key(v);
    if (v == FileView::Details || v == FileView::List) m_s.filesListView = fileviews::key(v);
    if (chosenHere) {
        m_s.filesView = fileviews::key(v);
        if (m_view == View::Folder && !m_path.isEmpty()) {
            const QString start = m_path + QLatin1Char('\t');
            m_s.filesFolderViews.removeIf([&start](const QString& l) { return l.startsWith(start); });
            m_s.filesFolderViews.prepend(start + m_s.filesView);
            while (m_s.filesFolderViews.size() > 300) m_s.filesFolderViews.removeLast();
        }
        saveSettingsSoon();
    }
    m_viewBtns.at(0)->setChecked(v == FileView::Details || v == FileView::List);
    m_viewBtns.at(1)->setChecked(fileviews::isIcons(v));
    m_viewBtns.at(2)->setChecked(v == FileView::Columns);
    m_viewBtns.at(3)->setChecked(v == FileView::Gallery);
    const int at = int(fileviews::all().indexOf(v));
    if (at < m_viewActs.size()) m_viewActs.at(at)->setChecked(true);
    shapeTiles();
    if (focus) currentView()->setFocus();
    if (keep.isValid()) {
        currentView()->scrollTo(keep, other ? QAbstractItemView::PositionAtCenter : QAbstractItemView::EnsureVisible);
        // (Icons are laid out once they're shown.)
        QTimer::singleShot(0, this, [this, keep] { if (keep.isValid()) currentView()->scrollTo(keep); });
    }
    lookAtChosen();
    placeEmptyText();
}

void ServerPage::stepView(int steps)
{
    const FileView to = fileviews::stepped(m_fileView, steps);
    if (to != m_fileView) setFileView(to);
}

// A folder of films or shows has tall tiles, in the shape of a poster; one of pictures or plain folders flat ones.
void ServerPage::shapeTiles()
{
    bool tall = false;
    for (const RemoteEntry& e : m_model->entries()) {
        const core::files::Kind k = core::files::kindOf(e);
        if ((k == core::files::Kind::Folder || k == core::files::Kind::Video) && m_thumbs->has(pathOf(e))) {
            tall = true;
            break;
        }
    }
    m_grid->setTall(tall);
    m_gallery->strip()->setTall(tall);
}

void ServerPage::setEmptyText(const QString& text, bool shown)
{
    m_emptyText->setText(text);
    m_emptyText->setVisible(shown);
    placeEmptyText();
}

void ServerPage::placeEmptyText()
{
    m_emptyText->setGeometry(m_views->rect().adjusted(12, 40, -12, -40));
    m_emptyText->raise();
    if (m_chosen->isVisible()) m_chosen->place();
}

void ServerPage::selectNames(const QStringList& names, bool scroll)
{
    if (names.isEmpty()) return;
    const QSet<QString> want(names.begin(), names.end());
    QItemSelection sel;
    QModelIndex first;
    for (int r = 0; r < m_sort->rowCount(); ++r) {
        const RemoteEntry* e = m_model->at(m_sort->mapToSource(m_sort->index(r, 0)).row());
        if (!e || !want.contains(e->name)) continue;
        sel.select(m_sort->index(r, 0), m_sort->index(r, RemoteModel::ColumnCount - 1));
        if (!first.isValid()) first = m_sort->index(r, 0);
    }
    if (!first.isValid()) return;
    m_table->selectionModel()->select(sel, QItemSelectionModel::ClearAndSelect);
    m_table->selectionModel()->setCurrentIndex(first, QItemSelectionModel::NoUpdate);
    if (scroll) {
        currentView()->scrollTo(first, QAbstractItemView::PositionAtCenter);
        QTimer::singleShot(0, this, [this, i = QPersistentModelIndex(first)] { if (i.isValid()) currentView()->scrollTo(i); });
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Tabs

void ServerPage::resetTabs()
{
    m_tabChanging = true;
    while (m_tabBar->count() > 0) m_tabBar->remove(m_tabBar->count() - 1);
    m_tabs = {Tab()};
    m_tab = 0;
    m_tabBar->add(QStringLiteral("Files"), QString());
    m_tabChanging = false;
}

void ServerPage::nameTab()
{
    if (m_tab < 0 || m_tab >= m_tabs.size()) return;
    Tab& t = m_tabs[m_tab];
    t.path = m_path;
    t.trash = m_view == View::Trash;
    const QString name = m_view == View::Trash ? QStringLiteral("Trash") : m_view == View::Search ? QStringLiteral("\"%1\"").arg(m_searchText) : folderName(m_path);
    m_tabBar->setText(m_tab, name, m_view == View::Trash ? QStringLiteral("What was moved to the Trash") : m_path,
                      m_view == View::Trash ? QStringLiteral("trash") : m_view == View::Search ? QStringLiteral("search") : QStringLiteral("folder"));
    m_folderTitle->setText(m_view == View::Search ? QStringLiteral("Results for \"%1\"").arg(m_searchText) : name);
    m_filter->setPlaceholderText(m_view == View::Trash ? QStringLiteral("Search in the Trash") : QStringLiteral("Search in %1").arg(m_filter->fontMetrics().elidedText(folderName(m_path), Qt::ElideMiddle, 150)));
    keepTabs();
}

void ServerPage::keepTabs()
{
    if (m_sample) return;
    QStringList paths;
    for (const Tab& t : std::as_const(m_tabs))
        if (!t.path.isEmpty()) paths << t.path;
    const core::SshProfile* p = currentProfile();
    m_s.filesTabs = paths;
    m_s.filesTab = m_tab;
    m_s.filesTabsServer = p ? p->name : QString();
    saveSettingsSoon();
}

void ServerPage::newTab(const QString& path)
{
    if (!m_conn->isOpen() || m_transferring) return;
    const QString to = path.isEmpty() ? m_path : path;
    m_tabs[m_tab].path = m_path;
    m_tabs[m_tab].history = m_history;
    m_tabs[m_tab].trash = m_view == View::Trash;
    m_tabs << Tab{to, {}, false};
    m_tabChanging = true;
    m_tab = m_tabBar->add(folderName(to), to);
    m_tabBar->setCurrent(m_tab);
    m_tabChanging = false;
    m_history.clear();
    openFolder(to, Nav::Same);
}

void ServerPage::showTab(int i)
{
    if (i < 0 || i >= m_tabs.size() || i == m_tab) return;
    if (m_transferring || !m_conn->isOpen()) {   // (work on the server is for the folder shown)
        m_tabChanging = true;
        m_tabBar->setCurrent(m_tab);
        m_tabChanging = false;
        if (m_transferring) log(kBusy);
        return;
    }
    m_tabs[m_tab].history = m_history;
    m_tab = i;
    m_history = m_tabs.at(i).history;
    // The folder shown stays the one its commands work in until the other tab's rows are there.
    if (m_tabs.at(i).trash) {
        openTrash(m_tabs.at(i).path);
    } else {
        openFolder(m_tabs.at(i).path, Nav::Same);
    }
}

void ServerPage::closeTab(int i)
{
    if (m_tabs.size() < 2 || i < 0 || i >= m_tabs.size() || m_transferring) return;
    const bool shown = i == m_tab;
    m_tabs.removeAt(i);
    m_tabChanging = true;
    m_tabBar->remove(i);
    if (!shown) {
        if (i < m_tab) --m_tab;
        m_tabBar->setCurrent(m_tab);
        m_tabChanging = false;
        keepTabs();
        return;
    }
    m_tab = qMin(i, int(m_tabs.size()) - 1);   // the one that was beside it
    m_tabBar->setCurrent(m_tab);
    m_tabChanging = false;
    m_history = m_tabs.at(m_tab).history;
    if (m_tabs.at(m_tab).trash) {
        openTrash(m_tabs.at(m_tab).path);
    } else {
        openFolder(m_tabs.at(m_tab).path, Nav::Same);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Menus

void ServerPage::viewMenu(QMenu* m)
{
    for (int i = 0; i < m_viewActs.size(); ++i) {
        if (i == int(fileviews::all().indexOf(FileView::Columns))) m->addSeparator();
        m->addAction(m_viewActs.at(i));
    }
}

void ServerPage::sortMenu(QMenu* m)
{
    const QHeaderView* hh = m_table->horizontalHeader();
    const int now = hh->sortIndicatorSection();
    auto* by = new QActionGroup(m);
    for (int c = 0; c < RemoteModel::ColumnCount; ++c) {
        QAction* a = m->addAction(m_model->headerData(c, Qt::Horizontal, Qt::DisplayRole).toString());
        a->setCheckable(true);
        a->setChecked(c == now);
        by->addAction(a);
        connect(a, &QAction::triggered, this, [this, c] { sortBy(c, Qt::SortOrder(m_model->headerData(c, Qt::Horizontal, Qt::InitialSortOrderRole).toInt())); });
    }
    m->addSeparator();
    auto* order = new QActionGroup(m);
    for (const Qt::SortOrder o : {Qt::AscendingOrder, Qt::DescendingOrder}) {
        const QString text = now == RemoteModel::Modified ? (o == Qt::AscendingOrder ? QStringLiteral("Oldest First") : QStringLiteral("Newest First"))
                             : now == RemoteModel::Size   ? (o == Qt::AscendingOrder ? QStringLiteral("Smallest First") : QStringLiteral("Largest First"))
                                                          : (o == Qt::AscendingOrder ? QStringLiteral("A to Z") : QStringLiteral("Z to A"));
        QAction* a = m->addAction(text);
        a->setCheckable(true);
        a->setChecked(hh->sortIndicatorOrder() == o);
        order->addAction(a);
        connect(a, &QAction::triggered, this, [this, now, o] { sortBy(now, o); });
    }
}

void ServerPage::sortBy(int column, Qt::SortOrder order)
{
    m_table->sortByColumn(column, order);
    updateButtons();
}

void ServerPage::newMenu(const QPoint& at)
{
    QMenu m(this);
    m.addAction(QStringLiteral("New Folder…"), this, &ServerPage::newFolder)->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+N")));
    m.addAction(QStringLiteral("New Text File…"), this, &ServerPage::newTextFile);
    if (!m_s.filesCommandRow) {   // the quiet look's + has Upload too
        m.addSeparator();
        m.addAction(QStringLiteral("Upload Files…"), this, &ServerPage::uploadFiles);
        m.addAction(QStringLiteral("Upload Folder…"), this, &ServerPage::uploadFolder);
    }
    m.exec(at);
}

// "…": what the row of commands has no button for.
void ServerPage::moreMenu(const QPoint& at)
{
    QMenu m(this);
    m.setToolTipsVisible(true);
    const bool sel = !selectedEntries().isEmpty(), trash = m_view == View::Trash;
    const QString none = QStringLiteral("Choose files or folders in the list first.");
    const auto add = [&](const QString& text, auto slot, bool on = true, const QString& why = {}, const QKeySequence& keys = {}) {
        QAction* a = m.addAction(text, this, slot);
        if (!keys.isEmpty()) a->setShortcut(keys);
        menus::setAvailable(a, on && !m_transferring, m_transferring ? kBusy : why);
        return a;
    };
    if (!m_s.filesCommandRow) {
        sortMenu(m.addMenu(QStringLiteral("Sort By")));
        viewMenu(m.addMenu(QStringLiteral("View")));
        m.addSeparator();
    }
    if (trash) {
        add(QStringLiteral("Empty Trash…"), [this] { emptyTrash(); }, !m_trashItems.isEmpty(), QStringLiteral("The Trash is empty."));
    } else {
        add(QStringLiteral("Paste"), [this] { paste(); }, !m_clip.paths.isEmpty(), QStringLiteral("Nothing cut or copied yet."), QKeySequence::Paste);
        add(QStringLiteral("Duplicate"), [this] { duplicateSelection(); }, sel, none, QKeySequence(Qt::CTRL | Qt::Key_D));
        QMenu* zip = m.addMenu(QStringLiteral("Compress"));
        zip->addAction(QStringLiteral("To a .zip File"), this, [this] { compressSelection(core::remote::ArchiveKind::Zip); });
        zip->addAction(QStringLiteral("To a .tar.gz File"), this, [this] { compressSelection(core::remote::ArchiveKind::TarGz); });
        menus::setAvailable(zip->menuAction(), sel && !m_transferring, none);
        add(QStringLiteral("Delete Permanently…"), [this] { deleteSelectedForever(); }, sel, none, QKeySequence(Qt::SHIFT | Qt::Key_Delete));
        m.addSeparator();
        add(m_undo.isEmpty() ? QStringLiteral("Undo") : QStringLiteral("Undo %1").arg(undoText()), [this] { undo(); }, !m_undo.isEmpty(), QStringLiteral("Nothing to undo."),
            QKeySequence::Undo);
        add(QStringLiteral("Open Console Here"), [this] { if (const core::SshProfile* p = currentProfile()) emit openConsole(*p, m_path); });
    }
    add(QStringLiteral("Properties"), [this] { showProperties(); }, !trash || sel, none, QKeySequence(Qt::ALT | Qt::Key_Return));
    m.addSeparator();
    m.addAction(m_hiddenAct);
    m.addAction(m_previewAct);
    m.addAction(m_commandRowAct);
    m.exec(at);
}

void ServerPage::buildMenu()
{
    m_menu = new QMenu(QStringLiteral("&Files"), this);
    m_menu->setToolTipsVisible(true);
    QAction* connectAct = m_menu->addAction(QStringLiteral("&Connect"), this, &ServerPage::connectCurrent);
    QAction* disconnectAct = m_menu->addAction(QStringLiteral("&Disconnect"), this, &ServerPage::disconnect);
    m_menu->addAction(QStringLiteral("&Add Server…"), this, &ServerPage::addServer);
    QAction* phoneAct = m_menu->addAction(QStringLiteral("Add to &Phone…"), this, &ServerPage::addToPhone);
    connect(m_menu, &QMenu::aboutToShow, this, [this, phoneAct] {
        menus::setAvailable(phoneAct, currentProfile() != nullptr, QStringLiteral("Add a server first."));
    });
    m_menu->addSeparator();

    // Commands of the list. Those whose keys a text box also has (Ctrl+C, Ctrl+V, Ctrl+A, Delete...) work while the
    // list has the focus only; in the path or search box those keys are the text's.
    auto listAct = [this](QMenu* menu, const QString& text, auto slot, const QKeySequence& keys = {}) {
        QAction* a = menu->addAction(text, this, slot);
        if (!keys.isEmpty()) {
            a->setShortcut(keys);
            a->setShortcutContext(Qt::WidgetWithChildrenShortcut);
            m_views->addAction(a);
        }
        m_fileActions << a;
        return a;
    };
    auto pageAct = [this](QMenu* menu, const QString& text, auto slot, const QKeySequence& keys = {}) {
        QAction* a = menu->addAction(text, this, slot);
        if (!keys.isEmpty()) a->setShortcut(keys);
        m_fileActions << a;
        return a;
    };
    listAct(m_menu, QStringLiteral("Cu&t"), [this] { copySelection(true); }, QKeySequence::Cut);
    listAct(m_menu, QStringLiteral("&Copy"), [this] { copySelection(false); }, QKeySequence::Copy);
    listAct(m_menu, QStringLiteral("&Paste"), [this] { paste(); }, QKeySequence::Paste);
    listAct(m_menu, QStringLiteral("D&uplicate"), [this] { duplicateSelection(); }, QKeySequence(Qt::CTRL | Qt::Key_D));
    listAct(m_menu, QStringLiteral("&Rename…"), [this] { renameSelection(); }, QKeySequence(Qt::Key_F2));
    listAct(m_menu, QStringLiteral("Move to &Trash"), [this] { if (m_view == View::Trash) deleteSelectedForever(); else trashSelection(); }, QKeySequence(Qt::Key_Delete));
    listAct(m_menu, QStringLiteral("Delete &Permanently…"), [this] { deleteSelectedForever(); }, QKeySequence(Qt::SHIFT | Qt::Key_Delete));
    listAct(m_menu, QStringLiteral("Propert&ies"), [this] { showProperties(); }, QKeySequence(Qt::ALT | Qt::Key_Return));
    listAct(m_menu, QStringLiteral("Copy Pat&h"), [this] {
        QStringList paths;
        for (const RemoteEntry& e : selectedEntries()) paths << pathOf(e);
        QApplication::clipboard()->setText(paths.isEmpty() ? m_path : paths.join(QLatin1Char('\n')));
        log(QStringLiteral("Copied the path."));
    }, QKeySequence(QStringLiteral("Ctrl+Shift+C")));
    m_undoAct = listAct(m_menu, QStringLiteral("&Undo"), [this] { undo(); }, QKeySequence::Undo);
    m_menu->addSeparator();
    pageAct(m_menu, QStringLiteral("&New Folder…"), [this] { newFolder(); }, QKeySequence(QStringLiteral("Ctrl+Shift+N")));
    pageAct(m_menu, QStringLiteral("New Te&xt File…"), [this] { newTextFile(); });
    pageAct(m_menu, QStringLiteral("&Upload Files…"), [this] { uploadFiles(); });
    pageAct(m_menu, QStringLiteral("Upload &Folder…"), [this] { uploadFolder(); });
    pageAct(m_menu, QStringLiteral("D&ownload…"), [this] { downloadSelected(); });
    QMenu* archive = m_menu->addMenu(QStringLiteral("Co&mpress"));
    pageAct(archive, QStringLiteral("To a .&zip File"), [this] { compressSelection(core::remote::ArchiveKind::Zip); });
    pageAct(archive, QStringLiteral("To a .&tar.gz File"), [this] { compressSelection(core::remote::ArchiveKind::TarGz); });
    pageAct(m_menu, QStringLiteral("&Extract Here"), [this] { extractSelection(false); });
    pageAct(m_menu, QStringLiteral("Extract to a &Folder"), [this] { extractSelection(true); });
    m_menu->addSeparator();
    QMenu* tabs = m_menu->addMenu(QStringLiteral("Ta&bs"));
    pageAct(tabs, QStringLiteral("&New Tab"), [this] { newTab(); }, QKeySequence(Qt::CTRL | Qt::Key_T));
    QAction* closeAct = pageAct(tabs, QStringLiteral("&Close Tab"), [this] { closeTab(m_tab); }, QKeySequence(Qt::CTRL | Qt::Key_W));
    QAction* nextAct = pageAct(tabs, QStringLiteral("N&ext Tab"), [this] { m_tabBar->setCurrent((m_tab + 1) % int(m_tabs.size())); }, QKeySequence(Qt::CTRL | Qt::Key_Tab));
    QAction* prevAct = pageAct(tabs, QStringLiteral("&Previous Tab"), [this] { m_tabBar->setCurrent((m_tab + int(m_tabs.size()) - 1) % int(m_tabs.size())); },
                               QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab));
    QMenu* go = m_menu->addMenu(QStringLiteral("&Go"));
    // Along the folders opened, as File Explorer: the mouse's back and forward buttons do the same.
    QAction* backAct = pageAct(go, QStringLiteral("&Back"), [this] { back(); }, QKeySequence(Qt::ALT | Qt::Key_Left));
    QAction* forwardAct = pageAct(go, QStringLiteral("&Forward"), [this] { forward(); }, QKeySequence(Qt::ALT | Qt::Key_Right));
    QAction* upAct = pageAct(go, QStringLiteral("Folder &Above"), [this] { up(); }, QKeySequence(Qt::ALT | Qt::Key_Up));
    go->addSeparator();
    pageAct(go, QStringLiteral("&Home Folder"), [this] { if (!m_home.isEmpty()) openFolder(m_home); }, QKeySequence(Qt::ALT | Qt::Key_Home));
    pageAct(go, QStringLiteral("&System Drive"), [this] { openFolder(QStringLiteral("/")); });
    pageAct(go, QStringLiteral("&Trash"), [this] { openTrash(); });
    pageAct(go, QStringLiteral("Type a &Path…"), [this] { m_pathBar->edit(); }, QKeySequence(Qt::CTRL | Qt::Key_L));
    QMenu* view = m_menu->addMenu(QStringLiteral("&View"));
    auto* group = new QActionGroup(this);
    // File Explorer's keys: Ctrl+Shift+1 the largest, 6 Details.
    const QHash<int, int> digit = {{int(FileView::ExtraLarge), 1}, {int(FileView::Large), 2}, {int(FileView::Medium), 3}, {int(FileView::Small), 4},
                                   {int(FileView::List), 5}, {int(FileView::Details), 6}, {int(FileView::Columns), 7}, {int(FileView::Gallery), 8}};
    for (const FileView v : fileviews::all()) {
        auto* a = new QAction(fileviews::title(v), this);
        a->setCheckable(true);
        a->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+%1").arg(digit.value(int(v)))));
        group->addAction(a);
        connect(a, &QAction::triggered, this, [this, v] { setFileView(v); });
        m_viewActs << a;
    }
    viewMenu(view);
    view->addSeparator();
    QAction* larger = view->addAction(QStringLiteral("La&rger"), this, [this] { stepView(1); });
    larger->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Plus));
    QAction* smaller = view->addAction(QStringLiteral("S&maller"), this, [this] { stepView(-1); });
    smaller->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Minus));
    view->addSeparator();
    m_commandRowAct = view->addAction(QStringLiteral("&Tabs and Commands"));
    m_commandRowAct->setCheckable(true);
    m_commandRowAct->setChecked(m_s.filesCommandRow);
    m_commandRowAct->setShortcut(QKeySequence(Qt::ALT | Qt::Key_T));
    m_commandRowAct->setToolTip(QStringLiteral("Off: the quiet look, with the folder's name large and the commands in a bar that comes up when something is chosen."));
    connect(m_commandRowAct, &QAction::toggled, this, &ServerPage::setCommandRow);
    m_previewAct = view->addAction(QStringLiteral("&Details Pane"));
    m_previewAct->setCheckable(true);
    m_previewAct->setChecked(previewShown());
    m_previewAct->setShortcut(QKeySequence(Qt::ALT | Qt::Key_P));
    connect(m_previewAct, &QAction::triggered, this, &ServerPage::togglePreview);
    m_hiddenAct = view->addAction(QStringLiteral("Show &Hidden Files"));
    m_hiddenAct->setCheckable(true);
    m_hiddenAct->setChecked(m_s.serverShowHidden);
    m_hiddenAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_H));
    connect(m_hiddenAct, &QAction::toggled, this, &ServerPage::setShowHidden);
    view->addSeparator();
    pageAct(view, QStringLiteral("&Search"), [this] { focusSearch(); }, QKeySequence(Qt::CTRL | Qt::Key_K));
    pageAct(view, QStringLiteral("&Refresh"), [this] { showAgain(); }, QKeySequence(Qt::Key_F5));
    m_menu->addSeparator();
    pageAct(m_menu, QStringLiteral("Open &Console Here"), [this] {
        if (const core::SshProfile* p = currentProfile()) emit openConsole(*p, m_path);
    });

    // Greyed-out commands say why (hovered); they work again when the menu closes.
    connect(m_menu, &QMenu::aboutToShow, this, [this, connectAct, disconnectAct, backAct, forwardAct, upAct, closeAct, nextAct, prevAct] {
        const bool open = m_conn->isOpen();
        const QString notOpen = currentProfile() ? QStringLiteral("Connect to the server first.") : QStringLiteral("Add a server first.");
        menus::setAvailable(connectAct, !open && currentProfile() && !m_connecting,
                            open ? QStringLiteral("Already connected.") : m_connecting ? QStringLiteral("Connecting now.") : notOpen);
        menus::setAvailable(disconnectAct, open, QStringLiteral("Not connected."));
        const QList<RemoteEntry> sel = selectedEntries();
        const QString none = QStringLiteral("Choose files or folders in the list first.");
        const bool trash = m_view == View::Trash;
        for (QAction* a : std::as_const(m_fileActions)) {
            const QString t = QString(a->text()).remove(QLatin1Char('&'));
            bool on = open && !m_transferring;
            QString why = !open ? notOpen : kBusy;
            auto need = [&](bool ok, const QString& reason) {
                if (on && !ok) {
                    on = false;
                    why = reason;
                }
            };
            if (t == QLatin1String("Cut") || t == QLatin1String("Copy") || t == QLatin1String("Duplicate") || t == QLatin1String("Rename…") ||
                t == QLatin1String("Move to Trash") || t == QLatin1String("Download…") || t.startsWith(QLatin1String("To a .")))
                need(!sel.isEmpty(), none);
            if (t == QLatin1String("Delete Permanently…")) need(!sel.isEmpty(), none);
            if (t == QLatin1String("Paste")) need(!m_clip.paths.isEmpty(), QStringLiteral("Nothing cut or copied yet."));
            if (t == QLatin1String("Undo")) need(!m_undo.isEmpty(), QStringLiteral("Nothing to undo."));
            if (t.startsWith(QLatin1String("Extract"))) {
                bool any = false;
                for (const RemoteEntry& e : sel) any = any || (!e.isDir && core::remote::isArchive(e.name));
                need(any, QStringLiteral("Choose an archive (.zip, .tar.gz, .7z, .rar...) first."));
            }
            if (trash && (t == QLatin1String("Cut") || t == QLatin1String("Copy") || t == QLatin1String("Paste") || t == QLatin1String("Duplicate") ||
                          t == QLatin1String("Rename…") || t == QLatin1String("Move to Trash") || t.startsWith(QLatin1String("New Folder")) ||
                          t.startsWith(QLatin1String("New Text")) || t.startsWith(QLatin1String("Upload")) || t.startsWith(QLatin1String("Download")) ||
                          t.startsWith(QLatin1String("To a .")) || t.startsWith(QLatin1String("Extract"))))
                need(false, QStringLiteral("Not in the Trash: Restore puts items back first."));
            menus::setAvailable(a, on, why);
        }
        if (m_undoAct) m_undoAct->setText(m_undo.isEmpty() ? QStringLiteral("&Undo") : QStringLiteral("&Undo %1").arg(undoText()));
        if (open && !m_transferring) {
            menus::setAvailable(backAct, canGoBack() || m_view != View::Folder, QStringLiteral("No folder before this one yet."));
            menus::setAvailable(forwardAct, canGoForward(), QStringLiteral("Nothing to go forward to: go Back first."));
            menus::setAvailable(upAct, !m_path.isEmpty() && m_path != QLatin1String("/"), QStringLiteral("This is the top folder (/)."));
            for (QAction* a : {closeAct, nextAct, prevAct}) menus::setAvailable(a, m_tabs.size() > 1, QStringLiteral("There is only one tab."));
        }
    });
    connect(m_menu, &QMenu::aboutToHide, this, [this] { if (m_undoAct) m_undoAct->setText(QStringLiteral("&Undo")); });
}

// The servers, the chosen one's commands, and how it is doing.
void ServerPage::fillServerMenu(QMenu* m)
{
    const core::SshProfile* cur = currentProfile();
    const bool open = m_conn->isOpen();
    if (m_s.servers.size() > 1) {
        auto* group = new QActionGroup(m);
        for (const core::SshProfile& p : std::as_const(m_s.servers)) {
            QAction* a = m->addAction(p.name);
            a->setCheckable(true);
            a->setChecked(cur && p.name == cur->name);
            a->setToolTip(!p.host.isEmpty() && !p.tailscaleHost.isEmpty() ? QStringLiteral("At home: %1\nThrough Tailscale: %2").arg(p.host, p.tailscaleHost)
                                                                          : p.user + QLatin1Char('@') + p.address());
            menus::setAvailable(a, !m_transferring && !m_connecting, m_connecting ? QStringLiteral("Connecting now.") : kBusy, a->toolTip());
            group->addAction(a);
            connect(a, &QAction::triggered, this, [this, name = p.name] { chooseServer(name); });
        }
        m->addSeparator();
    }
    if (cur) {
        if (open) m->addAction(QStringLiteral("Disconnect"), this, &ServerPage::disconnect);
        else
            menus::setAvailable(m->addAction(QStringLiteral("Connect"), this, &ServerPage::connectCurrent), !m_connecting && !m_transferring,
                                m_connecting ? QStringLiteral("Connecting now.") : kBusy);
        menus::setAvailable(m->addAction(QStringLiteral("Edit…"), this, [this] { editServer(); }), !m_connecting, QStringLiteral("Connecting now."));
        menus::setAvailable(m->addAction(QStringLiteral("Remove"), this, &ServerPage::removeServer), !m_connecting, QStringLiteral("Connecting now."));
        m->addAction(QStringLiteral("Add to Phone…"), this, &ServerPage::addToPhone)
            ->setToolTip(QStringLiteral("Shows a QR code: the phone app scans it and has this server's settings (never the password)."));
    }
    m->addAction(QStringLiteral("Add Server…"), this, &ServerPage::addServer);
    if ((open || m_sample) && !m_statusLines.isEmpty()) {
        m->addSeparator();
        for (const QString& l : m_statusLines.split(QLatin1Char('\n'))) m->addAction(l)->setEnabled(false);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Servers

const core::SshProfile* ServerPage::currentProfile() const
{
    for (const core::SshProfile& p : m_s.servers)
        if (p.name == m_s.currentServer) return &p;
    return m_s.servers.isEmpty() ? nullptr : &m_s.servers.first();
}

core::SshProfile* ServerPage::editableProfile() { return const_cast<core::SshProfile*>(currentProfile()); }

bool ServerPage::isConnected() const { return m_conn->isOpen(); }

void ServerPage::refreshServerButtons()
{
    const core::SshProfile* p = currentProfile();
    const bool open = m_conn->isOpen();
    QString sub, tone = QStringLiteral("idle");
    if (m_sample) {
        sub = QStringLiteral("at home, 2 ms");
        tone = QStringLiteral("ok");
    } else if (!p) {
        sub = QStringLiteral("none added yet");
    } else if (m_connecting) {
        sub = QStringLiteral("connecting…");
    } else if (open) {
        const core::SshRoute& r = m_conn->route();
        sub = r.tailscale ? QStringLiteral("through Tailscale") : m_conn->profile().tailscaleHost.isEmpty() ? QStringLiteral("connected") : QStringLiteral("at home");
        if (m_ping >= 0) sub += QStringLiteral(", %1 ms").arg(qMax(1, m_ping));
        tone = QStringLiteral("ok");
    } else {
        sub = QStringLiteral("not connected");
    }
    const QString name = p ? p->name : QStringLiteral("Server");
    m_pathBar->setLook(!m_s.filesCommandRow, name);
    m_serverPill->setServer(name, sub, tone);
    m_serverCard->setServer(name, sub.left(1).toUpper() + sub.mid(1), tone);
}

void ServerPage::serversEdited()
{
    refreshServerButtons();
    updateButtons();
    emit serversChanged();
}

void ServerPage::chooseServer(const QString& name)
{
    if (name == m_s.currentServer) return;
    const bool was = m_conn->isOpen();
    if (was) disconnect();
    m_s.currentServer = name;
    m_connectError.clear();
    saveSettingsSoon();
    refreshServerButtons();
    fillPlaces();
    updateButtons();
    if (was) connectCurrent();   // from one server to the other
}

static QStringList namesExcept(const QList<core::SshProfile>& list, const QString& except)
{
    QStringList n;
    for (const core::SshProfile& p : list)
        if (p.name != except) n << p.name;
    return n;
}

void ServerPage::addServer()
{
    core::SshProfile p;
    ServerDialog d(p, namesExcept(m_s.servers, QString()), this);
    if (d.exec() != QDialog::Accepted) return;
    p = d.profile();
    if (d.secretTyped() && !d.secret().isEmpty()) secrets::save(serverSecretName(p), d.secret());
    if (m_conn->isOpen()) disconnect();
    m_s.servers << p;
    m_s.currentServer = p.name;
    m_connectError.clear();
    refreshServerButtons();
    fillPlaces();
    saveSettingsSoon();
    emit serversChanged();
    log(QStringLiteral("%1 added.").arg(p.name));
    updateButtons();
}

void ServerPage::editServer(const QString& name)
{
    const core::SshProfile* cur = currentProfile();
    for (const core::SshProfile& x : std::as_const(m_s.servers))
        if (!name.isEmpty() && x.name == name) cur = &x;
    if (!cur) return;
    const bool shown = cur->name == m_s.currentServer;   // (another page asked for another one)
    const core::SshProfile old = *cur;
    ServerDialog d(old, namesExcept(m_s.servers, old.name), this);
    if (d.exec() != QDialog::Accepted) return;
    core::SshProfile p = d.profile();
    p.pinned = old.pinned;   // Places' folders aren't in the dialog
    p.recent = old.recent;
    for (core::SshProfile& x : m_s.servers)
        if (x.name == old.name) x = p;
    if (p.name != old.name) {   // the saved secret follows the new name
        const QString secret = secrets::load(serverSecretName(old));
        if (!secret.isEmpty()) secrets::save(serverSecretName(p), secret);
        secrets::remove(serverSecretName(old));
    }
    if (d.secretTyped()) {
        if (d.secret().isEmpty()) secrets::remove(serverSecretName(p));
        else secrets::save(serverSecretName(p), d.secret());
    }
    if (shown) {
        m_s.currentServer = p.name;
        m_connectError.clear();
    }
    if (m_s.filesTabsServer == old.name) m_s.filesTabsServer = p.name;
    refreshServerButtons();
    fillPlaces();
    saveSettingsSoon();
    emit serversChanged();
    if (shown && m_conn->isOpen()) disconnect();
    updateButtons();
}

void ServerPage::removeServer()
{
    const core::SshProfile* cur = currentProfile();
    if (!cur) return;
    const QString name = cur->name;
    if (QMessageBox::question(this, QStringLiteral("Remove Server"),
                              QStringLiteral("Remove %1 from the list? Nothing on the server changes.").arg(name)) != QMessageBox::Yes)
        return;
    if (m_conn->isOpen()) disconnect();
    secrets::remove(serverSecretName(*cur));
    for (int i = 0; i < m_s.servers.size(); ++i)
        if (m_s.servers.at(i).name == name) m_s.servers.removeAt(i--);
    m_s.currentServer = m_s.servers.isEmpty() ? QString() : m_s.servers.first().name;
    refreshServerButtons();
    fillPlaces();
    saveSettingsSoon();
    emit serversChanged();
    updateButtons();
}

// The address in use, when the server has two: " at home (192.168.1.20)", " through Tailscale (100.101.102.103)".
QString ServerPage::wayText() const
{
    const core::SshRoute& r = m_conn->route();
    if (r.host.isEmpty() || (!r.tailscale && m_conn->profile().tailscaleHost.isEmpty())) return {};
    return r.tailscale ? QStringLiteral(" through Tailscale (%1)").arg(r.host) : QStringLiteral(" at home (%1)").arg(r.host);
}

// The chosen server's settings as a QR code for the phone app.
void ServerPage::addToPhone()
{
    const core::SshProfile* p = currentProfile();
    if (!p) return;
    const bool here = m_conn->isOpen() && m_conn->profile().name == p->name;
    PhoneCodeDialog d(*p, here ? m_conn->fingerprint() : QString(), this);
    d.exec();
}

void ServerPage::connectCurrent()
{
    const core::SshProfile* cur = currentProfile();
    if (!cur || m_connecting || m_conn->isOpen()) return;
    const core::SshProfile p = *cur;
    m_connecting = true;
    m_connectError.clear();
    updateButtons();
    log(QStringLiteral("Connecting to %1 (%2@%3)…").arg(p.name, p.user, p.address()));
    connectServer(m_conn, p, this, [this, p](bool ok, const QString& error) {
        m_connecting = false;
        if (!ok) {
            m_jellyfinPath.clear();
            m_connectError = error;
            log(QStringLiteral("Couldn't connect to %1: %2").arg(p.name, error));
            updateButtons();
            return;
        }
        log(QStringLiteral("Connected to %1%2.").arg(p.name, wayText()));
        m_home = m_conn->home();
        m_thumbs->start(m_conn);
        // Undo is for the server the work was done on.
        const QString who = QStringLiteral("%1@%2:%3").arg(p.user, p.host).arg(p.port);
        if (who != m_undoFor) m_undo.clear();
        m_undoFor = who;
        m_drives.clear();
        m_drivesAsked = false;
        m_recentShown = p.recent;   // the newest first; from now on each one stays where it is
        // The tabs from before, or one with the folder last open (on this server, not on another one).
        const bool sameServer = m_s.filesTabsServer.isEmpty() || m_s.filesTabsServer == p.name;
        QString start = sameServer && !m_s.serverPath.isEmpty() ? m_s.serverPath : p.mediaFolder;
        if (start.isEmpty()) start = QStringLiteral(".");
        resetTabs();
        if (m_s.filesTabsServer == p.name && m_s.filesTabs.size() > 1) {
            m_tabChanging = true;
            const QStringList paths = m_s.filesTabs;
            const int at = qBound(0, m_s.filesTab, int(paths.size()) - 1);
            m_tabs.clear();
            for (int i = 0; i < paths.size(); ++i) {
                m_tabs << Tab{paths.at(i), {}, false};
                if (i > 0) m_tabBar->add(folderName(paths.at(i)), paths.at(i));
                m_tabBar->setText(i, folderName(paths.at(i)), paths.at(i));
            }
            m_tab = at;
            m_tabBar->setCurrent(at);
            m_tabChanging = false;
            start = paths.at(at);
        }
        fillPlaces();
        updateButtons();
        refreshStatus();
        openFolder(start, Nav::Same);
        if (!m_jellyfinPath.isEmpty()) showJellyfinPath(std::exchange(m_jellyfinPath, {}));
        lookAtDrives();
        countTrash();
    }, [this](const core::SshProfile& np) {   // Set Up Key Sign-In ran: the server's settings changed
        storeServer(m_s.servers, np);
        saveSettingsSoon();
        refreshServerButtons();
        log(QStringLiteral("Key sign-in set up for %1: no password is needed from now on.").arg(np.name));
    });
}

void ServerPage::showJellyfinPath(const QString& path)
{
    if (path.isEmpty() || m_sample) return;
    if (!m_conn->isOpen()) {
        m_jellyfinPath = path;
        return connectCurrent();
    }
    struct Found {
        QString path;
        bool folder = false;
    };
    m_conn->run<Found>([path](core::SshSession& s) {
        Found f;
        const auto there = [&](const QString& p) {
            RemoteEntry e;
            QString why;
            if (p.isEmpty() || !s.stat(p, &e, &why)) return false;
            f = {p, e.isDir};
            return true;
        };
        if (there(path)) return f;
        QByteArray out;
        int code = 0;
        QString why;
        if (s.exec(core::jelly::mountsCommand(), &out, nullptr, &code, &why)) there(core::jelly::onServer(path, QString::fromUtf8(out)));
        return f;
    }, [this, path](const Found& f) {
        if (!m_conn->isOpen()) return;
        if (f.path.isEmpty()) return log(QStringLiteral("Jellyfin has it at %1, but that isn't on this server. If Jellyfin runs in Docker, this user name may not ask Docker which folder it is.").arg(path));
        if (f.folder) return openFolder(f.path);
        m_selectAfter = {baseName(f.path)};
        openFolder(core::parentRemote(f.path));
    });
}

void ServerPage::disconnect()
{
    m_thumbs->stop();
    m_conn->close();
    ++m_listSeq;   // a listing still on its way isn't shown any more
    ++m_previewSeq;
    *m_previewNow = m_previewSeq;
    m_history.clear();   // the history belongs to this connection, and so does the folder
    m_path.clear();
    m_selectAfter.clear();
    m_view = View::Folder;
    m_trashItems.clear();
    m_trashCount = -1;
    m_ping = -1;
    m_statusLines.clear();
    m_previewPath.clear();
    {
        const QSignalBlocker b(m_filter);
        m_filter->clear();
        m_sort->setFilterText(QString());
    }
    m_model->setEntries({});
    m_model->setKindHeader(QStringLiteral("Type"));
    m_columns->forget();
    m_gallery->showItem(QString(), nullptr);
    m_pathBar->setPath(QString());
    m_folderTitle->clear();
    m_filter->setPlaceholderText(QStringLiteral("Search"));
    m_preview->showMessage(QStringLiteral("Not connected."));
    m_drives.clear();
    m_recentShown.clear();
    m_placeChosen.clear();
    m_home.clear();
    resetTabs();
    fillPlaces();
    log(QStringLiteral("Disconnected."));
    updateButtons();
}

void ServerPage::refreshStatus()
{
    const core::SshProfile* p = currentProfile();
    if (!p) return;
    const QString media = p->mediaFolder.isEmpty() ? QStringLiteral("/") : p->mediaFolder;
    // One command for all of it; each part says nothing if its tool isn't there.
    const QString cmd = QStringLiteral(
        "echo DISK; df -hP %1 2>/dev/null | tail -n 1; echo UP; uptime -p 2>/dev/null; echo JF; "
        "(systemctl is-active jellyfin 2>/dev/null || docker ps --filter name=jellyfin --format '{{.Status}}' 2>/dev/null) | head -n 1")
                            .arg(core::shellQuote(media));
    struct Status {
        QString out;
        int ping = -1;
    };
    m_conn->run<Status>([cmd](core::SshSession& s) {
        Status r;
        QElapsedTimer t;
        QString err;
        for (int i = 0; i < 2; ++i) {   // one question and its answer, the quicker of two
            t.start();
            if (s.realPath(QStringLiteral("."), &err).isEmpty()) break;
            const int ms = int(t.nsecsElapsed() / 1000000);
            r.ping = r.ping < 0 ? ms : qMin(r.ping, ms);
        }
        QByteArray out;
        int code = 0;
        s.exec(cmd, &out, nullptr, &code, &err);
        r.out = QString::fromUtf8(out);
        return r;
    }, [this, media](const Status& r) {
        if (!m_conn->isOpen()) return;
        m_ping = r.ping;
        QString disk, up, jf, section;
        for (const QString& line : r.out.split(QLatin1Char('\n'))) {
            const QString l = line.trimmed();
            if (l == QLatin1String("DISK") || l == QLatin1String("UP") || l == QLatin1String("JF")) { section = l; continue; }
            if (l.isEmpty()) continue;
            if (section == QLatin1String("DISK")) {
                const QStringList f = l.split(QLatin1Char(' '), Qt::SkipEmptyParts);   // Filesystem Size Used Avail Use% Mounted
                if (f.size() >= 6) disk = QStringLiteral("%1 free of %2 (%3 used) on %4").arg(f.at(3), f.at(1), f.at(4), f.at(5));
            } else if (section == QLatin1String("UP")) {
                up = l;
            } else if (section == QLatin1String("JF")) {
                // "inactive" from systemctl, then Docker's status: the last line that says something.
                if (l == QLatin1String("active")) jf = QStringLiteral("running");
                else if (l.startsWith(QLatin1String("Up"))) jf = QStringLiteral("running in Docker (%1)").arg(l);
                else if (jf.isEmpty()) jf = l;
            }
        }
        QStringList lines;
        lines << QStringLiteral("Connected to %1%2").arg(m_conn->profile().name, wayText());
        lines << (disk.isEmpty() ? QStringLiteral("Disk space of %1: unknown").arg(media) : QStringLiteral("Media drive: %1").arg(disk));
        lines << (jf.isEmpty() ? QStringLiteral("Jellyfin: not found as a service or Docker container") : QStringLiteral("Jellyfin: %1").arg(jf));
        if (!up.isEmpty()) lines << QStringLiteral("Server: %1").arg(up);
        m_statusLines = lines.join(QLatin1Char('\n'));
        refreshServerButtons();
    });
}

// ---------------------------------------------------------------------------------------------------------------
// Folders

// What's typed into the address bar, as a path: "~" is the home folder, a name alone is one in this folder, and
// backslashes (a path from Windows) are taken as slashes.
QString ServerPage::typedPath(const QString& text) const
{
    QString t = text.trimmed();
    if (t.size() > 1 && t.startsWith(QLatin1Char('"')) && t.endsWith(QLatin1Char('"'))) t = t.mid(1, t.size() - 2);
    if (t.contains(QLatin1Char('\\')) && !t.contains(QLatin1Char('/'))) t.replace(QLatin1Char('\\'), QLatin1Char('/'));
    if (t == QLatin1String("~") || t.startsWith(QLatin1String("~/"))) t = m_home + t.mid(1);
    else if (!t.startsWith(QLatin1Char('/'))) t = core::joinRemote(m_path.isEmpty() ? m_home : m_path, t);
    return QDir::cleanPath(t);
}

void ServerPage::openTyped(const QString& text)
{
    if (!m_conn->isOpen() || text.trimmed().isEmpty()) return;
    m_typed = text;
    openFolder(typedPath(text));
}

void ServerPage::suggestFolders(const QString& typedFolder)
{
    if (!m_conn->isOpen() || m_transferring) return;
    const QString folder = typedPath(typedFolder.isEmpty() ? QStringLiteral(".") : typedFolder);
    const bool hidden = m_s.serverShowHidden;
    m_conn->run<QStringList>([folder, hidden](core::SshSession& s) {
        QList<RemoteEntry> e;
        QString err;
        QStringList dirs;
        if (s.list(folder, &e, &err))
            for (const RemoteEntry& x : e)
                if (x.isDir && (hidden || !x.name.startsWith(QLatin1Char('.')))) dirs << x.name;
        return dirs;
    }, [this, typedFolder](const QStringList& dirs) { m_pathBar->setSuggestions(typedFolder, dirs); });
}

void ServerPage::nothingHere()
{
    if (m_view == View::Trash) setEmptyText(QStringLiteral("The Trash Is Empty"), m_trashItems.isEmpty());
    else setEmptyText(QStringLiteral("This Folder Is Empty"), m_view == View::Folder && !m_path.isEmpty() && m_model->entries().isEmpty());
}

void ServerPage::openFolder(const QString& path, Nav nav)
{
    const QString typed = std::exchange(m_typed, QString());
    if (!m_conn->isOpen() || path.isEmpty()) return;
    const int seq = ++m_listSeq;
    // A slow answer says so (a quick one would only flicker).
    QTimer::singleShot(350, this, [this, seq] {
        if (seq == m_listSeq && m_model->entries().isEmpty() && m_conn->isOpen()) setEmptyText(QStringLiteral("Reading the Folder…"), true);
    });
    struct Listing {
        bool ok = false, gone = false, file = false;
        QString path, error, df;
        QList<RemoteEntry> entries;
    };
    m_conn->run<Listing>([path](core::SshSession& s) {
        Listing l;
        l.path = s.realPath(path, &l.error);
        l.ok = !l.path.isEmpty() && s.list(l.path, &l.entries, &l.error);
        if (!l.ok) {   // a file's path, or nothing's
            RemoteEntry e;
            QString why;
            l.file = s.stat(path, &e, &why) && !e.isDir;
            l.gone = !l.file && why.contains(QLatin1String("No such"));
        }
        if (l.ok) {   // the drive's free space
            QByteArray out;
            int code = 0;
            QString e;
            s.exec(core::remote::freeSpaceCommand(l.path), &out, nullptr, &code, &e);
            l.df = QString::fromUtf8(out);
        }
        return l;
    }, [this, path, nav, seq, typed](const Listing& l) {
        if (seq != m_listSeq || !m_conn->isOpen()) return;   // another folder was asked for meanwhile
        ++m_listSeq;
        const QStringList select = std::exchange(m_selectAfter, {});
        if (l.file) {   // a file's path: its folder, with the file chosen
            m_selectAfter = {baseName(path)};
            openFolder(core::parentRemote(path), nav);
            return;
        }
        if (!l.ok) {
            const QString why = l.gone ? QStringLiteral("There is no folder %1 on the server.").arg(path) : QStringLiteral("Can't open %1: %2").arg(path, l.error);
            // A recent folder that was deleted or renamed: it isn't offered any more. (A pinned one the user takes out.)
            if (core::SshProfile* p = editableProfile(); l.gone && p && p->recent.contains(path)) {
                p->recent.removeAll(path);
                m_recentShown.removeAll(path);
                saveSettingsSoon();
                fillPlaces();
            }
            problem(why);
            nothingHere();   // what was shown stays
            markPlace();
            if (!typed.isEmpty()) m_pathBar->refuse(typed, why);
            if (nav == Nav::Same && m_path.isEmpty()) {   // the folder from last time is gone: the home folder
                m_s.serverPath.clear();
                if (path != m_home && !m_home.isEmpty()) openFolder(m_home, Nav::Same);
            }
            return;
        }
        // The history moves only when the folder changes (Refresh, or a path typed that's this one, leaves it).
        const QString from = m_path;
        if (nav == Nav::Same) {
        } else if (m_view == View::Folder)
            m_history.arrived(m_path, l.path, nav == Nav::Back ? core::FolderHistory::Step::Back
                                              : nav == Nav::Forward ? core::FolderHistory::Step::Forward
                                                                    : core::FolderHistory::Step::Go);
        else if (!m_path.isEmpty() && l.path != m_path)
            m_history.arrived(m_path, l.path, core::FolderHistory::Step::Go);
        const bool changed = l.path != m_path || m_view != View::Folder;
        // The same folder again keeps what's chosen and how far it was scrolled.
        QStringList chosen;
        int scrolled = -1;
        if (!changed && nav != Nav::Same) {
            for (const RemoteEntry& e : selectedEntries()) chosen << e.name;
            scrolled = currentView()->verticalScrollBar()->value();
        }
        m_view = View::Folder;
        m_searchText.clear();
        m_path = l.path;
        m_s.serverPath = m_path;
        saveSettingsSoon();
        m_pathBar->setPath(m_path);
        if (changed) {   // a new folder: the search box starts empty (as in Dolphin)
            const QSignalBlocker b(m_filter);
            m_filter->clear();
            m_sort->setFilterText(QString());
        }
        m_thumbs->look(m_path, l.entries);
        m_model->setKindHeader(QStringLiteral("Type"));
        m_model->setFolder(m_path);
        m_model->setEntries(l.entries, m_path != QLatin1String("/"));
        if (!core::remote::parseFreeSpace(l.df, &m_freeBytes, &m_diskTotal)) m_freeBytes = m_diskTotal = -1;
        // The folder's drive, as fresh as this answer.
        if (const int d = core::facts::driveOf(m_drives, m_path); d >= 0 && m_diskTotal == m_drives.at(d).total && m_freeBytes != m_drives.at(d).free) {
            m_drives[d].free = m_freeBytes;
            fillPlaces();
        }
        rememberRecent(m_path);
        markPlace();
        nameTab();
        showRightPage();
        setEmptyText(QStringLiteral("This Folder Is Empty"), l.entries.isEmpty());
        // The view chosen in this folder before, or the usual one. (The same folder again keeps what it has.)
        const FileView v = changed ? fileviews::fromKey(viewFor(m_path), usualView()) : m_fileView;
        if (v != m_fileView || v == FileView::Columns) setFileView(v, false);
        else shapeTiles();
        m_columns->setListing(m_path, l.entries);
        // Typing a name jumps to it (in the Name column).
        if (m_sort->rowCount() > 0) m_table->selectionModel()->setCurrentIndex(m_sort->index(0, RemoteModel::Name), QItemSelectionModel::NoUpdate);
        updateButtons();
        updateStatusLine();
        m_previewPath.clear();
        if (!select.isEmpty()) {   // what just came here
            selectNames(select, true);
            scrolled = -1;
        } else if (!chosen.isEmpty()) {
            selectNames(chosen, false);
        } else if (changed && !from.isEmpty() && core::parentRemote(from) == m_path && from != m_path) {
            selectNames({baseName(from)}, true);   // up from a folder: that one
        }
        if (scrolled >= 0) {
            currentView()->verticalScrollBar()->setValue(scrolled);
            QTimer::singleShot(0, this, [this, scrolled, now = m_listSeq] { if (now == m_listSeq) currentView()->verticalScrollBar()->setValue(scrolled); });
        }
        if (selectedEntries().isEmpty()) m_preview->showMessage(QStringLiteral("Choose a file to see it here."));
        emit listed();
    });
}

void ServerPage::showAgain()
{
    if (m_view == View::Trash) openTrash();
    else openFolder(m_path);
}

void ServerPage::listColumn(const QString& folder)
{
    if (m_sample || !m_conn->isOpen()) return;
    m_conn->run<QList<RemoteEntry>>([folder](core::SshSession& s) {
        QList<RemoteEntry> e;
        QString err;
        s.list(folder, &e, &err);
        return e;
    }, [this, folder](const QList<RemoteEntry>& e) { m_columns->setListing(folder, e); });
}

// The item chosen is shown large (Gallery), or its contents beside it (Columns).
void ServerPage::lookAtChosen()
{
    if (m_fileView == FileView::Gallery) {
        QModelIndex i = m_table->currentIndex();
        if (!i.isValid() || !m_table->selectionModel()->isRowSelected(i.row(), {})) {
            const QModelIndexList rows = m_table->selectionModel()->selectedRows();
            i = rows.isEmpty() ? QModelIndex() : rows.first();
        }
        const int row = i.isValid() ? m_sort->mapToSource(i).row() : -1;
        m_gallery->showItem(row < 0 ? QString() : m_model->pathAt(row), row < 0 ? nullptr : m_model->at(row));
        if (i.isValid()) m_gallery->strip()->scrollTo(i.siblingAtColumn(0));
    } else if (m_fileView == FileView::Columns && m_view == View::Folder) {
        const QList<RemoteEntry> sel = selectedEntries();
        m_columns->setPeek(sel.size() == 1 && sel.first().isDir ? pathOf(sel.first()) : QString());
    }
}

void ServerPage::openChosen(bool inNewTab)
{
    // The ".." row is never part of the selection's entries: opening it is going up.
    const QModelIndex cur = m_table->currentIndex();
    const QList<RemoteEntry> sel = selectedEntries();
    if (sel.isEmpty() && cur.isValid() && m_model->isParent(m_sort->mapToSource(cur).row()) && m_table->selectionModel()->isRowSelected(cur.row(), {})) {
        up();
        return;
    }
    if (sel.size() != 1 || m_view == View::Trash) return;   // (a folder in the Trash: restore it to open it)
    const RemoteEntry e = sel.first();
    if (e.isDir) {
        if (inNewTab) newTab(pathOf(e));
        else openFolder(pathOf(e));
        return;
    }
    // A picture large, anything else with its details: what's in a file of the server is shown here, never changed.
    if (core::files::kindOf(e) == core::files::Kind::Picture && m_fileView != FileView::Gallery) setFileView(FileView::Gallery, false);
    else if (!m_preview->isVisibleTo(this)) togglePreview();
}

void ServerPage::up()
{
    if (m_view != View::Folder) {   // out of a search or the Trash: the folder again
        openFolder(m_path);
        return;
    }
    if (!m_path.isEmpty() && m_path != QLatin1String("/")) openFolder(core::parentRemote(m_path));
}

void ServerPage::back()
{
    if (!m_conn->isOpen() || m_transferring) return;
    if (m_view != View::Folder) {   // a search or the Trash: Back is the folder it was opened from
        openFolder(m_path);
        return;
    }
    if (m_history.canGoBack()) openFolder(m_history.backTarget(), Nav::Back);
}

void ServerPage::forward()
{
    if (m_history.canGoForward() && m_conn->isOpen() && !m_transferring) openFolder(m_history.forwardTarget(), Nav::Forward);
}

bool ServerPage::eventFilter(QObject* watched, QEvent* e)
{
    // The mouse's back and forward buttons (M4, M5) anywhere on this page, as in File Explorer. Seen for the whole app,
    // so only clicks inside this page count.
    if (e->type() == QEvent::MouseButtonPress && isVisible()) {
        const auto* me = static_cast<QMouseEvent*>(e);
        if (me->button() == Qt::BackButton || me->button() == Qt::ForwardButton) {
            auto* w = qobject_cast<QWidget*>(watched);
            if (w && (w == this || isAncestorOf(w))) {
                if (me->button() == Qt::BackButton) back();
                else forward();
                return true;
            }
        }
    }
    // A middle click on a folder (or a place) opens it in a new tab.
    if ((e->type() == QEvent::MouseButtonPress || e->type() == QEvent::MouseButtonRelease || e->type() == QEvent::MouseButtonDblClick) && isVisible() &&
        static_cast<QMouseEvent*>(e)->button() == Qt::MiddleButton) {
        auto* w = qobject_cast<QWidget*>(watched);
        auto* view = w ? qobject_cast<QAbstractItemView*>(w->parentWidget()) : nullptr;
        if (view && view->viewport() == w && !qobject_cast<QHeaderView*>(view) && (view == m_places || m_views->isAncestorOf(view))) {
            const QString folder = folderAt(view, static_cast<QMouseEvent*>(e)->position().toPoint());
            if (e->type() != QEvent::MouseButtonRelease) m_middle = folder;
            else if (const QString was = std::exchange(m_middle, {}); !folder.isEmpty() && folder == was) {
                if (m_transferring) log(kBusy);
                else newTab(folder);
            }
            return true;
        }
    }
    // Ctrl and the wheel over the folder: the next size of its icons, as in File Explorer. (A touchpad or a fine wheel
    // sends many small parts of a step.)
    if (e->type() == QEvent::Wheel && isVisible() && (static_cast<QWheelEvent*>(e)->modifiers() & Qt::ControlModifier)) {
        auto* w = qobject_cast<QWidget*>(watched);
        if (w && (w == m_views || m_views->isAncestorOf(w))) {
            const int by = static_cast<QWheelEvent*>(e)->angleDelta().y();
            if ((by > 0) != (m_wheel > 0)) m_wheel = 0;
            m_wheel += by;
            if (const int steps = m_wheel / 120; steps != 0) {
                m_wheel -= steps * 120;
                stepView(steps);
            }
            e->accept();
            return true;
        }
    }
    if (watched == m_views && e->type() == QEvent::Resize) placeEmptyText();
    // Esc in the search box: cleared (and out of a search). Down goes to the list.
    if (watched == m_filter && e->type() == QEvent::KeyPress) {
        const int k = static_cast<QKeyEvent*>(e)->key();
        if (k == Qt::Key_Escape || k == Qt::Key_Down) {
            if (k == Qt::Key_Escape) m_filter->clear();
            currentView()->setFocus();
            return true;
        }
    }
    return Page::eventFilter(watched, e);
}

QList<RemoteEntry> ServerPage::selectedEntries() const
{
    QList<RemoteEntry> out;
    for (const QModelIndex& i : m_table->selectionModel()->selectedRows())
        if (const RemoteEntry* e = m_model->at(m_sort->mapToSource(i).row())) out << *e;
    return out;
}

QString ServerPage::pathOf(const RemoteEntry& e) const { return core::joinRemote(m_path, e.name); }

QStringList ServerPage::chosenPaths(QSet<QString>* folders) const
{
    QStringList out;
    if (m_view == View::Trash) return out;   // (its rows are places in the Trash: selectedTrash)
    for (const RemoteEntry& e : selectedEntries()) {
        out << pathOf(e);
        if (folders && e.isDir) *folders << out.last();
    }
    return out;
}

QString ServerPage::folderAt(QAbstractItemView* view, const QPoint& pos) const
{
    const QModelIndex i = view->indexAt(pos);
    if (!i.isValid() || !(i.flags() & Qt::ItemIsEnabled)) return {};
    if (view == m_places) {
        const QString d = i.data(PlacesList::PlaceRole).toString();
        if (d == QLatin1String("home:")) return m_home;
        return d.startsWith(QLatin1Char('/')) ? d : QString();
    }
    const auto* sort = dynamic_cast<const RemoteSort*>(i.model());   // (Columns has lists of its own)
    if (!sort || m_view == View::Trash) return {};
    const int row = sort->mapToSource(i).row();
    if (sort->files()->isParent(row)) return core::parentRemote(m_path);
    const RemoteEntry* e = sort->files()->at(row);
    return e && e->isDir ? sort->files()->pathAt(row) : QString();
}

// The right-click menu: the commands used most as a row of icons on top, the others below them.
void ServerPage::itemMenu(const QPoint& at, bool onItem)
{
    if (!m_conn->isOpen()) return;
    const QList<RemoteEntry> sel = onItem ? selectedEntries() : QList<RemoteEntry>();
    QMenu m(this);
    m.setToolTipsVisible(true);
    const bool one = sel.size() == 1;
    const QColor ink = palette().color(QPalette::Text);
    auto add = [&](QMenu* menu, const QString& icon, const QString& text, std::function<void()> f, bool on = true, const QString& why = {}, const QKeySequence& keys = {}) {
        QAction* a = menu->addAction(text, this, f);
        if (!icon.isEmpty()) a->setIcon(icons::icon(icon, ink, 16));
        if (!keys.isEmpty()) a->setShortcut(keys);   // shown, as in the Files menu
        menus::setAvailable(a, on && !m_transferring, m_transferring ? kBusy : why);
        return a;
    };
    if (m_view == View::Trash) {
        const QString none = QStringLiteral("Choose items in the Trash first.");
        add(&m, QStringLiteral("restore"), QStringLiteral("Restore"), [this] { restoreSelection(); }, !sel.isEmpty(), none);
        add(&m, QStringLiteral("trash"), QStringLiteral("Delete Permanently…"), [this] { deleteSelectedForever(); }, !sel.isEmpty(), none, QKeySequence(Qt::Key_Delete));
        m.addSeparator();
        add(&m, {}, QStringLiteral("Empty Trash…"), [this] { emptyTrash(); }, !m_trashItems.isEmpty(), QStringLiteral("The Trash is empty."));
        add(&m, QStringLiteral("info"), QStringLiteral("Properties"), [this] { showProperties(); }, !sel.isEmpty(), none, QKeySequence(Qt::ALT | Qt::Key_Return));
        m.exec(at);
        return;
    }
    const QString pasteInto = one && sel.first().isDir ? pathOf(sel.first()) : m_path;
    const bool canPaste = !m_clip.paths.isEmpty() && m_view == View::Folder && !m_transferring;
    if (!sel.isEmpty()) {
        auto* row = new QWidget;
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(8, 4, 8, 4);
        h->setSpacing(6);
        const auto quick = [&](const QString& icon, const QString& tip, std::function<void()> f, bool on) {
            auto* b = new ToolIcon(icon, tip);
            b->setEnabled(on);
            connect(b, &QToolButton::clicked, &m, [&m, f, this] {
                m.close();
                QTimer::singleShot(0, this, f);
            });
            h->addWidget(b);
        };
        quick(QStringLiteral("cut"), QStringLiteral("Cut (Ctrl+X)"), [this] { copySelection(true); }, !m_transferring);
        quick(QStringLiteral("copy"), QStringLiteral("Copy (Ctrl+C)"), [this] { copySelection(false); }, !m_transferring);
        quick(QStringLiteral("paste"), one && sel.first().isDir ? QStringLiteral("Paste Into This Folder") : QStringLiteral("Paste (Ctrl+V)"), [this, pasteInto] { paste(pasteInto); }, canPaste);
        quick(QStringLiteral("rename"), sel.size() > 1 ? QStringLiteral("Rename %1 Items (F2)").arg(sel.size()) : QStringLiteral("Rename (F2)"), [this] { renameSelection(); }, !m_transferring);
        quick(QStringLiteral("download"), QStringLiteral("Download"), [this] { downloadSelected(); }, !m_transferring);
        quick(QStringLiteral("trash"), QStringLiteral("Move to Trash (Delete)"), [this] { trashSelection(); }, !m_transferring);
        auto* wa = new QWidgetAction(&m);
        wa->setDefaultWidget(row);
        m.addAction(wa);
        m.addSeparator();
        if (one) {
            const QString p = pathOf(sel.first());
            if (sel.first().isDir) {
                add(&m, QStringLiteral("folder"), QStringLiteral("Open"), [this, p] { openFolder(p); }, true, {}, QKeySequence(Qt::Key_Return));
                add(&m, QStringLiteral("plus"), QStringLiteral("Open in New Tab"), [this, p] { newTab(p); }, true, {}, QKeySequence(Qt::CTRL | Qt::Key_Return));
            }
            if (m_view == View::Search)
                add(&m, QStringLiteral("up"), QStringLiteral("Open Containing Folder"), [this, p] {
                    m_selectAfter = {baseName(p)};
                    openFolder(core::parentRemote(p));
                });
        }
        add(&m, QStringLiteral("copy"), QStringLiteral("Duplicate"), [this] { duplicateSelection(); }, true, {}, QKeySequence(Qt::CTRL | Qt::Key_D));
        QMenu* zip = m.addMenu(QStringLiteral("Compress"));
        zip->setIcon(icons::icon(QStringLiteral("archive"), ink, 16));
        add(zip, {}, QStringLiteral("To a .zip File"), [this] { compressSelection(core::remote::ArchiveKind::Zip); });
        add(zip, {}, QStringLiteral("To a .tar.gz File"), [this] { compressSelection(core::remote::ArchiveKind::TarGz); });
        bool archives = false;
        for (const RemoteEntry& e : sel) archives = archives || (!e.isDir && core::remote::isArchive(e.name));
        if (archives) {
            add(&m, {}, QStringLiteral("Extract Here"), [this] { extractSelection(false); });
            add(&m, {}, QStringLiteral("Extract to a Folder"), [this] { extractSelection(true); });
        }
    } else {
        add(&m, QStringLiteral("plus"), QStringLiteral("New Folder…"), [this] { newFolder(); }, m_view == View::Folder, QStringLiteral("Open a folder first."), QKeySequence(QStringLiteral("Ctrl+Shift+N")));
        add(&m, QStringLiteral("text"), QStringLiteral("New Text File…"), [this] { newTextFile(); }, m_view == View::Folder, QStringLiteral("Open a folder first."));
        add(&m, QStringLiteral("upload"), QStringLiteral("Upload Files Here…"), [this] { uploadFiles(); }, m_view == View::Folder, QStringLiteral("Open a folder first."));
        add(&m, QStringLiteral("paste"), QStringLiteral("Paste"), [this, pasteInto] { paste(pasteInto); }, canPaste,
            m_view != View::Folder ? QStringLiteral("Open a folder to paste into.") : QStringLiteral("Nothing cut or copied yet."), QKeySequence::Paste);
        m.addSeparator();
        QMenu* view = m.addMenu(QStringLiteral("View"));
        view->setIcon(icons::icon(QStringLiteral("grid"), ink, 16));
        viewMenu(view);
        QMenu* sort = m.addMenu(QStringLiteral("Sort By"));
        sort->setIcon(icons::icon(QStringLiteral("sort"), ink, 16));
        sortMenu(sort);
        add(&m, QStringLiteral("refresh"), QStringLiteral("Refresh"), [this] { openFolder(m_path); }, true, {}, QKeySequence(Qt::Key_F5));
        m.addSeparator();
    }
    const QString path = one ? pathOf(sel.first()) : m_path;
    const core::SshProfile* p = currentProfile();
    if ((one && sel.first().isDir) || sel.isEmpty()) {
        const bool pinned = p && p->pinned.contains(path);
        add(&m, QStringLiteral("pin"), pinned ? QStringLiteral("Unpin from Places") : QStringLiteral("Pin to Places"), [this, path, pinned] { pinFolder(path, !pinned); });
    }
    if (sel.size() < 2)
        add(&m, QStringLiteral("link"), QStringLiteral("Copy Path"), [this, path] {
            QApplication::clipboard()->setText(path);
            log(QStringLiteral("Copied the path."));
        }, true, {}, QKeySequence(QStringLiteral("Ctrl+Shift+C")));
    const QString consoleAt = one && sel.first().isDir ? path : m_path;
    add(&m, QStringLiteral("console"), QStringLiteral("Open Console Here"), [this, consoleAt] {
        if (const core::SshProfile* q = currentProfile()) emit openConsole(*q, consoleAt);
    });
    m.addSeparator();
    if (!sel.isEmpty())
        add(&m, QStringLiteral("trash"), QStringLiteral("Delete Permanently…"), [this] { deleteSelectedForever(); }, true, {}, QKeySequence(Qt::SHIFT | Qt::Key_Delete));
    add(&m, QStringLiteral("info"), QStringLiteral("Properties"), [this] { showProperties(); }, true, {}, QKeySequence(Qt::ALT | Qt::Key_Return));
    m.exec(at);
}

void ServerPage::showRightPage()
{
    const bool open = m_conn->isOpen() || m_sample;
    m_pages->setCurrentWidget(open ? static_cast<QWidget*>(m_views) : m_notice);
    if (open) return;
    const core::SshProfile* p = currentProfile();
    Notice::Server s;
    s.server = p;
    s.connecting = m_connecting;
    s.error = m_connectError;
    if (!p) s.what = QStringLiteral("Your server's files, here. Packrat reads and changes files there only when you tell it to.");
    s.connectNow = [this] { connectCurrent(); };
    s.add = [this] { addServer(); };
    s.edit = [this] { editServer(); };
    s.guide = [this] { emit guideWanted(QStringLiteral("server")); };
    m_notice->sayServer(s);
}

void ServerPage::updateButtons()
{
    const bool open = m_conn->isOpen() || m_sample;
    const bool have = currentProfile() != nullptr;
    const bool trash = m_view == View::Trash;
    const bool ready = open && !m_transferring;
    const QList<RemoteEntry> sel = selectedEntries();
    const bool any = !sel.isEmpty();
    showRightPage();
    refreshServerButtons();
    m_pathBar->setEnabled(ready);
    m_filter->setEnabled(ready && !trash);
    m_places->setEnabled(open);
    m_newBtn->setVisible(!trash);
    m_uploadBtn->setVisible(!trash);
    m_restoreBtn->setVisible(trash);
    m_emptyTrashBtn->setVisible(trash);
    m_newBtn->setEnabled(ready);
    m_uploadBtn->setEnabled(ready);
    m_plusBtn->setEnabled(ready && !trash);
    m_moreBtn->setEnabled(open);
    m_quietMoreBtn->setEnabled(open);
    for (ToolIcon* b : {m_cutBtn, m_copyBtn, m_renameBtn, m_downloadBtn, m_trashBtn}) b->setEnabled(ready && any && !trash);
    m_pasteBtn->setEnabled(ready && !trash && !m_clip.paths.isEmpty() && m_view == View::Folder);
    m_restoreBtn->setEnabled(ready && any);
    m_emptyTrashBtn->setEnabled(ready && !m_trashItems.isEmpty());
    m_backBtn->setEnabled(ready && (canGoBack() || m_view != View::Folder));
    m_forwardBtn->setEnabled(ready && canGoForward());
    m_upBtn->setEnabled(ready && (m_view != View::Folder || (!m_path.isEmpty() && m_path != QLatin1String("/"))));
    m_refreshBtn->setEnabled(ready);
    m_tabBar->plus()->setEnabled(ready);
    m_stopBtn->setEnabled(m_transferring);
    m_sortBtn->setText(m_model->headerData(qMax(0, m_table->horizontalHeader()->sortIndicatorSection()), Qt::Horizontal, Qt::DisplayRole).toString());
    m_sortBtn->setEnabled(open);
    for (ToolIcon* b : std::as_const(m_viewBtns)) b->setEnabled(open);
    m_detailsBtn->setEnabled(open);
    m_preview->setCommands(ready && any && !trash);
    // The quiet look's commands come up with the first item chosen.
    const bool bar = !m_s.filesCommandRow && any && ready;
    if (bar) {
        qint64 bytes = 0;
        for (const RemoteEntry& e : sel) bytes += e.isDir ? 0 : e.size;
        m_chosen->setText(QStringLiteral("%1 chosen%2").arg(core::fmt::count(sel.size()), bytes > 0 ? QStringLiteral(", %1").arg(core::fmt::size(bytes)) : QString()));
        for (ToolIcon* b : m_chosen->buttons()) {
            const QString what = b->property("label").toString();
            b->setVisible(trash ? what == QLatin1String("Restore") || what == QLatin1String("Trash") : what != QLatin1String("Restore"));
        }
    }
    if (bar != m_chosen->isVisibleTo(m_views)) {
        // The second click of a double click goes to the item, not to the bar that just came up over it.
        m_chosen->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        QTimer::singleShot(QApplication::doubleClickInterval(), m_chosen, [b = m_chosen] { b->setAttribute(Qt::WA_TransparentForMouseEvents, false); });
        m_chosen->setVisible(bar);
        // The last row can still be scrolled out from under it.
        const int room = bar ? m_chosen->sizeHint().height() + 26 : 0;
        m_grid->setBottomRoom(room);
        m_table->setBottomRoom(room);
    }
    m_chosen->setLift(m_fileView == FileView::Gallery ? m_gallery->strip()->height() + 10 : 0);
    if (bar) m_chosen->place();
    m_bar->setVisible(m_s.filesCommandRow || m_transferring);
    if (!open) {
        m_emptyText->hide();
        m_summary->clear();
    }
    fitPanes();
    emit statusChanged();
}

QString ServerPage::statusText() const
{
    if (m_sample) return QStringLiteral("● Connected to Media Server");   // the README picture
    if (m_connecting) return QStringLiteral("● Connecting");
    if (m_transferring) return QStringLiteral("● Working on Files");
    if (!currentProfile()) return QStringLiteral("● No Server");
    return m_conn->isOpen() ? QStringLiteral("● Connected to %1").arg(m_conn->profile().name) : QStringLiteral("● Not Connected");
}

QString ServerPage::statusTone() const
{
    if (m_connecting || m_transferring) return QStringLiteral("idle");
    return m_conn->isOpen() || m_sample ? QStringLiteral("ok") : QStringLiteral("idle");
}

void ServerPage::setActivityShown(bool shown)
{
    if (m_s.filesActivity == shown) return;
    m_s.filesActivity = shown;
    m_activity->setVisible(shown);
    saveSettingsSoon();
    emit activityToggled(shown);
}

bool ServerPage::activityShown() const { return m_s.filesActivity; }

void ServerPage::resetView()
{
    m_table->resetColumns();   // widths, order and sort as at the start; Name fills the list again
    m_sides->reset();
    m_split->setSizes({214, 1000});
    m_inner->setSizes({800, 312});
    m_s.filesSplit.clear();
    m_s.filesInnerSplit.clear();
    if (m_commandRowAct) {
        const QSignalBlocker a(m_commandRowAct);
        m_commandRowAct->setChecked(m_s.filesCommandRow);
    }
    m_activity->setVisible(m_s.filesActivity);
    setFileView(usualView(), false);
    arrange();
    updateButtons();
}

void ServerPage::unitsChanged()
{
    Page::unitsChanged();
    fillPlaces();
    m_gallery->update();
    updateStatusLine();
    if (!selectedEntries().isEmpty()) schedulePreview();
}

void ServerPage::focusSearch()
{
    m_filter->setFocus();
    m_filter->selectAll();
}

void ServerPage::selectAll() { currentView()->selectAll(); }

bool ServerPage::canClose()
{
    if (!m_transferring) return true;
    if (QMessageBox::question(this, QStringLiteral("Quit"), QStringLiteral("Files are being worked on on the server. Stop and quit?"))
        != QMessageBox::Yes)
        return false;
    m_conn->stop();
    return true;
}

void ServerPage::saveState()
{
    m_table->keepState();
    m_s.filesSplit = m_split->saveState();
    m_s.filesInnerSplit = m_inner->saveState();
}

// Over the list, at its bottom: a word on what was done, or (bad) what didn't work.
void ServerPage::sayOver(const QString& text, bool bad)
{
    m_toast->setProperty("tone", bad ? QStringLiteral("err") : QString());
    m_toast->setWordWrap(bad);                                  // an error is read to its end
    repolish(m_toast);
    const QString s = text.simplified();
    const int most = qMax(200, qMin(m_views->width() - 80, bad ? 720 : 4000));
    m_toast->setText(bad ? s : m_toast->fontMetrics().elidedText(s, Qt::ElideRight, most));
    if (bad) {
        const int w = qMin(most, m_toast->fontMetrics().horizontalAdvance(s) + 40);
        m_toast->resize(w, m_toast->heightForWidth(w));
    } else {
        m_toast->adjustSize();
    }
    m_toast->move((m_views->width() - m_toast->width()) / 2, m_views->height() - m_toast->height() - (m_chosen->isVisible() ? m_chosen->height() + 28 : 18));
    m_toast->show();
    m_toast->raise();
}

void ServerPage::problem(const QString& text)
{
    log(text);
    if (m_conn->isOpen()) sayOver(text, true);
}

void ServerPage::log(const QString& text, bool detailed)
{
    if (detailed && !m_s.detailedLog) return;
    m_log->appendPlainText(QLocale::system().toString(QTime::currentTime(), QLocale::ShortFormat) + QStringLiteral("  ") + text);
    // Said at the bottom too, for a while: the Activity is usually put away.
    m_note->setText(text.simplified());
    m_noteTimer.start(9000);
    if (!m_s.filesCommandRow && (m_conn->isOpen() || m_connecting)) sayOver(text, false);
    else m_toast->hide();                                       // (an error from before)
}

void ServerPage::saveSettingsSoon() { m_saveTimer.start(); }
