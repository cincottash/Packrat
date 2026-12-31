#include "LibraryCheckSubtitles.h"

#include "DashParts.h"
#include "FileIcons.h"
#include "FilesChrome.h"
#include "LibraryCheckConvert.h"
#include "ListTable.h"
#include "PageTable.h"
#include "Player.h"
#include "PlayerCards.h"
#include "ReadOnly.h"
#include "core/Format.h"
#include "core/Jellyfin.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QIODevice>
#include <QItemSelectionModel>
#include <QJsonDocument>
#include <QJsonValue>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QModelIndex>
#include <QPainter>
#include <QPalette>
#include <QPen>
#include <QPixmap>
#include <QPoint>
#include <QPointF>
#include <QPushButton>
#include <QRect>
#include <QScreen>
#include <QShortcut>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QStyleOptionViewItem>
#include <QTimer>
#include <QVariant>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

using core::check::Finding;
using core::check::Kind;
using core::subtitles::Hit;

namespace librarycheck {

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }
QString nameOf(const QString& path) { return path.section(QLatin1Char('/'), -1); }

constexpr int kDots = 5;

// The round button before each row, and the five dots that say how well it fits.
class HitCells : public HoverDelegate {
public:
    HitCells(ListTable* t, int radio, int match) : HoverDelegate(t), m_radio(radio), m_match(match) {}
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        QSize s = HoverDelegate::sizeHint(o, i);
        if (i.column() == m_match && !i.data(pagetable::kMoreRole).isNull()) s.rwidth() = o.fontMetrics.horizontalAdvance(i.data().toString()) + dotsSize().width() + 30;
        return s;
    }

protected:
    void initStyleOption(QStyleOptionViewItem* o, const QModelIndex& i) const override
    {
        HoverDelegate::initStyleOption(o, i);
        QPixmap picture;
        const QWidget* w = m_table->window();
        const qreal dpr = w->devicePixelRatioF();
        const QPalette pal = w->palette();
        const auto blank = [&picture, dpr](QSize size) {
            picture = QPixmap((QSizeF(size) * dpr).toSize());
            picture.setDevicePixelRatio(dpr);
            picture.fill(Qt::transparent);
        };
        if (i.column() == m_radio) {
            const bool on = m_table->selectionModel() && m_table->selectionModel()->isRowSelected(i.row(), {});
            const QColor accent = dash::tone(pal, q("accent"));
            blank({18, 18});
            QPainter p(&picture);
            p.setRenderHint(QPainter::Antialiasing);
            // (on its own round ground: a chosen row can have the button's color)
            p.setPen(on ? QPen(pal.color(QPalette::HighlightedText), 1.4) : QPen(dash::tone(pal, q("muted")), 1.6));
            p.setBrush(on ? QBrush(accent) : QBrush(Qt::NoBrush));
            p.drawEllipse(QPointF(9, 9), 7.4, 7.4);
            if (on) {
                p.setPen(Qt::NoPen);
                p.setBrush(pal.color(QPalette::HighlightedText));
                p.drawEllipse(QPointF(9, 9), 3, 3);
            }
            o->decorationSize = {18, 18};
        } else if (i.column() == m_match && !i.data(pagetable::kMoreRole).isNull()) {
            const int n = i.data(pagetable::kMoreRole).toInt();
            const QColor full = n >= 4 ? dash::dot(pal, q("ok")) : n == 3 ? dash::dot(pal, q("warn")) : dash::tone(pal, q("muted"));
            blank(dotsSize());
            QPainter p(&picture);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            for (int d = 0; d < kDots; ++d) {
                p.setBrush(d < n ? full : dash::thin(pal, 0.22));
                p.drawEllipse(QRectF(d * 10 + 0.5, 1.5, 7, 7));
            }
            o->decorationSize = dotsSize();
        } else {
            return;
        }
        o->features |= QStyleOptionViewItem::HasDecoration;
        o->icon = QIcon(picture);
        o->icon.addPixmap(picture, QIcon::Selected);                  // a chosen row doesn't tint it
    }

private:
    static QSize dotsSize() { return {kDots * 10, 10}; }
    int m_radio, m_match;
};

