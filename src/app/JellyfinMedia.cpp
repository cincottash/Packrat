#include "JellyfinMedia.h"

#include "DashParts.h"
#include "Dashboard.h"
#include "PlayerCards.h"
#include "MenuHelp.h"
#include "WrapRow.h"
#include "core/Format.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

using namespace core::jelly;
using dash::Rows;
using jellyparts::List;
using Kind = DashGrid::Kind;
using Query = JellyfinClient::Query;
using RowKind = pagetable::RowDelegate::Kind;

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }
QString number(int n) { return QString::number(n); }
constexpr int kPage = 100;                                        // of a library at a time

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Rows of posters

QList<Posters*> MediaPlace::shelves() const
{
    QList<Posters*> l;
    for (const QPointer<Posters>& p : m_shelves)
        if (p) l << p;
    return l;
}

Posters* MediaPlace::shelf(QVBoxLayout* into, Posters::Shape shape, Posters::Way way, const QString& none)
{
    auto* p = new Posters(m_c, shape, way);
    p->setProperty("none", none);
    p->menuFor = [this](const Item& i) { return m_do.menuFor(i); };
    connect(p, &Posters::opened, &m_do, &JellyActions::openWanted);
    connect(p, &Posters::playWanted, this, [this](const Item& i) { m_do.play(i); });
    connect(p, &Posters::moreWanted, this, [this, p](int from) { ask(p, from, kPage); });
    into->addWidget(p, 1);
    m_shelves << p;
    return p;
}

// (sets: how many are in each: Jellyfin counts them one by one, so it is asked only where collections can come)
Query MediaPlace::setFields() { return {{q("fields"), q("PrimaryImageAspectRatio,Genres,ChildCount")}, {q("imageTypeLimit"), q("1")}, {q("enableImageTypes"), q("Primary,Backdrop,Thumb")}}; }
Query MediaPlace::usualFields() { return {{q("fields"), q("PrimaryImageAspectRatio,Genres")}, {q("imageTypeLimit"), q("1")}, {q("enableImageTypes"), q("Primary,Backdrop,Thumb")}}; }

void MediaPlace::clear(Posters* p)
{
    Asked& a = m_asked[p];
    ++a.round;
    a.path.clear();
    a.waiting = false;
    p->setEmpty({});
    p->setItems({});
    if (const QString card = m_only.key(p); !card.isEmpty()) m_board->grid()->setAway(card, true);
    showNothing();
}

void MediaPlace::onlyWithSomething(const QString& card, Posters* p)
{
    m_only[card] = p;
    connect(p, &Posters::filled, this, [this, card, p] {
        m_board->grid()->setAway(card, p->items().isEmpty());
        showNothing();
    });
}

void MediaPlace::setNothing(const QString& text)
{
    m_nothingText = text;
    showNothing();
}

void MediaPlace::startWithSomething()
{
    m_nothing = new QLabel(m_board->area());
    m_nothing->setObjectName(q("emptyText"));
    m_nothing->setAlignment(Qt::AlignCenter);
    m_nothing->setWordWrap(true);
    m_nothing->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_nothing->hide();
    m_board->area()->installEventFilter(this);
    // Not there until something is in them: they come in their places, and none is only there to go again.
    for (const Kind& k : m_board->grid()->kinds()) m_board->grid()->setAway(k.id, true);
    connect(m_board, &Dashboard::customizingChanged, this, &MediaPlace::showNothing);
    connect(m_board->grid(), &DashGrid::shownChanged, this, &MediaPlace::showNothing);
    start();
}

bool MediaPlace::eventFilter(QObject* o, QEvent* e)
{
    if (m_nothing && o == m_board->area() && e->type() == QEvent::Resize) m_nothing->setGeometry(m_board->area()->rect().adjusted(40, 0, -40, -m_board->area()->height() / 5));
    return JellyPlace::eventFilter(o, e);
}

void MediaPlace::showNothing()
{
    if (!m_nothing) return;
    bool any = false, asking = false;
    for (auto it = m_only.cbegin(); it != m_only.cend(); ++it) {
        if (!m_board->grid()->isShown(it.key())) continue;
        any = any || !m_board->grid()->isAway(it.key());
        asking = asking || (it.value() && m_asked.value(it.value()).waiting);
    }
    const QString text = m_board->customizing() ? QString() : m_only.isEmpty() || m_board->grid()->layoutNow().size() == 0 ? asking ? m_slow ? q("Asking Jellyfin…") : QString() : m_nothingText : QString();
    m_nothing->setText(any ? QString() : text);
    m_nothing->setVisible(!any && !text.isEmpty());
    if (m_nothing->isVisible()) m_nothing->raise();
}

void MediaPlace::fill(Posters* p, const QString& path, const Query& query, int least, bool hold)
{
    if (!p) return;
    Asked& a = m_asked[p];
    if (!hold && (a.path != path || a.query != query)) {          // something else than before: that goes away at once
        p->setEmpty({});
        p->setItems({});
    }
    a.path = path;
    a.query = query;
    ++a.round;
    ask(p, 0, qMax(least, int(p->items().size())));
}

void MediaPlace::ask(Posters* p, int from, int count)
{
    Asked& a = m_asked[p];
    if (a.path.isEmpty()) return;
    Query query = a.query;
    if (from > 0) query << qMakePair(q("startIndex"), number(from));
    query << qMakePair(q("limit"), number(count));
    const int round = a.round;
    a.waiting = true;
    // A server that takes long says so; one that answers at once doesn't flicker.
    m_slow = false;
    QTimer::singleShot(600, p, [this, p, round] {
        const Asked now = m_asked.value(p);
        if (!now.waiting || now.round != round || !p->items().isEmpty()) return;
        p->setEmpty(q("Asking Jellyfin…"));
        m_slow = true;
        showNothing();
    });
    m_c.get(a.path, query, [self = QPointer<MediaPlace>(this), shelf = QPointer<Posters>(p), from, round](const JellyfinClient::Answer& b) {
        if (!self || !shelf) return;
        Asked& now = self->m_asked[shelf];
        if (now.round != round) return;                           // it shows something else by now
        now.waiting = false;
        if (!b.ok()) {
            if (!shelf->items().isEmpty()) return;
            shelf->setEmpty(b.status == 0 ? JellyfinClient::later() : b.error);
            const QString card = self->m_only.key(shelf);
            if (!card.isEmpty()) self->m_board->grid()->setAway(card, false);   // it says why
            self->showNothing();
            return;
        }
        const Items l = parseItems(b.json());
        shelf->setEmpty(shelf->property("none").toString());
        if (from > 0) shelf->addItems(l);
        else shelf->setItems(l);
        emit shelf->filled();
    });
}

void MediaPlace::itemChanged(const Item& i)
{
    for (Posters* p : shelves()) p->change(i);
}

// ---------------------------------------------------------------------------------------------------------------
// Home

QString HomePlace::libraries(const QList<Item>& views)
{
    QStringList l;
    for (const Item& v : views) l << v.id + QLatin1Char('=') + v.name + QLatin1Char('=') + v.collection;
    return l.join(QLatin1Char('\n'));
}

