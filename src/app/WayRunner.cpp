#include "WayRunner.h"

#include "AppData.h"
#include "HalfFiles.h"
#include "JellyfinClient.h"
#include "Jobs.h"
#include "FolderFlow.h"
#include "ReadOnly.h"
#include "TargetDialog.h"
#include "SentFiles.h"
#include "ServerDialog.h"
#include "Settings.h"
#include "StagingPage.h"
#include "TorrentsPage.h"
#include "core/Format.h"
#include "core/Services.h"
#include "core/Ssh.h"
#include "core/Unfinished.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QSaveFile>
#include <QThread>

#include <algorithm>
#include <utility>

namespace way = core::way;
using way::Trouble;

namespace {
constexpr int kScanAgainAfter = 4;                   // questions without an answer, a good two minutes
constexpr int kLookEvery = 10 * 1000;                // a slow drive is looked at less often
constexpr int kLongest = 5 * 60 * 1000;
constexpr int kMostWaiting = 20;                     // jobs that only wait: so many in the list

QString folded(const QString& path)
{
    const QString p = QDir::cleanPath(QDir::fromNativeSeparators(path));
#ifdef Q_OS_WIN
    return p.toLower();
#else
    return p;
#endif
}

QString wholeKey(const QString& path)                // as a row of the Staging page and a file of the way are the same
{
    const QString whole = core::half::finishedName(path);
    return folded(whole.isEmpty() ? path : whole);
}
}  // namespace

WayRunner::WayRunner(Settings& s, StagingPage* page) : QObject(page), m_s(s), m_page(page), m_jelly(new WayJellyfin(s, this)), m_sender(new WaySender(this))
{
    QFile f(QDir(appdata::folder()).filePath(QStringLiteral("way.json")));
    m_keepsOld = f.exists() && !f.open(QIODevice::ReadOnly);     // another program holds it: it isn't written over then
    if (m_keepsOld) {
        QTimer::singleShot(0, this, [this] {
            m_page->log(QStringLiteral("On its way: the file way.json in the app data folder can't be read now, so every step is manual until the next start."));
        });
    } else if (f.isOpen() && !m_book.fromJson(f.readAll())) {
        f.close();
        const QString aside = QDir(appdata::folder()).filePath(QStringLiteral("way-unreadable.json"));
        QFile::remove(aside);
        QFile::rename(f.fileName(), aside);          // every step is by hand again, and what lies in the folder was there before
    }
    for (const way::File* x : m_book.all())
        if (x->state == way::State::Look && !x->leftOut) m_looks.insert(x->key);

    for (QTimer* t : {&m_soon, &m_match, &m_save, &m_show, &m_look}) t->setSingleShot(true);
    m_match.setInterval(100);
    m_save.setInterval(500);
    m_show.setInterval(150);
    m_tick.setInterval(3000);
    connect(&m_tick, &QTimer::timeout, this, &WayRunner::step);
    connect(&m_soon, &QTimer::timeout, this, &WayRunner::step);
    connect(&m_match, &QTimer::timeout, this, &WayRunner::takeMatches);
    connect(&m_save, &QTimer::timeout, this, &WayRunner::save);
    connect(&m_show, &QTimer::timeout, this, [this] {
        tell();
        emit changed();
    });
    connect(&m_look, &QTimer::timeout, this, &WayRunner::look);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { lookSoon(1500, takesIn()); });

    connect(page, &StagingPage::refreshed, this, &WayRunner::matchSoon);
    connect(page, &StagingPage::badgeChanged, this, &WayRunner::matchSoon);      // its rows changed: matches, ticks, the source folder
    connect(page, &StagingPage::readyDone, this, &WayRunner::namesDone);
    connect(&HalfFiles::all(), &HalfFiles::changed, this, [this] { if (inUse()) lookSoon(500, takesIn()); });
    connect(&SentFiles::all(), &SentFiles::changed, this, &WayRunner::matchSoon);
    connect(&SignIns::all(), &SignIns::worked, this, [this](const QString& server) {
        if (FolderFlow::server(m_s, server)) signedIn();
    });
    connect(&ReadOnly::all(), &ReadOnly::changed, this, [this](const QString& server) {
        if (m_sample) return;
        if (ReadOnly::why(server).isEmpty()) m_book.serverBack(now());
        touch();
        soon();
    });
    ReadOnly::all().addWork(this, [this](const QString& server) {
        return m_sender->server() == server && !server.isEmpty() ? QStringLiteral("a file is being sent to it") : QString();
    });
    connect(m_sender, &WaySender::progress, this, [this](const QString& key, qint64 done, qint64 total, double speed, qint64 left) {
        m_book.progress(key, total > 0 ? double(done) / double(total) : -1, speed, left);
        if (!m_show.isActive()) m_show.start();
    });
    connect(m_sender, &WaySender::ended, this, &WayRunner::sent);
    connect(m_jelly, &WayJellyfin::changed, this, [this] {
        m_seeNext = {};
        touch();
        soon();
    });
    connect(m_jelly, &WayJellyfin::libraryChanged, this, [this] {
        m_book.askAgain();                           // somebody let it look: is one of ours there now?
        soon();
    });
    QTimer::singleShot(0, this, [this] {
        if (m_sample || !inUse()) return;
        m_tick.start();
        lookSoon(0, takesIn());
        matchSoon();
        if (!m_show.isActive()) m_show.start();
    });
}

