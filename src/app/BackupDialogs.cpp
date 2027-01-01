#include "BackupDialogs.h"

#include "BackupParts.h"
#include "DashParts.h"
#include "FileIcons.h"
#include "FilesChrome.h"
#include "LibraryCheckParts.h"
#include "ListTable.h"
#include "Net.h"
#include "PageTable.h"
#include "ScrollArea.h"
#include "Settings.h"
#include "SpaceLists.h"
#include "SshConnection.h"
#include "Themes.h"
#include "core/Format.h"
#include "core/SealedBox.h"
#include "core/SetupServer.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QStandardItemModel>
#include <QThreadPool>
#include <QTime>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

using namespace core::backup;
namespace fmt = core::fmt;

namespace backupdialogs {

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }

// The green box: what happens before anything is changed.
class SafeBox : public QFrame {
public:
    explicit SafeBox(const QString& text)
    {
        auto* h = new QHBoxLayout(this);
        h->setContentsMargins(46, 12, 14, 12);
        auto* l = new QLabel(text);
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        h->addWidget(l);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const themes::Theme* t = themes::now();
        const QColor ink = t ? QColor(t->c(q("ok"))) : dash::tone(palette(), q("ok")), ground = t ? QColor(t->c(q("ok_bg"))) : palette().color(QPalette::Midlight);
        const QColor card = t ? QColor(t->c(q("card"))) : palette().color(QPalette::Window);
        const auto mix = [](const QColor& a, const QColor& b, double share) {
            return QColor::fromRgbF(float(a.redF() * share + b.redF() * (1 - share)), float(a.greenF() * share + b.greenF() * (1 - share)), float(a.blueF() * share + b.blueF() * (1 - share)));
        };
        p.setPen(QPen(mix(ink, card, 0.35), 1));
        p.setBrush(mix(ground, card, 0.6));
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 7, 7);
        icons::paint(&p, q("shield"), QRectF(15, height() / 2.0 - 9, 18, 18), ink);
    }
};

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Restore