HomePlace::HomePlace(JellyfinClient& c, Settings& s, JellyActions& a) : MediaPlace(c, s, a, q("jellyfin_home"), {})
{
    m_board->grid()->setRowHeights(46, 76);
    m_board->add(Kind{.id = q("resume"), .name = q("Continue Watching"), .usual = QRect(0, 0, 12, 4), .least = QSize(3, 3), .fill = [this](QVBoxLayout* l) { 
        onlyWithSomething(q("resume"), m_resume = shelf(l, Posters::Wide, Posters::Row, q("Movies and episodes you have started appear here.")));
        m_resume->words = [](const Item& i) { return qMakePair(heading(i), left(i).isEmpty() ? under(i) : i.type == QLatin1String("Episode") ? QStringLiteral("%1, %2").arg(under(i), left(i)) : left(i)); };
    },
                      .tip = q("What you have started and not finished.")});
    int y = 4;
    bool shows = false, first = true;
    for (const Item& v : c.views()) shows = shows || v.collection == QLatin1String("tvshows") || v.collection.isEmpty();
    const auto next = [&] {
        if (shows)
            m_board->add(Kind{.id = q("next"), .name = q("Next Up"), .usual = QRect(0, y, 12, 4), .least = QSize(3, 3), .fill = [this](QVBoxLayout* l) { onlyWithSomething(q("next"), m_next = shelf(l, Posters::Wide, Posters::Row, q("The next episode of each show you watch appears here."))); },
                              .tip = q("The next episode of each show you watch.")});
        if (shows) y += 4;
        shows = false;
    };
    for (const Item& v : c.views()) {
        if (v.collection == QLatin1String("boxsets") || v.collection == QLatin1String("playlists") || v.collection == QLatin1String("livetv") || v.collection == QLatin1String("folders")) continue;
        const Posters::Shape shape = v.collection == QLatin1String("music") ? Posters::Square : v.collection == QLatin1String("homevideos") || v.collection == QLatin1String("musicvideos") ? Posters::Wide : Posters::Tall;
        m_board->add(Kind{.id = q("latest_") + v.id, .name = QStringLiteral("Recently Added %1").arg(v.name), .group = q("Libraries"), .usual = QRect(0, y, 12, 5), .least = QSize(3, 4),
                          .fill = [this, id = v.id, shape](QVBoxLayout* l) { onlyWithSomething(q("latest_") + id, m_latest[id] = shelf(l, shape, Posters::Row, q("Nothing is in this library yet."))); },
                          .tip = QStringLiteral("What came to %1 last.").arg(v.name), .link = q("See All"), .linked = [this, id = v.id] { emit placeWanted(QStringLiteral("library/%1/new").arg(id)); }});
        y += 5;
        if (first) next();                                        // what comes next is looked at more often than the other libraries
        first = false;
    }
    next();
    m_board->add(Kind{.id = q("favorites"), .name = q("Favorites"), .usual = QRect(0, 0, 12, 5), .atStart = false, .least = QSize(3, 4), .fill = [this](QVBoxLayout* l) { onlyWithSomething(q("favorites"), m_favorites = shelf(l, Posters::Tall, Posters::Row, q("Your favorites appear here."))); },
                      .link = q("See All"), .linked = [this] { emit placeWanted(q("favorites")); }});
    setNothing(c.views().isEmpty() ? q("You see no library yet. An administrator adds one under Libraries.") : q("Nothing is in your libraries yet."));
    startWithSomething();
}

void HomePlace::look()
{
    MediaPlace::look();
    const QPair<QString, QString> user(q("userId"), m_c.userId());
    fill(m_resume, q("/UserItems/Resume"), Query{user, {q("mediaTypes"), q("Video")}} + usualFields(), 24);
    fill(m_next, q("/Shows/NextUp"), Query{user} + usualFields(), 24);
    for (auto it = m_latest.cbegin(); it != m_latest.cend(); ++it) fill(it.value(), q("/Items/Latest"), Query{user, {q("parentId"), it.key()}} + usualFields(), 24);
    fill(m_favorites, q("/Items"), Query{user, {q("recursive"), q("true")}, {q("isFavorite"), q("true")}, {q("includeItemTypes"), q("Movie,Series,MusicAlbum,BoxSet")}, {q("sortBy"), q("SortName")}} + setFields(), 24);
}

void HomePlace::itemChanged(const Item& i)
{
    MediaPlace::itemChanged(i);
    look();                                                       // it leaves Continue Watching, another one is next
}

// ---------------------------------------------------------------------------------------------------------------
// A library

LibraryPlace::LibraryPlace(JellyfinClient& c, Settings& s, JellyActions& a) : MediaPlace(c, s, a, q("jellyfin_library"), {})
{
    m_board->grid()->setRowHeights(46, 104);
    m_board->add(Kind{.id = q("items"), .name = q("Library"), .usual = QRect(0, 0, 12, 11), .least = QSize(3, 4), .fill = [this](QVBoxLayout* l) {
        auto* row = new WrapRow(8);
        const auto box = [&](const QString& name, const QString& tip, const QStringList& widest) {
            auto* b = new QComboBox;
            b->setAccessibleName(name);
            b->setToolTip(tip);
            // As wide in every library, whatever there is to choose from in this one.
            b->ensurePolished();
            b->setSizeAdjustPolicy(QComboBox::AdjustToContents);
            b->addItems(widest);
            b->setFixedWidth(b->sizeHint().width());
            b->clear();
            row->addWidget(b);
            connect(b, &QComboBox::activated, this, [this] {
                keep();
                ask();
            });
            return b;
        };
        m_what = box(q("What"), q("What is listed."), {q("Music Videos"), q("Episodes")});
        m_sort = box(q("Sort"), q("What it is sorted by."), {q("Last Episode Added")});
        m_down = new QPushButton;
        m_down->setToolTip(q("Click for the other way round."));
        jellyparts::roomFor(m_down, {q("A to Z"), q("Best First"), q("Worst First"), q("Longest First"), q("Shortest First"), q("Newest First"), q("Oldest First")});
        row->addWidget(m_down);
        m_show = box(q("Show"), q("Which of them."), {q("Not Watched"), q("In Progress")});
        m_genre = box(q("Genre"), q("Only one genre."), {q("Action & Adventure")});
        m_count = new QLabel;
        m_count->setObjectName(q("muted"));
        row->addWidget(m_count);
        l->addLayout(row);
        m_posters = shelf(l, Posters::Tall, Posters::Grid, q("Nothing is in this library yet."));
        m_posters->setPosterWidth(m_s.jellyfinPoster);
        m_posters->setToolTip({});
        m_all = new QPushButton(q("Show All"), m_posters);
        m_all->hide();
        m_posters->installEventFilter(this);
        connect(m_all, &QPushButton::clicked, this, [this] {
            m_show->setCurrentIndex(0);
            m_genre->setCurrentIndex(0);
            keep();
            ask();
        });
        connect(m_down, &QPushButton::clicked, this, [this] {
            m_downwards = !m_downwards;
            keep();
            ask();
        });
        connect(m_sort, &QComboBox::activated, this, [this] {
            // The way round that each is most useful in: names from A, dates and ratings from the newest and the best.
            const QString by = m_sort->currentData().toString();
            m_downwards = !(by == QLatin1String("SortName") || by == QLatin1String("AlbumArtist,SortName") || by == QLatin1String("Random"));
            keep();
            ask();
        });
        connect(m_posters, &Posters::posterWidthChanged, this, [this](int px) {
            m_s.jellyfinPoster = px;
            emit settingsChanged();
        });
        connect(m_posters, &Posters::filled, this, [this] {
            const int n = m_posters->total();
            m_count->setText(QStringLiteral("%1%2").arg(core::fmt::count(n), n == 1 ? q(" title") : q(" titles")));
            m_all->setVisible(m_posters->items().isEmpty() && isFiltered());
        });
        if (!m_view.id.isEmpty()) {
            fillBoxes();
            ask();
        }
    }});
    start();
}

QString LibraryPlace::countText() const { return m_count ? m_count->text() : QString(); }

QStringList LibraryPlace::kept() const
{
    const auto it = m_s.jellyfinSort.find(m_view.id);
    return it == m_s.jellyfinSort.end() ? QStringList() : it->second;
}

