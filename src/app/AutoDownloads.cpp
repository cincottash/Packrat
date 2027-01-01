#include "AutoDownloads.h"

#include "AutoLibrary.h"
#include "Jobs.h"
#include "Net.h"
#include "Settings.h"
#include "TorrentEngine.h"
#include "core/Format.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QTemporaryFile>
#include <QThreadPool>
#include <QUrl>

#include <algorithm>
#include <memory>
#include <utility>

namespace ad = core::autodl;
namespace feed = core::feed;

namespace {

constexpr int kTickMs = 15000;
constexpr int kNoAnswerMs = 90000;
const QString kJobs = QStringLiteral("auto/");

QString newId()
{
    return QStringLiteral("%1").arg(QRandomGenerator::global()->generate(), 8, 16, QLatin1Char('0'));
}
QString secretOf(const QString& feed) { return QStringLiteral("feed/") + feed; }

}  // namespace

AutoDownloads::AutoDownloads(Settings& s, QObject* parent) : QObject(parent), m_s(s), m_library(new AutoLibrary(this)), m_web(new WebFetch(this))
{
    m_tick.setInterval(kTickMs);
    connect(&m_tick, &QTimer::timeout, this, &AutoDownloads::tick);
    const auto once = [this](QTimer& t, int ms, auto what) {
        t.setSingleShot(true);
        t.setInterval(ms);
        connect(&t, &QTimer::timeout, this, what);
    };
    once(m_saveSoon, 400, [this] { write(); });
    once(m_changedSoon, 100, [this] { emit changed(); });
    once(m_passSoon, 50, [this] { pass(); });
    once(m_askSoon, 700, [this] { m_library->want(ad::titlesOf(m_book, m_book.rules)); });   // (not for every letter that is typed)
    once(m_noAnswer, kNoAnswerMs, [this] {
        if (m_now.number) given(m_now, false, QStringLiteral("%1 didn't answer.").arg(engineName()));
    });
    connect(m_library, &AutoLibrary::changed, this, [this] {
        touch(false);
        nextSoon();
    });
}

AutoDownloads::~AutoDownloads()
{
    m_web->stop();
    saveNow();
}

bool AutoDownloads::isMadeUp(const QString& address)
{
    const QString host = QUrl(address).host().toLower();
    return host == QLatin1String("example") || host.endsWith(QLatin1String(".example"));
}

void AutoDownloads::log(const QString& text, bool bad) const
{
    if (m_host.log) m_host.log(feed::hide(text), bad);
}

QString AutoDownloads::engineName() const
{
    const TorrentEngine* e = m_host.engine ? m_host.engine() : nullptr;
    return e ? e->name() : QStringLiteral("The torrent engine");
}

// ---------------------------------------------------------------------------------------------------------------
// The file

void AutoDownloads::setFile(const QString& path)
{
    m_file = path;
    QFile f(path);
    if (path.isEmpty() || !f.exists()) return;
    if (!f.open(QIODevice::ReadOnly)) {                      // what came is in it: without knowing that, nothing may come
        m_canWrite = false;
        log(QStringLiteral("Automatic Downloads: %1 can't be read, so nothing is downloaded automatically.").arg(QDir::toNativeSeparators(path)), true);
        return;
    }
    const QByteArray all = f.readAll();
    f.close();
    ad::Book b;
    if (b.fromJson(all)) {
        m_book = b;
    } else if (!all.trimmed().isEmpty()) {                   // kept beside it, and all rules begin anew
        const QString aside = path + QStringLiteral(".broken");
        QFile::remove(aside);
        QFile::copy(path, aside);
        log(QStringLiteral("Automatic Downloads: the file with the rules is damaged. It is kept as %1, and there are no rules now.").arg(QDir::toNativeSeparators(aside)), true);
    }
    touch(false);
}

bool AutoDownloads::write()
{
    m_saveSoon.stop();
    if (m_file.isEmpty()) return true;
    if (!m_canWrite) return false;
    QSaveFile f(m_file);
    const QByteArray json = m_book.toJson();
    if (!f.open(QIODevice::WriteOnly) || f.write(json) != json.size() || !f.commit()) return false;
    m_unsaved = false;
    return true;
}

