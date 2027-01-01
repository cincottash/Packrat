#include "SyncFoldersDialogs.h"

#include "Asks.h"
#include "Fields.h"
#include "FileDialogs.h"
#include "FileIcons.h"
#include "GuideParts.h"
#include "ListTable.h"
#include "PageTable.h"
#include "PathBar.h"
#include "PathField.h"
#include "ReadOnly.h"
#include "ServerDialog.h"
#include "SshConnection.h"
#include "SyncFolders.h"
#include "SyncFoldersCard.h"
#include "Themes.h"
#include "core/Format.h"
#include "core/RemoteOps.h"

#include <QCheckBox>
#include <QCollator>
#include <QDir>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QVBoxLayout>

using namespace core::sync;

namespace {
QColor themed(const QString& name)
{
    const themes::Theme* t = themes::now();
    return t ? QColor(t->c(name)) : QColor(Qt::gray);
}
void tone(QLabel* l, const QString& t)
{
    l->setProperty("tone", t);
    l->style()->unpolish(l);
    l->style()->polish(l);
}
}  // namespace

// ---- A folder on the server ----

ServerFolderDialog::ServerFolderDialog(const core::SshProfile& server, const QString& start, QWidget* parent) : QDialog(parent), m_server(server), m_conn(new SshConnection(this))
{
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName(QStringLiteral("ask"));
    setWindowTitle(QStringLiteral("Folder on %1").arg(server.name));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 16);
    v->setSpacing(10);
    auto* top = new QHBoxLayout;
    top->setSpacing(8);
    m_path = new PathBar;
    m_up = new QPushButton(QStringLiteral("Up"));
    m_up->setToolTip(QStringLiteral("Opens the folder above this one."));
    top->addWidget(m_path, 1);
    top->addWidget(m_up);
    v->addLayout(top);
    m_list = new QListWidget;
    m_list->setMinimumSize(360, 220);
    m_list->setTextElideMode(Qt::ElideMiddle);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    v->addWidget(m_list, 1);
    m_line = new QLabel;
    m_line->setTextFormat(Qt::PlainText);
    m_line->setWordWrap(true);
    m_line->setMinimumHeight(m_line->fontMetrics().lineSpacing());
    v->addWidget(m_line);
    auto* foot = new QHBoxLayout;
    foot->setSpacing(8);
    m_new = new QPushButton(QStringLiteral("New Folder…"));
    m_ok = new QPushButton(QStringLiteral("Choose This Folder"));
    m_ok->setObjectName(QStringLiteral("primary"));
    auto* cancel = new QPushButton(QStringLiteral("Cancel"));
    foot->addWidget(m_new);
    foot->addStretch();
    foot->addWidget(m_ok);
    foot->addWidget(cancel);
    v->addLayout(foot);
    for (QPushButton* b : {m_up, m_new, cancel}) b->setAutoDefault(false);
    m_ok->setDefault(true);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_up, &QPushButton::clicked, this, [this] { list(core::parentRemote(m_folder)); });
    connect(m_new, &QPushButton::clicked, this, &ServerFolderDialog::makeFolder);
    connect(m_ok, &QPushButton::clicked, this, [this] {
        // One that's marked in the list is meant: a click chooses it, as in every file dialog.
        QString f = m_folder;
        if (const QListWidgetItem* i = m_list->currentItem(); i && i->isSelected()) f = core::joinRemote(m_folder, i->text());
        emit chosen(f);
        accept();
    });
    connect(m_list, &QListWidget::itemActivated, this, [this](QListWidgetItem* i) { list(core::joinRemote(m_folder, i->text())); });
    connect(m_list, &QListWidget::itemSelectionChanged, this, &ServerFolderDialog::updateButtons);
    connect(m_path, &PathBar::openPath, this, &ServerFolderDialog::open);
    connect(m_path, &PathBar::typed, this, [this](const QString& t) { list(t.startsWith(QLatin1Char('/')) ? QDir::cleanPath(t) : core::joinRemote(m_folder, t)); });
    resize(560, 460);
    updateButtons();
    say(QStringLiteral("Connecting to %1…").arg(server.name));
    const QString first = start.isEmpty() ? QStringLiteral("/") : start;
    QTimer::singleShot(0, this, [this, first] {
        QPointer<ServerFolderDialog> self(this);
        connectServer(m_conn, m_server, this, [self, first](bool ok, const QString& error) {
            if (!self) return;
            self->m_connected = ok;
            if (ok) return self->list(first);
            self->say(wasCancelled(error) ? QStringLiteral("Not connected to %1.").arg(self->m_server.name) : error, !wasCancelled(error));
        });
    });
}

