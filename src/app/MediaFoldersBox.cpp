#include "MediaFoldersBox.h"

#include "FilesChrome.h"
#include "MenuHelp.h"
#include "PathField.h"
#include "ScrollArea.h"
#include "ServerDialog.h"
#include "SshConnection.h"
#include "SyncFoldersDialogs.h"
#include "core/Format.h"
#include "core/Jellyfin.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QStyle>
#include <QTableWidget>

namespace mf = core::mediafolders;

namespace {
void toned(QLabel* l, const QString& tone)
{
    l->setProperty("tone", tone);
    l->style()->unpolish(l);
    l->style()->polish(l);
}

QLabel* heading(const QString& text)
{
    auto* l = new QLabel(text);
    l->setObjectName(QStringLiteral("cardTitle"));
    return l;
}
}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// One folder

MediaFolderDialog::MediaFolderDialog(const core::MediaFolder& start, const QList<core::MediaFolder>& others, std::function<core::SshProfile()> server, QWidget* parent)
    : QDialog(parent), m_others(others), m_path(new PathField(start.path)), m_holds(new QComboBox), m_error(new QLabel)
{
    const bool anew = start.path.isEmpty();
    setWindowTitle(anew ? QStringLiteral("Add a Media Folder") : QStringLiteral("Edit Media Folder"));
    auto* v = new QVBoxLayout(this);
    auto* form = new QFormLayout;
    form->setHorizontalSpacing(14);
    form->setVerticalSpacing(8);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_path->setPlaceholderText(QStringLiteral("/srv/media/TV"));
    m_path->setAccessibleName(QStringLiteral("Folder"));
    auto* choose = new QPushButton(QStringLiteral("Choose…"));
    choose->setToolTip(QStringLiteral("Shows the server's folders. Connects to it if needed."));
    auto* row = new QHBoxLayout;
    row->addWidget(m_path, 1);
    row->addWidget(choose);
    form->addRow(QStringLiteral("Folder"), row);
    for (const QString& h : mf::holdsChoices()) m_holds->addItem(mf::holdsText(h), h);
    m_holds->setCurrentIndex(qMax(0, m_holds->findData(start.holds)));
    if (anew) m_holds->setCurrentIndex(m_holds->findData(QString()));
    m_holds->setToolTip(QStringLiteral("Media Inspection looks for films in a folder of movies and for episodes in a folder of TV shows. "
                                       "Everything: both can be in it."));
    form->addRow(QStringLiteral("Holds"), m_holds);
    v->addLayout(form);
    m_error->setWordWrap(true);
    m_error->hide();
    v->addWidget(m_error);
    v->addStretch();
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(anew ? QStringLiteral("Add") : QStringLiteral("Save"));
    v->addWidget(buttons);
    m_chosen = !anew;
    connect(buttons, &QDialogButtonBox::accepted, this, &MediaFolderDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_holds, &QComboBox::activated, this, [this] { m_chosen = true; });
    connect(m_path, &QLineEdit::textChanged, this, [this](const QString& t) {
        say({});
        if (!m_chosen) m_holds->setCurrentIndex(m_holds->findData(mf::guessHolds(t)));
    });
    connect(choose, &QPushButton::clicked, this, [this, server] {
        const core::SshProfile p = server ? server() : core::SshProfile();
        if (!p.isValid()) return say(QStringLiteral("The server's address and user are needed first. A path can be typed without them."));
        auto* d = new ServerFolderDialog(p, mf::tidy(m_path->text()), this);
        d->setAttribute(Qt::WA_DeleteOnClose);
        connect(d, &ServerFolderDialog::chosen, this, [this](const QString& f) { m_path->setText(mf::tidy(f)); });
        d->open();
    });
    resize(460, sizeHint().height());
    m_path->setFocus();
}

core::MediaFolder MediaFolderDialog::folder() const { return {mf::tidy(m_path->text()), m_holds->currentData().toString()}; }

void MediaFolderDialog::say(const QString& what)
{
    m_error->setText(what);
    m_error->setVisible(!what.isEmpty());
    toned(m_error, QStringLiteral("err"));
    if (m_path->property("bad").toBool() == !what.isEmpty()) return;
    m_path->setProperty("bad", !what.isEmpty());
    m_path->style()->unpolish(m_path);
    m_path->style()->polish(m_path);
}

void MediaFolderDialog::accept()
{
    const QString no = mf::problem(m_path->text(), m_others);
    if (no.isEmpty()) return QDialog::accept();
    say(no);
    m_path->setFocus();
    m_path->selectAll();
}

// ---------------------------------------------------------------------------------------------------------------
// The list