WayRunner::~WayRunner()
{
    if (m_stop) *m_stop = true;
    if (m_save.isActive()) save();
}

void WayRunner::setPages(TransferPage* transfer, TorrentsPage* torrents, JellyfinClient* jellyfin)
{
    m_transfer = transfer;
    m_torrents = torrents;
    m_jelly->setClient(jellyfin);
    if (transfer) {
        transfer->setOther([this] { return m_sender->busy() ? QStringLiteral("A file on its way to Jellyfin is being sent right now. Pause All in Staging lets this run go first.") : QString(); });
        connect(transfer, &TransferPage::goalChanged, this, [this] {
            if (const TransferPage::Goal g = goal(); !m_sample && !g.rsync) {   // what rsync couldn't send goes on now
                m_book.methodChanged(now());
                soon(200);
            }
            if (!m_show.isActive()) m_show.start();
        });
        connect(transfer, &TransferPage::finished, this, [this] {
            matchSoon();
            soon(200);
        });
    }
    if (torrents)
        connect(torrents, &TorrentsPage::refreshed, this, [this] {
            if (m_sample || !m_halves || m_looking || m_last.isEmpty()) return;
            if (apply(takesIn())) touch();           // how far the downloads are
        });
    const QList<const way::File*> all = m_book.all();
    if (m_book.byItself(way::Seen) || std::any_of(all.cbegin(), all.cend(), [](const way::File* f) { return f->step == way::Seen && !f->leftOut && !f->before; })) m_jelly->wake();
}

bool WayRunner::inUse() const
{
    if (m_book.anyByItself()) return true;
    const way::Counts c = m_book.counts(now());
    return c.look + c.onWay > 0;
}

QString WayRunner::folder() const { return QDir::cleanPath(m_page->stagingFolder()); }

// The file that is sent next says where; without one, the first target folder there is.
TransferPage::Goal WayRunner::goal() const
{
    const way::File* next = nullptr;
    for (const way::File* f : m_book.all())
        if (f->step == way::Sent && !f->leftOut && !f->before && f->trouble != Trouble::Target && (!next || f->number < next->number)) next = f;
    if (next) return goalOf(*next);
    const core::links::Links& l = m_page->links();
    for (const core::links::Source& s : l.sources)
        if (m_transfer && !s.targets.isEmpty()) return m_transfer->goal(s, s.targets.first());
    TransferPage::Goal g;
    g.problem = m_page->links().targets.isEmpty() ? QStringLiteral("Add a server first.") : QStringLiteral("No target folder is linked to a source folder.");
    return g;
}

TransferPage::Goal WayRunner::goalOf(const way::File& f) const
{
    const core::links::Links& l = m_page->links();
    const int s = l.source(f.ready);
    TransferPage::Goal g;
    if (s < 0 || !m_transfer) {
        g.problem = s < 0 && m_transfer ? QStringLiteral("%1 isn't a source folder any more.").arg(QDir::toNativeSeparators(f.ready)) : QStringLiteral("Add a server first.");
        return g;
    }
    const core::links::Source& from = l.sources.at(s);
    if (const auto t = FolderFlow::goesTo(m_s, from, f.target)) return m_transfer->goal(from, *t);
    if (l.targets.isEmpty()) g.problem = QStringLiteral("Add a server first.");
    return g;
}

QString WayRunner::noTarget(const way::File& f) const
{
    const core::links::Links& l = m_page->links();
    const int s = l.source(f.ready);
    if (s < 0 || l.targets.isEmpty() || FolderFlow::goesTo(m_s, l.sources.at(s), f.target)) return {};
    const qsizetype n = FolderFlow::targetsFor(m_s, l.sources.at(s), f.target).size();
    return n > 1 ? QStringLiteral("Choose a target folder: it can go to %1 folders.").arg(n) : QStringLiteral("No target folder takes it. Link one to its source folder in the card Folders.");
}

QString WayRunner::itemKey(const way::File& f) const
{
    const int s = m_page->links().source(f.ready);
    return f.ready + QLatin1Char('|') + (s < 0 ? f.target : core::links::itemOf(core::links::fullName(m_page->links().sources.at(s), f.target)));
}

QStringList WayRunner::waitingForTarget() const
{
    QStringList l;
    for (const way::File* f : m_book.all())
        if (f->state == way::State::Look && f->trouble == Trouble::Target && !f->leftOut) l << f->key;
    return l;
}

void WayRunner::chooseTargets(const QStringList& keys, QWidget* over)
{
    QList<TargetDialog::Item> items;
    const core::links::Links& l = m_page->links();
    // One folder for all of a show: its other episodes that wait are counted, too.
    QStringList all = keys;
    QSet<QString> shows;
    for (const QString& key : keys)
        if (const way::File* f = m_book.find(key)) shows.insert(itemKey(*f));
    for (const QString& key : waitingForTarget())
        if (!all.contains(key) && shows.contains(itemKey(*m_book.find(key)))) all << key;
    for (const QString& key : std::as_const(all)) {
        const way::File* f = m_book.find(key);
        const int s = f ? l.source(f->ready) : -1;
        if (s < 0) continue;
        const core::links::Source& from = l.sources.at(s);
        const QString item = core::links::itemOf(core::links::fullName(from, f->target));
        auto it = std::find_if(items.begin(), items.end(), [&](const TargetDialog::Item& i) { return i.source == from && i.item == item; });
        if (it == items.end()) {
            TargetDialog::Item one;
            one.source = from;
            one.item = item;
            one.targets = FolderFlow::targetsFor(m_s, from, f->target);
            one.chosen = FolderFlow::chosen(m_s, from.path, item);
            if (one.targets.size() < 2) continue;
            it = items.insert(items.end(), one);
        }
        it->names << f->target;
        it->bytes += f->bytes;
    }
    if (items.isEmpty()) return m_page->showTab(StagingPage::FilesTab);      // no folder takes it: the card Folders is there
    TargetDialog d(m_s, items, {}, {}, QStringLiteral("Choose"), over);
    if (d.exec() != QDialog::Accepted) return;
    for (const TargetDialog::Item& i : d.items())
        if (i.chosen) FolderFlow::it().choose(m_s, i.source.path, i.item, *i.chosen);
    soon(0);
    touch();
}