ListTable* table(QObject* owner, const QStringList& heads, QStandardItemModel** m, int radio, int match)
{
    ListTable* t = pagetable::table(owner, heads, m);
    t->setItemDelegate(new HitCells(t, radio, match));
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->verticalHeader()->setDefaultSectionSize(t->fontMetrics().height() + 14);
    t->setSortingEnabled(false);
    return t;
}

int roomFor(const ListTable* t, int rows) { return rows * t->verticalHeader()->defaultSectionSize() + t->horizontalHeader()->sizeHint().height() + 8; }

// Jellyfin's path of another file of the same film, as the server has it: `one` is `here` there.
QString asHere(const QString& other, const QString& one, const QString& here)
{
    qsizetype alike = 0;
    while (alike < one.size() && alike < here.size() && one.at(one.size() - 1 - alike) == here.at(here.size() - 1 - alike)) ++alike;
    const QString from = one.left(one.size() - alike), to = here.left(here.size() - alike);
    return other.startsWith(from) ? to + other.mid(from.size()) : QString();
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------

TrialFilm::TrialFilm(const RemoteFilm::Login& login, const QString& path, const QString& subtitles, const QString& name)
    : FileFilm(q("librarycheck"), login, path), m_subtitles(subtitles), m_name(name) {}

void TrialFilm::opened(VideoEngine& e) { e.addSubtitle(m_subtitles, m_name, {}); }

void TrialFilm::show(VideoEngine* e, const QString& subtitles, const QString& name)
{
    m_subtitles = subtitles;
    m_name = name;
    if (e) e->addSubtitle(m_subtitles, m_name, {});
}

// ---------------------------------------------------------------------------------------------------------------

SubtitlesDialog::SubtitlesDialog(LibraryChecker& c, Settings& s, const QList<Finding>& l, QWidget* parent)
    : AskDialog(l.size() == 1 ? QStringLiteral("Find Subtitles: %1").arg(l.first().path.isEmpty() ? l.first().name : filmTitle(l.first().path)) : QStringLiteral("Find Subtitles for %1 Titles").arg(core::fmt::count(l.size())), q("Download"), parent),
      m_c(c), m_s(s)
{
    for (const Finding& f : l) {
        One o;
        o.of = f;
        o.path = f.path;
        o.item = f.item;
        o.name = f.path.isEmpty() ? f.name : filmTitle(f.path);
        m_all << o;
    }
    m_main = new QWidget;
    auto* v = new QVBoxLayout(m_main);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(12);

    auto* row = new QHBoxLayout;
    row->setSpacing(10);
    auto* label = new QLabel(q("Language"));
    m_language = new QComboBox;
    m_language->setAccessibleName(label->text());
    label->setBuddy(m_language);
    const QStringList missing = core::check::languagesOf(l.first());
    QStringList first = missing;
    for (const QString& name : std::as_const(m_s.checkLanguages))
        if (!first.contains(name)) first << name;
    for (const QString& name : std::as_const(first)) m_language->addItem(name);
    if (!first.isEmpty()) m_language->insertSeparator(m_language->count());
    for (const QString& name : core::subtitles::languages())
        if (!first.contains(name)) m_language->addItem(name);
    m_language->setCurrentIndex(0);
    m_words = new QLineEdit;
    m_words->setPlaceholderText(q("Only Names With"));
    m_words->setAccessibleName(m_words->placeholderText());
    m_words->setToolTip(q("Shows only the ones with these words in their name. Jellyfin itself searches by the film, not by words."));
    m_words->setClearButtonEnabled(true);
    m_search = new QPushButton(q("Search"));
    m_search->setAutoDefault(false);
    m_search->setToolTip(q("Asks Jellyfin again."));
    row->addWidget(label);
    row->addWidget(m_language);
    row->addWidget(m_words, 1);
    row->addWidget(m_search);
    v->addLayout(row);

    // Several films: each with what is chosen for it. The one that is marked has its hits below.
    m_films = table(this, {q("Film"), q("Subtitles"), q("Match")}, &m_filmRows, -1, 2);
    m_films->setAccessibleName(q("Films"));
    ListColumns fc;
    fc.key = q("library_check_find_films");
    fc.widths = {260, 330, 180};
    fc.least = {140, 120, 0};
    fc.fill = 1;
    fc.fillMin = 120;
    fc.sortColumn = -1;
    m_films->setColumns(fc, &m_s.listStates[fc.key], &m_s.tablesKeepWidths);
    m_films->setSortingEnabled(false);
    v->addWidget(m_films, 1);
    m_whose = new QLabel;
    m_whose->setObjectName(q("value"));
    m_whose->setTextFormat(Qt::PlainText);
    v->addWidget(m_whose);

    m_hits = table(this, {QString(), q("Name"), q("Match"), q("Kind"), q("Downloads")}, &m_hitRows, 0, 2);
    m_hits->setAccessibleName(q("Subtitles That Were Found"));
    m_hitRows->setHeaderData(4, Qt::Horizontal, int(Qt::AlignRight | Qt::AlignVCenter), Qt::TextAlignmentRole);
    ListColumns hc;
    hc.key = q("library_check_find");
    hc.widths = {38, 330, 180, 130, 100};
    hc.least = {38, 130, 0, 0, 0};
    hc.minWidth = 38;
    hc.fill = 1;
    hc.fillMin = 130;
    hc.sortColumn = -1;
    m_hits->setColumns(hc, &m_s.listStates[hc.key], &m_s.tablesKeepWidths);
    m_hits->setSortingEnabled(false);
    m_empty = new pagetable::EmptyText(m_hits);
    v->addWidget(m_hits, 2);

    m_note = new QLabel;
    m_note->setObjectName(q("muted"));
    m_note->setTextFormat(Qt::PlainText);
    m_note->setWordWrap(true);
    m_note->setMinimumHeight(m_note->fontMetrics().lineSpacing());
    v->addWidget(m_note);
    body()->addWidget(m_main, 1);

    m_play = new QPushButton(q("Play With These"));
    m_play->setIcon(icons::icon(q("play"), QApplication::palette().color(QPalette::ButtonText), 14));
    m_play->setAutoDefault(false);
    foot()->insertWidget(0, m_play);

    const QWidget* over = parent ? parent->window() : nullptr;
    const int wide = qMin(860, over ? int(over->width() * 0.92) : 860), room = over ? over->height() - 260 : 600;
    m_films->setMinimumHeight(roomFor(m_films, qBound(2, int(m_all.size()), qBound(2, room / 3 / 34, 6))));
    m_hits->setMinimumHeight(roomFor(m_hits, qBound(3, room / 2 / 34, 6)));

    connect(m_language, &QComboBox::activated, this, &SubtitlesDialog::searchAll);
    connect(m_search, &QPushButton::clicked, this, &SubtitlesDialog::searchAll);
    // (Enter in the field searches; without this it would press the blue button and download)
    auto* enter = new QShortcut(QKeySequence(Qt::Key_Return), m_words, nullptr, nullptr, Qt::WidgetShortcut);
    connect(enter, &QShortcut::activated, m_search, &QPushButton::click);
    auto* enter2 = new QShortcut(QKeySequence(Qt::Key_Enter), m_words, nullptr, nullptr, Qt::WidgetShortcut);
    connect(enter2, &QShortcut::activated, m_search, &QPushButton::click);
    connect(m_words, &QLineEdit::textChanged, this, [this] {
        if (m_filling) return;
        One& o = m_all[m_now];
        if (o.chosen < 0 || !core::subtitles::hasWords(o.hits.at(o.chosen), m_words->text())) pick(o);
        showHits();
    });
    connect(m_hits->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        if (m_filling) return;
        const QModelIndexList l = m_hits->selectionModel()->selectedRows(1);
        m_all[m_now].chosen = l.isEmpty() ? -1 : l.first().data(pagetable::kIdRole).toInt();
        m_playProblem.clear();
        m_hits->viewport()->update();
        showFilms();
        showState();
    });
    connect(m_films->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        const QModelIndexList l = m_films->selectionModel()->selectedRows(0);
        if (m_filling || l.isEmpty() || l.first().row() == m_now) return;
        m_now = l.first().row();
        m_playProblem.clear();
        m_filling = true;
        m_words->clear();
        m_filling = false;
        showHits();
    });
    connect(m_filmRows, &QStandardItemModel::itemChanged, this, [this](QStandardItem* i) {
        if (m_filling || i->column() != 0) return;
        One& o = m_all[i->row()];
        if (i->checkState() == Qt::Unchecked) o.chosen = -1;
        else if (o.chosen < 0) o.chosen = o.hits.isEmpty() ? -1 : qMax(0, core::subtitles::sure(o.hits));
        showFilms();
        if (i->row() == m_now) showHits();
        else showState();
    });
    connect(m_play, &QPushButton::clicked, this, &SubtitlesDialog::play);
    connect(&ReadOnly::all(), &ReadOnly::changed, this, &SubtitlesDialog::showState);
    showFilms();
    showHits();
    resize(wide, sizeHint().height());
    m_hits->setFocus();
    QTimer::singleShot(0, this, [this] { if (!m_sample) askWhoSearches(); });
}

