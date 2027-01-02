#include "MainWindow.h"

#include "KeysEdit.h"
#include "AppData.h"
#include "Asks.h"
#include "Bubble.h"
#include "Cards.h"
#include "FileDialogs.h"
#include "FileIcons.h"
#include "FilesChrome.h"
#include "GoBox.h"
#include "GoWindow.h"
#include "GuidePage.h"
#include "IconButton.h"
#include "Jobs.h"
#include "JobsView.h"
#include "CardSnap.h"
#include "LayoutWatch.h"
#include "MenuHelp.h"
#include "Page.h"
#include "PlayerCards.h"
#include "PanelEdge.h"
#include "SchedulerName.h"
#include "ServerPage.h"
#include "SettingsDialog.h"
#include "Shortcuts.h"
#include "StagingPage.h"
#include "Themes.h"
#include "Tray.h"
#include "YouTubePage.h"
#include "core/Format.h"
#include "core/MakeRoom.h"

#include <QAbstractItemView>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDesktopServices>
#include <QDialog>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QSlider>
#include <QStackedWidget>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QSvgRenderer>
#include <QTextDocument>
#include <QTextEdit>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QVariantAnimation>
#include <QWidgetAction>

#include <algorithm>
#include <functional>
#include <memory>
#include <utility>

namespace {

enum SidebarRole { KeyRole = Qt::UserRole + 1, GroupRole, BadgeRole };

#ifdef Q_OS_LINUX
constexpr int kNearLeast = 200;
#endif
constexpr int kSidebarLeast = 158;   // its edge dragged: at least (the page names, a count and the scroll bar still fit) ...
constexpr int kSidebarMost = 360;    // ... and at most

const QString kLockCardsTip = QStringLiteral("Every card stays where it is while this is on: none can be dragged. A card's "
                                             "padlock locks that card alone.");

// Holds the sidebar and slides it: made narrower than the sidebar, it shows the sidebar's right part, so the sidebar
// moves out to the left instead of being squeezed.
class SidebarHolder : public QWidget {
public:
    using QWidget::QWidget;
    QWidget* inner = nullptr;
    int full = 0;   // the sidebar's own width
    void place()
    {
        if (inner) inner->setGeometry(width() - full, 0, full, height());
    }

protected:
    void resizeEvent(QResizeEvent* e) override
    {
        QWidget::resizeEvent(e);
        place();
    }
};

// The sidebar: small uppercase group titles, and the pages with a sign, their name and a count at the right. Pages
// still to come are shown muted (disabled, with a tooltip saying so).
class SidebarDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        const QFontMetrics fm(o.font);
        return QSize(180, i.data(GroupRole).toBool() ? fm.height() + 18 : fm.height() + 16);
    }
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        // The theme itself, not the option's palette: that one stays the app's while the pointer previews another theme.
        const QPalette pal = themes::now() ? themes::palette(*themes::now()) : o.palette;
        const QRect r = o.rect.adjusted(6, 1, -6, -1);
        if (i.data(GroupRole).toBool()) {
            QFont f = o.font;
            f.setPointSizeF(o.font.pointSizeF() * 0.82);
            f.setBold(true);
            f.setLetterSpacing(QFont::AbsoluteSpacing, 0.6);
            p->setFont(f);
            p->setPen(pal.color(QPalette::PlaceholderText));
            p->drawText(r.adjusted(8, 6, 0, 0), Qt::AlignLeft | Qt::AlignBottom, i.data(Qt::DisplayRole).toString());
            p->restore();
            return;
        }
        const bool enabled = i.flags() & Qt::ItemIsEnabled;
        const bool selected = o.state & QStyle::State_Selected;
        if (selected) {
            p->setPen(Qt::NoPen);
            p->setBrush(pal.color(QPalette::Highlight));
            p->drawRoundedRect(r, 6, 6);
            if ((o.state & QStyle::State_HasFocus) && o.widget && o.widget->property("keys").toBool()) {   // reached with the Tab key
                p->setPen(QPen(pal.color(QPalette::HighlightedText), 1.4));
                p->setBrush(Qt::NoBrush);
                p->drawRoundedRect(QRectF(r).adjusted(3, 3, -3, -3), 4, 4);
            }
        } else if (enabled && (o.state & QStyle::State_MouseOver)) {
            QColor c = pal.color(QPalette::Highlight);
            c.setAlphaF(0.22);
            p->setPen(Qt::NoPen);
            p->setBrush(c);
            p->drawRoundedRect(r, 6, 6);
        }
        QColor text = selected ? pal.color(QPalette::HighlightedText) : pal.color(QPalette::Text);
        if (!enabled) text = pal.color(QPalette::PlaceholderText);
        p->setPen(text);
        p->setFont(o.font);
        const QFontMetrics fm(o.font);
        // A narrow sidebar takes its rows' gaps in first, so that "Media Inspection" is still whole beside its count.
        const int give = qBound(0, 160 - r.width(), 8), nameAt = 38 - give;
        icons::paint(p, i.data(KeyRole).toString(), QRectF(r.left() + 13 - give * 5 / 8, r.center().y() - 7.5, 16, 16), text);
        const QString badge = i.data(BadgeRole).toString();
        QFont bf = o.font;
        bf.setBold(true);
        const QFontMetrics bfm(bf);
        const int bw = badge.isEmpty() ? 0 : bfm.horizontalAdvance(badge) + 14 - give / 2;
        const int room = r.width() - nameAt - (bw ? bw + 11 : 8);   // (the count keeps its distance to the name)
        p->drawText(QRect(r.left() + nameAt, r.top(), room, r.height()), Qt::AlignVCenter | Qt::AlignLeft,
                    fm.elidedText(i.data(Qt::DisplayRole).toString(), Qt::ElideRight, room));
        if (!badge.isEmpty()) {
            QRect b(0, 0, bw, bfm.height() + 2);
            b.moveCenter(QPoint(r.right() - 6 - bw / 2, r.center().y()));
            QColor bg = selected ? pal.color(QPalette::HighlightedText) : pal.color(QPalette::Highlight);
            if (!selected) bg.setAlphaF(0.22);
            p->setPen(Qt::NoPen);
            p->setBrush(bg);
            p->drawRoundedRect(b, b.height() / 2.0, b.height() / 2.0);
            p->setFont(bf);
            p->setPen(selected ? pal.color(QPalette::Highlight) : text);
            p->drawText(b, Qt::AlignCenter, badge);
        }
        p->restore();
    }
};

// Shortcuts of a page's menu work only while that page is shown: the keys are put away and back.
void setShortcutsActive(QMenu* menu, bool active)
{
    for (QAction* a : menu->actions()) {
        if (a->menu()) {
            setShortcutsActive(a->menu(), active);
            continue;
        }
        if (!a->isSeparator()) Shortcuts::setActive(a, active);
    }
}

QString plainTitle(const QMenu* m) { return QString(m->title()).remove(QLatin1Char('&')); }

// Why Find has nowhere to go on a page; empty: it has.
QString whyNoFind(const Page* page)
{
    if (!page) return {};
    page = page->partSeen();
    if (page->key() == QLatin1String("guide") || page->key() == QLatin1String("vpn")) return {};   // they open the place with their search
    if (page->key() == QLatin1String("space") && page->findChild<QWidget*>(QStringLiteral("spaceWork"))->isVisible()) return {};
    for (const QLineEdit* f : page->findChildren<QLineEdit*>())
        if (f->placeholderText().startsWith(QLatin1String("Search")) && f->isVisible() && f->isEnabled()) return {};
    return QStringLiteral("There is nothing to search here.");
}

// What Edit > Undo takes back now: what was typed where the cursor is, the page's own last step, or what its bubble offers.
struct Undoing {
    QString text = QStringLiteral("&Undo"), keys, whyNot;
    std::function<void()> run;
};
Undoing whatToUndo(Page* page)
{
    if (page) page = page->partSeen();
    const QString ctrlZ = QKeySequence(QKeySequence::Undo).toString(QKeySequence::NativeText), typing = QStringLiteral("&Undo Typing");
    QWidget* at = QApplication::focusWidget();
    if (auto* box = qobject_cast<QComboBox*>(at); box && box->lineEdit()) at = box->lineEdit();
    if (auto* l = qobject_cast<QLineEdit*>(at); l && l->isUndoAvailable() && !l->isReadOnly()) return {typing, ctrlZ, {}, [l = QPointer(l)] { if (l) l->undo(); }};
    if (auto* t = qobject_cast<QPlainTextEdit*>(at); t && t->document()->isUndoAvailable() && !t->isReadOnly()) return {typing, ctrlZ, {}, [t = QPointer(t)] { if (t) t->undo(); }};
    if (auto* t = qobject_cast<QTextEdit*>(at); t && t->document()->isUndoAvailable() && !t->isReadOnly()) return {typing, ctrlZ, {}, [t = QPointer(t)] { if (t) t->undo(); }};
    Undoing u;
    if (QMenu* m = page ? page->toolsMenu() : nullptr)
        for (QAction* a : m->actions()) {
            if (!a->property("undo").toBool()) continue;
            emit m->aboutToShow();                            // (it says what it would do, and why it can't, when its own menu opens)
            u = {a->text(), a->shortcut().toString(QKeySequence::NativeText), a->isEnabled() ? QString() : a->toolTip(), [a = QPointer(a)] { if (a) a->trigger(); }};
            emit m->aboutToHide();
            if (u.whyNot.isEmpty()) return u;
        }
    if (Bubble* b = page ? Bubble::of(page) : nullptr; b && b->isVisible() && b->link()->isVisible() && b->link()->text() == QLatin1String("Undo"))
        return {QStringLiteral("&Undo"), ctrlZ, {}, [b = QPointer(b)] { if (b) b->link()->click(); }};
    if (u.whyNot.isEmpty()) u.whyNot = QStringLiteral("There is nothing to undo on this page.");
    return u;
}

// The same for Select All in the List: the pages whose lists take several rows at once.
QString whyNoSelectAll(const Page* page)
{
    if (page) page = page->partSeen();
    static const QStringList with{QStringLiteral("youtube"), QStringLiteral("torrents"), QStringLiteral("staging"), QStringLiteral("transfer"), QStringLiteral("server"), QStringLiteral("librarycheck"), QStringLiteral("room"), QStringLiteral("backup")};
    const bool files = page && page->key() == QLatin1String("space") && page->findChild<QWidget*>(QStringLiteral("spaceFiles"))->isVisible();   // its ticks
    if (!page || !(with.contains(page->key()) || files)) return QStringLiteral("There is no list here to choose several things in.");
    for (const QAbstractItemView* v : page->findChildren<QAbstractItemView*>())
        if (v->isVisible() && v->isEnabled() && v->selectionMode() == QAbstractItemView::ExtendedSelection && v->model() && v->model()->rowCount(v->rootIndex()) > 0) return {};
    return QStringLiteral("The list is empty.");
}