ServerFolderDialog::~ServerFolderDialog() { m_conn->cut(); }

void ServerFolderDialog::say(const QString& text, bool bad)
{
    m_line->setText(text);
    m_line->setObjectName(bad ? QString() : QStringLiteral("muted"));
    tone(m_line, bad ? QStringLiteral("err") : QString());
}

void ServerFolderDialog::list(const QString& folder)
{
    if (!m_connected) return;
    const int asked = ++m_asked;
    struct Got { bool ok = false; QString error; QList<core::RemoteEntry> list; };
    m_conn->run<Got>([folder](core::SshSession& s) {
        Got g;
        g.ok = s.list(folder, &g.list, &g.error);
        return g;
    }, [this, folder, asked](const Got& g) {
        if (asked != m_asked) return;
        if (!g.ok) {
            // The folder that was typed before isn't there: the nearest one above it that is.
            if (m_folder.isEmpty() && folder != QLatin1String("/")) return list(core::parentRemote(folder));
            say(QStringLiteral("%1 couldn't be opened: %2").arg(folder, core::remote::plainWhy(g.error)), true);
            m_path->setPath(m_folder);
            return;
        }
        m_folder = folder;
        m_path->setPath(folder);
        QStringList names;
        for (const core::RemoteEntry& e : g.list)
            if (e.isDir && !e.name.startsWith(QLatin1Char('.')) && !e.broken) names << e.name;
        QCollator c;
        c.setNumericMode(true);
        c.setCaseSensitivity(Qt::CaseInsensitive);
        std::sort(names.begin(), names.end(), c);
        m_list->clear();
        const QIcon icon = icons::icon(QStringLiteral("folder"), themed(QStringLiteral("accent")), 18);
        for (const QString& n : std::as_const(names)) m_list->addItem(new QListWidgetItem(icon, n));
        say(names.isEmpty() ? QStringLiteral("There are no folders in here.") : QStringLiteral("A double-click opens a folder."));
        updateButtons();
    });
}

void ServerFolderDialog::updateButtons()
{
    const bool there = m_connected && !m_folder.isEmpty();
    const QString locked = ReadOnly::why(m_server.name);
    m_up->setEnabled(there && m_folder != QLatin1String("/"));
    m_new->setEnabled(there && locked.isEmpty());
    m_new->setToolTip(!locked.isEmpty() ? locked : QStringLiteral("Makes a folder in the one that's open."));
    m_ok->setEnabled(there);
    const QListWidgetItem* i = m_list->currentItem();
    const QString one = there ? (i && i->isSelected() ? core::joinRemote(m_folder, i->text()) : m_folder) : QString();
    m_ok->setToolTip(there ? QStringLiteral("Takes %1.").arg(one) : QStringLiteral("Not connected yet."));
}

void ServerFolderDialog::makeFolder()
{
    asks::Name n;
    n.title = QStringLiteral("New Folder");
    n.label = QStringLiteral("Name");
    n.okText = QStringLiteral("Make Folder");
    n.about = QStringLiteral("In %1").arg(m_folder);
    n.problem = [this](const QString& name) { return m_list->findItems(name, Qt::MatchFixedString | Qt::MatchCaseSensitive).isEmpty() ? QString() : QStringLiteral("There is already a folder with that name."); };
    const auto name = asks::name(this, n);
    if (!name) return;
    const QString path = core::joinRemote(m_folder, *name);
    m_conn->run<QString>([path](core::SshSession& s) { QString e; return s.makeFolder(path, &e) ? QString() : e; }, [this, path](const QString& error) {
        if (error.isEmpty()) return list(path);
        say(core::remote::plainWhy(error), true);
    });
}