way::World WayRunner::world() const
{
    way::World w;
    if (m_sample) {
        w.server = m_sampleServer;
        w.sending = true;
        return w;
    }
    const TransferPage::Goal g = goal();
    if (!g.name.isEmpty()) w.server = g.name;
    w.naming = m_page->busy() || !m_naming.isEmpty();
    w.sending = m_sender->busy();
    w.asking = m_asking;
    const QDateTime t = now();
    if (!m_nameHold.isEmpty() && m_nameNext > t && t.secsTo(m_nameNext) < 3600) w.nameHold = m_nameHold;
    w.sendHold = g.problem;
    if (w.sendHold.isEmpty() && !g.folder) w.sendHold = ReadOnly::why(g.server.name);
    if (w.sendHold.isEmpty() && m_transfer && m_transfer->running()) w.sendHold = QStringLiteral("Waits for the run on the Transfer page");
    w.seeHold = m_jelly->problem(m_book.byItself(way::Seen));
    if (w.seeHold.isEmpty() && !m_seeWhy.isEmpty() && m_seeNext > t && t.secsTo(m_seeNext) < 3600) w.seeHold = m_seeWhy;
    return w;
}

// ---------------------------------------------------------------------------------------------------------------
// The staging folder

void WayRunner::open()
{
    if (m_sample) return;
    if (!m_tick.isActive()) m_tick.start();
    lookSoon(0, takesIn() || !m_book.knows(folder()));
}

void WayRunner::refresh()
{
    if (m_sample) return;
    if (!m_tick.isActive()) m_tick.start();
    lookSoon(0, true);
}

void WayRunner::lookSoon(int ms, bool takeNew)
{
    m_takeNew |= takeNew;
    if (!m_look.isActive() || m_look.remainingTime() > ms) m_look.start(ms);
}

void WayRunner::look()
{
    if (m_sample) return;
    if (m_looking) {
        m_lookAgain = true;
        return;
    }
    const QString dir = folder();
    const QStringList dirs = m_page->stagingFolders();
    if (dirs.isEmpty() || dir.isEmpty()) return;
    m_looking = true;
    const bool takeNew = std::exchange(m_takeNew, false);
    m_stop = std::make_shared<std::atomic_bool>(false);
    const auto known = m_book.known();
    QPointer<WayRunner> self(this);
    QThread* t = QThread::create([self, stop = m_stop, dirs, links = m_page->links(), known, takeNew] {
        QList<Listing> all;
        for (const QString& one : dirs) {
        const QString dir = QDir::cleanPath(one);
        QElapsedTimer clock;
        clock.start();
        Listing l;
        l.folder = dir;
        l.ok = QFileInfo(dir).isDir();
        if (l.ok) l.files = core::listStaging(dir, {}, stop.get());
        // What lies in a source folder inside it was made here; what lies in another staging folder inside it is listed there.
        l.files.removeIf([&](const core::StagedName& f) {
            const int made = links.sourceOf(f.path), own = links.stagingOf(f.path);
            return (made >= 0 && links.sources.at(made).path.size() > one.size()) || (own >= 0 && links.staging.at(own).size() > one.size());
        });
        // Only what isn't known to be complete is looked at more closely.
        const QDateTime quiet = QDateTime::currentDateTime().addSecs(-20);
        for (const core::StagedName& f : std::as_const(l.files)) {
            if (*stop) return;
            if (const auto k = known.constFind(way::Book::keyOf(dir, f.name)); k != known.cend() && k->first == f.bytes && k->second.toMSecsSinceEpoch() == f.modified.toMSecsSinceEpoch()) continue;
            if (f.half || core::half::saysSo(f.path) || core::half::hasGaps(f.path)) l.gaps.insert(f.name);
            else if (f.modified < quiet && core::half::isHeld(f.path)) l.held.insert(f.name);
        }
        l.ok = l.ok && QFileInfo(dir).isDir();       // (a drive that went away in the middle)
        l.took = clock.elapsed();
        all << l;
        }
        QMetaObject::invokeMethod(qApp, [self, stop, all, takeNew] {
            if (self && !*stop) self->looked(all, takeNew);
        }, Qt::QueuedConnection);
    });
    connect(t, &QThread::finished, t, &QObject::deleteLater);
    t->start();
    if (!m_show.isActive()) m_show.start();
}

void WayRunner::looked(const QList<Listing>& all, bool takeNew)
{
    m_looking = false;
    const bool any = std::any_of(all.cbegin(), all.cend(), [](const Listing& l) { return l.ok; });
    const bool was = std::exchange(m_away, !any);
    if (any) {
        m_last = all;
        if (apply(takeNew)) touch();
        matchSoon();
    }
    if (was != m_away) touch();
    if (std::exchange(m_lookAgain, false)) lookSoon(200, false);
    watch();
    soon();
}

