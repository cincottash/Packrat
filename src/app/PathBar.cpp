#include "PathBar.h"

#include "FileIcons.h"
#include "FilesChrome.h"
#include "core/NaturalOrder.h"
#include "core/Ssh.h"

#include <QAbstractItemView>
#include <QCompleter>
#include <QDragEnterEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QStackedLayout>
#include <QStringListModel>
#include <QStyle>
#include <QTimer>
#include <QToolButton>

#include <algorithm>

namespace {
const char* kFolderProp = "yta_folder";
const QString kInternalMime = QStringLiteral("application/x-packrat-remote");
}  // namespace

PathBar::PathBar(QWidget* parent) : QFrame(parent)
{
    setObjectName(QStringLiteral("pathBar"));
    setFocusPolicy(Qt::NoFocus);
    m_stack = new QStackedLayout(this);
    m_stack->setContentsMargins(0, 0, 0, 0);
    m_crumbPage = new QWidget;
    m_row = new QHBoxLayout(m_crumbPage);
    m_row->setContentsMargins(4, 1, 4, 1);
    m_row->setSpacing(0);
    m_more = new QToolButton;
    m_more->setObjectName(QStringLiteral("crumb"));
    m_more->setText(QStringLiteral("…"));
    m_more->setToolTip(QStringLiteral("The folders above these."));
    m_more->setPopupMode(QToolButton::InstantPopup);
    m_more->setMenu(new QMenu(m_more));
    m_more->hide();
    m_row->addWidget(m_more);
    m_place = new QToolButton;
    m_place->setObjectName(QStringLiteral("crumb"));
    m_place->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_place->setProperty("current", true);
    m_place->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_place->hide();
    m_row->addWidget(m_place);
    m_row->addStretch(1);
    m_edit = new QLineEdit;
    m_edit->setObjectName(QStringLiteral("pathEdit"));
    m_edit->setPlaceholderText(QStringLiteral("Folder on the Server"));
    m_edit->installEventFilter(this);
    m_stack->addWidget(m_crumbPage);
    m_stack->addWidget(m_edit);
    connect(m_edit, &QLineEdit::returnPressed, this, [this] {
        const QString text = m_edit->text().trimmed();
        m_completer->popup()->hide();
        m_stack->setCurrentWidget(m_crumbPage);
        if (!text.isEmpty()) emit typed(text);
    });
    m_completer = new QCompleter(new QStringListModel(this), this);
    m_completer->setCaseSensitivity(Qt::CaseInsensitive);
    m_completer->setMaxVisibleItems(12);
    m_edit->setCompleter(m_completer);
    connect(m_edit, &QLineEdit::textEdited, this, [this](const QString& text) {
        setBad(false);
        const QString folder = text.left(text.lastIndexOf(QLatin1Char('/')) + 1);
        if (m_asked && folder == m_suggestedFor) return;
        m_asked = true;
        m_suggestedFor = folder;
        emit suggestionsWanted(folder);
    });
    setMinimumHeight(30);
    setToolTip(QStringLiteral("Click a folder to open it; click beside the path (or Ctrl+L) to type one."));
}

bool PathBar::editing() const { return m_stack->currentWidget() == m_edit; }

void PathBar::refuse(const QString& typed, const QString& why)
{
    edit();
    m_edit->setText(typed);
    m_edit->setToolTip(why);
    setBad(true);
}

void PathBar::setBad(bool on)
{
    if (property("bad").toBool() == on) return;
    setProperty("bad", on);
    if (!on) m_edit->setToolTip(QString());
    style()->unpolish(this);
    style()->polish(this);
}

void PathBar::setSuggestions(const QString& typedFolder, const QStringList& names)
{
    if (!editing() || typedFolder != m_suggestedFor) return;   // (something else is typed by now)
    QStringList all;
    for (const QString& n : names) all << typedFolder + n;
    std::sort(all.begin(), all.end(), [](const QString& a, const QString& b) { return a.compare(b, Qt::CaseInsensitive) < 0; });
    static_cast<QStringListModel*>(m_completer->model())->setStringList(all);
    if (!all.isEmpty() && m_edit->hasFocus() && m_edit->text() != m_path) {
        m_completer->setCompletionPrefix(m_edit->text());
        if (m_completer->completionCount() > 0 && !(m_completer->completionCount() == 1 && m_completer->currentCompletion() == m_edit->text())) m_completer->complete();
    }
}

void PathBar::setPlace(const QString& name, const QString& icon)
{
    setPath(QString());
    m_place->setText(name);
    // The picture is wider than the icon: a little room before the name, which Qt doesn't leave.
    QPixmap pm(QSize(24, 16) * devicePixelRatioF());
    pm.setDevicePixelRatio(devicePixelRatioF());
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.drawPixmap(0, 0, icons::pixmap(icon, palette().color(QPalette::PlaceholderText), 16, devicePixelRatioF()));
    p.end();
    m_place->setIcon(pm);
    m_place->setIconSize(QSize(24, 16));
    m_place->show();
}

