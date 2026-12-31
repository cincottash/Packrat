#include "ConvertJobs.h"

#include "LibraryChecker.h"
#include "ReadOnly.h"
#include "SshConnection.h"
#include "core/Format.h"
#include "core/Jellyfin.h"
#include "core/RemoteOps.h"

#include <QDateTime>
#include <QRandomGenerator>

#include <algorithm>
#include <utility>

using namespace core::convert;

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }
QString nameOf(const QString& path) { return path.section(QLatin1Char('/'), -1); }

constexpr int kEvery = 2000, kAgain = 5000, kIdle = 45000;                    // looked at; the line opened again; closed when not used
constexpr qint64 kKept = 7 * 24 * 3600;                                       // seconds: Undo after a restart of Packrat

}  // namespace

ConvertJobs::ConvertJobs(SshConnection* page, QObject* parent) : QObject(parent), m_page(page)
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &ConvertJobs::look);
    m_idle.setSingleShot(true);
    m_idle.setInterval(kIdle);
    connect(&m_idle, &QTimer::timeout, this, [this] {
        if (active() == 0 && m_line && !m_line->busy()) dropLine();
    });
}

ConvertJobs::~ConvertJobs() { close(); }

const ConvertJobs::State* ConvertJobs::job(const QString& id) const
{
    for (const State& s : m_jobs)
        if (s.job.id == id) return &s;
    return nullptr;
}

const ConvertJobs::State* ConvertJobs::current() const
{
    const State* best = nullptr;
    const auto rank = [](const State& s) { return s.step == Step::Converting || s.step == Step::Checking ? 3 : s.step == Step::Exchanging ? 2 : s.step == Step::Ready ? 1 : 0; };
    for (const State& s : m_jobs)
        if (!s.over() && (!best || rank(s) > rank(*best))) best = &s;
    return best;
}

QList<ConvertJobs::State> ConvertJobs::waiting() const
{
    const State* now = current();
    QList<State> l;
    for (const State& s : m_jobs)
        if (!s.over() && &s != now) l << s;
    return l;
}

int ConvertJobs::active() const
{
    return int(std::count_if(m_jobs.cbegin(), m_jobs.cend(), [](const State& s) { return !s.over(); }));
}

bool ConvertJobs::isTaken(const QString& path) const
{
    return std::any_of(m_jobs.cbegin(), m_jobs.cend(), [&path](const State& s) { return !s.over() && s.job.path == path; });
}

QString ConvertJobs::whyHeld(const QStringList& paths) const
{
    for (const State& s : m_jobs) {
        if (s.over()) continue;
        for (const QString& p : paths)
            if (s.job.path == p || s.job.path.startsWith(p + QLatin1Char('/'))) return QStringLiteral("“%1” is being converted. Stop that first, or wait until it is done.").arg(s.job.title);
    }
    return {};
}

// ---------------------------------------------------------------------------------------------------------------
// The line to the server

void ConvertJobs::open(const QString& server)
{
    if (m_sample) return;
    if (m_server != server) close();
    m_server = server;
    m_tries = 0;
    m_timer.start(0);
}

void ConvertJobs::close()
{
    ++m_round;
    m_timer.stop();
    m_idle.stop();
    if (m_line) {
        m_line->cut();
        m_line->deleteLater();
        m_line = nullptr;
    }
    const auto waiting = std::exchange(m_waiting, {});
    m_opening = m_lost = m_looking = m_goesOn = false;
    m_first = true;
    m_host = {};
    m_server.clear();
    const bool had = !m_jobs.isEmpty();
    m_jobs.clear();
    for (const auto& f : waiting) f(q("Packrat isn't connected to the server any more."));
    if (had) emit changed();
}

void ConvertJobs::dropLine()
{
    if (m_line) m_line->close();
}