void WayRunner::watch()
{
    const QStringList watched = m_watcher.directories();
    QStringList want;
    for (const QString& f : m_page->stagingFolders())
        if (QFileInfo(f).isDir()) want << QDir::cleanPath(f);
    if (takesIn() && !want.isEmpty() && QSet<QString>(watched.cbegin(), watched.cend()) != QSet<QString>(want.cbegin(), want.cend())) {
        if (!watched.isEmpty()) m_watcher.removePaths(watched);
        m_watcher.addPaths(want);                    // a network drive gives no news: it is looked at now and then all the same
    } else if (!takesIn() && !watched.isEmpty()) {
        m_watcher.removePaths(watched);
    }
    qint64 took = 0;
    for (const Listing& l : std::as_const(m_last)) took += l.took;
    bool open = takesIn();
    m_halves = false;
    for (const way::File* f : m_book.all())
        if (f->step == way::Downloaded && !f->before && !f->leftOut) {
            open = true;
            m_halves |= !f->checking;
        }
    if (open) lookSoon(int(qBound(qint64(kLookEvery), took * 15, qint64(kLongest))), takesIn());
}

bool WayRunner::apply(bool takeNew)
{
    QHash<QString, const core::QbtTorrent*> torrents;
    if (m_torrents && m_torrents->isConnected())
        for (const core::QbtTorrent& t : m_torrents->torrents())
            if (!t.contentPath.isEmpty() && folded(t.contentPath) != folded(t.savePath)) torrents.insert(wholeKey(t.contentPath), &t);
    const auto torrentOf = [&torrents](QString key) -> const core::QbtTorrent* {
        while (!torrents.isEmpty()) {
            if (const auto it = torrents.constFind(key); it != torrents.cend()) return *it;
            const qsizetype up = key.lastIndexOf(QLatin1Char('/'));
            if (up <= 0) break;
            key.truncate(up);
        }
        return nullptr;
    };
    const QString program = m_torrents && m_torrents->engineKey().contains(QLatin1String("qb"), Qt::CaseInsensitive) ? QStringLiteral("qBittorrent") : QStringLiteral("Packrat");
    bool changed = false;
    m_book.setFolders(m_page->stagingFolders());
    for (const Listing& last : std::as_const(m_last)) {
    if (!last.ok) continue;
    const QString& dir = last.folder;
    QList<way::Found> found;
    found.reserve(last.files.size());
    for (const core::StagedName& f : last.files) {
        way::Found x;
        x.path = f.name;
        x.bytes = f.bytes;
        x.modified = f.modified;
        x.held = last.held.contains(f.name);
        x.half = f.half || last.gaps.contains(f.name);
        const auto h = HalfFiles::all().of(f.path);
        const core::QbtTorrent* t = torrentOf(folded(dir + QLatin1Char('/') + f.name));
        const bool busy = t && (t->state.startsWith(QLatin1String("checking")) || t->state == QLatin1String("moving"));
        if (h) {
            x.half = true;
            x.cutOff = h->cutOff;
            x.share = h->progress;
            if (t && !h->cutOff) {
                x.live = !t->isPaused() && !busy;
                x.share = t->progress;
                x.speed = double(t->dlSpeed);
                x.left = t->dlSpeed > 0 ? t->eta : -1;
                if (t->isPaused()) x.pausedBy = program;
            }
        } else if (t && !f.half && !busy && (t->isDone() || t->knowsFiles)) {
            x.half = false;                          // (long rows of zeros look like gaps)
            x.complete = true;
        }
        found << x;
    }
    changed |= m_book.look(dir, found, now(), takeNew);
    }
    m_book.setFolder(folder());
    return changed;
}

// ---------------------------------------------------------------------------------------------------------------
// The Staging page: what each file is, and its name in the source folder

QString WayRunner::pathOf(const way::File& f) const { return QDir(f.folder).filePath(f.path); }

QStringList WayRunner::rowPaths(const QStringList& keys) const
{
    QSet<QString> want;
    for (const QString& k : keys)
        if (const way::File* f = m_book.find(k)) want.insert(folded(pathOf(*f)));
    QStringList l;
    for (const StagingRow& r : std::as_const(m_page->model()->rows()))
        if (want.contains(wholeKey(r.file.path))) l << r.file.path;
    return l;
}