MediaFoldersBox::MediaFoldersBox(const QList<core::MediaFolder>& folders, QWidget* parent)
    : QWidget(parent), m_folders(folders), m_table(new QTableWidget(0, 3)), m_add(new QPushButton(QStringLiteral("Add…"))),
      m_edit(new QPushButton(QStringLiteral("Edit…"))), m_remove(new QPushButton(QStringLiteral("Remove"))),
      m_look(new QPushButton(QStringLiteral("Look for Folders"))), m_state(new QLabel), m_found(new QWidget), m_rows(new QVBoxLayout(m_found))
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(8);
    v->addWidget(heading(QStringLiteral("MEDIA FOLDERS")));
    m_add->setAccessibleName(QStringLiteral("Add a Media Folder"));
    m_table->setObjectName(QStringLiteral("mediaFolders"));
    m_table->setAccessibleName(QStringLiteral("Media Folders"));
    m_table->setHorizontalHeaderLabels({QStringLiteral("Folder"), QStringLiteral("Holds"), QStringLiteral("Free")});
    m_table->verticalHeader()->hide();
    m_table->setShowGrid(false);
    m_table->setWordWrap(false);
    m_table->setTextElideMode(Qt::ElideMiddle);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setTabKeyNavigation(false);
    m_table->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_table->horizontalHeader()->setHighlightSections(false);
    m_table->horizontalHeader()->setSectionsClickable(false);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    m_table->horizontalHeaderItem(2)->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_table->setColumnWidth(1, 90);
    m_table->setColumnWidth(2, 88);
    m_table->setMinimumHeight(m_table->horizontalHeader()->sizeHint().height() + 3 * m_table->verticalHeader()->defaultSectionSize() + 4);
    v->addWidget(m_table, 2);
    auto* buttons = new QHBoxLayout;
    for (QPushButton* b : {m_add, m_edit, m_remove}) {
        b->setAutoDefault(false);
        buttons->addWidget(b);
    }
    buttons->addStretch();
    v->addLayout(buttons);
    v->addSpacing(4);
    v->addWidget(heading(QStringLiteral("FOUND ON THIS SERVER")));
    m_state->setWordWrap(true);
    v->addWidget(m_state);
    m_rows->setContentsMargins(0, 0, 0, 0);
    m_rows->setSpacing(6);
    auto* area = new ScrollArea(6);
    m_area = area;
    area->setObjectName(QStringLiteral("foundFolders"));
    area->setFrameShape(QFrame::NoFrame);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    area->setWidgetResizable(true);
    area->setWidget(m_found);
    area->setMinimumHeight(104);
    v->addWidget(area, 3);
    auto* again = new QHBoxLayout;
    m_look->setAutoDefault(false);
    m_look->setToolTip(QStringLiteral("Connects to the server and looks for folders with names such as Movies, TV Shows or Music, and for the ones Jellyfin uses. Nothing is changed there."));
    again->addWidget(m_look);
    again->addStretch();
    v->addLayout(again);
    v->addStretch(0);                                                  // takes the room of the rows while there are none
    connect(m_add, &QPushButton::clicked, this, [this] {
        MediaFolderDialog d({}, m_folders, server, window());
        if (d.exec() == QDialog::Accepted) add(d.folder());
    });
    connect(m_edit, &QPushButton::clicked, this, &MediaFoldersBox::edit);
    connect(m_remove, &QPushButton::clicked, this, &MediaFoldersBox::remove);
    connect(m_look, &QPushButton::clicked, this, [this] { look(true); });
    connect(m_table, &QTableWidget::itemSelectionChanged, this, &MediaFoldersBox::updateButtons);
    connect(m_table, &QTableWidget::cellDoubleClicked, this, &MediaFoldersBox::edit);
    fill();
    fillFound();
}

MediaFoldersBox::~MediaFoldersBox() = default;

QWidget* MediaFoldersBox::addButton() const { return m_add; }

int MediaFoldersBox::chosen() const { return m_table->selectedItems().isEmpty() ? -1 : m_table->currentRow(); }

void MediaFoldersBox::setFolders(const QList<core::MediaFolder>& folders)
{
    m_folders = folders;
    fill();
    fillFound();
}

QString MediaFoldersBox::problem() const
{
    for (qsizetype i = 1; i < m_folders.size(); ++i)                   // (from an older version's settings; the windows here refuse them)
        if (const QString no = mf::problem(m_folders.at(i).path, m_folders.mid(0, i)); !no.isEmpty()) return no;
    return m_folders.isEmpty() ? QString() : mf::problem(m_folders.first().path, {});
}

void MediaFoldersBox::add(const core::MediaFolder& f)
{
    m_folders << f;
    fill();
    m_table->selectRow(int(m_folders.size()) - 1);
    fillFound();
    emit changed();
    if (m_conn && m_conn->isOpen() && std::none_of(m_seen.cbegin(), m_seen.cend(), [&f](const mf::Seen& s) { return s.path == f.path; })) look(false);
}