void LibraryPlace::keep()
{
    // (the genre with its name: the list of all of them comes later than the first movies)
    m_s.jellyfinSort[m_view.id] = {m_sort->currentData().toString(), m_downwards ? q("down") : q("up"), m_show->currentData().toString(), m_what->currentData().toString(), m_genre->currentData().toString(),
                                   m_genre->currentIndex() > 0 ? m_genre->currentText() : QString()};
    emit settingsChanged();
}

bool LibraryPlace::isFiltered() const { return m_show && (m_show->currentIndex() > 0 || m_genre->currentIndex() > 0); }

bool LibraryPlace::eventFilter(QObject* o, QEvent* e)
{
    if (m_all && o == m_posters && (e->type() == QEvent::Resize || e->type() == QEvent::Show)) {      // under the words that say why the list is empty
        const QSize s = m_all->sizeHint();
        m_all->setGeometry((m_posters->width() - s.width()) / 2, m_posters->height() / 2 + 18, s.width(), s.height());
    }
    return MediaPlace::eventFilter(o, e);
}

void LibraryPlace::openLibrary(const Item& view, bool newest)
{
    const bool same = view.id == m_view.id && newest == m_newest && m_posters && !m_posters->items().isEmpty();
    m_view = view;
    m_newest = newest;
    m_board->grid()->setTitle(q("items"), view.name);
    emit titleChanged(view.name);
    if (!m_posters) return;                                       // the card was taken away
    if (same && m_when.isValid() && m_when.elapsed() < 5 * 60 * 1000) return;     // back from one of them: at the same place
    if (!same) fillBoxes();
    ask();
}

void LibraryPlace::fillBoxes()
{
    const QString& kind = m_view.collection;
    const bool music = kind == QLatin1String("music"), shows = kind == QLatin1String("tvshows"), movies = kind == QLatin1String("movies");
    const QStringList was = kept();
    const auto set = [](QComboBox* b, const QList<QPair<QString, QString>>& l, const QString& now) {
        const QSignalBlocker quiet(b);
        b->clear();
        for (const auto& one : l) b->addItem(one.first, one.second);
        b->setCurrentIndex(qMax(0, b->findData(now)));
        b->setVisible(l.size() > 1);
    };
    QList<QPair<QString, QString>> what;
    if (music) what = {{q("Albums"), q("MusicAlbum")}, {q("Artists"), q("MusicArtist")}, {q("Songs"), q("Audio")}};
    else if (shows) what = {{q("Shows"), q("Series")}, {q("Episodes"), q("Episode")}};
    else if (movies) what = {{q("Movies"), q("Movie")}};
    else if (kind == QLatin1String("musicvideos")) what = {{q("Music Videos"), q("MusicVideo")}};
    // (asked for as a folder, Jellyfin's list of collections is an old one: a new collection is missing until the next scan. Its own
    // page asks for the kind as well)
    else if (kind == QLatin1String("boxsets")) what = {{q("Collections"), q("BoxSet")}};
    set(m_what, what, was.value(3));
    QList<QPair<QString, QString>> sort{{q("Name"), q("SortName")}, {q("Date Added"), q("DateCreated")}};
    if (music) sort << qMakePair(q("Artist"), q("AlbumArtist,SortName")) << qMakePair(q("Year"), q("ProductionYear,SortName"));
    else sort << qMakePair(q("Release Date"), q("PremiereDate,SortName")) << qMakePair(q("Rating"), q("CommunityRating,SortName"));
    if (shows) sort << qMakePair(q("Last Episode Added"), q("DateLastContentAdded,SortName"));
    if (movies) sort << qMakePair(q("Length"), q("Runtime,SortName"));
    sort << qMakePair(q("Last Played"), q("DatePlayed,SortName")) << qMakePair(q("Random"), q("Random"));
    set(m_sort, sort, was.value(0));
    m_downwards = was.value(1) == QLatin1String("down");
    set(m_show, {{q("All"), q("all")}, {q("Not Watched"), q("new")}, {q("Watched"), q("done")}, {q("In Progress"), q("begun")}, {q("Favorites"), q("favorites")}}, was.value(2));
    QList<QPair<QString, QString>> genres{{q("All Genres"), QString()}};
    if (!was.value(4).isEmpty() && !was.value(5).isEmpty() && !m_newest) genres << qMakePair(was.value(5), was.value(4));
    set(m_genre, genres, m_newest ? QString() : was.value(4));
    m_genre->setVisible(true);
    if (m_newest) {                                               // "See All" of the ones added last
        m_what->setCurrentIndex(0);
        m_show->setCurrentIndex(0);
        m_sort->setCurrentIndex(qMax(0, m_sort->findData(q("DateCreated"))));
        m_downwards = true;
    }
    m_c.get(q("/Items/Filters2"), {{q("userId"), m_c.userId()}, {q("parentId"), m_view.id}, {q("recursive"), q("true")}}, [self = QPointer<LibraryPlace>(this), id = m_view.id, set](const JellyfinClient::Answer& a) {
        if (!self || !self->m_genre || self->m_view.id != id || !a.ok()) return;
        QList<QPair<QString, QString>> l{{q("All Genres"), QString()}};
        for (const QJsonValue& v : a.json().object().value(QLatin1String("Genres")).toArray()) l << qMakePair(v.toObject().value(QLatin1String("Name")).toString(), v.toObject().value(QLatin1String("Id")).toString());
        std::sort(l.begin() + 1, l.end(), [](const auto& x, const auto& y) { return x.first.compare(y.first, Qt::CaseInsensitive) < 0; });
        const QString chosen = self->m_genre->currentData().toString();
        set(self->m_genre, l, chosen);
        if (self->m_genre->currentData().toString() == chosen) return;
        self->keep();                                             // one that there is no more
        self->ask();
    });
}

void LibraryPlace::ask()
{
    if (!m_posters || m_view.id.isEmpty()) return;
    m_when.start();
    const QString type = m_what->currentData().toString();
    const bool down = m_downwards;
    const QString sorted = m_sort->currentData().toString().section(QLatin1Char(','), 0, 0);
    const bool names = sorted == QLatin1String("SortName") || sorted == QLatin1String("AlbumArtist"), best = sorted == QLatin1String("CommunityRating"), length = sorted == QLatin1String("Runtime");
    m_down->setText(names ? down ? q("Z to A") : q("A to Z") : best ? down ? q("Best First") : q("Worst First") : length ? down ? q("Longest First") : q("Shortest First") : down ? q("Newest First") : q("Oldest First"));
    m_down->setVisible(sorted != QLatin1String("Random"));
    m_posters->setShape(type == QLatin1String("MusicAlbum") || type == QLatin1String("MusicArtist") || type == QLatin1String("Audio") ? Posters::Square : type == QLatin1String("Episode") || type == QLatin1String("MusicVideo") || m_view.collection == QLatin1String("homevideos") ? Posters::Wide : Posters::Tall);
    Query query{{q("userId"), m_c.userId()}, {q("parentId"), m_view.id}};
    // A library of one kind lists all of that kind, whatever folders they are in; the others are folders, as they are.
    if (!type.isEmpty()) query << qMakePair(q("recursive"), q("true")) << qMakePair(q("includeItemTypes"), type);
    const QString by = m_sort->currentData().toString(), show = m_show->currentData().toString(), genre = m_genre->currentData().toString();
    const bool episodes = type == QLatin1String("Episode");
    // (episodes have numbers for names: they go show by show and season by season)
    query << qMakePair(q("sortBy"), by != QLatin1String("SortName") ? by : episodes ? q("SeriesSortName,ParentIndexNumber,IndexNumber,SortName") : type.isEmpty() ? q("IsFolder,SortName") : by)
          << qMakePair(q("sortOrder"), down ? q("Descending") : q("Ascending"));
    m_posters->words = {};
    if (episodes) m_posters->words = [](const Item& i) { return qMakePair(i.name, QStringList{i.series, i.season >= 0 && i.episode >= 0 ? QStringLiteral("S%1 E%2").arg(i.season).arg(i.episode) : under(i)}.join(q(" · "))); };
    if (show == QLatin1String("new")) query << qMakePair(q("isPlayed"), q("false"));
    if (show == QLatin1String("done")) query << qMakePair(q("isPlayed"), q("true"));
    if (show == QLatin1String("begun")) query << qMakePair(q("filters"), q("IsResumable"));
    if (show == QLatin1String("favorites")) query << qMakePair(q("isFavorite"), q("true"));
    if (!genre.isEmpty()) query << qMakePair(q("genreIds"), genre);
    m_posters->setProperty("none", isFiltered() ? q("Nothing matches these filters.\n\n") : q("Nothing is in this library yet."));
    m_all->hide();
    fill(m_posters, q("/Items"), query + (type == QLatin1String("BoxSet") ? setFields() : usualFields()), kPage);
}

