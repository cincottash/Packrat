#include "DockerHost.h"

#include "core/Format.h"
#include "core/ServerJob.h"

#include <QElapsedTimer>
#include <algorithm>

using namespace core::docker;

DockerHost::DockerHost(QObject* parent) : QObject(parent) {}
DockerHost::~DockerHost()
{
    for (Extra* e : {&m_changes, &m_watch}) {
        e->line.stop();
        e->line.cut();
    }
}

DockerHost::Answer DockerHost::execute(core::SshSession& s, const QString& command, const std::function<bool()>& tick, QByteArray* sofar)
{
    Answer a;
    QByteArray own;
    QByteArray* out = sofar ? sofar : &own;
    a.ran = s.look(command, out, &a.err, &a.code, &a.error, tick);   // (change() asks first whether it may)
    a.out = *out;
    return a;
}

DockerHost::Look DockerHost::through(SshConnection* c)
{
    QPointer<SshConnection> conn(c);
    return [conn](const QString& command, Reply reply) {
        if (!conn) return;
        conn->run<Answer>([command](core::SshSession& s) { return execute(s, command); }, reply);
    };
}

void DockerHost::setServer(Look way, const core::SshProfile& p, const QString& secret, const core::SshRoute& route)
{
    if (m_sample) return;
    ++m_round;
    const bool same = way && !p.name.isEmpty() && p.name == m_profile.name && p.host == m_profile.host && p.tailscaleHost == m_profile.tailscaleHost;
    m_look = std::move(way);
    m_profile = p;
    m_secret = secret;
    m_route = route.host.isEmpty() ? core::SshRoute{p.host, false} : route;
    for (Extra* e : {&m_changes, &m_watch}) {
        e->line.stop();
        e->line.close();
        e->tried = false;
    }
    m_looking = m_again = m_loading = m_measuring = m_checking = false;
    if (!same) {
        m_checkedOnce = false;
        m_host = {};
        m_updates = {};
        m_sizes = {};
        m_load.clear();
    }
    m_doing.clear();
    m_far.clear();
    m_problem.clear();
    // What was under way there goes on by itself, and is looked at again. (Of another server's, nothing is said any more.)
    if (m_look) m_jobs.removeIf([this](const JobPtr& j) { return j->server != serverKey(); });
    const QList<JobPtr> jobs = m_look ? m_jobs : QList<JobPtr>();
    for (const JobPtr& j : jobs) {
        j->breaks = 0;
        j->waits = false;
        tell(j);
        run(j, core::job::followCommand(j->id));
    }
    const QList<Ending> ends = std::exchange(m_ending, {}) + std::exchange(m_nextEnding, {});
    emit working();
    emit changed();
    for (const Ending& end : ends) end();
    if (m_look) look();
}

void DockerHost::whenSeen(Ending end)
{
    if (!m_look) return end();
    m_nextEnding << std::move(end);
    look();
}

void DockerHost::look()
{
    if (!m_look || m_sample) return;
    if (m_looking) {
        m_again = true;      // something changed while it was being read
        return;
    }
    m_looking = true;
    m_ending = std::exchange(m_nextEnding, {});
    emit changed();
    m_look(lookCommand(m_known), [this, round = m_round](const Answer& a) {
        if (round != m_round) return;
        m_looking = false;
        const QList<Ending> ends = std::exchange(m_ending, {});
        if (!a.ran) {
            m_problem = a.error.isEmpty() ? QStringLiteral("The server didn't answer.") : a.error;
            m_again = false;
            emit changed();
            for (const Ending& end : ends + std::exchange(m_nextEnding, {})) end();
            return;
        }
        m_problem.clear();
        took(parseLook(a.out, m_profile.user));
        for (const Ending& end : ends) end();
        if (m_again) {
            m_again = false;
            look();
        }
    });
}

void DockerHost::took(const Host& h)
{
    // An answer that broke off leaves what was there before; only a real "no" empties the lists.
    if (!h.problem.isEmpty() && !h.version.isEmpty() && !m_host.version.isEmpty()) {
        m_problem = h.problem;
        emit changed();
        return;
    }
    m_host = h;
    addSizes(m_host, m_sizes);
    if (m_checkedOnce) addUpdates(m_host, m_updates);
    remember();
    emit changed();
}