void AutoDownloads::saveNow()
{
    if (m_unsaved) write();
}

void AutoDownloads::touch(bool save)
{
    if (save) {
        m_unsaved = true;
        m_saveSoon.start();
    }
    if (!m_changedSoon.isActive()) m_changedSoon.start();
}

void AutoDownloads::start()
{
    if (m_started) return;
    m_started = true;
    askLibrary();
    m_tick.start();
    QTimer::singleShot(3000, this, &AutoDownloads::tick);    // (the window comes first)
}

void AutoDownloads::showSample(const ad::Book& b)
{
    m_book = b;
    touch(false);
}

// ---------------------------------------------------------------------------------------------------------------
// Feeds

QString AutoDownloads::address(const ad::Feed& f) const { return f.secret ? m_addresses.value(f.id) : f.address; }

const ad::Feed* AutoDownloads::feedAt(const QString& address)
{
    for (const ad::Feed& f : std::as_const(m_book.feeds)) {
        if (f.secret && !m_addresses.contains(f.id)) m_addresses.insert(f.id, secrets::load(secretOf(f.id)));
        if (this->address(f) == address) return &f;
    }
    return nullptr;
}

QString AutoDownloads::addressToCopy(const QString& id)
{
    const ad::Feed* f = m_book.feed(id);
    if (!f) return {};
    if (f->secret && !m_addresses.contains(id)) m_addresses.insert(id, secrets::load(secretOf(id)));
    return address(*f);
}

void AutoDownloads::tick()
{
    const QDateTime now = this->now();
    for (ad::Feed& f : m_book.feeds) {
        if (m_looking.size() >= 3) break;
        const QDateTime due = ad::nextLook(f, m_book.minutes);
        if (due.isValid() && due <= now) look(f);
    }
    if (!m_waiting.isEmpty()) nextSoon();
}

void AutoDownloads::lookAt(const QString& id)
{
    if (ad::Feed* f = m_book.feed(id)) look(*f);
}

void AutoDownloads::lookAtAll()
{
    for (ad::Feed& f : m_book.feeds) look(f);
}

void AutoDownloads::look(ad::Feed& f)
{
    if (m_looking.contains(f.id)) return;
    if (f.secret && !m_addresses.contains(f.id)) m_addresses.insert(f.id, secrets::load(secretOf(f.id)));
    const QString where = address(f);
    if (isMadeUp(where)) return;
    if (where.isEmpty()) {
        WebFetch::Got g;
        g.trouble = QStringLiteral("No address");
        g.problem = QStringLiteral("Its address isn't kept on this PC any more. Type it again with Edit Address…");
        return took(f.id, g, {});
    }
    m_looking.insert(f.id);
    WebFetch::Want w;
    w.address = where;
    w.etag = f.etag;
    w.modified = f.modified;
    w.accept = QStringLiteral("application/rss+xml, application/atom+xml, application/xml;q=0.9, text/xml;q=0.9, */*;q=0.5");
    w.most = feed::kMostBytes;
    w.onlyVpn = m_s.torrentVpnOnly;
    w.atHome = true;                                         // (the user typed it)
    m_web->get(w, [this, id = f.id, where](const WebFetch::Got& got) {
        if (!got.ok || got.unchanged) return took(id, got, {});
        QThreadPool::globalInstance()->start([self = QPointer<AutoDownloads>(this), id, where, got] {
            const feed::Doc doc = feed::parse(got.body, got.from);
            QMetaObject::invokeMethod(qApp, [self, id, where, got, doc] {
                if (!self) return;
                const ad::Feed* f = self->m_book.feed(id);
                if (f && self->address(*f) != where) {       // it has another address since then
                    self->m_looking.remove(id);
                    return;
                }
                self->took(id, got, doc);
            });
        });
    });
    touch(false);
}