void ConvertJobs::withLine(std::function<void(const QString&)> then)
{
    if (m_server.isEmpty()) return then(q("Packrat isn't connected to the server."));
    if (m_line && m_line->isOpen()) return then({});
    m_waiting << std::move(then);
    if (m_opening) return;
    m_opening = true;
    if (!m_line) m_line = new SshConnection(this);
    m_line->openLike(*m_page, [this, round = m_round](const SshConnection::Opened& o) {
        if (round != m_round) return;
        m_opening = false;
        const QString problem = o.ok ? QString() : LibraryChecker::lost(m_server);
        const auto waiting = std::exchange(m_waiting, {});
        for (const auto& f : waiting) f(problem);
    });
}

void ConvertJobs::ask(const QString& command, bool changes, std::function<void(const Ran&)> then)
{
    m_idle.start();
    withLine([this, command, changes, then, round = m_round](const QString& problem) {
        if (!problem.isEmpty()) return then(Ran{.lost = true, .error = problem});
        m_line->run<Ran>([command, changes](core::SshSession& s) {
            Ran r;
            r.ok = changes ? s.exec(command, &r.out, &r.err, &r.code, &r.error) : s.look(command, &r.out, &r.err, &r.code, &r.error);
            r.lost = !r.ok && s.lost();
            return r;
        }, [this, then, round](const Ran& r) {
            if (round != m_round) return;
            if (r.lost) dropLine();
            then(r);
        });
    });
}

// ---------------------------------------------------------------------------------------------------------------
// What goes on there

void ConvertJobs::look()
{
    if (m_looking || m_server.isEmpty() || m_sample) return;
    m_looking = true;
    ask(statusCommand(), false, [this](const Ran& r) {
        m_looking = false;
        const Status s = parseStatus(r.out);
        if (!r.ok || !s.ok) {
            // It goes on there. The line is opened again, later and later, but at least once a minute.
            const bool was = std::exchange(m_lost, active() > 0);
            if (was != m_lost) emit changed();
            if (m_lost || m_first) m_timer.start(qMin(60000, kAgain * ++m_tries));
            return;
        }
        m_tries = 0;
        m_lost = false;
        take(s);
    });
}

void ConvertJobs::take(const Status& s)
{
    const bool first = std::exchange(m_first, false);
    m_jobs = s.jobs;
    // The server was restarted, or whoever sees to them there has ended: those that wait go on.
    if (s.stuck() && !m_goesOn && !core::SshSession::isReadOnly(m_server)) {
        m_goesOn = true;
        ask(goOnCommand(), true, [this](const Ran&) {
            m_timer.start(500);
            QTimer::singleShot(30000, this, [this] { m_goesOn = false; });
        });
    }
    QList<State> news;
    QStringList old;
    for (const State& j : std::as_const(m_jobs)) {
        if (j.step == Step::Ready) seeWhoWatches(j);
        if (!j.over()) continue;
        if (!j.seen && !m_told.contains(j.job.id)) news << j;
        else if (j.step != Step::Done || j.ended.secsTo(QDateTime::currentDateTime()) > kKept) old << j.job.id;
    }
    if (active() > 0) m_timer.start(kEvery);
    emit changed();
    if (!news.isEmpty()) {
        for (const State& j : std::as_const(news)) {
            m_told.insert(j.job.id);
            if (!core::SshSession::isReadOnly(m_server)) ask(seenCommand(j.job.id), true, [](const Ran&) {});
        }
        emit ended(news, first);
    }
    // One that failed or was stopped has nothing to undo: its folder there goes once it was told. One that is done stays a week.
    if (first) forget(old);
}