// ---- A choice ----

ChoicePanel::ChoicePanel(const QString& title, const QString& about, QWidget* parent) : QAbstractButton(parent), m_about(about)
{
    setText(title);
    setCheckable(true);
    setAutoExclusive(true);
    setAccessibleName(title);
    setAccessibleDescription(about);
    setFocusPolicy(Qt::StrongFocus);
    QSizePolicy p(QSizePolicy::Preferred, QSizePolicy::Preferred);
    p.setHeightForWidth(true);
    setSizePolicy(p);
}

QFont ChoicePanel::bold() const
{
    QFont f = font();
    f.setBold(true);
    return f;
}

int ChoicePanel::heightForWidth(int w) const
{
    return 8 + QFontMetrics(bold()).height() + 2 + fontMetrics().boundingRect(QRect(0, 0, w - 24, 1000), Qt::TextWordWrap, m_about).height() + 9;
}

void ChoicePanel::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor accent = themed(QStringLiteral("accent")), input = themed(QStringLiteral("input")), text = themed(QStringLiteral("text")), muted = themed(QStringLiteral("muted"));
    p.setBrush(isChecked() ? guideparts::mix(accent, input, 0.16) : underMouse() && isEnabled() ? guideparts::mix(text, input, 0.04) : input);
    p.setPen(QPen(isChecked() || hasFocus() ? accent : themed(QStringLiteral("border")), hasFocus() ? 2 : 1));
    const qreal in = hasFocus() ? 1 : 0.5;
    p.drawRoundedRect(QRectF(rect()).adjusted(in, in, -in, -in), 6, 6);
    const QRect r = rect().adjusted(12, 8, -12, -8);
    p.setFont(bold());
    p.setPen(isEnabled() ? text : muted);
    p.drawText(r, Qt::AlignLeft | Qt::AlignTop, this->text());
    p.setFont(font());
    p.setPen(muted);
    p.drawText(r.adjusted(0, QFontMetrics(bold()).height() + 2, 0, 4), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, m_about);
}

// ---- A pair ----