RestoreDialog::RestoreDialog(std::shared_ptr<BackupRunner::Plan> plan, const QString& server, const QStringList& chosen, const QHash<QString, QByteArray>& whole, Settings& s, QWidget* parent)
    : AskDialog(q("Restore From %1?").arg(dayText(plan->from.manifest.made, plan->now.manifest.made)), q("Restore"), parent), m_plan(std::move(plan)), m_whole(whole)
{
    say(q("This is everything that would change on %1. Files without a tick stay as they are.").arg(server));
    m_table = pagetable::table(this, {QString(), q("File"), q("On the Server Now"), q("After")}, &m_model);
    m_table->setObjectName(q("restoreFiles"));
    m_table->setAccessibleName(q("Files to Restore"));
    m_table->setItemDelegate(new backupparts::ToneCell(m_table));
    m_table->setItemDelegateForColumn(0, new spacelist::TickCell(m_table));
    m_table->verticalHeader()->setDefaultSectionSize(34);
    m_table->setTabKeyNavigation(false);
    for (const Row& r : std::as_const(m_plan->rows)) {
        const File& f = r.pair.file();
        const bool ticked = r.possible && chosen.contains(f.path);
        auto* box = new QStandardItem;
        box->setData(ticked ? Qt::Checked : Qt::Unchecked, Qt::CheckStateRole);
        box->setEnabled(r.possible);
        box->setData(f.path, pagetable::kIdRole);
        auto* name = pagetable::cell(f.name.isEmpty() ? f.path : f.name);
        QString tip = f.path;
        if (!r.possible) tip += QLatin1Char('\n') + r.whyNot;
        else if (r.pair.state == State::Changed && r.hasPasswords) tip += q("\nThe file as it is now has passwords, which a backup leaves out. So it stays beside the new one, under another name.");
        const QString day = r.pair.now.changed.isValid() ? dayText(r.pair.now.changed, m_plan->now.manifest.made) : QString();
        const QString now = r.pair.state == State::Gone ? q("Gone") : r.pair.state == State::New ? q("New since then") : r.pair.state == State::Unknown ? q("Can't be read") : day.isEmpty() ? q("Changed") : day.contains(q(" at ")) ? q("Changed at %1").arg(day.section(q(" at "), 1)) : q("Changed %1").arg(day);   // (today)
        auto* there = pagetable::cell(now);
        there->setData(q("muted"), pagetable::kToneRole);
        QList<QStandardItem*> row{box, name, there, pagetable::cell({})};
        for (QStandardItem* i : std::as_const(row)) i->setToolTip(tip);
        m_model->appendRow(row);
    }
    ListColumns c;
    c.key = q("backup_restore");
    c.widths = {38, 300, 210, 230};
    c.least = {0, 150, 110, 120};
    c.fill = 1;
    c.fillMin = 170;
    c.minWidth = 38;
    c.sortColumn = -1;
    m_table->setColumns(c, &s.listStates[c.key], &s.tablesKeepWidths);
    m_table->setSortingEnabled(false);          // the changed ones first, as in the list of the page
    m_all = new librarycheck::AllBox(m_table->horizontalHeader());
    m_all->setTristate(true);
    m_all->setFocusPolicy(Qt::NoFocus);
    m_all->setAccessibleName(q("Tick All"));
    m_all->setCursor(Qt::ArrowCursor);
    const auto place = [this] {
        QHeaderView* h = m_table->horizontalHeader();
        const QSize z = m_all->sizeHint();
        m_all->setGeometry(h->sectionViewportPosition(0) + 9, (h->height() - z.height()) / 2, qMin(z.width(), 20), z.height());
        m_all->raise();
    };
    connect(m_table->horizontalHeader(), &QHeaderView::sectionResized, this, place);
    connect(m_table->horizontalHeader(), &QHeaderView::sectionMoved, this, place);
    connect(m_table->horizontalHeader(), &QHeaderView::geometriesChanged, this, place);
    connect(m_table->horizontalScrollBar(), &QScrollBar::valueChanged, this, place);
    connect(m_all, &QCheckBox::clicked, this, [this] {
        const bool on = m_all->checkState() == Qt::Checked;
        for (int r = 0; r < m_model->rowCount(); ++r) tick(r, on);
        refresh();
    });
    m_table->viewport()->installEventFilter(this);
    m_table->installEventFilter(this);
    body()->addWidget(m_table, 1);
    if (m_plan->rows.isEmpty()) {
        auto* none = new pagetable::EmptyText(m_table);
        none->show(q("Nothing Differs\nEvery file on the server is as it was at this backup."), true);
    }

    auto* h = new QHBoxLayout;
    h->setSpacing(12);
    auto* label = new QLabel(q("Containers"));
    m_containers = new QComboBox;
    m_containers->addItem(q("Leave Them as They Are"));
    m_containers->addItem(q("Start Them Again Afterwards"));
    m_containers->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_containers->setMinimumContentsLength(28);
    label->setBuddy(m_containers);
    m_names = new QLabel;
    m_names->setObjectName(q("muted"));
    m_names->setTextFormat(Qt::PlainText);
    m_names->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    h->addWidget(label);
    h->addWidget(m_containers);
    h->addWidget(m_names, 1);
    body()->addSpacing(2);
    body()->addLayout(h);
    body()->addSpacing(2);
    body()->addWidget(new SafeBox(q("A backup of how it is now is made first, so this can be taken back.")));
    if (std::any_of(m_plan->rows.cbegin(), m_plan->rows.cend(), [](const Row& r) { return r.possible && r.pair.state == State::Changed && r.hasPasswords; }))
        say(q("Backups leave passwords out. So an old file that has some also stays beside the new one, under another name."), true);

    const int row = m_table->verticalHeader()->defaultSectionSize(), room = parent ? parent->window()->height() - 380 : 500;
    const int rows = qBound(3, qMin(int(m_plan->rows.size()), room / row), 10);
    m_table->setMinimumHeight(rows * row + m_table->horizontalHeader()->sizeHint().height() + 8);
    m_table->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    resize(qMin(760, parent ? int(parent->window()->width() * 0.92) : 760), minimumSizeHint().height());
    refresh();
}

int RestoreDialog::missing(const Row& r) const { return m_whole.contains(r.pair.then.path) ? 0 : int(r.toType.size()); }

