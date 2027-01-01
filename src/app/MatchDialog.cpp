#include "MatchDialog.h"

#include "Cards.h"
#include "DashParts.h"
#include "PageTable.h"
#include "PathCells.h"
#include "core/Format.h"
#include "core/Imdb.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QGridLayout>
#include <QIntValidator>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

using core::MediaMatch;
using core::Release;

namespace {

constexpr int kIdRole = Qt::UserRole, kTitleRole = Qt::UserRole + 1, kYearRole = Qt::UserRole + 2, kVotesRole = Qt::UserRole + 3;

// A title that was found: its name, its year in a quiet color, and at the right how many people voted on it (the film most
// people mean is the one with the most votes).
class TitleDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex&) const override { return QSize(100, QFontMetrics(o.font).height() + 14); }
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        QStyleOptionViewItem opt(o);
        initStyleOption(&opt, i);
        opt.text.clear();
        o.widget->style()->drawControl(QStyle::CE_ItemViewItem, &opt, p, o.widget);
        const QRect r = o.rect.adjusted(10, 0, -12, 0);
        const QFontMetrics fm(o.font);
        const QColor soft = pathcells::quiet(opt, o.widget);
        const QString votes = i.data(kVotesRole).toString(), title = i.data(kTitleRole).toString();
        const int year = i.data(kYearRole).toInt(), right = fm.horizontalAdvance(votes);
        const int wide = qMin(fm.horizontalAdvance(title) + 1, r.width() - right - 70);
        p->save();
        p->setPen(pathcells::ink(opt));
        p->drawText(QRect(r.left(), r.top(), wide, r.height()), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(title, Qt::ElideRight, wide));
        p->setPen(soft);
        if (year > 0) p->drawText(QRect(r.left() + wide + 8, r.top(), 60, r.height()), Qt::AlignLeft | Qt::AlignVCenter, QString::number(year));
        p->drawText(r, Qt::AlignRight | Qt::AlignVCenter, votes);
        p->restore();
    }
};

QLineEdit* number(int least, int most, const QString& hint, int width)
{
    auto* e = new QLineEdit;
    e->setValidator(new QIntValidator(least, most, e));
    e->setMaxLength(QString::number(most).size());
    e->setPlaceholderText(hint);
    e->setFixedWidth(width);
    return e;
}

int valueOf(const QLineEdit* e) { return e->text().trimmed().isEmpty() ? -1 : e->text().trimmed().toInt(); }

const QRegularExpression& ttId()
{
    static const QRegularExpression r(QStringLiteral("^tt\\d{7,10}$"));
    return r;
}

}  // namespace

