#include "ServerPage.h"

#include "ActivityLog.h"
#include "AppData.h"
#include "Asks.h"
#include "FileDialogs.h"
#include "FolderFlow.h"
#include "FileIcons.h"
#include "FileJobs.h"
#include "Bubble.h"
#include "FilesChrome.h"
#include "Jobs.h"
#include "LayoutWatch.h"
#include "MediaProbe.h"
#include "MenuHelp.h"
#include "Net.h"
#include "Notice.h"
#include "PathBar.h"
#include "PhoneCodeDialog.h"
#include "Player.h"
#include "ReadOnly.h"
#include "RemotePreview.h"
#include "RenameInList.h"
#include "MediaFoldersBox.h"
#include "ServerDialog.h"
#include "SidePanels.h"
#include "SshConnection.h"
#include "TextWindow.h"
#include "Themes.h"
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
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTime>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QWidgetAction>
#include <algorithm>

using core::RemoteEntry;

namespace {
QString baseName(const QString& path) { return path.section(QLatin1Char('/'), -1); }

// What a folder is called on a tab, as the title and in the search box.
QString folderName(const QString& path) { return path == QLatin1String("/") ? QStringLiteral("System Drive") : baseName(path); }

const QString kReadOnlyTip = QStringLiteral("Packrat can look at this server and copy from it, but can't change or delete anything on it.");
#ifdef Q_OS_WIN
const QString kFileManager = QStringLiteral("Explorer");
#else
const QString kFileManager = QStringLiteral("the file manager");
#endif
const QString kBusy = QStringLiteral("The server takes no second connection: wait for the job that runs, or stop it.");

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
bool isPlayed(const RemoteEntry& e)
{
    const auto k = e.isDir ? core::files::Kind::Folder : core::files::kindOf(e);
    return k == core::files::Kind::Video || k == core::files::Kind::Music;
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
        const bool on = i.flags() & Qt::ItemIsEnabled, selected = on && i.data(PlacesList::HereRole).toBool();
        const bool keys = on && !selected && (o.state & QStyle::State_HasFocus) && m_list->hasFocus();
        const bool target = m_list->m_target && m_list->indexFromItem(m_list->m_target) == i;
        const QRectF r = QRectF(o.rect).adjusted(0, 1, 0, -1);
        if (selected || target || (on && (o.state & QStyle::State_MouseOver))) {
            p->setPen(target ? QPen(pal.color(QPalette::Highlight), 2) : QPen(Qt::NoPen));
            p->setBrush(selected || target ? fileviews::chosenColor(pal) : fileviews::hoverColor(pal));
            p->drawRoundedRect(target ? r.adjusted(1, 1, -1, -1) : r, 7, 7);
        }
        if (keys && !target) {   // where the arrow keys are; Enter opens it
            p->setPen(QPen(pal.color(QPalette::Highlight), 1.4));
            p->setBrush(Qt::NoBrush);
            p->drawRoundedRect(r.adjusted(1, 1, -1, -1), 7, 7);
        }
        const QColor text = pal.color(on ? QPalette::Text : QPalette::PlaceholderText);
        const QColor accent = icons::colorOf(core::files::Kind::Folder, pal);
        QColor icon = selected ? accent : pal.color(QPalette::PlaceholderText);
        const QVariant used = i.data(PlacesList::UsedRole);
        const QRectF line = used.isValid() ? r.adjusted(0, 3, 0, -10) : r;   // the name's; a drive's bar is under it, in the same highlight
        icons::paint(p, i.data(PlacesList::IconRole).toString(), QRectF(r.left() + 10, line.center().y() - 7.5, 17, 17), icon);
        const QString count = i.data(PlacesList::CountRole).toString();
        // A narrow column: the name counts more than the free space, which is in the tooltip too. All drives show it, or none.
        const int full = fm.horizontalAdvance(count) + 12;
        bool room = true;
        for (int d = 0; room && used.isValid() && d < m_list->count(); ++d) {
            const QListWidgetItem* it = m_list->item(d);
            if (it->data(PlacesList::UsedRole).isValid())
                room = r.width() - 46 - fm.horizontalAdvance(it->data(PlacesList::CountRole).toString()) - 12 >= qMin(60, fm.horizontalAdvance(it->text()));
        }
        const int cw = count.isEmpty() || !room ? 0 : full;
        p->setFont(o.font);
        p->setPen(pal.color(QPalette::PlaceholderText));
        if (room) p->drawText(line.adjusted(0, 0, -10, 0), Qt::AlignVCenter | Qt::AlignRight, count);
        if (used.isValid()) {
            const double part = qBound(0.0, used.toDouble(), 1.0);
            const QRectF bar(r.left() + 38, r.bottom() - 11, qMax(10.0, r.width() - 48), 5);
            p->setPen(Qt::NoPen);
            const themes::Theme* theme = themes::now();
            p->setBrush(theme && theme->c(QStringLiteral("bg")) == theme->c(QStringLiteral("card")) ? QColor(theme->c(QStringLiteral("track"))) : pal.color(QPalette::Mid));
            p->drawRoundedRect(bar, 2.5, 2.5);
            p->setBrush(part > 0.93 ? QColor(0xe5, 0x6b, 0x5c) : accent);   // nearly full: in the color of a warning
            p->drawRoundedRect(QRectF(bar.left(), bar.top(), qMax(5.0, bar.width() * part), bar.height()), 2.5, 2.5);
        }
        p->setPen(text);
        const QRectF t = line.adjusted(38, 0, -8 - cw, 0);
        const QString name = i.data().toString(), above = i.data(PlacesList::AboveRole).toString();
        // Two of the same name: the folder each is in, in grey behind it.
        const int space = above.isEmpty() ? 0 : qMin(int(t.width()) * 45 / 100, fm.horizontalAdvance(above) + 8);
        const QString shown = fm.elidedText(name, Qt::ElideMiddle, int(t.width()) - space);
        p->drawText(t, Qt::AlignVCenter | Qt::AlignLeft, shown);
        if (space > 0) {
            p->setPen(pal.color(QPalette::PlaceholderText));
            const double at = t.left() + fm.horizontalAdvance(shown) + 8;
            p->drawText(QRectF(at, t.top(), t.right() - at, t.height()), Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(above, Qt::ElideMiddle, int(t.right() - at)));
        }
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
    m_notTrash.setSingleShot(true);
    m_notTrash.setInterval(300);
    connect(&m_notTrash, &QTimer::timeout, this, [this] {
        m_overTrash = true;
        if (onNotTrash) onNotTrash();
    });
}

void PlacesList::mousePressEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton) QListWidget::mousePressEvent(e);
    else e->accept();
}

void PlacesList::keyPressEvent(QKeyEvent* e)
{
    if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && currentItem()) {
        emit itemClicked(currentItem());
        return;
    }
    QListWidget::keyPressEvent(e);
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
    const bool toTrash = place == QLatin1String("trash:");   // (what is on this PC isn't put into the server's Trash)
    const bool locked = takesDrops && !takesDrops() && !place.isEmpty();
    if (!onDrop || !RemoteMime::droppable(e->mimeData()) || place.isEmpty() || locked || (toTrash && !e->mimeData()->hasFormat(RemoteMime::internalFormat()))) {
        setTarget(nullptr);
        // Windows never hands over what is refused here, so the reason is said while the files are held over it.
        if (!(toTrash || locked) || !RemoteMime::droppable(e->mimeData())) {
            m_notTrash.stop();
            m_overTrash = false;
        } else if (!m_overTrash && !m_notTrash.isActive()) {
            m_notTrash.start();
        }
        e->ignore();
        return;
    }
    m_notTrash.stop();
    m_overTrash = false;
    setTarget(it);
    e->setDropAction(RemoteMime::actionFor(e->mimeData(), e->modifiers()));
    e->accept();
}

void PlacesList::dragLeaveEvent(QDragLeaveEvent* e)
{
    m_notTrash.stop();
    m_overTrash = false;
    setTarget(nullptr);
    e->accept();
}

