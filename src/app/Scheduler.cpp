#include "Scheduler.h"

#include "AppData.h"
#include "ReadOnly.h"
#include "core/SetupBackup.h"

#include <QSet>

#include <algorithm>
#include <utility>

using core::commands::Command;
using core::commands::Plan;
namespace cron = core::cron;

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }

const cron::Job* jobOf(const QList<cron::Job>& all, const QString& id)
{
    for (const cron::Job& j : all)
        if (j.isOwn() && j.id == id) return &j;
    return nullptr;
}

QString gone() { return q("It was changed or removed on the server in the meantime. The list shows the jobs as they are now."); }

}  // namespace

Scheduler::Scheduler(Settings& s, CommandHost& host, QObject* parent) : QObject(parent), m_s(s), m_host(host)
{
    connect(&m_host, &CommandHost::changed, this, [this](const QString& server) {
        const auto it = m_around.find(server);
        if (m_sample || it == m_around.end() || it->looking || !it->looked) return;
        // The Console wrote something, or looked: new jobs have runs and files of their own.
        const QHash<QString, QString> had = it->files.text;
        build(server);
        const QList<Row> now = m_around[server].rows;
        if (std::any_of(now.cbegin(), now.cend(), [&](const Row& r) { return r.job.isOwn() && r.job.line >= 0 && !had.contains(r.job.id); })) more(server, false, {});
        else emit changed();
    });
    connect(&ReadOnly::all(), &ReadOnly::changed, this, [this] { emit changed(); });
    connect(&ReadOnly::all(), &ReadOnly::renamed, this, &Scheduler::serverRenamed);
    m_lookTimer.setInterval(5 * 60 * 1000);
    connect(&m_lookTimer, &QTimer::timeout, this, [this] {
        if (m_visible && known()) look(false);
        else lookQuietly();
    });
    m_lookTimer.start();
    QTimer::singleShot(20 * 1000, this, &Scheduler::lookQuietly);
    m_poll.setSingleShot(true);
    connect(&m_poll, &QTimer::timeout, this, [this] {
        if (m_sample || !server()) return;
        m_rounds = qMax(0, m_rounds - 1);
        more(name(), false, [this] { pollSoon(); });
    });
}

void Scheduler::save()
{
    if (!m_sample) m_s.save(appdata::settingsFile());
}

// ---------------------------------------------------------------------------------------------------------------
// The server

const core::SshProfile* Scheduler::server() const
{
    for (const QString& name : {m_s.schedulerServer, m_s.currentServer})
        for (const core::SshProfile& p : std::as_const(m_s.servers))
            if (!name.isEmpty() && p.name == name) return &p;
    return m_s.servers.isEmpty() ? nullptr : &m_s.servers.first();
}

QString Scheduler::name() const
{
    if (m_sample) return m_sample->server;
    const core::SshProfile* p = server();
    return p ? p->name : QString();
}

void Scheduler::chooseServer(const QString& name)
{
    if (m_sample || name == this->name()) return;
    m_s.schedulerServer = name;
    save();
    m_rows = m_around.value(name).rows;
    emit changed();
    if (known()) look(false);
}

void Scheduler::serversChanged()
{
    if (m_sample) return;
    QStringList names;
    for (const core::SshProfile& p : std::as_const(m_s.servers)) names << p.name;
    for (const QString& n : m_around.keys())
        if (!names.contains(n)) m_around.remove(n);
    m_rows = m_around.value(name()).rows;
    emit changed();
}

void Scheduler::serverRenamed(const QString& from, const QString& to)
{
    if (m_s.schedulerServer == from) m_s.schedulerServer = to;
    for (QString& n : m_s.schedulerKnown)
        if (n == from) n = to;
    for (const QString& key : m_s.schedulerJobs.keys())
        if (key.startsWith(from + QLatin1Char('\t'))) m_s.schedulerJobs.insert(keyOf(to, key.mid(from.size() + 1)), m_s.schedulerJobs.take(key));
    if (m_around.contains(from)) m_around.insert(to, m_around.take(from));
    m_back.remove(from);
}