SubtitlesDialog::~SubtitlesDialog() = default;

QString SubtitlesDialog::language() const { return m_language->currentText(); }
QString SubtitlesDialog::note() const { return m_note->text(); }
QString SubtitlesDialog::emptyText() const { return m_empty->text(); }

void SubtitlesDialog::accept()
{
    if (!m_noPlugin) return AskDialog::accept();
    emit pluginsWanted();
    reject();
}

void SubtitlesDialog::done(int result)
{
    if (m_player && m_trial && m_player->film() == m_trial) m_player->close();
    AskDialog::done(result);
}

// ---------------------------------------------------------------------------------------------------------------
// The search

// Jellyfin finds subtitles through plugins. Without one it answers every search with nothing, and doesn't say why.
void SubtitlesDialog::askWhoSearches()
{
    JellyfinClient* j = m_c.jellyfin();
    if (!j || (j->state() != JellyfinClient::Ready && j->state() != JellyfinClient::Away)) return stopped(q("Sign in on the Jellyfin page first."));
    m_asking = 0;
    showHits();
    j->get(q("/Libraries/AvailableOptions"), {{q("libraryContentType"), m_all.first().of.itemType == QLatin1String("Episode") ? q("tvshows") : q("movies")}, {q("isNewLibrary"), q("false")}}, [self = QPointer<SubtitlesDialog>(this), round = m_round](const JellyfinClient::Answer& a) {
        if (!self || self->m_round != round) return;
        self->m_asking = -1;
        self->m_askedWho = a.status > 0;                              // (no answer at all: the next search asks again)
        const QJsonValue by = a.json().object().value(q("SubtitleFetchers"));
        if (a.ok() && by.isArray() && by.toArray().isEmpty()) return self->needPlugin();
        self->askNext();
    });
}