bool RestoreDialog::isTicked(int row) const { return m_model->item(row, 0)->data(Qt::CheckStateRole).toInt() == Qt::Checked; }

void RestoreDialog::tick(int row, bool on)
{
    if (row < 0 || row >= m_plan->rows.size() || !m_plan->rows.at(row).possible) return;
    m_model->item(row, 0)->setData(on ? Qt::Checked : Qt::Unchecked, Qt::CheckStateRole);
}

QStringList RestoreDialog::ticked() const
{
    QStringList l;
    for (int r = 0; r < m_model->rowCount(); ++r)
        if (isTicked(r)) l << m_plan->rows.at(r).pair.then.path;
    return l;
}

bool RestoreDialog::startAgain() const { return m_containers->isEnabled() && m_containers->currentIndex() == 1; }

QList<QPair<Row, QList<int>>> RestoreDialog::toType() const
{
    QList<QPair<Row, QList<int>>> l;
    for (int i = 0; i < m_model->rowCount(); ++i)
        if (const Row& r = m_plan->rows.at(i); isTicked(i) && missing(r)) l << qMakePair(r, r.toType);
    return l;
}

void RestoreDialog::refresh()
{
    const QString then = dayText(m_plan->from.manifest.made, m_plan->now.manifest.made);
    int replaced = 0, back = 0, can = 0;
    for (int i = 0; i < m_model->rowCount(); ++i) {
        const Row& r = m_plan->rows.at(i);
        const bool on = isTicked(i);
        can += r.possible;
        QString after = q("Stays as it is");
        if (on) {
            r.pair.state == State::Gone ? ++back : ++replaced;
            after = r.pair.state == State::Gone ? q("Put back") : q("As on %1").arg(then);
            if (const int n = missing(r)) after += q(", %1 to type").arg(fmt::countOf(n, q("password"), q("passwords")));
        }
        m_model->item(i, 3)->setText(after);
        m_model->item(i, 3)->setData(on ? QString() : q("muted"), pagetable::kToneRole);
    }
    const int on = replaced + back;
    m_all->setCheckState(!on ? Qt::Unchecked : on < can ? Qt::PartiallyChecked : Qt::Checked);
    m_all->setEnabled(can > 0);
    m_all->setToolTip(!can ? q("There is nothing here that can be ticked.") : on == can ? q("Takes all ticks off.") : q("Ticks every file that can be restored."));

    QStringList names;
    for (const core::docker::Stack& s : stacksOf(ticked(), m_plan->from.manifest, m_plan->now.docker)) names << s.name;
    m_containers->setEnabled(!names.isEmpty());
    m_containers->setToolTip(!names.isEmpty() ? q("Started again with Docker Compose, once its files were checked. Until then they run on with the old files.")
                             : !on            ? q("Tick a file first.")
                                              : q("The ticked files belong to no containers."));
    m_containers->setItemText(1, names.size() > 1 ? q("Start %1 of Them Again Afterwards").arg(names.size()) : q("Start It Again Afterwards"));
    m_containers->setItemText(0, names.size() == 1 ? q("Leave It as It Is") : q("Leave Them as They Are"));
    m_names->setText(names.join(q(", ")));
    m_names->setToolTip(names.join(q(", ")));

    QStringList sum;
    if (replaced) sum << q("%1 replaced").arg(fmt::countOf(replaced, q("file"), q("files")));
    if (back) sum << (replaced ? q("%1 put back").arg(fmt::count(back)) : q("%1 put back").arg(fmt::countOf(back, q("file"), q("files"))));
    sum << (on ? q("nothing deleted") : QString());
    m_sum = on ? sum.join(q(", ")) : can ? q("Nothing is ticked yet.") : QString();
    setFoot(m_sum);
    okButton()->setText(on ? q("Restore %1").arg(fmt::countOf(on, q("File"), q("Files"))) : q("Restore"));
    setReady(on > 0, can ? q("Tick the files to restore first.") : q("There is nothing that can be restored."));
}