Scheduler::Stage Scheduler::stage() const
{
    if (m_sample) return m_sample->stage;
    const core::SshProfile* p = server();
    if (!p) return Stage::NoServer;
    const Around a = m_around.value(p->name);
    const CommandHost::State* st = m_host.state(p->name);
    if (!a.looked || !st || !st->looked) return a.looking ? Stage::Connecting : Stage::Away;
    return st->look.none ? Stage::NoCron : !st->look.ok ? Stage::Refused : Stage::Ready;
}

QString Scheduler::problem() const
{
    if (m_sample) return m_sample->problem;
    const CommandHost::State* st = m_host.state(name());
    return !st ? QString() : !st->looked ? st->problem : st->look.problem;
}

bool Scheduler::hasName(const QString& name, const QString& but) const
{
    return std::any_of(m_rows.cbegin(), m_rows.cend(), [&](const Row& r) { return r.job.isOwn() && r.job.id != but && r.job.name.compare(name, Qt::CaseInsensitive) == 0; });
}

bool Scheduler::known() const { return !m_sample && m_s.schedulerKnown.contains(name()); }
bool Scheduler::looking() const { return !m_sample && m_around.value(name()).looking; }

bool Scheduler::cronRuns() const
{
    const CommandHost::State* st = m_sample ? nullptr : m_host.state(name());
    return !st || st->look.running;
}

QTimeZone Scheduler::zone() const
{
    if (m_sample) return m_sample->zone.isEmpty() ? QTimeZone::systemTimeZone() : QTimeZone(m_sample->zone.toLatin1());
    const CommandHost::State* st = m_host.state(name());
    return st && st->looked ? cron::zoneOf(st->look) : QTimeZone::systemTimeZone();
}

QDateTime Scheduler::now() const { return m_sample ? m_sample->now : QDateTime::currentDateTimeUtc().toTimeZone(zone()); }

QByteArray Scheduler::table() const
{
    if (m_sample) return m_sample->table;
    const CommandHost::State* st = m_host.state(name());
    return st ? st->look.table : QByteArray();
}

const Scheduler::Row* Scheduler::row(const QString& key) const
{
    for (const Row& r : m_rows)
        if (r.job.key == key) return &r;
    return nullptr;
}

int Scheduler::failedOnes() const
{
    int n = 0;
    const auto count = [](const QList<Row>& l) { return int(std::count_if(l.cbegin(), l.cend(), [](const Row& r) { return r.unseen; })); };
    if (m_sample) return count(m_rows);
    for (const Around& a : m_around) n += count(a.rows);
    return n;
}

QList<const Scheduler::Row*> Scheduler::failedRows() const
{
    QList<const Row*> l;
    for (const Row& r : m_rows)
        if (r.unseen) l << &r;
    return l;
}

// ---------------------------------------------------------------------------------------------------------------
// Looking

void Scheduler::look(bool ask, std::function<void()> done)
{
    if (m_sample || !server()) return done ? done() : void();
    lookAt(name(), ask, std::move(done));
}

void Scheduler::lookQuietly()
{
    if (m_sample) return;
    for (const core::SshProfile& p : std::as_const(m_s.servers)) {
        const QString start = p.name + QLatin1Char('\t');
        if (!m_s.schedulerKnown.contains(p.name) || m_around.value(p.name).looking) continue;
        if (std::any_of(m_s.schedulerJobs.keyBegin(), m_s.schedulerJobs.keyEnd(), [&](const QString& k) { return k.startsWith(start); })) lookAt(p.name, false, {});
    }
}

void Scheduler::lookAt(const QString& server, bool ask, std::function<void()> done)
{
    m_around[server].looking = true;
    if (server == name()) emit changed();
    m_host.look(server, ask, [self = QPointer<Scheduler>(this), server, ask, done] {
        if (!self) return;
        const CommandHost::State* st = self->m_host.state(server);
        Around& a = self->m_around[server];
        a.looked = true;
        if (!st || !st->looked || !st->look.ok) {
            a.looking = false;
            a.rows.clear();
            self->build(server);
            emit self->changed();
            if (done) done();
            return;
        }
        if (!self->m_s.schedulerKnown.contains(server)) {
            self->m_s.schedulerKnown << server;
            self->save();
        }
        self->more(server, ask, done);
    });
}

