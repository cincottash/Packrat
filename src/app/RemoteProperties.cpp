#include "RemoteProperties.h"

#include "core/FileKinds.h"
#include "core/Format.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QStyle>
#include <QTabWidget>
#include <QVBoxLayout>

namespace {
QString sizeText(qint64 bytes)
{
    const QString exact = bytes == 1 ? QStringLiteral("1 byte") : QStringLiteral("%1 bytes").arg(QLocale::system().toString(bytes));
    return bytes < 1000 ? exact : QStringLiteral("%1 (%2)").arg(core::fmt::size(bytes), exact);
}

QString dateText(const QDateTime& d)
{
    const QLocale l = QLocale::system();
    return d.isValid() ? QStringLiteral("%1, %2").arg(l.toString(d.date(), QLocale::LongFormat), l.toString(d.time(), QLocale::ShortFormat)) : QString();
}

QLabel* muted(const QString& text)
{
    auto* l = new QLabel(text);
    l->setObjectName(QStringLiteral("muted"));
    return l;
}
}  // namespace

RemoteProperties::RemoteProperties(const QList<core::RemoteEntry>& items, const QString& folder, QWidget* parent)
    : QDialog(parent), m_items(items), m_folder(folder)
{
    const bool one = items.size() == 1;
    setWindowTitle(one ? QStringLiteral("%1 Properties").arg(items.first().name) : QStringLiteral("Properties of %1 Items").arg(items.size()));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(14, 14, 14, 14);
    v->setSpacing(12);
    m_tabs = new QTabWidget;
    v->addWidget(m_tabs, 1);

    // General: the words are the list's and the details pane's.
    auto* general = new QWidget;
    m_form = new QFormLayout(general);
    m_form->setContentsMargins(16, 16, 16, 16);
    m_form->setLabelAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_form->setHorizontalSpacing(22);
    m_form->setVerticalSpacing(9);
    int folders = 0;
    for (const core::RemoteEntry& e : items) folders += e.isDir;
    const int plain = int(items.size()) - folders;
    setRow(QStringLiteral("Name"), one ? items.first().name : QStringLiteral("%1 items").arg(items.size()));
    setRow(QStringLiteral("Type"), one ? (items.first().isLink ? QStringLiteral("%1 (link)").arg(core::files::kindWord(items.first())) : core::files::kindWord(items.first()))
                                       : plain == 0 ? QStringLiteral("Folders") : folders == 0 ? QStringLiteral("Files") : QStringLiteral("Files and Folders"));
    setRow(QStringLiteral("Where"), folder);
    setRow(QStringLiteral("Size"), QStringLiteral("Counting…"));
    setRow(QStringLiteral("Size on Disk"), QStringLiteral("Counting…"));
    if (folders > 0) setRow(QStringLiteral("Contains"), QStringLiteral("Counting…"));
    if (one) {
        setRow(QStringLiteral("Modified"), dateText(items.first().modified));
        setRow(QStringLiteral("Last Opened"), QString());
    }
    setRow(QStringLiteral("Drive"), QString());
    m_tabs->addTab(general, QStringLiteral("General"));

    // Permissions: who (and their name), and the three rights of each.
    auto* perm = new QWidget;
    auto* pv = new QVBoxLayout(perm);
    pv->setContentsMargins(16, 16, 16, 16);
    pv->setSpacing(12);
    auto* grid = new QGridLayout;
    grid->setHorizontalSpacing(14);
    grid->setVerticalSpacing(8);
    grid->setColumnStretch(1, 1);
    m_owner = new QLineEdit;
    m_group = new QLineEdit;
    m_owner->setAccessibleName(QStringLiteral("Owner"));
    m_group->setAccessibleName(QStringLiteral("Group"));
    m_owner->setToolTip(QStringLiteral("The user the item belongs to. Another one can be given only with the administrator's rights on the server."));
    m_group->setToolTip(QStringLiteral("The members of this group get the rights beside it."));
    const QString run = plain == 0 ? QStringLiteral("Open") : folders == 0 ? QStringLiteral("Run") : QStringLiteral("Run or Open");
    const QStringList heads{QStringLiteral("Read"), QStringLiteral("Write"), run};
    for (int c = 0; c < 3; ++c) {
        QLabel* head = muted(heads.at(c));
        head->setMinimumWidth(46);
        head->setAlignment(Qt::AlignCenter);
        grid->addWidget(head, 0, c + 2);
    }
    const QStringList rows = {QStringLiteral("Owner"), QStringLiteral("Group"), QStringLiteral("Others")};
    for (int r = 0; r < 3; ++r) {
        grid->addWidget(muted(rows.at(r)), r + 1, 0);
        for (int c = 0; c < 3; ++c) {
            auto* b = new QCheckBox;
            b->setAccessibleName(QStringLiteral("%1: %2").arg(rows.at(r), heads.at(c)));
            m_bits[r * 3 + c] = b;
            grid->addWidget(b, r + 1, c + 2, Qt::AlignCenter);
            connect(b, &QCheckBox::checkStateChanged, this, &RemoteProperties::updateModeText);
        }
    }
    grid->addWidget(m_owner, 1, 1);
    grid->addWidget(m_group, 2, 1);
    grid->addWidget(new QLabel(QStringLiteral("Everyone else")), 3, 1);
    grid->setRowMinimumHeight(3, m_owner->sizeHint().height());
    pv->addLayout(grid);
    m_modeText = muted({});
    m_modeText->setWordWrap(true);
    pv->addWidget(m_modeText);
    m_recursive = new QCheckBox(QStringLiteral("Apply to Everything Inside"));
    m_recursive->setToolTip(QStringLiteral("Every file and folder inside gets these rights too, and the owner and group if you change them. A file isn't made a program by a folder's Open."));
    m_recursive->setVisible(folders > 0);
    pv->addWidget(m_recursive);
    m_locked = muted({});
    m_locked->setWordWrap(true);
    m_locked->hide();
    pv->addWidget(m_locked);
    m_problem = new QLabel;
    m_problem->setObjectName(QStringLiteral("value"));
    m_problem->setProperty("tone", QStringLiteral("err"));
    m_problem->setWordWrap(true);
    m_problem->hide();
    pv->addWidget(m_problem);
    pv->addStretch();
    m_tabs->addTab(perm, QStringLiteral("Permissions"));
    perm->setEnabled(false);   // until the server has said what they are

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_ok = buttons->button(QDialogButtonBox::Ok);
    v->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &RemoteProperties::ok);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    for (QLineEdit* e : {m_owner, m_group}) connect(e, &QLineEdit::textEdited, m_problem, &QWidget::hide);
    resize(470, 420);
}