void WayRunner::takeMatches()
{
    if (m_sample) return;
    if (m_book.folder().isEmpty() && !m_book.anyByItself()) return;
    if (folded(m_book.folder()) != folded(folder()) && inUse()) lookSoon(0, true);     // another staging folder was chosen
    if (m_page->busy()) return;                      // (its signals come again)
    const QStringList keys = m_book.toMatch();
    if (keys.isEmpty()) return soon();
    QHash<QString, int> rows;
    const QList<StagingRow>& all = m_page->model()->rows();
    for (int i = 0; i < all.size(); ++i) rows.insert(wholeKey(all.at(i).file.path), i);
    const QDateTime t = now();
    bool stale = false;
    QStringList out, in, push;
    const qint64 before = m_book.changes();
    for (const QString& key : keys) {
        const way::File* f = m_book.find(key);
        if (!f) continue;
        way::Match m;
        const auto sentTo = [&](const QString& target) -> const SentFiles::One* {
            // It is there when it went to any of the target folders that its source folder is linked to.
            const core::links::Links& l = m_page->links();
            const int s = target.isEmpty() ? -1 : l.source(f->ready);
            if (s < 0) return nullptr;
            for (const core::links::Target& one : FolderFlow::targetsFor(m_s, l.sources.at(s), target)) {
                const QString to = FolderFlow::placeOf(m_s, l.sources.at(s), one, target);
                if (SentFiles::all().wantsAgain(to)) continue;
                if (const SentFiles::One* sent = SentFiles::all().sentTo(to, f->bytes)) return sent;
            }
            return nullptr;
        };
        if (f->step == way::Sent)
            if (const SentFiles::One* s = sentTo(f->target)) {           // on the Transfer page
                m.is = way::Match::WasSent;
                m.title = f->title;
                m.target = f->target;
                m.files = f->files;
                m.ready = f->ready;
                m.to = s->to;
                m_book.matched(key, m, t);
                continue;
            }
        const int at = rows.value(folded(pathOf(*f)), -1);
        if (at < 0 || all.at(at).file.bytes != f->bytes || all.at(at).state == StagingRow::Half) {
            stale |= f->step == way::Named;          // (after that its download may be gone)
            continue;
        }
        const StagingRow& r = all.at(at);
        if (f->step == way::Named && !m_page->isAside(r.file.path)) {    // left out here and there is the same
            if (!r.included && !f->leftOut) out << key;
            else if (r.included && f->leftOut) (m_out.contains(key) ? in : push) << key;
            if (r.included) m_out.remove(key);
            else m_out.insert(key);
            if (!r.included) continue;
        }
        const QStringList names = m_page->readyNames(r);
        m.target = names.value(0);
        m.files = names;
        m.ready = QDir::cleanPath(r.root);
        m.sure = r.sure.sure;
        m.trouble = r.sure.trouble;
        m.why = r.sure.why;
        const QString title = QFileInfo(m.target).completeBaseName();
        switch (r.state) {
        case StagingRow::NeedsMatch:
            m.sure = false;
            if (m.why.isEmpty()) {
                m.trouble = r.match.isValid() ? Trouble::NotSure : Trouble::NoMatch;
                m.why = r.match.isValid() ? QStringLiteral("The name doesn't say which episode it is.") : QStringLiteral("No film or show has this name.");
            }
            break;
        case StagingRow::Clash: {
            m.sure = false;
            m.trouble = Trouble::SameName;
            QString other;
            for (const StagingRow& o : all)
                if (&o != &r && o.included && o.target.compare(r.target, Qt::CaseInsensitive) == 0) other = o.file.relative;
            m.why = QStringLiteral("Another file gets the same name: %1").arg(QDir::fromNativeSeparators(other).section(QLatin1Char('/'), -1));
            break;
        }
        case StagingRow::AlreadyThere:
        case StagingRow::Subtitles:
            m.is = way::Match::Added;
            if (const SentFiles::One* s = sentTo(m.target)) {
                m.is = way::Match::WasSent;
                m.to = s->to;
            }
            break;
        case StagingRow::Sent:
            if (const SentFiles::One* s = SentFiles::all().sentAs(r.target, r.file.bytes)) {
                m.is = way::Match::WasSent;
                m.to = s->to;
            }
            break;
        case StagingRow::Rename: m.sure = true; break;                   // it is there already, under the name before
        case StagingRow::Failed:
        case StagingRow::Ready: break;
        case StagingRow::LeftOut:
        case StagingRow::Half: continue;
        }
        if (m.sure || m.is != way::Match::ToAdd) m.title = title;
        m_book.matched(key, m, t);
    }
    if (!out.isEmpty()) m_book.leaveOut(out, t);
    if (!in.isEmpty()) m_book.putBack(in, t);
    if (!push.isEmpty()) m_page->setLeftOut(rowPaths(push), true);
    if (stale && (!m_readAt.isValid() || m_readAt.elapsed() > 4000)) {   // its list is older than ours
        m_readAt.start();
        m_page->readAgain();
    } else if (stale) {
        QTimer::singleShot(4000, this, &WayRunner::matchSoon);
    }
    if (m_book.changes() != before || !out.isEmpty() || !in.isEmpty()) touch();
    soon();
}

void WayRunner::namesDone()
{
    if (m_sample) return;
    const QStringList keys = std::exchange(m_naming, {});
    if (!keys.isEmpty()) {
        QHash<QString, int> rows;
        const QList<StagingRow>& all = m_page->model()->rows();
        for (int i = 0; i < all.size(); ++i) rows.insert(wholeKey(all.at(i).file.path), i);
        int done = 0;
        for (const QString& key : keys) {
            const way::File* f = m_book.find(key);
            if (!f) continue;
            const int at = rows.value(folded(pathOf(*f)), -1);
            const StagingRow::State state = at < 0 ? StagingRow::Half : all.at(at).state;
            if (state == StagingRow::AlreadyThere || state == StagingRow::Subtitles || state == StagingRow::Sent) {
                m_book.named(key, now());
                ++done;
            } else {
                m_book.notNamed(key, state == StagingRow::Failed ? all.at(at).why : QString(), now());
            }
        }
        if (done) m_oneByOne = false;
        touch();
    }
    matchSoon();
}

// ---------------------------------------------------------------------------------------------------------------
// What comes next

void WayRunner::soon(int ms)
{
    if (!m_soon.isActive() || m_soon.remainingTime() > ms) m_soon.start(ms);
}