void LibraryPlace::setsChanged()
{
    if (m_view.collection != QLatin1String("boxsets")) return;
    m_when.invalidate();                                          // (asked for anew when it is opened again)
    if (isVisible()) ask();
}

void LibraryPlace::look()
{
    MediaPlace::look();
    ask();
}

// ---------------------------------------------------------------------------------------------------------------
// Favorites, a search

FavoritesPlace::FavoritesPlace(JellyfinClient& c, Settings& s, JellyActions& a) : MediaPlace(c, s, a, q("jellyfin_favorites"), {})
{
    m_board->grid()->setRowHeights(46, 54);      // (posters about as wide as a library's)
    const auto add = [this](const char* id, const char* name, const char* type, Posters::Shape shape, const QRect& usual, bool atStart) {
        m_board->add(Kind{.id = q(id), .name = q(name), .usual = usual, .atStart = atStart, .least = QSize(3, 3), .fill = [this, type = q(type), shape, id = q(id)](QVBoxLayout* l) {
            m_rows << qMakePair(type, shelf(l, shape, Posters::Row, q("No favorites here yet. A right-click on something adds it.")));
            onlyWithSomething(id, m_rows.last().second);
        }});
    };
    add("movies", "Movies", "Movie", Posters::Tall, QRect(0, 0, 12, 5), true);
    add("shows", "Shows", "Series", Posters::Tall, QRect(0, 5, 12, 5), true);
    add("episodes", "Episodes", "Episode", Posters::Wide, QRect(0, 10, 12, 4), true);
    add("collections", "Collections", "BoxSet", Posters::Tall, QRect(0, 14, 12, 5), true);
    add("albums", "Albums", "MusicAlbum", Posters::Square, QRect(0, 19, 12, 4), true);
    add("songs", "Songs", "Audio", Posters::Square, QRect(0, 23, 12, 4), true);
    add("artists", "Artists", "MusicArtist", Posters::Square, QRect(0, 27, 12, 4), true);
    setNothing(q("You have no favorites yet.\nA right-click on a movie, a show or an album adds it."));
    startWithSomething();
}

void FavoritesPlace::look()
{
    MediaPlace::look();
    for (const auto& r : std::as_const(m_rows))
        fill(r.second, q("/Items"), Query{{q("userId"), m_c.userId()}, {q("recursive"), q("true")}, {q("isFavorite"), q("true")}, {q("includeItemTypes"), r.first}, {q("sortBy"), q("SortName")}} + (r.first.contains(QLatin1String("BoxSet")) ? setFields() : usualFields()));
}

void FavoritesPlace::itemChanged(const Item& i)
{
    MediaPlace::itemChanged(i);
    look();
}

SearchPlace::SearchPlace(JellyfinClient& c, Settings& s, JellyActions& a) : MediaPlace(c, s, a, q("jellyfin_search"), {})
{
    m_board->grid()->setRowHeights(46, 54);
    const auto add = [this](const char* id, const char* name, const char* type, Posters::Shape shape, const QRect& usual, bool atStart) {
        m_board->add(Kind{.id = q(id), .name = q(name), .usual = usual, .atStart = atStart, .least = QSize(3, 3), .fill = [this, type = q(type), shape, id = q(id)](QVBoxLayout* l) {
            m_rows << qMakePair(type, shelf(l, shape, Posters::Row, q("Nothing has that name.")));
            onlyWithSomething(id, m_rows.last().second);
        }});
    };
    add("titles", "Movies and Shows", "Movie,Series,MusicVideo,Video", Posters::Tall, QRect(0, 0, 12, 5), true);
    add("episodes", "Episodes", "Episode", Posters::Wide, QRect(0, 5, 12, 4), true);
    add("collections", "Collections and Playlists", "BoxSet,Playlist", Posters::Tall, QRect(0, 9, 12, 5), true);
    add("music", "Music", "MusicAlbum,Audio", Posters::Square, QRect(0, 14, 12, 4), true);
    add("people", "People", "Person", Posters::Tall, QRect(0, 18, 12, 5), true);
    startWithSomething();
}

void SearchPlace::open(const QString& text)
{
    m_text = text.trimmed();
    emit titleChanged(m_text.isEmpty() ? q("Search") : QStringLiteral("“%1”").arg(m_text));
    setNothing(QStringLiteral("Nothing in Jellyfin is called “%1”.").arg(m_text));
    look();
}

