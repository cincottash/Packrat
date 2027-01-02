#include "SettingsDialog.h"

#include "KeysEdit.h"
#include "AppData.h"
#include "Choices.h"
#include "FileDialogs.h"
#include "FilesChrome.h"
#include "Jobs.h"
#include "LimitCombo.h"
#include "MenuHelp.h"
#include "Net.h"
#include "PathField.h"
#include "Notice.h"
#include "Shortcuts.h"
#include "Tools.h"
#include "Tray.h"
#include "core/Folders.h"
#include "core/JobBook.h"
#include "core/Library.h"
#include "core/MediaFolders.h"
#include "core/Naming.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QGridLayout>
#include <QHash>
#include <QStyle>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QListWidget>
#include <QPainter>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace {

QLabel* heading(const QString& text)
{
    auto* l = new QLabel(text);
    l->setObjectName(QStringLiteral("cardTitle"));
    return l;
}

QLabel* note(const QString& text)
{
    auto* l = new QLabel(text);
    l->setObjectName(QStringLiteral("muted"));
    l->setWordWrap(true);
    return l;
}

// Labels and fields, in the same two columns on every page of the window, the short fields all as wide.
class Rows : public QGridLayout {
public:
    static constexpr int kShort = 260, kLong = 400;
    Rows()
    {
        setHorizontalSpacing(12);
        setVerticalSpacing(8);
        setColumnMinimumWidth(0, 190);
        setColumnStretch(1, 1);
    }
    void add(const QString& label, QWidget* field, int width = kShort)   // width 0: to the end of the page
    {
        addWidget(new QLabel(label), m_row, 0);
        field->setProperty("option", label);
        if (width > 0) {
            field->setFixedWidth(width);
            addWidget(field, m_row++, 1, Qt::AlignLeft);
        } else {
            addWidget(field, m_row++, 1);
        }
    }
    void under(QWidget* w) { addWidget(w, m_row++, 1); }                 // below a field: what it means

private:
    int m_row = 0;
};

// A number as a drop-down of the usual ones (the user, 2026-12-29, of number boxes: "I prefer these to be drop downs").
// One an earlier version let the user type is in the list too.
QComboBox* numbers(QList<int> usual, int now, const std::function<QString(int)>& words)
{
    if (!usual.contains(now)) usual << now;
    std::sort(usual.begin(), usual.end());
    auto* c = new QComboBox;
    for (int n : std::as_const(usual)) c->addItem(words(n), n);
    c->setCurrentIndex(c->findData(now));
    return c;
}

void markBad(QWidget* field, bool bad)
{
    if (field->property("bad").toBool() == bad) return;
    field->setProperty("bad", bad);
    field->style()->unpolish(field);
    field->style()->polish(field);
}

// What is wrong with the address of a Jellyfin server; empty: nothing (also for none).
QString addressProblem(const QString& typed)
{
    const QString t = typed.trimmed();
    if (t.isEmpty()) return {};
    const QUrl u = QUrl::fromUserInput(t);
    const bool web = u.scheme() == QLatin1String("http") || u.scheme() == QLatin1String("https");
    if (u.isValid() && web && !u.host().isEmpty() && !t.contains(QLatin1Char(' '))) return {};
    return QStringLiteral("That can't be a server's address. It looks like http://192.168.1.20:8096.");
}

QWidget* row(std::initializer_list<QWidget*> widgets, bool stretch = true)
{
    auto* w = new QWidget;
    auto* h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    for (QWidget* x : widgets) h->addWidget(x);
    if (stretch) h->addStretch();
    return w;
}

// A combo box whose items show a label and keep a saved value (the value never changes with the wording).
QComboBox* choice(const QList<QPair<QString, QString>>& items, const QString& current)
{
    auto* c = new QComboBox;
    for (const auto& [value, label] : items) c->addItem(label, value);
    const int i = c->findData(current);
    c->setCurrentIndex(i < 0 ? 0 : i);
    return c;
}

constexpr int kPageRole = Qt::UserRole + 1, kUnderRole = Qt::UserRole + 2;

// A cell with a muted second line: a server's name, and its address under it.
class TwoLineDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        const QString under = index.data(kUnderRole).toString();
        if (under.isEmpty()) return QStyledItemDelegate::paint(p, option, index);
        QStyleOptionViewItem o = option;
        initStyleOption(&o, index);
        const QString name = std::exchange(o.text, QString());
        const QStyle* s = o.widget ? o.widget->style() : QApplication::style();
        s->drawControl(QStyle::CE_ItemViewItem, &o, p, o.widget);
        QFont little = o.font;
        little.setPointSizeF(little.pointSizeF() * 0.9);
        const QFontMetrics big(o.font), low(little);
        const QRect in = o.rect.adjusted(10, 0, -8, 0);
        const int top = in.top() + (in.height() - big.height() - low.height() - 1) / 2;
        const bool on = o.state & QStyle::State_Selected;
        p->save();
        p->setFont(o.font);
        p->setPen(o.palette.color(on ? QPalette::HighlightedText : QPalette::Text));
        p->drawText(QRect(in.left(), top, in.width(), big.height()), Qt::AlignLeft | Qt::AlignVCenter, big.elidedText(name, Qt::ElideRight, in.width()));
        p->setFont(little);
        if (!on) p->setPen(o.palette.color(QPalette::PlaceholderText));
        p->drawText(QRect(in.left(), top + big.height() + 1, in.width(), low.height()), Qt::AlignLeft | Qt::AlignVCenter, low.elidedText(under, Qt::ElideMiddle, in.width()));
        p->restore();
    }
};

}  // namespace

const QList<QPair<QString, QString>>& qualityChoices()
{
    static const QList<QPair<QString, QString>> q = {
        {QStringLiteral("best"), QStringLiteral("Best Available")},  {QStringLiteral("2160"), QStringLiteral("Up to 2160p (4K)")},
        {QStringLiteral("1440"), QStringLiteral("Up to 1440p")},     {QStringLiteral("1080"), QStringLiteral("Up to 1080p")},
        {QStringLiteral("720"), QStringLiteral("Up to 720p")},       {QStringLiteral("480"), QStringLiteral("Up to 480p")},
        {QStringLiteral("audio"), QStringLiteral("Audio Only")}};
    return q;
}

const QList<QPair<QString, QString>>& formatChoices()
{
    static const QList<QPair<QString, QString>> f = {{QStringLiteral("mkv"), QStringLiteral("MKV")},
                                                     {QStringLiteral("mp4"), QStringLiteral("MP4")}};
    return f;
}

const QList<QPair<QString, QString>>& subtitleChoices()
{
    static const QList<QPair<QString, QString>> s = {
        {QStringLiteral("none"), QStringLiteral("None")},       {QStringLiteral("en"), QStringLiteral("English")},
        {QStringLiteral("es"), QStringLiteral("Spanish")},      {QStringLiteral("fr"), QStringLiteral("French")},
        {QStringLiteral("de"), QStringLiteral("German")},       {QStringLiteral("ja"), QStringLiteral("Japanese")},
        {QStringLiteral("all"), QStringLiteral("All Available")}};
    return s;
}

const QList<QPair<QString, QString>>& sponsorChoices()
{
    static const QList<QPair<QString, QString>> s = {{QStringLiteral("keep"), QStringLiteral("Keep")},
                                                     {QStringLiteral("chapters"), QStringLiteral("Mark as Chapters")},
                                                     {QStringLiteral("cut"), QStringLiteral("Cut Out")}};
    return s;
}