PairDialog::PairDialog(SyncFolders* tab, const SyncPair& from, QWidget* parent)
    : AskDialog(from.id.isEmpty() ? QStringLiteral("Add Pair") : QStringLiteral("Edit Pair"), from.id.isEmpty() ? QStringLiteral("Add Pair") : QStringLiteral("Save"), parent), m_tab(tab), m_from(from)
{
    if (from.id.isEmpty()) say(QStringLiteral("A folder on this PC and one on a server. Nothing is copied yet: Compare… shows first what would be."), true);
    QFormLayout* f = form();
    const auto withButton = [this](QLineEdit* field, const QString& tip, QPushButton** button) {
        auto* w = new QWidget;
        auto* h = new QHBoxLayout(w);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(8);
        h->addWidget(field, 1);
        *button = new QPushButton(QStringLiteral("Choose…"));
        (*button)->setToolTip(tip);
        h->addWidget(*button);
        return w;
    };
    m_name = new QLineEdit(from.name);
    m_name->setMaxLength(60);
    m_nameLine = row(f, QStringLiteral("Name"), m_name);
    m_pc = new PathField(QDir::toNativeSeparators(from.pc));
    QPushButton* choosePc = nullptr;
    m_pcLine = row(f, QStringLiteral("Folder on This PC"), withButton(m_pc, QStringLiteral("Chooses the folder on this PC."), &choosePc));
    m_pcLine->setProperty("field", QVariant::fromValue<QObject*>(m_pc));
    m_server = new QComboBox;
    for (const core::SshProfile& s : tab->settings().servers) m_server->addItem(s.name, s.name);
    if (!from.server.isEmpty() && m_server->findData(from.server) < 0) m_server->setCurrentIndex(-1);
    else m_server->setCurrentIndex(qMax(0, m_server->findData(from.server)));
    ReadOnly::mark(m_server);
    row(f, QStringLiteral("Server"), m_server, QString(), 0);
    m_folder = new PathField(from.serverFolder);
    m_folderLine = row(f, QStringLiteral("Folder on the Server"), withButton(m_folder, QStringLiteral("Chooses the folder on the server."), &m_choose));
    m_folderLine->setProperty("field", QVariant::fromValue<QObject*>(m_folder));
    auto* head = new QLabel(QStringLiteral("How to Sync"));
    body()->addWidget(head);
    auto* panels = new QWidget;
    panels->setAccessibleName(head->text());
    auto* pv = new QVBoxLayout(panels);
    pv->setContentsMargins(0, 0, 0, 0);
    pv->setSpacing(6);
    for (const syncpair::HowText& t : syncpair::hows()) {
        auto* one = new ChoicePanel(t.title, t.about);
        pv->addWidget(one);
        m_hows << one;
    }
    m_hows.at(int(syncpair::howOf(from)))->setChecked(true);
    body()->addWidget(panels);
    m_trash = new QCheckBox(syncpair::trashText());
    m_trash->setChecked(from.deletions == Deletions::Trash);
    body()->addWidget(m_trash);
    m_named = !from.name.isEmpty();
    setMinimumWidth(820);                               // (each choice says what it means on one line)
    // Each name on the line of its field, not between the field and the line under it.
    for (int i = 0; i < f->rowCount(); ++i)
        if (auto* l = f->itemAt(i, QFormLayout::LabelRole) ? qobject_cast<QLabel*>(f->itemAt(i, QFormLayout::LabelRole)->widget()) : nullptr) {
            l->setAlignment(Qt::AlignLeft | Qt::AlignTop);
            l->setContentsMargins(0, (m_name->sizeHint().height() - l->fontMetrics().height()) / 2, 0, 0);
        }

    connect(m_name, &QLineEdit::textEdited, this, [this](const QString& t) { m_named = !t.trimmed().isEmpty(); });
    for (QLineEdit* e : {m_name, m_pc, m_folder}) connect(e, &QLineEdit::textChanged, this, &PairDialog::check);
    connect(m_server, &QComboBox::currentIndexChanged, this, &PairDialog::check);
    for (ChoicePanel* one : std::as_const(m_hows))
        connect(one, &QAbstractButton::toggled, this, [this](bool on) {
            if (!on) return;
            m_trash->setChecked(false);                     // another choice starts without it
            check();
        });
    connect(choosePc, &QPushButton::clicked, this, [this] {
        const QString one = QFileDialog::getExistingDirectory(this, QStringLiteral("Folder on This PC"), QDir::fromNativeSeparators(m_pc->text()), filedialogs::options(QFileDialog::ShowDirsOnly));
        if (!one.isEmpty()) m_pc->setText(QDir::toNativeSeparators(one));
    });
    connect(m_choose, &QPushButton::clicked, this, [this] {
        const QString name = m_server->currentData().toString();
        for (const core::SshProfile& s : m_tab->settings().servers) {
            if (s.name != name) continue;
            auto* w = new ServerFolderDialog(s, m_folder->text().trimmed().isEmpty() ? s.mediaFolder : m_folder->text().trimmed(), this);
            connect(w, &ServerFolderDialog::chosen, m_folder, &QLineEdit::setText);
            w->open();
            return;
        }
    });
    connect(this, &QDialog::accepted, this, [this] { emit done(pair()); });
    check();
}

SyncPair PairDialog::pair() const
{
    SyncPair p = m_from;
    p.name = m_name->text().trimmed();
    p.pc = m_pc->text().trimmed().isEmpty() ? QString() : QDir::cleanPath(QDir::fromNativeSeparators(m_pc->text().trimmed()));
    p.server = m_server->currentData().toString();
    p.serverFolder = m_folder->text().trimmed().isEmpty() ? QString() : QDir::cleanPath(m_folder->text().trimmed());
    p.deletions = m_trash->isChecked() ? Deletions::Trash : Deletions::Never;
    syncpair::give(&p, how());
    return p;
}

syncpair::How PairDialog::how() const
{
    for (qsizetype i = 0; i < m_hows.size(); ++i)
        if (m_hows.at(i)->isChecked()) return syncpair::hows().at(i).how;
    return syncpair::How::SendNew;
}