void SearchPlace::look()
{
    MediaPlace::look();
    for (const auto& r : std::as_const(m_rows)) {
        if (m_text.isEmpty()) {
            clear(r.second);
            continue;
        }
        if (r.first == QLatin1String("Person")) fill(r.second, q("/Persons"), Query{{q("userId"), m_c.userId()}, {q("searchTerm"), m_text}, {q("fields"), q("PrimaryImageAspectRatio")}}, 24, true);
        else fill(r.second, q("/Items"), Query{{q("userId"), m_c.userId()}, {q("recursive"), q("true")}, {q("searchTerm"), m_text}, {q("includeItemTypes"), r.first}} + (r.first.contains(QLatin1String("BoxSet")) ? setFields() : usualFields()), 40, true);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// The card with the poster

namespace jellyparts {

class About::Picture : public QWidget {
public:
    explicit Picture(JellyfinClient& c) : m_c(c) { connect(&c, &JellyfinClient::pictureReady, this, qOverload<>(&QWidget::update)); }
    void set(const Item& i)
    {
        m_item = i;
        const bool square = i.type.startsWith(QLatin1String("Music")) || i.type == QLatin1String("Audio") || i.type == QLatin1String("Playlist");
        shape = i.type == QLatin1String("Episode") || i.type == QLatin1String("Video") || i.type == QLatin1String("MusicVideo") ? 16.0 / 9 : square ? 1.0 : 2.0 / 3;
        update();
    }
    double shape = 2.0 / 3;

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        QPainterPath path;
        path.addRoundedRect(rect(), 7, 7);
        p.fillPath(path, dash::thin(palette(), 0.09));
        const QPixmap pm = m_c.picture(shape > 1.2 ? m_item.wide : m_item.poster, (QSizeF(size()) * devicePixelRatioF()).toSize());
        if (pm.isNull()) {
            posters::noPicture(&p, rect(), m_item, palette());
        } else {
            const double s = qMax(double(width()) / pm.width(), double(height()) / pm.height());
            QBrush b(pm);
            b.setTransform(QTransform::fromTranslate((width() - pm.width() * s) / 2, (height() - pm.height() * s) / 2).scale(s, s));
            p.fillPath(path, b);
        }
        posters::marks(&p, rect(), m_item, palette());
    }

private:
    JellyfinClient& m_c;
    Item m_item;
};

About::About(JellyfinClient& c, JellyActions& a, QWidget* parent) : QWidget(parent), m_c(c), m_do(a)
{
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* in = new QWidget;
    outer->addWidget(dash::scrolled(in));
    auto* h = new QHBoxLayout(in);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(18);
    m_picture = new Picture(c);
    h->addWidget(m_picture, 0, Qt::AlignTop);
    auto* right = new QVBoxLayout;
    right->setSpacing(8);
    m_where = jellyparts::text({}, "muted");
    m_where->setTextFormat(Qt::RichText);
    m_where->setTextInteractionFlags(Qt::TextBrowserInteraction);
    connect(m_where, &QLabel::linkActivated, this, &About::opened);
    right->addWidget(m_where);
    m_title = new QLabel;
    m_title->setObjectName(q("mediaTitle"));
    m_title->setTextFormat(Qt::RichText);
    m_title->setWordWrap(true);
    m_title->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_facts = jellyparts::text({}, "muted");
    m_overview = jellyparts::text({});
    right->addWidget(m_title);
    right->addWidget(m_facts);
    right->addWidget(m_overview);
    auto* row = new WrapRow(8);
    m_play = new QToolButton;
    m_play->setObjectName(q("primary"));
    m_play->setPopupMode(QToolButton::MenuButtonPopup);
    auto* menu = new QMenu(m_play);
    menu->setToolTipsVisible(true);
    m_play->setMenu(menu);
    connect(menu, &QMenu::aboutToShow, this, [this, menu] {
        menu->clear();
        m_do.addTargets(menu, m_item);
    });
    connect(m_play, &QToolButton::clicked, this, [this] { m_do.play(m_item); });
    row->addWidget(m_play);
    m_buttons[q("watched")] = jellyparts::button(row, {}, [this] { m_do.setPlayed(m_item, !m_item.played); });
    m_buttons[q("favorite")] = jellyparts::button(row, {}, [this] { m_do.setFavorite(m_item, !m_item.favorite); });
    // (their words change with a click: they keep their places)
    roomFor(m_buttons[q("watched")], {q("Mark as Watched"), q("Mark as Unwatched")});
    roomFor(m_buttons[q("favorite")], {q("Add to Favorites"), q("Remove From Favorites")});
    m_more = menus::moreButton(row, [this] {
        auto* m = new QMenu(this);
        if (m_item.type != QLatin1String("Person")) {
            add(m, q("&Show in Files"), whyNoFiles(), [this] { m_do.showInFiles(m_item); }, q("Opens its folder on the Files page."));
            m->addSeparator();
        }
        m_do.addOthers(m, m_item);
        return m;
    });
    m_play->ensurePolished();
    m_play->setFixedHeight(m_buttons[q("watched")]->sizeHint().height());
    right->addSpacing(4);
    right->addLayout(row);
    right->addSpacing(8);
    m_rows = new Rows(Rows::Facts);
    connect(m_rows, &Rows::opened, this, &About::opened);
    right->addWidget(m_rows);
    right->addStretch(1);
    h->addLayout(right, 1);
}

void About::set(const Item& i)
{
    m_item = i;
    m_picture->set(i);
    const bool person = i.type == QLatin1String("Person"), part = i.type == QLatin1String("Episode") || i.type == QLatin1String("Season");
    // An episode's show and season are over its name, the year of the others is beside it.
    const QString more = person || (part && !i.series.isEmpty()) ? QString() : under(i);
    const QString show = part && !i.series.isEmpty() ? i.series.toHtmlEscaped() : QString();
    m_where->setText(show.isEmpty() ? QString() : (i.seriesId.isEmpty() ? show : QStringLiteral("<a href=\"series\" style=\"text-decoration:none; font-weight:600\">%1</a>").arg(show)) + (i.type == QLatin1String("Season") ? QString() : QStringLiteral("&nbsp;&nbsp;%1").arg(under(i).toHtmlEscaped())));
    m_where->setVisible(!m_where->text().isEmpty());
    m_title->setText(i.name.toHtmlEscaped() + (more.isEmpty() ? QString() : QStringLiteral(" <span style=\"font-weight:400; color:%1\">%2</span>").arg(palette().color(QPalette::PlaceholderText).name(), more.toHtmlEscaped())));
    m_facts->setText(facts(i));
    m_facts->setVisible(!m_facts->text().isEmpty());
    m_overview->setText(i.overview);
    m_overview->setVisible(!i.overview.isEmpty());
    const bool plays = i.plays() || i.type == QLatin1String("Series") || i.type == QLatin1String("MusicAlbum") || i.type == QLatin1String("Playlist") || i.type == QLatin1String("BoxSet") || i.type == QLatin1String("MusicArtist");
    m_play->setVisible(plays && !i.empty);
    m_play->setText(i.at > 0 ? QStringLiteral("Continue at %1").arg(clock(i.at)) : q("Play"));
    const bool sound = i.type == QLatin1String("MusicAlbum") || i.type == QLatin1String("Audio");
    m_buttons.value(q("watched"))->setText(sound ? i.played ? q("Mark as Not Played") : q("Mark as Played") : i.played ? q("Mark as Unwatched") : q("Mark as Watched"));
    m_buttons.value(q("watched"))->setVisible(!person && !i.empty && i.type != QLatin1String("Playlist") && i.type != QLatin1String("MusicArtist"));
    m_buttons.value(q("favorite"))->setText(i.favorite ? q("Remove From Favorites") : q("Add to Favorites"));
    m_buttons.value(q("favorite"))->setVisible(!person);
    m_more->setVisible(!i.id.isEmpty());
    QList<Rows::Row> l;
    const auto line = [&l](const char* name, const QString& what, const char* key = "") {
        if (!what.isEmpty()) l << Rows::Row{.name = q(name), .text = what, .key = q(key)};
    };
    if (i.type == QLatin1String("MusicAlbum") || i.type == QLatin1String("Audio")) line("Artist", i.artist);
    line(i.directors.size() == 1 ? "Director" : "Directors", i.directors.join(q(", ")));
    line("With", i.cast.mid(0, 8).join(q(", ")));
    line(i.studios.size() == 1 ? "Studio" : "Studios", i.studios.mid(0, 4).join(q(", ")));
    if (!person && !i.path.isEmpty()) l << Rows::Row{.name = i.folder ? q("Folder") : q("File"), .text = i.path, .key = whyNoFiles().isEmpty() ? q("files") : QString(), .tip = i.path + (whyNoFiles().isEmpty() ? q("\nA click opens its folder on the Files page.") : QString())};
    m_rows->setRows(l);
    m_rows->setVisible(!l.isEmpty());
    fit();
}

QString About::whyNoFiles() const { return m_c.isAdmin() || !m_item.path.isEmpty() ? QString() : q("Jellyfin tells the folder only to administrators."); }

QString About::text() const
{
    static const QRegularExpression tags(q("<[^>]*>"));
    return QStringList{m_where->text().remove(tags).replace(q("&nbsp;"), q(" ")), m_title->text().remove(tags), m_facts->text(), m_overview->text(), m_rows->shownText()}.join(QLatin1Char('\n'));
}

void About::fit()
{
    // As high as the card, unless that takes the words their room.
    const bool wide = m_picture->shape > 1.2;
    int w = qBound(84, qRound(width() * 0.36), wide ? 560 : 320);
    int h = qRound(w / m_picture->shape);
    const int most = qMax(120, height());
    if (h > most) {
        h = most;
        w = qRound(h * m_picture->shape);
    }
    m_picture->setFixedSize(w, h);
}

void About::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    fit();
}

// ---- Check ----
Checks::Checks(QWidget* parent) : QWidget(parent)
{
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* in = new QWidget;
    outer->addWidget(dash::scrolled(in));
    auto* v = new QVBoxLayout(in);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(8);
    m_rows = new Rows(Rows::Facts);
    v->addWidget(m_rows);
    m_later = jellyparts::text(q("Jellyfin doesn't answer: the rest can't be checked now."), "muted");
    m_later->hide();
    v->addWidget(m_later);
    m_lines = new QVBoxLayout;
    m_lines->setSpacing(5);
    v->addLayout(m_lines);
    v->addStretch(1);
}

void Checks::set(const Item& i, bool whole, bool away)
{
    QList<Rows::Row> l;
    const auto line = [&l](const char* name, const QString& what) {
        if (!what.isEmpty()) l << Rows::Row{.name = q(name), .text = what};
    };
    if (!i.streams.isEmpty()) {
        line("Video", videoText(i));
        line("Sound", soundText(i));
        line("Subtitles", subtitleText(i));
    }
    if (i.size > 0) line("Size", core::fmt::size(i.size));
    if (!i.folder) line("Kind of File", kindOfFile(i));
    if (i.type == QLatin1String("Series")) {
        line("State", i.status == QLatin1String("Continuing") ? q("More episodes are coming") : i.status == QLatin1String("Ended") ? q("Ended") : i.status);
        if (i.children > 0) line("Seasons", core::fmt::count(i.children));
        line("Left to Watch", i.unplayed > 0 ? core::fmt::countOf(i.unplayed, q("episode"), q("episodes")) : q("Nothing"));
    }
    if (i.added.isValid()) line("Added", QLocale::system().toString(i.added.toLocalTime().date(), QLocale::ShortFormat));
    m_rows->setRows(l);
    // A list's item doesn't have everything: it isn't judged before the rest is here ("Not matched" stood beside every film
    // while Jellyfin was away).
    m_later->setVisible(!whole && away);
    const QList<Check> all = whole ? core::jelly::checks(i) : QList<Check>();
    while (m_labels.size() > all.size()) delete m_labels.takeLast();
    while (m_labels.size() < all.size()) {
        auto* t = new pathcells::SignLabel;
        t->setObjectName(q("checkLine"));
        t->setWordWrap(true);
        m_lines->addWidget(t);
        m_labels << t;
    }
    for (int k = 0; k < all.size(); ++k) {
        pathcells::SignLabel* t = m_labels.at(k);
        t->setText(all.at(k).text);
        t->setSign(all.at(k).ok ? q("check") : all.at(k).bad ? q("close") : q("alert"));
        t->setToolTip(all.at(k).tip);
        const QString tone = all.at(k).ok ? q("ok") : all.at(k).bad ? q("err") : q("warn");
        if (t->property("tone").toString() == tone) continue;
        t->setProperty("tone", tone);
        t->style()->unpolish(t);
        t->style()->polish(t);
    }
}

QString Checks::text() const
{
    QStringList l{m_rows->shownText()};
    if (!m_later->isHidden()) l << m_later->text();
    for (const pathcells::SignLabel* t : m_labels) l << (t->sign() == QLatin1String("check") ? q("✓ ") : t->sign() == QLatin1String("close") ? q("✕ ") : q("! ")) + t->text();
    return l.join(QLatin1Char('\n'));
}

// ---- Play On ----
PlayOn::PlayOn(JellyActions& a, QWidget* parent) : QWidget(parent), m_do(a)
{
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* in = new QWidget;
    outer->addWidget(dash::scrolled(in));
    m_v = new QVBoxLayout(in);
    m_v->setContentsMargins(0, 0, 0, 0);
    m_v->setSpacing(6);
    m_v->addStretch(1);
}

void PlayOn::set(const Item& i)
{
    m_item = i;
    const QList<JellyActions::Target> all = m_do.targets();
    const QString usual = m_do.usual();
    QStringList now{usual};
    for (const JellyActions::Target& t : all) now << t.id + QLatin1Char('=') + t.name + QLatin1Char('=') + t.whyNot;
    if (now == m_shown) return;
    m_shown = now;
    m_buttons.clear();
    while (m_v->count() > 1) {
        QWidget* w = m_v->takeAt(0)->widget();
        w->setParent(nullptr);
        w->deleteLater();
    }
    for (const JellyActions::Target& t : all) {
        auto* row = new QWidget;
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        auto* name = new QLabel(t.name);
        name->setTextFormat(Qt::PlainText);
        name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        name->setToolTip(t.whyNot.isEmpty() ? t.name : t.whyNot);
        h->addWidget(name, 1);
        const bool browser = t.id == QLatin1String("browser");
        QPushButton* b = jellyparts::button(h, browser ? q("Open") : q("Play"), [this, id = t.id] { m_do.play(m_item, id); });
        if (t.id == usual) b->setObjectName(q("primary"));
        roomFor(b, {q("Open"), q("Play")});
        may(b, t.whyNot, browser ? q("Opens its page of Jellyfin.") : t.id == QLatin1String("vlc") ? q("The file as it is, from the server. Jellyfin doesn't learn how far you watched.") : QString());
        m_buttons.insert(t.id, b);
        m_v->insertWidget(m_v->count() - 1, row);
    }
    int widest = 0;                                       // all of one width, the filled one has wider sides
    for (QPushButton* b : std::as_const(m_buttons)) widest = qMax(widest, qMax(b->minimumWidth(), b->sizeHint().width()));
    for (QPushButton* b : std::as_const(m_buttons)) b->setMinimumWidth(widest);
}

}  // namespace jellyparts