void SubtitlesDialog::needPlugin()
{
    m_noPlugin = true;
    m_main->hide();
    m_play->hide();
    setWindowTitle(q("Jellyfin Can't Search for Subtitles Yet"));
    say(q("Jellyfin finds subtitles through a plugin, and this one has none for that."));
    JellyfinClient* j = m_c.jellyfin();
    const bool admin = j && j->isAdmin();
    if (admin) {
        // (a table: a step's second line starts under its first one, not under its number)
        const QString row = q("<tr><td>%1.&nbsp;&nbsp;</td><td>%2</td></tr>");
        say(q("<table cellspacing='0' cellpadding='1'>") + row.arg(1).arg(q("Install one on the Jellyfin page, under Plugins. “Open Subtitles” is the usual one.")) + row.arg(2).arg(q("Restart Jellyfin."))
            + row.arg(3).arg(q("Open the plugin's settings in Jellyfin and type in the name and the password of an account at opensubtitles.com. It is free.")) + q("</table>"));
        say(q("After that, Find Subtitles works here."), true);
        okButton()->setText(q("Show Plugins"));
        setReady(true);
    } else {
        say(q("An administrator of Jellyfin can install one, for example “Open Subtitles”."));
        okButton()->hide();
    }
    if (auto* box = findChild<QDialogButtonBox*>()) box->button(QDialogButtonBox::Cancel)->setText(q("Close"));
    const QPoint middle = geometry().center();
    adjustSize();
    move(pos() + middle - geometry().center());
}

void SubtitlesDialog::searchAll()
{
    ++m_round;
    m_problem.clear();
    m_playProblem.clear();
    for (One& o : m_all) {
        o.asked = false;
        o.hits.clear();
        o.chosen = -1;
        o.problem.clear();
    }
    if (m_sample) return;
    if (m_askedWho) askNext();
    else askWhoSearches();
}