void RemoteProperties::setRow(const QString& field, const QString& value)
{
    if (QLabel* l = m_values.value(field)) {
        l->setText(value);
        return;
    }
    auto* l = new QLabel(value);
    l->setWordWrap(true);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_form->addRow(muted(field), l);
    m_values.insert(field, l);
}

QString RemoteProperties::shownValue(const QString& field) const
{
    const QLabel* l = m_values.value(field);
    return l ? l->text() : QString();
}

void RemoteProperties::setFailed(const QString& why)
{
    for (const QString& f : {QStringLiteral("Size"), QStringLiteral("Size on Disk"), QStringLiteral("Contains")})
        if (m_values.contains(f)) setRow(f, QStringLiteral("Unknown"));
    setRow(QStringLiteral("Problem"), why);
}

void RemoteProperties::setProps(const QList<core::remote::Props>& props)
{
    qint64 bytes = 0, disk = 0, files = 0, folders = 0;
    int ok = 0, closed = 0;
    m_all = 0777;
    m_none = 0777;
    bool sameOwner = true, sameGroup = true;
    for (const core::remote::Props& p : props) {
        if (!p.ok) continue;
        if (++ok == 1) {
            m_startOwner = p.owner;
            m_startGroup = p.group;
        }
        sameOwner = sameOwner && p.owner == m_startOwner;
        sameGroup = sameGroup && p.group == m_startGroup;
        m_all &= p.mode;
        m_none &= ~p.mode;
        closed += p.closed;
        bytes += p.bytes;
        disk += p.diskBytes;
        // A folder counts what's inside it; several items count themselves too.
        files += p.files + (props.size() > 1 && p.type != QLatin1String("directory") ? 1 : 0);
        folders += p.folders + (props.size() > 1 && p.type == QLatin1String("directory") ? 1 : 0);
    }
    if (ok == 0) {
        setFailed(QStringLiteral("The server didn't say (the item may be gone)."));
        return;
    }
    const QString cant = QStringLiteral("Unknown: you may not look into it");
    const bool unknown = closed > 0 && props.size() == 1;
    setRow(QStringLiteral("Size"), unknown ? cant : sizeText(bytes));
    setRow(QStringLiteral("Size on Disk"), unknown ? cant : sizeText(disk));
    QStringList inside;
    if (files > 0) inside << core::fmt::countOf(files, QStringLiteral("file"), QStringLiteral("files"));
    if (folders > 0) inside << core::fmt::countOf(folders, QStringLiteral("folder"), QStringLiteral("folders"));
    if (m_values.contains(QStringLiteral("Contains")))
        setRow(QStringLiteral("Contains"), unknown ? cant
                                                   : QStringLiteral("%1%2").arg(inside.isEmpty() ? QStringLiteral("Nothing") : inside.join(QStringLiteral(", ")),
                                                                                closed > 0 ? QStringLiteral(" (without those you may not look into)") : QString()));
    const core::remote::Props& first = props.first();
    if (props.size() == 1) {
        setRow(QStringLiteral("Modified"), dateText(first.modified));
        setRow(QStringLiteral("Last Opened"), dateText(first.accessed));
        if (!first.linkTarget.isEmpty()) setRow(QStringLiteral("Link To"), first.linkTarget);
    }
    if (first.freeBytes >= 0)
        setRow(QStringLiteral("Drive"), QStringLiteral("%1 free of %2 (%3)").arg(core::fmt::size(first.freeBytes), core::fmt::size(first.diskTotal), first.mountPoint));
    m_owner->setText(sameOwner ? m_startOwner : QString());
    m_group->setText(sameGroup ? m_startGroup : QString());
    const QString differ = QStringLiteral("Not the same for all");
    m_owner->setPlaceholderText(sameOwner ? QString() : differ);
    m_group->setPlaceholderText(sameGroup ? QString() : differ);
    if (!sameOwner) m_startOwner.clear();
    if (!sameGroup) m_startGroup.clear();
    for (int i = 0; i < 9; ++i) {
        const QSignalBlocker b(m_bits[i]);
        const int right = 0400 >> i;
        const bool mixed = !(m_all & right) && !(m_none & right);
        m_bits[i]->setTristate(mixed);
        m_bits[i]->setCheckState(mixed ? Qt::PartiallyChecked : m_all & right ? Qt::Checked : Qt::Unchecked);
    }
    updateModeText();
    m_tabs->widget(1)->setEnabled(true);
    m_loaded = true;
}