// The pages that write down what they do.
bool hasLog(const Page* page)
{
    static const QStringList with{QStringLiteral("youtube"), QStringLiteral("torrents"), QStringLiteral("staging"),
                                  QStringLiteral("transfer"), QStringLiteral("server"), QStringLiteral("network")};
    return page && with.contains(page->key());
}

struct Planned {
    const char* group;
    const char* key;
    const char* title;
};

const Planned kPages[] = {   // the icon of each has its key's name (FileIcons.cpp)
    {"SOURCES", "youtube", "YouTube"},    {"SOURCES", "torrents", "Torrents"}, {"LIBRARY", "staging", "Staging"},
    {"LIBRARY", "transfer", "Transfer"},  {"LIBRARY", "server", "Files"},
    {"TOOLS", "librarycheck", "Media Inspection"}, {"TOOLS", "space", "Storage Analyzer"}, {"TOOLS", "scheduler", kSchedulerTitle},
    {"TOOLS", "backup", "Server Config Backup"},
    {"SYSTEM", "overview", "Overview"},   {"SYSTEM", "console", "Console"},    {"SYSTEM", "network", "Network"},
    {"SYSTEM", "vpn", "VPN"},             {"SYSTEM", "tailscale", "Tailscale"}, {"SYSTEM", "docker", "Docker"},
    {"SYSTEM", "jellyfin", "Jellyfin"},   {"SYSTEM", "guide", "Guide"},
};

// The app's icon at `px` device pixels. It's drawn twice: up to 24 px without the whiskers and teeth.
QPixmap iconPixmap(int px)
{
    QPixmap pm(px, px);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    QSvgRenderer(px <= 24 ? QStringLiteral(":/icon_small.svg") : QStringLiteral(":/icon.svg")).render(&p);
    return pm;
}

}  // namespace

MainWindow::MainWindow(Settings& s, YouTubePage* youtube, StagingPage* staging, const QList<Page*>& more, QWidget* parent)
    : QMainWindow(parent), m_s(s), m_youtube(youtube), m_staging(staging)
{
    for (Qt::UIEffect e : {Qt::UI_AnimateMenu, Qt::UI_FadeMenu, Qt::UI_AnimateCombo, Qt::UI_AnimateTooltip, Qt::UI_FadeTooltip})
        m_effectsDefault.insert(int(e), QApplication::isEffectEnabled(e));
    setWindowTitle(QStringLiteral(APP_NAME));
    QIcon icon;
    for (int px : {16, 20, 24, 32, 40, 48, 64, 128, 256}) icon.addPixmap(iconPixmap(px));
    setWindowIcon(icon);
    core::fmt::setUnits(m_s.dataUnit, m_s.speedUnit);   // View > Units, on every page
    m_shortcuts = new Shortcuts(m_s, this);
    connect(m_shortcuts, &Shortcuts::changed, this, &MainWindow::saveSettingsSoon);
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(400);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] { m_s.save(appdata::settingsFile()); });
    m_fitSidebarSoon.setSingleShot(true);
    m_fitSidebarSoon.setInterval(0);
    connect(&m_fitSidebarSoon, &QTimer::timeout, this, &MainWindow::fitSidebar);
    m_themePreviewTimer.setSingleShot(true);
    m_themePreviewTimer.setInterval(90);
    connect(&m_themePreviewTimer, &QTimer::timeout, this, [this] {
        if (!m_themePreviewing.isEmpty()) showThemePreview(themes::forChoice(m_themePreviewing));
    });

    auto* central = new QWidget;
    central->setObjectName(QStringLiteral("root"));
    auto* v = new QVBoxLayout(central);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    v->addWidget(buildHeader());
    auto* body = new QWidget;
    auto* h = new QHBoxLayout(body);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(0);
    h->addWidget(buildSidebar());
    m_stack = new QStackedWidget;
    h->addWidget(m_stack, 1);
    // The sidebar's edge: dragged, the sidebar gets wider or narrower and the page follows at once (kept between
    // runs); double-click, its usual width. As the left column's edge on every page (Cards), and Biblioglot's panels.
    m_sidebarEdge = new PanelEdge(m_sidebarHolder, 6, 3, "sidebarEdge");
    m_sidebarEdge->moving = [this](int px) { setSidebarWidth(px, false); };
    m_sidebarEdge->done = [this](int px) { setSidebarWidth(px, true); };
    m_sidebarEdge->reset = [this] { setSidebarWidth(usualSidebarWidth(), true); };
    // ... and its corner, as a card has one.
    auto* corner = new CardCorner(m_sidebarHolder);
    corner->setWays(Qt::Horizontal);
    corner->setWhat(QStringLiteral("sidebar"));
    const auto from = std::make_shared<QPoint>();            // the pointer, and the width then
    corner->pressed = [this, from](const QPoint& at) { *from = QPoint(at.x(), m_sidebarHolder->width()); };
    corner->moving = [this, from](const QPoint& at, bool) { setSidebarWidth(from->y() + at.x() - from->x(), false); };
    corner->done = [this, from](bool back) { setSidebarWidth(back ? from->y() : m_sidebarHolder->width(), true); };
    corner->reset = m_sidebarEdge->reset;
    corner->follow([] { return true; });
    v->addWidget(body, 1);
    setCentralWidget(central);
    m_jobsView = new JobsView(central, m_jobsBtn);
    connect(m_jobsBtn, &QAbstractButton::clicked, this, [this] { m_jobsView->isOpen() ? m_jobsView->shut() : m_jobsView->open(false); });
    connect(m_jobsView, &JobsView::settingsWanted, this, [this] { m_youtube->openSettings(SettingsDialog::NotificationsPage); });
    m_player = new Player(m_s, this);
    setProperty("playerRoot", QVariant::fromValue<QWidget*>(central));   // in whose corner a film goes on
    connect(m_player, &Player::backWanted, this, &MainWindow::showFilm);
    connect(m_player, &Player::settingsChanged, this, &MainWindow::saveSettingsSoon);
    connect(m_player, &Player::filmChanged, this, [this] {
        if (!m_player->film() && m_film && m_stack->currentWidget() == m_film) pageChanged();   // closed: back to the list
    });

    new fixes::Labels(this);
    fixes::setOpener(this, [this](const fixes::Place& p) { goTo(p); });

    QList<Page*> all = {m_youtube, m_staging};
    all << more;
    for (int i = 0; i < m_sidebar->count(); ++i) {
        QListWidgetItem* it = m_sidebar->item(i);
        const QString key = it->data(KeyRole).toString();
        for (Page* p : std::as_const(all))
            if (p && p->key() == key) addPage(p, it);
    }
    m_youtube->setShortcuts(m_shortcuts);   // its Settings window has the Keyboard Shortcuts page
    buildMenus();
    setSidebarShown(!m_s.sidebarHidden, false);
    connect(m_shortcuts, &Shortcuts::changed, this, &MainWindow::updateSidebarButton);
    for (Page* p : std::as_const(m_pages)) p->unitsChanged();   // they were made before the units were set
    connect(m_sidebar, &QListWidget::currentRowChanged, this, [this] { pageChanged(); });
    showPage(m_s.page);
    if (!m_sidebar->currentItem() && !m_pages.isEmpty()) showPage(m_pages.first()->key());   // (its page is one of another version)

    applyTheme();
    if (m_s.alwaysOnTop) setWindowFlag(Qt::WindowStaysOnTopHint, true);
    fitLeast();
    if (!m_s.geometry.isEmpty()) {
        restoreGeometry(m_s.geometry);
    } else {
        setGeometry(firstGeometry(QGuiApplication::primaryScreen() ? QGuiApplication::primaryScreen()->availableGeometry() : QRect(0, 0, 1600, 900)));
    }
    qApp->installEventFilter(this);   // every window the app opens follows Window Opacity
    applyOpacity();
    m_notKept->setVisible(appdata::isTemporary());
    updateHeader();
    buildTray();
    if (appdata::isTemporary()) log(QStringLiteral("App data isn't kept: settings are lost when the app closes."));
}

MainWindow::~MainWindow()
{
    qApp->removeEventFilter(this);
    Tray::it()->setMenu(nullptr);
    Jobs::it()->setSettings(nullptr);                         // (they outlive this window)
    Jobs::it()->setInFront({});
    delete m_player;                                          // before the pages that show it
    for (auto it = m_effectsDefault.cbegin(); it != m_effectsDefault.cend(); ++it)
        QApplication::setEffectEnabled(Qt::UIEffect(it.key()), it.value());
}