bool RestoreDialog::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_table->viewport() && (e->type() == QEvent::MouseButtonPress || e->type() == QEvent::MouseButtonDblClick)) {
        auto* m = static_cast<QMouseEvent*>(e);
        const QModelIndex i = m_table->indexAt(m->position().toPoint());
        if (m->button() == Qt::LeftButton && i.isValid() && i.column() == 0) {
            tick(i.row(), !isTicked(i.row()));
            refresh();
            return true;
        }
    }
    if (o == m_table && e->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Space) {
        const QModelIndexList rows = m_table->selectionModel()->selectedRows();
        const bool all = std::all_of(rows.cbegin(), rows.cend(), [this](const QModelIndex& i) { return isTicked(i.row()) || !m_plan->rows.at(i.row()).possible; });
        for (const QModelIndex& i : rows) tick(i.row(), !all);
        refresh();
        return true;
    }
    return AskDialog::eventFilter(o, e);
}

// ---------------------------------------------------------------------------------------------------------------
// The passwords for it

PasswordsDialog::PasswordsDialog(const QList<QPair<Row, QList<int>>>& missing, const QString& okText, bool hasLocked, QWidget* parent) : AskDialog(q("Passwords to Type"), okText, parent)
{
    say(q("A backup leaves passwords out, and the server doesn't have these any more. They are written into the files and kept nowhere else."));
    if (hasLocked) {
        auto* h = new QHBoxLayout;
        m_locked = new QPushButton(q("Use the Backup Password…"));
        m_locked->setToolTip(q("This backup has them in its locked part, Passwords and Keys. The backup password opens it."));
        h->addWidget(m_locked);
        h->addStretch();
        body()->addLayout(h);
    }
    auto* in = new QWidget;
    auto* f = new QFormLayout(in);
    f->setContentsMargins(0, 0, 10, 0);
    f->setHorizontalSpacing(12);
    f->setVerticalSpacing(4);
    f->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    for (const auto& [row, places] : missing)
        for (const int n : places) {
            Field one;
            one.file = row.pair.then;
            one.n = n;
            one.edit = new QLineEdit;
            one.edit->setEchoMode(QLineEdit::Password);
            const QString key = one.file.left.at(n).key;
            one.edit->setAccessibleName(key);
            one.line = AskDialog::row(f, key, one.edit, one.file.name);
            connect(one.edit, &QLineEdit::textChanged, this, &PasswordsDialog::check);
            m_fields << one;
        }
    auto* area = new ScrollArea;
    area->setFrameShape(QFrame::NoFrame);
    area->setWidgetResizable(true);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    area->setWidget(in);
    area->viewport()->setAutoFillBackground(false);
    in->setAutoFillBackground(false);
    area->setMinimumHeight(qMin(in->sizeHint().height(), qMax(140, (parent ? parent->window()->height() : 700) - 330)) + 2);
    body()->addWidget(area, 1);
    auto* show = new QCheckBox(q("Show Passwords"));
    connect(show, &QCheckBox::toggled, this, [this](bool on) {
        for (const Field& one : std::as_const(m_fields)) one.edit->setEchoMode(on ? QLineEdit::Normal : QLineEdit::Password);
    });
    body()->addWidget(show);
    resize(qMin(520, parent ? int(parent->window()->width() * 0.92) : 520), minimumSizeHint().height());
    check();
}

void PasswordsDialog::check()
{
    bool all = true;
    QString bad;
    for (const Field& one : std::as_const(m_fields)) {
        const QString t = one.edit->text();
        QString why;
        const bool fine = !t.isEmpty() && core::secrettext::write(t, one.file.left.at(one.n), core::secrettext::kindOf(one.file.path), one.file.part == kDocker, &why);
        AskDialog::setHint(one.line, t.isEmpty() || fine ? one.file.name : why, !t.isEmpty() && !fine);
        if (!t.isEmpty() && !fine && bad.isEmpty()) bad = why;
        all = all && fine;
    }
    setReady(all, bad.isEmpty() ? (m_fields.size() == 1 ? q("Type the password first.") : q("Type all of the passwords first.")) : bad);
}

QHash<QString, QHash<int, QString>> PasswordsDialog::typed() const
{
    QHash<QString, QHash<int, QString>> l;
    for (const Field& one : m_fields) l[one.file.path].insert(one.n, one.edit->text());
    return l;
}