void PlacesList::dropEvent(QDropEvent* e)
{
    m_notTrash.stop();
    m_overTrash = false;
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
    if ((takesDrops && !takesDrops()) || (place == QLatin1String("trash:") && !e->mimeData()->hasFormat(RemoteMime::internalFormat()))) {
        e->ignore();
        if (onNotTrash) onNotTrash();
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
    m_jobs = new FileJobs(m_conn, this);
    ReadOnly::all().addWork(this, [this](const QString& server) {
        if (!m_conn->isOpen() || m_conn->profile().name != server) return QString();
        for (const FileJobs::Job& j : m_jobs->jobs())
            if (!j.changes.isEmpty()) return j.what;
        return QString();
    });
    connect(&ReadOnly::all(), &ReadOnly::changed, this, [this] {
        updateButtons();
        m_table->viewport()->update();
    });
    connect(m_jobs, &FileJobs::changed, this, [this] {
        if (m_ready) updateButtons();
        reportJobs();
    });
    connect(m_jobs, &FileJobs::moved, this, &ServerPage::reportJobs);
    connect(m_jobs, &FileJobs::ended, this, [this](const FileJobs::Job& j, bool stopped, const QString& wrong) {
        const QString id = jobId(j.id);
        // "Couldn't upload Faust to Movies. Not enough room": the row's title says the first half already.
        const QString about = j.what.section(QLatin1Char(' '), 1) + QStringLiteral(". ");
        const qsizetype at = wrong.indexOf(about);
        if (!wrong.isEmpty()) Jobs::it()->failed(id, at >= 0 ? wrong.mid(at + about.size()) : wrong);
        else if (stopped) Jobs::it()->drop(id);
        else Jobs::it()->done(id, (j.total > 0 ? core::fmt::size(j.total) + QStringLiteral(", ") : QString()) + (j.total > 0 ? QStringLiteral("on ") : QStringLiteral("On ")) + m_conn->profile().name);
    });
    connect(m_thumbs, &Thumbs::arrived, this, [this](const QString& path) {
        if (m_fileView == FileView::Details) m_table->viewport()->update();
        if (path == m_previewPath && previewShown()) {
            const QPixmap pm = m_thumbs->picture(path, Thumbs::kLargest);
            if (!pm.isNull() || !m_thumbs->has(path)) m_preview->setImage(pm);   // (none any more: its picture was moved away)
        }
        shapeTiles();
    });

    m_media = new MediaProbe(this);
    m_model = new RemoteModel(this);
    m_model->setMedia(m_media);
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
        m->addAction(PopMenu::picture(QStringLiteral("close")), QStringLiteral("Hide the Details"), this, &ServerPage::togglePreview);
    }));
    m_sides->start();
    if (!m_s.filesSplit.isEmpty()) m_split->restoreState(m_s.filesSplit);
    if (!m_s.filesInnerSplit.isEmpty()) m_inner->restoreState(m_s.filesInnerSplit);
    for (QSplitter* split : {m_split, m_inner})
        connect(split, &QSplitter::splitterMoved, this, [this] {
            m_s.filesSplit = m_split->saveState();
            m_s.filesInnerSplit = m_inner->saveState();
            emit LayoutWatch::it()->changed();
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
    m_log = new ActivityLog;
    m_log->setFixedHeight(130);
    a->addWidget(m_log);
    m_activity->setVisible(m_s.filesActivity);
    v->addWidget(m_activity);
    v->addWidget(buildBottom());

    buildHooks();
    buildMedia();
    buildRename();
    buildMenu();
    resetTabs();
    m_fileView = usualView();
    setFileView(m_fileView, false);
    arrange();
    refreshServerButtons();
    fillPlaces();
    m_ready = true;
    updateButtons();
}

ServerPage::~ServerPage()
{
    qApp->removeEventFilter(this);
    m_ready = false;
    m_jobs->disconnect(this);
    m_jobs->close();
    m_thumbs->stop();
    // The lists tell of their last changes while they are taken down, when the page's timers are gone already.
    for (QObject* o : findChildren<QObject*>()) o->disconnect(this);
}

bool ServerPage::busy() const { return m_jobs->busy(); }
bool ServerPage::blocked() const { return m_jobs->onThePagesLine(); }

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
    m_tabRow->setFixedHeight(48);   // the same with a server and without one: the page doesn't move when it connects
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
    connect(m_tabBar, &FileTabs::menuWanted, this, &ServerPage::tabMenu);
    const auto placeOf = [this](int i) { return i < 0 || i >= m_tabs.size() ? QString() : m_tabs.at(i).trash ? QStringLiteral("trash:") : m_tabs.at(i).path; };
    m_tabBar->setDrops([this, placeOf](int i, const QMimeData* d) {
        const QString place = placeOf(i);
        if (blocked() || !m_conn->isOpen() || place.isEmpty() || !RemoteMime::droppable(d) || !lockedWhy().isEmpty()) return false;
        return place != QLatin1String("trash:") || d->hasFormat(RemoteMime::internalFormat());
    }, [this, placeOf](int i, const QMimeData* d, Qt::DropAction a) { dropOnPlace(d, a, placeOf(i)); }, &RemoteMime::actionFor);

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
    m_refreshBtn = new ToolIcon(QStringLiteral("refresh"), QStringLiteral("Refresh (F5)"));
    m_pathBar = new PathBar;
    m_pathBar->setMinimumWidth(120);
    m_pathBar->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_filter = new SearchBox;
    m_filter->setPlaceholderText(QStringLiteral("Search"));
    m_filter->setToolTip(QStringLiteral("Shows the names in this folder that hold this text. Enter searches every folder below this one too; Esc clears it."));
    m_filter->setKeyHint(QStringLiteral("Ctrl+F"));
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
        if (!m_conn->isOpen() || blocked()) return;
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
        if (m_quietSearch) return;
        stopSearch();
        if (m_view == View::Search && t.isEmpty()) {   // the search cleared: the folder again
            openFolder(m_path);
            m_wantKeys = false;
        } else {
            m_sort->setFilterText(m_view == View::Search ? QString() : t);
            if (m_view != View::Search) m_model->setMarks(core::remote::searchPatterns(t));
        }
        nothingHere();
        updateStatusLine();
    });
    connect(m_filter, &QLineEdit::returnPressed, this, [this] { searchBelow(m_filter->text().trimmed()); });
    connect(m_pathBar, &PathBar::left, this, [this] { currentView()->setFocus(); });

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
    m_uploadBtn = new ToolIcon(QStringLiteral("upload"), QStringLiteral("Files or a folder of this computer, into the folder shown (or drop them from %1 onto the list)").arg(kFileManager));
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
    m_downloadBtn = new ToolIcon(QStringLiteral("download"), QStringLiteral("Download to this computer (or drag it onto %1)").arg(kFileManager));
    m_trashBtn = new ToolIcon(QStringLiteral("trash"), QStringLiteral("Move to the Trash (Delete)"));
    m_moreBtn = new ToolIcon(QStringLiteral("more"), QStringLiteral("More Commands"));
    m_restoreBtn = new QPushButton(QStringLiteral("Restore"));
    m_restoreBtn->setObjectName(QStringLiteral("primary"));
    m_restoreBtn->setToolTip(QStringLiteral("Puts the chosen items back where they were."));
    m_emptyTrashBtn = new QPushButton(QStringLiteral("Empty Trash…"));
    // In the Trash these two stand where New and Upload stand in a folder, so the row doesn't move.
    for (QPushButton* b : {m_restoreBtn, m_emptyTrashBtn}) b->setAttribute(Qt::WA_LayoutUsesWidgetRect);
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
        {"list", "List (Ctrl+Shift+6). Ctrl and the mouse wheel change the size."},
        {"grid", "Icons and Posters (Ctrl+Shift+2). Ctrl and the mouse wheel change the size."},
        {"columns", "Columns: the folders above side by side (Ctrl+Shift+7)"},
        {"gallery", "Gallery: one large picture over all of them (Ctrl+Shift+8)"},
    };
    for (const auto& x : views) {
        auto* b = new ToolIcon(QString::fromLatin1(x.icon), QString::fromLatin1(x.tip));
        b->setCheckable(true);
        sw->addWidget(b);
        m_viewBtns << b;
    }
    connect(m_viewBtns.at(0), &QToolButton::clicked, this, [this] { setFileView(FileView::Details); });   // (the names only: in the View menu)
    connect(m_viewBtns.at(1), &QToolButton::clicked, this, [this] { setFileView(fileviews::fromKey(m_s.filesIconView, FileView::Large)); });
    connect(m_viewBtns.at(2), &QToolButton::clicked, this, [this] { setFileView(FileView::Columns); });
    connect(m_viewBtns.at(3), &QToolButton::clicked, this, [this] { setFileView(FileView::Gallery); });
    m_detailsBtn = new ToolIcon(QStringLiteral("details"), QStringLiteral("Details Panel (Alt+P)"));
    m_detailsBtn->setCheckable(true);
    connect(m_detailsBtn, &QToolButton::clicked, this, &ServerPage::togglePreview);
    v->addWidget(m_commandRow);
    connect(m_newBtn, &QToolButton::clicked, this, [this] { newMenu(m_newBtn->mapToGlobal(QPoint(0, m_newBtn->height() + 2))); });
    connect(m_uploadBtn, &QToolButton::clicked, this, [this] {
        PopMenu m(this);
        m.add(QStringLiteral("file"), QStringLiteral("Files…"), [this] { uploadFiles(); });
        m.add(QStringLiteral("folder"), QStringLiteral("Folder…"), [this] { uploadFolder(); });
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
        PopMenu m(this);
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
            PopMenu m(this);
            fillServerMenu(&m);
            m.exec(b->mapToGlobal(QPoint(0, b->height() + 3)));
        });
    m_places = new PlacesList;
    m_places->onDrop = [this](const QMimeData* d, Qt::DropAction a, const QString& place) { dropOnPlace(d, a, place); };
    m_places->onPin = [this](const QStringList& folders) {
        for (const QString& f : folders) pinFolder(f, true);
    };
    m_places->takesDrops = [this] { return lockedWhy().isEmpty(); };
    m_places->onNotTrash = [this] { if (!refused()) tell(QStringLiteral("The Trash takes files of the server only. Files on this PC stay where they are."), QStringLiteral("warn")); };
    connect(m_places, &QListWidget::itemClicked, this, [this](QListWidgetItem* it) { openPlace(it->data(PlacesList::PlaceRole).toString()); });
    connect(m_places, &QWidget::customContextMenuRequested, this, &ServerPage::placesMenu);
    v->addWidget(m_places, 1);
    m_driveTimer.setInterval(20000);
    connect(&m_driveTimer, &QTimer::timeout, this, [this] { if (isVisible()) lookAtDrives(); });
    m_driveTimer.start();
    return m_left;
}