void DockerHost::remember()
{
    // The stacks with a file and a name of their own that run now; those that are gone stay from before.
    QStringList l;
    for (const Stack& s : std::as_const(m_host.stacks))
        if (s.nameKnown && !s.files.isEmpty()) l << knownLine(s);
    for (const QString& old : std::as_const(m_known)) {
        const QString name = old.section(QLatin1Char('\t'), 0, 0);
        const bool there = std::any_of(l.begin(), l.end(), [&name](const QString& one) { return one.section(QLatin1Char('\t'), 0, 0) == name; });
        if (!there && l.size() < 60) l << old;
    }
    std::sort(l.begin(), l.end());
    if (l == m_known) return;
    m_known = l;
    emit knownChanged();
}

void DockerHost::lookAtLoad()
{
    if (!m_look || m_loading || m_sample || !m_host.running()) return;
    m_loading = true;
    perform(m_watch, loadCommand(m_host.cli), {}, [this, round = m_round](const Answer& a) {
        if (round != m_round) return;
        m_loading = false;
        if (!a.good()) return;
        m_load = parseLoad(a.out);
        emit loadChanged();
    });
}

void DockerHost::measure()
{
    if (!m_look || m_measuring || m_sample || m_host.version.isEmpty()) return;
    m_measuring = true;
    emit sizesChanged();
    perform(m_watch, sizesCommand(m_host.cli), {}, [this, round = m_round](const Answer& a) {
        if (round != m_round) return;
        m_measuring = false;
        const Sizes s = parseSizes(a.out);
        if (s.ok) {
            m_sizes = s;
            addSizes(m_host, m_sizes);
        }
        emit sizesChanged();
        emit changed();
    });
}

void DockerHost::checkForUpdates()
{
    if (!m_look || m_checking || m_sample) return;
    const QStringList images = updatable(m_host);
    m_checking = true;
    emit updatesChecked();
    if (images.isEmpty()) {
        m_checking = false;
        m_checkedOnce = true;
        m_updates = {};
        emit updatesChecked();
        return;
    }
    perform(m_watch, updatesCommand(m_host.cli, images), {}, [this, round = m_round](const Answer& a) {
        if (round != m_round) return;
        m_checking = false;
        m_updates = parseUpdates(a.out);
        if (!a.ran) m_updates.problem = a.error;
        m_checkedOnce = m_updates.problem.isEmpty();
        if (m_checkedOnce) addUpdates(m_host, m_updates);
        emit updatesChecked();
        emit changed();
    });
}

int DockerHost::newer() const
{
    return int(std::count_if(m_host.containers.begin(), m_host.containers.end(), [](const Container& c) { return c.newer != Newer::No; }));
}

QString DockerHost::updatesText() const
{
    if (!m_updates.problem.isEmpty()) return m_updates.problem;
    const int n = newer();
    const QString found = QStringLiteral("%1 found").arg(core::fmt::countOf(n, QStringLiteral("update"), QStringLiteral("updates")));
    const QStringList& no = m_updates.unknown;
    if (no.isEmpty()) return n ? found + QLatin1Char('.') : QStringLiteral("Everything is up to date.");
    const QString which = no.size() == 1 ? no.first() : no.size() <= 3 ? no.join(QLatin1String(", ")) : QStringLiteral("%1 and %2 more").arg(no.mid(0, 2).join(QLatin1String(", "))).arg(no.size() - 2);
    return n ? QStringLiteral("%1. These couldn't be checked: %2.").arg(found, which) : QStringLiteral("No updates found, but these couldn't be checked: %1.").arg(which);
}

double DockerHost::cpu() const
{
    double n = 0;
    for (const Load& l : m_load) n += l.cpu;
    return n;
}
qint64 DockerHost::memory() const
{
    qint64 n = 0;
    for (const Load& l : m_load) n += l.memory;
    return n;
}

// ---------------------------------------------------------------------------------------------------------------
// Changing

QString DockerHost::doing(const QString& key) const { return m_doing.value(key); }
QString DockerHost::doingHere(const QString& key) const
{
    const QString all = m_doing.value(key);
    if (all.isEmpty()) return {};
    return (all.startsWith(QLatin1String("Taking down")) ? QStringLiteral("Taking Down") : all.section(QLatin1Char(' '), 0, 0)) + QStringLiteral("…");
}
QString DockerHost::doingNow() const
{
    // They run one after the other: the one that has something to tell is the one that runs.
    QStringList all = m_doing.values();
    std::sort(all.begin(), all.end());
    for (const QString& one : std::as_const(all))
        if (one.contains(QLatin1String(": "))) return one;
    return all.value(0);
}