void AutoDownloads::took(const QString& id, const WebFetch::Got& got, const feed::Doc& doc)
{
    m_looking.remove(id);
    ad::Feed* f = m_book.feed(id);
    if (!f) return;
    const QDateTime now = this->now();
    if (got.waits) {
        m_feedWaits.insert(id, got.problem);
        return touch(false);
    }
    m_feedWaits.remove(id);
    const bool was = !f->problem.isEmpty();
    if (got.ok && got.unchanged) {
        f->read = f->tried = now;
        f->fails = 0;
        f->since = f->notBefore = {};
        f->problem.clear();
        f->trouble.clear();
    } else if (got.ok && doc.ok) {
        QSet<QString> wanted(m_byHand.cbegin(), m_byHand.cend());
        for (auto it = m_waiting.cbegin(); it != m_waiting.cend(); ++it) wanted.insert(it.key());
        if (m_now.number) wanted.insert(m_now.item);
        const bool first = !f->read.isValid();
        f->etag = got.etag;
        f->modified = got.modified;
        ad::take(*f, doc, now, wanted);
        if (first) ad::passFirst(m_book, id, m_library->now(), now);
        askLibrary();
    } else {
        ++f->fails;
        f->tried = now;
        if (!f->since.isValid()) f->since = now;
        f->problem = got.ok ? doc.problem : got.problem;
        f->trouble = got.ok ? QStringLiteral("Not a feed") : got.trouble;
        f->notBefore = got.notBefore;
        if (!was) log(QStringLiteral("Feed %1: %2").arg(f->name, f->problem));
    }
    if (was && f->problem.isEmpty()) log(QStringLiteral("Feed %1 answers again.").arg(f->name));
    touch();
    nextSoon();
}

void AutoDownloads::tryAddress(const QString& address, std::function<void(const feed::Doc&, const WebFetch::Got&)> then)
{
    if (isMadeUp(address)) {
        WebFetch::Got g;
        g.problem = QStringLiteral("There is nothing at %1: addresses that end so are only examples.").arg(QUrl(address).host());
        QTimer::singleShot(0, this, [then, g] { then({}, g); });
        return;
    }
    WebFetch::Want w;
    w.address = address;
    w.most = feed::kMostBytes;
    w.onlyVpn = m_s.torrentVpnOnly;
    w.atHome = true;
    m_web->get(w, [then](const WebFetch::Got& got) { then(got.ok ? feed::parse(got.body, got.from) : feed::Doc(), got); });
}

// The address as it is kept: one with a key in it with the passwords, the file and the list have it without the key.
static void putAddress(ad::Feed& f, const QString& address, QHash<QString, QString>& kept, QString* problem)
{
    f.secret = feed::hasSecret(address);
    f.address = f.secret ? feed::shown(address) : address;
    if (f.secret) {
        kept.insert(f.id, address);
        if (!secrets::save(secretOf(f.id), address)) *problem = QStringLiteral("The address of %1 couldn't be kept in %2: it has to be typed again after the next start.").arg(f.name, secrets::where());
    } else {
        kept.remove(f.id);
        secrets::remove(secretOf(f.id));
    }
}

QString AutoDownloads::addFeed(const QString& address, const QString& name, const feed::Doc& doc, const WebFetch::Got& got)
{
    ad::Feed f;
    f.id = newId();
    f.name = name.simplified();
    if (f.name.isEmpty()) f.name = doc.title.simplified().left(80);
    if (f.name.isEmpty()) f.name = QUrl(address).host();
    QString problem;
    putAddress(f, address, m_addresses, &problem);
    if (!problem.isEmpty()) log(problem, true);
    if (doc.ok) {
        f.etag = got.etag;
        f.modified = got.modified;
        ad::take(f, doc, now());
    }
    m_book.feeds << f;
    if (doc.ok) ad::passFirst(m_book, f.id, m_library->now(), now());
    log(QStringLiteral("The feed %1 was added.").arg(f.name));
    askLibrary();
    touch();
    return f.id;
}

void AutoDownloads::renameFeed(const QString& id, const QString& name)
{
    ad::Feed* f = m_book.feed(id);
    if (!f || name.simplified().isEmpty()) return;
    f->name = name.simplified();
    touch();
}