// The runs, the files and the system's jobs, one after the other.
void Scheduler::more(const QString& server, bool ask, std::function<void()> done)
{
    const CommandHost::State* st = m_host.state(server);
    if (!st || !st->look.ok) return done ? done() : void();
    QStringList ids, own;
    for (const cron::Job& j : cron::jobsIn(st->look.table)) {
        if (j.id.isEmpty()) continue;
        ids << j.id;
        if (j.isOwn()) own << j.id;
    }
    for (const Command& c : std::as_const(m_s.savedCommands.commands))
        if (c.plan && c.plan->server == server && !ids.contains(c.id)) ids << c.id;
    const auto end = [self = QPointer<Scheduler>(this), server, done] {
        if (!self) return;
        self->m_around[server].looking = false;
        self->build(server);
        self->tellRuns(server);
        emit self->changed();
        if (done) done();
        self->pollSoon();
    };
    const auto system = [self = QPointer<Scheduler>(this), server, ask, end] {
        if (!self) return;
        self->m_host.send(server, ask, cron::systemCommand(), false, [self, server, end](bool ran, int, const QByteArray& out, const QByteArray&, const QString&) {
            if (!self) return;
            if (ran) self->m_around[server].system = cron::parseSystem(out);
            end();
        });
    };
    if (ids.isEmpty()) return system();
    m_host.send(server, ask, cron::runsCommand(ids), false, [self = QPointer<Scheduler>(this), server, ask, own, system](bool ran, int, const QByteArray& out, const QByteArray&, const QString&) {
        if (!self) return;
        if (ran) self->m_around[server].runs = cron::parseRuns(out);
        if (own.isEmpty()) return system();
        self->m_host.send(server, ask, cron::filesCommand(own), false, [self, server, system](bool read, int, const QByteArray& text, const QByteArray&, const QString&) {
            if (!self) return;
            if (read) self->m_around[server].files = cron::parseFiles(text);
            system();
        });
    });
}

// While something runs, and for a moment after it was started.
void Scheduler::pollSoon()
{
    const bool runs = std::any_of(m_rows.cbegin(), m_rows.cend(), [](const Row& r) { return std::any_of(r.runs.cbegin(), r.runs.cend(), [](const cron::Run& one) { return one.now; }); });
    if (m_rounds > 0 || (runs && m_visible)) m_poll.start(m_rounds > 0 ? 1200 : 4000);
}