void SubtitlesDialog::askNext()
{
    m_asking = -1;
    for (int i = 0; i < m_all.size() && m_asking < 0; ++i)
        if (!m_all.at(i).asked) m_asking = i;
    showFilms();
    showHits();
    if (m_asking < 0) return;
    if (m_all.at(m_asking).known) askHits(m_asking);
    else askItem(m_asking);
}

void SubtitlesDialog::stopped(const QString& problem)
{
    ++m_round;
    m_asking = -1;
    m_problem = problem;
    showFilms();
    showHits();
}

// Which files the film has, and how many pictures a second: that says whether subtitles run as long as it does.
void SubtitlesDialog::askItem(int i)
{
    JellyfinClient* j = m_c.jellyfin();
    if (!j) return stopped(q("Sign in on the Jellyfin page first."));
    j->get(q("/Items/") + m_all.at(i).of.item, {{q("userId"), j->userId()}}, [self = QPointer<SubtitlesDialog>(this), i, round = m_round](const JellyfinClient::Answer& a) {
        if (!self || round != self->m_round) return;
        if (!a.ok() && a.status != 404) return self->stopped(a.status == 401 ? q("The sign-in to Jellyfin has ended. Sign in again on the Jellyfin page.") : a.error);
        One o = self->m_all.at(i);
        o.known = true;
        const core::check::Media m = core::check::parseMedia(a.json().object());
        o.film.file = nameOf(o.path);
        o.film.year = m.item.year;
        if (m.item.type == QLatin1String("Episode")) {
            o.film.year = 0;                                          // (the year of the episode; a name has the show's)
            o.film.season = m.item.season;
            o.film.episode = m.item.episode;
        }
        QList<One> more;
        const core::check::Version* mine = nullptr;
        for (const core::check::Version& v : m.versions)
            if (nameOf(v.path()) == nameOf(o.path)) mine = &v;
        if (a.status == 404 || m.item.id.isEmpty()) o.problem = q("It isn't in Jellyfin any more.");
        else if (o.path.isEmpty()) o.problem = q("Only Jellyfin knows where it is: Packrat can't put anything beside it.");
        else if (!mine) o.problem = q("Jellyfin has another file for it now. A new check shows it as it is.");
        o.asked = !o.problem.isEmpty();
        if (mine) {
            const auto rate = [](const core::check::Version& v) { return v.video() ? v.video()->frames : 0.0; };
            o.item = mine->item.isEmpty() ? m.item.id : mine->item;
            o.film.rate = rate(*mine);
            // Another file of the same film (a 4K beside it) needs its own.
            if (o.of.kind == Kind::Subtitles)
                for (const core::check::Version& v : m.versions) {
                    const QString there = &v == mine ? QString() : asHere(v.path(), mine->path(), o.path);
                    if (there.isEmpty()) continue;
                    One x = o;
                    x.path = there;
                    x.item = v.item;
                    x.name = filmTitle(there);
                    x.film.file = nameOf(there);
                    x.film.rate = rate(v);
                    more << x;
                }
        }
        self->m_all[i] = o;
        for (qsizetype n = 0; n < more.size(); ++n) self->m_all.insert(i + 1 + n, more.at(n));
        self->askNext();
    });
}

void SubtitlesDialog::askHits(int i)
{
    JellyfinClient* j = m_c.jellyfin();
    if (!j) return stopped(q("Sign in on the Jellyfin page first."));
    j->get(QStringLiteral("/Items/%1/RemoteSearch/Subtitles/%2").arg(m_all.at(i).item, core::subtitles::code(language())), {}, [self = QPointer<SubtitlesDialog>(this), i, round = m_round](const JellyfinClient::Answer& a) {
        if (!self || round != self->m_round) return;
        if (a.status == 403) return self->stopped(q("This user of Jellyfin isn't allowed to look for subtitles. An administrator can allow it."));
        if (a.status == 401) return self->stopped(q("The sign-in to Jellyfin has ended. Sign in again on the Jellyfin page."));
        if (a.status == 0) return self->stopped(a.error);
        One& o = self->m_all[i];
        o.asked = true;
        if (a.ok()) return self->took(i, a.json().array());
        o.problem = a.status == 404 ? q("It isn't in Jellyfin any more.") : q("Jellyfin's search didn't work. Its log on the Jellyfin page says why.");
        self->askNext();
    }, 90000);
}