QWidget* MainWindow::buildHeader()
{
    auto* header = new QFrame;
    m_header = header;
    header->setObjectName(QStringLiteral("header"));
    auto* h = new QHBoxLayout(header);
    h->setContentsMargins(8, 8, 14, 8);
    h->setSpacing(10);
    // Folds the sidebar away and brings it back, at the window's top left (the user, 2026-12-28: "it should fold the
    // way claude desktop has a fold/collapse button").
    m_sidebarBtn = new IconButton(IconButton::panelOpenPaths());
    connect(m_sidebarBtn, &QToolButton::clicked, this, [this] { setSidebarShown(!sidebarShown(), true); });
    h->addWidget(m_sidebarBtn);
    m_goBtn = new IconButton(icons::paths(QStringLiteral("search")));
    m_goBtn->setAccessibleName(QStringLiteral("Go to Anything"));
    connect(m_goBtn, &QToolButton::clicked, this, [this] { m_go->open(); });
    h->addSpacing(-6);                              // the two belong together
    h->addWidget(m_goBtn);
    auto* icon = new QLabel;
    {
        const qreal dpr = devicePixelRatioF();
        QPixmap pm = iconPixmap(qRound(24 * dpr));
        pm.setDevicePixelRatio(dpr);
        icon->setPixmap(pm);
    }
    h->addWidget(icon);
    auto* title = new QLabel(QStringLiteral(APP_NAME));
    title->setObjectName(QStringLiteral("appTitle"));
    h->addWidget(title);
    m_pageTitle = new QLabel;
    m_pageTitle->setObjectName(QStringLiteral("muted"));
    m_pageTitle->setContentsMargins(0, 4, 0, 0);          // on the line of the larger name beside it
    h->addWidget(m_pageTitle);
    m_notKept = new QToolButton;
    m_notKept->setObjectName(QStringLiteral("link"));
    m_notKept->setText(QStringLiteral("Settings Not Kept"));
    m_notKept->setCursor(Qt::PointingHandCursor);
    m_notKept->setToolTip(QStringLiteral("App data isn't kept: settings and lists are lost when the app closes. Click to "
                                         "choose a folder for them."));
    connect(m_notKept, &QToolButton::clicked, this, &MainWindow::changeDataFolder);
    h->addWidget(m_notKept);
    h->addStretch();
    // Lock Cards in plain sight, not only in the View menu, as in Groundhog (the user, 2026-12-28: "i like the lock
    // cards the way groundhog does it"): one box for every card; each card's own padlock comes back when it's off.
    // Shown on the pages that have cards.
    m_lockBox = new QCheckBox(QStringLiteral("Lock Cards"));
    m_lockBox->setObjectName(QStringLiteral("lockCards"));
    m_lockBox->setToolTip(kLockCardsTip);
    m_lockBox->setChecked(m_s.lockCards);
    connect(m_lockBox, &QCheckBox::toggled, this, [this](bool on) {
        if (m_lockAct) m_lockAct->setChecked(on);   // the menu item does the rest
    });
    m_jobsBtn = new JobsButton;
    h->addWidget(m_jobsBtn);
    m_samplePill = new QLabel(QStringLiteral("● Sample Channels"));
    m_samplePill->setObjectName(QStringLiteral("pill"));
    m_samplePill->setProperty("tone", QStringLiteral("warn"));
    m_samplePill->setToolTip(QStringLiteral("The YouTube page shows made-up channels (--sample). Nothing is downloaded "
                                            "and nothing is written to the library folder."));
    h->addWidget(m_samplePill);
    m_pill = new QLabel;
    m_pill->setObjectName(QStringLiteral("pill"));
    h->addWidget(m_pill);
    h->addSpacing(4);
    // The user, 2026-12-30: "reset layout needs to be in all screens with cards".
    m_resetBtn = new QToolButton;
    m_resetBtn->setObjectName(QStringLiteral("headerButton"));
    m_resetBtn->setText(QStringLiteral("Reset Layout"));
    connect(m_resetBtn, &QToolButton::clicked, this, &MainWindow::resetLayout);
    m_resetSoon.setSingleShot(true);
    m_resetSoon.setInterval(0);
    connect(&m_resetSoon, &QTimer::timeout, this, &MainWindow::showReset);
    connect(LayoutWatch::it(), &LayoutWatch::changed, &m_resetSoon, qOverload<>(&QTimer::start));
    h->addWidget(m_resetBtn);
    h->addSpacing(4);
    h->addWidget(m_lockBox);                        // last: the pill's words change, and the box stays where it is
    return header;
}

QWidget* MainWindow::buildSidebar()
{
    auto* holder = new SidebarHolder;
    m_sidebarHolder = holder;
    m_sidebar = new QListWidget(holder);
    holder->inner = m_sidebar;
    holder->full = sidebarWidth();
    holder->setFixedWidth(holder->full);
    m_sidebar->setObjectName(QStringLiteral("sidebar"));
    m_sidebar->setItemDelegate(new SidebarDelegate(m_sidebar));
    m_sidebar->setMouseTracking(true);
    m_sidebar->setFrameShape(QFrame::NoFrame);
    m_sidebar->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    QString group;
    for (const Planned& p : kPages) {
        if (group != QLatin1String(p.group)) {
            group = QString::fromLatin1(p.group);
            auto* g = new QListWidgetItem(group);
            g->setData(GroupRole, true);
            g->setFlags(Qt::NoItemFlags);
            m_sidebar->addItem(g);
        }
        auto* it = new QListWidgetItem(QString::fromLatin1(p.title));
        it->setData(KeyRole, QString::fromLatin1(p.key));
        it->setFlags(Qt::NoItemFlags);   // enabled once its page exists
        it->setToolTip(QStringLiteral("%1 comes in a later build.").arg(QString::fromLatin1(p.title)));
        m_sidebar->addItem(it);
    }
    // The open page clicked once more: the guide and Media Inspection go back to their first view.
    connect(m_sidebar, &QListWidget::itemClicked, this, [this] {
        if (m_film && m_stack->currentWidget() == m_film) pageChanged();   // from its film to the page itself
        if (auto* p = qobject_cast<Page*>(m_stack->currentWidget())) p->takeKeyboard();
        if (std::exchange(m_sidebarChanged, false)) return;      // this click opened it
        if (auto* g = qobject_cast<GuidePage*>(m_stack->currentWidget())) g->showHome();
        if (auto* p = qobject_cast<Page*>(m_stack->currentWidget())) p->openedAgain();
    });
    return holder;
}

void MainWindow::addPage(Page* page, QListWidgetItem* item)
{
    m_pages << page;
    m_items.insert(page, item);
    m_stack->addWidget(page);
    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    item->setToolTip(QString());
    for (Cards* c : page->findChildren<Cards*>())   // (its own, or one for each of its tabs)
        connect(c, &Cards::needChanged, this, [this] { m_fitSidebarSoon.start(); });   // not in the middle of a page's own layout
    page->setPlayer(m_player);
    connect(page, &Page::settingsWanted, this, [this](int at) { m_youtube->openSettings(at); });
    if (auto* files = qobject_cast<ServerPage*>(page)) {
        files->setWorkAt([this](const QString& server) {
            QStringList l;
            for (const Page* p : std::as_const(m_pages))
                if (p->serversAtWork().contains(server))
                    for (const Page::Doing& d : p->doing())
                        if (!l.contains(d.what)) l << d.what;
            return l;
        });
        m_youtube->setServerWork({[files](QWidget* over) { files->addServerOver(over); },
                                  [files](const QString& name, QWidget* over) { files->editServerAt(name, fixes::At::Nowhere, over); },
                                  [files](const QString& name, QWidget* over) { files->removeServer(name, over); },
                                  [files](const QString& name) { files->chooseServer(name); }});
    }
    connect(page, &Page::badgeChanged, this, &MainWindow::updateBadges);
    connect(page, &Page::statusChanged, this, &MainWindow::updateHeader);
    connect(page, &Page::partOpened, this, [this, page] {
        if (page == m_stack->currentWidget()) pageChanged();
    });
    connect(page, &Page::activityToggled, this, [this, page](bool shown) {
        if (page == m_stack->currentWidget() && m_showLogAct) {
            const QSignalBlocker b(m_showLogAct);
            m_showLogAct->setChecked(shown);
        }
    });
}

void MainWindow::goTo(const fixes::Place& place)
{
    using fixes::At;
    fixes::Place p = place;
    const auto page = [this](const char* key) -> Page* {
        for (Page* x : std::as_const(m_pages))
            if (x->key() == QLatin1String(key)) return x;
        return nullptr;
    };
    const auto on = [&](const char* key) {                           // that page is opened, and shows it
        Page* x = page(key);
        if (!x) return;
        showPage(x->key());
        x->leadTo(p);
    };
    if (fixes::isServers(p.at) || p.at == At::ServerSignIn) {
        p.server = fixes::serverOf(p, m_s.servers, m_s.currentServer);
        if (p.server.isEmpty()) p.at = At::AddServer;
    }
    if (fixes::isServers(p.at) || p.at == At::AddServer) {           // a window of its own, over whatever page is open
        if (Page* x = page("server")) x->leadTo(p);
        return;
    }
    switch (p.at) {
    case At::ServerSignIn: return on("server");
    case At::LibraryFolder: return m_youtube->openSettings(SettingsDialog::FolderPage, QStringLiteral("Folder on This PC"));
    case At::YouTubeSignIn: return m_youtube->openSettings(SettingsDialog::SignInPage, QStringLiteral("Use the Sign-In From"));
    case At::DownloadTools: return m_youtube->openSettings(SettingsDialog::ToolsPage, QStringLiteral("Keep yt-dlp Up to Date"));
    case At::JellyfinKey: return m_youtube->openSettings(SettingsDialog::JellyfinPage, QStringLiteral("API Key"));
    case At::JellyfinSignIn:
    case At::JellyfinAddress: return on("jellyfin");
    case At::AddChannel:
    case At::ChannelFolder: return on("youtube");
    case At::StagingFolder:
    case At::SourceFolder: return on("staging");
    case At::TargetFolder: return on("transfer");
    case At::TorrentSignIn:
    case At::TorrentPort:
    case At::TorrentSaveTo:
    case At::TorrentConnection:
    case At::TorrentFeeds: return on("torrents");
    case At::TransferMethod:
    case At::SyncPair: return on("transfer");
    case At::ProxySignIn:
    case At::DuckDns: return on("network");
    case At::TailscaleKey: return on("tailscale");
    case At::VpnSignIn: return on("vpn");
    case At::BackupFolder:
    case At::BackupPassword: return on("backup");
    default: return;
    }
}

void MainWindow::showPage(const QString& key)
{
    for (Page* p : std::as_const(m_pages))
        if (m_items.contains(p) && (p->key() == key || p->showPart(key))) m_sidebar->setCurrentItem(m_items.value(p));
    if (m_film && m_stack->currentWidget() == m_film) pageChanged();   // (it lies over the page that is chosen already)
}

void MainWindow::showFilm(const QString& key)
{
    showPage(key);
    Page* of = nullptr;
    for (Page* p : std::as_const(m_pages))
        if (p->key() == key) of = p;
    if (!of || !m_player->film()) return;
    if (key == QLatin1String("jellyfin")) return of->showFilm();
    if (!m_film) {
        m_film = new FilmPage(m_s, *m_player);
        m_stack->addWidget(m_film);
        m_pages << m_film;
        connect(m_film, &FilmPage::backWanted, this, [this] { pageChanged(); });
        connect(m_film, &FilmPage::settingsChanged, this, &MainWindow::saveSettingsSoon);
        m_film->setCardsLocked(m_s.lockCards);
    }
    m_film->setFrom(of);
    m_stack->setCurrentWidget(m_film);
    for (Page* p : std::as_const(m_pages))
        if (QMenu* m = p->toolsMenu()) setShortcutsActive(m, false);   // (Delete isn't for a list that can't be seen)
    m_lockBox->show();
    updateHeader();
    m_film->takeKeyboard();
}

QString MainWindow::currentPage() const
{
    auto* p = qobject_cast<Page*>(m_stack->currentWidget());
    return p ? p->key() : QString();
}

void MainWindow::pageChanged()
{
    QListWidgetItem* it = m_sidebar->currentItem();
    Page* page = nullptr;
    for (auto i = m_items.cbegin(); i != m_items.cend(); ++i)
        if (i.value() == it) page = i.key();
    if (!page) return;
    m_sidebarChanged = m_sidebar->underMouse() && (QApplication::mouseButtons() & Qt::LeftButton);
    m_stack->setCurrentWidget(page);
    m_s.page = page->key();
    for (Page* p : std::as_const(m_pages))
        if (QMenu* m = p->toolsMenu()) setShortcutsActive(m, p == page);
    for (Page* part : page->parts())
        if (QMenu* m = part->toolsMenu()) setShortcutsActive(m, part == page->partSeen());
    if (m_showLogAct) {
        const QSignalBlocker b(m_showLogAct);
        m_showLogAct->setChecked(hasLog(page) && page->activityShown());
    }
    if (m_goActions.contains(page->key())) m_goActions.value(page->key())->setChecked(true);
    m_lockBox->setVisible(page->hasCards());
    updateHeader();
    saveSettingsSoon();
}