// ---------------------------------------------------------------------------------------------------------------
// The backup password

std::optional<NewPassword> newPassword(QWidget* parent, bool another)
{
    AskDialog d(another ? q("Change Backup Password") : q("Set Backup Password"), another ? q("Change Password") : q("Set Password"), parent);
    d.setAttribute(Qt::WA_DeleteOnClose, false);              // it lives here
    d.say(q("With it, passwords and keys go into the backup too, in a part of their own that is locked. Without this password nobody can open that part, and Packrat can't bring it back."));
    if (another) d.say(q("The backups made before keep the password they were made with."), true);
    QFormLayout* f = d.form();
    auto *one = new QLineEdit, *two = new QLineEdit;
    for (QLineEdit* e : {one, two}) e->setEchoMode(QLineEdit::Password);
    const QString least = q("At least 8 characters. A few words are easy to remember and hard to guess.");
    QLabel* under = d.row(f, q("Password"), one, least);
    QLabel* again = d.row(f, q("Repeat"), two);
    auto* keep = new QCheckBox(q("Keep It in %1").arg(secrets::where()));
    keep->setChecked(false);
    keep->setToolTip(q("Without this, Packrat asks for it again after its next start, and backups made automatically leave this part out until then."));
    d.body()->addWidget(keep);
    d.say(q("Without this, it has to be set again after the next start, before this part goes in."), true);
    const auto check = [&] {
        const QString a = one->text(), b = two->text();
        const bool small = a.size() < 8, other = a != b;
        AskDialog::setHint(under, !a.isEmpty() && small && !b.isEmpty() ? q("That is too short: at least 8 characters.") : least, !a.isEmpty() && small && !b.isEmpty());
        AskDialog::setHint(again, !b.isEmpty() && other && !a.startsWith(b) ? q("The two aren't the same.") : QString(), !b.isEmpty() && other && !a.startsWith(b));
        d.setReady(!small && !other, small ? q("Type a password of at least 8 characters first.") : b.isEmpty() ? q("Type it a second time first.") : q("The two aren't the same."));
    };
    QObject::connect(one, &QLineEdit::textChanged, &d, check);
    QObject::connect(two, &QLineEdit::textChanged, &d, check);
    check();
    if (d.exec() != QDialog::Accepted) return std::nullopt;
    return NewPassword{one->text(), keep->isChecked()};
}

void unlock(QWidget* parent, const QByteArray& locked, const QString& about, std::function<void(const QByteArray&, const QString&)> then)
{
    auto* d = new AskDialog(q("Open Passwords and Keys"), q("Open"), parent);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->say(about);
    auto* e = new QLineEdit;
    e->setEchoMode(QLineEdit::Password);
    d->over(q("Backup Password"), e);
    d->setBusyText(q("Opening…"));
    d->setReady(false, q("Type the backup password first."));
    QObject::connect(e, &QLineEdit::textChanged, d, [d, e] {
        d->hint({});
        d->setReady(!e->text().isEmpty(), q("Type the backup password first."));
    });
    auto got = std::make_shared<QByteArray>();
    d->setWork([e, locked, got, d](Tailnet::Done done) {
        const QString password = e->text();
        // (To make a key of the password takes a moment on purpose: guessing is slow that way.)
        QThreadPool::globalInstance()->start([locked, password, got, done, self = QPointer<AskDialog>(d)] {
            auto contents = std::make_shared<QByteArray>();
            const core::sealed::Answer a = core::sealed::open(locked, password, contents.get());
            QMetaObject::invokeMethod(qApp, [a, contents, got, done, self] {
                if (!self) return;
                *got = *contents;
                done(a == core::sealed::Answer::Open, core::sealed::textOf(a));
            }, Qt::QueuedConnection);
        });
    });
    QObject::connect(d, &QDialog::accepted, parent, [got, e, then] { then(*got, e->text()); });
    d->open();
}

// ---------------------------------------------------------------------------------------------------------------
// Another time