SettingsDialog::SettingsDialog(Settings& s, bool sample, std::function<void()> onChange, Tools* tools, Net* net, QWidget* parent,
                               Shortcuts* shortcuts)
    : QDialog(parent), m_s(s), m_snapshot(s), m_sample(sample), m_changed(std::move(onChange)), m_tools(tools), m_net(net),
      m_shortcuts(shortcuts)
{
    if (!m_sample) m_key = m_keyAtStart = secrets::load();
    setWindowTitle(QStringLiteral("Settings"));
    auto* lay = new QVBoxLayout(this);
    m_list = new QListWidget;
    m_list->setObjectName(QStringLiteral("settingsPages"));
    m_list->setAccessibleName(QStringLiteral("Settings Pages"));
    m_list->setFixedWidth(190);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_pages = new QStackedWidget;
    for (QWidget* w : {serversPage(), folderPage(), newChannelsPage(), downloadsPage(), signInPage(), toolsPage(), jellyfinPage(), playingPage(), notificationsPage(), shortcutsPage()})
        m_pages->addWidget(w);
    for (int i = 0; i < PageCount; ++i) {
        const auto add = [this](const QString& text, int page) {
            auto* it = new QListWidgetItem(text, m_list);
            it->setData(kPageRole, page);
            it->setSizeHint(QSize(0, qMax(30, fontMetrics().height() + 12)));
        };
        if (i == FolderPage) add(QStringLiteral("YouTube"), -1);                 // it opens its first part
        add((isYouTubes(Page(i)) ? QStringLiteral("      ") : QString()) + pageName(Page(i)), i);
    }
    auto* both = new QHBoxLayout;
    both->setSpacing(18);
    both->addWidget(m_list);
    both->addWidget(m_pages, 1);
    lay->addLayout(both, 1);
    connect(m_list, &QListWidget::currentRowChanged, this, [this, was = 0](int row) mutable {
        if (row < 0) return;
        int page = m_list->item(row)->data(kPageRole).toInt();
        if (page < 0) {                                                          // from below with the keys: on to the one above
            const bool up = was == row + 1 && QApplication::mouseButtons() == Qt::NoButton;
            return m_list->setCurrentRow(up ? row - 1 : row + 1);
        }
        was = row;
        m_pages->setCurrentIndex(page);
        if (m_message) m_message->hide();
    });
    // Reset to Defaults… at the left, OK and Cancel at the right. What Reset does, Cancel undoes too.
    auto* bottom = new QHBoxLayout;
    auto* reset = new QPushButton(QStringLiteral("Reset to Defaults…"));
    reset->setObjectName(QStringLiteral("resetDefaults"));
    reset->setToolTip(QStringLiteral("Every option in this window goes back to its default, keyboard shortcuts included. The "
                                     "servers, the folder on this PC, a saved Jellyfin key and the download tools stay."));
    connect(reset, &QPushButton::clicked, this, [this] { resetToDefaults(true); });
    bottom->addWidget(reset);
    // Between the buttons, so that nothing moves when there is something to say.
    m_message = new QLabel;
    m_message->setWordWrap(true);
    m_message->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_message->hide();
    auto* say = new QHBoxLayout;
    say->setContentsMargins(16, 0, 8, 0);
    say->addWidget(m_message, 1);
    bottom->addLayout(say, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Cancel)->setToolTip(
        QStringLiteral("Puts back the settings as they were when this window opened. Changes to the servers, a saved Jellyfin "
                       "key and downloaded tools stay."));
    connect(buttons, &QDialogButtonBox::accepted, this, &SettingsDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    bottom->addWidget(buttons);
    lay->addLayout(bottom);
    resize(880, 580);
    showPage(ServersPage);
}

QString SettingsDialog::pageName(Page p)
{
    static const char* const names[] = {"Servers", "Folder on This PC", "New Channels", "Downloads", "Sign-In", "Download Tools", "Jellyfin", "Playback", "Notifications", "Keyboard Shortcuts"};
    return p >= 0 && p < PageCount ? QString::fromLatin1(names[p]) : QString();
}

SettingsDialog::Page SettingsDialog::page() const { return Page(m_pages->currentIndex()); }

void SettingsDialog::showPage(Page p)
{
    for (int i = 0; i < m_list->count(); ++i)
        if (m_list->item(i)->data(kPageRole).toInt() == int(p)) m_list->setCurrentRow(i);
}

// The controls that hold an option: those with a label beside them (Rows) and the boxes to tick.
static QList<QPair<QString, QWidget*>> optionsOn(const QWidget* page)
{
    QList<QPair<QString, QWidget*>> l;
    for (QWidget* w : page->findChildren<QWidget*>()) {
        const QString name = w->property("option").toString();
        if (!name.isEmpty()) l << QPair<QString, QWidget*>{name, w};
        else if (const auto* box = qobject_cast<QCheckBox*>(w)) l << QPair<QString, QWidget*>{box->text(), w};
    }
    return l;
}

void SettingsDialog::showOption(const QString& name)
{
    for (const auto& [n, w] : optionsOn(m_pages->currentWidget())) {
        if (n != name) continue;
        QWidget* field = w->focusPolicy() != Qt::NoFocus ? w : w->findChild<QLineEdit*>();
        if (field) field->setFocus(Qt::TabFocusReason);
        return;
    }
}

// Read off the window itself, which is never shown: so a new option is found without being written down a second time.
QList<SettingsDialog::Option> SettingsDialog::options(const Settings& s)
{
    Settings copy = s;
    const SettingsDialog d(copy, true, {}, nullptr, nullptr);
    QList<Option> l;
    for (int i = 0; i < PageCount; ++i) {
        const QString page = (isYouTubes(Page(i)) ? QStringLiteral("YouTube, ") : QString()) + pageName(Page(i));
        l << Option{i, page, {}, {}};
        for (const auto& [name, w] : optionsOn(d.m_pages->widget(i))) {
            QString value;
            if (const auto* c = qobject_cast<QComboBox*>(w)) value = c->currentText();
            else if (const auto* b = qobject_cast<QCheckBox*>(w)) value = b->isChecked() ? QStringLiteral("On") : QStringLiteral("Off");
            else if (const auto* e = qobject_cast<QLineEdit*>(w); e && e->echoMode() == QLineEdit::Normal) value = e->text();
            l << Option{i, page, name, value};
        }
    }
    return l;
}

// Nothing that can't be right is kept: the page with it opens, its field is marked, and the window says why.
void SettingsDialog::accept()
{
    struct Check {
        Page page;
        QLineEdit* field;
        QString problem;
    };
    const QString folder = m_folder->text().trimmed();
    for (const Check& c : {Check{FolderPage, m_folder, folder.isEmpty() ? QString() : core::folderProblem(folder)},
                           Check{JellyfinPage, m_address, addressProblem(m_address->text())}}) {
        markBad(c.field, !c.problem.isEmpty());
        if (c.problem.isEmpty()) continue;
        showPage(c.page);
        showMessage(c.problem, true);
        c.field->setFocus();
        c.field->selectAll();
        return;
    }
    QDialog::accept();
}

void SettingsDialog::reject()
{
    // Only what this window edits goes back: what another page saved meanwhile (the built-in torrent engine's port,
    // the server list, card orders) stays.
    const bool keysChanged = m_s.shortcuts != m_snapshot.shortcuts;
    m_s.restoreOptions(m_snapshot);
    if (m_shortcuts && keysChanged) m_shortcuts->reload();
    if (m_changed) m_changed();
    emit Jobs::it()->optionsChanged();
    QDialog::reject();
}

void SettingsDialog::resetToDefaults(bool ask)
{
    if (ask) {
        QMessageBox box(QMessageBox::Question, QStringLiteral("Reset to Defaults"),
                        QStringLiteral("Put every option in this window back to its default?"), QMessageBox::NoButton, this);
        box.setInformativeText(QStringLiteral("Keyboard shortcuts too. The servers, the folder on this PC, the channels and their own options, "
                                              "a saved Jellyfin key and the download tools stay as they are. Cancel in this "
                                              "window still puts everything back."));
        QPushButton* go = box.addButton(QStringLiteral("Reset to Defaults"), QMessageBox::AcceptRole);
        box.addButton(QStringLiteral("Cancel"), QMessageBox::RejectRole);
        box.exec();
        if (box.clickedButton() != go) return;
    }
    const bool keysChanged = !m_s.shortcuts.isEmpty();
    m_s.resetOptions();
    if (m_shortcuts && keysChanged) m_shortcuts->reload();
    rebuildPages();
    changed();
    showMessage(QStringLiteral("Every option in this window is back to its default. Cancel puts them back."));
}

void SettingsDialog::rebuildPages()
{
    const int at = m_pages->currentIndex();
    using Builder = QWidget* (SettingsDialog::*)();
    const QList<QPair<int, Builder>> builders = {{FolderPage, &SettingsDialog::folderPage}, {NewChannelsPage, &SettingsDialog::newChannelsPage},
                                                 {DownloadsPage, &SettingsDialog::downloadsPage}, {PlayingPage, &SettingsDialog::playingPage},
                                                 {JellyfinPage, &SettingsDialog::jellyfinPage}, {SignInPage, &SettingsDialog::signInPage},
                                                 {NotificationsPage, &SettingsDialog::notificationsPage}};
    for (const auto& [i, builder] : builders) {
        QWidget* old = m_pages->widget(i);
        m_pages->removeWidget(old);
        delete old;
        m_pages->insertWidget(i, (this->*builder)());
    }
    if (m_autoUpdate) {
        const QSignalBlocker b(m_autoUpdate);
        m_autoUpdate->setChecked(m_s.autoUpdateTools);
    }
    fillShortcuts();
    m_pages->setCurrentIndex(at);
}

void SettingsDialog::showMessage(const QString& text, bool problem)
{
    m_message->setText(text);
    m_message->setProperty("tone", problem ? QStringLiteral("err") : QString());
    m_message->style()->unpolish(m_message);
    m_message->style()->polish(m_message);
    m_message->show();
}

QString SettingsDialog::message() const { return m_message->isHidden() ? QString() : m_message->text(); }

void SettingsDialog::changed()
{
    if (m_changed) m_changed();
}

// ---------------------------------------------------------------------------------------------------------------
// The servers

void SettingsDialog::setServerWork(const ServerWork& w)
{
    m_work = w;
    updateServerButtons();
}

QWidget* SettingsDialog::serversPage()
{
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->setSpacing(10);
    v->addWidget(heading(QStringLiteral("SERVERS")));
    v->addWidget(note(QStringLiteral("The machines with your films, shows and music. Packrat's pages start with the one in use. What is changed here "
                                     "is kept at once, and Cancel doesn't undo it.")));
    m_servers = new QTableWidget(0, 3);
    m_servers->setObjectName(QStringLiteral("servers"));
    m_servers->setAccessibleName(QStringLiteral("Servers"));
    m_servers->setHorizontalHeaderLabels({QStringLiteral("Name"), QStringLiteral("Media Folders"), QStringLiteral("Status")});
    m_servers->setItemDelegateForColumn(0, new TwoLineDelegate(m_servers));
    m_servers->verticalHeader()->hide();
    m_servers->verticalHeader()->setDefaultSectionSize(qMax(46, 2 * fontMetrics().height() + 12));
    m_servers->setShowGrid(false);
    m_servers->setWordWrap(false);
    m_servers->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_servers->setSelectionMode(QAbstractItemView::SingleSelection);
    m_servers->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_servers->setTabKeyNavigation(false);
    m_servers->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_servers->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_servers->horizontalHeader()->setHighlightSections(false);
    m_servers->horizontalHeader()->setSectionsClickable(false);
    m_servers->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_servers->setColumnWidth(1, 120);
    m_servers->setColumnWidth(2, 150);
    v->addWidget(m_servers, 1);
    m_addServer = new QPushButton(QStringLiteral("Add…"));
    m_editServer = new QPushButton(QStringLiteral("Edit…"));
    m_removeServer = new QPushButton(QStringLiteral("Remove…"));
    m_useServer = new QPushButton(QStringLiteral("Use This Server"));
    for (QPushButton* b : {m_addServer, m_editServer, m_removeServer, m_useServer}) b->setAutoDefault(false);
    v->addWidget(row({m_addServer, m_editServer, m_removeServer, m_useServer}));
    connect(m_servers, &QTableWidget::itemSelectionChanged, this, &SettingsDialog::updateServerButtons);
    const auto edit = [this] {
        const QString name = chosenServer();
        if (name.isEmpty() || !m_work.edit) return;
        const int at = m_servers->currentRow();
        m_work.edit(name, this);
        fillServers();
        m_servers->selectRow(at);                                                // (it may have another name now)
    };
    connect(m_editServer, &QPushButton::clicked, this, edit);
    connect(m_servers, &QTableWidget::cellDoubleClicked, this, edit);
    connect(m_addServer, &QPushButton::clicked, this, [this] {
        const qsizetype before = m_s.servers.size();
        m_work.add(this);
        fillServers();
        if (m_s.servers.size() > before) m_servers->selectRow(m_servers->rowCount() - 1);
    });
    connect(m_removeServer, &QPushButton::clicked, this, [this] {
        m_work.remove(chosenServer(), this);
        fillServers();
    });
    connect(m_useServer, &QPushButton::clicked, this, [this] {
        m_work.use(chosenServer());
        fillServers();
    });
    fillServers();
    return page;
}

QString SettingsDialog::chosenServer() const
{
    return m_servers->selectedItems().isEmpty() || m_s.servers.isEmpty() ? QString() : m_s.servers.value(m_servers->currentRow()).name;
}

void SettingsDialog::fillServers()
{
    const QString was = chosenServer().isEmpty() ? m_s.currentServer : chosenServer();
    {
        const QSignalBlocker quiet(m_servers);
        m_servers->clearSpans();
        m_servers->clearContents();
        m_servers->setRowCount(int(qMax(qsizetype(1), m_s.servers.size())));
        m_servers->setSelectionMode(m_s.servers.isEmpty() ? QAbstractItemView::NoSelection : QAbstractItemView::SingleSelection);
        if (m_s.servers.isEmpty()) {
            auto* none = new QTableWidgetItem(QStringLiteral("No server yet."));
            none->setForeground(palette().color(QPalette::PlaceholderText));
            m_servers->setItem(0, 0, none);
            m_servers->setSpan(0, 0, 1, 3);
        }
        for (int i = 0; i < m_s.servers.size(); ++i) {
            const core::SshProfile& p = m_s.servers.at(i);
            auto* name = new QTableWidgetItem(p.name);
            name->setData(kUnderRole, p.address());
            name->setToolTip(QStringLiteral("%1\n%2@%3").arg(p.name, p.user, p.address()));
            auto* media = new QTableWidgetItem(p.media().isEmpty() ? QStringLiteral("None") : QString::number(p.media().size()));
            QStringList each;
            for (const core::MediaFolder& m : p.media()) each << QStringLiteral("%1: %2").arg(core::mediafolders::holdsText(m.holds), m.path);
            media->setToolTip(each.isEmpty() ? QStringLiteral("Edit… adds the folders with your films and shows.") : each.join(QLatin1Char('\n')));
            QStringList state;
            if (p.name == m_s.currentServer) state << QStringLiteral("In Use");
            if (p.readOnly) state << QStringLiteral("Read Only");
            m_servers->setItem(i, 0, name);
            m_servers->setItem(i, 1, media);
            m_servers->setItem(i, 2, new QTableWidgetItem(state.join(QStringLiteral(", "))));
            if (p.name == was) m_servers->selectRow(i);
        }
    }
    updateServerButtons();
}

void SettingsDialog::updateServerButtons()
{
    const QString name = chosenServer();
    const QString none = !m_work.edit ? QStringLiteral("Servers are managed in the main window's Settings window.") : m_s.servers.isEmpty() ? QStringLiteral("There is no server yet.")
                         : name.isEmpty() ? QStringLiteral("Choose a server in the list first.") : QString();
    menus::setAvailable(m_addServer, bool(m_work.add), none);
    menus::setAvailable(m_editServer, none.isEmpty(), none);
    menus::setAvailable(m_removeServer, none.isEmpty(), none);
    const QString use = !none.isEmpty() ? none : name == m_s.currentServer ? QStringLiteral("It is in use already.") : QString();
    menus::setAvailable(m_useServer, use.isEmpty(), use);
}

// ---------------------------------------------------------------------------------------------------------------
// YouTube

QWidget* SettingsDialog::folderPage()
{
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->setSpacing(10);
    v->addWidget(heading(QStringLiteral("FOLDER ON THIS PC")));
    v->addWidget(note(QStringLiteral("YouTube downloads go to this folder on this PC; it isn't a folder on the server. Each new channel "
                                     "gets a folder of its own inside it, and its Channel Settings can choose another place.")));
    auto* folder = new PathField(QDir::toNativeSeparators(m_s.defaults.folder));
    m_folder = folder;
    folder->setProperty("option", QStringLiteral("Folder on This PC"));
    folder->setPlaceholderText(QStringLiteral("Choose a Folder"));
    auto* browse = new QPushButton(QStringLiteral("Choose…"));
    auto* fr = new QHBoxLayout;
    fr->addWidget(folder, 1);
    fr->addWidget(browse);
    v->addLayout(fr);
    connect(folder, &QLineEdit::textChanged, this, [this, folder](const QString& t) {
        m_s.defaults.folder = QDir::fromNativeSeparators(t.trimmed());
        markBad(folder, false);
        m_message->hide();
        changed();
    });
    connect(browse, &QPushButton::clicked, this, [this, folder] {
        const QString f = filedialogs::folder(this, QStringLiteral("Choose a Folder on This PC"), folder->text(),
                                                            filedialogs::options(QFileDialog::ShowDirsOnly));
        if (!f.isEmpty()) folder->setText(QDir::toNativeSeparators(f));
    });

    v->addSpacing(6);
    v->addWidget(heading(QStringLiteral("FOLDERS AND FILE NAMES")));
    auto* form = new Rows;
    auto* layout = choice({{QStringLiteral("title"), core::naming::namingLabel(QStringLiteral("title"))},
                           {QStringLiteral("tv"), core::naming::namingLabel(QStringLiteral("tv"))}},
                          m_s.defaults.naming);
    layout->setToolTip(QStringLiteral("How new channels name their videos; each channel's own choice is in its Channel Settings.\n"
                                      "Video Title: each file is the video's title.\n"
                                      "TV Episodes: each channel is a series and each year a season (a Jellyfin Shows library)."));
    form->add(QStringLiteral("Naming for New Channels"), layout);
    auto* example = note(QString());
    example->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form->under(example);
    v->addLayout(form);
    auto updateExample = [this, example] {
        core::Channel c;
        c.name = QStringLiteral("Orbital Workshop");
        core::Video vid;
        vid.id = QStringLiteral("abc123DEF45");
        vid.title = QStringLiteral("Building a Rocket Stove");
        vid.uploaded = QDate(QDate::currentDate().year(), 12, 14);
        c.videos << vid;
        c.options.naming = m_s.defaults.naming;
        const QString ext = m_s.defaults.format == QLatin1String("mp4") ? QStringLiteral(".mp4") : QStringLiteral(".mkv");
        example->setText(QStringLiteral("For example: ") +
                         QDir::toNativeSeparators(core::naming::relativeBase(c, vid) + ext));
    };
    updateExample();
    connect(layout, &QComboBox::currentIndexChanged, this, [this, layout, updateExample] {
        m_s.defaults.naming = layout->currentData().toString();
        updateExample();
        changed();
    });

    v->addSpacing(6);
    v->addWidget(heading(QStringLiteral("FOR JELLYFIN")));
    auto check = [&](const QString& text, bool& value, const QString& tip) {
        auto* c = new QCheckBox(text);
        c->setChecked(value);
        c->setToolTip(tip);
        connect(c, &QCheckBox::toggled, this, [this, &value](bool on) { value = on; changed(); });
        v->addWidget(c);
    };
    check(QStringLiteral("Info Files (.nfo)"), m_s.writeNfo,
          QStringLiteral("Each video's title, description and upload date in a file beside it (and, with TV naming, the "
                         "channel's in tvshow.nfo), so Jellyfin shows them without looking anything up. It also tells this "
                         "app which video a file is."));
    check(QStringLiteral("Thumbnails and Channel Pictures"), m_s.saveArt,
          QStringLiteral("Each video's thumbnail, and the channel's picture and banner as the series' poster and background."));
    check(QStringLiteral("Chapters Inside the Video"), m_s.embedChapters,
          QStringLiteral("The video's chapters, so Jellyfin can jump between them."));
    check(QStringLiteral("Subtitles Inside the Video"), m_s.embedSubtitles,
          QStringLiteral("Off: subtitles are saved as .srt files beside the video, which Jellyfin also finds."));
    v->addStretch();
    return page;
}

QWidget* SettingsDialog::newChannelsPage()
{
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->setSpacing(10);
    v->addWidget(heading(QStringLiteral("STARTING OPTIONS")));
    v->addWidget(note(QStringLiteral("A channel added from now on starts with these. Each channel's own options are in "
                                     "its Channel Settings card.")));
    auto* form = new Rows;
    auto bind = [&](const QString& label, const QList<QPair<QString, QString>>& items, QString& value, const QString& tip) {
        auto* c = choice(items, value);
        c->setToolTip(tip);
        connect(c, &QComboBox::currentIndexChanged, this, [this, c, &value] { value = c->currentData().toString(); changed(); });
        form->add(label, c);
    };
    bind(QStringLiteral("Quality"), qualityChoices(), m_s.defaults.quality,
         QStringLiteral("The highest quality downloaded. A video that has less comes in the best it has."));
    bind(QStringLiteral("Format"), formatChoices(), m_s.defaults.format,
         QStringLiteral("MKV keeps every quality as it is. MP4 plays on more devices without Jellyfin converting it."));
    bind(QStringLiteral("Subtitles"), subtitleChoices(), m_s.defaults.subtitles,
         QStringLiteral("Subtitles in this language, when the video has them (the channel's own, or YouTube's automatic ones)."));
    bind(QStringLiteral("Sponsor Segments"), sponsorChoices(), m_s.defaults.sponsors,
         QStringLiteral("Sponsor segments as marked by SponsorBlock's community: kept, marked as chapters, or cut out."));
    bind(QStringLiteral("When Added, Choose"),
         {{QStringLiteral("all"), QStringLiteral("All Videos")}, {QStringLiteral("newest10"), QStringLiteral("Newest 10 Videos")},
          {QStringLiteral("newest50"), QStringLiteral("Newest 50 Videos")}, {QStringLiteral("none"), QStringLiteral("None (Choose Manually)")}},
         m_s.startWith, QStringLiteral("Which of a newly added channel's videos are ticked to start with."));
    v->addLayout(form);

    v->addSpacing(6);
    v->addWidget(heading(QStringLiteral("INCLUDE")));
    v->addWidget(note(QStringLiteral("Kinds of uploads a new channel includes: shown in its list and downloaded. Kinds "
                                     "left out are hidden and never downloaded. Each channel's own Include is above "
                                     "its video list.")));
    for (const auto& [key, label] : {QPair<QString, QString>{QStringLiteral("video"), QStringLiteral("Videos")},
                                     {QStringLiteral("short"), QStringLiteral("Shorts")},
                                     {QStringLiteral("stream"), QStringLiteral("Live Streams")}}) {
        auto* c = new QCheckBox(label);
        c->setChecked(m_s.defaults.newKinds.contains(key));
        const QString k = key;
        connect(c, &QCheckBox::toggled, this, [this, k](bool on) {
            m_s.defaults.newKinds.removeAll(k);
            if (on) m_s.defaults.newKinds << k;
            changed();
        });
        v->addWidget(c);
    }
    v->addStretch();
    return page;
}

QWidget* SettingsDialog::downloadsPage()
{
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->setSpacing(10);
    v->addWidget(heading(QStringLiteral("SPEED")));
    auto* form = new Rows;
    const auto bind = [&](const QString& label, QComboBox* c, const std::function<void(int)>& take, const QString& tip) {
        c->setToolTip(tip);
        connect(c, &QComboBox::currentIndexChanged, this, [this, c, take] {
            take(c->currentData().toInt());
            changed();
        });
        form->add(label, c);
    };
    bind(QStringLiteral("Parallel Downloads"),
         numbers({1, 2, 3, 4}, m_s.parallel, [](int n) { return n == 1 ? QStringLiteral("One at a Time") : QStringLiteral("%1 at Once").arg(n); }),
         [this](int n) { m_s.parallel = n; }, QStringLiteral("Videos downloaded at once. Changes apply during a download too."));
    auto* limit = new LimitCombo(QStringLiteral("Download Limit"), m_s.limitMBps * 1024, true);
    limit->setToolTip(QStringLiteral("The most the downloads may use together, to leave room for others on the network."));
    connect(limit, &LimitCombo::picked, this, [this](int kib) {
        m_s.limitMBps = kib / 1024;
        changed();
    });
    form->add(QStringLiteral("Download Limit"), limit);
    bind(QStringLiteral("Pause Between Videos"), numbers({0, 2, 5, 10, 30, 60, 300}, m_s.pauseSeconds, [](int s) {
             if (s == 0) return QStringLiteral("None");
             if (s % 60 == 0) return s == 60 ? QStringLiteral("1 Minute") : QStringLiteral("%1 Minutes").arg(s / 60);
             return s == 1 ? QStringLiteral("1 Second") : QStringLiteral("%1 Seconds").arg(s);
         }),
         [this](int s) { m_s.pauseSeconds = s; }, QStringLiteral("A short wait between two videos makes YouTube less likely to slow the downloads down."));
    bind(QStringLiteral("Try Failed Videos Again"),
         numbers({0, 1, 2, 3, 5, 10}, m_s.retries, [](int n) { return n == 0 ? QStringLiteral("Never") : n == 1 ? QStringLiteral("Once") : QStringLiteral("%1 Times").arg(n); }),
         [this](int n) { m_s.retries = n; }, QStringLiteral("How often a failed download is tried again before it's marked Failed."));
    v->addLayout(form);

    v->addSpacing(6);
    v->addWidget(heading(QStringLiteral("CHECKING FOR NEW VIDEOS")));
    form = new Rows;
    bind(QStringLiteral("Check for New Videos"), numbers({0, 1, 3, 6, 12, 24, 72, 168}, m_s.autoCheck ? m_s.autoCheckHours : 0, [](int h) {
             if (h == 0) return QStringLiteral("Manually Only");
             if (h == 168) return QStringLiteral("Every Week");
             if (h % 24 == 0) return h == 24 ? QStringLiteral("Every Day") : QStringLiteral("Every %1 Days").arg(h / 24);
             return h == 1 ? QStringLiteral("Every Hour") : QStringLiteral("Every %1 Hours").arg(h);
         }),
         [this](int h) {
             m_s.autoCheck = h > 0;
             if (h > 0) m_s.autoCheckHours = h;
         },
         QStringLiteral("While the app is open, every channel is checked this often, and new videos it chooses are downloaded."));
    v->addLayout(form);
#ifdef Q_OS_WIN
    const QString who = QStringLiteral("Windows' Task Scheduler can run Packrat.exe --update-all");
#else
    const QString who = QStringLiteral("cron or a systemd timer can run the program with --update-all");
#endif
    v->addWidget(note(QStringLiteral("To check while the app is closed, %1: it checks every channel, downloads what's chosen and "
                                     "quits, with no window. Its log is update-all.log in the app data folder.").arg(who)));
    v->addStretch();
    return page;
}

QWidget* SettingsDialog::playingPage()
{
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->setSpacing(10);
    v->addWidget(heading(QStringLiteral("PLAYING FILMS AND MUSIC")));
    auto* form = new Rows;
    auto* in = new QComboBox;
    in->setObjectName(QStringLiteral("playVideosIn"));
    in->addItem(QStringLiteral(APP_NAME), QString());
    in->addItem(QStringLiteral("VLC"), QStringLiteral("vlc"));
    in->addItem(QStringLiteral("Browser"), QStringLiteral("browser"));
    in->setCurrentIndex(qMax(0, in->findData(m_s.playVideosIn)));
    form->add(QStringLiteral("Play Videos In"), in, Rows::kShort);
    auto* about = note(QString());
    form->under(about);
    const auto say = [about](const QString& where) {
        about->setText(where == QLatin1String("vlc")       ? QStringLiteral("Films on the server that aren't in Jellyfin still play in Packrat: VLC can't reach them. Jellyfin doesn't learn how far you watched.")
                       : where == QLatin1String("browser") ? QStringLiteral("Opens Jellyfin's page of the film. Files play in Packrat.")
                                                           : QStringLiteral("The arrow beside each Play button plays something elsewhere for once."));
    };
    say(m_s.playVideosIn);
    connect(in, &QComboBox::currentIndexChanged, this, [this, in, say] {
        m_s.playVideosIn = in->currentData().toString();
        say(m_s.playVideosIn);
        changed();
    });
    auto* size = new QComboBox;
    size->setObjectName(QStringLiteral("subtitleSize"));
    for (const auto& [percent, text] : {std::pair{75, "Small"}, {100, "Medium"}, {130, "Large"}, {170, "Very Large"}}) size->addItem(QString::fromLatin1(text), percent);
    size->setCurrentIndex(qMax(0, size->findData(m_s.playerTextSize)));
    connect(size, &QComboBox::currentIndexChanged, this, [this, size] {
        m_s.playerTextSize = size->currentData().toInt();
        changed();
    });
    form->add(QStringLiteral("Size of Subtitles"), size, Rows::kShort);
    v->addLayout(form);
    v->addSpacing(8);
    v->addWidget(heading(QStringLiteral("THE PLAYER")));
#ifdef Q_OS_WIN
    const bool there = m_tools && QFileInfo::exists(QDir(m_tools->folder()).filePath(QStringLiteral("player/libmpv-2.dll")));
    v->addWidget(note(there ? QStringLiteral("Packrat plays with mpv, a free player. It's here: 125 MB in the folder tools, player.")
                            : QStringLiteral("Packrat plays with mpv, a free player. It's fetched the first time you play something: 50 MB, only once.")));
#else
    v->addWidget(note(QStringLiteral("Packrat plays with mpv, a free player: the one of your system (libmpv).")));
#endif
    v->addStretch();
    return page;
}

QWidget* SettingsDialog::jellyfinPage()
{
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->setSpacing(10);
    v->addWidget(heading(QStringLiteral("JELLYFIN")));
    v->addWidget(note(QStringLiteral("Optional. Jellyfin is asked to look at the library right after downloads, so new videos show up at once "
                                     "instead of at its next scan. If you are signed in on the Jellyfin page, that is enough. Otherwise it "
                                     "needs the server's address and an API key.")));
    auto* refresh = new QCheckBox(QStringLiteral("Refresh the Library After Downloads"));
    refresh->setChecked(m_s.jellyfinRefresh);
    connect(refresh, &QCheckBox::toggled, this, [this](bool on) { m_s.jellyfinRefresh = on; changed(); });
    v->addWidget(refresh);
    auto* form = new Rows;
    auto* url = new QLineEdit(m_s.jellyfinUrl);
    m_address = url;
    url->setPlaceholderText(QStringLiteral("http://192.168.1.20:8096"));
    connect(url, &QLineEdit::textChanged, this, [this, url](const QString& t) {
        m_s.jellyfinUrl = t.trimmed();
        markBad(url, false);
        m_message->hide();
        changed();
    });
    form->add(QStringLiteral("Server Address"), url, Rows::kLong);
    auto* key = new QLineEdit(m_key);
    key->setEchoMode(QLineEdit::Password);
    key->setPlaceholderText(QStringLiteral("Paste an API Key"));
    key->setToolTip(QStringLiteral("Kept in %1 when OK is clicked.").arg(secrets::where()));
    auto* show = new QToolButton;
    show->setObjectName(QStringLiteral("link"));
    show->setText(QStringLiteral("Show"));
    show->setCheckable(true);
    connect(show, &QToolButton::toggled, key, [key, show](bool on) {
        key->setEchoMode(on ? QLineEdit::Normal : QLineEdit::Password);
        show->setText(on ? QStringLiteral("Hide") : QStringLiteral("Show"));
    });
    auto* forget = new QToolButton;
    forget->setObjectName(QStringLiteral("link"));
    forget->setText(QStringLiteral("Remove"));
    connect(forget, &QToolButton::clicked, key, &QLineEdit::clear);
    key->setFixedWidth(Rows::kLong);
    form->add(QStringLiteral("API Key"), row({key, show, forget}), 0);
    // Whether one is kept is said, not only shown as dots.
    auto* state = note(QString());
    form->under(state);
    const auto say = [this, state, show, forget] {
        const bool any = !m_key.isEmpty(), kept = any && m_key == m_keyAtStart;
        show->setVisible(any);
        forget->setVisible(any);
        state->setText(kept ? QStringLiteral("Kept in %1.").arg(secrets::where())
                       : any ? QStringLiteral("OK keeps it in %1.").arg(secrets::where())
                       : !m_keyAtStart.isEmpty() ? QStringLiteral("OK removes the key from %1.").arg(secrets::where())
                                                 : QStringLiteral("To make a key: in Jellyfin, open Dashboard, then API Keys, and click the + button."));
    };
    say();
    connect(key, &QLineEdit::textChanged, this, [this, say](const QString& t) {
        m_key = t.trimmed();
        say();
    });
    v->addLayout(form);
    auto* test = new QPushButton(QStringLiteral("Test Connection"));
    test->setEnabled(!m_sample && m_net);
    if (m_sample || !m_net) test->setToolTip(QStringLiteral("The sample channels don't connect to anything."));
    auto* result = new QLabel;
    result->setWordWrap(true);
    connect(test, &QPushButton::clicked, this, [this, test, result, url] {
        if (m_key.isEmpty()) {
            result->setProperty("tone", QStringLiteral("err"));
            result->setText(QStringLiteral("Paste an API key first."));
            result->style()->polish(result);
            showOption(QStringLiteral("API Key"));
            return;
        }
        test->setEnabled(false);
        result->setProperty("tone", QString());
        result->setText(QStringLiteral("Connecting…"));
        result->style()->polish(result);
        // The page may have been made again meanwhile (Reset to Defaults…): its old controls are gone then.
        m_net->jellyfinTest(url->text(), m_key, [test = QPointer<QPushButton>(test), result = QPointer<QLabel>(result)](bool ok, const QString& msg) {
            if (!test || !result) return;
            test->setEnabled(true);
            result->setProperty("tone", ok ? QString() : QStringLiteral("err"));
            result->setText(msg);
            result->style()->polish(result);
        });
    });
    v->addWidget(row({test, result}));
    v->addStretch();
    return page;
}

QWidget* SettingsDialog::signInPage()
{
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->setSpacing(10);
    v->addWidget(heading(QStringLiteral("YOUTUBE SIGN-IN")));
    v->addWidget(note(QStringLiteral("Only needed for age-restricted videos and videos for channel members. The sign-in "
                                     "of a browser on this computer is used while downloading; nothing is copied or saved. "
                                     "Most videos need none.")));
    auto* form = new Rows;
    auto* browser = choice({{QStringLiteral("none"), QStringLiteral("None (Signed Out)")},
                            {QStringLiteral("firefox"), QStringLiteral("Firefox")},
                            {QStringLiteral("chrome"), QStringLiteral("Chrome")},
                            {QStringLiteral("edge"), QStringLiteral("Edge")},
                            {QStringLiteral("brave"), QStringLiteral("Brave")},
                            {QStringLiteral("vivaldi"), QStringLiteral("Vivaldi")},
                            {QStringLiteral("opera"), QStringLiteral("Opera")}},
                           m_s.cookiesBrowser);
    connect(browser, &QComboBox::currentIndexChanged, this, [this, browser] {
        m_s.cookiesBrowser = browser->currentData().toString();
        changed();
    });
    form->add(QStringLiteral("Use the Sign-In From"), browser);
    form->under(note(QStringLiteral("Firefox can stay open. The others must be closed while downloading, or their sign-in can't be read.")));
    v->addLayout(form);
    v->addStretch();
    return page;
}

QWidget* SettingsDialog::toolsPage()
{
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->setSpacing(10);
    v->addWidget(heading(QStringLiteral("DOWNLOAD TOOLS")));
    v->addWidget(note(QStringLiteral("Packrat downloads with yt-dlp, joins sound and picture with ffmpeg, and needs Deno "
                                     "to read YouTube's pages. All three are free and are fetched into the app data folder "
                                     "the first time they're needed.")));
    auto* table = new QTableWidget(3, 3);
    table->setHorizontalHeaderLabels({QStringLiteral("Tool"), QStringLiteral("Version"), QStringLiteral("Status")});
    const QStringList tools = {QStringLiteral("yt-dlp"), QStringLiteral("ffmpeg"), QStringLiteral("Deno")};
    for (int r = 0; r < 3; ++r) {
        table->setItem(r, 0, new QTableWidgetItem(tools.at(r)));
        table->setItem(r, 1, new QTableWidgetItem(QStringLiteral("–")));
        table->setItem(r, 2, new QTableWidgetItem(m_tools ? QStringLiteral("Looking…") : QStringLiteral("Not Downloaded Yet")));
    }
    auto showVersions = [this, table, tools](const QMap<QString, QString>& v) {
        const QStringList missing = m_tools->missing();
        for (int r = 0; r < 3; ++r) {
            const QString t = tools.at(r);
            table->item(r, 1)->setText(v.value(t).isEmpty() ? QStringLiteral("–") : v.value(t));
            QString status = QStringLiteral("Ready");
            if (missing.contains(t)) status = QStringLiteral("Not Downloaded Yet");
            else if (!QFileInfo(m_tools->paths().ytdlp).absolutePath().startsWith(m_tools->folder()) && t == tools.at(0))
                status = QStringLiteral("The System's Own");
            table->item(r, 2)->setText(status);
        }
    };
    if (m_tools) {
        connect(m_tools, &Tools::versions, table, showVersions);
        m_tools->readVersions();
    }
    table->verticalHeader()->hide();
    table->setShowGrid(false);
    table->horizontalHeader()->setStretchLastSection(true);
    table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionMode(QAbstractItemView::NoSelection);
    table->setFocusPolicy(Qt::NoFocus);
    table->setColumnWidth(0, 120);
    table->setColumnWidth(1, 160);
    table->setFixedHeight(table->horizontalHeader()->sizeHint().height() + 3 * table->verticalHeader()->defaultSectionSize() + 4);
    v->addWidget(table);
    const bool anyMissing = m_tools && !m_tools->missing().isEmpty();
    auto* update = new QPushButton(anyMissing || !m_tools ? QStringLiteral("Download Tools Now") : QStringLiteral("Update yt-dlp Now"));
    update->setEnabled(m_tools != nullptr);
    if (!m_tools) update->setToolTip(QStringLiteral("The sample channels need no download tools."));
    auto* status = new QLabel;
    status->setObjectName(QStringLiteral("muted"));
    status->setWordWrap(true);
    if (m_tools) {
        connect(update, &QPushButton::clicked, this, [this, update] {
            update->setEnabled(false);
            if (!m_tools->missing().isEmpty()) m_tools->ensure();
            else m_tools->updateYtDlp(false);
        });
        connect(m_tools, &Tools::progress, status, &QLabel::setText);
        connect(m_tools, &Tools::finished, this, [this, update, status](bool ok, const QString& error) {
            update->setEnabled(true);
            update->setText(m_tools->missing().isEmpty() ? QStringLiteral("Update yt-dlp Now") : QStringLiteral("Download Tools Now"));
            status->setText(ok ? QStringLiteral("Done.") : error);
            m_tools->readVersions();
        });
    }
    v->addWidget(row({update, status}));
    auto* autoUpdate = new QCheckBox(QStringLiteral("Keep yt-dlp Up to Date"));
    m_autoUpdate = autoUpdate;
    autoUpdate->setChecked(m_s.autoUpdateTools);
    autoUpdate->setToolTip(QStringLiteral("YouTube changes often and yt-dlp follows within days: a check for a newer "
                                          "yt-dlp before each download run."));
    connect(autoUpdate, &QCheckBox::toggled, this, [this](bool on) { m_s.autoUpdateTools = on; changed(); });
    v->addWidget(autoUpdate);
    v->addWidget(note(QStringLiteral("Kept in: ") + QDir::toNativeSeparators(QDir(appdata::folder()).filePath(QStringLiteral("tools")))));
    v->addStretch();
    return page;
}

// What is told while another program is in front, and what closing the window does.
QWidget* SettingsDialog::notificationsPage()
{
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->setSpacing(10);
    v->addWidget(heading(QStringLiteral("NOTIFY ABOUT")));
    auto* form = new Rows;
    const auto say = [this] {
        changed();
        emit Jobs::it()->optionsChanged();
    };
    const auto bind = [&](const QString& label, const char* name, const QList<QPair<QString, QString>>& items, QString& value, const QString& tip) {
        auto* c = choice(items, value);
        c->setObjectName(QString::fromLatin1(name));
        c->setToolTip(tip);
        connect(c, &QComboBox::currentIndexChanged, this, [c, &value, say] {
            value = c->currentData().toString();
            say();
        });
        form->add(label, c);
        return c;
    };
    const QPair<QString, QString> always{QStringLiteral("always"), QStringLiteral("Always")}, never{QStringLiteral("never"), QStringLiteral("Never")};
    bind(QStringLiteral("Job Failed"), "tellFailed", {always, never}, m_s.tellFailed, QStringLiteral("A download, a transfer, a sync or anything else in the list of jobs that didn't work. Told only while Packrat isn't the window in front."));
    bind(QStringLiteral("Job Finished"), "tellDone",
         {always, {QStringLiteral("1"), QStringLiteral("Only After 1 Minute or More")}, {QStringLiteral("5"), QStringLiteral("Only After 5 Minutes or More")},
          {QStringLiteral("30"), QStringLiteral("Only After 30 Minutes or More")}, never},
         m_s.tellDone, QStringLiteral("How long a job has to take before its end is told. Told only while Packrat isn't the window in front."));
    bind(QStringLiteral("Files That Need a Look"), "tellLook", {always, never}, m_s.tellLook, QStringLiteral("Files that came into Staging and that Packrat can't name automatically. Told only while Packrat isn't the window in front."));
    QList<QPair<QString, QString>> hours{{QString(), QStringLiteral("None")}};
    QStringList usual{QStringLiteral("20-8"), QStringLiteral("21-8"), QStringLiteral("22-7"), QStringLiteral("23-7"), QStringLiteral("0-8")};
    if (!m_s.quietHours.isEmpty() && !usual.contains(m_s.quietHours)) usual << m_s.quietHours;
    for (const QString& h : std::as_const(usual)) hours << QPair<QString, QString>{h, core::jobs::quietText(h)};
    bind(QStringLiteral("Quiet Hours"), "quietHours", hours, m_s.quietHours, QStringLiteral("Nothing is told in these hours. The list of jobs has it all the same."));
    v->addLayout(form);

    v->addSpacing(6);
    v->addWidget(heading(QStringLiteral("HEALTH AND ALERTS")));
    auto* watch = new QCheckBox(QStringLiteral("Watch the Servers While Packrat Runs"));
    watch->setObjectName(QStringLiteral("healthOn"));
    watch->setChecked(m_s.healthOn);
    v->addWidget(watch);
    auto* watched = note(QStringLiteral("Every 2 minutes Packrat asks your servers how they are, and only reads. Which servers, which rules and what is told: Overview > Health and Alerts. Off: it doesn't connect to a server automatically for this."));
    watched->setContentsMargins(24, 0, 0, 0);
    watched->setMaximumWidth(640);
    v->addWidget(watched);
    connect(watch, &QCheckBox::toggled, this, [this, say](bool on) {
        m_s.healthOn = on;
        say();
    });

    v->addSpacing(6);
    v->addWidget(heading(QStringLiteral("WHEN THE WINDOW IS CLOSED")));
    auto* keep = new QCheckBox(QStringLiteral("Keep Running Beside the Clock"));
    keep->setObjectName(QStringLiteral("keepRunning"));
    const bool can = Tray::it()->available();
    keep->setChecked(m_s.keepRunning && can);
    keep->setEnabled(can);
    if (!can) keep->setToolTip(QStringLiteral("This desktop has no place for icons beside the clock."));
    v->addWidget(keep);
    auto* what = note(QString());
    what->setContentsMargins(24, 0, 0, 0);                        // under the words of the box
    what->setMaximumWidth(640);
    const auto tellWhat = [what, can](bool on) {
        what->setText(!can ? QStringLiteral("This desktop has no place for icons beside the clock, so closing the window quits Packrat. It asks first when a job isn't finished.")
                      : on ? QStringLiteral("On: closing the window leaves its icon beside the clock, and everything that runs goes on. Quit is in the icon's menu and in the File menu.")
                           : QStringLiteral("Off: closing the window quits Packrat. It still asks first when a job isn't finished."));
    };
    tellWhat(m_s.keepRunning);
    connect(keep, &QCheckBox::toggled, this, [this, say, tellWhat](bool on) {
        m_s.keepRunning = on;
        tellWhat(on);
        say();
    });
    v->addWidget(what);
    v->addStretch();
    return page;
}

QWidget* SettingsDialog::shortcutsPage()
{
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->setSpacing(10);
    v->addWidget(heading(QStringLiteral("KEYBOARD SHORTCUTS")));
    if (!m_shortcuts) {
        v->addWidget(note(QStringLiteral("Keyboard shortcuts are changed in the main window's Settings window.")));
        v->addStretch();
        return page;
    }
    v->addWidget(note(QStringLiteral("Click a shortcut and press the new keys; the clear button removes it. In the menus, "
                                     "right-click a command to change its shortcut there. A page's commands work only while "
                                     "that page is shown, so two pages may use the same keys.")));
    m_keySearch = new SearchBox;
    m_keySearch->setPlaceholderText(QStringLiteral("Search by Command, Menu or Keys"));
    v->addWidget(m_keySearch);
    connect(m_keySearch, &QLineEdit::textChanged, this, &SettingsDialog::filterShortcuts);
    m_keyList = new QTreeWidget;
    m_keyList->setObjectName(QStringLiteral("shortcutList"));
    m_keyList->setColumnCount(2);
    m_keyList->setHeaderLabels({QStringLiteral("Command"), QStringLiteral("Shortcut")});
    m_keyList->setRootIsDecorated(false);
    m_keyList->setSelectionMode(QAbstractItemView::NoSelection);
    m_keyList->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_keyList->header()->setSectionResizeMode(1, QHeaderView::Fixed);
    m_keyList->header()->resizeSection(1, 220);
    m_keyList->header()->setStretchLastSection(false);
    v->addWidget(m_keyList, 1);
    m_noKeys = new Notice;
    m_noKeys->hide();
    v->addWidget(m_noKeys, 1);
    auto* resetKeys = new QPushButton(QStringLiteral("Reset Shortcuts"));
    resetKeys->setToolTip(QStringLiteral("Every command gets its original keys back."));
    connect(resetKeys, &QPushButton::clicked, this, [this] {
        m_shortcuts->resetAll();
        fillShortcuts();
        showMessage(QStringLiteral("Every command has its original keys again. Cancel puts them back."));
    });
    v->addWidget(row({resetKeys}));
    fillShortcuts();
    return page;
}

void SettingsDialog::fillShortcuts()
{
    if (!m_shortcuts || !m_keyList) return;
    m_keyList->clear();
    // Grouped as the menus are, in their order: a heading for each menu, then its commands.
    std::vector<Command*> sorted;
    QHash<QString, int> begins;
    for (const auto& c : m_shortcuts->commands()) {
        if (!c->action) continue;
        sorted.push_back(c.get());
        if (!begins.contains(c->group) || c->order < begins.value(c->group)) begins.insert(c->group, c->order);
    }
    std::stable_sort(sorted.begin(), sorted.end(), [&begins](const Command* a, const Command* b) {
        const int ga = begins.value(a->group), gb = begins.value(b->group);
        return ga != gb ? ga < gb : a->order < b->order;
    });
    QString group;
    for (Command* c : sorted) {
        if (c->group != group) {
            group = c->group;
            auto* head = new QTreeWidgetItem(m_keyList, {group.toUpper()});
            head->setFirstColumnSpanned(true);
            head->setFlags(Qt::ItemIsEnabled);
            head->setData(0, Qt::UserRole + 1, QStringLiteral("group"));
            QFont f = m_keyList->font();
            f.setPointSizeF(f.pointSizeF() * 0.86);
            f.setWeight(QFont::DemiBold);
            f.setLetterSpacing(QFont::AbsoluteSpacing, 1);
            head->setFont(0, f);
            head->setSizeHint(0, QSize(0, QFontMetrics(f).height() + 16));   // (the first one would touch the line above it)
            head->setForeground(0, palette().color(QPalette::PlaceholderText));
        }
        auto* it = new QTreeWidgetItem(m_keyList, {c->label});
        it->setData(0, Qt::UserRole, c->id);
        if (!c->scope.isEmpty()) it->setToolTip(0, QStringLiteral("Works while its page is shown."));
        auto* edit = new KeysEdit(c->keys);
        edit->onEscape = [this, edit, id = c->id] {          // the keys it had, and out of the field
            const QSignalBlocker b(edit);
            if (Command* back = m_shortcuts->find(id)) edit->setKeySequence(back->keys);
            m_keyList->setFocus();
        };
        edit->setProperty("commandId", c->id);
        it->setSizeHint(1, QSize(220, edit->sizeHint().height() + 6));
        m_keyList->setItemWidget(it, 1, edit);
        const QString id = c->id;
        connect(edit, &QKeySequenceEdit::editingFinished, this, [this, edit, id] {
            if (edit->keySequence().isEmpty()) {     // only Ctrl or Shift was pressed: the keys it had
                const QSignalBlocker b(edit);
                if (Command* back = m_shortcuts->find(id)) edit->setKeySequence(back->keys);
                return;
            }
            const QString err = m_shortcuts->set(id, edit->keySequence());
            if (err.isEmpty()) {
                m_message->hide();
                return;
            }
            showMessage(err, true);
            if (Command* back = m_shortcuts->find(id)) {
                const QSignalBlocker b(edit);
                edit->setKeySequence(back->keys);   // the keys it still has
            }
        });
        connect(edit, &QKeySequenceEdit::keySequenceChanged, this, [this, edit, id](const QKeySequence& k) {
            if (k.isEmpty() && !edit->typing()) m_shortcuts->set(id, {});   // the clear button
        });
    }
    filterShortcuts();
}

void SettingsDialog::filterShortcuts()
{
    if (!m_keyList) return;
    // The commands whose name, menu or keys have every word typed; a heading shows while one of its commands does.
    const QStringList words = m_keySearch ? m_keySearch->text().split(QLatin1Char(' '), Qt::SkipEmptyParts) : QStringList();
    QTreeWidgetItem* head = nullptr;
    bool any = false, found = false;
    auto close = [&] {
        if (head) head->setHidden(!any);
    };
    for (int i = 0; i < m_keyList->topLevelItemCount(); ++i) {
        QTreeWidgetItem* it = m_keyList->topLevelItem(i);
        if (it->data(0, Qt::UserRole + 1).toString() == QLatin1String("group")) {
            close();
            head = it;
            any = false;
            continue;
        }
        QString all = it->text(0);
        if (head) all += QLatin1Char(' ') + head->text(0);
        if (const Command* c = m_shortcuts->find(it->data(0, Qt::UserRole).toString())) all += QLatin1Char(' ') + c->keys.toString(QKeySequence::NativeText);
        const bool show = std::all_of(words.cbegin(), words.cend(), [&all](const QString& w) { return all.contains(w, Qt::CaseInsensitive); });
        it->setHidden(!show);
        any = any || show;
        found = found || show;
    }
    close();
    m_keyList->setVisible(found);
    m_noKeys->setVisible(!found);
    if (!found) m_noKeys->say(QStringLiteral("Nothing Found"), QStringLiteral("No command, menu or key has “%1”.").arg(m_keySearch->text().trimmed()),
                              {{QStringLiteral("Show All"), [this] { m_keySearch->clear(); }, {}}});
}