core::remote::Rights RemoteProperties::rights() const
{
    core::remote::Rights r;
    if (!m_loaded) return r;
    for (int i = 0; i < 9; ++i) {
        const int right = 0400 >> i;
        const Qt::CheckState now = m_bits[i]->checkState();
        if (now == Qt::PartiallyChecked) continue;   // they differ, and stay as they are
        const bool on = now == Qt::Checked;
        const bool before = on ? m_all & right : m_none & right;
        if (before && !recursive()) continue;        // what is inside can have other rights
        (on ? r.add : r.remove) |= right;
    }
    return r;
}

void RemoteProperties::updateModeText()
{
    int mode = 0;
    bool mixed = false;
    for (int i = 0; i < 9; ++i) {
        mixed = mixed || m_bits[i]->checkState() == Qt::PartiallyChecked;
        if (m_bits[i]->checkState() == Qt::Checked) mode |= 0400 >> i;
    }
    const bool dir = !m_items.isEmpty() && m_items.first().isDir;
    m_modeText->setText(mixed ? QStringLiteral("A dash: the %1 items differ there. Only what you change is changed.").arg(m_items.size())
                              : QStringLiteral("%1 (%2)%3").arg(core::remote::modeText(mode, dir), QString::number(mode, 8).rightJustified(3, QLatin1Char('0')),
                                                                m_items.size() > 1 ? QStringLiteral(" for all %1 items").arg(m_items.size()) : QString()));
}

void RemoteProperties::setReadOnly(const QString& why)
{
    m_locked->setText(why);
    m_locked->setVisible(!why.isEmpty());
    for (QCheckBox* b : m_bits) b->setEnabled(why.isEmpty());
    m_recursive->setEnabled(why.isEmpty());
    m_owner->setReadOnly(!why.isEmpty());   // its text can still be copied
    m_group->setReadOnly(!why.isEmpty());
}

void RemoteProperties::ok()
{
    if (!m_save || (rights().isEmpty() && !ownerChanged())) {
        accept();
        return;
    }
    m_problem->hide();
    m_ok->setEnabled(false);
    m_ok->setText(QStringLiteral("Saving…"));
    m_save();
}

void RemoteProperties::saved() { accept(); }

void RemoteProperties::notSaved(const QString& why)
{
    m_ok->setEnabled(true);
    m_ok->setText(QStringLiteral("OK"));
    m_tabs->setCurrentIndex(1);
    m_problem->setText(why);
    m_problem->show();
}

bool RemoteProperties::ownerChanged() const
{
    return m_loaded && ((!owner().isEmpty() && owner() != m_startOwner) || (!group().isEmpty() && group() != m_startGroup));
}
QString RemoteProperties::owner() const { return m_owner->text().trimmed(); }
QString RemoteProperties::group() const { return m_group->text().trimmed(); }
bool RemoteProperties::recursive() const { return !m_recursive->isHidden() && m_recursive->isChecked(); }