void SubtitlesDialog::took(int i, const QJsonArray& a)
{
    One& o = m_all[i];
    o.asked = true;
    o.hits = core::subtitles::parseHits(a, o.film);
    pick(o);
    if (!m_sample) askNext();
}

void SubtitlesDialog::pick(One& o)
{
    const bool mine = &o == &m_all[m_now];
    o.chosen = -1;
    QList<Hit> shown;
    QList<int> at;
    for (int n = 0; n < o.hits.size(); ++n)
        if (!mine || core::subtitles::hasWords(o.hits.at(n), m_words->text())) {
            shown << o.hits.at(n);
            at << n;
        }
    if (const int best = core::subtitles::sure(shown); best >= 0) o.chosen = at.at(best);
}

void SubtitlesDialog::choose(int film, int hit)
{
    m_all[film].chosen = hit < m_all.at(film).hits.size() ? hit : -1;
    showFilms();
    if (film == m_now) showHits();
    else showState();
}

QList<LibraryChecker::Subtitles> SubtitlesDialog::chosen() const
{
    QList<LibraryChecker::Subtitles> l;
    for (const One& o : m_all)
        if (o.chosen >= 0 && !o.path.isEmpty()) l << LibraryChecker::Subtitles{o.of, o.path, o.item, language(), o.hits.at(o.chosen), m_texts.value(o.hits.at(o.chosen).id)};
    return l;
}

// ---------------------------------------------------------------------------------------------------------------
// What is shown

void SubtitlesDialog::showFilms()
{
    const bool many = m_all.size() > 1;
    m_films->setVisible(many);
    m_whose->setVisible(many);
    if (!many) return;
    m_filling = true;
    if (m_filmRows->rowCount() != m_all.size()) {
        m_filmRows->removeRows(0, m_filmRows->rowCount());
        for (int i = 0; i < m_all.size(); ++i) m_filmRows->appendRow({pagetable::cell({}), pagetable::cell({}), pagetable::cell({})});
    }
    for (int i = 0; i < m_all.size(); ++i) {
        const One& o = m_all.at(i);
        const Hit* h = o.chosen >= 0 ? &o.hits.at(o.chosen) : nullptr;
        QStandardItem *a = m_filmRows->item(i, 0), *b = m_filmRows->item(i, 1), *c = m_filmRows->item(i, 2);
        a->setText(o.name);
        a->setToolTip(o.path.isEmpty() ? o.name : o.path);
        a->setCheckable(true);
        a->setCheckState(h ? Qt::Checked : Qt::Unchecked);
        a->setFlags(o.hits.isEmpty() ? a->flags() & ~Qt::ItemIsUserCheckable : a->flags() | Qt::ItemIsUserCheckable);
        b->setText(h                      ? h->name
                   : i == m_asking        ? QStringLiteral("Searching…")
                   : !o.asked             ? m_problem.isEmpty() ? QStringLiteral("Waits for Its Turn") : QString()
                   : !o.problem.isEmpty() ? o.problem
                   : o.hits.isEmpty()     ? q("Nothing Was Found")
                                          : QStringLiteral("None Chosen of %1").arg(core::fmt::count(o.hits.size())));
        b->setToolTip(b->text());
        b->setData(h ? QVariant() : QVariant(QBrush(palette().color(QPalette::PlaceholderText))), Qt::ForegroundRole);
        c->setText(h ? h->fits : QString());
        c->setData(h ? QVariant(h->dots) : QVariant(), pagetable::kMoreRole);
        c->setToolTip(h ? h->why : QString());
    }
    if (m_films->selectionModel()->selectedRows().value(0).row() != m_now) m_films->selectRow(m_now);
    m_filling = false;
}