// The files are exchanged when nobody watches the film: Jellyfin tells an administrator what everybody watches. Whoever isn't
// one leaves it to the server, which looks whether Jellyfin has the file open.
void ConvertJobs::seeWhoWatches(const State& s)
{
    if (core::SshSession::isReadOnly(m_server) || !m_jelly || m_jelly->state() != JellyfinClient::Ready || !m_jelly->isAdmin()) return;
    if (s.job.jellyfin.isEmpty() || s.job.jellyfin != m_jelly->info().id) return;
    const int again = s.watched ? 20000 : 1500;
    if (m_askedFor == s.job.id && m_asked.isValid() && m_asked.elapsed() < again) return;
    m_askedFor = s.job.id;
    m_asked.start();
    m_jelly->get(q("/Sessions"), {{q("ActiveWithinSeconds"), q("960")}}, [this, job = s.job, round = m_round](const JellyfinClient::Answer& a) {
        if (round != m_round || !a.ok()) return;
        bool on = false;
        for (const core::jelly::Session& x : core::jelly::parseSessions(a.json()))
            on = on || (x.on && (x.item.id == job.item || (!job.version.isEmpty() && x.item.id == job.version)));
        ask(on ? holdCommand(job.id) : goCommand(job.id), true, [this](const Ran&) { m_timer.start(600); });
    }, 8000);
}

// ---------------------------------------------------------------------------------------------------------------
// Before anything starts

void ConvertJobs::askHost(std::function<void(const Host&, const QString&)> then)
{
    if (m_host.ok && m_host.problem.isEmpty()) return then(m_host, {});
    ask(hostCommand(), false, [this, then](const Ran& r) {
        if (!r.ok) return then({}, r.error);
        const Host h = parseHost(r.out, m_server);
        if (!h.ok) return then(h, QStringLiteral("%1 didn't say what it can do.").arg(m_server));
        m_host = h;
        then(h, {});
    });
}

void ConvertJobs::probe(const Host& h, const QString& path, std::function<void(const Probe&, const QString&)> then)
{
    ask(probeCommand(h, path), false, [then](const Ran& r) { then(r.ok ? parseProbe(r.out) : Probe(), r.ok ? QString() : r.error); });
}

void ConvertJobs::tryOut(const Host& h, const Plan& p, Load load, std::function<void(double)> then)
{
    ask(trialCommand(h, p, load), false, [then](const Ran& r) { then(r.ok ? trialSpeed(r.out) : 0); });
}

// In the order in which they are asked for, also within the same second. Somewhere in the thousand: another PC with Packrat may
// ask the same server in the same second.
QString ConvertJobs::nextId()
{
    const QDateTime now = QDateTime::currentDateTimeUtc();
    if (!m_idAt.isValid() || m_idAt.secsTo(now) > 0) {
        m_idAt = now;
        m_idNumber = QRandomGenerator::global()->bounded(900);
    } else if (++m_idNumber > 999) {
        m_idAt = m_idAt.addSecs(1);
        m_idNumber = 0;
    }
    return newId(m_idAt, m_idNumber);
}

// ---------------------------------------------------------------------------------------------------------------
// What the user asks for

void ConvertJobs::add(const Host& h, const QList<Order>& l, Load load, std::function<void(int, const QString&)> then)
{
    if (l.isEmpty()) return then(0, {});
    if (const QString why = ReadOnly::why(m_server); !why.isEmpty()) return then(0, why);
    QStringList commands;
    for (const Order& o : l) commands << addCommand(h, o.plan, o.job, load);
    m_idle.start();
    withLine([this, commands, then, round = m_round](const QString& problem) {
        if (!problem.isEmpty()) return then(0, problem);
        m_line->run<QPair<int, QString>>([commands](core::SshSession& s) {
            int n = 0;
            for (const QString& c : commands) {
                QByteArray out, err;
                int code = 0;
                QString error;
                if (!s.exec(c, &out, &err, &code, &error)) return qMakePair(n, error);
                if (!wasAdded(out)) return qMakePair(n, QString::fromUtf8(err).trimmed().section(QLatin1Char('\n'), 0, 0));
                ++n;
            }
            return qMakePair(n, QString());
        }, [this, then, round, all = commands.size()](const QPair<int, QString>& r) {
            if (round != m_round) return;
            m_timer.start(200);
            then(r.first, r.first == all ? QString() : r.second.isEmpty() ? q("The server didn't take it.") : r.second);
        });
    });
}