void MainWindow::updateHeader()
{
    auto* page = qobject_cast<Page*>(m_stack->currentWidget());
    if (!page) return;
    m_pageTitle->setText(QStringLiteral("›  ") + page->title());
    m_resetSoon.start();
    m_samplePill->setVisible(page == m_youtube && m_youtube->isSample());
    m_pill->setText(page->statusText());
    if (m_pill->property("tone").toString() != page->statusTone()) {
        m_pill->setProperty("tone", page->statusTone());
        m_pill->style()->unpolish(m_pill);
        m_pill->style()->polish(m_pill);
    }
    updateBadges();
}

void MainWindow::updateBadges()
{
    for (auto i = m_items.cbegin(); i != m_items.cend(); ++i) i.value()->setData(BadgeRole, i.key()->badge());
    m_sidebar->viewport()->update();
}

void MainWindow::buildMenus()
{
    QMenuBar* mb = menuBar();

    QMenu* file = mb->addMenu(QStringLiteral("&File"));
    file->addAction(QStringLiteral("Change App &Data Folder…"), this, &MainWindow::changeDataFolder);
    file->addSeparator();
    QAction* quit = file->addAction(QStringLiteral("&Quit"), this, &MainWindow::quit);
    quit->setShortcut(QKeySequence(QStringLiteral("Ctrl+Q")));

    QMenu* edit = mb->addMenu(QStringLiteral("&Edit"));
    // (Its keys are the page's, or the text field's: shown here, not taken.)
    auto undoes = std::make_shared<std::function<void()>>();
    QAction* undo = edit->addAction(QStringLiteral("&Undo"), this, [undoes] { if (*undoes) (*undoes)(); });
    edit->addSeparator();
    QAction* find = edit->addAction(QStringLiteral("&Find"), this, [this] {
        if (auto* p = qobject_cast<Page*>(m_stack->currentWidget())) p->focusSearch();
    });
    find->setShortcut(QKeySequence::Find);
    QAction* all = edit->addAction(QStringLiteral("Select &All in the List"), this, [this] {
        if (auto* p = qobject_cast<Page*>(m_stack->currentWidget())) p->selectAll();
    });
    // What does nothing on the page shown is greyed out and says why.
    connect(edit, &QMenu::aboutToShow, this, [this, undo, undoes, find, all] {
        auto* p = qobject_cast<Page*>(m_stack->currentWidget());
        const Undoing u = whatToUndo(p);
        *undoes = u.run;
        undo->setText(u.keys.isEmpty() ? u.text : u.text + QLatin1Char('\t') + u.keys);
        menus::setAvailable(undo, u.whyNot.isEmpty(), u.whyNot);
        const QString noFind = whyNoFind(p), noAll = whyNoSelectAll(p);
        menus::setAvailable(find, noFind.isEmpty(), noFind);
        menus::setAvailable(all, noAll.isEmpty(), noAll);
    });
    menus::releaseOnHide(edit);

    // View
    m_viewMenu = mb->addMenu(QStringLiteral("&View"));
    QMenu* theme = m_viewMenu->addMenu(QStringLiteral("&Theme"));
    m_themeGroup = new QActionGroup(this);
    m_themeGroup->setExclusive(true);
    for (const QString& g : themes::groups()) {
        QMenu* sub = theme->addMenu(g);
        QList<const themes::Theme*> list;
        for (const themes::Theme& t : themes::all())
            if (t.group == g) list << &t;
        std::sort(list.begin(), list.end(), [](auto* a, auto* b) { return a->name.compare(b->name, Qt::CaseInsensitive) < 0; });
        for (auto* t : list) addThemeAction(sub, t->name, t->key);
    }
    addThemeAction(theme, QStringLiteral("Match Operating System"), QStringLiteral("system"));
    connect(m_viewMenu, &QMenu::aboutToHide, this, [this] { endThemePreview(); });
    connect(theme, &QMenu::aboutToHide, this, [this] { endThemePreview(); });
    connect(theme, &QMenu::hovered, this, [this](QAction* a) {
        const bool isTheme = !a->menu() && m_themeGroup->actions().contains(a);
        if (!isTheme && !m_themePreviewing.isEmpty() && m_themePreviewing != m_s.theme) previewTheme(m_s.theme);
    });
    QMenu* opacity = m_viewMenu->addMenu(QStringLiteral("Window &Opacity"));
    auto* box = new QWidget;
    auto* oh = new QHBoxLayout(box);
    oh->setContentsMargins(12, 6, 12, 6);
    oh->addWidget(new QLabel(QStringLiteral("Opacity")));
    m_opacitySlider = new QSlider(Qt::Horizontal);
    m_opacitySlider->setRange(30, 100);
    m_opacitySlider->setValue(m_s.windowOpacity);
    m_opacitySlider->setMinimumWidth(160);
    oh->addWidget(m_opacitySlider);
    m_opacityValue = new QLabel(core::fmt::percent(m_s.windowOpacity));
    m_opacityValue->setMinimumWidth(42);
    oh->addWidget(m_opacityValue);
    auto* wa = new QWidgetAction(opacity);
    wa->setDefaultWidget(box);
    opacity->addAction(wa);
    connect(m_opacitySlider, &QSlider::valueChanged, this, [this](int v) {
        m_s.windowOpacity = v;
        m_opacityValue->setText(core::fmt::percent(v));
        applyOpacity();
        saveSettingsSoon();
    });
    m_viewMenu->addSeparator();
    buildUnitsMenu(m_viewMenu);
    m_youtube->addViewItems(m_viewMenu);   // Video Thumbnails on Hover
    m_viewMenu->addSeparator();
    m_showLogAct = m_viewMenu->addAction(QStringLiteral("Show &Activity Log"));
    m_showLogAct->setCheckable(true);
    m_showLogAct->setToolTip(QStringLiteral("The Activity card of the page shown."));
    connect(m_showLogAct, &QAction::toggled, this, [this](bool on) {
        if (auto* p = qobject_cast<Page*>(m_stack->currentWidget())) p->setActivityShown(on);
    });
    connect(m_viewMenu, &QMenu::aboutToShow, this, [this] {
        menus::setAvailable(m_showLogAct, hasLog(qobject_cast<Page*>(m_stack->currentWidget())), QStringLiteral("This page has no activity log."),
                            QStringLiteral("The Activity card of the page shown."));
    });
    menus::releaseOnHide(m_viewMenu);
    m_detailedAct = m_viewMenu->addAction(QStringLiteral("&Detailed Activity Log"));
    m_detailedAct->setCheckable(true);
    m_detailedAct->setChecked(m_s.detailedLog);
    connect(m_detailedAct, &QAction::toggled, this, [this](bool on) { m_s.detailedLog = on; saveSettingsSoon(); });
    m_topAct = m_viewMenu->addAction(QStringLiteral("Always on &Top"));
    m_topAct->setCheckable(true);
    m_topAct->setChecked(m_s.alwaysOnTop);
    connect(m_topAct, &QAction::toggled, this, [this](bool on) {
        m_s.alwaysOnTop = on;
        setWindowFlag(Qt::WindowStaysOnTopHint, on);
        show();
        applyOpacity();
        saveSettingsSoon();
    });
    m_jobsAct = m_viewMenu->addAction(QStringLiteral("&Jobs"));
    m_jobsAct->setCheckable(true);
    m_jobsAct->setShortcut(QKeySequence(QStringLiteral("Ctrl+J")));
    m_jobsAct->setToolTip(QStringLiteral("Everything that runs, waits, failed and is done, of all pages."));
    connect(m_jobsAct, &QAction::triggered, this, [this](bool on) { on ? m_jobsView->open(true) : m_jobsView->shut(); });
    connect(m_jobsView, &JobsView::shown, m_jobsAct, &QAction::setChecked);
    const auto jobsKeys = [this] { m_jobsBtn->setKeys(m_jobsAct->shortcut().toString(QKeySequence::NativeText)); };
    jobsKeys();
    connect(m_jobsAct, &QAction::changed, this, jobsKeys);
    m_sidebarAct = m_viewMenu->addAction(QStringLiteral("Show &Sidebar"));
    m_sidebarAct->setCheckable(true);
    m_sidebarAct->setShortcut(QKeySequence(QStringLiteral("Ctrl+B")));
    m_sidebarAct->setToolTip(QStringLiteral("The list of pages at the left. Folded away, the Go menu and its keys still change the page."));
    connect(m_sidebarAct, &QAction::triggered, this, [this](bool on) { setSidebarShown(on, true); });
    m_lockAct = m_viewMenu->addAction(QStringLiteral("&Lock Cards"));
    m_lockAct->setCheckable(true);
    m_lockAct->setChecked(m_s.lockCards);
    m_lockAct->setToolTip(kLockCardsTip);
    connect(m_lockAct, &QAction::toggled, this, [this](bool on) {
        m_s.lockCards = on;
        if (m_lockBox) m_lockBox->setChecked(on);   // the box in the header shows the same
        for (Page* p : std::as_const(m_pages)) p->setCardsLocked(on);
        showReset();
        saveSettingsSoon();
    });
    m_snapAct = cardsnap::addTo(m_viewMenu, m_s);
    connect(LayoutWatch::it(), &LayoutWatch::snapping, this, [this](bool on) {
        m_snapAct->setChecked(on);
        saveSettingsSoon();
    });
    m_viewMenu->addSeparator();
    m_resetAct = m_viewMenu->addAction(QStringLiteral("Reset La&yout"), this, &MainWindow::resetLayout);
    m_viewMenu->addAction(QStringLiteral("&Reset View Options…"), this, &MainWindow::resetView)
        ->setToolTip(QStringLiteral("Every page's cards, columns and locks, the sidebar, the units and the window's options."));
    m_viewMenu->setToolTipsVisible(true);

    // Go: one item per page, in the sidebar's order (Ctrl+1 ...)
    QMenu* go = mb->addMenu(QStringLiteral("&Go"));
    buildGo(go);
    auto* goGroup = new QActionGroup(this);
    int n = 1;
    QString group;
    for (const Planned& p : kPages) {
        if (!group.isEmpty() && group != QLatin1String(p.group)) go->addSeparator();
        group = QString::fromLatin1(p.group);
        const QString key = QString::fromLatin1(p.key);
        QAction* a = go->addAction(QString::fromLatin1(p.title));
        if (n <= 9) a->setShortcut(QKeySequence(QStringLiteral("Ctrl+%1").arg(n++)));   // the guide has F1 (Help)
        a->setCheckable(true);
        a->setProperty("command", true);   // its shortcut can be changed, though it's one of a group
        goGroup->addAction(a);
        bool exists = false;
        for (Page* pg : std::as_const(m_pages)) exists = exists || pg->key() == key;
        a->setEnabled(exists);
        if (!exists) a->setToolTip(QStringLiteral("Comes in a later build."));
        connect(a, &QAction::triggered, this, [this, key] {
            showPage(key);
            if (auto* p = qobject_cast<Page*>(m_stack->currentWidget())) p->takeKeyboard();
        });
        m_goActions.insert(key, a);
    }
    go->setToolTipsVisible(true);

    // Tools: each page's own commands. Shortcuts work only while that page is shown; a command chosen from the menu
    // shows its page first.
    QMenu* tools = mb->addMenu(QStringLiteral("&Tools"));
    for (Page* p : std::as_const(m_pages)) {
        QMenu* m = p->toolsMenu();
        if (!m) continue;
        m->setTitle(p->title());
        tools->addMenu(m);
        connect(m, &QMenu::triggered, this, [this, p] { showPage(p->key()); });
        menus::giveIcons(m);
        menus::releaseOnHide(m);   // what its page greyed out while it was open works again (and its keys)
    }

    // Settings: one item per page of the Settings window, in its order, and nothing else (Reset to Defaults… is
    // in the window).
    QMenu* settings = mb->addMenu(QStringLiteral("&Settings"));
    const QStringList pages = {QStringLiteral("&Servers…"), QStringLiteral("&Folder on This PC…"), QStringLiteral("&New Channels…"), QStringLiteral("&Downloads…"),
                               QStringLiteral("&Sign-In…"), QStringLiteral("Download &Tools…"), QStringLiteral("&Jellyfin…"), QStringLiteral("&Playback…"),
                               QStringLiteral("N&otifications…"), QStringLiteral("&Keyboard Shortcuts…")};
    QMenu* youtube = nullptr;
    for (int i = 0; i < pages.size(); ++i) {
        const bool part = SettingsDialog::isYouTubes(SettingsDialog::Page(i));
        if (part && !youtube) youtube = settings->addMenu(QStringLiteral("&YouTube"));
        QAction* a = (part ? youtube : settings)->addAction(pages.at(i), this, [this, i] { m_youtube->openSettings(i); });
        if (i == 0) a->setShortcut(QKeySequence(QStringLiteral("Ctrl+,")));
    }

    QMenu* help = mb->addMenu(QStringLiteral("&Help"));
    QAction* forThis = help->addAction(QStringLiteral("&Guide for This Page"), this, [this] {
        for (Page* p : std::as_const(m_pages))
            if (auto* g = qobject_cast<GuidePage*>(p)) {
                auto* now = qobject_cast<Page*>(m_stack->currentWidget());
                const QString from = now ? now->partSeen()->key() : currentPage();
                if (from == g->key()) return g->showHome();
                g->showFor(from);
                showPage(g->key());
            }
    });
    forThis->setShortcut(QKeySequence(Qt::Key_F1));
    help->addAction(QStringLiteral("&All Topics"), this, [this] {
        for (Page* p : std::as_const(m_pages))
            if (auto* g = qobject_cast<GuidePage*>(p)) {
                g->showHome();
                showPage(g->key());
            }
    });
    help->addSeparator();
    help->addAction(QStringLiteral("Project &Website"), this, [] {
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/cincottash/Packrat")));
    });
    help->addAction(QStringLiteral("&Report a Problem"), this, [] {
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/cincottash/Packrat/issues")));
    });
    help->addAction(QStringLiteral("Open App &Data Folder"), this, [] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(appdata::folder()));
    });
    help->addSeparator();
    help->addAction(QStringLiteral("&About " APP_NAME), this, &MainWindow::about);

    // Every command's shortcut can be changed (Settings > Keyboard Shortcuts, or a right-click on it in its menu).
    // A page's commands are listed under Tools and work only while their page is shown.
    for (QMenu* m : {file, edit, m_viewMenu, go}) m_shortcuts->addMenu(m, plainTitle(m), QString());
    for (Page* p : std::as_const(m_pages))
        if (QMenu* m = p->toolsMenu()) m_shortcuts->addMenu(m, plainTitle(tools) + QStringLiteral(" ▸ ") + p->title(), p->key());
    m_shortcuts->addMenu(settings, plainTitle(settings), QString());
    m_shortcuts->addMenu(help, plainTitle(help), QString());
    m_shortcuts->applySaved();

    // Every menu shows its items' tooltips, above all why one is greyed out (menus made later: eventFilter).
    for (QMenu* m : mb->findChildren<QMenu*>()) m->setToolTipsVisible(true);
    for (Page* p : std::as_const(m_pages))
        for (QMenu* m : p->findChildren<QMenu*>()) m->setToolTipsVisible(true);
}