QList<Scheduler::Row> Scheduler::rowsOf(const QString& server) const
{
    QList<Row> rows;
    const bool sample = m_sample.has_value();
    const CommandHost::State* st = sample ? nullptr : m_host.state(server);
    if (!sample && (!st || !st->looked || !st->look.ok)) return rows;
    const QByteArray table = sample ? m_sample->table : st->look.table;
    const QTimeZone zone = sample ? this->zone() : cron::zoneOf(st->look);
    const QDateTime now = sample ? m_sample->now : QDateTime::currentDateTimeUtc().toTimeZone(zone);
    const Around a = m_around.value(server);
    const QHash<QString, QList<cron::Run>>& runs = sample ? m_sample->runs : a.runs;
    const QHash<QString, QString>& files = sample ? m_sample->files : a.files.text;
    const auto plan = [&](const QString& id) -> const Command* {
        if (sample) return nullptr;
        for (const Command& c : m_s.savedCommands.commands)
            if (c.id == id && c.plan && c.plan->server == server) return &c;
        return nullptr;
    };
    const auto add = [&](cron::Job j, const Command* saved) {
        Row r;
        r.saved = saved;
        r.runs = runs.value(j.isOwn() || j.isLine() ? j.id : j.key);
        if (saved) {
            j.name = saved->name;
            r.tell = saved->plan->tell;
        } else if (j.isOwn()) {
            r.tell = sample ? m_sample->tell.value(j.id, q("fail")) : watched(server, j.id).tell;
        }
        if (j.on && !j.done && j.problem.isEmpty()) r.next = j.next > 0 ? QDateTime::fromSecsSinceEpoch(j.next, zone) : cron::nextOf(j, now, zone);
        r.failed = cron::failed(r.runs);
        const qint64 seen = sample ? 0 : watched(server, j.id).seen;
        r.unseen = r.failed && j.from != cron::From::System && cron::lastRun(r.runs) && cron::lastRun(r.runs)->start > seen;
        r.job = std::move(j);
        rows << r;
    };
    QSet<QString> there;
    for (cron::Job j : cron::jobsIn(table)) {
        if (j.isOwn()) {
            there << j.id;
            cron::give(&j, files.value(j.id));
            j.done = j.once.isValid() && a.files.ran.contains(j.id);
        }
        const Command* saved = j.isOwn() ? plan(j.id) : nullptr;
        add(j, saved);
    }
    if (!sample)
        for (const Command& c : std::as_const(m_s.savedCommands.commands)) {       // turned off: the line is out of the table
            if (!c.plan || c.plan->server != server || c.plan->on || there.contains(c.id)) continue;
            cron::Job j;
            j.key = j.id = c.id;
            j.name = c.name;
            j.when = c.plan->when;
            j.time = cron::parse(j.when);
            j.command = c.plan->line.isEmpty() ? c.line : c.plan->line;
            j.on = false;
            add(j, &c);
        }
    // The backup of this server's settings: Packrat makes it, and only while it runs on this PC.
    const core::backup::When when = core::backup::whenOf(m_s.backupWhen, m_s.backupRepeat);
    QString of = m_s.backupServer;
    if (of.isEmpty() || !m_host.profile(of)) of = m_host.profile(m_s.currentServer) ? m_s.currentServer : m_s.servers.isEmpty() ? QString() : m_s.servers.first().name;
    if (sample ? m_sample->backup.isValid() : !when.byHand() && of == server && !m_s.backupFolder.isEmpty()) {
        const QDateTime next = sample ? m_sample->backup : core::backup::nextAfter(when, QDateTime::currentDateTime()), last = sample ? m_sample->backedUp : QDateTime::fromString(m_s.backupRan, Qt::ISODate);
        Row r;
        r.here = true;
        r.job.key = q("backup");
        r.job.name = q("Server Config Backup");
        cron::Job time;
        if (next.isValid()) time.when = q("%1 %2 * * %3").arg(next.time().minute()).arg(next.time().hour()).arg(sample || when.day ? QString::number(next.date().dayOfWeek() % 7) : q("*"));
        time.time = cron::parse(time.when);
        r.job.says = !sample && when.isCustom() ? when.often.label() : cron::shortWords(time);
        if (next.isValid()) r.next = next.toTimeZone(zone);
        if (last.isValid()) r.job.last = last.toSecsSinceEpoch();
        rows << r;
    }
    for (const cron::Job& j : sample ? m_sample->system : a.system) add(j, nullptr);
    return rows;
}

void Scheduler::build(const QString& server)
{
    const QList<Row> rows = rowsOf(server);
    m_around[server].rows = rows;
    if (server == name()) m_rows = rows;
}

void Scheduler::showSample(const Sample& s)
{
    m_sample = s;
    m_lookTimer.stop();
    m_poll.stop();
    m_rows = s.stage == Stage::Ready && !s.empty ? rowsOf(s.server) : QList<Row>();
    emit changed();
}

// ---------------------------------------------------------------------------------------------------------------
// What is told

void Scheduler::seen(const QString& key)
{
    const Row* r = row(key);
    if (!r || !r->unseen) return;
    const cron::Run* last = cron::lastRun(r->runs);
    for (Row& one : m_rows)
        if (one.job.key == key) one.unseen = false;
    if (!m_sample) {
        m_s.schedulerJobs[keyOf(name(), r->job.id)].seen = last ? last->start : 0;
        m_around[name()].rows = m_rows;
        save();
    }
    emit changed();
}