MatchDialog::MatchDialog(const Ask& a, QWidget* parent) : QDialog(parent), m_ask(a), m_idx(std::make_unique<core::ImdbIndex>(a.db))
{
    setWindowTitle(QStringLiteral("Choose Match"));
    const StagingRow& first = a.rows.first();
    const Release now = first.match.numbered(first.file.release);
    int episodes = 0;
    bool byHand = false;
    for (const StagingRow& r : a.rows) {
        episodes += r.file.release.kind == Release::Episode;
        byHand = byHand || r.source == StagingRow::ByHand;
    }
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 16);
    v->setSpacing(8);

    // Which files: the name of one, the first names of several.
    auto* head = new CardTitle(a.rows.size() == 1 ? QFileInfo(first.file.path).fileName()
                                                  : core::fmt::countOf(a.rows.size(), QStringLiteral("file"), QStringLiteral("files")));
    head->setObjectName(QStringLiteral("value"));
    v->addWidget(head);
    if (a.rows.size() > 1) {
        QStringList names;
        for (const StagingRow& r : a.rows.mid(0, 3)) names << QFileInfo(r.file.path).fileName();
        if (a.rows.size() > 3) names << QStringLiteral("and %1 more").arg(a.rows.size() - 3);
        auto* which = new CardTitle(names.join(QStringLiteral(", ")));
        which->cut = Qt::ElideRight;
        which->setObjectName(QStringLiteral("muted"));
        v->addWidget(which);
    }
    v->addSpacing(4);

    auto* top = new QHBoxLayout;
    top->setSpacing(8);
    m_kind = new QComboBox;
    m_kind->addItem(QStringLiteral("Movie"), int(Release::Movie));
    m_kind->addItem(QStringLiteral("TV Show"), int(Release::Episode));
    m_kind->setCurrentIndex((first.match.isValid() ? first.match.kind : first.file.release.kind) == Release::Episode ? 1 : 0);
    m_search = new QLineEdit(first.file.release.title);
    m_search->setPlaceholderText(QStringLiteral("Search IMDb Titles"));
    m_search->setClearButtonEnabled(true);
    m_search->installEventFilter(this);
    top->addWidget(m_kind);
    top->addWidget(m_search, 1);
    v->addLayout(top);
    m_list = new QListWidget;
    m_list->setItemDelegate(new TitleDelegate(m_list));
    m_list->setFixedHeight(196);
    m_list->installEventFilter(this);
    m_list->setObjectName(QStringLiteral("matchList"));
    m_none = new pagetable::EmptyText(m_list);
    m_list->viewport()->installEventFilter(this);
    v->addWidget(m_list);
    v->addSpacing(6);

    // Or typed in: what was chosen in the list stands here too, and can be put right.
    auto* g = new QGridLayout;
    g->setHorizontalSpacing(8);
    g->setVerticalSpacing(4);
    const auto label = [](const QString& t) { auto* l = new QLabel(t); l->setObjectName(QStringLiteral("muted")); return l; };
    m_title = new QLineEdit(first.match.isValid() ? first.match.title : QString());
    m_title->setPlaceholderText(QStringLiteral("Choose One Above or Type It"));
    m_year = number(1870, 2100, QStringLiteral("Year"), 74);
    if (const int y = first.match.isValid() ? first.match.year : first.file.release.year; y > 0) m_year->setText(QString::number(y));
    m_id = new QLineEdit(first.match.imdbId);
    m_id->setPlaceholderText(QStringLiteral("tt1234567"));
    m_id->setFixedWidth(118);
    m_id->setToolTip(QStringLiteral("The number in the title's address on imdb.com. With it in the folder's name, Jellyfin can't mix up two titles. It can stay empty."));
    m_season = number(0, 99, QStringLiteral("1"), 58);
    m_episode = number(0, 999, QStringLiteral("1"), 58);
    if (now.season >= 0) m_season->setText(QString::number(now.season));
    if (now.episode >= 0) m_episode->setText(QString::number(now.episode));
    // One file of a show has its season and episode there too, from its name or typed. (Several keep the numbers of their names.)
    // They are in the same line, so that nothing below moves when a movie is chosen instead.
    m_seasonLabel = label(QStringLiteral("Season"));
    m_episodeLabel = label(QStringLiteral("Episode"));
    g->addWidget(label(QStringLiteral("Title")), 0, 0);
    g->addWidget(label(QStringLiteral("Year")), 0, 1);
    g->addWidget(label(QStringLiteral("IMDb ID")), 0, 2);
    g->addWidget(m_seasonLabel, 0, 3);
    g->addWidget(m_episodeLabel, 0, 4);
    g->addWidget(m_title, 1, 0);
    g->addWidget(m_year, 1, 1);
    g->addWidget(m_id, 1, 2);
    g->addWidget(m_season, 1, 3);
    g->addWidget(m_episode, 1, 4);
    g->setColumnStretch(0, 1);
    v->addLayout(g);
    m_wrong = new QLabel;                                  // what is wrong with the fields, right under them (its line is always there)
    m_wrong->setProperty("tone", QStringLiteral("err"));
    m_wrong->setFixedHeight(m_wrong->fontMetrics().height());
    v->addSpacing(-4);
    v->addWidget(m_wrong);
    m_whole = new QCheckBox(a.ofShow > 1 ? QStringLiteral("All %1 Episodes of This Show").arg(a.ofShow) : QStringLiteral("All Episodes of This Show"));
    m_whole->setChecked(true);
    m_whole->setToolTip(QStringLiteral("Also those that are downloaded later. Season and episode always come from each file's own name."));
    m_nameLabel = label(QStringLiteral("New Name"));
    auto* above = new QWidget;
    auto* n = new QHBoxLayout(above);
    n->setContentsMargins(0, 0, 0, 0);
    n->addWidget(m_nameLabel);
    n->addStretch();
    n->addWidget(m_whole);
    above->setFixedHeight(m_whole->sizeHint().height());   // (also without the box)
    v->addWidget(above);
    m_name = new QLabel;
    m_name->setTextFormat(Qt::PlainText);
    m_name->setWordWrap(true);
    m_name->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_name->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_name->setFixedHeight(m_name->fontMetrics().height() * 2 + 4);
    v->addWidget(m_name);

    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    if (byHand) {
        auto* back = new QPushButton(QStringLiteral("Use Automatic Match"));
        back->setAutoDefault(false);
        back->setToolTip(QStringLiteral("Forgets what was chosen manually and matches it by its name again."));
        connect(back, &QPushButton::clicked, this, [this] { m_automatic = true; accept(); });
        row->addWidget(back);
    }
    row->addStretch();
    m_use = new QPushButton(QStringLiteral("Use This Match"));
    m_use->setObjectName(QStringLiteral("primary"));
    m_use->setDefault(true);
    auto* cancel = new QPushButton(QStringLiteral("Cancel"));
    cancel->setAutoDefault(false);
    row->addWidget(m_use);
    row->addWidget(cancel);
    v->addSpacing(4);
    v->addLayout(row);
    connect(m_use, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);

    connect(m_search, &QLineEdit::textChanged, this, &MatchDialog::find);
    connect(m_kind, &QComboBox::currentIndexChanged, this, [this] { find(); check(); });
    connect(m_list, &QListWidget::currentRowChanged, this, &MatchDialog::take);
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this] { if (m_use->isEnabled()) accept(); });
    // Another title is another film: the number of the one before would name the wrong one.
    for (QLineEdit* e : {m_title, m_year}) connect(e, &QLineEdit::textEdited, this, [this] { m_id->clear(); });
    for (QLineEdit* e : {m_title, m_year, m_id, m_season, m_episode}) connect(e, &QLineEdit::textChanged, this, &MatchDialog::check);
    connect(m_whole, &QCheckBox::toggled, this, &MatchDialog::check);
    find();
    check();
    resize(660, sizeHint().height());
    m_search->setFocus();
    m_search->selectAll();
}