// Go to Anything: its item in the menu, its keys and the box itself.
void MainWindow::buildGo(QMenu* menu)
{
    m_goWindow = std::make_unique<GoWindow>(*this);
    m_go = new GoBox(this, m_s.goRecent);
    m_go->addSource(m_goWindow.get());
    for (Page* p : std::as_const(m_pages))
        if (auto* s = dynamic_cast<GoSource*>(p)) m_go->addSource(s, p->key());
    m_go->showPage = [this](const QString& key) {
        showPage(key);
        if (auto* p = qobject_cast<Page*>(m_stack->currentWidget())) p->takeKeyboard();
    };
    m_go->used = [this] { saveSettingsSoon(); };
    m_goAct = menu->addAction(QStringLiteral("Go to An&ything…"), m_go, &GoBox::open);
    m_goAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_K));
    m_goAct->setProperty("goItself", true);
    m_goAct->setToolTip(QStringLiteral("A few letters find pages, commands, films, folders and settings. In a terminal Ctrl+K is the shell's: Ctrl+Shift+K opens it there too."));
    menu->addSeparator();
    m_goToo = new QAction(this);
    addAction(m_goToo);
    connect(m_goToo, &QAction::triggered, m_go, &GoBox::open);
    // The second keys are free for any other command the user wants them for.
    const auto keys = [this] {
        const QKeySequence second(Qt::CTRL | Qt::SHIFT | Qt::Key_K);
        bool taken = false;
        for (const auto& c : m_shortcuts->commands()) taken = taken || c->keys == second;
        m_goToo->setShortcut(taken ? QKeySequence() : second);
        const QString first = m_goAct->shortcut().toString(QKeySequence::NativeText);
        m_goBtn->setToolTip(first.isEmpty() ? QStringLiteral("Go to anything") : QStringLiteral("Go to anything (%1)").arg(first));
    };
    connect(m_shortcuts, &Shortcuts::changed, this, keys);
    QTimer::singleShot(0, this, keys);                 // (the saved ones are read after the menus are made)
    m_go->openKeys = [this] { return QList<QKeySequence>{m_goAct->shortcut(), m_goToo->shortcut()}; };
}

// View > Units: the data unit, the speed unit and how long the download speed is averaged over, on every page.
void MainWindow::buildUnitsMenu(QMenu* view)
{
    QMenu* units = view->addMenu(QStringLiteral("&Units"));
    auto unitMenu = [&](const QString& title, const QList<QPair<QString, QString>>& items, const QString& current,
                        QActionGroup*& group, std::function<void(const QString&)> set) {
        QMenu* m = units->addMenu(title);
        group = new QActionGroup(this);
        for (const auto& [key, label] : items) {
            QAction* a = m->addAction(label);
            a->setCheckable(true);
            a->setData(key);
            a->setChecked(current == key);
            group->addAction(a);
            const QString k = key;
            connect(a, &QAction::triggered, this, [this, k, set] {
                set(k);
                unitsChanged();
                saveSettingsSoon();
            });
        }
        return m;
    };
    unitMenu(QStringLiteral("&Data"),
             {{QStringLiteral("auto"), QStringLiteral("Automatic")}, {QStringLiteral("KB"), QStringLiteral("KB")},
              {QStringLiteral("MB"), QStringLiteral("MB")}, {QStringLiteral("GB"), QStringLiteral("GB")}, {QStringLiteral("TB"), QStringLiteral("TB")}},
             m_s.dataUnit, m_dataUnitGroup, [this](const QString& k) { m_s.dataUnit = k; });
    unitMenu(QStringLiteral("&Speed"),
             {{QStringLiteral("auto"), QStringLiteral("Automatic")}, {QStringLiteral("KB/s"), QStringLiteral("KB/s")},
              {QStringLiteral("MB/s"), QStringLiteral("MB/s")}, {QStringLiteral("Mbit/s"), QStringLiteral("Mbit/s")}},
             m_s.speedUnit, m_speedUnitGroup, [this](const QString& k) { m_s.speedUnit = k; });
    QMenu* avg = unitMenu(QStringLiteral("Speed &Averaging"),
                          {{QStringLiteral("5"), QStringLiteral("5 Seconds")}, {QStringLiteral("10"), QStringLiteral("10 Seconds")},
                           {QStringLiteral("30"), QStringLiteral("30 Seconds")}, {QStringLiteral("60"), QStringLiteral("60 Seconds")}},
                          QString::number(m_s.speedAverageSeconds), m_averageGroup,
                          [this](const QString& k) { m_s.speedAverageSeconds = k.toInt(); });
    avg->setToolTipsVisible(true);
    for (QAction* a : avg->actions())
        a->setToolTip(QStringLiteral("The download speed shown is the average of the last %1 seconds.").arg(a->data().toString()));
}

void MainWindow::unitsChanged()
{
    core::fmt::setUnits(m_s.dataUnit, m_s.speedUnit);
    for (Page* p : std::as_const(m_pages)) p->unitsChanged();
}

// ---------------------------------------------------------------------------------------------------------------
// Look

QAction* MainWindow::addThemeAction(QMenu* menu, const QString& text, const QString& key)
{
    QAction* a = menu->addAction(text);
    a->setCheckable(true);
    a->setChecked(m_s.theme == key);
    a->setData(key);
    m_themeGroup->addAction(a);
    connect(a, &QAction::hovered, this, [this, key] { previewTheme(key); });
    connect(a, &QAction::triggered, this, [this, key] {
        m_s.theme = key;
        saveSettingsSoon();
        applyTheme();
    });
    return a;
}