void PairDialog::check()
{
    // The name follows the folder until one is typed.
    if (!m_named) {
        const QString last = pair().pc.isEmpty() ? pair().serverFolder.section(QLatin1Char('/'), -1) : pair().pc.section(QLatin1Char('/'), -1);
        if (m_name->text() != last && !last.endsWith(QLatin1Char(':'))) {
            const QSignalBlocker quiet(m_name);
            m_name->setText(last.left(60));
        }
    }
    const SyncPair p = pair();
    m_choose->setEnabled(m_server->currentIndex() >= 0);
    QString name, pc, folder, why;
    for (const SyncPair& o : m_tab->settings().syncPairs)
        if (o.id != p.id && o.name.compare(p.name, Qt::CaseInsensitive) == 0) name = QStringLiteral("There is already a pair with that name.");
    if (!p.pc.isEmpty() && !QDir::isAbsolutePath(p.pc)) pc = QStringLiteral("Type the whole path, with its drive.");
    else if (!p.pc.isEmpty() && !QFileInfo(p.pc).isDir()) pc = QStringLiteral("There's no such folder on this PC now.");
    if (!p.serverFolder.isEmpty() && !p.serverFolder.startsWith(QLatin1Char('/'))) folder = QStringLiteral("Type the whole path, from the first / on.");
    if (p.serverFolder == QLatin1String("/")) folder = QStringLiteral("That is the whole server. Choose a folder in it.");
    QList<Folders> all;
    for (const SyncPair& o : m_tab->settings().syncPairs) all << o.folders();
#ifdef Q_OS_WIN
    constexpr bool windows = true;
#else
    constexpr bool windows = false;
#endif
    if (const auto o = overlap(p.folders(), all, windows)) {
        const QString text = QStringLiteral("It's in the pair %1 already (%2).").arg(o->other, o->side == Side::Pc ? QDir::toNativeSeparators(o->folder) : o->folder);
        (o->side == Side::Pc ? pc : folder) = text;
    }
    const QString locked = ReadOnly::why(p.server);
    setHint(m_nameLine, name, !name.isEmpty());
    setHint(m_pcLine, pc, !pc.isEmpty());
    setHint(m_folderLine, folder, !folder.isEmpty());
    for (qsizetype i = 0; i < m_hows.size(); ++i) {
        const bool can = locked.isEmpty() || syncpair::hows().at(i).how == syncpair::How::Get;
        m_hows.at(i)->setEnabled(can);
        m_hows.at(i)->setToolTip(can ? QString() : locked);
    }
    const bool fits = syncpair::canTrash(how());
    m_trash->setEnabled(fits);
    m_trash->setToolTip(fits ? syncpair::trashTip(how()) : QStringLiteral("Send New Files Only never deletes anything."));
    for (const QString& bad : {name, pc, folder})
        if (why.isEmpty()) why = bad;
    if (why.isEmpty() && p.pc.isEmpty()) why = QStringLiteral("Choose the folder on this PC first.");
    if (why.isEmpty() && p.server.isEmpty()) why = QStringLiteral("Choose the server first.");
    if (why.isEmpty() && p.serverFolder.isEmpty()) why = QStringLiteral("Choose the folder on the server first.");
    if (why.isEmpty() && p.name.isEmpty()) why = QStringLiteral("Type a name first.");
    if (why.isEmpty() && !locked.isEmpty() && how() != syncpair::How::Get) why = locked + QStringLiteral(" Only Get New Files From the Server works with it.");
    setReady(why.isEmpty(), why);
}

// ---- What became of every file ----