QList<DockerHost::Line> DockerHost::line() const
{
    QList<Line> l;
    for (const QList<JobPtr>* some : {&m_over, &m_jobs})
        for (const JobPtr& j : *some)
            if (j->server == serverKey()) l << Line{j->key, j->doing, m_far.value(j->key), some == &m_over};
    return l;
}

void DockerHost::ask(const QString& command, Reply reply)
{
    Answer no;
    no.error = QStringLiteral("The connection was lost.");
    if (!m_look) {
        QTimer::singleShot(0, this, [reply, no] { reply(no); });
        return;
    }
    m_look(command, [this, round = m_round, reply, no](const Answer& a) { reply(round == m_round ? a : no); });
}

void DockerHost::perform(Extra& over, const QString& command, std::function<void(const QByteArray&)> progress, Reply reply)
{
    if (!m_look) return;
    const int round = m_round;
    Extra* e = &over;                                                // (as long as this object, and so is what follows)
    auto go = [this, e, command, progress, reply, round] {
        if (round != m_round) return;
        if (!e->line.isOpen()) return m_look(command, reply);        // the server wants no more connections: over the first one, then
        e->line.clearStop();
        QPointer<DockerHost> self(this);
        auto stop = e->line.stopFlag();
        e->line.run<Answer>([self, command, progress, stop](core::SshSession& s) {
            QByteArray out;
            QElapsedTimer since;
            since.start();
            qsizetype told = 0;
            return execute(s, command, [&] {
                // (asked again and again on the connection's own thread while the command runs)
                if (progress && out.size() != told && since.elapsed() > 200) {
                    told = out.size();
                    since.restart();
                    QMetaObject::invokeMethod(qApp, [self, progress, out] { if (self) progress(out); }, Qt::QueuedConnection);
                }
                return stop->load();
            }, &out);
        }, [this, e, round, reply](const Answer& a) {
            if (round != m_round) return;
            if (!a.ran && !e->line.stopFlag()->load()) {             // it broke: opened again next time
                e->line.close();
                e->tried = false;
            }
            reply(a);
        });
    };
    if (e->line.isOpen() || (m_profile.host.isEmpty() && m_profile.tailscaleHost.isEmpty())) return go();
    if (e->tried) return e->line.busy() ? e->line.run<bool>([](core::SshSession&) { return true; }, [go](bool) { go(); }) : go();   // it's opening right now, or couldn't be
    e->tried = true;
    core::SshProfile p = m_profile;
    if (m_route.tailscale) p.host.clear();                           // the way that works now, without trying the other first
    e->line.open(p, m_secret, knownHostsFile(), false, [go](const SshConnection::Opened&) { go(); });
}

void DockerHost::rest()
{
    for (Extra* e : {&m_changes, &m_watch}) {
        if (e->line.busy()) continue;
        e->line.close();
        e->tried = false;
    }
}

QString DockerHost::locked() const { return core::SshSession::isReadOnly(m_profile.name) ? core::SshSession::readOnlyText(m_profile.name) : QString(); }   // (without ReadOnly.h: the phone app has this file too)

void DockerHost::change(const QString& key, const QString& doing, const QString& command, Done done)
{
    if (m_sample) return;
    if (!m_look) {
        if (done) done(false, QStringLiteral("Not connected."));
        return;
    }
    if (const QString why = locked(); !why.isEmpty()) {
        if (done) done(false, why);
        return;
    }
    if (m_doing.contains(key)) {
        if (done) done(false, QStringLiteral("Something is being done to it already."));
        return;
    }
    auto j = std::make_shared<Job>();
    j->id = core::job::newId();
    j->key = key;
    j->doing = doing;
    j->server = serverKey();
    j->done = std::move(done);
    m_jobs << j;
    tell(j);
    run(j, core::job::startCommand(j->id, command));
}

void DockerHost::run(const JobPtr& j, const QString& command)
{
    const int turn = ++j->turn;
    perform(m_changes, command, [this, j, turn](const QByteArray& out) {
        if (turn != j->turn || !m_jobs.contains(j)) return;
        j->out = out;
        tell(j);
    }, [this, j, turn](const Answer& a) {
        if (turn == j->turn && m_jobs.contains(j)) ended(j, a);
    });
}

