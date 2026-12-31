#include "ConflictDialog.h"

#include "FileIcons.h"
#include "core/FileKinds.h"
#include "core/Format.h"

#include <QCheckBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

namespace files = core::files;

ConflictDialog::ConflictDialog(const QList<Clash>& clashes, const QString& in, const QString& from, bool trash, QWidget* parent) : QDialog(parent), m_clashes(clashes), m_in(in), m_trash(trash)
{
    setWindowTitle(QStringLiteral("Already There"));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 16);
    v->setSpacing(12);
    m_head = new QLabel;
    m_head->setObjectName(QStringLiteral("detailsName"));
    m_head->setTextFormat(Qt::PlainText);
    m_head->setWordWrap(true);
    v->addWidget(m_head);
    auto* both = new QHBoxLayout;
    both->setSpacing(12);
    both->addWidget(side(QStringLiteral("In %1").arg(in), &m_there), 1);
    both->addWidget(side(QStringLiteral("From %1").arg(from), &m_coming), 1);
    v->addLayout(both);
    m_note = new QLabel;
    m_note->setObjectName(QStringLiteral("muted"));
    m_note->setTextFormat(Qt::PlainText);
    m_note->setWordWrap(true);
    v->addWidget(m_note);
    m_gone = new QLabel;
    m_gone->setTextFormat(Qt::PlainText);
    m_gone->setWordWrap(true);
    if (!trash) m_gone->setProperty("tone", QStringLiteral("warn"));
    else m_gone->setObjectName(QStringLiteral("muted"));
    v->addWidget(m_gone);
    m_all = new QCheckBox;
    v->addWidget(m_all);
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    row->addStretch(1);
    m_both = new QPushButton(QStringLiteral("Keep Both"));
    m_both->setObjectName(QStringLiteral("primary"));
    m_both->setDefault(true);                                   // Enter: nothing is lost
    m_replace = new QPushButton;
    m_skip = new QPushButton(QStringLiteral("Skip"));
    m_skip->setToolTip(QStringLiteral("The one that is there stays as it is; this one isn't put there."));
    auto* cancel = new QPushButton(QStringLiteral("Cancel"));
    cancel->setToolTip(QStringLiteral("Nothing is copied or moved."));
    for (QPushButton* b : {m_both, m_replace, m_skip, cancel}) {
        if (b != m_both) b->setAutoDefault(false);
        row->addWidget(b);
    }
    v->addSpacing(2);
    v->addLayout(row);
    connect(m_both, &QPushButton::clicked, this, [this] { take(Answer::KeepBoth); });
    connect(m_replace, &QPushButton::clicked, this, [this] { take(Answer::Replace); });
    connect(m_skip, &QPushButton::clicked, this, [this] { take(Answer::Skip); });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    setMinimumWidth(560);
    show(0);
    m_both->setFocus();
}

QWidget* ConflictDialog::side(const QString& title, Side* s)
{
    auto* card = new QFrame;
    card->setObjectName(QStringLiteral("card"));
    auto* v = new QVBoxLayout(card);
    v->setContentsMargins(14, 11, 14, 12);
    v->setSpacing(7);
    auto* t = new QLabel(title);
    t->setObjectName(QStringLiteral("cardTitle"));
    t->setTextFormat(Qt::PlainText);
    v->addWidget(t);
    auto* row = new QHBoxLayout;
    row->setSpacing(10);
    s->icon = new QLabel;
    s->icon->setFixedSize(26, 26);
    s->size = new QLabel;
    s->size->setObjectName(QStringLiteral("value"));
    s->when = new QLabel;
    s->when->setObjectName(QStringLiteral("muted"));
    s->mark = new QLabel;
    s->mark->setObjectName(QStringLiteral("smallPill"));
    s->mark->setProperty("tone", QStringLiteral("ok"));
    auto* words = new QVBoxLayout;
    words->setSpacing(2);
    words->addWidget(s->size);
    words->addWidget(s->when);
    row->addWidget(s->icon, 0, Qt::AlignVCenter);
    row->addLayout(words, 1);
    row->addWidget(s->mark, 0, Qt::AlignVCenter);
    v->addLayout(row);
    return card;
}

void ConflictDialog::show(int i)
{
    m_at = i;
    const Clash& c = m_clashes.at(i);
    const QString name = c.there.name.section(QLatin1Char('/'), -1);
    m_head->setText(QStringLiteral("%1 is already in %2").arg(name, m_in));
    const bool merge = c.there.isDir && c.coming.isDir;
    const auto fill = [this](Side& s, const core::RemoteEntry& e, bool newer) {
        const files::Kind k = files::kindOf(e);
        s.icon->setPixmap(icons::pixmap(icons::nameOf(k), icons::colorOf(k, palette()), 26, devicePixelRatioF()));
        s.size->setText(e.isDir ? QStringLiteral("Folder") : core::fmt::size(e.size));
        s.when->setText(e.modified.isValid() ? core::fmt::moment(e.modified) : QString());
        s.mark->setText(QStringLiteral("Newer"));
        QSizePolicy p = s.mark->sizePolicy();
        p.setRetainSizeWhenHidden(true);
        s.mark->setSizePolicy(p);
        s.mark->setVisible(newer);
    };
    const bool dates = c.there.modified.isValid() && c.coming.modified.isValid();
    fill(m_there, c.there, dates && c.there.modified > c.coming.modified);
    fill(m_coming, c.coming, dates && c.coming.modified > c.there.modified);
    m_replace->setText(merge ? QStringLiteral("Merge") : QStringLiteral("Replace"));
    m_replace->setToolTip(merge ? QStringLiteral("The new files go into the folder that is there. What is in both is replaced by the new one%1.").arg(m_trash ? QStringLiteral("; the old one goes to the Trash") : QString())
                                : m_trash ? QStringLiteral("The new one takes the place of the one that is there, which goes to the Trash.") : QStringLiteral("The new one takes the place of the one that is there."));
    const bool same = !c.there.isDir && !c.coming.isDir && c.there.size == c.coming.size && dates && c.there.modified == c.coming.modified;
    m_note->setText((same ? QStringLiteral("They have the same size and date. ") : QString()) + QStringLiteral("Keep Both calls the new one “%1”.").arg(c.keepName));
    m_gone->setText(merge ? m_trash ? QStringLiteral("Merge puts the new files into the folder that is there. Of a file that is in both, the old one goes to the Trash.")
                                    : QStringLiteral("Merge puts the new files into the folder that is there. Of a file that is in both, the old one is gone for good: this drive has no Trash.")
                    : m_trash ? QStringLiteral("Replace moves the one that is there to the Trash.") : QStringLiteral("Replace deletes the one that is there for good: this drive has no Trash."));
    const int others = int(m_clashes.size()) - i - 1;
    m_all->setVisible(m_clashes.size() > 1);
    m_all->setText(others == 1 ? QStringLiteral("Do This for the Other One Too") : QStringLiteral("Do This for All %1 Others Too").arg(core::fmt::count(others)));
    m_all->setEnabled(others > 0);
    if (others == 0 && m_clashes.size() > 1) {
        m_all->setText(QStringLiteral("This Is the Last One"));
        m_all->setChecked(false);
    }
}

void ConflictDialog::take(Answer a)
{
    m_answers << a;
    if (m_all->isChecked())
        while (m_answers.size() < m_clashes.size()) m_answers << a;
    if (m_answers.size() == m_clashes.size()) return accept();
    show(m_at + 1);
}