void SubtitlesDialog::showHits()
{
    m_now = qBound(0, m_now, int(m_all.size()) - 1);
    const One& o = m_all.at(m_now);
    m_filling = true;
    m_whose->setText(QStringLiteral("Subtitles for %1").arg(o.name));
    m_hitRows->removeRows(0, m_hitRows->rowCount());
    int mark = -1;
    for (int n = 0; n < o.hits.size(); ++n) {
        const Hit& h = o.hits.at(n);
        if (!core::subtitles::hasWords(h, m_words->text())) continue;
        QList<QStandardItem*> row{pagetable::cell({}), pagetable::cell(h.name), pagetable::cell(h.fits), pagetable::cell(core::subtitles::kindText(h)), pagetable::cell(h.downloads < 0 ? QStringLiteral("–") : core::fmt::count(h.downloads))};
        QStringList tip{h.name};
        if (!h.by.isEmpty()) tip << QStringLiteral("From %1").arg(h.by);
        if (!h.about.isEmpty()) tip << h.about;
        row[1]->setToolTip(tip.join(QLatin1Char('\n')));
        row[1]->setData(n, pagetable::kIdRole);
        row[2]->setData(h.dots, pagetable::kMoreRole);
        row[2]->setToolTip(h.why);
        row[3]->setForeground(palette().color(QPalette::PlaceholderText));
        row[3]->setToolTip(h.sounds ? q("For people who don't hear well: they also say what can be heard, like music or a knock at the door.") : h.forced ? q("Only what is said in another language.") : h.machine ? q("Translated by a program: expect mistakes.") : QString());
        row[4]->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        if (n == o.chosen) mark = int(m_hitRows->rowCount());
        m_hitRows->appendRow(row);
    }
    if (mark >= 0) m_hits->selectRow(mark);
    else m_hits->clearSelection();
    m_filling = false;
    QString text;
    if (m_hitRows->rowCount() == 0) {
        text = !m_problem.isEmpty()   ? q("The Search Didn't Work\n") + m_problem
               : !o.problem.isEmpty() ? q("Nothing Can Be Found for It\n") + o.problem
               : !o.asked             ? m_asking >= 0 && m_asking != m_now ? QStringLiteral("Waits for Its Turn\nJellyfin searches for one film after the other.") : QStringLiteral("Jellyfin Is Searching…\nIt asks the sites that its plugins know.")
               : !o.hits.isEmpty()    ? q("No Name Has These Words\nTake a word out of the field above.")
                                      : QStringLiteral("Nothing Was Found in %1\nTry another language. If nothing is ever found, look at the settings of Jellyfin's plugin for subtitles.").arg(language());
    }
    m_empty->show(text, !text.isEmpty());
    showState();
}

void SubtitlesDialog::showState()
{
    if (m_noPlugin) return;
    const QList<LibraryChecker::Subtitles> l = chosen();
    const bool many = m_all.size() > 1, searching = m_asking >= 0, episode = m_all.first().of.itemType == QLatin1String("Episode");
    const One& o = m_all.at(m_now);
    const Hit* h = o.chosen >= 0 ? &o.hits.at(o.chosen) : nullptr;
    const QString locked = m_sample ? QString() : ReadOnly::why(m_c.server());
    m_search->setText(searching ? QStringLiteral("Searching…") : q("Search"));
    m_search->setEnabled(!searching);
    m_words->setEnabled(!o.hits.isEmpty());

    QString note;
    if (!m_playProblem.isEmpty()) note = m_playProblem;
    else if (many) note = l.isEmpty() ? searching ? QStringLiteral("Jellyfin searches for one film after the other: %1 of %2…").arg(m_asking + 1).arg(m_all.size()) : q("Nothing is chosen yet. Click a film to see what was found for it.")
                                      : QStringLiteral("%1 of %2 chosen. Each is saved beside its film, like %3").arg(core::fmt::count(l.size()), core::fmt::count(m_all.size()), core::subtitles::fileName(nameOf(l.first().film), language(), l.first().hit));
    else if (h) note = QStringLiteral("Saved in the %1's folder as %2").arg(episode ? q("episode") : q("film"), core::subtitles::fileName(nameOf(o.path), language(), *h));
    else if (!o.hits.isEmpty() && m_hitRows->rowCount() > 0) note = q("None of them fits for sure. Choose one, and look with Play With These whether it does.");
    m_note->setText(note);
    m_note->setProperty("tone", m_playProblem.isEmpty() ? QVariant() : QVariant(q("err")));
    m_note->setStyleSheet(m_note->styleSheet());                      // (its color follows)

    okButton()->setText(many ? l.size() > 1 ? QStringLiteral("Download %1 Beside Their Films").arg(core::fmt::count(l.size())) : q("Download Beside the Film") : episode ? q("Download Beside the Episode") : q("Download Beside the Film"));
    setReady(!l.isEmpty() && locked.isEmpty(), !locked.isEmpty() ? locked : searching ? q("Jellyfin is still searching.") : q("Choose the subtitles first."));

    QString no;
    if (!h) no = q("Choose the subtitles first.");
    else if (!m_player && !m_sample) no = q("Films can't be played from here.");
    else if (m_fetching) no = q("They are being fetched.");
    m_play->setText(m_fetching ? QStringLiteral("Getting Them…") : q("Play With These"));
    m_play->setEnabled(no.isEmpty());
    m_play->setToolTip(!no.isEmpty() ? no : q("Shows the film here with these subtitles. They are fetched for that, which counts as a download where they are from. Nothing is saved beside the film."));
}