void PathBar::edit()
{
    m_asked = false;
    setBad(false);
    m_edit->setText(m_path);
    m_stack->setCurrentWidget(m_edit);
    m_edit->setFocus();
    m_edit->selectAll();
}

void PathBar::setPath(const QString& path)
{
    m_path = path;
    setBad(false);
    m_place->hide();
    if (editing()) m_stack->setCurrentWidget(m_crumbPage);
    rebuild();
}

void PathBar::setLook(bool quiet, const QString& serverName)
{
    if (quiet == m_quiet && serverName == m_server) return;
    m_quiet = quiet;
    m_server = serverName;
    m_row->setContentsMargins(quiet ? 0 : 4, 1, 4, 1);
    if (!m_buttons.isEmpty()) dressRoot(m_buttons.first());
    fit();
}

// The top folder: a small picture of a server, or (quiet) the server's name.
void PathBar::dressRoot(QToolButton* b)
{
    const bool text = m_quiet && !m_server.isEmpty();
    b->setText(text ? PopMenu::plain(m_server) : QStringLiteral("/"));
    b->setToolButtonStyle(text ? Qt::ToolButtonTextOnly : Qt::ToolButtonIconOnly);
    b->setIconSize(QSize(16, 16));
    if (!text) b->setIcon(icons::icon(QStringLiteral("drive"), palette().color(QPalette::PlaceholderText), 16));
}

void PathBar::changeEvent(QEvent* e)
{
    QFrame::changeEvent(e);
    if (e->type() == QEvent::PaletteChange && !m_buttons.isEmpty())
        QTimer::singleShot(0, this, [this] { if (!m_buttons.isEmpty()) dressRoot(m_buttons.first()); });
}

void PathBar::rebuild()
{
    // Taken out of the bar first (setParent): until deleteLater ran, tests and the layout would still find them.
    for (QWidget* w : QList<QWidget*>(m_buttons.begin(), m_buttons.end()) + QList<QWidget*>(m_arrows.begin(), m_arrows.end())) {
        m_row->removeWidget(w);
        w->hide();
        w->setParent(nullptr);
        w->deleteLater();
    }
    m_buttons.clear();
    m_arrows.clear();
    if (m_path.isEmpty()) {
        fit();
        return;
    }
    QStringList folders;   // "/", "/mnt", "/mnt/Media"
    QString walk = m_path;
    while (!walk.isEmpty()) {
        folders.prepend(walk);
        if (walk == QLatin1String("/")) break;
        const QString up = core::parentRemote(walk);
        if (up == walk) break;
        walk = up;
    }
    int at = 2;   // after "…" and the Trash's
    for (int i = 0; i < folders.size(); ++i) {
        const QString f = folders.at(i);
        auto* b = new QToolButton;
        b->setObjectName(QStringLiteral("crumb"));
        b->setText(f == QLatin1String("/") ? QStringLiteral("/") : PopMenu::plain(f.section(QLatin1Char('/'), -1)));
        b->setToolTip(f == QLatin1String("/") ? QStringLiteral("The whole server (/)") : f);
        if (f == QLatin1String("/")) dressRoot(b);
        b->setProperty(kFolderProp, f);
        b->setAcceptDrops(true);
        b->installEventFilter(this);
        if (i == folders.size() - 1) b->setProperty("current", true);
        connect(b, &QToolButton::clicked, this, [this, f] { emit openPath(f); });
        m_row->insertWidget(at++, b);
        m_buttons << b;
        // "›": the folders inside this one, to jump to (as File Explorer's arrows).
        auto* arrow = new QToolButton;
        arrow->setObjectName(QStringLiteral("crumb"));
        arrow->setText(QStringLiteral("›"));
        arrow->setProperty("arrow", true);
        arrow->setToolTip(QStringLiteral("The folders in %1").arg(f));
        arrow->setProperty(kFolderProp, f);
        connect(arrow, &QToolButton::clicked, this, [this, f] { emit childrenWanted(f); });
        m_row->insertWidget(at++, arrow);
        m_arrows << arrow;
    }
    fit();
}