MatchDialog::~MatchDialog() = default;

bool MatchDialog::isShow() const { return m_kind->currentData().toInt() == int(Release::Episode); }

void MatchDialog::find()
{
    m_list->clear();
    QString none;
    if (!m_idx->isOpen()) {
        none = QStringLiteral("IMDb's titles aren't downloaded yet.\nType the title and the year below, or download them on the Staging page.");
    } else {
        for (const core::ImdbTitle& t : m_idx->search(m_search->text(), Release::Kind(m_kind->currentData().toInt()), 40)) {
            auto* it = new QListWidgetItem(t.year > 0 ? QStringLiteral("%1 (%2)").arg(t.title).arg(t.year) : t.title);
            it->setData(kIdRole, t.id);
            it->setData(kTitleRole, t.title);
            it->setData(kYearRole, t.year);
            it->setData(kVotesRole, core::fmt::countOf(t.votes, QStringLiteral("vote"), QStringLiteral("votes")));
            it->setToolTip(t.id);
            m_list->addItem(it);
        }
        if (m_list->count() == 0)
            none = m_search->text().trimmed().isEmpty() ? QStringLiteral("Type a Title\nWhat IMDb has of that name is listed here.")
                                                        : QStringLiteral("No %1 of that name.\nTry fewer words, or type the title below.").arg(isShow() ? QStringLiteral("show") : QStringLiteral("movie"));
    }
    m_none->show(none, !none.isEmpty());
}

void MatchDialog::take(int row)
{
    const QListWidgetItem* it = m_list->item(row);
    if (!it) return;
    m_title->setText(it->data(kTitleRole).toString());
    m_title->setCursorPosition(0);
    m_year->setText(it->data(kYearRole).toInt() > 0 ? it->data(kYearRole).toString() : QString());
    m_id->setText(it->data(kIdRole).toString());
}

MatchDialog::Answer MatchDialog::answer() const
{
    Answer a;
    a.automatic = m_automatic;
    a.match.kind = Release::Kind(m_kind->currentData().toInt());
    a.match.title = m_title->text().trimmed();
    a.match.year = qMax(0, valueOf(m_year));
    if (const QString id = m_id->text().trimmed(); ttId().match(id).hasMatch()) a.match.imdbId = id;
    const Release& r = m_ask.rows.first().file.release;
    if (isShow() && m_ask.rows.size() == 1 && (valueOf(m_season) != r.season || valueOf(m_episode) != r.episode)) {
        a.match.season = valueOf(m_season);
        a.match.episode = valueOf(m_episode);
    }
    a.wholeShow = isShow() && !m_whole->isHidden() && m_whole->isChecked();
    return a;
}