QString SyncReport::summary(const syncrun::Report& r, const QString& server)
{
    int up = 0, down = 0, both = 0, gone = 0;
    for (const auto& f : r.files) {
        if (f.how != syncrun::Report::Done && f.how != syncrun::Report::Beside) continue;
        up += f.action == Do::ToServer;
        down += f.action == Do::ToPc;
        both += f.action == Do::KeepBoth;
        gone += deletes(f.action);
    }
    const auto files = [](int n) { return core::fmt::countOf(n, QStringLiteral("file"), QStringLiteral("files")); };
    QStringList parts;
    if (up) parts << QStringLiteral("%1 copied to %2").arg(files(up), server);
    if (down) parts << (parts.isEmpty() ? QStringLiteral("%1 copied to this PC").arg(files(down)) : QStringLiteral("%1 to this PC").arg(core::fmt::count(down)));
    if (both) parts << QStringLiteral("%1 kept twice").arg(files(both));
    if (gone) parts << QStringLiteral("%1 moved to the Trash").arg(files(gone));
    const int later = r.count(syncrun::Report::Later), failed = r.count(syncrun::Report::Failed);
    QString s = parts.isEmpty() ? QStringLiteral("Nothing was copied") : parts.join(QStringLiteral(", "));
    if (later) s += QStringLiteral(", %1 left for the next time").arg(core::fmt::count(later));
    if (failed) s += QStringLiteral(", %1 didn't work").arg(core::fmt::count(failed));
    return s + QLatin1Char('.');
}

SyncReport::SyncReport(const QString& name, const QString& server, const syncrun::Report& r, QWidget* parent) : QDialog(parent)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName(QStringLiteral("ask"));
    setWindowTitle(QStringLiteral("Last Sync: %1").arg(name));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 16);
    v->setSpacing(10);
    auto* top = new QLabel(summary(r, server));
    top->setTextFormat(Qt::PlainText);
    top->setWordWrap(true);
    v->addWidget(top);
    QString more = QStringLiteral("%1, %2").arg(core::fmt::moment(r.ended), core::fmt::size(r.bytes));
    if (r.stopped) more += QStringLiteral(". It was stopped, and %1 left.").arg(core::fmt::countOf(r.left, QStringLiteral("file is"), QStringLiteral("files are")));
    auto* second = new QLabel(more);
    second->setObjectName(QStringLiteral("muted"));
    v->addWidget(second);
    if (!r.halted.isEmpty()) {
        auto* h = new QLabel(r.halted);
        h->setTextFormat(Qt::PlainText);
        h->setWordWrap(true);
        tone(h, QStringLiteral("err"));
        v->addWidget(h);
    }
    QStandardItemModel* model = nullptr;
    ListTable* t = pagetable::table(this, {QStringLiteral("File"), QStringLiteral("What Happened")}, &model);
    QList<syncrun::Report::File> files = r.files;
    const auto rank = [](syncrun::Report::How h) { return h == syncrun::Report::Failed ? 0 : h == syncrun::Report::Later ? 1 : h == syncrun::Report::Beside ? 2 : 3; };
    std::stable_sort(files.begin(), files.end(), [&](const auto& a, const auto& b) { return rank(a.how) < rank(b.how); });
    int n = 0;
    for (const auto& f : std::as_const(files)) {
        QStandardItem* a = pagetable::cell(f.path);
        a->setToolTip(QDir::toNativeSeparators(f.path));
        QStandardItem* b = pagetable::cell(f.text, n++);           // sorted by it: what didn't work first
        const QString state = f.how == syncrun::Report::Failed ? QStringLiteral("err") : f.how == syncrun::Report::Done ? QStringLiteral("ok") : QStringLiteral("warn");
        b->setData(state, pagetable::kToneRole);
        b->setToolTip(f.text);
        model->appendRow({a, b});
    }
    ListColumns c;
    c.key = QStringLiteral("sync_report");
    c.widths = {300, 420};
    c.fill = 0;
    c.fillMin = 160;
    c.least = {0, 240};
    c.sortColumn = 1;
    t->setColumns(c, &m_columns, &m_keep);
    t->setItemDelegateForColumn(1, new pagetable::DotDelegate(t));
    t->setMinimumSize(420, 200);
    v->addWidget(t, 1);
    auto* foot = new QHBoxLayout;
    foot->addStretch();
    auto* close = new QPushButton(QStringLiteral("Close"));
    close->setDefault(true);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    foot->addWidget(close);
    v->addLayout(foot);
    resize(qMin(900, parent ? parent->width() - 60 : 900), qMin(520, parent ? parent->height() - 80 : 520));
}