void AutoDownloads::setAddress(const QString& id, const QString& address, const feed::Doc& doc, const WebFetch::Got& got)
{
    ad::Feed* f = m_book.feed(id);
    if (!f) return;
    QString problem;
    putAddress(*f, address, m_addresses, &problem);
    if (!problem.isEmpty()) log(problem, true);
    for (const ad::Item& i : std::as_const(f->items)) f->gone << i.entry.id;
    f->items.clear();
    f->read = f->since = f->notBefore = {};                  // what it has now was there before
    f->problem.clear();
    f->trouble.clear();
    f->fails = 0;
    f->etag = got.etag;
    f->modified = got.modified;
    if (doc.ok) {
        ad::take(*f, doc, now());
        ad::passFirst(m_book, id, m_library->now(), now());
    }
    touch();
}

QStringList AutoDownloads::rulesOnlyWith(const QString& feedId) const
{
    QStringList l;
    for (const ad::Rule& r : m_book.rules)
        if (r.feeds == QStringList{feedId}) l << r.name;
    return l;
}

void AutoDownloads::removeFeed(const QString& id)
{
    const ad::Feed* f = m_book.feed(id);
    if (!f) return;
    log(QStringLiteral("The feed %1 was removed.").arg(f->name));
    for (ad::Rule& r : m_book.rules) {
        if (!r.feeds.contains(id)) continue;
        if (r.feeds.size() > 1) r.feeds.removeAll(id);
        else r.on = false;                                   // (no feed at all would mean all of them)
    }
    m_book.feeds.removeIf([&](const ad::Feed& x) { return x.id == id; });
    m_addresses.remove(id);
    m_feedWaits.remove(id);
    secrets::remove(secretOf(id));
    touch();
    nextSoon();
}

QString AutoDownloads::feedLine(const ad::Feed& f, bool* bad) const
{
    if (bad) *bad = !f.problem.isEmpty() || m_feedWaits.contains(f.id);
    if (m_looking.contains(f.id)) return QStringLiteral("Looking…");
    if (m_feedWaits.contains(f.id)) return QStringLiteral("Waits for the VPN");
    return ad::feedText(f, now());
}

void AutoDownloads::setMinutes(int minutes)
{
    m_book.minutes = minutes;
    touch();
}

// ---------------------------------------------------------------------------------------------------------------
// Rules

QString AutoDownloads::addRule(ad::Rule r)
{
    r.id = newId();
    r.on = r.changed = false;
    r.since = {};
    r.also.clear();
    r.passed.clear();
    m_book.rules << r;
    askLibrary();
    touch();
    return r.id;
}

void AutoDownloads::setRule(const ad::Rule& want)
{
    ad::Rule* r = m_book.rule(want.id);
    if (!r) return;
    const bool other = !r->sameAs(want);
    ad::Rule n = want;
    n.on = r->on;
    n.changed = r->changed;
    n.since = r->since;
    n.also = r->also;
    n.passed = r->passed;
    if (n.on && other) {                                     // what it finds now was never asked for
        n.on = false;
        n.changed = true;
        log(QStringLiteral("The rule %1 was changed, so it is off.").arg(n.name));
    }
    *r = n;
    if (other) askLibrary();
    touch();
    nextSoon();
}

void AutoDownloads::putBack(const ad::Rule& r)
{
    ad::Rule* now = m_book.rule(r.id);
    if (!now) return;
    *now = r;
    if (r.on) log(QStringLiteral("The rule %1 is on again, as it was.").arg(r.name));
    askLibrary();
    touch();
    nextSoon();
}

void AutoDownloads::removeRule(const QString& id)
{
    const ad::Rule* r = m_book.rule(id);
    if (!r) return;
    log(QStringLiteral("The rule %1 was removed.").arg(r->name));
    m_book.rules.removeIf([&](const ad::Rule& x) { return x.id == id; });
    touch();
    nextSoon();
}

void AutoDownloads::restoreRule(const ad::Rule& r, int place)
{
    if (m_book.rule(r.id)) return;
    ad::Rule n = r;
    n.on = false;
    m_book.rules.insert(qBound(0, place, int(m_book.rules.size())), n);
    touch();
}