void MainWindow::applyTheme()
{
    const themes::Theme& t = themes::forChoice(m_s.theme);
    if (!m_previewParts.isEmpty()) themes::endPreview(t, std::exchange(m_previewParts, {}));
    themes::apply(t);
    m_themeUsed = t.key;
    for (Page* p : std::as_const(m_pages)) p->applyLook();
    m_sidebar->viewport()->update();
}

// What is seen of the window. The other pages, their hidden cards and dialogs have the theme once it is chosen.
void MainWindow::showThemePreview(const themes::Theme& t)
{
    auto* page = qobject_cast<Page*>(m_stack->currentWidget());
    if (m_previewParts.isEmpty()) m_previewParts = {menuBar(), m_header, m_sidebarHolder, page};
    themes::preview(t, m_previewParts);
    if (page) page->applyLook();
    m_sidebar->viewport()->update();
}

void MainWindow::previewTheme(const QString& key)
{
    m_themePreviewing = key;
    m_themePreviewTimer.start();
}

void MainWindow::endThemePreview()
{
    m_themePreviewTimer.stop();
    if (m_themePreviewing.isEmpty()) return;
    m_themePreviewing.clear();
    // Once the click that closed the menu is through: it may have chosen the theme, then nothing is left to do.
    QTimer::singleShot(0, this, [this] {
        if (m_previewParts.isEmpty() || !m_themePreviewing.isEmpty()) return;
        const themes::Theme& t = themes::forChoice(m_s.theme);
        if (t.key != m_themeUsed) return applyTheme();
        themes::endPreview(t, std::exchange(m_previewParts, {}));
        if (auto* page = qobject_cast<Page*>(m_stack->currentWidget())) page->applyLook();
        m_sidebar->viewport()->update();
    });
}

bool MainWindow::followsOpacity(const QWidget* w) const { return w && w != this && w->isWindow(); }

void MainWindow::applyOpacity()
{
    const double level = m_s.windowOpacity / 100.0;
    filedialogs::opacityPercent() = m_s.windowOpacity;
    if (qAbs(windowOpacity() - level) > 0.01) setWindowOpacity(level);
    const bool solid = level >= 0.995;
    for (auto it = m_effectsDefault.cbegin(); it != m_effectsDefault.cend(); ++it) {
        const bool want = solid && it.value();
        if (QApplication::isEffectEnabled(Qt::UIEffect(it.key())) != want) QApplication::setEffectEnabled(Qt::UIEffect(it.key()), want);
    }
    QList<QWidget*> targets = QApplication::topLevelWidgets();
    for (QMenu* m : findChildren<QMenu*>()) targets << m;
    for (Page* p : std::as_const(m_pages))
        for (QMenu* m : p->findChildren<QMenu*>()) targets << m;
    for (QWidget* w : targets)
        if (followsOpacity(w) && qAbs(w->windowOpacity() - level) > 0.01) w->setWindowOpacity(level);
}

bool MainWindow::eventFilter(QObject* watched, QEvent* e)
{
    if ((e->type() == QEvent::Show || e->type() == QEvent::Polish) && watched->isWidgetType()) {
        auto* w = static_cast<QWidget*>(watched);
        if (followsOpacity(w)) w->setWindowOpacity(m_s.windowOpacity / 100.0);
    }
    // On Linux Ctrl+K empties the rest of a text field: Go to Anything comes first there too (never in a terminal).
    if (e->type() == QEvent::ShortcutOverride && m_goAct && qobject_cast<QLineEdit*>(watched) && watched->objectName() != QLatin1String("goField")
        && QKeySequence(static_cast<QKeyEvent*>(e)->keyCombination()) == m_goAct->shortcut()) {
        e->ignore();
        return true;
    }
    // Every menu shows its items' tooltips (Qt's menus hide them unless asked): above all why an item is greyed out.
    if (e->type() == QEvent::Polish)
        if (auto* m = qobject_cast<QMenu*>(watched)) m->setToolTipsVisible(true);
    // A right-click on a command in a menu: its shortcut is changed there and then; the command itself doesn't run.
    // While its small menu is open, the menu under it doesn't hear the pointer leave: the command's row stays marked.
    if (e->type() == QEvent::Leave && m_shortcutMenuMade && watched == m_shortcutMenuMade->parent()) return true;
    if (e->type() == QEvent::MouseButtonPress || e->type() == QEvent::MouseButtonRelease || e->type() == QEvent::ContextMenu) {
        auto* menu = qobject_cast<QMenu*>(watched);
        if (menu && menu != m_shortcutMenuMade) {
            const QPoint at = e->type() == QEvent::ContextMenu ? static_cast<QContextMenuEvent*>(e)->pos()
                                                               : static_cast<QMouseEvent*>(e)->position().toPoint();
            Command* found = m_shortcuts->forAction(menu->actionAt(at));
            if (!found) return QMainWindow::eventFilter(watched, e);   // a separator, a submenu, a theme: as usual
            if (e->type() == QEvent::ContextMenu) return true;          // the mouse's release does it (once)
            auto* me = static_cast<QMouseEvent*>(e);
            if (me->button() == Qt::RightButton) {
                if (e->type() == QEvent::MouseButtonRelease) {
                    QMenu* keys = shortcutMenu(found, menu);   // its parent is the menu under it
                    if (m_shortcutMenuMade) m_shortcutMenuMade->deleteLater();
                    m_shortcutMenuMade = keys;
                    menu->setActiveAction(found->action);       // the command's row stays highlighted
                    if (!m_interactive) return true;            // tests: made, never opened (they trigger its items)
                    const QAction* chosen = keys->exec(me->globalPosition().toPoint());
                    m_shortcutMenuMade = nullptr;
                    keys->deleteLater();
                    // Something chosen: the menus close (Change Shortcut… opens its window next).
                    if (chosen)
                        while (QWidget* open = QApplication::activePopupWidget()) open->close();
                }
                return true;   // press and release eaten: the command doesn't run
            }
        }
    }
    return QMainWindow::eventFilter(watched, e);
}

// ---------------------------------------------------------------------------------------------------------------
// Shortcuts

QString MainWindow::changeShortcut(const QString& id, const QKeySequence& keys)
{
    // As Settings > Keyboard Shortcuts does it: the same check for keys taken, the same place they're kept.
    return m_shortcuts->set(id, keys);
}

QMenu* MainWindow::shortcutMenu(Command* c, QWidget* parent)
{
    auto* menu = new QMenu(parent);
    menu->setProperty("testId", "shortcutMenu");
    const QString keys = c->keys.toString(QKeySequence::NativeText);
    QAction* change = menu->addAction(keys.isEmpty() ? QStringLiteral("Set Shortcut…") : QStringLiteral("Change Shortcut (%1)…").arg(keys));
    change->setProperty("testId", "shortcutChange");
    const QString id = c->id;
    connect(change, &QAction::triggered, this, [this, id] {
        // After the menus are gone (they close on the click).
        QTimer::singleShot(0, this, [this, id] {
            if (Command* cmd = m_shortcuts->find(id)) askShortcut(cmd);
        });
    });
    QAction* remove = menu->addAction(QStringLiteral("Remove Shortcut"));
    remove->setProperty("testId", "shortcutRemove");
    remove->setEnabled(!c->keys.isEmpty());
    connect(remove, &QAction::triggered, this, [this, id] { m_lastShortcutError = changeShortcut(id, QKeySequence()); });
    QAction* reset = menu->addAction(c->defaultKeys.isEmpty()
                                         ? QStringLiteral("Reset to Default (None)")
                                         : QStringLiteral("Reset to Default (%1)").arg(c->defaultKeys.toString(QKeySequence::NativeText)));
    reset->setProperty("testId", "shortcutReset");
    reset->setEnabled(c->keys != c->defaultKeys);
    const QKeySequence def = c->defaultKeys;
    connect(reset, &QAction::triggered, this, [this, id, def] {
        m_lastShortcutError = changeShortcut(id, def);
        // The default taken meanwhile by another command: said in the window, not only in the log.
        if (!m_lastShortcutError.isEmpty() && m_interactive)
            QTimer::singleShot(0, this, [this] { QMessageBox::information(this, QStringLiteral("Reset to Default"), m_lastShortcutError); });
    });
    menu->addSeparator();
    QAction* all = menu->addAction(QStringLiteral("All Keyboard Shortcuts…"));
    all->setProperty("testId", "shortcutAll");
    connect(all, &QAction::triggered, this, [this] {
        QTimer::singleShot(0, this, [this] { m_youtube->openSettings(SettingsDialog::ShortcutsPage); });
    });
    return menu;
}

void MainWindow::askShortcut(Command* c)
{
    if (!m_interactive) {
        // Tests: the keys set for them, never a window.
        m_lastShortcutError = changeShortcut(c->id, m_testShortcut);
        return;
    }
    QDialog d(this);
    d.setWindowTitle(QStringLiteral("Change Shortcut"));
    auto* lay = new QVBoxLayout(&d);
    lay->setSpacing(10);
    auto* what = new QLabel(QStringLiteral("Press the new keys for %1.").arg(QString(c->label).remove(QStringLiteral("…"))));
    what->setWordWrap(true);
    lay->addWidget(what);
    auto* edit = new KeysEdit(c->keys);
    edit->onEscape = [&d] { d.reject(); };
    lay->addWidget(edit);
    auto* error = new QLabel;
    error->setWordWrap(true);
    error->setProperty("tone", QStringLiteral("err"));
    error->hide();
    lay->addWidget(error);
    connect(edit, &QKeySequenceEdit::keySequenceChanged, error, &QWidget::hide);   // it was about the keys before
    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    auto* ok = new QPushButton(QStringLiteral("OK"));
    ok->setObjectName(QStringLiteral("primary"));
    ok->setDefault(true);
    auto* cancel = new QPushButton(QStringLiteral("Cancel"));
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    lay->addLayout(buttons);
    connect(cancel, &QPushButton::clicked, &d, &QDialog::reject);
    const QString id = c->id;
    connect(ok, &QPushButton::clicked, &d, [&, id] {
        // Taken by another command: it says which, and the window stays for other keys.
        const QString problem = changeShortcut(id, edit->keySequence());
        if (problem.isEmpty()) {
            d.accept();
            return;
        }
        error->setText(problem);
        error->show();
    });
    edit->setFocus();
    d.resize(qMax(d.sizeHint().width(), 380), d.sizeHint().height());
    d.exec();
}

// ---------------------------------------------------------------------------------------------------------------

void MainWindow::showReset()
{
    const auto* page = qobject_cast<Page*>(m_stack->currentWidget());
    if (!page || !m_resetBtn) return;
    const bool cards = page->hasCards();
    const QString no = !cards ? QStringLiteral("This page has no cards.") : m_s.lockCards ? QStringLiteral("Lock Cards is on: every card stays where it is.") : page->whyNoReset();
    const QString tip = QStringLiteral("Puts the cards shown here back in their first places and sizes, open and unlocked. Undo brings yours back.");
    m_resetBtn->setVisible(cards);
    m_resetBtn->setEnabled(no.isEmpty());
    m_resetBtn->setToolTip(no.isEmpty() ? tip : no);
    if (m_resetAct) menus::setAvailable(m_resetAct, no.isEmpty(), no, tip);
}