void WayRunner::step()
{
    if (m_sample) return;
    if (!inUse()) return;
    m_book.askTargets([this](const way::File& f) { return noTarget(f); }, now());
    const way::Todo t = m_book.plan(world(), now());
    if (!t.name.isEmpty() && m_naming.isEmpty() && !m_page->busy()) {
        const QStringList keys = m_oneByOne ? t.name.mid(0, 1) : t.name;
        m_naming = keys;
        const QString bad = m_page->addForWay(rowPaths(keys));
        if (m_page->busy()) {
            m_book.naming(keys, now());
        } else {
            m_naming.clear();
            if (bad.isEmpty()) {                     // nothing had to be made: its list says what is there
                for (const QString& k : keys) m_book.notNamed(k, {}, now());
                matchSoon();
            } else if (keys.size() > 1) {
                m_oneByOne = true;                   // all together don't fit: one may
                soon(500);
            } else if (!m_page->folderTrouble().isEmpty()) {
                m_nameHold = bad;                    // nothing at all can be added now
                m_nameNext = now().addSecs(60);
            } else {
                m_book.notNamed(keys.first(), bad, now());
            }
        }
        touch();
    }
    if (!t.send.isEmpty() && !m_sender->busy()) {
        if (const way::File* f = m_book.find(t.send)) {
            const TransferPage::Goal g = goalOf(*f);
            // "Movies" of a folder that takes both, for a target folder that only holds films: the names start inside it.
            WaySender::Work w{f->key, f->ready, f->files, {}};
            const int s = m_page->links().source(f->ready);
            const QString name = s < 0 || !g.to.isValid() ? f->target : core::links::nameAt(m_page->links().sources.at(s), f->target, FolderFlow::holds(m_s, g.to));
            if (const QString inner = f->target.left(f->target.size() - name.size()); !inner.isEmpty()) {
                w.ready = QDir::cleanPath(w.ready + QLatin1Char('/') + inner);
                for (QString& n : w.files) n = n.mid(inner.size());
            }
            if (s >= 0) w.full = f->target.isEmpty() ? QString() : core::links::fullName(m_page->links().sources.at(s), f->target).left(core::links::fullName(m_page->links().sources.at(s), f->target).size() - name.size());
            m_book.sending(t.send, now());
            m_sender->start(g, w);
            touch();
        }
    }
    if (!m_asking && (!t.scan.isEmpty() || !t.ask.isEmpty())) askJellyfin(t);
}

void WayRunner::sent(const QString& key, const WaySender::End& e)
{
    const way::File* f = m_book.find(key);
    const QString what = f ? (f->title.isEmpty() ? f->name() : f->title) : QString(), server = f ? goalOf(*f).name : goal().name;
    if (e.ok) {
        const QString ready = f ? f->ready : QString(), target = f ? f->target : QString();
        m_book.sent(key, e.to, now());
        // All of this show that waited is there: the next one of it is asked about again.
        if (const int s = m_page->links().source(ready); s >= 0) {
            const core::links::Source& from = m_page->links().sources.at(s);
            const QString item = core::links::itemOf(core::links::fullName(from, target));
            bool more = false;
            for (const way::File* o : m_book.all())
                more |= o->step == way::Sent && !o->leftOut && !o->before && o->ready == ready && core::links::itemOf(core::links::fullName(from, o->target)) == item;
            if (!more) FolderFlow::it().forget(m_s, from.path, item);
        }
        if (!what.isEmpty())
            m_page->log(e.already ? QStringLiteral("On its way: %1 was on %2 already.").arg(what, server)
                                  : QStringLiteral("On its way: %1 was sent to %2 (%3).").arg(what, server, core::fmt::size(e.bytes)));
        if (m_transfer && !m_transfer->running()) m_transfer->look();
    } else {
        m_book.notSent(key, e.stopped ? Trouble::None : e.trouble, e.why, now());
        if (!e.stopped && !what.isEmpty()) m_page->log(QStringLiteral("On its way: %1 wasn't sent. %2").arg(what, e.why));
    }
    touch();
    matchSoon();
    soon();
}

WayJellyfin::Wanted WayRunner::wanted(const QString& key) const
{
    const way::File* f = m_book.find(key);
    return f ? WayJellyfin::Wanted{key, f->target, f->to} : WayJellyfin::Wanted{};
}