void AutoDownloads::turnOn(const QString& id, const QStringList& also)
{
    ad::Rule* r = m_book.rule(id);
    if (!r || r->on || !ad::problemOf(*r).isEmpty()) return;
    ad::turnOn(*r, m_book, m_library->now(), also, now());
    log(also.isEmpty() ? QStringLiteral("The rule %1 is on: what comes from now on is downloaded.").arg(r->name)
                       : QStringLiteral("The rule %1 is on: %2 now, and what comes from now on.").arg(r->name, core::fmt::countOf(r->also.size(), QStringLiteral("entry"), QStringLiteral("entries"))));
    askLibrary();
    touch();
    nextSoon();
}

void AutoDownloads::turnOff(const QString& id)
{
    ad::Rule* r = m_book.rule(id);
    if (!r || !r->on) return;
    r->on = r->changed = false;
    log(QStringLiteral("The rule %1 is off.").arg(r->name));
    touch();
    nextSoon();
}

void AutoDownloads::setPerDay(const QString& perDay)
{
    m_book.perDay = perDay;
    touch();
    nextSoon();
}

QList<ad::Verdict> AutoDownloads::tried(const ad::Rule& r) const { return ad::judge(m_book, r, m_library->now(), now()); }

void AutoDownloads::askLibrary() { m_askSoon.start(); }

// ---------------------------------------------------------------------------------------------------------------
// What comes

ad::Item* AutoDownloads::item(const QString& id)
{
    if (ad::Feed* f = m_book.feed(id.section(QLatin1Char('/'), 0, 0)))
        for (ad::Item& i : f->items)
            if (i.id() == id) return &i;
    return nullptr;
}

void AutoDownloads::byHand(const QString& id)
{
    if (!m_book.item(id) || m_byHand.contains(id) || m_now.item == id) return;
    m_byHand << id;
    pass();
}

void AutoDownloads::setNever(const QString& id, bool on)
{
    const ad::Item* i = m_book.item(id);
    if (!i) return;
    const ad::Item copy = *i;
    m_book.setNever(copy, on);
    touch();
    nextSoon();
}

void AutoDownloads::nextSoon()
{
    if (!m_passSoon.isActive()) m_passSoon.start();
}

QString AutoDownloads::nothingMay() const
{
    if (!m_host.engine || !m_host.engine()) return QStringLiteral("There is no torrent engine.");
    if (!m_canWrite) return QStringLiteral("The list of what came already can't be read.");
    if (const QString why = m_host.notReady ? m_host.notReady() : QString(); !why.isEmpty()) return why;
    if (m_s.torrentVpnOnly)
        if (const QString why = WebFetch::vpnProblem(); !why.isEmpty()) return QStringLiteral("Waits for the VPN. %1").arg(why);
    return {};
}

void AutoDownloads::pass()
{
    if (m_now.number) return;                                // one after the other
    if (!m_byHand.isEmpty()) {
        const QString id = m_byHand.takeFirst();
        const ad::Item* i = m_book.item(id);
        if (!i) return nextSoon();
        if (const QString why = nothingMay(); !why.isEmpty()) {
            emit byHandDone(i->read.name(), false, why);
            return nextSoon();
        }
        return hand(id, {});
    }
    const QDateTime now = this->now();
    m_held.removeIf([&](const std::pair<const QString&, QPair<QDateTime, QString>&>& x) { return x.second.first <= now; });
    QHash<QString, QString> waiting;
    QString chosen, by, all;
    bool asked = false;
    QStringList titles;
    for (const ad::Rule& r : std::as_const(m_book.rules)) {
        if (!r.on) continue;
        for (const ad::Verdict& v : ad::judge(m_book, r, m_library->now(), now)) {
            if (!v.fits()) break;                            // (those that fit come first)
            const QString id = v.item->id();
            if (waiting.contains(id) || isMadeUp(v.item->entry.link)) continue;
            if (!asked) all = nothingMay();                  // (it looks at the network adapters: once)
            asked = true;
            titles << v.item->read.title;
            QString why = all;
            if (why.isEmpty()) why = m_library->waits(v.item->read.plain);
            if (why.isEmpty()) why = m_held.value(id).second;
            if (why.isEmpty()) why = m_book.overLimit(v.item->entry.bytes, now);
            if (why.isEmpty() && chosen.isEmpty()) {
                chosen = id;
                by = r.id;
            }
            waiting.insert(id, why.isEmpty() ? QStringLiteral("Its turn comes next.") : why);
        }
    }
    if (!titles.isEmpty()) m_library->want(titles);          // (what it knows is asked for again after a while)
    const bool other = waiting != m_waiting;
    m_waiting = waiting;
    if (!chosen.isEmpty()) hand(chosen, by);
    else if (other) report();
    if (other) touch(false);
}