void DockerHost::tell(const JobPtr& j)
{
    QString far = progressText(core::job::text(j->out));
    if (j->late) far = QStringLiteral("nearly done, ending it now would leave it half done");
    if (j->waits) far = QStringLiteral("goes on, waiting for the connection");
    m_doing.insert(j->key, far.isEmpty() ? j->doing : j->doing + QStringLiteral(": ") + far);
    m_far.insert(j->key, far);
    emit working();
}

void DockerHost::ended(const JobPtr& j, const Answer& a)
{
    if (!a.ran && (j->waits || j->breaks || core::job::began(a.out) || core::job::began(j->out))) {
        // Only the connection has ended. Once more over a new one; if there is none, when the server is back.
        if (core::job::began(a.out)) j->breaks = 0;
        if (++j->breaks > 1) {
            j->waits = true;
            return tell(j);
        }
        QTimer::singleShot(500, this, [this, j, turn = j->turn] {
            if (turn == j->turn && m_jobs.contains(j)) run(j, core::job::followCommand(j->id));
        });
        return;
    }
    const QByteArray out = core::job::text(a.out);
    const bool gone = a.ran && core::job::isGone(a.out);
    if (a.ran && !gone && !core::SshSession::isReadOnly(m_profile.name)) {   // (first of all, in case the app is closed now)
        const QString forget = core::job::forgetCommand(j->id);
        if (m_changes.line.isOpen()) m_changes.line.run<Answer>([forget](core::SshSession& s) { return execute(s, forget); }, {});
        else ask(forget, [](const Answer&) {});
    }
    m_jobs.removeOne(j);
    m_over << j;
    const bool ok = a.good();
    const QByteArray all = out + '\n' + a.err;
    whenSeen([this, j, ok, gone, ran = a.ran, code = a.code, error = a.error, out, all] {
        m_over.removeOne(j);
        m_doing.remove(j->key);
        m_far.remove(j->key);
        const QString why = ok     ? QString()
                            : !ran ? error
                            : gone ? QStringLiteral("The connection was lost, and how it ended isn't known. The list shows what's there now.")
                            : code == core::job::kStopped ? QStringLiteral("It was cancelled.")
                                                          : errorText(QString::fromUtf8(all), m_profile.user, &m_host);
        emit ending(j->key, ok, ran && code == core::job::kStopped, why);
        emit working();
        if (!j->done) return;
        if (ok) return j->done(true, QString::fromUtf8(out).trimmed());
        j->done(false, why);
    });
}

void DockerHost::stopChange()
{
    if (m_jobs.isEmpty()) return;
    const JobPtr j = m_jobs.first();
    ask(core::job::stopCommand(j->id, m_host.cli.sudo), [this, j](const Answer& a) {
        if (!a.ran || !m_jobs.contains(j) || core::job::stopAnswer(a.out) != core::job::Stop::TooLate) return;    // (stopped: it says so itself)
        j->late = true;
        tell(j);
    });
}

void DockerHost::container(const Container& c, Do what, Done done)
{
    static const char* const words[] = {"Starting", "Stopping", "Restarting", "Pausing", "Resuming"};
    QStringList ids{c.id};
    if (what == Do::Restart || what == Do::Start)
        for (const Container* with : m_host.sharingNetworkOf(c)) ids << with->id;       // without it they'd have no network
    if (what == Do::Stop) emit stopping({c.name});
    change(c.id, QStringLiteral("%1 %2").arg(QLatin1String(words[int(what)]), c.name), containerCommand(m_host.cli, what, ids), std::move(done));
}

void DockerHost::updateContainer(const Container& c, Done done)
{
    const Stack* s = m_host.stack(c.stack);
    if (!s || c.service.isEmpty()) {
        if (done) done(false, whyNotUpdate(c, m_host));
        return;
    }
    Followers behind;
    for (const Container* with : m_host.sharingNetworkOf(c)) behind << qMakePair(with, &c);
    change(c.id, QStringLiteral("Updating %1").arg(c.name), stackCommand(m_host.cli, *s, StackDo::Update, c.service, behind), std::move(done));
}

void DockerHost::removeContainer(const Container& c, Done done) { change(c.id, QStringLiteral("Removing %1").arg(c.name), removeCommand(m_host.cli, c), std::move(done)); }
void DockerHost::rename(const Container& c, const QString& name, Done done) { change(c.id, QStringLiteral("Renaming %1").arg(c.name), renameCommand(m_host.cli, c.id, name), std::move(done)); }
void DockerHost::setRestart(const Container& c, const QString& policy, Done done) { change(c.id, QStringLiteral("Changing %1").arg(c.name), restartPolicyCommand(m_host.cli, c.id, policy), std::move(done)); }