void MediaFoldersBox::edit()
{
    const int row = chosen();
    if (row < 0) return;
    QList<core::MediaFolder> others = m_folders;
    const core::MediaFolder now = others.takeAt(row);
    MediaFolderDialog d(now, others, server, window());
    if (d.exec() != QDialog::Accepted || d.folder() == now) return;
    m_folders[row] = d.folder();
    fill();
    m_table->selectRow(row);
    fillFound();
    emit changed();
    if (m_conn && m_conn->isOpen() && d.folder().path != now.path) look(false);
}

void MediaFoldersBox::remove()
{
    const int row = chosen();
    if (row < 0) return;
    m_folders.removeAt(row);
    fill();
    if (!m_folders.isEmpty()) m_table->selectRow(qMin(row, int(m_folders.size()) - 1));
    fillFound();
    emit changed();
}

void MediaFoldersBox::fill()
{
    const QSignalBlocker quiet(m_table);
    m_table->clearSpans();
    m_table->setRowCount(int(qMax(qsizetype(1), m_folders.size())));
    m_table->setSelectionMode(m_folders.isEmpty() ? QAbstractItemView::NoSelection : QAbstractItemView::SingleSelection);
    if (m_folders.isEmpty()) {
        for (int c = 1; c < 3; ++c) m_table->setItem(0, c, new QTableWidgetItem);
        auto* none = new QTableWidgetItem(QStringLiteral("None yet: add where your films and shows are."));
        none->setForeground(palette().color(QPalette::PlaceholderText));
        m_table->setItem(0, 0, none);
        m_table->setSpan(0, 0, 1, 3);
    }
    for (int i = 0; i < m_folders.size(); ++i) {
        const core::MediaFolder& f = m_folders.at(i);
        const auto s = std::find_if(m_seen.cbegin(), m_seen.cend(), [&f](const mf::Seen& x) { return x.path == f.path; });
        const bool known = s != m_seen.cend();
        auto* path = new QTableWidgetItem(f.path);
        path->setToolTip(f.path);
        auto* holds = new QTableWidgetItem(mf::holdsText(f.holds));
        auto* room = new QTableWidgetItem(!known ? QStringLiteral("–") : !s->there ? QStringLiteral("Not There") : s->free < 0 ? QStringLiteral("–") : core::fmt::size(s->free));
        room->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        if (known && !s->there) room->setToolTip(QStringLiteral("The server has no folder %1.").arg(f.path));
        else if (known && s->total > 0) room->setToolTip(QStringLiteral("%1 of %2 free on its drive").arg(core::fmt::size(s->free), core::fmt::size(s->total)));
        else room->setToolTip(QStringLiteral("Shown once the server has been looked at."));
        m_table->setItem(i, 0, path);
        m_table->setItem(i, 1, holds);
        m_table->setItem(i, 2, room);
    }
    updateButtons();
}

void MediaFoldersBox::updateButtons()
{
    const QString why = m_folders.isEmpty() ? QStringLiteral("There is no folder in the list yet.") : chosen() < 0 ? QStringLiteral("Choose a folder in the list first.") : QString();
    menus::setAvailable(m_edit, why.isEmpty(), why);
    menus::setAvailable(m_remove, why.isEmpty(), why);
}

void MediaFoldersBox::say(const QString& text, const QString& tone)
{
    m_state->setObjectName(tone.isEmpty() ? QStringLiteral("muted") : QString());
    m_state->setText(text);
    m_state->setVisible(!text.isEmpty());
    toned(m_state, tone);
}