void Scheduler::setTell(const QString& key, const QString& tell)
{
    const Row* r = row(key);
    if (!r || !r->job.isOwn() || m_sample) return;
    if (r->saved) {
        if (Command* c = m_s.savedCommands.find(r->job.id); c && c->plan) c->plan->tell = tell;
    } else {
        m_s.schedulerJobs[keyOf(name(), r->job.id)].tell = tell;
    }
    save();
    build(name());
    emit changed();
}

void Scheduler::tellRuns(const QString& server)
{
    if (m_sample) return;
    bool kept = false;
    QString text, tone, key;
    int more = 0;
    const CommandHost::State* st = m_host.state(server);
    const QTimeZone zone = st && st->looked ? cron::zoneOf(st->look) : QTimeZone::systemTimeZone();
    for (const Row& r : std::as_const(m_around[server].rows)) {
        if (!r.job.isOwn() || r.saved || r.here) continue;                // (the Console tells about its own)
        const QString at = keyOf(server, r.job.id);
        const bool first = !m_s.schedulerJobs.contains(at);
        Settings::Watched w = m_s.schedulerJobs.value(at);
        const qint64 from = w.told;
        for (const cron::Run& one : r.runs) {
            if (one.now || one.start <= from) continue;
            w.told = qMax(w.told, one.start);
            const cron::Result res = cron::resultOf(one);
            const bool bad = res.tone == QLatin1String("warn");
            if (first || (w.tell != QLatin1String("always") && !(bad && w.tell == QLatin1String("fail")))) continue;
            ++more;
            if (!text.isEmpty() && !(bad && tone == QLatin1String("ok"))) continue;
            QString when = cron::shortMoment(QDateTime::fromSecsSinceEpoch(one.start, zone), QDateTime::currentDateTimeUtc().toTimeZone(zone));   // "Today, 7:17 AM"
            when = when.startsWith(QLatin1String("Today")) || when.startsWith(QLatin1String("Yesterday")) ? when.left(1).toLower() + when.mid(1) : q("on ") + when;
            text = q("“%1” ran on %2 %3. %4.").arg(r.job.name, server, when.replace(q(", "), q(" at ")), res.text);
            tone = res.tone;
            key = r.job.key;
        }
        if (first || w.told != from) {
            m_s.schedulerJobs.insert(at, w);
            kept = true;
        }
    }
    if (kept) save();
    if (text.isEmpty()) return;
    if (more > 1) text += more == 2 ? q(" And one more run.") : q(" And %1 more runs.").arg(more - 1);
    emit told(text, tone, key);
}

// ---------------------------------------------------------------------------------------------------------------
// What can be done

QString Scheduler::whyNoChange() const
{
    switch (stage()) {
    case Stage::NoServer: return q("Add a server on the Files page first.");
    case Stage::Connecting: return q("The server is being looked at.");
    case Stage::Away: return q("Not connected to %1.").arg(name());
    case Stage::NoCron: return q("%1 has no cron, which starts the jobs.").arg(name());
    case Stage::Refused: return problem().isEmpty() ? q("The crontab couldn't be read.") : problem();
    case Stage::Ready: break;
    }
    return m_sample ? QString() : ReadOnly::why(name());
}

QString Scheduler::whyNoEdit(const Row& r) const
{
    if (r.here) return {};
    if (r.job.from == cron::From::System) return q("The server's system runs it, not your crontab: %1. Packrat only shows it.").arg(r.job.where);
    if (!r.job.problem.isEmpty()) return q("This line can't be read, so Packrat changes nothing about it.");
    return whyNoChange();
}

QString Scheduler::whyNoSwitch(const Row& r) const
{
    if (r.here) return q("Packrat itself makes this backup, while it runs on this PC. When, is chosen on the Server Config Backup page.");
    if (r.job.done) return q("It was for one day, and that has been. Edit… gives it another one.");
    return whyNoEdit(r);
}

QString Scheduler::whyNoRun(const Row& r) const
{
    if (r.here) return q("It is started on the Server Config Backup page.");
    if (const QString no = whyNoEdit(r); !no.isEmpty()) return no;
    if (!r.runs.isEmpty() && r.runs.first().now) return q("It runs now.");
    if (r.saved && !r.job.on) return q("Switched off, it isn't on the server. Switch it on first, or run it in the Console.");
    return {};
}