// From here on this one is being handed over, until given(), fail() or hold().
void AutoDownloads::hand(const QString& id, const QString& rule)
{
    const ad::Item* i = m_book.item(id);
    if (!i) return nextSoon();
    m_now = {id, rule, i->read.name(), ++m_number};
    const Hand h = m_now;
    report();
    const QString link = i->entry.link;
    if (isMadeUp(link)) return hold(h, QStringLiteral("This is only an example: there is nothing to download."), 3600);
    if (link.isEmpty()) return hold(h, i->linkLater ? QStringLiteral("Its link comes with the next look at the feed.") : QStringLiteral("There is no torrent in this entry."), 60);
    if (link.startsWith(QLatin1String("magnet:"), Qt::CaseInsensitive)) return withRoom(h, link, {});
    // The .torrent file is fetched here, not by the engine: so that it goes by the same rule for the VPN with both engines, and so
    // that what is really in it is known before anything is downloaded.
    const ad::Feed* f = m_book.feed(i->feed);
    WebFetch::Want w;
    w.address = link;
    w.accept = QStringLiteral("application/x-bittorrent, */*;q=0.5");
    w.most = 24 * 1024 * 1024;
    w.onlyVpn = m_s.torrentVpnOnly;
    w.atHome = f && WebFetch::isAtHome(QUrl(f->secret ? m_addresses.value(f->id, f->address) : f->address));
    m_web->get(w, [this, h](const WebFetch::Got& got) { fetched(h, got); });
}

void AutoDownloads::fetched(const Hand& h, const WebFetch::Got& got)
{
    if (h.number != m_now.number) return;
    if (got.waits) return hold(h, QStringLiteral("Waits for the VPN. %1").arg(got.problem), 15);
    if (!got.ok) return fail(h, got.problem, false);
    if (!got.magnet.isEmpty()) return withRoom(h, got.magnet, {});
    const feed::TorrentFile t = feed::readTorrent(got.body);
    ad::Item* i = item(h.item);
    if (!i) return hold(h, {}, 0);
    if (!t.ok) return fail(h, QStringLiteral("What is behind this entry isn't a .torrent file."), false);
    // What the file says counts, not what the feed said.
    i->entry.bytes = t.bytes;
    if (!t.hash.isEmpty()) i->entry.hash = t.hash;
    if (const ad::Rule* r = m_book.rule(h.rule)) {
        if (r->most > 0 && t.bytes > r->most) return fail(h, QStringLiteral("It is really %1: more than the rule allows (%2).").arg(core::fmt::size(t.bytes), ad::mostText(r->most)), true);
        if (const ad::Taken* had = m_book.takenItem(*i); had && ad::Book::blocks(*had)) return fail(h, QStringLiteral("The same torrent came already: %1.").arg(had->title), true);
        if (const QString why = m_book.overLimit(t.bytes, now()); !why.isEmpty()) return hold(h, why, 60);
    }
    withRoom(h, {}, got.body);
}

void AutoDownloads::withRoom(const Hand& h, const QString& magnet, const QByteArray& torrent)
{
    const ad::Rule* r = m_book.rule(h.rule);
    QString folder = r ? r->saveTo : QString();
    if (folder.isEmpty() && m_host.folder) folder = m_host.folder();
    if (!m_host.room) return give(h, magnet, torrent);
    m_host.room(folder, [self = QPointer<AutoDownloads>(this), h, magnet, torrent](const Room& room) {
        if (!self || h.number != self->m_now.number) return;
        const ad::Item* i = self->m_book.item(h.item);
        if (!i) return self->hold(h, {}, 0);
        const QString why = ad::roomLeft(room.free, room.total, room.coming, i->entry.bytes, room.place);
        if (!why.isEmpty()) return self->hold(h, why, 300);
        self->give(h, magnet, torrent);
    });
}