void MediaFoldersBox::fillFound()
{
    while (QLayoutItem* i = m_rows->takeAt(0)) {
        if (i->widget()) {
            i->widget()->hide();
            i->widget()->deleteLater();
        }
        delete i;
    }
    const QList<mf::Found> all = mf::suggestions(m_seen, m_mapped, m_folders);
    for (const mf::Found& f : all) {
        auto* row = new QFrame;
        row->setObjectName(QStringLiteral("foundRow"));
        row->setStyleSheet(QStringLiteral("QFrame#foundRow { border: 1px solid %1; border-radius: 6px; }").arg(palette().color(QPalette::Mid).name()));
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(10, 6, 8, 6);
        auto* words = new QVBoxLayout;
        words->setSpacing(1);
        auto* path = new ElideLabel(Qt::ElideMiddle);
        path->setText(f.folder.path);
        path->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        auto* about = new ElideLabel;
        about->setObjectName(QStringLiteral("muted"));
        about->setText(f.folder.holds.isEmpty() ? f.about : f.about.isEmpty() ? mf::holdsText(f.folder.holds) : mf::holdsText(f.folder.holds) + QStringLiteral(": ") + f.about);
        about->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        words->addWidget(path);
        words->addWidget(about);
        h->addLayout(words, 1);
        auto* go = new QPushButton(QStringLiteral("Add"));
        go->setAutoDefault(false);
        go->setAccessibleName(QStringLiteral("Add %1").arg(f.folder.path));
        const QString no = mf::problem(f.folder.path, m_folders);
        menus::setAvailable(go, no.isEmpty(), no);
        connect(go, &QPushButton::clicked, this, [this, folder = f.folder] { add(folder); }, Qt::QueuedConnection);   // (its row goes)
        h->addWidget(go);
        m_rows->addWidget(row);
    }
    m_rows->addStretch();
    m_area->setVisible(!all.isEmpty());
    auto* v = static_cast<QVBoxLayout*>(layout());
    v->setStretch(v->count() - 1, all.isEmpty() ? 2 : 0);
    m_look->setText(m_looked ? QStringLiteral("Look Again") : QStringLiteral("Look for Folders"));
    menus::setAvailable(m_look, !m_looking, QStringLiteral("It is looking now."));
    if (m_looking) return say(QStringLiteral("Looking on the server…"));
    if (!m_looked) return say(QStringLiteral("Packrat can look for the folders with your films, shows and music, and for the ones Jellyfin uses."));
    QStringList away;
    for (const core::MediaFolder& f : m_folders)
        if (std::any_of(m_seen.cbegin(), m_seen.cend(), [&f](const mf::Seen& s) { return s.path == f.path && !s.there; })) away << f.path;
    if (!away.isEmpty()) return say(QStringLiteral("The server has no folder %1. Change or remove it in the list.").arg(away.join(QStringLiteral(" or "))), QStringLiteral("warn"));
    say(all.isEmpty() ? QStringLiteral("No other folders for films, shows or music.") : QString());
}

void MediaFoldersBox::showSeen(const QList<mf::Seen>& seen)
{
    m_seen = seen;
    m_looked = true;
    m_looking = false;
    const int row = chosen();
    fill();
    if (row >= 0) m_table->selectRow(row);
    fillFound();
}

void MediaFoldersBox::look(bool ask)
{
    const core::SshProfile p = server ? server() : core::SshProfile();
    if (m_looking) return;
    if (!p.isValid()) {
        if (ask) say(QStringLiteral("Type the server's address and user first."), QStringLiteral("err"));
        return;
    }
    if (!m_conn) m_conn = new SshConnection(this);
    const core::SshProfile& was = m_conn->profile();
    const bool same = m_conn->isOpen() && was.host == p.host && was.tailscaleHost == p.tailscaleHost && was.port == p.port && was.user == p.user && was.through == p.through;
    const int round = ++m_round;
    m_looking = true;
    fillFound();
    const auto read = [this, round] {
        QStringList paths;
        for (const core::MediaFolder& f : std::as_const(m_folders)) paths << f.path;
        struct Answer {
            QString error;
            QList<mf::Seen> seen;
            QList<mf::Library> libraries;
        };
        m_conn->run<Answer>([paths, libraries = m_libraries](core::SshSession& s) {
            Answer a;
            a.libraries = libraries;
            QByteArray out;
            int code = 0;
            QStringList all = paths;
            if (!libraries.isEmpty() && s.look(core::jelly::mountsCommand(), &out, nullptr, &code, &a.error)) {
                const QString mounts = QString::fromUtf8(out);        // Jellyfin in Docker has names of its own for them
                for (mf::Library& l : a.libraries)
                    for (QString& f : l.folders) {
                        if (const QString here = core::jelly::onServer(f, mounts); !here.isEmpty()) f = here;
                        f = mf::tidy(f);
                        if (!all.contains(f)) all << f;
                    }
            }
            a.error.clear();
            out.clear();
            if (s.look(mf::lookCommand(all, true), &out, nullptr, &code, &a.error)) a.error.clear();
            else if (a.error.isEmpty()) a.error = QStringLiteral("The server didn't answer.");
            a.seen = mf::parseLook(QString::fromUtf8(out));
            return a;
        }, [this, round](const Answer& a) {
            if (round != m_round) return;
            if (!a.error.isEmpty()) {
                m_looking = false;
                fillFound();
                return say(a.error, QStringLiteral("err"));
            }
            m_mapped = a.libraries;
            showSeen(a.seen);
        });
    };
    if (same) return read();
    const auto opened = [this, round, read](bool ok, const QString& error) {
        if (round != m_round) return;
        if (ok) return read();
        m_looking = false;
        fillFound();
        say(wasCancelled(error) ? QStringLiteral("Not connected, so nothing was looked at.") : error, wasCancelled(error) ? QString() : QStringLiteral("err"));
    };
    if (ask) connectServer(m_conn, p, window(), opened, set, false, secret ? secret() : QString());
    else connectQuietly(m_conn, p, opened);
}