QString Scheduler::whyNoDelete(const Row& r) const
{
    if (r.here) return q("It is turned off on the Server Config Backup page.");
    return whyNoEdit(r);
}

bool Scheduler::asksFirst(const Row& r) const { return r.job.isLine() && !watched(name(), r.job.id).asked; }

void Scheduler::asked(const Row& r)
{
    if (m_sample || !r.job.isLine()) return;
    m_s.schedulerJobs[keyOf(name(), r.job.id)].asked = true;
    save();
}

// ---------------------------------------------------------------------------------------------------------------
// Changes

QByteArray Scheduler::added(const QByteArray& table, const Draft& d)
{
    return cron::with(table, d.id, cron::commentFor(d.id, d.name, cron::oneLine(d.command)), cron::callFor(d.id, d.when));
}

QByteArray Scheduler::edited(const QByteArray& table, const cron::Job& j, const Draft& d)
{
    if (!j.isOwn()) return cron::rewritten(table, j, d.when, d.command);
    // Its line is a comment while it is off: switched on for the change, and off again.
    const QByteArray on = j.on ? table : cron::switched(table, j, true);
    if (on.isNull()) return {};
    const QByteArray now = added(on, d);
    if (j.on) return now;
    const QList<cron::Job> all = cron::jobsIn(now);
    const cron::Job* there = jobOf(all, j.id);
    return there ? cron::switched(now, *there, false) : QByteArray();
}

void Scheduler::write(const QString& server, const cron::Write& w, const Back& back, Done done)
{
    m_host.write(server, w, [self = QPointer<Scheduler>(this), server, back, done](const QString& problem) {
        if (!self) return;
        if (problem.isEmpty()) self->m_back.insert(server, back);
        self->more(server, true, [done, problem] { done(problem); });
    });
}

void Scheduler::change(const QString& key, const QString& what, std::function<QByteArray(const QByteArray&, const cron::Job&)> after, std::function<void(cron::Write*)> file, Done done)
{
    if (m_sample) return done(q("This is a sample: nothing is written anywhere."));
    if (const QString no = whyNoChange(); !no.isEmpty()) return done(no);
    const QString server = name();
    lookAt(server, true, [self = QPointer<Scheduler>(this), server, key, what, after, file, done] {
        if (!self) return;
        const CommandHost::State* st = self->m_host.state(server);
        if (!st || !st->looked || !st->look.ok) return done(st && !st->problem.isEmpty() ? st->problem : st && !st->look.problem.isEmpty() ? st->look.problem : q("The server's crontab couldn't be read."));
        const Row* r = nullptr;
        for (const Row& one : std::as_const(self->m_around[server].rows))
            if (one.job.key == key) r = &one;
        if (!r) return done(gone());
        const QByteArray before = st->look.table, now = after(before, r->job);
        if (now.isNull() && !before.isNull()) return done(gone());
        cron::Write w;
        w.before = before;
        w.after = now;
        Back back;
        back.server = server;
        back.what = what;
        if (file) {
            w.id = r->job.id;
            file(&w);
        }
        back.write.before = now;
        back.write.after = before;
        back.write.id = w.id;
        if (!w.id.isEmpty()) back.write.line = self->m_around[server].files.text.value(w.id);
        if (r->saved) {
            back.command = r->job.id;
            if (const Command* c = self->m_s.savedCommands.find(r->job.id)) back.plan = c->plan;
            if (back.write.line.isEmpty() && back.plan && back.plan->on) back.write.line = back.plan->line;
        }
        if (now == before && (w.id.isEmpty() || w.line == back.write.line)) return done({});
        self->write(server, w, back, done);
    });
}