void DockerHost::stack(const Stack& s, StackDo what, Done done)
{
    static const char* const words[] = {"Starting", "Stopping", "Restarting", "Updating", "Taking down"};
    if (what == StackDo::Stop || what == StackDo::TakeDown) {
        QStringList names;
        for (const Container& c : m_host.containers)
            if (c.stack == s.name) names << c.name;
        emit stopping(names);
    }
    change(QStringLiteral("stack:") + s.name, QStringLiteral("%1 %2").arg(QLatin1String(words[int(what)]), s.name), stackCommand(m_host.cli, s, what, QString(), m_host.followersOf(s, true)), std::move(done));
}

void DockerHost::pull(const QString& image, Done done) { change(QStringLiteral("image:") + image, QStringLiteral("Downloading %1").arg(image), pullCommand(m_host.cli, image), std::move(done)); }
void DockerHost::removeImage(const Image& i, Done done) { change(QStringLiteral("image:") + i.id, QStringLiteral("Removing %1").arg(i.name()), removeImageCommand(m_host.cli, i), std::move(done)); }
void DockerHost::removeVolume(const Volume& v, Done done) { change(QStringLiteral("volume:") + v.name, QStringLiteral("Removing %1").arg(v.shownName()), removeVolumeCommand(m_host.cli, v.name), std::move(done)); }
void DockerHost::removeNetwork(const Network& n, Done done) { change(QStringLiteral("network:") + n.id, QStringLiteral("Removing %1").arg(n.name), removeNetworkCommand(m_host.cli, n.id), std::move(done)); }
void DockerHost::createVolume(const QString& name, Done done) { change(QStringLiteral("volume:") + name, QStringLiteral("Creating %1").arg(name), createVolumeCommand(m_host.cli, name), std::move(done)); }
void DockerHost::createNetwork(const QString& name, Done done) { change(QStringLiteral("network:") + name, QStringLiteral("Creating %1").arg(name), createNetworkCommand(m_host.cli, name), std::move(done)); }

void DockerHost::clean(const Clean& what, Done done)
{
    // One command for each, so one that's in use by now doesn't keep the others from going.
    QStringList all;
    for (const QString& id : what.containers)
        if (const Container* c = m_host.container(id); c && !c->alive()) all << removeStoppedCommand(m_host.cli, c->id);   // (never stops one that was started meanwhile)
    for (const QString& id : what.images)
        if (const Image* i = m_host.image(id); i && i->usedBy.isEmpty()) all << removeImageCommand(m_host.cli, *i);
    for (const QString& id : what.networks)
        if (const Network* n = m_host.network(id); n && whyNotRemove(*n).isEmpty()) all << removeNetworkCommand(m_host.cli, n->id);
    if (what.cache) all << clearCacheCommand(m_host.cli);
    QString script;
    for (const QString& one : std::as_const(all)) script += one + QStringLiteral(" && echo @@ok || echo @@no; ");
    change(QStringLiteral("clean"), QStringLiteral("Cleaning up"), script, [this, done](bool ok, const QString& text) {
        m_sizes = {};
        if (!done) return;
        if (!ok) return done(false, text);
        const qsizetype went = text.count(QLatin1String("@@ok")), stayed = text.count(QLatin1String("@@no"));
        QString t = QStringLiteral("%1 removed.").arg(core::fmt::countOf(went, QStringLiteral("item"), QStringLiteral("items")));
        if (stayed) t += QStringLiteral(" %1 stayed: Docker wouldn't remove %2.").arg(stayed).arg(stayed == 1 ? QStringLiteral("it") : QStringLiteral("them"));
        done(stayed == 0, t);
    });
}

void DockerHost::showSample(const Host& h, const QHash<QString, Load>& load, const Sizes& sizes)
{
    ++m_round;
    m_sample = true;
    m_look = [](const QString&, Reply) {};
    m_profile.name = QStringLiteral("Media Server");
    m_profile.host = m_route.host = QStringLiteral("192.168.1.20");
    m_host = h;
    m_load = load;
    m_sizes = sizes;
    addSizes(m_host, sizes);
    emit changed();
    emit loadChanged();
    emit sizesChanged();
}