void MainWindow::resetLayout()
{
    QPointer<Page> page = qobject_cast<Page*>(m_stack->currentWidget());
    if (!page || m_s.lockCards || !page->whyNoReset().isEmpty()) return;
    const auto back = page->resetLayout();
    showReset();
    saveSettingsSoon();
    page->partSeen()->tell(QStringLiteral("The layout is as it was at first."), QStringLiteral("ok"), QStringLiteral("Undo"), [this, page, back] {
        if (!page) return;
        back();
        showReset();
        saveSettingsSoon();
    });
}

void MainWindow::resetView()
{
    if (m_interactive && !asks::sure(this, {QStringLiteral("Put the view back as it was at first?"),
                                            QStringLiteral("Every page's cards, columns and locks, the sidebar, the units and the window's options. The theme stays."),
                                            QStringLiteral("Reset"), false, QStringLiteral("Reset View Options")}))
        return;
    m_s.resetView();
    for (QAction* a : m_themeGroup->actions()) a->setChecked(a->data().toString() == m_s.theme);
    {
        const QSignalBlocker b1(m_detailedAct), b2(m_opacitySlider);
        m_detailedAct->setChecked(m_s.detailedLog);
        m_opacitySlider->setValue(m_s.windowOpacity);
        m_opacityValue->setText(core::fmt::percent(m_s.windowOpacity));
    }
    if (m_topAct->isChecked()) m_topAct->setChecked(false);
    if (m_lockAct->isChecked()) m_lockAct->setChecked(false);
    setSidebarWidth(usualSidebarWidth(), true);
    setSidebarShown(true, false);
    for (QAction* a : m_dataUnitGroup->actions()) a->setChecked(a->data().toString() == m_s.dataUnit);
    for (QAction* a : m_speedUnitGroup->actions()) a->setChecked(a->data().toString() == m_s.speedUnit);
    for (QAction* a : m_averageGroup->actions()) a->setChecked(a->data().toString() == QString::number(m_s.speedAverageSeconds));
    for (Page* p : std::as_const(m_pages)) p->resetView();   // their cards' folds, locks, columns and widths too
    unitsChanged();
    applyTheme();
    applyOpacity();
    pageChanged();
    saveSettingsSoon();
}

int MainWindow::sidebarWidth() const
{
    int w = m_s.panelWidth(QStringLiteral("sidebar"), 0);
    if (w <= 0) w = usualSidebarWidth();
    return qBound(kSidebarLeast, w, qMax(kSidebarLeast, sidebarMost()));
}

// The sidebar's width while its edge hasn't been dragged: narrower before the names in the pages' lists are shortened.
int MainWindow::usualSidebarWidth() const
{
    if (!m_sidebarHolder || !isVisible()) return kSidebarWidth;
    const int all = centralWidget()->width();
    // Its own names are whole as long as nothing on the pages has to be cut off for them. (As its delegate paints them.)
    int names = 0;
    const QFontMetrics fm(m_sidebar->font());
    QFont bold = m_sidebar->font();
    bold.setBold(true);
    for (int i = 0; i < m_sidebar->count(); ++i) {
        const QListWidgetItem* it = m_sidebar->item(i);
        const QString badge = it->data(BadgeRole).toString();
        if (!it->data(GroupRole).toBool()) names = qMax(names, 30 + fm.horizontalAdvance(it->text()) + 2 + (badge.isEmpty() ? 8 : QFontMetrics(bold).horizontalAdvance(badge) + 21));
    }
    names += 12 + m_sidebar->style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, m_sidebar);
    return qBound(kSidebarLeast, qMax(all - pagesNeed(true), qMin(names, all - pagesNeed())), kSidebarWidth);
}

// The room the sidebar takes: its own width, 0 folded away, or something between while it slides.
void MainWindow::setSidebarRoom(int px)
{
    if (m_sidebarHolder->minimumWidth() == px && m_sidebarHolder->maximumWidth() == px) return;
    m_sidebarHolder->setFixedWidth(px);
    if (QWidget* body = m_sidebarHolder->parentWidget(); body && body->layout()) body->layout()->activate();
}

void MainWindow::updateSidebarButton()
{
    const bool shown = sidebarShown();
    m_sidebarBtn->setPaths(shown ? IconButton::panelOpenPaths() : IconButton::panelFoldedPaths());
    const QString keys = m_sidebarAct->shortcut().toString(QKeySequence::NativeText);
    m_sidebarBtn->setToolTip((shown ? QStringLiteral("Hide the sidebar") : QStringLiteral("Show the sidebar"))
                             + (keys.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(keys)));
    m_sidebarBtn->setAccessibleName(shown ? QStringLiteral("Hide Sidebar") : QStringLiteral("Show Sidebar"));
}

void MainWindow::setSidebarShown(bool shown, bool slide)
{
    m_s.sidebarHidden = !shown;
    m_sidebarAnyway = shown && m_sidebarNoRoom;
    m_sidebarNoRoom = false;
    placeSidebar(slide);
    fitLeast();
    saveSettingsSoon();
}

int MainWindow::pagesNeed(bool good) const
{
    int need = 0;
    for (const Page* p : m_pages) {
        const int cards = p->cardsNeed(good);
        const QFrame* bar = p->findChild<QFrame*>(QStringLiteral("bottomBar"));
        need = qMax(need, qMax(cards < 0 ? p->minimumSizeHint().width() : cards, bar ? bar->minimumSizeHint().width() : 0));
    }
    return need;
}

// The narrowest the window gets: the header and the pages' button rows whole. The sidebar doesn't count, as it folds
// away before that (with it, half of a 1920 px screen would be 10 px too narrow for the window), and neither do the
// columns, which get narrower with the window and scroll sideways below what they need.
void MainWindow::fitLeast()
{
    int least = 0;
    if (const QFrame* header = findChild<QFrame*>(QStringLiteral("header"))) least = header->minimumSizeHint().width();
    for (const Page* p : m_pages) {
        const QFrame* bar = p->findChild<QFrame*>(QStringLiteral("bottomBar"));
        least = qMax(least, bar ? bar->minimumSizeHint().width() : p->minimumSizeHint().width());
    }
    if (m_sidebarAnyway) least += kSidebarLeast;
#ifdef Q_OS_LINUX
    // GNOME makes a window that fills most of the screen as large as the screen when its limits change: they are set
    // once the window comes near them.
    m_least = least;
    if (isVisible() && width() > least + kNearLeast) return;
#endif
    if (minimumWidth() != least) setMinimumWidth(least);
}

// The widest the sidebar can be with nothing on the pages cut off.
int MainWindow::sidebarMost() const
{
    return m_sidebarHolder && isVisible() ? qMin(kSidebarMost, centralWidget()->width() - pagesNeed()) : kSidebarMost;
}

// In a narrow window the sidebar gives way first, down to the width its page names need. In one too narrow even for
// that (half of a small screen) it folds away by itself instead of the cards being cut off, and comes back when
// there's room. The same for every page, so that it doesn't come and go with them. Its button still brings it back;
// it then stays until the window has had room for it.
void MainWindow::fitSidebar()
{
    if (!m_sidebarHolder || !isVisible()) return;
    const bool room = sidebarMost() >= kSidebarLeast;
    if (room) m_sidebarAnyway = false;
    const bool away = !room && !m_s.sidebarHidden && !m_sidebarAnyway;
    const bool changed = away != m_sidebarNoRoom;
    m_sidebarNoRoom = away;
    showSidebarWidth(sidebarWidth());
    if (changed) placeSidebar(false);
    fitLeast();
}

QRect MainWindow::firstGeometry(const QRect& screen)
{
    constexpr int kTitleBar = 32;
#ifdef Q_OS_LINUX
    constexpr int kPart = 88;                                 // GNOME makes one that covers more than 80 % of the screen as large as the screen
#else
    constexpr int kPart = 92;
#endif
    const QSize size(qMin(1680, screen.width() * kPart / 100), qMin(1050, (screen.height() - kTitleBar) * kPart / 100));
    return QRect(screen.x() + (screen.width() - size.width()) / 2,
                 screen.y() + kTitleBar + (screen.height() - kTitleBar - size.height()) / 2, size.width(), size.height());
}

void MainWindow::resizeEvent(QResizeEvent* e)
{
    QMainWindow::resizeEvent(e);
#ifdef Q_OS_LINUX
    if (isVisible() && m_least > 0 && width() <= m_least + kNearLeast && minimumWidth() != m_least) setMinimumWidth(m_least);
#endif
    fitSidebar();
}

// Ctrl+Z that neither a text field nor a command of the page took: what the page's message offers to take back.
void MainWindow::keyPressEvent(QKeyEvent* e)
{
    if (e->matches(QKeySequence::Undo) && !e->isAutoRepeat()) {
        const Undoing u = whatToUndo(qobject_cast<Page*>(m_stack->currentWidget()));
        if (u.whyNot.isEmpty() && u.run) {
            e->accept();
            return u.run();
        }
    }
    QMainWindow::keyPressEvent(e);
}

void MainWindow::showEvent(QShowEvent* e)
{
    QMainWindow::showEvent(e);
    fitSidebar();
}

void MainWindow::placeSidebar(bool slide)
{
    const bool shown = sidebarShown();
    m_sidebarAct->setChecked(shown);
    updateSidebarButton();
    if (m_sidebarSlide) m_sidebarSlide->stop();   // clicked again while it slides: from where it is
    m_sidebarSlide = nullptr;                     // (it deletes itself, but only later)
    if (!shown && m_sidebar->hasFocus() && m_stack->currentWidget()) m_stack->currentWidget()->setFocus();
    const int from = m_sidebarHolder->isHidden() ? 0 : m_sidebarHolder->minimumWidth();
    const int to = shown ? sidebarWidth() : 0;
    if (!slide || !isVisible() || from == to) {
        setSidebarRoom(to);
        m_sidebarHolder->setVisible(shown);
        return;
    }
    setSidebarRoom(from);
    m_sidebarHolder->show();
    m_sidebarSlide = new QVariantAnimation(this);
    m_sidebarSlide->setDuration(180);   // as the cards slide
    m_sidebarSlide->setEasingCurve(QEasingCurve::OutCubic);
    m_sidebarSlide->setStartValue(from);
    m_sidebarSlide->setEndValue(to);
    connect(m_sidebarSlide, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) { setSidebarRoom(v.toInt()); });
    connect(m_sidebarSlide, &QVariantAnimation::finished, this, [this, shown] {
        m_sidebarSlide = nullptr;   // (it deletes itself)
        m_sidebarHolder->setVisible(shown);
        m_fitSidebarSoon.start();   // the window may have been resized meanwhile
    });
    m_sidebarSlide->start(QAbstractAnimation::DeleteWhenStopped);
}