void Scheduler::add(const Draft& d, Done done)
{
    if (m_sample) return done(q("This is a sample: nothing is written anywhere."));
    if (const QString no = whyNoChange(); !no.isEmpty()) return done(no);
    const QString server = name();
    lookAt(server, true, [self = QPointer<Scheduler>(this), server, d, done] {
        if (!self) return;
        const CommandHost::State* st = self->m_host.state(server);
        if (!st || !st->looked || !st->look.ok) return done(st && !st->problem.isEmpty() ? st->problem : q("The server's crontab couldn't be read."));
        cron::Write w;
        w.before = st->look.table;
        w.after = added(w.before, d);
        w.id = d.id;
        w.line = cron::fileOf({d.command, d.after, d.once});
        Back back;
        back.server = server;
        back.what = q("Add “%1”").arg(d.name);
        back.write = {w.after, w.before, d.id, {}, true};
        Settings::Watched watch;
        watch.tell = d.tell;
        watch.told = QDateTime::currentSecsSinceEpoch();
        self->m_s.schedulerJobs.insert(self->keyOf(server, d.id), watch);
        self->write(server, w, back, [self, server, d, done](const QString& problem) {
            if (!self) return;
            if (!problem.isEmpty()) self->m_s.schedulerJobs.remove(self->keyOf(server, d.id));
            self->save();
            done(problem);
        });
    });
}

void Scheduler::edit(const QString& key, const Draft& d, Done done)
{
    const Row* r = row(key);
    if (!r) return done(gone());
    if (const QString no = whyNoEdit(*r); !no.isEmpty()) return done(no);
    const QString server = name(), was = r->job.name;
    const bool own = r->job.isOwn(), asked = r->job.isLine() && watched(server, r->job.id).asked;
    const int line = r->job.line;
    if (own && !r->saved) m_s.schedulerJobs[keyOf(server, r->job.id)].tell = d.tell;
    change(key, q("Edit “%1”").arg(was), [d](const QByteArray& before, const cron::Job& j) { return edited(before, j, d); },
           own ? std::function<void(cron::Write*)>([d](cron::Write* w) { w->line = cron::fileOf({d.command, d.after, d.once}); }) : nullptr,
           [self = QPointer<Scheduler>(this), server, asked, line, done](const QString& problem) {
               // Another line has another key: what was agreed to for the old one counts for it too.
               if (self && asked && problem.isEmpty())
                   for (const Row& one : std::as_const(self->m_around[server].rows))
                       if (one.job.isLine() && one.job.line == line) self->m_s.schedulerJobs[self->keyOf(server, one.job.id)].asked = true;
               if (self) self->save();
               done(problem);
           });
}

void Scheduler::setOn(const QString& key, bool on, Done done)
{
    const Row* r = row(key);
    if (!r) return done(gone());
    if (const QString no = whyNoSwitch(*r); !no.isEmpty()) return done(no);
    const QString what = (on ? q("Switch On “%1”") : q("Switch Off “%1”")).arg(r->job.name);
    if (!r->saved) return change(key, what, [on](const QByteArray& before, const cron::Job& j) { return cron::switched(before, j, on); }, nullptr, done);
    // A saved command of the Console is switched the Console's way: its lines go out of the table, or back in.
    const QString id = r->job.id, server = name();
    const Command* c = m_s.savedCommands.find(id);
    if (!c || !c->plan) return done(gone());
    const Command was = *c;
    change(key, what, [on, was](const QByteArray& before, const cron::Job&) {
        return on ? cron::with(before, was.id, cron::commentFor(was.id, was.name, was.plan->line), cron::callFor(was.id, was.plan->when)) : cron::without(before, was.id);
    }, [on, was](cron::Write* w) { w->line = on ? was.plan->line : QString(); }, [self = QPointer<Scheduler>(this), id, server, on, done](const QString& problem) {
        if (self && problem.isEmpty()) {
            if (Command* now = self->m_s.savedCommands.find(id); now && now->plan) now->plan->on = on;
            self->save();
            self->build(server);
            emit self->m_host.changed(server);            // the Console shows it too
            emit self->changed();
        }
        done(problem);
    });
}