void MatchDialog::check()
{
    const bool show = isShow(), one = m_ask.rows.size() == 1;
    for (QWidget* w : std::initializer_list<QWidget*>{m_season, m_episode, m_seasonLabel, m_episodeLabel}) w->setVisible(show && one);
    int unnumbered = 0;
    for (const StagingRow& r : m_ask.rows) {
        const Release n = r.match.numbered(r.file.release);
        unnumbered += n.season < 0 || n.episode < 0;
    }
    m_whole->setVisible(show && m_ask.ofShow > 0);
    const Answer a = answer();
    const StagingRow& first = m_ask.rows.first();
    QString bad, why;
    if (a.match.title.isEmpty()) {
        why = QStringLiteral("Choose a title in the list, or type one.");
    } else if (const QString id = m_id->text().trimmed(); !id.isEmpty() && a.match.imdbId.isEmpty()) {
        bad = QStringLiteral("An IMDb ID looks like tt1234567.");
    } else if (const int y = valueOf(m_year); y >= 0 && (y < 1870 || y > 2100)) {
        bad = QStringLiteral("Type the year with its four digits.");
    } else if (show && one && (valueOf(m_season) < 0 || valueOf(m_episode) < 0)) {
        bad = QStringLiteral("Type the season and the episode: the file's name doesn't say them.");
    } else if (show && !one && unnumbered) {
        bad = unnumbered == 1 ? QStringLiteral("One of these files has no season and episode in its name. Choose it alone.")
                              : QStringLiteral("%1 of these files have no season and episode in their names. Choose them one by one.").arg(unnumbered);
    } else {
        bool same = first.match.isValid() && first.match.sameTitle(a.match) && !(a.wholeShow && m_ask.spread);
        if (same && a.match.season >= 0) same = a.match.season == first.match.season && a.match.episode == first.match.episode;
        // (one that isn't sure can be said to be right)
        for (const StagingRow& r : m_ask.rows) same = same && r.match.sameTitle(a.match) && (r.source == StagingRow::ByHand || r.sure.sure);
        if (same) why = QStringLiteral("It has this match already.");
    }
    const QString ext = QFileInfo(first.file.path).suffix().toLower();
    MediaMatch m = a.match;
    if (m.season < 0) { m.season = first.match.season; m.episode = first.match.episode; }
    if (show && one) { m.season = valueOf(m_season); m.episode = valueOf(m_episode); }
    const QString path = !bad.isEmpty() ? QString() : m_ask.newPath ? m_ask.newPath(m) : m_ask.onServer ? core::jellyfinPath(m, first.file.release, ext, m_ask.imdbInFolders)
                                                             : QDir::toNativeSeparators(core::jellyfinPath(m, first.file.release, ext, m_ask.imdbInFolders));
    m_nameLabel->setText(one ? QStringLiteral("New Name") : QStringLiteral("New Name of the First One"));
    m_name->setText(path.isEmpty() ? QStringLiteral("–") : core::fmt::breakable(path));
    m_wrong->setText(bad);
    m_use->setEnabled(bad.isEmpty() && why.isEmpty());
    m_use->setToolTip(bad.isEmpty() ? why : bad);
}

bool MatchDialog::eventFilter(QObject* o, QEvent* e)
{
    if ((o == m_search || o == m_list) && e->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent*>(e)->key();
        const bool enter = key == Qt::Key_Return || key == Qt::Key_Enter;
        // Enter after a search: to the first title that was found; once more: that one is taken.
        if (enter && m_list->count() > 0 && m_list->currentRow() < 0) {
            m_list->setCurrentRow(0);
            return true;
        }
        if (enter && !m_use->isEnabled()) return true;                       // (nothing to take: the window stays)
        if (o == m_search && (key == Qt::Key_Down || key == Qt::Key_Up) && m_list->count() > 0) {   // through the titles while typing
            m_list->setCurrentRow(qBound(0, m_list->currentRow() + (key == Qt::Key_Down ? 1 : -1), m_list->count() - 1));
            return true;
        }
    }
    return QDialog::eventFilter(o, e);
}

std::optional<MatchDialog::Answer> MatchDialog::ask(QWidget* parent, const Ask& a)
{
    MatchDialog d(a, parent);
    if (d.exec() != QDialog::Accepted) return std::nullopt;
    return d.answer();
}