void MainWindow::showSidebarWidth(int px)
{
    auto* holder = static_cast<SidebarHolder*>(m_sidebarHolder);
    if (holder->full != px) {
        holder->full = px;
        holder->place();
    }
    if (sidebarShown() && !m_sidebarSlide) setSidebarRoom(px);
}

void MainWindow::setSidebarWidth(int px, bool save)
{
    const int w = qBound(kSidebarLeast, px, qMax(kSidebarLeast, sidebarMost()));
    showSidebarWidth(w);
    if (!save) return;
    const int keep = w == usualSidebarWidth() ? 0 : w;   // the usual width isn't written down
    if (m_s.panelWidth(QStringLiteral("sidebar"), 0) == keep) return;
    m_s.setPanelWidth(QStringLiteral("sidebar"), keep);
    saveSettingsSoon();
}

void MainWindow::about()
{
    QMessageBox box(this);
    box.setWindowTitle(QStringLiteral("About " APP_NAME));
    box.setIconPixmap(QIcon(QStringLiteral(":/icon.svg")).pixmap(64, 64));
    box.setTextFormat(Qt::RichText);
    box.setText(QStringLiteral("<b>" APP_NAME "</b> " APP_VERSION));
    box.setInformativeText(QStringLiteral(
        "Downloads your media, names it for Jellyfin, sends it to your server and looks after that server.<br>"
        "Until v0.1.1 it was called " APP_OLD_NAME ".<br><br>"
        "Copyright (C) 2026 cincottash<br>"
        "Free software under the <a href=\"https://www.gnu.org/licenses/gpl-3.0.html\">GNU GPL v3.0</a>.<br><br>"
        "Downloads with <a href=\"https://github.com/yt-dlp/yt-dlp\">yt-dlp</a> and "
        "<a href=\"https://ffmpeg.org\">ffmpeg</a>. Sponsor segments from "
        "<a href=\"https://sponsor.ajay.app\">SponsorBlock</a>. Title information courtesy of "
        "<a href=\"https://www.imdb.com\">IMDb</a>; used with permission."));
    box.exec();
}

void MainWindow::log(const QString& text)
{
    if (auto* p = qobject_cast<Page*>(m_stack->currentWidget())) p->log(text);
}

void MainWindow::saveSettingsSoon() { m_saveTimer.start(); }

void MainWindow::trouble(const QString& text)
{
    if (auto* p = qobject_cast<Page*>(m_stack->currentWidget())) p->fail(text);
}

void MainWindow::changeDataFolder()
{
    QString msg;
    if (appdata::change(this, &msg)) {
        m_notKept->setVisible(appdata::isTemporary());
        if (!appdata::changing()) saveSettingsSoon();
    }
    if (appdata::changing()) {                       // the rest is done when all pages have saved for the last time (main.cpp)
        quit();
        if (isVisible() || m_away) {
            appdata::forgetNext();
            msg = QStringLiteral("The app data folder stays as it is, because " APP_NAME " wasn't closed.");
        }
    }
    if (!msg.isEmpty()) log(msg);
}

// ---------------------------------------------------------------------------------------------------------------
// Beside the clock

bool MainWindow::staysBesideTheClock() const { return m_s.keepRunning && Tray::it()->available(); }

void MainWindow::buildTray()
{
    Jobs* jobs = Jobs::it();
    jobs->setSettings(&m_s);
    jobs->setInFront([this] { return !m_away && isVisible() && !isMinimized() && QApplication::activeWindow(); });
    m_trayMenu = new QMenu(this);
    // What runs, in two lines beside the ring.
    auto* head = new TrayHead;
    auto* first = new QWidgetAction(m_trayMenu);
    first->setDefaultWidget(head);
    m_trayMenu->addAction(first);
    m_trayHead = [head, first] {
        head->refresh();
        first->setText(head->words());           // (where the desktop draws the menu itself)
    };
    m_trayMenu->addSeparator();
    const auto add = [this](const char* icon, const QString& text, std::function<void()> run) {
        QAction* a = m_trayMenu->addAction(text, this, std::move(run));
        a->setProperty("sign", QString::fromLatin1(icon));
        return a;
    };
    QAction* open = add("forward", QStringLiteral("Open " APP_NAME), [this] { comeBack(); });
    m_trayMenu->setDefaultAction(open);
    add("list", QStringLiteral("Jobs…"), [this] {
        comeBack();
        m_jobsView->open(false);
    });
    m_trayPause = add("pause", QStringLiteral("Pause All"), [] {
        Jobs* j = Jobs::it();
        const QString said = j->canPauseAny() ? j->pauseAll() : j->resumeAll();
        Q_UNUSED(said);
    });
    m_trayMenu->addSeparator();
    add("sliders", QStringLiteral("Settings…"), [this] {
        comeBack();
        m_youtube->openSettings(SettingsDialog::NotificationsPage);
    });
    add("power", QStringLiteral("Quit"), [this] { quit(); });
    connect(m_trayMenu, &QMenu::aboutToShow, this, [this] {
        updateTray();
        for (QAction* a : m_trayMenu->actions())
            if (const QString icon = a->property("sign").toString(); !icon.isEmpty()) a->setIcon(PopMenu::picture(icon));
    });
    Tray* tray = Tray::it();
    tray->setMenu(m_trayMenu);
    connect(tray, &Tray::opened, this, &MainWindow::comeBack);
    connect(jobs, &Jobs::changed, this, &MainWindow::updateTray);
    connect(jobs, &Jobs::optionsChanged, this, &MainWindow::updateTray);
    connect(jobs, &Jobs::windowWanted, this, &MainWindow::comeBack);
    connect(jobs, &Jobs::listWanted, this, [this] { m_jobsView->open(false); });
    updateTray();
}

void MainWindow::updateTray()
{
    Tray* tray = Tray::it();
    // It is there as long as it is of use: notifications come from it, too.
    const QString never = QStringLiteral("never");
    tray->setShown(tray->available() && (m_s.keepRunning || m_away || m_s.tellFailed != never || m_s.tellDone != never || m_s.tellLook != never));
    const core::jobs::Overall o = Jobs::it()->overall();
    QString tip = QStringLiteral(APP_NAME);
    if (o.running + o.paused + o.waiting) tip += QLatin1Char('\n') + core::jobs::countText(o);
    if (o.left >= 0) tip += QStringLiteral(", ") + core::jobs::leftText(o.left);
    if (o.unseen) tip += QStringLiteral("\n%1 failed").arg(core::fmt::count(o.unseen));
    tray->setState(o.unseen ? QStringLiteral("err") : o.running ? QStringLiteral("busy") : QString(), tip);
    m_trayHead();
    const bool pause = Jobs::it()->canPauseAny(), resume = !pause && Jobs::it()->canResumeAny();
    m_trayPause->setText(resume ? QStringLiteral("Resume All") : QStringLiteral("Pause All"));
    m_trayPause->setProperty("sign", resume ? QStringLiteral("play") : QStringLiteral("pause"));
    menus::setAvailable(m_trayPause, pause || resume, o.running ? QStringLiteral("What runs now can't be paused, only stopped.") : QStringLiteral("Nothing is running."));
}

// The window goes, everything that runs goes on.
void MainWindow::goAway()
{
    m_jobsView->shut();
    if (m_player->film() && !m_player->paused()) m_player->toggle();    // nobody sees it
    m_s.geometry = saveGeometry();
    m_away = true;
    QApplication::setQuitOnLastWindowClosed(false);                     // a window opened from there may close again
    m_awayToo.clear();
    for (QWidget* w : QApplication::topLevelWidgets())
        if (w != this && w->isVisible() && !qobject_cast<QMenu*>(w) && isAncestorOf(w->parentWidget() ? w->parentWidget() : w)) {
            m_awayToo << w;
            w->hide();
        }
    hide();
    updateTray();
    if (!m_s.trayTold) {
        m_s.trayTold = true;
        Tray::it()->say({QStringLiteral(APP_NAME " keeps running here"), QStringLiteral("A click on this icon opens the window again. To quit, right-click it."), {}, [this] { comeBack(); }});
    }
    m_saveTimer.stop();
    m_s.save(appdata::settingsFile());
}

void MainWindow::comeBack()
{
    if (m_away) {
        m_away = false;
        QApplication::setQuitOnLastWindowClosed(true);
        show();
        for (const QPointer<QWidget>& w : std::exchange(m_awayToo, {}))
            if (w) w->show();
        updateTray();
    }
    if (isMinimized()) setWindowState(windowState() & ~Qt::WindowMinimized);
    raise();
    activateWindow();
}

void MainWindow::quit()
{
    // The question about what isn't finished has its place in the window.
    if (m_away && std::any_of(m_pages.cbegin(), m_pages.cend(), [](Page* p) { return p->unfinished().has_value(); })) comeBack();
    m_quits = true;
    const bool closed = close();
    m_quits = false;
    if (closed && m_away) QCoreApplication::exit(0);                    // no window was closed that the app would end with
}

void MainWindow::closeEvent(QCloseEvent* e)
{
    // (The system signs the user out or shuts down: the app ends as every other.)
    if (!m_quits && !property("quits").toBool() && !qApp->isSavingSession() && staysBesideTheClock()) {
        e->ignore();
        goAway();
        return;
    }
    setProperty("quits", false);
    // One question for all that isn't finished, and nothing stops before the answer.
    QStringList what;
    Page::Unfinished ask;
    for (Page* p : std::as_const(m_pages))
        if (const auto u = p->unfinished()) {
            ask = *u;
            what << QStringLiteral("%1: %2").arg(p->title(), u->what);
        }
    if (what.size() > 1) ask = {QStringLiteral("Quit while %1 pages aren't finished?").arg(what.size()), what.join(QStringLiteral("\n\n")), QStringLiteral("Quit Anyway")};
    if (!what.isEmpty() && !asks::sure(this, {ask.question, ask.what, ask.yes, true, QStringLiteral("Quit")})) {
        e->ignore();
        return;
    }
    m_player->quit();
    for (Page* p : std::as_const(m_pages)) p->stopForQuit();
    for (Page* p : std::as_const(m_pages)) p->saveState();
    m_s.geometry = saveGeometry();
    m_saveTimer.stop();
    m_s.save(appdata::settingsFile());
    Jobs::it()->save();
    Tray::it()->setShown(false);
    QMainWindow::closeEvent(e);
}