// ---------------------------------------------------------------------------------------------------------------
// The page of one thing

void ItemPlace::addAbout(const QRect& usual)
{
    m_board->add(Kind{.id = q("about"), .name = q("About"), .usual = usual, .least = QSize(3, 4), .fill = [this](QVBoxLayout* l) {
        m_about = new jellyparts::About(m_c, m_do);
        l->addWidget(m_about, 1);
        connect(m_about, &jellyparts::About::opened, this, [this](const QString& what) {
            if (what == QLatin1String("files")) return m_do.showInFiles(m_item);
            Item i;
            i.id = what == QLatin1String("series") ? m_item.seriesId : QString();
            i.type = q("Series");
            i.name = m_item.series;
            if (!i.id.isEmpty()) emit m_do.openWanted(i);
        });
    }});
}

void ItemPlace::addChecks(const QRect& usual, const QString& name)
{
    m_board->add(Kind{.id = q("check"), .name = name, .usual = usual, .least = QSize(3, 3), .fill = [this](QVBoxLayout* l) { l->addWidget(m_checks = new jellyparts::Checks, 1); }, .tip = q("What the file is, whether Jellyfin knows which title it is, and whether devices can play it as it is.")});
}

void ItemPlace::addPlayOn(const QRect& usual, bool atStart)
{
    m_board->add(Kind{.id = q("play"), .name = q("Play On"), .usual = usual, .atStart = atStart, .least = QSize(3, 2), .fill = [this](QVBoxLayout* l) { l->addWidget(m_playOn = new jellyparts::PlayOn(m_do), 1); }, .tip = q("This computer, the browser, and the devices where Jellyfin is open now.")});
}

void ItemPlace::addLike(const QRect& usual, bool atStart)
{
    m_board->add(Kind{.id = q("like"), .name = q("More Like This"), .usual = usual, .atStart = atStart, .least = QSize(3, 3), .fill = [this](QVBoxLayout* l) { m_like = shelf(l, Posters::Tall, Posters::Row, q("Nothing else is like it.")); }});
}

void ItemPlace::addCast(const QRect& usual)
{
    m_board->add(Kind{.id = q("cast"), .name = q("Cast"), .usual = usual, .atStart = false, .least = QSize(3, 3), .fill = [this](QVBoxLayout* l) {
        m_cast = shelf(l, Posters::Tall, Posters::Row, q("Jellyfin doesn't know who is in it."));
        m_cast->words = [](const Item& i) { return qMakePair(i.name, i.overview); };
    }});
}