QMenu* PathBar::childrenMenu(const QString& folder, const QStringList& names)
{
    if (m_childMenu) m_childMenu->deleteLater();
    auto* menu = new PopMenu(this);
    m_childMenu = menu;
    QStringList sorted = names;
    std::sort(sorted.begin(), sorted.end(), [](const QString& a, const QString& b) { return core::naturalCompare(a, b) < 0; });
    for (const QString& n : std::as_const(sorted)) {
        const QString to = core::joinRemote(folder, n);
        QAction* a = menu->add(QStringLiteral("folder"), PopMenu::plain(n), [this, to] { emit openPath(to); });
        if (to == m_path || m_path.startsWith(to + QLatin1Char('/'))) {   // the one that is open now
            QFont f = menu->font();
            f.setWeight(QFont::Bold);
            a->setFont(f);
            a->setIcon(icons::icon(QStringLiteral("folder"), icons::colorOf(core::files::Kind::Folder, window()->palette()), 16));
        }
    }
    if (sorted.isEmpty()) menu->addAction(QStringLiteral("No Folders Inside"))->setEnabled(false);
    return m_childMenu;
}

void PathBar::showChildren(const QString& folder, const QStringList& names)
{
    QToolButton* under = nullptr;
    for (QToolButton* a : std::as_const(m_arrows))
        if (a->property(kFolderProp).toString() == folder) under = a;
    if (!under || !under->isVisible()) return;
    QMenu* m = childrenMenu(folder, names);
    m->popup(under->mapToGlobal(QPoint(0, under->height())));
}

// The parts that fit, from the end (the folder shown); the rest behind "…".
void PathBar::fit()
{
    const int room = width() - 40;
    int used = 0;
    if (!m_buttons.isEmpty()) {   // the folder shown is always there: a name too long for the bar is shortened
        QToolButton* last = m_buttons.last();
        const QString f = last->property(kFolderProp).toString();
        const QString name = f == QLatin1String("/") ? last->text() : PopMenu::plain(f.section(QLatin1Char('/'), -1));
        last->setText(name);
        last->ensurePolished();
        if (const int over = last->sizeHint().width() + m_arrows.last()->sizeHint().width() - room; over > 0 && room > 0)
            last->setText(last->fontMetrics().elidedText(name, Qt::ElideMiddle, qMax(20, last->fontMetrics().horizontalAdvance(name) - over)));
    }
    int firstShown = int(m_buttons.size());
    for (int i = int(m_buttons.size()) - 1; i >= 0; --i) {
        const int w = m_buttons.at(i)->sizeHint().width() + m_arrows.at(i)->sizeHint().width();
        if (used + w > room && i < m_buttons.size() - 1) break;
        used += w;
        firstShown = i;
    }
    QMenu* menu = m_more->menu();
    menu->clear();
    for (int i = 0; i < m_buttons.size(); ++i) {
        const bool shown = i >= firstShown;
        m_buttons.at(i)->setVisible(shown);
        m_arrows.at(i)->setVisible(shown);
        if (!shown) {
            const QString f = m_buttons.at(i)->property(kFolderProp).toString();
            menu->addAction(PopMenu::picture(QStringLiteral("folder")), PopMenu::plain(f), this, [this, f] { emit openPath(f); });
        }
    }
    m_more->setVisible(firstShown > 0);
}

void PathBar::resizeEvent(QResizeEvent* e)
{
    QFrame::resizeEvent(e);
    fit();
}

void PathBar::mousePressEvent(QMouseEvent* e)
{
    // The free space beside the parts: type a path.
    if (e->button() == Qt::LeftButton) edit();
    QFrame::mousePressEvent(e);
}

bool PathBar::eventFilter(QObject* watched, QEvent* e)
{
    if (watched == m_edit) {
        if (e->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape) {
            setBad(false);
            m_stack->setCurrentWidget(m_crumbPage);
            emit left();
            return true;
        }
        // (the list of suggestions takes the focus for a moment)
        if (e->type() == QEvent::FocusOut && editing() && static_cast<QFocusEvent*>(e)->reason() != Qt::PopupFocusReason && !m_completer->popup()->isVisible()) {
            setBad(false);
            m_stack->setCurrentWidget(m_crumbPage);
        }
        return false;
    }
    auto* b = qobject_cast<QToolButton*>(watched);
    if (!b || !m_buttons.contains(b)) return false;
    // Files dragged from the list onto a part: into that folder.
    if (e->type() == QEvent::DragEnter) {
        auto* d = static_cast<QDragEnterEvent*>(e);
        if (d->mimeData()->hasFormat(kInternalMime) || d->mimeData()->hasUrls()) {
            d->acceptProposedAction();
            b->setDown(true);
            return true;
        }
    } else if (e->type() == QEvent::DragLeave) {
        b->setDown(false);
    } else if (e->type() == QEvent::Drop) {
        auto* d = static_cast<QDropEvent*>(e);
        b->setDown(false);
        emit dropped(b->property(kFolderProp).toString(), d->mimeData(), d->dropAction());
        d->acceptProposedAction();
        return true;
    }
    return false;
}