std::optional<When> otherTime(QWidget* parent, const When& now)
{
    AskDialog d(q("Another Time"), q("Set"), parent);
    d.setAttribute(Qt::WA_DeleteOnClose, false);              // it lives here
    d.say(q("Packrat makes a backup at this time while it runs, also from its icon beside the clock. One that was missed is made at the next start."));
    QFormLayout* f = d.form();
    auto *day = new QComboBox, *at = new QComboBox;
    day->addItem(q("Every Day"), 0);
    for (int i = 1; i <= 7; ++i) day->addItem(q("Every %1").arg(QLocale(QLocale::English).dayName(i)), i);
    day->setCurrentIndex(qMax(0, day->findData(now.byHand() ? 7 : now.day)));
    for (int m = 0; m < 24 * 60; m += 30) {
        const QTime t = QTime(0, 0).addSecs(m * 60);
        const When w{0, t};
        at->addItem(textOf(w).section(q(" at "), 1), t);       // (written as everywhere on the page)
    }
    if (at->findData(now.at) < 0) at->insertItem(0, textOf(When{0, now.at}).section(q(" at "), 1), now.at);
    at->setCurrentIndex(at->findData(now.at));
    at->setMaxVisibleItems(14);
    f->addRow(q("Day"), day);
    f->addRow(q("Time"), at);
    day->setFocus();
    if (d.exec() != QDialog::Accepted) return std::nullopt;
    return When{day->currentData().toInt(), at->currentData().toTime()};
}

// ---------------------------------------------------------------------------------------------------------------
// More files

FilesDialog::FilesDialog(SshConnection* conn, const QString& start, const QStringList& added, const QStringList& itself, QWidget* parent)
    : AskDialog(q("More Files on the Server"), q("Use These Files"), parent), m_conn(conn), m_paths(added), m_itself(itself.cbegin(), itself.cend())
{
    say(q("Tick what goes into the backup as well: config files, scripts, notes. Each one can have up to %1 MB.").arg(kMostOfOne / 1024 / 1024));
    auto* row = new QHBoxLayout;
    row->setSpacing(6);
    m_up = new ToolIcon(q("up"), q("Folder Above"));
    m_path = new QLineEdit;
    m_path->setAccessibleName(q("Folder"));
    m_path->setToolTip(q("The folder shown below. Enter opens the one typed here."));
    row->addWidget(m_up);
    row->addWidget(m_path, 1);
    body()->addLayout(row);
    m_list = new QListWidget;
    m_list->setObjectName(q("serverFiles"));
    m_list->setAccessibleName(q("Files in This Folder"));
    m_list->setMinimumHeight(150);
    body()->addWidget(m_list, 3);
    m_empty = new pagetable::EmptyText(m_list);
    auto* label = new QLabel(q("Added Files"));
    m_chosen = new QListWidget;
    m_chosen->setObjectName(q("addedFiles"));
    m_chosen->setAccessibleName(q("Added Files"));
    m_chosen->setMinimumHeight(74);
    m_chosen->setSelectionMode(QAbstractItemView::ExtendedSelection);
    label->setBuddy(m_chosen);
    m_none = new pagetable::EmptyText(m_chosen);
    m_remove = new QPushButton(q("Remove"));
    m_remove->setToolTip(q("They don't go into the backup any more. Nothing changes on the server."));
    auto* top = new QHBoxLayout;
    top->addWidget(label);
    top->addStretch();
    top->addWidget(m_remove);
    body()->addLayout(top);
    body()->addWidget(m_chosen, 1);
    connect(m_up, &QToolButton::clicked, this, [this] { look(core::parentRemote(m_now)); });
    // (Enter in the field opens the folder: it isn't the window's button then.)
    m_path->installEventFilter(this);
    connect(m_list, &QListWidget::itemActivated, this, [this](QListWidgetItem* i) {
        if (i->data(Qt::UserRole + 1).toBool()) look(i->data(Qt::UserRole).toString());
    });
    connect(m_list, &QListWidget::itemChanged, this, [this](QListWidgetItem* i) {
        if (!m_filling) set(i->data(Qt::UserRole).toString(), i->checkState() == Qt::Checked);
    });
    const auto remove = [this] {
        for (const QListWidgetItem* i : m_chosen->selectedItems()) m_paths.removeAll(i->text());
        fill();
    };
    connect(m_remove, &QPushButton::clicked, this, remove);
    auto* del = new QShortcut(QKeySequence::Delete, m_chosen, nullptr, nullptr, Qt::WidgetShortcut);
    connect(del, &QShortcut::activated, this, remove);
    connect(m_chosen, &QListWidget::itemSelectionChanged, this, [this] {
        m_remove->setEnabled(!m_chosen->selectedItems().isEmpty());
        m_remove->setToolTip(m_remove->isEnabled() ? q("They don't go into the backup any more. Nothing changes on the server.") : q("Choose a file in this list first."));
    });
    resize(qMin(560, parent ? int(parent->window()->width() * 0.92) : 560), qMin(600, parent ? int(parent->window()->height() * 0.92) : 600));
    fill();
    look(start);
}