void ItemPlace::showItem(const Item& i)
{
    m_whole = false;
    m_item = i;
    emit titleChanged(heading(i));
    m_board->grid()->setTitle(q("about"), kindName(i));
    for (Posters* p : shelves()) clear(p);
    refill();
    shown();
    look();
}

void ItemPlace::look()
{
    MediaPlace::look();
    if (m_item.id.isEmpty()) return;
    m_c.get(q("/Items/") + m_item.id, {{q("userId"), m_c.userId()}}, [self = QPointer<ItemPlace>(this), id = m_item.id](const JellyfinClient::Answer& a) {
        if (!self || self->m_item.id != id) return;
        if (!a.ok()) {
            if (a.status != 0) emit self->said(a.error, true);
            if (a.status != 0 || self->m_whole) return;
            self->refill();                                       // (the top of the page says what is wrong)
            for (Posters* p : self->shelves())
                if (p->items().isEmpty()) p->setEmpty(JellyfinClient::later());
            return;
        }
        self->m_item = parseItem(a.json().object());
        self->m_whole = true;
        emit self->titleChanged(heading(self->m_item));
        self->m_board->grid()->setTitle(q("about"), kindName(self->m_item));
        self->refill();
        self->shown();
        self->related();
    });
}

void ItemPlace::refill()
{
    if (m_about) m_about->set(m_item);
    if (m_checks) m_checks->set(m_item, m_whole, m_c.state() == JellyfinClient::Away);
    if (m_playOn) m_playOn->set(m_item);
    if (m_cast && m_whole) {
        Items l;
        for (const Person& p : m_item.people) {
            Item i;
            i.id = p.id;
            i.type = q("Person");
            i.name = p.name;
            i.overview = p.role;
            i.poster = p.picture;
            l.items << i;
        }
        l.total = int(l.items.size());
        m_cast->setEmpty(m_cast->property("none").toString());
        m_cast->setItems(l);
    }
}

void ItemPlace::itemChanged(const Item& i)
{
    MediaPlace::itemChanged(i);
    if (i.id != m_item.id) return;
    m_item.played = i.played;
    m_item.favorite = i.favorite;
    m_item.at = i.at;
    m_item.unplayed = i.unplayed;
    refill();
    shown();
}

void ItemPlace::renewed(const QString& id)
{
    if (id == m_item.id) look();
}

void ItemPlace::askLike() { fill(m_like, QStringLiteral("/Items/%1/Similar").arg(m_item.id), Query{{q("userId"), m_c.userId()}} + usualFields(), 20); }

// ---- the film that plays ----
PlayerPlace::PlayerPlace(JellyfinClient& c, Settings& s, JellyActions& a, Player& p) : JellyPlace(c, s, a, q("jellyfin_player"), {})
{
    m_cards = new PlayerCards(m_board, p, q("jellyfin"));
    start();
}

// ---- a movie ----
TitlePlace::TitlePlace(JellyfinClient& c, Settings& s, JellyActions& a) : ItemPlace(c, s, a, q("jellyfin_title"), {{JellyfinClient::Sessions, 10}})
{
    m_board->grid()->setRowHeights(46, 76);
    addAbout(QRect(0, 0, 8, 7));
    addChecks(QRect(8, 0, 4, 4), q("Check"));
    addPlayOn(QRect(8, 4, 4, 3));
    addLike(QRect(0, 7, 12, 5), true);
    addCast(QRect(0, 0, 12, 5));
    start();
}
void TitlePlace::shown() {}
void TitlePlace::related() { askLike(); }

// ---- an episode ----
EpisodePlace::EpisodePlace(JellyfinClient& c, Settings& s, JellyActions& a) : ItemPlace(c, s, a, q("jellyfin_episode"), {{JellyfinClient::Sessions, 10}})
{
    m_board->grid()->setRowHeights(46, 70);
    addAbout(QRect(0, 0, 8, 6));
    addChecks(QRect(8, 0, 4, 4), q("Check"));
    addPlayOn(QRect(8, 4, 4, 2));
    m_board->add(Kind{.id = q("season"), .name = q("More of This Season"), .usual = QRect(0, 6, 12, 4), .least = QSize(3, 3), .fill = [this](QVBoxLayout* l) {
        m_others = shelf(l, Posters::Wide, Posters::Row, q("This season has no other episodes."));
        m_others->words = [](const Item& i) { return qMakePair(i.episode >= 0 ? QStringLiteral("%1. %2").arg(i.episode).arg(i.name) : i.name, left(i).isEmpty() ? length(i.ticks) : left(i)); };
        connect(m_others, &Posters::filled, this, [this] { m_others->reveal(m_item.id); });
    }});
    addCast(QRect(0, 0, 12, 5));
    start();
}

void EpisodePlace::shown()
{
    if (!m_others) return;
    m_others->setChosen(m_item.id);
    m_others->reveal(m_item.id);
}

void EpisodePlace::related()
{
    if (m_others && !m_item.seriesId.isEmpty()) {
        Query query{{q("userId"), m_c.userId()}};
        if (!m_item.seasonId.isEmpty()) query << qMakePair(q("seasonId"), m_item.seasonId);
        fill(m_others, QStringLiteral("/Shows/%1/Episodes").arg(m_item.seriesId), query + usualFields(), 200);
    }
}

// ---- a show ----
ShowPlace::ShowPlace(JellyfinClient& c, Settings& s, JellyActions& a) : ItemPlace(c, s, a, q("jellyfin_show"), {{JellyfinClient::Sessions, 10}})
{
    m_board->grid()->setRowHeights(36, 64);                       // (all of it fits into a window 1000 high)
    addAbout(QRect(0, 0, 8, 8));
    m_board->add(Kind{.id = q("next"), .name = q("Next Episode"), .usual = QRect(8, 0, 4, 4), .least = QSize(3, 3), .fill = [this](QVBoxLayout* l) {
        m_next = shelf(l, Posters::Wide, Posters::Row, q("You have watched all of it."));
        m_next->words = [](const Item& i) { return qMakePair(i.name, under(i)); };
    }});
    addChecks(QRect(8, 4, 4, 4), q("Check"));
    m_board->add(Kind{.id = q("seasons"), .name = q("Seasons"), .usual = QRect(0, 8, 12, 4), .least = QSize(3, 3), .fill = [this](QVBoxLayout* l) {
        m_seasons = shelf(l, Posters::Tall, Posters::Row, q("Jellyfin found no seasons."));
        m_seasons->words = [](const Item& i) { return qMakePair(i.name, i.unplayed > 0 ? QStringLiteral("%1 left").arg(i.unplayed) : i.played ? q("Watched") : QString()); };
        // A season isn't gone to: its episodes are shown under it.
        disconnect(m_seasons, &Posters::opened, nullptr, nullptr);
        connect(m_seasons, &Posters::opened, this, [this](const Item& i) { chooseSeason(i.id); });
        connect(m_seasons, &Posters::filled, this, [this] {
            // The one that was asked for, else the first that isn't watched, else the first.
            const QList<Item> all = m_seasons->items();
            QString id;
            for (const Item& i : all)
                if (i.id == (m_wanted.isEmpty() ? m_season : m_wanted)) id = i.id;
            for (const Item& i : all)
                if (id.isEmpty() && !i.played && i.season != 0 && i.episode != 0) id = i.id;
            m_wanted.clear();
            if (id.isEmpty() && !all.isEmpty()) id = all.first().id;
            m_season.clear();
            chooseSeason(id);
        });
    }, .tip = q("A click shows a season's episodes.")});
    m_board->add(Kind{.id = q("episodes"), .name = q("Episodes"), .usual = QRect(0, 12, 12, 5), .least = QSize(3, 3), .fill = [this](QVBoxLayout* l) {
        m_episodes = shelf(l, Posters::Wide, Posters::Row, q("Jellyfin found no episodes."));
        connect(m_episodes, &Posters::filled, this, [this] {      // where one goes on
            for (const Item& i : m_episodes->items())
                if (!i.played) return m_episodes->reveal(i.id);
        });
        m_episodes->words = [](const Item& i) { return qMakePair(i.episode >= 0 ? QStringLiteral("%1. %2").arg(i.episode).arg(i.name) : i.name, left(i).isEmpty() ? length(i.ticks) : left(i)); };
    }});
    addPlayOn(QRect(0, 0, 4, 3), false);                          // (Play's own menu has the same choice)
    addLike(QRect(0, 0, 12, 5), false);
    addCast(QRect(0, 0, 12, 5));
    start();
}