void ServerPage::dropOnPlace(const QMimeData* d, Qt::DropAction a, const QString& place)
{
    if (place == QLatin1String("trash:")) {   // dropped on the Trash: to the Trash
        if (!d->hasFormat(RemoteMime::internalFormat())) return;
        QStringList paths;
        for (const QString& line : QString::fromUtf8(d->data(RemoteMime::internalFormat())).split(QLatin1Char('\n'), Qt::SkipEmptyParts))
            if (line.size() > 2) paths << line.mid(2);   // "D\t<path>" or "F\t<path>"
        trashPaths(paths);
        return;
    }
    const QString folder = place == QLatin1String("home:") ? m_home : place;
    if (!folder.isEmpty()) dropOnFolder(d, a, folder);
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
    // Name takes the list's spare width (until its own edge is dragged); the others keep theirs. In a narrow list the type goes
    // first, then the date, then what is inside the films.
    m_table->setColumns({QStringLiteral("server"), {420, 150, 120, 100, 104, 106, 92}, RemoteModel::Name, 220, 50, RemoteModel::Name, Qt::AscendingOrder, {0, 96, 80, 0},
                         {RemoteModel::Kind, RemoteModel::Modified, RemoteModel::Sound, RemoteModel::Picture, RemoteModel::PlaysOn}},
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
    connect(m_conn, &SshConnection::idle, this, &ServerPage::nextColumn);
    connect(m_columns, &ColumnsView::picked, this, [this](const QString& folder, const QString& name) {
        m_selectAfter = name.isEmpty() ? QStringList() : QStringList{name};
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
    m_emptyLink = new QToolButton(m_views);
    m_emptyLink->setObjectName(QStringLiteral("link"));
    m_emptyLink->setCursor(Qt::PointingHandCursor);
    m_emptyLink->hide();
    connect(m_emptyLink, &QToolButton::clicked, this, [this] {
        if (m_view == View::Search) searchBelow(m_searchText, QStringLiteral("/"));
        else searchBelow(m_filter->text().trimmed());
    });
    m_views->installEventFilter(this);

    m_chosen = new ChosenBar(m_views);
    setProperty("bubbleOver", QVariant::fromValue<QObject*>(m_views));   // messages stand in the middle of the same place
    m_chosen->add(QStringLiteral("download"), QStringLiteral("Download"), [this] { downloadSelected(); });
    m_chosen->add(QStringLiteral("copy"), QStringLiteral("Copy"), [this] { copySelection(false); });
    m_chosen->add(QStringLiteral("cut"), QStringLiteral("Move"), [this] { copySelection(true); });
    m_chosen->add(QStringLiteral("rename"), QStringLiteral("Rename"), [this] { renameSelection(); });
    m_chosen->add(QStringLiteral("restore"), QStringLiteral("Restore"), [this] { restoreSelection(); });
    m_chosen->add(QStringLiteral("trash"), QStringLiteral("Trash"), [this] { if (m_view == View::Trash) deleteSelectedForever(); else trashSelection(); })->setDanger(true);
    m_chosen->finish([this] { m_table->clearSelection(); });

    m_preview = new RemotePreview;
    connect(m_preview, &RemotePreview::openWanted, this, [this] { openChosen(false); });
    connect(m_preview, &RemotePreview::downloadWanted, this, &ServerPage::downloadSelected);
    connect(m_preview, &RemotePreview::mediaInfoWanted, this, &ServerPage::showMediaInfo);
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
    m_strip = new JobsStrip(m_jobs, this);
    h->addWidget(m_summary);
    h->addStretch(1);
    h->addWidget(m_strip, 0, Qt::AlignVCenter);
    m_bar->setFixedHeight(40);   // as high with a job in it as without one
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
        if (m_galleryFrom != FileView::Gallery && m_fileView == FileView::Gallery) setFileView(m_galleryFrom, false);   // a picture opened from the list: back there
        else if (!selectedEntries().isEmpty()) m_table->clearSelection();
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
    t.takesDrops = [this] { return m_view != View::Trash && lockedWhy().isEmpty(); };   // (what's dropped into the Trash would go into the folder from before)
    t.onNoDrop = [this] { if (m_view != View::Trash) refused(); };
    t.onDrop = [this](const QMimeData* d, Qt::DropAction a, int folderRow) {
        QString folder = m_path;
        if (folderRow >= 0) {
            if (m_model->isParent(folderRow)) folder = core::parentRemote(m_path);
            else if (const RemoteEntry* e = m_model->at(folderRow)) folder = pathOf(*e);
        }
        dropOnFolder(d, a, folder);
    };
    t.rowActions = [this]() -> QStringList {
        if (blocked() || (!m_conn->isOpen() && !m_sample)) return {};
        if (m_view == View::Trash) return {QStringLiteral("restore")};
        return {QStringLiteral("download"), QStringLiteral("rename"), QStringLiteral("trash")};
    };
    t.rowActionOff = [this](const QString& what) { return what != QLatin1String("download") && !lockedWhy().isEmpty(); };
    t.rowActionTip = [this](const QString& what) {
        if (m_table->rowActionOff(what)) return lockedWhy();
        return what == QLatin1String("download") ? QStringLiteral("Download")
               : what == QLatin1String("rename") ? QStringLiteral("Rename (F2)")
               : what == QLatin1String("restore") ? QStringLiteral("Restore: puts it back where it was")
                                                  : QStringLiteral("Move to the Trash (Delete)");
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
        m_commandLay->addWidget(m_restoreBtn);
        m_commandLay->addWidget(m_newBtn);
        m_commandLay->addSpacing(2);
        m_commandLay->addWidget(m_uploadBtn);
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
    // The jobs stand in the bar, or float at the lower right: nothing moves when one starts.
    if (row) static_cast<QHBoxLayout*>(m_bar->layout())->addWidget(m_strip, 0, Qt::AlignVCenter);
    else {
        m_bar->layout()->removeWidget(m_strip);
        m_strip->setParent(m_views);
    }
    m_strip->setFloating(row ? nullptr : m_views);
    m_strip->refresh();
    m_bar->setVisible(row);
    if (row) m_chosen->hide();
    untell();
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
    m_galleryFrom = FileView::Gallery;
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
    chooseFirst();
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

void ServerPage::setEmptyText(const QString& text, bool shown, const QString& link)
{
    m_emptyText->setText(text);
    m_emptyText->setVisible(shown);
    m_emptyLink->setText(link);
    m_emptyLink->setVisible(shown && !link.isEmpty());
    placeEmptyText();
}

void ServerPage::placeEmptyText()
{
    m_emptyText->setGeometry(m_views->rect().adjusted(12, 40, -12, -40));
    m_emptyText->raise();
    const QSize s = m_emptyLink->sizeHint();
    m_emptyLink->setGeometry((m_views->width() - s.width()) / 2, m_views->height() / 2 + m_emptyText->sizeHint().height() / 2 + 6, s.width(), s.height());
    m_emptyLink->raise();
    if (m_chosen->isVisible()) m_chosen->place();
    m_strip->place(m_strip->lift());
}

void ServerPage::chooseFirst()
{
    // Gallery always has something large: the first item, when nothing is chosen.
    if (m_fileView != FileView::Gallery || m_view == View::Trash || m_sort->rowCount() == 0 || !selectedEntries().isEmpty()) return;
    m_table->selectionModel()->setCurrentIndex(m_sort->index(0, 0), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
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
    const QString name = m_view == View::Trash ? QStringLiteral("Trash") : m_view == View::Search ? QStringLiteral("“%1”").arg(m_searchText) : folderName(m_path);
    m_tabBar->setText(m_tab, name, m_view == View::Trash ? QStringLiteral("What was moved to the Trash") : m_path,
                      m_view == View::Trash ? QStringLiteral("trash") : m_view == View::Search ? QStringLiteral("search") : QStringLiteral("folder"));
    m_folderTitle->setText(m_view == View::Search ? QStringLiteral("Results for “%1”").arg(m_searchText) : name);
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
    if (p && !paths.isEmpty()) {   // each server has its own: they are there again when one comes back to it
        const QString start = p->name + QLatin1Char('\t');
        m_s.filesServerTabs.removeIf([&start](const QString& l) { return l.startsWith(start); });
        m_s.filesServerTabs.prepend(start + QString::number(m_tab) + QLatin1Char('\t') + paths.join(QLatin1Char('\t')));
        while (m_s.filesServerTabs.size() > 30) m_s.filesServerTabs.removeLast();
    }
    saveSettingsSoon();
}

// The tabs that were open on a server, and which of them was shown.
QStringList ServerPage::tabsOf(const QString& server, int* shown) const
{
    const QString start = server + QLatin1Char('\t');
    for (const QString& l : m_s.filesServerTabs)
        if (l.startsWith(start)) {
            QStringList parts = l.mid(start.size()).split(QLatin1Char('\t'));
            *shown = parts.takeFirst().toInt();
            return parts;
        }
    *shown = m_s.filesTab;
    return m_s.filesTabsServer == server ? m_s.filesTabs : QStringList();
}

void ServerPage::tabMenu(int i, const QPoint& at)
{
    if (i < 0 || i >= m_tabs.size() || !m_conn->isOpen()) return;
    const Tab& t = m_tabs.at(i);
    const QString path = i == m_tab ? m_path : t.path;
    const QString only = QStringLiteral("There is only one tab.");
    PopMenu m(this);
    menus::setAvailable(m.add(QStringLiteral("close"), QStringLiteral("Close"), [this, i] { closeTab(i); }, QKeySequence(Qt::CTRL | Qt::Key_W)), m_tabs.size() > 1 && !blocked(), only);
    menus::setAvailable(m.add({}, QStringLiteral("Close the Other Tabs"), [this, i] { closeOtherTabs(i); }), m_tabs.size() > 1 && !blocked(), only);
    menus::setAvailable(m.add(QStringLiteral("duplicate"), QStringLiteral("Duplicate"), [this, path] { newTab(path); }), !blocked(), kBusy);
    menus::setAvailable(m.add(QStringLiteral("restore"), m_closedTabs.isEmpty() ? QStringLiteral("Open the Closed Tab Again") : QStringLiteral("Open %1 Again").arg(PopMenu::plain(folderName(m_closedTabs.last()))),
                              [this] { if (!m_closedTabs.isEmpty()) newTab(m_closedTabs.takeLast()); }),
                        !m_closedTabs.isEmpty() && !blocked(), QStringLiteral("No tab was closed yet."));
    m.addSeparator();
    m.add(QStringLiteral("link"), QStringLiteral("Copy Path"), [this, path] {
        QApplication::clipboard()->setText(path);
        tell(QStringLiteral("Copied the path."), QStringLiteral("ok"));
    });
    m.exec(at);
}

void ServerPage::closeOtherTabs(int i)
{
    if (i < 0 || i >= m_tabs.size() || blocked()) return;
    const bool shown = i == m_tab;
    m_tabs[m_tab].history = m_history;
    m_tabChanging = true;
    for (int t = int(m_tabs.size()) - 1; t >= 0; --t) {
        if (t == i) continue;
        rememberClosed(t);
        m_tabs.removeAt(t);
        m_tabBar->remove(t);
    }
    m_tab = 0;
    m_tabBar->setCurrent(0);
    m_tabChanging = false;
    if (shown) return keepTabs();
    m_history = m_tabs.first().history;
    if (m_tabs.first().trash) openTrash(m_tabs.first().path);
    else openFolder(m_tabs.first().path, Nav::Same);
}

void ServerPage::rememberClosed(int i)
{
    const QString path = i == m_tab ? m_path : m_tabs.at(i).path;
    if (path.isEmpty()) return;
    m_closedTabs << path;
    while (m_closedTabs.size() > 10) m_closedTabs.removeFirst();
}

// behind: beside the others, without leaving the folder that is shown (a middle click, as in a browser).
void ServerPage::newTab(const QString& path, bool behind)
{
    if (!m_conn->isOpen() || blocked()) return;
    const QString to = path.isEmpty() ? m_path : path;
    if (behind) {
        m_tabs << Tab{to, {}, false};
        m_tabChanging = true;
        m_tabBar->add(folderName(to), to);
        m_tabBar->setText(int(m_tabs.size()) - 1, folderName(to), to);
        m_tabChanging = false;
        return keepTabs();
    }
    m_tabs[m_tab].path = m_path;
    m_tabs[m_tab].history = m_history;
    m_tabs[m_tab].trash = m_view == View::Trash;
    m_tabs << Tab{to, {}, false};
    m_tabChanging = true;
    m_tab = m_tabBar->add(folderName(to), to);
    m_tabBar->setText(m_tab, folderName(to), to);
    m_tabBar->setCurrent(m_tab);
    m_tabChanging = false;
    m_history.clear();
    openFolder(to, Nav::Same);
}

void ServerPage::showTab(int i)
{
    if (i < 0 || i >= m_tabs.size() || i == m_tab) return;
    if (blocked() || !m_conn->isOpen()) {
        m_tabChanging = true;
        m_tabBar->setCurrent(m_tab);
        m_tabChanging = false;
        if (blocked()) tell(kBusy, QStringLiteral("warn"));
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
    if (m_tabs.size() < 2 || i < 0 || i >= m_tabs.size() || blocked()) return;
    const bool shown = i == m_tab;
    rememberClosed(i);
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
        if (c >= RemoteModel::Picture && !m_hasMedia) continue;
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
                             : now == RemoteModel::PlaysOn ? (o == Qt::AscendingOrder ? QStringLiteral("Fewest First") : QStringLiteral("Most First"))
                             : now == RemoteModel::Size || now == RemoteModel::Picture ? (o == Qt::AscendingOrder ? QStringLiteral("Smallest First") : QStringLiteral("Largest First"))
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
    PopMenu m(this);
    m.add(QStringLiteral("folder"), QStringLiteral("New Folder…"), [this] { newFolder(); }, QKeySequence(QStringLiteral("Ctrl+Shift+N")));
    m.add(QStringLiteral("text"), QStringLiteral("New Text File…"), [this] { newTextFile(); });
    if (!m_s.filesCommandRow) {   // the quiet look's + has Upload too
        m.addSeparator();
        m.add(QStringLiteral("upload"), QStringLiteral("Upload Files…"), [this] { uploadFiles(); });
        m.add(QStringLiteral("upload"), QStringLiteral("Upload Folder…"), [this] { uploadFolder(); });
    }
    m.exec(at);
}

// "…": what the row of commands has no button for.
void ServerPage::moreMenu(const QPoint& at)
{
    PopMenu m(this);
    const bool sel = !selectedEntries().isEmpty(), trash = m_view == View::Trash;
    const QString none = QStringLiteral("Choose files or folders in the list first.");
    const auto add = [&](const QString& icon, const QString& text, std::function<void()> run, bool on = true, const QString& why = {}, const QKeySequence& keys = {}, bool danger = false) {
        menus::setAvailable(m.add(icon, text, std::move(run), keys, danger), on && !blocked(), blocked() ? kBusy : why);
    };
    const QString locked = lockedWhy();
    const auto change = [&](const QString& icon, const QString& text, std::function<void()> run, bool on = true, const QString& why = {}, const QKeySequence& keys = {}, bool danger = false) {
        add(icon, text, std::move(run), on && locked.isEmpty(), locked.isEmpty() ? why : locked, keys, danger);
    };
    if (!m_s.filesCommandRow) {
        sortMenu(m.sub(QStringLiteral("Sort By"), QStringLiteral("sort")));
        viewMenu(m.sub(QStringLiteral("View"), QStringLiteral("grid")));
        m.addSeparator();
    }
    if (trash) {
        change(QStringLiteral("trash"), QStringLiteral("Empty Trash…"), [this] { emptyTrash(); }, !m_trashItems.isEmpty(), QStringLiteral("The Trash is empty."), {}, true);
    } else {
        if (!m_s.filesCommandRow) change(QStringLiteral("paste"), QStringLiteral("Paste"), [this] { paste(); }, !m_clip.paths.isEmpty(), QStringLiteral("Nothing cut or copied yet."), QKeySequence::Paste);
        change(QStringLiteral("duplicate"), QStringLiteral("Duplicate"), [this] { duplicateSelection(); }, sel, none, QKeySequence(Qt::CTRL | Qt::Key_D));
        PopMenu* zip = m.sub(QStringLiteral("Compress"), QStringLiteral("archive"));
        zip->add(QStringLiteral("archive"), QStringLiteral("To a .zip File"), [this] { compressSelection(core::remote::ArchiveKind::Zip); });
        zip->add(QStringLiteral("archive"), QStringLiteral("To a .tar.gz File"), [this] { compressSelection(core::remote::ArchiveKind::TarGz); });
        menus::setAvailable(zip->menuAction(), sel && !blocked() && locked.isEmpty(), blocked() ? kBusy : locked.isEmpty() ? none : locked);
        change(QStringLiteral("trash"), QStringLiteral("Delete Permanently…"), [this] { deleteSelectedForever(); }, sel, none, QKeySequence(Qt::SHIFT | Qt::Key_Delete), true);
        m.addSeparator();
        change(QStringLiteral("restore"), m_undo.isEmpty() ? QStringLiteral("Undo") : QStringLiteral("Undo %1").arg(PopMenu::plain(undoText())), [this] { undo(); }, !m_undo.isEmpty(), QStringLiteral("Nothing to undo."),
            QKeySequence::Undo);
        add(QStringLiteral("console"), QStringLiteral("Open Console Here"), [this] { if (const core::SshProfile* p = currentProfile()) emit openConsole(*p, m_path); });
    }
    if (!trash) add(QStringLiteral("video"), QStringLiteral("Media Info…"), [this] { showMediaInfo(); }, canShowMedia(), QStringLiteral("Choose one film or sound file in the list first."), QKeySequence(Qt::CTRL | Qt::Key_I));
    add(QStringLiteral("info"), QStringLiteral("Properties"), [this] { showProperties(); }, !trash || sel, none, QKeySequence(Qt::ALT | Qt::Key_Return));
    m.addSeparator();
    m.addAction(m_hiddenAct);
    m.addAction(m_parentRowAct);
    m.addAction(m_previewAct);
    m.addAction(m_commandRowAct);
    m.exec(at);
}

void ServerPage::buildMenu()
{
    m_menu = new QMenu(QStringLiteral("&Files"), this);
    m_menu->setToolTipsVisible(true);
    QAction* connectAct = m_menu->addAction(QStringLiteral("&Connect"), this, &ServerPage::connectCurrent);
    QAction* disconnectAct = m_menu->addAction(QStringLiteral("&Disconnect"), this, [this] { if (leaveJobs(QStringLiteral("Disconnect"))) disconnect(); });
    m_menu->addAction(QStringLiteral("&Add a Server…"), this, [this] { addServer(); });
    QAction* phoneAct = m_menu->addAction(QStringLiteral("Add to &Phone…"), this, &ServerPage::addToPhone);
    m_lockAct = m_menu->addAction(QStringLiteral("Read Onl&y"));
    m_lockAct->setCheckable(true);
    connect(m_lockAct, &QAction::triggered, this, [this](bool on) {
        setReadOnly(on);
        const core::SshProfile* p = currentProfile();
        m_lockAct->setChecked(p && p->readOnly);             // Cancel: as it was
    });
    connect(m_menu, &QMenu::aboutToShow, this, [this, phoneAct] {
        const core::SshProfile* p = currentProfile();
        menus::setAvailable(phoneAct, p != nullptr, QStringLiteral("Add a server first."));
        const QString wait = p && !p->readOnly ? ReadOnly::all().whyNotOn(p->name) : QString();
        m_lockAct->setChecked(p && p->readOnly);
        menus::setAvailable(m_lockAct, p && wait.isEmpty(), p ? wait : QStringLiteral("Add a server first."), kReadOnlyTip);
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
    const auto changes = [](QAction* a) { a->setProperty("changes", true); return a; };   // (not on a server that is read only)
    changes(listAct(m_menu, QStringLiteral("Cu&t"), [this] { copySelection(true); }, QKeySequence::Cut));
    listAct(m_menu, QStringLiteral("&Copy"), [this] { copySelection(false); }, QKeySequence::Copy);
    changes(listAct(m_menu, QStringLiteral("&Paste"), [this] { paste(); }, QKeySequence::Paste));
    changes(listAct(m_menu, QStringLiteral("D&uplicate"), [this] { duplicateSelection(); }, QKeySequence(Qt::CTRL | Qt::Key_D)));
    m_renameAct = changes(listAct(m_menu, QStringLiteral("&Rename"), [this] { renameSelection(); }, QKeySequence(Qt::Key_F2)));
    changes(listAct(m_menu, QStringLiteral("Move to the &Trash"), [this] { if (m_view == View::Trash) deleteSelectedForever(); else trashSelection(); }, QKeySequence(Qt::Key_Delete)));
    changes(listAct(m_menu, QStringLiteral("Delete &Permanently…"), [this] { deleteSelectedForever(); }, QKeySequence(Qt::SHIFT | Qt::Key_Delete)));
    m_mediaInfoAct = listAct(m_menu, QStringLiteral("Media I&nfo…"), [this] { showMediaInfo(); }, QKeySequence(Qt::CTRL | Qt::Key_I));
    listAct(m_menu, QStringLiteral("Propert&ies"), [this] { showProperties(); }, QKeySequence(Qt::ALT | Qt::Key_Return));
    listAct(m_menu, QStringLiteral("Copy Pat&h"), [this] {
        QStringList paths;
        for (const RemoteEntry& e : selectedEntries()) paths << pathOf(e);
        QApplication::clipboard()->setText(paths.isEmpty() ? m_path : paths.join(QLatin1Char('\n')));
        tell(paths.size() > 1 ? QStringLiteral("Copied %1 paths.").arg(core::fmt::count(paths.size())) : QStringLiteral("Copied the path."), QStringLiteral("ok"));
    }, QKeySequence(QStringLiteral("Ctrl+Shift+C")));
    m_undoAct = changes(listAct(m_menu, QStringLiteral("&Undo"), [this] { undo(); }, QKeySequence::Undo));
    m_undoAct->setProperty("undo", true);                     // (Edit > Undo is this one)
    addAction(m_undoAct);                                     // anywhere on the page: a text box keeps its own Ctrl+Z
    m_menu->addSeparator();
    changes(pageAct(m_menu, QStringLiteral("&New Folder…"), [this] { newFolder(); }, QKeySequence(QStringLiteral("Ctrl+Shift+N"))));
    changes(pageAct(m_menu, QStringLiteral("New Te&xt File…"), [this] { newTextFile(); }));
    changes(pageAct(m_menu, QStringLiteral("&Upload Files…"), [this] { uploadFiles(); }));
    changes(pageAct(m_menu, QStringLiteral("Upload &Folder…"), [this] { uploadFolder(); }));
    pageAct(m_menu, QStringLiteral("D&ownload…"), [this] { downloadSelected(); });
    QMenu* archive = m_menu->addMenu(QStringLiteral("Co&mpress"));
    connect(m_menu, &QMenu::aboutToShow, this, [this, zip = archive->menuAction()] { menus::setAvailable(zip, lockedWhy().isEmpty(), lockedWhy()); });
    changes(pageAct(archive, QStringLiteral("To a .&zip File"), [this] { compressSelection(core::remote::ArchiveKind::Zip); }));
    changes(pageAct(archive, QStringLiteral("To a .&tar.gz File"), [this] { compressSelection(core::remote::ArchiveKind::TarGz); }));
    changes(pageAct(m_menu, QStringLiteral("&Extract Here"), [this] { extractSelection(false); }));
    changes(pageAct(m_menu, QStringLiteral("Extract to a &Folder"), [this] { extractSelection(true); }));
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
    m_commandRowAct->setShortcut(QKeySequence(Qt::ALT | Qt::Key_C));   // (Alt+T is the menu Tools)
    m_commandRowAct->setToolTip(QStringLiteral("Off: the quiet look, with the folder's name large and the commands in a bar that comes up when something is chosen."));
    connect(m_commandRowAct, &QAction::toggled, this, &ServerPage::setCommandRow);
    m_previewAct = view->addAction(QStringLiteral("&Details Panel"));
    m_previewAct->setCheckable(true);
    m_previewAct->setChecked(previewShown());
    m_previewAct->setShortcut(QKeySequence(Qt::ALT | Qt::Key_P));
    connect(m_previewAct, &QAction::triggered, this, &ServerPage::togglePreview);
    m_hiddenAct = view->addAction(QStringLiteral("Show &Hidden Files"));
    m_hiddenAct->setCheckable(true);
    m_hiddenAct->setChecked(m_s.serverShowHidden);
    m_hiddenAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_H));
    connect(m_hiddenAct, &QAction::toggled, this, &ServerPage::setShowHidden);
    columnsMenu(view->addMenu(QStringLiteral("Columns in the L&ist")));
    m_parentRowAct = view->addAction(QStringLiteral("Row for the Folder Abo&ve"));
    m_parentRowAct->setCheckable(true);
    m_parentRowAct->setChecked(m_s.filesParentRow);
    m_parentRowAct->setToolTip(QStringLiteral("A first row “..” in every list, which opens the folder above. Backspace, the arrow up and the path do that too."));
    connect(m_parentRowAct, &QAction::toggled, this, [this](bool on) {
        m_s.filesParentRow = on;
        saveSettingsSoon();
        if (m_view == View::Folder && !m_path.isEmpty()) openFolder(m_path, Nav::Again);
    });
    view->addSeparator();
    pageAct(view, QStringLiteral("&Search"), [this] { focusSearch(); });   // (Ctrl+F: Edit > Find)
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
            bool on = open && !blocked();
            QString why = !open ? notOpen : kBusy;
            auto need = [&](bool ok, const QString& reason) {
                if (on && !ok) {
                    on = false;
                    why = reason;
                }
            };
            if (a->property("changes").toBool()) need(lockedWhy().isEmpty(), lockedWhy());
            // (QStringLiteral, not QLatin1String: the "…")
            if (a == m_renameAct) a->setText(sel.size() > 1 ? QStringLiteral("&Rename…") : QStringLiteral("&Rename"));   // (several: in a window)
            if (a == m_mediaInfoAct) need(canShowMedia(), QStringLiteral("Choose one film or sound file in the list first."));
            if (t == QLatin1String("Cut") || t == QLatin1String("Copy") || t == QLatin1String("Duplicate") || a == m_renameAct ||
                t == QLatin1String("Move to the Trash") || t == QStringLiteral("Download…") || t == QStringLiteral("Delete Permanently…") || t.startsWith(QLatin1String("To a .")))
                need(!sel.isEmpty(), none);
            if (t == QLatin1String("Paste")) need(!m_clip.paths.isEmpty(), QStringLiteral("Nothing cut or copied yet."));
            if (t == QLatin1String("Undo")) need(!m_undo.isEmpty(), QStringLiteral("Nothing to undo."));
            if (t.startsWith(QLatin1String("Extract"))) {
                bool any = false;
                for (const RemoteEntry& e : sel) any = any || (!e.isDir && core::remote::isArchive(e.name));
                need(any, QStringLiteral("Choose an archive (.zip, .tar.gz, .7z, .rar...) first."));
            }
            if (trash && (t == QLatin1String("Cut") || t == QLatin1String("Copy") || t == QLatin1String("Paste") || t == QLatin1String("Duplicate") ||
                          a == m_renameAct || t == QLatin1String("Move to the Trash") || t.startsWith(QLatin1String("New Folder")) ||
                          t.startsWith(QLatin1String("New Text")) || t.startsWith(QLatin1String("Upload")) || t.startsWith(QLatin1String("Download")) ||
                          t.startsWith(QLatin1String("To a .")) || t.startsWith(QLatin1String("Extract"))))
                need(false, QStringLiteral("Not in the Trash: Restore puts items back first."));
            menus::setAvailable(a, on, why);
        }
        if (m_undoAct) m_undoAct->setText(m_undo.isEmpty() ? QStringLiteral("&Undo") : QStringLiteral("&Undo %1").arg(PopMenu::plain(undoText())));
        if (open && !blocked()) {
            menus::setAvailable(backAct, canGoBack() || m_view != View::Folder, QStringLiteral("No folder before this one yet."));
            menus::setAvailable(forwardAct, canGoForward(), QStringLiteral("Nothing to go forward to: go Back first."));
            menus::setAvailable(upAct, !m_path.isEmpty() && m_path != QLatin1String("/"), QStringLiteral("This is the top folder (/)."));
            for (QAction* a : {closeAct, nextAct, prevAct}) menus::setAvailable(a, m_tabs.size() > 1, QStringLiteral("There is only one tab."));
        }
    });
    connect(m_menu, &QMenu::aboutToHide, this, [this] { if (m_undoAct) m_undoAct->setText(QStringLiteral("&Undo")); });
}

// The servers, the chosen one's commands, and how it is doing.
void ServerPage::fillServerMenu(PopMenu* m)
{
    const core::SshProfile* cur = currentProfile();
    const bool open = m_conn->isOpen();
    if (m_s.servers.size() > 1) {
        auto* group = new QActionGroup(m);
        for (const core::SshProfile& p : std::as_const(m_s.servers)) {
            QAction* a = m->addAction(PopMenu::plain(p.name));
            a->setCheckable(true);
            a->setChecked(cur && p.name == cur->name);
            a->setToolTip(!p.host.isEmpty() && !p.tailscaleHost.isEmpty() ? QStringLiteral("At home: %1\nThrough Tailscale: %2").arg(p.host, p.tailscaleHost)
                                                                          : p.user + QLatin1Char('@') + p.address());
            menus::setAvailable(a, !m_connecting, QStringLiteral("Connecting now."), a->toolTip());
            ReadOnly::mark(a, p.name);
            group->addAction(a);
            connect(a, &QAction::triggered, this, [this, name = p.name] { chooseServer(name); });
        }
        m->addSeparator();
    }
    if (cur) {
        const QString now = QStringLiteral("Connecting now.");
        if (open) m->add(QStringLiteral("unlink"), QStringLiteral("Disconnect"), [this] { if (leaveJobs(QStringLiteral("Disconnect"))) disconnect(); });
        else menus::setAvailable(m->add(QStringLiteral("plug"), QStringLiteral("Connect"), [this] { connectCurrent(); }), !m_connecting, now);
        menus::setAvailable(m->add(QStringLiteral("rename"), QStringLiteral("Edit…"), [this] { editServer(); }), !m_connecting, now);
        QAction* lock = m->add({}, QStringLiteral("Read Only"), [this, on = !cur->readOnly] { setReadOnly(on); });
        lock->setCheckable(true);
        lock->setChecked(cur->readOnly);
        const QString wait = cur->readOnly ? QString() : ReadOnly::all().whyNotOn(cur->name);
        menus::setAvailable(lock, wait.isEmpty(), wait, kReadOnlyTip);
        menus::setAvailable(m->add(QStringLiteral("close"), QStringLiteral("Remove…"), [this] { removeServer(); }), !m_connecting, now);
        m->add(QStringLiteral("phone"), QStringLiteral("Add to Phone…"), [this] { addToPhone(); })
            ->setToolTip(QStringLiteral("Shows a QR code: the phone app scans it and has this server's settings (never the password)."));
    }
    m->add(QStringLiteral("plus"), QStringLiteral("Add a Server…"), [this] { addServer(); });
    if ((open || m_sample) && !m_statusLines.isEmpty()) {
        m->addSeparator();
        for (const QString& l : m_statusLines.split(QLatin1Char('\n'))) m->addAction(PopMenu::plain(l))->setEnabled(false);
        if (m_ping >= 0) m->addAction(QStringLiteral("An answer takes %1 ms").arg(qMax(1, m_ping)))->setEnabled(false);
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
    m_serverPill->setServer(name, open && !m_conn->profile().tailscaleHost.isEmpty() ? (m_conn->route().tailscale ? QStringLiteral("through Tailscale") : QStringLiteral("at home")) : QString(), tone);
    m_serverPill->setToolTip(p ? QStringLiteral("%1: %2\nConnect, change or add a server, and see how it is doing.").arg(name, sub) : QStringLiteral("Add a server"));
    m_serverCard->setServer(name, sub.left(1).toUpper() + sub.mid(1), tone);
    for (ServerButton* b : {m_serverPill, m_serverCard}) b->setLocked(!lockedWhy().isEmpty());
}

QString ServerPage::lockedWhy() const
{
    const core::SshProfile* p = currentProfile();
    return p ? ReadOnly::why(p->name) : QString();
}

bool ServerPage::refused()
{
    const QString why = lockedWhy();
    if (why.isEmpty()) return false;
    tell(why, QStringLiteral("warn"), QStringLiteral("Server Settings…"), [this] { editServerAt({}, fixes::At::ServerReadOnly); });
    return true;
}

void ServerPage::setReadOnly(bool on)
{
    const core::SshProfile* cur = currentProfile();
    if (!cur || cur->readOnly == on) return;
    const QString name = cur->name;
    if (!on && !ReadOnly::mayTurnOff(this, name)) return;
    if (const QString wait = on ? ReadOnly::all().whyNotOn(name) : QString(); !wait.isEmpty()) return tell(wait, QStringLiteral("warn"));
    for (core::SshProfile& p : m_s.servers) {
        if (p.name != name) continue;
        p.readOnly = on;
        if (m_conn->isOpen() && m_conn->profile().name == name) m_conn->setProfile(p);
    }
    ReadOnly::all().set(name, on);
    saveSettingsSoon();
    said(on ? QStringLiteral("%1 is read only now: Packrat changes nothing on it.").arg(name) : QStringLiteral("Read Only is off. Packrat can change things on %1 again.").arg(name));
}

void ServerPage::serversEdited()
{
    refreshServerButtons();
    updateButtons();
    emit serversChanged();
}

void ServerPage::chooseServer(const QString& name)
{
    if (name == m_s.currentServer || !leaveJobs(QStringLiteral("Change the Server"))) return;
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

void ServerPage::addServerOver(QWidget* over)
{
    core::SshProfile p;
    ServerDialog d(p, namesExcept(m_s.servers, QString()), over ? over : this);
    if (m_libraries) d.media()->setLibraries(m_libraries());
    if (d.exec() != QDialog::Accepted) return;
    p = d.profile();
    if (d.secretTyped() && !d.secret().isEmpty()) secrets::save(serverSecretName(p), d.secret());
    m_s.servers << p;
    ReadOnly::all().set(p.name, p.readOnly);
    // The one that is connected stays: the new one is there to be chosen.
    const bool stay = m_conn->isOpen() || m_connecting;
    if (!stay) {
        m_s.currentServer = p.name;
        m_connectError.clear();
    }
    refreshServerButtons();
    fillPlaces();
    saveSettingsSoon();
    emit serversChanged();
    if (stay) said(QStringLiteral("Added %1.").arg(p.name), QStringLiteral("Open It"), [this, name = p.name] {
        chooseServer(name);
        connectCurrent();
    });
    else said(QStringLiteral("Added %1.").arg(p.name));
    updateButtons();
}

void ServerPage::editServerAt(const QString& name, fixes::At field, QWidget* over)
{
    const core::SshProfile* cur = currentProfile();
    for (const core::SshProfile& x : std::as_const(m_s.servers))
        if (!name.isEmpty() && x.name == name) cur = &x;
    if (!cur) return;
    const bool shown = cur->name == m_s.currentServer;   // (another page asked for another one)
    const core::SshProfile old = *cur;
    ServerDialog d(old, namesExcept(m_s.servers, old.name), over ? over : this);
    if (m_libraries) d.media()->setLibraries(m_libraries());
    d.showField(field);
    if (d.exec() != QDialog::Accepted) return;
    core::SshProfile p = d.profile();
    // Another name or media folder leaves the connection alone; another way in needs a new one.
    const bool live = shown && m_conn->isOpen();
    const bool again = live && (p.host != old.host || p.tailscaleHost != old.tailscaleHost || p.through != old.through || p.port != old.port || p.user != old.user ||
                                p.auth != old.auth || p.keyFile != old.keyFile || (d.secretTyped() && !d.secret().isEmpty()));
    if (again && !leaveJobs(QStringLiteral("Connect Again"))) return;
    // (Something began to change the server while the window was open: that isn't cut in half.)
    const QString wait = p.readOnly && !old.readOnly ? ReadOnly::all().whyNotOn(old.name) : QString();
    if (!wait.isEmpty()) p.readOnly = false;
    p.pinned = old.pinned;   // Places' folders aren't in the dialog
    p.recent = old.recent;
    for (core::SshProfile& x : m_s.servers)
        if (x.name == old.name) x = p;
    forgetTypedSecret(old);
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
    FolderFlow::it().serverRenamed(m_s, old.name, p.name);
    for (QString& l : m_s.filesServerTabs)
        if (l.startsWith(old.name + QLatin1Char('\t'))) l = p.name + l.mid(old.name.size());
    if (live && !again) m_conn->setProfile(p);
    ReadOnly::all().rename(old.name, p.name);
    ReadOnly::all().set(p.name, p.readOnly);
    if (!wait.isEmpty()) tell(QStringLiteral("Read Only is still off. %1").arg(wait), QStringLiteral("warn"));
    refreshServerButtons();
    fillPlaces();
    saveSettingsSoon();
    emit serversChanged();
    if (again) {
        disconnect();
        connectCurrent();
    }
    updateButtons();
}

void ServerPage::removeServer(const QString& which, QWidget* over)
{
    const core::SshProfile* cur = currentProfile();
    for (const core::SshProfile& x : std::as_const(m_s.servers))
        if (!which.isEmpty() && x.name == which) cur = &x;
    if (!cur) return;
    const core::SshProfile old = *cur;
    const QString name = old.name;
    const bool shown = name == m_s.currentServer;
    const QStringList work = m_workAt ? m_workAt(name) : QStringList();
    const QString busy = work.isEmpty() ? QString() : QStringLiteral(APP_NAME " is still working with it (%1), and what isn't done yet can fail. ").arg(work.join(QStringLiteral(", ")));
    const auto with = std::count_if(m_s.syncPairs.cbegin(), m_s.syncPairs.cend(), [&name](const SyncPair& p) { return p.server == name; });
    const QString pairs = with == 0 ? QString() : with == 1 ? QStringLiteral(" 1 pair of Sync Folders uses this server: it stays in its list, but can't run without it.")
                                                            : QStringLiteral(" %1 pairs of Sync Folders use this server: they stay in their list, but can't run without it.").arg(with);
    if (!asks::sure(over ? over : this, {QStringLiteral("Remove %1 from the list?").arg(name), busy + QStringLiteral("Its tabs, pinned folders and saved password go too. Nothing on the server changes.") + pairs,
                           busy.isEmpty() ? QStringLiteral("Remove") : QStringLiteral("Remove Anyway"), true, QStringLiteral("Remove Server")}) ||
        (shown && !leaveJobs(QStringLiteral("Remove the Server"))))
        return;
    if (shown && m_conn->isOpen()) disconnect();
    secrets::remove(serverSecretName(old));
    forgetTypedSecret(old);
    for (int i = 0; i < m_s.servers.size(); ++i)
        if (m_s.servers.at(i).name == name) m_s.servers.removeAt(i--);
    if (shown) m_s.currentServer = m_s.servers.isEmpty() ? QString() : m_s.servers.first().name;
    m_s.filesServerTabs.removeIf([&name](const QString& l) { return l.startsWith(name + QLatin1Char('\t')); });
    if (shown) m_connectError.clear();   // it was about the one that is gone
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
    m_closedTabs.clear();
    m_connectError.clear();
    updateButtons();
    log(QStringLiteral("Connecting to %1 (%2@%3)…").arg(p.name, p.user, p.address()));
    connectServer(m_conn, p, this, [this, p](bool ok, const QString& error) {
        m_connecting = false;
        if (!ok) {
            m_jellyfinPath.clear();
            m_showPath.clear();
            m_goTo.clear();
            if (wasCancelled(error)) {   // Cancel is no error: the page offers Connect again
                log(error);
                updateButtons();
                return;
            }
            m_connectError = error;
            m_log->add(QStringLiteral("Couldn't connect to %1: %2").arg(p.name, error), QStringLiteral("err"));   // (the page says it in its middle)
            updateButtons();
            return;
        }
        log(QStringLiteral("Connected to %1%2.").arg(p.name, wayText()));
        m_home = m_conn->home();
        m_thumbs->start(m_conn);
        m_media->start(m_conn);
        m_jobs->start();
        FolderFlow::it().askRooms(m_s, m_conn, p.name);        // (the cards Folders show the free space)
        // Undo is for the server the work was done on.
        const QString who = QStringLiteral("%1@%2:%3").arg(p.user, p.host).arg(p.port);
        if (who != m_undoFor) m_undo.clear();
        m_undoFor = who;
        m_drives.clear();
        m_drivesAsked = false;
        m_recentShown = p.recent;   // the newest first; from now on each one stays where it is
        // The tabs from before, or one with the folder last open (on this server, not on another one).
        const bool sameServer = m_s.filesTabsServer.isEmpty() || m_s.filesTabsServer == p.name;
        int shown = 0;
        const QStringList paths = tabsOf(p.name, &shown);
        QString start = sameServer && !m_s.serverPath.isEmpty() ? m_s.serverPath : !paths.isEmpty() ? paths.value(shown, paths.first()) : p.mediaFolder;
        if (start.isEmpty()) start = QStringLiteral(".");
        resetTabs();
        if (paths.size() > 1) {
            m_tabChanging = true;
            const int at = qBound(0, shown, int(paths.size()) - 1);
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
        if (const QString path = std::exchange(m_showPath, {}); !path.isEmpty())   // after the folder that is being opened
            m_conn->run<bool>([](core::SshSession&) { return true; }, [this, path, name = p.name](bool) { showPath(name, path); });
        if (const QString path = std::exchange(m_goTo, {}); !path.isEmpty())
            m_conn->run<bool>([](core::SshSession&) { return true; }, [this, path, name = p.name](bool) { goTo(name, path); });
        lookAtDrives();
        countTrash();
    }, [this](const core::SshProfile& np) {   // Set Up Key Sign-In ran: the server's settings changed
        storeServer(m_s.servers, np);
        saveSettingsSoon();
        refreshServerButtons();
        said(QStringLiteral("%1 has your key now: no password is needed any more.").arg(np.name));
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
        if (s.look(core::jelly::mountsCommand(), &out, nullptr, &code, &why)) there(core::jelly::onServer(path, QString::fromUtf8(out)));
        return f;
    }, [this, path](const Found& f) {
        if (!m_conn->isOpen()) return;
        if (f.path.isEmpty()) return problem(QStringLiteral("Jellyfin has it at %1, but that isn't on this server. If Jellyfin runs in Docker, this user may not ask Docker which folder it is.").arg(path));
        if (f.folder) return openFolder(f.path);
        m_selectAfter = {baseName(f.path)};
        openFolder(core::parentRemote(f.path));
    });
}

void ServerPage::showPath(const QString& server, const QString& path)
{
    if (path.isEmpty() || m_sample) return;
    if (server != m_s.currentServer) {
        m_showPath = path;
        chooseServer(server);
        if (server != m_s.currentServer) {               // (a job of the other one goes on)
            m_showPath.clear();
            return;
        }
        if (!m_conn->isOpen()) connectCurrent();
        return;
    }
    if (!m_conn->isOpen()) {
        m_showPath = path;
        return connectCurrent();
    }
    m_selectAfter = {baseName(path)};
    openFolder(core::parentRemote(path));
}

void ServerPage::goTo(const QString& server, const QString& folder)
{
    if (m_sample) return;
    m_goTo = folder;
    if (server != m_s.currentServer) chooseServer(server);         // (connects, if the other one was connected)
    if (server != m_s.currentServer) m_goTo.clear();               // (a job of the other one goes on)
    else if (m_conn->isOpen()) {
        if (const QString f = std::exchange(m_goTo, {}); !f.isEmpty()) openFolder(f);
    } else if (!m_connecting) connectCurrent();
}

QString ServerPage::whyHeld(const QString& server, const QStringList& paths) const
{
    if (!m_conn->isOpen() || server != m_s.currentServer) return {};
    const FileJobs::Job* j = m_jobs->inTheWay(paths, true);
    return j ? QStringLiteral("The Files page works on this right now: %1. Wait for it, or stop it there.").arg(j->what) : QString();
}

void ServerPage::showFileOf(const QString& server, const QString& path)
{
    chooseServer(server);
    if (m_s.currentServer == server) showJellyfinPath(path);       // (work on the other one may go on: it stays there)
}

void ServerPage::disconnect()
{
    m_jobs->close();
    m_searchJob = 0;
    m_thumbs->stop();
    m_media->stop();
    m_renaming.clear();
    m_conn->close();
    ++m_listSeq;   // a listing still on its way isn't shown any more
    ++m_previewSeq;
    *m_previewNow = m_previewSeq;
    m_opening = 0;
    m_wantKeys = false;
    m_found = {};
    m_foundBehind.clear();
    m_history.clear();   // the history belongs to this connection, and so does the folder
    m_path.clear();
    m_selectAfter.clear();
    m_view = View::Folder;
    m_trashItems.clear();
    m_trashCount = -1;
    m_ping = -1;
    m_statusLines.clear();
    m_previewPath.clear();
    setSearchText(QString());
    m_sort->setFilterText(QString());
    m_model->setMarks({});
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
    const QStringList media = p->media().isEmpty() ? QStringList{QStringLiteral("/")} : p->mediaPaths();
    QString paths;
    for (const QString& f : media) paths += QLatin1Char(' ') + core::shellQuote(f);
    // One command for all of it; each part says nothing if its tool isn't there.
    const QString cmd = QStringLiteral(
        "echo DISK; df -kP%1 2>/dev/null | tail -n +2; echo UP; uptime -p 2>/dev/null; echo JF; "
        "(systemctl is-active jellyfin 2>/dev/null || docker ps --filter name=jellyfin --format '{{.Status}}' 2>/dev/null) | head -n 1")
                            .arg(paths);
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
        s.look(cmd, &out, nullptr, &code, &err);
        r.out = QString::fromUtf8(out);
        return r;
    }, [this, media](const Status& r) {
        if (!m_conn->isOpen()) return;
        m_ping = r.ping;
        QString up, jf, section;
        QStringList disks;                                    // a drive once, however many of the folders are on it
        for (const QString& line : r.out.split(QLatin1Char('\n'))) {
            const QString l = line.trimmed();
            if (l == QLatin1String("DISK") || l == QLatin1String("UP") || l == QLatin1String("JF")) { section = l; continue; }
            if (l.isEmpty()) continue;
            if (section == QLatin1String("DISK")) {
                const QStringList f = l.split(QLatin1Char(' '), Qt::SkipEmptyParts);   // Filesystem Size Used Avail Use% Mounted
                if (f.size() >= 6) disks << QStringLiteral("%1 free of %2 (%3 used) on %4").arg(core::fmt::size(f.at(3).toLongLong() * 1024), core::fmt::size(f.at(1).toLongLong() * 1024), f.at(4), QStringList(f.mid(5)).join(QLatin1Char(' ')));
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
        disks.removeDuplicates();
        for (const QString& disk : std::as_const(disks)) lines << QStringLiteral("Media drive: %1").arg(disk);
        if (disks.isEmpty()) lines << QStringLiteral("Disk space of %1: unknown").arg(media.join(QStringLiteral(", ")));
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
    currentView()->setFocus();   // (if there is no such folder, the address bar takes it back)
    openFolder(typedPath(text));
}

void ServerPage::suggestFolders(const QString& typedFolder)
{
    if (!m_conn->isOpen() || blocked()) return;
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
    if (!m_conn->isOpen() || m_path.isEmpty()) return setEmptyText(QString(), false);
    const QString typed = m_filter->text().trimmed();
    int rows = m_sort->rowCount();
    if (rows > 0 && m_sort->index(0, 0).data(RemoteModel::IsParentRole).toBool()) --rows;
    if (m_view == View::Search) {
        setEmptyText(QStringLiteral("Nothing in %1 is called “%2”.").arg(folderName(m_path), m_searchText), rows == 0,
                     m_path == QLatin1String("/") ? QString() : QStringLiteral("Search the Whole Server"));
    } else if (!typed.isEmpty() && !m_model->entries().isEmpty()) {
        setEmptyText(QStringLiteral("Nothing here is called “%1”.").arg(typed), rows == 0, m_view == View::Trash ? QString() : QStringLiteral("Search the Folders Below"));
    } else if (m_view == View::Trash) {
        setEmptyText(QStringLiteral("The Trash is empty."), m_trashItems.isEmpty());
    } else {
        int hidden = 0;
        for (const RemoteEntry& e : m_model->entries()) hidden += e.name.startsWith(QLatin1Char('.'));
        setEmptyText(hidden > 0 ? QStringLiteral("Only hidden files are here. Ctrl+H shows them.") : QStringLiteral("This folder is empty."), rows == 0);
    }
}

void ServerPage::setSearchText(const QString& t)
{
    m_quietSearch = true;
    m_filter->setText(t);
    m_quietSearch = false;
}

void ServerPage::takeKeyboard()
{
    if (m_conn->isOpen() && !m_pathBar->editing() && !m_filter->hasFocus()) currentView()->setFocus(Qt::OtherFocusReason);
}

void ServerPage::takeKeys()
{
    if (!std::exchange(m_wantKeys, false) || !isVisible() || m_pathBar->editing()) return;
    // (More was typed into the search box meanwhile: it keeps them.)
    if (m_filter->hasFocus() && m_filter->text().trimmed() != (m_view == View::Search ? m_searchText : QString())) return;
    currentView()->setFocus(Qt::OtherFocusReason);
}

void ServerPage::keepFound(const QString& leavingFor)
{
    if (m_view != View::Search) return;
    m_found.chosen.clear();
    for (const RemoteEntry& e : selectedEntries()) m_found.chosen << e.name;
    m_found.scrolled = currentView()->verticalScrollBar()->value();
    m_foundBehind = leavingFor;
}

QString ServerPage::jobsQuestion() const
{
    const qsizetype n = m_jobs->jobs().size();
    return n == 1 ? QStringLiteral("Stop the job that isn't done yet?") : QStringLiteral("Stop %1 jobs that aren't done yet?").arg(n);
}

QString ServerPage::jobsLeft() const
{
    QStringList what;
    for (const FileJobs::Job& j : m_jobs->jobs()) what << j.what;
    const QString more = what.size() > 3 ? QStringLiteral(" and %1 more").arg(what.size() - 3) : QString();
    return what.mid(0, 3).join(QStringLiteral(", ")) + more + QStringLiteral(". What is there already stays, the rest doesn't come.");
}

bool ServerPage::leaveJobs(const QString& doWhat)
{
    return !m_jobs->busy() || asks::sure(this, {jobsQuestion(), jobsLeft(), QStringLiteral("Stop and %1").arg(doWhat), true, doWhat});
}

void ServerPage::openFolder(const QString& path, Nav nav)
{
    const QString typed = std::exchange(m_typed, QString());
    const QStringList select = std::exchange(m_selectAfter, {});
    if (!m_conn->isOpen() || path.isEmpty()) return;
    const bool again = nav == Nav::Again;
    if (const Bubble* b = Bubble::of(this); !again && b && b->tone() == QLatin1String("err")) untell();   // it was about the last step
    if (again && m_opening != 0) return;   // the user is on the way to another folder
    // Read again in the background: whatever is asked for meanwhile counts, not this.
    const int seq = again ? m_listSeq : ++m_listSeq;
    if (!again) {
        m_opening = seq;
        if (m_columnStop) *m_columnStop = true;
        m_media->makeWay();
        m_wantKeys = true;
        stopSearch();
    }
    // A slow answer says so (a quick one would only flicker).
    QTimer::singleShot(350, this, [this, seq, again] {
        if (!again && seq == m_listSeq && m_model->entries().isEmpty() && m_conn->isOpen()) setEmptyText(QStringLiteral("Reading the folder…"), true);
    });
    struct Listing {
        bool ok = false, gone = false, file = false;
        QString path, error, df;
        QList<RemoteEntry> entries;
    };
    const int reading = ++m_readings;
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
            s.look(core::remote::freeSpaceCommand(l.path), &out, nullptr, &code, &e);
            l.df = QString::fromUtf8(out);
        }
        return l;
    }, [this, path, nav, seq, typed, select, again, reading](Listing l) {
        if (seq != m_listSeq || !m_conn->isOpen()) return;   // another folder was asked for meanwhile
        if (!again) ++m_listSeq;                              // (the same folder read twice in a row: the second one counts too)
        withNewNames(l.path, reading, &l.entries);
        if (!again) opened();
        if (l.file) {   // a file's path: its folder, with the file chosen
            m_selectAfter = {baseName(path)};
            openFolder(core::parentRemote(path), nav);
            return;
        }
        if (!l.ok && again) {   // the folder shown is gone: the one above it
            if (l.gone && path != QLatin1String("/")) openFolder(core::parentRemote(path));
            return;
        }
        if (!l.ok) {
            const QString why = l.gone ? QStringLiteral("There is no folder %1 on the server.").arg(path) : QStringLiteral("Couldn't open %1. %2").arg(path, core::remote::plainWhy(l.error));
            // A recent folder that was deleted or renamed: it isn't offered any more. (A pinned one the user takes out.)
            if (core::SshProfile* p = editableProfile(); l.gone && p && p->recent.contains(path)) {
                p->recent.removeAll(path);
                m_recentShown.removeAll(path);
                saveSettingsSoon();
                fillPlaces();
            }
            m_wantKeys = false;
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
        if (m_view == View::Search && l.path != m_path) keepFound(l.path);
        else if (l.path != m_foundBehind) m_foundBehind.clear();
        if (nav == Nav::Same || again) {
        } else if (m_view != View::Search)
            m_history.arrived(m_view == View::Trash ? kTrashPlace : m_path, l.path, nav == Nav::Back ? core::FolderHistory::Step::Back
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
        if (changed && nav != Nav::Same) m_galleryFrom = FileView::Gallery;
        const QModelIndex was = m_table->currentIndex();
        const QString current = was.isValid() ? was.siblingAtColumn(RemoteModel::Name).data(RemoteModel::PathRole).toString() : QString();
        m_view = View::Folder;
        m_searchText.clear();
        m_path = l.path;
        m_s.serverPath = m_path;
        saveSettingsSoon();
        if (!again) m_pathBar->setPath(m_path);   // (an address being typed isn't taken away)
        if (changed) {   // a new folder: the search box starts empty (as in Dolphin)
            setSearchText(QString());
            m_sort->setFilterText(QString());
        }
        m_model->setMarks(core::remote::searchPatterns(m_filter->text().trimmed()));
        m_thumbs->look(m_path, l.entries);
        m_model->setKindHeader(QStringLiteral("Type"));
        m_model->setFolder(m_path);
        m_model->setEntries(l.entries, m_s.filesParentRow && m_path != QLatin1String("/"));
        m_sort->resort();
        if (!core::remote::parseFreeSpace(l.df, &m_freeBytes, &m_diskTotal)) m_freeBytes = m_diskTotal = -1;
        // The folder's drive, as fresh as this answer.
        if (const int d = core::facts::driveOf(m_drives, m_path); d >= 0 && m_diskTotal == m_drives.at(d).total && m_freeBytes != m_drives.at(d).free) {
            m_drives[d].free = m_freeBytes;
            fillPlaces();
        }
        if (!again) rememberRecent(m_path);
        markPlace();
        nameTab();
        showRightPage();
        nothingHere();
        // The view chosen in this folder before, or the usual one. (The same folder again keeps what it has.)
        // Columns stay while one walks up and down in them: the folders beside each other are one view.
        const auto below = [](const QString& a, const QString& b) { return b == QLatin1String("/") || a.startsWith(b + QLatin1Char('/')); };
        const bool walking = changed && m_fileView == FileView::Columns && !from.isEmpty() && (below(from, m_path) || below(m_path, from));
        const FileView v = changed && !walking ? fileviews::fromKey(viewFor(m_path), usualView()) : m_fileView;
        if (v != m_fileView || v == FileView::Columns) setFileView(v, false);
        else shapeTiles();
        m_columns->setListing(m_path, l.entries);
        // Typing a name jumps to it (in the Name column).
        int row = 0;
        if (!changed && !current.isEmpty())   // (the same one as before, if it is still there)
            for (int r = 0; r < m_sort->rowCount(); ++r)
                if (m_sort->index(r, 0).data(RemoteModel::PathRole).toString() == current) row = r;
        if (m_sort->rowCount() > 0) m_table->selectionModel()->setCurrentIndex(m_sort->index(row, RemoteModel::Name), QItemSelectionModel::NoUpdate);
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
        chooseFirst();
        takeKeys();
        emit listed();
    });
}

// F5: what is shown, read again.
void ServerPage::showAgain()
{
    if (m_view == View::Trash) openTrash();
    else if (m_view == View::Search) lookForAgain();
    else openFolder(m_path, Nav::Again);
    lookAtDrives();
}

void ServerPage::listColumn(const QString& folder)
{
    if (m_sample || !m_conn->isOpen()) return;
    if (!m_columnsLeft.contains(folder)) m_columnsLeft << folder;
    QTimer::singleShot(0, this, &ServerPage::nextColumn);   // (asked for while its column is being made: it isn't shown yet)
}

// One after the other, and only while nobody waits for a folder: a large one above it held a click up for as long as
// it took to read (all of it goes over one connection). One that was given up for that is read again afterwards.
void ServerPage::nextColumn()
{
    if (!m_conn->isOpen()) m_columnsLeft.clear();
    if (m_columnStop && !m_columnNow.isEmpty() && !m_columns->shows(m_columnNow)) *m_columnStop = true;
    m_columnsLeft.removeIf([this](const QString& f) { return !m_columns->shows(f); });
    if (!m_columnNow.isEmpty() || m_opening != 0 || m_columnsLeft.isEmpty()) return;
    // The nearest one first: it is the one in view.
    m_columnNow = *std::max_element(m_columnsLeft.cbegin(), m_columnsLeft.cend(), [](const QString& a, const QString& b) { return a.size() < b.size(); });
    m_columnsLeft.removeAll(m_columnNow);
    m_columnStop = std::make_shared<std::atomic_bool>(false);
    struct Column {
        bool stopped = false;
        QList<RemoteEntry> entries;
    };
    m_conn->run<Column>([folder = m_columnNow, stop = m_columnStop](core::SshSession& s) {
        Column c;
        QString err;
        const bool ok = s.list(folder, &c.entries, &err, [&stop] { return stop->load(); });
        c.stopped = !ok && stop->load();
        return c;
    }, [this](const Column& c) {   // (the next one: see SshConnection::idle)
        const QString folder = std::exchange(m_columnNow, QString());
        if (!c.stopped) m_columns->setListing(folder, c.entries);
        else if (!m_columnsLeft.contains(folder)) m_columnsLeft.prepend(folder);
    });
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
    const QString name = baseName(e.name);
    if (e.isDir) {
        if (inNewTab) newTab(pathOf(e), true);
        else openFolder(pathOf(e));
        return;
    }
    if (e.broken) return problem(e.target.isEmpty() ? QStringLiteral("%1 is a link to something that isn't there any more.").arg(name)
                                                    : QStringLiteral("%1 is a link to %2, which isn't there any more.").arg(name, e.target));
    // What's in a file of the server is shown here, never changed.
    using core::files::Kind;
    const Kind k = core::files::kindOf(e);
    if (k == Kind::Picture && core::files::isPicture(e.name)) {
        if (m_fileView == FileView::Gallery) return;
        const FileView from = m_fileView;
        setFileView(FileView::Gallery, false);
        m_galleryFrom = from;   // Esc and Back return there
    } else if (m_player && isPlayed(e)) {
        auto film = std::make_unique<FileFilm>(key(), RemoteFilm::Login{m_conn->profile(), m_conn->secret(), knownHostsFile()}, pathOf(e));
        if (m_player->goOn(film->page(), film->id())) return;   // (it plays already, in the corner)
        m_player->open(film.release(), 0);
        m_player->goBack();
    } else if (core::files::isText(e.name)) {
        showText(e);
    } else if (core::remote::isArchive(e.name)) {
        tell(QStringLiteral("%1 is packed. Extract it to use what is in it.").arg(name), {}, QStringLiteral("Extract to a Folder"), [this] { extractSelection(true); });
    } else {
        tell(k == Kind::Video ? QStringLiteral("Packrat doesn't play videos. Jellyfin does, or a player on this PC after a download.")
             : k == Kind::Music ? QStringLiteral("Packrat doesn't play music. Jellyfin does, or a player on this PC after a download.")
                                : QStringLiteral("Packrat can't show what is in %1. Download it to open it on this PC.").arg(name),
             {}, QStringLiteral("Download…"), [this] { downloadSelected(); });
    }
}

// The text of a file, to be read: in a window of its own, a large one shortened.
void ServerPage::showText(const RemoteEntry& e)
{
    constexpr qint64 most = 2 * 1024 * 1024;
    auto* w = new TextWindow(baseName(e.name), pathOf(e), window());
    connect(w, &TextWindow::downloadWanted, this, &ServerPage::downloadSelected);
    w->show();
    struct Text {
        bool ok = false;
        QByteArray bytes;
        QString error;
    };
    m_conn->run<Text>([path = pathOf(e)](core::SshSession& s) {
        Text t;
        t.ok = s.readStart(path, most, &t.bytes, &t.error);
        return t;
    }, [w = QPointer<TextWindow>(w), size = e.size](const Text& t) {
        if (!w) return;
        if (t.ok) w->setText(QString::fromUtf8(t.bytes), size > most ? QStringLiteral("Only the first %1 of %2 are shown.").arg(core::fmt::size(most), core::fmt::size(size)) : QString());
        else w->setProblem(QStringLiteral("Couldn't read it. %1").arg(core::remote::plainWhy(t.error)));
    });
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
    if (!m_conn->isOpen() || blocked()) return;
    if (m_fileView == FileView::Gallery && m_galleryFrom != FileView::Gallery) return setFileView(m_galleryFrom, false);   // from a picture to its list
    if (m_view == View::Search || (m_view == View::Trash && !m_history.canGoBack())) {   // Back is the folder it was opened from
        openFolder(m_path, m_view == View::Trash ? Nav::Back : Nav::Go);
        return;
    }
    if (!m_foundBehind.isEmpty() && m_foundBehind == m_path) {   // opened from a search's results: those again
        if (m_history.canGoBack() && m_history.backTarget() == m_found.folder) m_history.arrived(m_path, m_found.folder, core::FolderHistory::Step::Back);
        m_wantKeys = true;
        showFound(FoundItems(m_found), false);
        return;
    }
    if (!m_history.canGoBack()) return;
    if (m_history.backTarget() == kTrashPlace) openTrash({}, core::FolderHistory::Step::Back);
    else openFolder(m_history.backTarget(), Nav::Back);
}

void ServerPage::forward()
{
    if (!m_history.canGoForward() || !m_conn->isOpen() || blocked()) return;
    if (m_history.forwardTarget() == kTrashPlace) openTrash({}, core::FolderHistory::Step::Forward);
    else openFolder(m_history.forwardTarget(), Nav::Forward);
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
                if (blocked()) tell(kBusy, QStringLiteral("warn"));
                else newTab(folder, true);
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
    PopMenu m(this);
    const bool one = sel.size() == 1;
    auto add = [&](PopMenu* menu, const QString& icon, const QString& text, std::function<void()> f, bool on = true, const QString& why = {}, const QKeySequence& keys = {}, bool danger = false) {
        QAction* a = menu->add(icon, text, std::move(f), keys, danger);
        menus::setAvailable(a, on && !blocked(), blocked() ? kBusy : why);
        return a;
    };
    const QString locked = lockedWhy();
    const auto change = [&](PopMenu* menu, const QString& icon, const QString& text, std::function<void()> f, bool on = true, const QString& why = {}, const QKeySequence& keys = {}, bool danger = false) {
        return add(menu, icon, text, std::move(f), on && locked.isEmpty(), locked.isEmpty() ? why : locked, keys, danger);
    };
    if (m_view == View::Trash) {
        const QString none = QStringLiteral("Choose items in the Trash first.");
        change(&m, QStringLiteral("restore"), QStringLiteral("Restore"), [this] { restoreSelection(); }, !sel.isEmpty(), none);
        change(&m, QStringLiteral("trash"), QStringLiteral("Delete Permanently…"), [this] { deleteSelectedForever(); }, !sel.isEmpty(), none, QKeySequence(Qt::Key_Delete), true);
        m.addSeparator();
        change(&m, QStringLiteral("trash"), QStringLiteral("Empty Trash…"), [this] { emptyTrash(); }, !m_trashItems.isEmpty(), QStringLiteral("The Trash is empty."), {}, true);
        add(&m, QStringLiteral("info"), QStringLiteral("Properties"), [this] { showProperties(); }, !sel.isEmpty(), none, QKeySequence(Qt::ALT | Qt::Key_Return));
        m.exec(at);
        return;
    }
    const QString pasteInto = one && sel.first().isDir ? pathOf(sel.first()) : m_path;
    const bool canPaste = !m_clip.paths.isEmpty() && m_view == View::Folder && !blocked();
    if (!sel.isEmpty()) {
        auto* row = new QWidget;
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(8, 4, 8, 4);
        h->setSpacing(6);
        const auto quick = [&](const QString& icon, const QString& tip, std::function<void()> f, bool on, bool changes = true) {
            auto* b = new ToolIcon(icon, tip);
            menus::setAvailable(b, on && (!changes || locked.isEmpty()), changes ? locked : QString());
            connect(b, &QToolButton::clicked, &m, [&m, f, this] {
                m.close();
                QTimer::singleShot(0, this, f);
            });
            h->addWidget(b);
        };
        quick(QStringLiteral("cut"), QStringLiteral("Cut (Ctrl+X)"), [this] { copySelection(true); }, !blocked());
        quick(QStringLiteral("copy"), QStringLiteral("Copy (Ctrl+C)"), [this] { copySelection(false); }, !blocked(), false);
        quick(QStringLiteral("paste"), one && sel.first().isDir ? QStringLiteral("Paste Into This Folder") : QStringLiteral("Paste (Ctrl+V)"), [this, pasteInto] { paste(pasteInto); }, canPaste);
        quick(QStringLiteral("rename"), sel.size() > 1 ? QStringLiteral("Rename %1 Items (F2)").arg(sel.size()) : QStringLiteral("Rename (F2)"), [this] { renameSelection(); }, !blocked());
        quick(QStringLiteral("download"), QStringLiteral("Download"), [this] { downloadSelected(); }, !blocked(), false);
        quick(QStringLiteral("trash"), QStringLiteral("Move to the Trash (Delete)"), [this] { trashSelection(); }, !blocked());
        auto* wa = new QWidgetAction(&m);
        wa->setDefaultWidget(row);
        m.addAction(wa);
        m.addSeparator();
        if (one) {
            const QString p = pathOf(sel.first());
            if (sel.first().isDir) {
                add(&m, QStringLiteral("folder"), QStringLiteral("Open"), [this, p] { openFolder(p); }, true, {}, QKeySequence(Qt::Key_Return));
                add(&m, QStringLiteral("tab"), QStringLiteral("Open in New Tab"), [this, p] { newTab(p, true); }, true, {}, QKeySequence(Qt::CTRL | Qt::Key_Return));
            } else if (core::files::isPicture(sel.first().name) || core::files::isText(sel.first().name)) {
                add(&m, QStringLiteral("eye"), QStringLiteral("Open"), [this] { openChosen(false); }, true, {}, QKeySequence(Qt::Key_Return));
            } else if (isPlayed(sel.first())) {
                add(&m, QStringLiteral("play"), QStringLiteral("Play"), [this] { openChosen(false); }, true, {}, QKeySequence(Qt::Key_Return));
                add(&m, QStringLiteral("video"), QStringLiteral("Media Info…"), [this] { showMediaInfo(); }, true, {}, QKeySequence(Qt::CTRL | Qt::Key_I));
            }
            if (m_view == View::Search)
                add(&m, QStringLiteral("folder"), QStringLiteral("Open Containing Folder"), [this, p] {
                    m_selectAfter = {baseName(p)};
                    openFolder(core::parentRemote(p));
                });
        }
        change(&m, QStringLiteral("duplicate"), QStringLiteral("Duplicate"), [this] { duplicateSelection(); }, true, {}, QKeySequence(Qt::CTRL | Qt::Key_D));
        PopMenu* zip = m.sub(QStringLiteral("Compress"), QStringLiteral("archive"));
        change(zip, QStringLiteral("archive"), QStringLiteral("To a .zip File"), [this] { compressSelection(core::remote::ArchiveKind::Zip); });
        change(zip, QStringLiteral("archive"), QStringLiteral("To a .tar.gz File"), [this] { compressSelection(core::remote::ArchiveKind::TarGz); });
        menus::setAvailable(zip->menuAction(), locked.isEmpty(), locked);
        bool archives = false;
        for (const RemoteEntry& e : sel) archives = archives || (!e.isDir && core::remote::isArchive(e.name));
        if (archives) {
            change(&m, QStringLiteral("extract"), QStringLiteral("Extract Here"), [this] { extractSelection(false); });
            change(&m, QStringLiteral("extract"), QStringLiteral("Extract to a Folder"), [this] { extractSelection(true); });
        }
    } else {
        change(&m, QStringLiteral("folder"), QStringLiteral("New Folder…"), [this] { newFolder(); }, m_view == View::Folder, QStringLiteral("Open a folder first."), QKeySequence(QStringLiteral("Ctrl+Shift+N")));
        change(&m, QStringLiteral("text"), QStringLiteral("New Text File…"), [this] { newTextFile(); }, m_view == View::Folder, QStringLiteral("Open a folder first."));
        change(&m, QStringLiteral("upload"), QStringLiteral("Upload Files Here…"), [this] { uploadFiles(); }, m_view == View::Folder, QStringLiteral("Open a folder first."));
        change(&m, QStringLiteral("paste"), QStringLiteral("Paste"), [this, pasteInto] { paste(pasteInto); }, canPaste,
            m_view != View::Folder ? QStringLiteral("Open a folder to paste into.") : QStringLiteral("Nothing cut or copied yet."), QKeySequence::Paste);
        m.addSeparator();
        viewMenu(m.sub(QStringLiteral("View"), QStringLiteral("grid")));
        sortMenu(m.sub(QStringLiteral("Sort By"), QStringLiteral("sort")));
        add(&m, QStringLiteral("refresh"), QStringLiteral("Refresh"), [this] { showAgain(); }, true, {}, QKeySequence(Qt::Key_F5));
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
            tell(QStringLiteral("Copied the path."), QStringLiteral("ok"));
        }, true, {}, QKeySequence(QStringLiteral("Ctrl+Shift+C")));
    const QString consoleAt = one && sel.first().isDir ? path : m_path;
    add(&m, QStringLiteral("console"), QStringLiteral("Open Console Here"), [this, consoleAt] {
        if (const core::SshProfile* q = currentProfile()) emit openConsole(*q, consoleAt);
    });
    m.addSeparator();
    if (!sel.isEmpty())
        change(&m, QStringLiteral("trash"), QStringLiteral("Delete Permanently…"), [this] { deleteSelectedForever(); }, true, {}, QKeySequence(Qt::SHIFT | Qt::Key_Delete), true);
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
    const bool ready = open && !blocked();
    const QList<RemoteEntry> sel = selectedEntries();
    const bool any = !sel.isEmpty();
    showRightPage();
    refreshServerButtons();
    m_pathBar->setEnabled(ready);
    m_filter->setEnabled(ready && !trash);
    m_places->setEnabled(open);
    m_newBtn->setVisible(!trash);
    m_uploadBtn->setVisible(!trash);
    m_restoreBtn->setMinimumSize(m_newBtn->sizeHint());
    m_emptyTrashBtn->setMinimumSize(m_uploadBtn->sizeHint());
    m_restoreBtn->setVisible(trash);
    m_emptyTrashBtn->setVisible(trash);
    const QString locked = lockedWhy();
    const bool may = ready && locked.isEmpty();
    for (ToolIcon* b : {m_newBtn, m_uploadBtn}) menus::setAvailable(b, may, locked);
    menus::setAvailable(m_plusBtn, may && !trash, locked);
    m_moreBtn->setEnabled(open);
    m_quietMoreBtn->setEnabled(open);
    for (ToolIcon* b : {m_copyBtn, m_downloadBtn}) b->setEnabled(ready && any && !trash);
    for (ToolIcon* b : {m_cutBtn, m_renameBtn, m_trashBtn}) menus::setAvailable(b, may && any && !trash, locked);
    menus::setAvailable(m_pasteBtn, may && !trash && !m_clip.paths.isEmpty() && m_view == View::Folder, locked);
    menus::setAvailable(m_restoreBtn, may && any, locked);
    menus::setAvailable(m_emptyTrashBtn, may && !m_trashItems.isEmpty(), locked);
    m_backBtn->setEnabled(ready && (canGoBack() || m_view != View::Folder || (m_fileView == FileView::Gallery && m_galleryFrom != FileView::Gallery)));
    m_forwardBtn->setEnabled(ready && canGoForward());
    m_upBtn->setEnabled(ready && (m_view != View::Folder || (!m_path.isEmpty() && m_path != QLatin1String("/"))));
    m_refreshBtn->setEnabled(ready);
    m_tabBar->plus()->setEnabled(ready);
    m_sortBtn->setText(m_model->headerData(qMax(0, m_table->horizontalHeader()->sortIndicatorSection()), Qt::Horizontal, Qt::DisplayRole).toString());
    m_sortBtn->setEnabled(open);
    for (ToolIcon* b : std::as_const(m_viewBtns)) b->setEnabled(open);
    m_detailsBtn->setEnabled(open);
    m_preview->setCommands(ready && any && !trash);
    // The quiet look's commands come up with the first item chosen.
    const bool bar = !m_s.filesCommandRow && any && ready && !(m_rename && m_rename->isOpen());
    if (bar) {
        qint64 bytes = 0;
        for (const RemoteEntry& e : sel) bytes += e.isDir ? 0 : e.size;
        m_chosen->setText(QStringLiteral("%1 chosen%2").arg(core::fmt::count(sel.size()), bytes > 0 ? QStringLiteral(", %1").arg(core::fmt::size(bytes)) : QString()));
        for (ToolIcon* b : m_chosen->buttons()) {
            const QString what = b->property("label").toString();
            b->setVisible(trash ? what == QLatin1String("Restore") || what == QLatin1String("Trash") : what != QLatin1String("Restore"));
            menus::setAvailable(b, may || what == QLatin1String("Download") || what == QLatin1String("Copy"), locked);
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
    if (!m_s.filesCommandRow) {   // the jobs beside the bar of what is chosen, or above it when there is no room
        const bool meets = bar && (m_views->width() + m_chosen->width()) / 2 + 24 > m_views->width() - 16 - m_strip->sizeHint().width();
        m_strip->place((m_fileView == FileView::Gallery ? m_gallery->strip()->height() + 10 : 0) + (meets ? m_chosen->height() + 10 : 0));
    }
    m_bar->setVisible(m_s.filesCommandRow);
    if (!open) {
        setEmptyText(QString(), false);
        m_summary->clear();
    }
    fitPanes();
    emit statusChanged();
}

QString ServerPage::statusText() const
{
    if (m_sample) return QStringLiteral("● Connected to Media Server");   // the README picture
    if (m_connecting) return QStringLiteral("● Connecting");
    if (!currentProfile()) return QStringLiteral("● No Server");
    return m_conn->isOpen() ? QStringLiteral("● Connected to %1").arg(m_conn->profile().name) : QStringLiteral("● Not Connected");
}

QString ServerPage::statusTone() const
{
    if (m_connecting) return QStringLiteral("busy");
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

void ServerPage::usualWidths()
{
    const auto give = [](QSplitter* s, const QWidget* side, int px) {        // (it may be at either side)
        const int rest = qMax(100, s->width() - px);
        s->setSizes(s->indexOf(const_cast<QWidget*>(side)) == 0 ? QList<int>{px, rest} : QList<int>{rest, px});
    };
    give(m_split, m_left, 214);
    give(m_inner, m_preview, 312);
    m_s.filesSplit.clear();
    m_s.filesInnerSplit.clear();
}

bool ServerPage::ownLayoutIsUsual() const
{
    const auto far = [](const QWidget* w, int usual) { return w->isVisible() && qAbs(w->width() - usual) > 3; };
    return !far(m_left, 214) && !far(m_preview, 312);
}

std::function<void()> ServerPage::resetOwnLayout()
{
    const QByteArray outer = m_split->saveState(), inner = m_inner->saveState();
    usualWidths();
    return [this, outer, inner] {
        m_split->restoreState(outer);
        m_inner->restoreState(inner);
        m_s.filesSplit = outer;
        m_s.filesInnerSplit = inner;
        emit LayoutWatch::it()->changed();
    };
}

void ServerPage::resetView()
{
    m_table->resetColumns();   // widths, order and sort as at the start; Name fills the list again
    m_sides->reset();
    usualWidths();
    fitMediaColumns();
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
    m_previewPath.clear();   // the details have sizes in them too
    if (!selectedEntries().isEmpty()) schedulePreview();
}

void ServerPage::focusSearch()
{
    m_filter->setFocus();
    m_filter->selectAll();
}

void ServerPage::selectAll() { currentView()->selectAll(); }

std::optional<Page::Unfinished> ServerPage::unfinished()
{
    if (!m_jobs->busy()) return std::nullopt;
    return Unfinished{jobsQuestion(), jobsLeft()};
}

void ServerPage::stopForQuit() { m_jobs->stopAll(); }

void ServerPage::saveState()
{
    m_table->keepState();
    m_s.filesSplit = m_split->saveState();
    m_s.filesInnerSplit = m_inner->saveState();
}

// Its own in the kept list too, where those of the last days are.
QString ServerPage::jobId(int id)
{
    static const QString start = QString::number(QDateTime::currentSecsSinceEpoch(), 36);
    return QStringLiteral("files/%1-%2").arg(start).arg(id);
}

// Those that take a moment only (a new name, the Trash, a small copy) aren't worth a line there.
void ServerPage::reportJobs()
{
    QList<Jobs::Job> l;
    const QString server = m_conn->profile().name;
    for (const FileJobs::Job& f : m_jobs->jobs()) {
        if (f.quick) continue;
        Jobs::Job j;
        j.id = jobId(f.id);
        j.page = key();
        j.icon = f.icon;
        j.title = f.what;
        j.server = f.onPc || f.place.isEmpty() ? QString() : server;
        j.place = f.place;
        if (f.running) {
            j.detail = QStringLiteral("On %1").arg(server);
            if (f.stopping) j.detail = QStringLiteral("Stopping…");
            else if (f.speed > 0) {
                j.detail += QStringLiteral(", ") + core::fmt::speed(f.speed);
                j.left = qint64(double(f.total - f.done) / f.speed);
            }
            j.share = f.share();
        } else {
            j.state = Jobs::State::Waiting;
            j.detail = QStringLiteral("Starts when the job before it is done");
        }
        if (!f.stopping) j.stop = [this, id = f.id] { m_jobs->stop(id); };
        l << j;
    }
    Jobs::it()->all(this, QStringLiteral("files/"), l);
}

void ServerPage::problem(const QString& text)
{
    m_jobs->wentWrong(text);
    fail(text);
}

void ServerPage::log(const QString& text, bool detailed)
{
    if (detailed && !m_s.detailedLog) return;
    m_log->add(text, takeTone());
}

void ServerPage::saveSettingsSoon() { m_saveTimer.start(); }