bool FilesDialog::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_path && e->type() == QEvent::KeyPress)
        if (const int key = static_cast<QKeyEvent*>(e)->key(); key == Qt::Key_Return || key == Qt::Key_Enter) {
            look(m_path->text().trimmed());
            return true;
        }
    return AskDialog::eventFilter(o, e);
}

void FilesDialog::set(const QString& path, bool on)
{
    if (on == m_paths.contains(path)) return;
    if (on) m_paths << path;
    else m_paths.removeAll(path);
    fill();
}

void FilesDialog::look(const QString& path)
{
    if (!path.startsWith(QLatin1Char('/')) || !m_conn) return;
    struct Found {
        bool ok = false;
        QString error;
        QList<core::RemoteEntry> in;
    };
    m_conn->run<Found>([path](core::SshSession& s) {
        Found f;
        f.ok = s.list(path, &f.in, &f.error);
        return f;
    }, [self = QPointer<FilesDialog>(this), path](const Found& f) {
        if (!self) return;
        if (!f.ok) {
            self->m_in.clear();
            self->fill();
            self->m_empty->show(q("Couldn't Open This Folder\n%1").arg(f.error), true);
            return;
        }
        self->m_now = path.size() > 1 && path.endsWith(QLatin1Char('/')) ? path.chopped(1) : path;
        self->m_path->setText(self->m_now);
        self->m_in = f.in;
        std::sort(self->m_in.begin(), self->m_in.end(), [](const auto& a, const auto& b) { return a.isDir != b.isDir ? a.isDir : a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
        self->fill();
        self->m_list->scrollToTop();
    });
}

void FilesDialog::fill()
{
    m_filling = true;
    const int at = m_list->verticalScrollBar()->value(), row = m_list->currentRow();
    m_list->clear();
    for (const core::RemoteEntry& e : std::as_const(m_in)) {
        const QString path = (m_now == QLatin1String("/") ? QString() : m_now) + QLatin1Char('/') + e.name;
        auto* i = new QListWidgetItem(PopMenu::picture(e.isDir ? q("folder") : q("text")), e.isDir ? e.name : q("%1, %2").arg(e.name, fmt::size(e.size)), m_list);
        i->setData(Qt::UserRole, path);
        i->setData(Qt::UserRole + 1, e.isDir);
        if (e.isDir) continue;
        const bool itself = m_itself.contains(path), added = m_paths.contains(path);
        const QString no = itself ? q("It goes in automatically.") : e.broken ? q("It points to a file that isn't there.") : whyNot(e.name, e.size);
        Qt::ItemFlags flags = Qt::ItemIsSelectable | Qt::ItemIsUserCheckable;
        if (no.isEmpty() || added) flags |= Qt::ItemIsEnabled;
        i->setFlags(flags);
        i->setCheckState(itself || added ? Qt::Checked : Qt::Unchecked);
        i->setToolTip(no);
    }
    m_list->setCurrentRow(row);
    m_list->verticalScrollBar()->setValue(at);
    m_up->setEnabled(m_now != QLatin1String("/"));
    m_empty->show(q("There is nothing in here."), m_in.isEmpty());
    m_chosen->clear();
    for (const QString& p : std::as_const(m_paths)) m_chosen->addItem(p);
    m_none->show(q("Files that are ticked above are listed here."), m_paths.isEmpty());
    m_remove->setEnabled(false);
    m_remove->setToolTip(q("Choose a file in this list first."));
    m_filling = false;
}

}  // namespace backupdialogs