void ShowPlace::shown()
{
    if (m_whole) m_board->grid()->setAway(q("seasons"), m_item.children < 2);
}

void ShowPlace::related()
{
    const QPair<QString, QString> user(q("userId"), m_c.userId());
    fill(m_next, q("/Shows/NextUp"), Query{user, {q("seriesId"), m_item.id}} + usualFields(), 1);
    if (m_seasons) fill(m_seasons, QStringLiteral("/Shows/%1/Seasons").arg(m_item.id), Query{user} + usualFields(), 200);
    else askEpisodes();                                           // without that card: all episodes
    askLike();
}

void ShowPlace::chooseSeason(const QString& id)
{
    if (!m_seasons || m_seasons->items().isEmpty()) {             // they are still on their way
        m_wanted = id;
        return;
    }
    m_season = id;
    m_seasons->setChosen(id);
    askEpisodes();
}

void ShowPlace::askEpisodes()
{
    if (!m_episodes || m_item.id.isEmpty()) return;
    QString name;
    if (m_seasons)
        for (const Item& i : m_seasons->items())
            if (i.id == m_season) name = i.name;
    m_board->grid()->setTitle(q("episodes"), name.isEmpty() ? q("Episodes") : QStringLiteral("Episodes of %1").arg(name));
    Query query{{q("userId"), m_c.userId()}};
    if (!m_season.isEmpty()) query << qMakePair(q("seasonId"), m_season);
    fill(m_episodes, QStringLiteral("/Shows/%1/Episodes").arg(m_item.id), query + usualFields(), 200);
}

void ShowPlace::itemChanged(const Item& i)
{
    ItemPlace::itemChanged(i);
    if (i.seriesId == m_item.id || i.id == m_item.id) look();     // what is left, and what is next
}

// ---- an album, a collection, a playlist, a person ----
SetPlace::SetPlace(JellyfinClient& c, Settings& s, JellyActions& a, bool person) : ItemPlace(c, s, a, person ? q("jellyfin_person") : q("jellyfin_set"), {{JellyfinClient::Sessions, 10}})
{
    m_board->grid()->setRowHeights(46, 76);
    addAbout(QRect(0, 0, 5, person ? 12 : 8));                    // (somebody's life is a long text, and nobody can be played)
    m_board->add(Kind{.id = q("items"), .name = q("In It"), .usual = QRect(5, 0, 7, 12), .least = QSize(4, 4), .fill = [this](QVBoxLayout* l) {
        m_stack = new QStackedWidget;
        auto* one = new QWidget;
        auto* v = new QVBoxLayout(one);
        v->setContentsMargins(0, 0, 0, 0);
        m_posters = shelf(v, Posters::Tall, Posters::Grid, q("Nothing is in it."));
        auto* two = new QWidget;
        auto* w = new QVBoxLayout(two);
        w->setContentsMargins(0, 0, 0, 0);
        m_songs = list(w, {.key = q("jellyfin_songs"), .headers = {q("Song"), q("Artist"), q("Length"), QString()}, .kinds = {RowKind::Name, RowKind::Text, RowKind::Text, RowKind::Menu}, .columns = {.widths = {300, 160, 80, 44}, .sortColumn = 0, .least = {0, 90, 0, 44}}});
        m_songs->menuFor = [this](const QString& id) -> QMenu* {
            for (const Item& i : std::as_const(m_tracks))
                if (i.id == id) return m_do.menuFor(i);
            return nullptr;
        };
        connect(m_songs, &List::opened, this, [this](const QString& id) {
            for (const Item& i : std::as_const(m_tracks))
                if (i.id == id) m_do.play(i);
        });
        m_stack->addWidget(one);
        m_stack->addWidget(two);
        l->addWidget(m_stack, 1);
    }});
    if (!person) addPlayOn(QRect(0, 8, 5, 4));
    if (!person) addLike(QRect(0, 0, 12, 5), false);
    start();
}

void SetPlace::shown()
{
    const bool album = m_item.type == QLatin1String("MusicAlbum");
    m_board->grid()->setTitle(q("items"), album ? q("Songs") : m_item.type == QLatin1String("Person") ? q("In Your Libraries") : m_item.type == QLatin1String("MusicArtist") ? q("Albums") : q("In It"));
    if (m_stack) m_stack->setCurrentIndex(album ? 1 : 0);
}

void SetPlace::related()
{
    if (m_like) askLike();
    if (!m_stack) return;
    const QPair<QString, QString> user(q("userId"), m_c.userId());
    if (m_item.type == QLatin1String("MusicAlbum")) {
        m_c.get(q("/Items"), {user, {q("parentId"), m_item.id}, {q("recursive"), q("true")}, {q("includeItemTypes"), q("Audio")}, {q("sortBy"), q("ParentIndexNumber,IndexNumber,SortName")}}, [self = QPointer<SetPlace>(this), id = m_item.id](const JellyfinClient::Answer& a) {
            if (!self || self->m_item.id != id || !self->m_songs) return;
            self->m_tracks = parseItems(a.json()).items;
            QList<QList<QStandardItem*>> rows;
            int n = 0;
            for (const Item& i : std::as_const(self->m_tracks)) {
                QList<QStandardItem*> r = List::row(i.id, i.episode > 0 ? QStringLiteral("%1. %2").arg(i.episode).arg(i.name) : i.name, i.favorite ? QStringList{q("info|Favorite")} : QStringList());
                r.first()->setData(n++, pagetable::kSortRole);
                r << List::cell(i.artist) << List::cell(clock(i.ticks), i.ticks) << List::dots();
                rows << r;
            }
            self->m_songs->put(rows, a.ok() ? q("Nothing is in it.") : a.error);
        });
        return;
    }
    m_posters->setShape(m_item.type == QLatin1String("MusicArtist") ? Posters::Square : Posters::Tall);
    if (m_item.type == QLatin1String("Playlist")) fill(m_posters, QStringLiteral("/Playlists/%1/Items").arg(m_item.id), Query{user} + usualFields(), kPage);
    else if (m_item.type == QLatin1String("Person")) fill(m_posters, q("/Items"), Query{user, {q("personIds"), m_item.id}, {q("recursive"), q("true")}, {q("includeItemTypes"), q("Movie,Series")}, {q("sortBy"), q("PremiereDate,SortName")}, {q("sortOrder"), q("Descending")}} + usualFields(), kPage);
    else if (m_item.type == QLatin1String("MusicArtist")) fill(m_posters, q("/Items"), Query{user, {q("albumArtistIds"), m_item.id}, {q("recursive"), q("true")}, {q("includeItemTypes"), q("MusicAlbum")}, {q("sortBy"), q("ProductionYear,SortName")}} + usualFields(), kPage);
    else fill(m_posters, q("/Items"), Query{user, {q("parentId"), m_item.id}, {q("sortBy"), q("PremiereDate,SortName")}} + usualFields(), kPage);
}