void ConvertJobs::tell(const QString& id, const QString& command, const QString& no, Done then)
{
    Q_UNUSED(id)
    if (const QString why = ReadOnly::why(m_server); !why.isEmpty()) {
        if (then) then(why);
        return;
    }
    ask(command, true, [this, no, then](const Ran& r) {
        m_timer.start(0);
        if (then) then(!r.ok ? r.error : r.code != 0 ? no : QString());
    });
}

void ConvertJobs::pause(const QString& id, bool on, Done then)
{
    tell(id, pauseCommand(id, on), on ? q("It couldn't be paused right now. Try again in a moment.") : q("It couldn't go on."), std::move(then));
}
void ConvertJobs::stop(const QString& id, Done then) { tell(id, stopCommand(id), q("It couldn't be stopped. Try again in a moment."), std::move(then)); }
void ConvertJobs::exchange(const QString& id, Done then) { tell(id, goCommand(id), q("The server didn't take it."), std::move(then)); }

void ConvertJobs::forget(const QStringList& ids)
{
    if (ids.isEmpty() || core::SshSession::isReadOnly(m_server)) return;
    QStringList l;
    for (const QString& id : ids) l << QLatin1Char('(') + forgetCommand(id) + QLatin1Char(')');
    ask(l.join(q("; ")), true, [this](const Ran&) { m_timer.start(0); });
}

void ConvertJobs::undo(const QList<State>& l, std::function<void(const QList<State>&, const QString&)> then)
{
    struct Back {
        QList<State> done;
        QString problem;
    };
    if (const QString why = ReadOnly::why(m_server); !why.isEmpty()) return then({}, why);
    m_idle.start();
    withLine([this, l, then, round = m_round](const QString& problem) {
        if (!problem.isEmpty()) return then({}, problem);
        m_line->run<Back>([l](core::SshSession& s) {
            Back b;
            const auto run = [&s, &b](const QString& c, QByteArray* out, QByteArray* err) {
                int code = 0;
                QString error;
                if (s.exec(c, out, err, &code, &error)) return true;
                b.problem = error;
                return false;
            };
            const auto said = [](const QByteArray& err, const QString& otherwise) {
                const QString t = QString::fromUtf8(err).trimmed().section(QLatin1Char('\n'), 0, 0);
                return t.isEmpty() ? otherwise : t;
            };
            for (const State& j : l) {
                QByteArray out, err;
                if (j.old.name.isEmpty()) {
                    b.problem = q("Where the old file is isn't known. The Trash on the Files page has it.");
                    continue;
                }
                if (!run(takeBackCommand(j), &out, &err)) return b;
                const core::remote::Trashed t = core::remote::parseTrashed(QString::fromUtf8(out));
                if (t.moved.isEmpty()) {
                    b.problem = out.contains("OTHER") ? QStringLiteral("“%1” was changed, moved or renamed since. The old file is still in the Trash on the Files page.").arg(nameOf(j.job.next))
                                                      : QStringLiteral("“%1” couldn't be moved to the Trash: %2").arg(nameOf(j.job.next), said(err, q("the server didn't say why")));
                    continue;
                }
                out.clear();
                err.clear();
                const bool ran = run(core::remote::restoreCommand({j.old}), &out, &err);
                if (ran && !out.contains("FAIL\t") && !out.contains("EXISTS\t")) {
                    b.done << j;
                    run(forgetCommand(j.job.id), nullptr, nullptr);
                    continue;
                }
                if (!ran) return b;
                b.problem = QStringLiteral("The old file of “%1” couldn't be put back: %2").arg(j.job.title, said(err, q("there is something with its name now")));
                run(core::remote::restoreCommand(t.moved), &out, &err);        // the new one stays where it was
            }
            return b;
        }, [this, then, round](const Back& b) {
            if (round != m_round) return;
            m_timer.start(0);
            then(b.done, b.problem);
        });
    });
}

void ConvertJobs::show(const QString& server, const QList<State>& l)
{
    m_sample = true;
    m_server = server;
    m_jobs = l;
    emit changed();
}