bool AutoDownloads::stillWanted(const Hand& h) const
{
    if (h.rule.isEmpty()) return m_book.item(h.item) != nullptr;
    const ad::Rule* r = m_book.rule(h.rule);
    if (!r || !r->on) return false;
    for (const ad::Verdict& v : ad::judge(m_book, *r, m_library->now(), now()))
        if (v.item->id() == h.item) return v.fits();
    return false;
}

void AutoDownloads::give(const Hand& h, const QString& magnet, const QByteArray& torrent)
{
    // Some time has gone by: the rule may be off, the VPN gone, the engine stopped.
    if (!stillWanted(h)) return hold(h, {}, 0);
    if (const QString why = nothingMay(); !why.isEmpty()) return hold(h, why, 5);
    const ad::Item i = *m_book.item(h.item);
    const ad::Rule* r = m_book.rule(h.rule);
    if (r)
        if (const QString why = m_book.overLimit(i.entry.bytes, now()); !why.isEmpty()) return hold(h, why, 60);
    QString folder = r ? r->saveTo : QString();
    if (folder.isEmpty() && m_host.folder) folder = m_host.folder();
    std::shared_ptr<QTemporaryFile> file;
    if (magnet.isEmpty()) {
        file = std::make_shared<QTemporaryFile>(QDir::temp().filePath(QStringLiteral("packrat-XXXXXX.torrent")));
        if (!file->open() || file->write(torrent) != torrent.size() || !file->flush()) return hold(h, QStringLiteral("There is no room for a small file in %1.").arg(QDir::toNativeSeparators(QDir::tempPath())), 300);
        file->close();                                       // (it stays until the last hand lets go of it)
    }
    const QList<ad::Taken> before = m_book.taken;
    m_book.begin(i, r, now());
    if (r && !magnet.isEmpty()) m_book.taken.last().most = r->most;
    if (!write()) {                                          // it could come once more after the next start: not at all, then
        m_book.taken = before;
        m_book.touched();
        return hold(h, QStringLiteral("What came can't be written down (%1), so nothing is downloaded automatically.").arg(QDir::toNativeSeparators(m_file)), 300);
    }
    m_noAnswer.start();
    const auto done = [self = QPointer<AutoDownloads>(this), h, file](bool ok, const QString& said) {
        if (self && h.number == self->m_now.number) self->given(h, ok, said);
    };
    if (magnet.isEmpty()) m_host.engine()->addFile(file->fileName(), folder, done);
    else m_host.engine()->addUrls({magnet}, folder, done);
}

void AutoDownloads::given(const Hand& h, bool ok, const QString& said)
{
    m_noAnswer.stop();
    const bool had = said == TorrentEngine::hasItAlready();
    m_now = {};
    m_waiting.remove(h.item);
    const QString text = feed::hide(said);
    m_book.end(h.item, ok || had, text, now());
    write();
    const ad::Rule* r = m_book.rule(h.rule);
    const ad::Item* i = m_book.item(h.item);
    const QString title = i ? i->entry.title : h.title;
    if (had) {
        log(QStringLiteral("Automatic Downloads: %1 is in the list of torrents already.").arg(title));
    } else if (ok) {
        const ad::Feed* f = i ? m_book.feed(i->feed) : nullptr;
        QStringList more;
        if (r) more << QStringLiteral("rule %1").arg(r->name);
        if (i && i->entry.bytes > 0) more << core::fmt::size(i->entry.bytes);
        if (f) more << QStringLiteral("from %1").arg(f->name);
        log(QStringLiteral("%1 is being downloaded (%2).").arg(title, more.join(QStringLiteral(", "))));
        if (!h.rule.isEmpty()) Jobs::it()->begun(QStringLiteral("torrents"), QStringLiteral("%1 is being downloaded").arg(h.title), more.join(QStringLiteral(", ")).replace(0, 1, more.value(0).left(1).toUpper()) + QLatin1Char('.'));
    } else {
        log(QStringLiteral("%1 wasn't added. %2").arg(title, text), true);
    }
    if (h.rule.isEmpty()) emit byHandDone(h.title, ok || had, had ? said : text);
    if (m_host.refresh) m_host.refresh();
    report();
    touch(false);
    nextSoon();
}