// ---------------------------------------------------------------------------------------------------------------
// Play With These

void SubtitlesDialog::setPlayer(Player* p, const RemoteFilm::Login& login)
{
    m_player = p;
    m_login = login;
    if (p && !m_slot) {
        m_slot = new PlayerSlot(*p, q("librarycheck"), m_main);
        m_slot->setMinimumHeight(170);
        m_slot->hide();
        static_cast<QVBoxLayout*>(m_main->layout())->insertWidget(1, m_slot, 6);
        connect(p, &Player::filmChanged, this, [this] {
            if (m_slot->isHidden() || (m_player && m_trial && m_player->film() == m_trial)) return;
            const int less = m_slot->height() + 12;
            m_slot->hide();
            resize(width(), qMax(minimumSizeHint().height(), height() - less));
        });
    }
    showState();
}

void SubtitlesDialog::play()
{
    const One o = m_all.at(m_now);
    if (o.chosen < 0 || !m_player || m_fetching) return;
    const Hit h = o.hits.at(o.chosen);
    m_playProblem.clear();
    if (m_texts.contains(h.id)) return playThese(o, h, m_texts.value(h.id));
    m_fetching = true;
    showState();
    m_c.readSubtitles(h, [self = QPointer<SubtitlesDialog>(this), o, h](const QByteArray& text, const QString& problem) {
        if (!self) return;
        self->m_fetching = false;
        self->m_playProblem = problem;
        if (problem.isEmpty()) {
            self->m_texts.insert(h.id, text);                         // (the button doesn't fetch them once more)
            self->playThese(o, h, text);
        }
        self->showState();
    });
}

void SubtitlesDialog::playThese(const One& o, const Hit& h, const QByteArray& text)
{
    if (!m_player) return;
    const QString file = m_here.filePath(QStringLiteral("%1.%2").arg(++m_files).arg(core::subtitles::formatOf(h)));
    QFile f(file);
    if (!f.open(QIODevice::WriteOnly) || f.write(text) != text.size()) {
        m_playProblem = QStringLiteral("They couldn't be kept on this PC for a moment: %1").arg(f.errorString());
        return showState();
    }
    f.close();
    // The film goes on where it is when only the subtitles are other ones.
    if (m_trial && m_player->film() == m_trial && m_trial->id() == FileFilm(m_trial->page(), m_login, o.path).id() && m_player->step() == Player::Playing) return m_trial->show(m_player->engine(), file, h.name);
    if (m_slot->isHidden()) {
        // The picture gets room of its own, as far as the screen has some.
        const int now = height(), most = screen() ? screen()->availableGeometry().height() - 80 : now + 300;
        m_slot->show();
        resize(width(), qMax(minimumSizeHint().height(), qMin(most, now + qMin(360, width() * 9 / 16) + 12)));
        if (const QWidget* w = parentWidget() ? parentWidget()->window() : nullptr; w && screen()) {
            const QRect free = screen()->availableGeometry();
            const int y = w->mapToGlobal(QPoint(0, 0)).y() + (w->height() - height()) / 2;
            move(x(), qBound(free.top() + 30, y, qMax(free.top() + 30, free.bottom() - height())));
        }
    }
    auto* film = new TrialFilm(m_login, o.path, file, h.name);
    m_trial = film;
    m_player->open(film, core::subtitles::tryAt(text));
}

void SubtitlesDialog::showSample(const QList<QJsonArray>& hits, double rate)
{
    m_sample = true;
    m_asking = -1;
    for (int i = 0; i < m_all.size(); ++i) {
        One& o = m_all[i];
        o.known = true;
        o.film.file = nameOf(o.path);
        o.film.year = o.of.year;
        o.film.rate = rate;
        took(i, hits.value(i));
    }
    showFilms();
    showHits();
}

}  // namespace librarycheck