void WayRunner::askJellyfin(const way::Todo& t)
{
    m_jelly->wake();
    if (!m_jelly->problem(!t.scan.isEmpty()).isEmpty()) return;
    m_asking = true;
    QPointer<WayRunner> self(this);
    const auto failed = [self](const QString& why) {
        self->m_seeWhy = why.isEmpty() ? QStringLiteral("Jellyfin doesn't answer.") : why;
        self->m_seeNext = self->now().addSecs(60);
        self->touch();
    };
    QList<WayJellyfin::Wanted> l;
    if (!t.scan.isEmpty()) {
        for (const QString& k : t.scan) l << wanted(k);
        m_jelly->scan(l, [self, keys = t.scan, failed](bool ok, const QString& why) {
            if (!self) return;
            self->m_asking = false;
            if (!ok) return failed(why);
            self->m_book.scanned(keys, self->now());
            self->m_page->log(keys.size() == 1 ? QStringLiteral("On its way: Jellyfin looks for 1 new file.") : QStringLiteral("On its way: Jellyfin looks for %1 new files.").arg(core::fmt::count(keys.size())));
            self->touch();
        });
        return;
    }
    for (const QString& k : t.ask) l << wanted(k);
    m_jelly->find(l, [self, l, failed](const WayJellyfin::Answer& a) {
        if (!self) return;
        self->m_asking = false;
        if (!a.answered) return failed(a.why);
        for (const WayJellyfin::Wanted& w : l) {
            const auto it = a.found.constFind(w.key);
            if (it != a.found.cend()) self->m_book.seen(w.key, it->id, it->poster, it->words, self->now());
            else self->m_book.notSeen(w.key, a.scanning || a.notAsked.contains(w.key), self->now(),
                                      a.nowhere.contains(w.key) ? QStringLiteral("None of its libraries seems to look into the folder the file is in.") : QString());
        }
        // Not there after the first questions: it looks once more. (Its first look may have been over before a file was there.)
        QList<WayJellyfin::Wanted> late;
        for (const WayJellyfin::Wanted& w : l)
            if (const way::File* f = self->m_book.find(w.key); f && f->state == way::State::Busy && f->step == way::Seen && f->tries == kScanAgainAfter && !a.scanning && !a.found.contains(w.key)) late << w;
        if (!late.isEmpty() && self->m_jelly->problem(true).isEmpty()) self->m_jelly->scan(late, [](bool, const QString&) {});
        self->touch();
        self->soon();
    });
}

// ---------------------------------------------------------------------------------------------------------------
// Clicks

QString WayRunner::whyNot(int step) const
{
    if (m_sample) return {};
    switch (step) {
    case way::Downloaded: return !m_page->anyStaging() ? QStringLiteral("The staging folder isn't there. Choose one on the tab Files.") : QString();
    case way::Named: return m_page->folderTrouble().isEmpty() ? QString() : QStringLiteral("The source folder can't be used. %1").arg(m_page->folderTrouble());
    case way::Sent: {
        const TransferPage::Goal g = goal();
        return g.problem.isEmpty() ? QString() : QStringLiteral("%1 That is done on the Transfer page.").arg(g.problem);
    }
    case way::Seen: return m_jelly->missing(true);
    default: return {};
    }
}

void WayRunner::setByItself(int step, bool on)
{
    m_book.setByItself(step, on, now());
    if (m_sample) return emit changed();
    if (on && !m_tick.isActive()) m_tick.start();
    if (step == way::Downloaded && on) lookSoon(0, true);
    if (step == way::Downloaded && !on) watch();
    if (step == way::Seen && on) m_jelly->wake();
    touch();
    matchSoon();
    soon();
    emit changed();
}

void WayRunner::setExplained(int step)
{
    m_book.setExplained(step);
    touch();
}

void WayRunner::setHours(const QString& hours)
{
    m_book.setHours(hours);
    touch();
    soon();
    emit changed();
}

void WayRunner::setPaused(bool on)
{
    m_book.setPaused(on);
    touch();
    soon();
    emit changed();
}

void WayRunner::ask(const QStringList& keys)
{
    if (m_sample) return;
    m_nameNext = m_seeNext = {};
    m_book.ask(keys, now());
    touch();
    soon();
}

void WayRunner::signedIn()
{
    if (m_sample) return;
    m_book.serverBack(now());
    touch();
    soon();
}

void WayRunner::scanLibrary()
{
    QStringList keys;
    for (const way::File* f : m_book.all())
        if (f->step == way::Seen && !f->before && !f->leftOut && f->state != way::State::Busy) keys << f->key;
    ask(keys);
}

void WayRunner::leaveOut(const QStringList& keys)
{
    QStringList named;
    for (const QString& k : keys)
        if (const way::File* f = m_book.find(k); f && f->step <= way::Named) named << k;
    m_book.leaveOut(keys, now());
    if (m_sample) return emit changed();
    for (const QString& k : std::as_const(named)) m_out.insert(k);
    m_page->setLeftOut(rowPaths(named), true);
    touch();
    soon();
    emit changed();
}

void WayRunner::putBack(const QStringList& keys)
{
    for (const QString& k : keys) m_out.remove(k);
    m_book.putBack(keys, now());
    if (m_sample) return emit changed();
    m_page->setLeftOut(rowPaths(keys), false);
    if (!m_tick.isActive()) m_tick.start();
    lookSoon(0, false);
    touch();
    matchSoon();
    soon();
    emit changed();
}

std::optional<Page::Unfinished> WayRunner::unfinished() const
{
    if (!m_sender->busy()) return std::nullopt;
    return Page::Unfinished{QStringLiteral("Stop sending and quit?"), QStringLiteral("What is on its way to Jellyfin goes on from there the next time.")};
}

void WayRunner::stopForQuit()
{
    m_tick.stop();
    m_soon.stop();
    m_look.stop();
    if (m_stop) *m_stop = true;
    m_sender->stop();
    save();
}

void WayRunner::save()
{
    m_save.stop();
    if (m_sample || m_keepsOld) return;
    if (m_book.isEmpty() && !m_book.anyByItself() && m_book.folder().isEmpty()) return;
    QSaveFile f(QDir(appdata::folder()).filePath(QStringLiteral("way.json")));
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(m_book.toJson());
    f.commit();
}

// ---------------------------------------------------------------------------------------------------------------
// Shown and told