void AutoDownloads::fail(const Hand& h, const QString& why, bool forGood)
{
    const QString text = feed::hide(why);
    m_now = {};
    m_waiting.remove(h.item);
    if (const ad::Item* i = m_book.item(h.item)) {
        const ad::Rule* r = m_book.rule(h.rule);
        log(QStringLiteral("%1 wasn't added. %2").arg(i->entry.title, text), true);
        if (r) {
            m_book.begin(*i, r, now());
            m_book.end(h.item, false, text, now(), forGood);
            const ad::Taken* t = m_book.takenItem(*i);
            if (t && !ad::Book::again(*t).isValid()) Jobs::it()->failed(kJobs + h.item, text, QStringLiteral("%1 can't be downloaded").arg(h.title));
        }
    }
    if (h.rule.isEmpty()) emit byHandDone(h.title, false, text);
    report();
    touch();
    nextSoon();
}

// Not now: why, and when it is looked at again. Nothing is written down about it.
void AutoDownloads::hold(const Hand& h, const QString& why, int seconds)
{
    m_now = {};
    if (!why.isEmpty() && !h.rule.isEmpty()) {
        m_held.insert(h.item, {now().addSecs(seconds), why});
        m_waiting.insert(h.item, why);
    }
    if (h.rule.isEmpty() && !why.isEmpty()) emit byHandDone(h.title, false, why);
    report();
    touch(false);
    nextSoon();
}

// A magnet link doesn't say how large it is, and a feed can be wrong about it: the engine finds out.
void AutoDownloads::torrentsCame(const QList<core::QbtTorrent>& list)
{
    bool any = false;
    for (ad::Taken& t : m_book.taken) {
        if (t.most <= 0 || t.hash.isEmpty()) continue;
        const auto it = std::find_if(list.cbegin(), list.cend(), [&](const core::QbtTorrent& x) { return x.hash.compare(t.hash, Qt::CaseInsensitive) == 0; });
        if (it == list.cend() || it->size <= 0) continue;
        const qint64 most = std::exchange(t.most, 0);
        t.bytes = it->size;
        any = true;
        if (it->size <= most + most / 100 || it->isDone()) continue;
        m_host.engine()->pause({it->hash}, [](bool, const QString&) {});
        const QString why = QStringLiteral("It is really %1, more than the rule allows (%2). It is paused in the list of torrents.").arg(core::fmt::size(it->size), ad::mostText(most));
        log(QStringLiteral("%1: %2").arg(t.title, why), true);
        Jobs::it()->look(QStringLiteral("torrents"), QStringLiteral("%1 is paused").arg(ad::read(t.title).name()), why);
    }
    if (any) touch();
}

void AutoDownloads::report()
{
    QList<Jobs::Job> l;
    const auto job = [&](const QString& id, Jobs::State state, const QString& detail) {
        const ad::Item* i = m_book.item(id);
        if (!i) return;
        Jobs::Job j;
        j.id = kJobs + id;
        j.page = QStringLiteral("torrents");
        j.icon = QStringLiteral("download");
        j.title = i->read.name();
        j.state = state;
        j.detail = detail;
        j.show = [this] { emit showWanted(); };
        if (state == Jobs::State::Waiting) {
            j.stop = [this, id] { setNever(id, true); };
            j.stopTip = QStringLiteral("This one isn't downloaded then, now or later.");
        }
        l << j;
    };
    if (m_now.number) job(m_now.item, Jobs::State::Running, QStringLiteral("Being added to the torrents"));
    QStringList ids = m_waiting.keys();
    ids.sort();
    for (const QString& id : std::as_const(ids))
        if (id != m_now.item && l.size() < 30) job(id, Jobs::State::Waiting, m_waiting.value(id));
    Jobs::it()->all(this, kJobs, l);
}