void Scheduler::remove(const QString& key, Done done)
{
    const Row* r = row(key);
    if (!r) return done(gone());
    if (const QString no = whyNoDelete(*r); !no.isEmpty()) return done(no);
    const QString id = r->job.id, server = name(), what = q("Delete “%1”").arg(r->job.name);
    const bool saved = r->saved;
    const auto after = [saved](const QByteArray& before, const cron::Job& j) { return j.line < 0 ? before : saved ? cron::without(before, j.id) : cron::taken(before, j); };
    change(key, what, after, r->job.isOwn() ? std::function<void(cron::Write*)>([](cron::Write* w) { w->line.clear(); }) : nullptr, [self = QPointer<Scheduler>(this), id, server, saved, done](const QString& problem) {
        if (self && saved && problem.isEmpty()) {
            if (Command* now = self->m_s.savedCommands.find(id)) now->plan.reset();
            self->save();
            self->build(server);
            emit self->m_host.changed(server);
            emit self->changed();
        }
        done(problem);
    });
}

void Scheduler::start(const QString& key, Done done)
{
    const Row* r = row(key);
    if (!r) return done(gone());
    if (m_sample) return done(q("This is a sample: nothing runs."));
    if (const QString no = whyNoRun(*r); !no.isEmpty()) return done(no);
    const QString command = r->job.isOwn() ? cron::startCommand(r->job.id) : cron::startLineCommand(table(), r->job);
    m_host.send(name(), true, command, true, [self = QPointer<Scheduler>(this), done](bool ran, int code, const QByteArray&, const QByteArray& err, const QString& error) {
        if (!self) return;
        if (!ran || code) return done(!ran ? error : err.trimmed().isEmpty() ? q("The server didn't start it.") : QString::fromUtf8(err).trimmed());
        self->m_rounds = 4;
        self->m_poll.start(700);
        done({});
    });
}

void Scheduler::stop(const QString& key, Done done)
{
    const Row* r = row(key);
    if (!r || m_sample) return done(r ? QString() : gone());
    const QString at = keyOf(name(), r->job.id);
    const qint64 start = r->runs.isEmpty() ? 0 : r->runs.first().start;
    m_host.send(name(), true, cron::stopCommand(r->job.id), true, [self = QPointer<Scheduler>(this), done, at, start, id = r->job.id](bool ran, int, const QByteArray&, const QByteArray&, const QString& error) {
        if (!self) return;
        if (ran) {                                       // stopped by hand: nothing to be told of, and no failure to look at
            Settings::Watched& w = self->m_s.schedulerJobs[at];
            w.told = qMax(w.told, start);
            w.seen = qMax(w.seen, start);
            if (Command* c = self->m_s.savedCommands.find(id); c && c->plan) c->plan->told = qMax(c->plan->told, start);      // (the Console tells of these)
            self->save();
        }
        self->m_rounds = 3;
        self->m_poll.start(700);
        done(ran ? QString() : error);
    });
}

QString Scheduler::undoText() const { return m_sample ? QString() : m_back.value(name()).what; }

void Scheduler::undo(Done done)
{
    const QString server = name();
    if (m_sample || !m_back.contains(server)) return done(q("There is nothing to take back."));
    if (const QString no = whyNoChange(); !no.isEmpty()) return done(no);
    const Back b = m_back.value(server);
    lookAt(server, true, [self = QPointer<Scheduler>(this), server, b, done] {
        if (!self) return;
        const CommandHost::State* st = self->m_host.state(server);
        if (!st || !st->looked || !st->look.ok) return done(st && !st->problem.isEmpty() ? st->problem : q("The server's crontab couldn't be read."));
        if (st->look.table != b.write.before) return done(q("The crontab was changed since, so it isn't simply put back. As it was before, it stands on the server as the newest file in ~/.local/share/packrat/crontab-before."));
        self->m_host.write(server, b.write, [self, server, b, done](const QString& problem) {
            if (!self) return;
            if (problem.isEmpty()) {
                self->m_back.remove(server);
                if (Command* c = b.command.isEmpty() ? nullptr : self->m_s.savedCommands.find(b.command)) c->plan = b.plan;
                self->save();
            }
            self->more(server, true, [self, server, b, done, problem] {
                if (self && !b.command.isEmpty()) emit self->m_host.changed(server);
                done(problem);
            });
        });
    });
}