void WayRunner::touch()
{
    if (m_sample) return;
    // What is being sent has no business there any more: paused, left out, or it is another file now.
    if (m_sender->busy()) {
        const way::File* f = m_book.find(m_sender->key());
        if (m_book.paused() || !f || f->leftOut || f->step != way::Sent || f->state != way::State::Busy) m_sender->stop();
    }
    if (!m_save.isActive()) m_save.start();
    if (!m_show.isActive()) m_show.start();
}

void WayRunner::tell()
{
    if (m_sample) return;
    const way::World w = world();
    const QDateTime t = now();
    const QString page = m_page->key();
    QList<Jobs::Job> jobs;
    QHash<QString, QString> under;
    QStringList fresh, asks;
    QSet<QString> looks;
    QHash<QString, std::pair<QString, QStringList>> asked;      // a show or film without a target folder: its title, its files
    int waiting = 0;
    for (const way::File* f : m_book.all()) {
        if (f->before || f->leftOut) continue;
        const QString title = f->title.isEmpty() ? f->name() : f->title;
        if (f->state == way::State::Look && !f->arrived()) {
            looks.insert(f->key);
            if (f->trouble == Trouble::Target) {
                auto& [name, keys] = asked[itemKey(*f)];
                name = f->target.startsWith(QLatin1String("Movies/")) || !f->target.contains(QLatin1String("/Season ")) ? title : f->target.section(QLatin1Char('/'), -3, -3);
                keys << f->key;
                if (!m_looks.contains(f->key) && !asks.contains(name)) asks << name;
            } else if (!m_looks.contains(f->key)) fresh << title + QStringLiteral(": ") + f->why;
            continue;
        }
        if (f->arrived() || f->step == way::Downloaded || !m_book.goes(*f)) continue;      // (downloads are in the list of Torrents)
        const bool busy = f->state == way::State::Busy;
        under.insert(f->key, title);
        if (!busy && ++waiting > kMostWaiting) continue;
        Jobs::Job j;
        j.id = QStringLiteral("way/") + f->key;
        j.page = page;
        j.icon = f->step == way::Named ? QStringLiteral("edit") : f->step == way::Sent ? QStringLiteral("upload") : QStringLiteral("film");
        j.title = title;
        j.state = busy ? Jobs::State::Running : m_book.paused() ? Jobs::State::Paused : Jobs::State::Waiting;
        j.share = busy && f->step == way::Sent ? f->share : -1;
        j.left = busy && f->step == way::Sent ? f->left : -1;
        if (busy && f->step == way::Sent) {
            QStringList l{QStringLiteral("To %1").arg(w.server)};
            if (f->speed > 0) l << core::fmt::speed(f->speed);
            j.detail = l.join(QStringLiteral(", "));
        } else {
            j.detail = m_book.nowText(*f, w, t);
        }
        if (m_book.paused()) j.resume = [this] { setPaused(false); };
        else if (f->step == way::Sent) j.pause = [this] { setPaused(true); };
        jobs << j;
    }
    // What waits for its target folder: one line for a show or film, and a click on it asks.
    for (auto it = asked.cbegin(); it != asked.cend(); ++it) {
        Jobs::Job j;
        j.id = QStringLiteral("way/target/") + it.key();
        j.page = page;
        j.icon = QStringLiteral("upload");
        j.title = it->first;
        j.state = Jobs::State::Waiting;
        j.detail = QStringLiteral("Choose a target folder");
        j.show = [this, keys = it->second] { chooseTargets(keys, m_page->window()); };
        jobs << j;
    }
    // What isn't under way any more has arrived, or is left to a click or a look.
    for (auto it = m_jobs.cbegin(); it != m_jobs.cend(); ++it) {
        if (under.contains(it.key())) continue;
        const QString id = QStringLiteral("way/") + it.key();
        const way::File* f = m_book.find(it.key());
        if (f && !f->leftOut && f->state != way::State::Look && f->step >= way::Seen)
            Jobs::it()->done(id, f->arrived() ? m_book.nowText(*f, w, t) : QStringLiteral("Sent to %1, %2").arg(w.server, core::fmt::size(f->bytes)),
                             f->arrived() ? QStringLiteral("%1 is in Jellyfin").arg(it.value()) : QStringLiteral("%1 has arrived").arg(it.value()));
    }
    m_jobs = under;
    Jobs::it()->all(m_page, QStringLiteral("way/"), jobs);
    m_looks = looks;
    if (!asks.isEmpty())
        Jobs::it()->look(page, asks.size() == 1 ? QStringLiteral("%1 waits: choose a target folder").arg(asks.first()) : QStringLiteral("%1 wait: choose a target folder").arg(core::fmt::count(asks.size())),
                         QStringLiteral("They can go to more than one folder."), [this] { chooseTargets(waitingForTarget(), m_page->window()); });
    if (!fresh.isEmpty())
        Jobs::it()->look(page, fresh.size() == 1 ? QStringLiteral("1 file needs a look") : QStringLiteral("%1 files need a look").arg(core::fmt::count(fresh.size())),
                         (fresh.size() > 3 ? fresh.mid(0, 2) << QStringLiteral("and %1 more").arg(core::fmt::count(fresh.size() - 2)) : fresh).join(QLatin1Char('\n')));
}

void WayRunner::showSample(const way::Book& b, const QString& server)
{
    m_sample = true;
    m_sampleServer = server;
    m_book = b;
    for (QTimer* t : {&m_tick, &m_soon, &m_match, &m_save, &m_show, &m_look}) t->stop();
    emit changed();
}
