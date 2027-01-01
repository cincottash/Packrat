#include "RoomRunner.h"

#include "AppData.h"
#include "LibraryChecker.h"
#include "ReadOnly.h"
#include "Settings.h"
#include "SshConnection.h"
#include "core/Convert.h"
#include "core/Format.h"
#include "core/Jellyfin.h"
#include "core/KeptFile.h"
#include "core/Ssh.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLatin1Char>
#include <QMetaObject>
#include <QSet>

#include <algorithm>
#include <utility>

using namespace core::room;
namespace fmt = core::fmt;

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }

// What a connection does for core/RoomWork.h.
Shell shellOf(core::SshSession& s, std::shared_ptr<std::atomic_bool> stop)
{
    Shell sh;
    sh.look = [&s](const QString& command, QByteArray* out) {
        int code = 0;
        QString error;
        return s.look(command, out, nullptr, &code, &error);
    };
    // (Stop comes between two of them: none is cut off in the middle.)
    sh.change = [&s](const QString& command, QByteArray* out, QByteArray* err) {
        int code = 0;
        QString error;
        return s.exec(command, out, err, &code, &error);
    };
    sh.stopped = [stop] { return stop->load(); };
    return sh;
}

// What is being converted there, also what another PC with this program began.
bool converting(const Shell& sh, QList<Use>* to)
{
    QByteArray out;
    if (!sh.look(core::convert::statusCommand(), &out)) return false;
    const core::convert::Status now = core::convert::parseStatus(out);
    if (!now.ok) return false;
    for (const core::convert::State& s : now.jobs) {
        if (s.over()) continue;
        for (const QString& p : {s.job.path, s.job.half, s.job.next})
            if (!p.isEmpty()) *to << Use{p, {}, q("It is being converted.")};
    }
    return true;
}

}  // namespace

RoomRunner::RoomRunner(Settings& s, SshConnection* conn, LibraryChecker* checker, QObject* parent) : QObject(parent), m_s(s), m_conn(conn), m_checker(checker)
{
    connect(checker, &LibraryChecker::changed, this, &RoomRunner::checked);
    connect(&ReadOnly::all(), &ReadOnly::changed, this, [this] {
        fill();
        find();
    });
    connect(&ReadOnly::all(), &ReadOnly::renamed, this, [this](const QString& from, const QString& to) {
        load();
        bool any = false;
        for (Kept& k : m_kept)
            if (k.server == from) {
                k.server = to;
                any = true;
            }
        if (any) save();
    });
    ReadOnly::all().addWork(this, [this](const QString& server) {
        return m_work == Work::Moving && server == m_checker->server() ? q("Files are being moved to the Trash there.") : m_work == Work::PuttingBack && server == m_checker->server() ? q("Files are being put back there.") : m_work == Work::Emptying && server == m_checker->server() ? q("Files are being deleted there.") : QString();
    });
}

RoomRunner::~RoomRunner() { *m_stop = true; }

void RoomRunner::setJellyfin(JellyfinClient* c)
{
    m_jelly = c;
    if (!c) return;
    connect(c, &JellyfinClient::stateChanged, this, [this] {
        if (m_sample) return;
        fill();                                                    // (whether it can say who is watching)
        find();
    });
}

void RoomRunner::choose(const QString& drive)
{
    m_in.drive = drive;
    find();
}

const core::facts::Drive* RoomRunner::drive() const
{
    for (const core::facts::Drive& d : m_drives)
        if (d.mount == m_in.drive) return &d;
    return nullptr;
}

QString RoomRunner::whyNot() const
{
    if (m_sample) return q("These are sample files.");
    if (const QString why = ReadOnly::why(m_checker->server()); !why.isEmpty()) return why;
    if (m_checker->isBusy()) return q("Something else is still being done on this server.");
    if (isBusy()) return m_work == Work::Looking ? q("The files are still being looked at.") : q("Something else is still being done.");
    if (!m_conn->isOpen()) return QStringLiteral("Packrat isn't connected to %1.").arg(m_checker->server());
    return {};
}

// (The names and places of one server mean something else on another.)
QString RoomRunner::whyNotOn(const QString& server) const { return server != m_checker->server() ? q("Another server was chosen meanwhile.") : whyNot(); }

// ---------------------------------------------------------------------------------------------------------------
// What is there

void RoomRunner::fill()
{
    if (m_sample) return;
    const core::check::Report& r = m_checker->report();
    m_in.server = m_checker->server();
    m_in.readOnly = ReadOnly::why(m_in.server);
    m_in.findings = m_checker->found(core::check::Kind::LeftOver) + m_checker->found(core::check::Kind::Twice);
    m_in.films = r.whole;
    m_in.copies = r.copies;
    m_in.folders.clear();
    for (const core::check::Folder& f : r.folders) m_in.folders << f.path;

    m_in.uses = m_watching;
    m_blind.clear();
    if (!m_jelly || !m_jelly->isSignedIn()) m_blind << q("Packrat isn't signed in to Jellyfin, so it can't see whether one of these is being watched right now.");
    else if (m_jelly->state() == JellyfinClient::Ready && !m_jelly->isAdmin()) m_blind << q("Only an administrator of Jellyfin sees whether one of these is being watched right now.");
    if (m_uses) {
        const Seen seen = m_uses(m_in.server);
        m_in.uses += seen.uses;
        m_blind += seen.blind;
    }
    if (m_converting) m_in.uses += m_converting();
    if (!m_in.readOnly.isEmpty()) return;
    // What the Files page works on, and what is being converted
    const QStringList all = toLookAt(m_in);
    if (!m_checker->held(all).isEmpty())
        for (const QString& p : all)
            if (const QString why = m_checker->held({p}); !why.isEmpty()) m_in.uses << Use{p, {}, why};
}

void RoomRunner::find()
{
    m_found = core::room::find(m_in);
    // (What a look didn't get an answer about isn't asked for on and on.)
    const QStringList all = toLookAt(m_in);
    m_stale = !m_sample && std::any_of(all.cbegin(), all.cend(), [this](const QString& p) { return !m_in.now.contains(p) && !m_asked.contains(p); });
    emit changed();
}

void RoomRunner::checked()
{
    if (m_sample) return;
    if (m_in.server != m_checker->server()) forgetLook();
    m_asked.clear();
    fill();
    find();
}

void RoomRunner::forgetLook()
{
    if (m_sample) return;
    ++m_round;
    m_in.now.clear();
    m_in.clock = 0;
    m_asked.clear();
    m_drives.clear();
    m_watching.clear();
    m_watchingProblem.clear();
    m_at = {};
    m_problem.clear();
    if (m_work == Work::Looking) end();
    fill();
    find();
}

void RoomRunner::begin(Work w, const QString& doing)
{
    m_work = w;
    m_doing = doing;
    m_share = -1;
    *m_stop = false;
    emit progress();
}

void RoomRunner::say(const QString& doing, double share)
{
    m_doing = doing;
    m_share = share;
    emit progress();
}

void RoomRunner::end()
{
    m_work = Work::None;
    m_doing.clear();
    m_share = -1;
    *m_stop = false;
    emit progress();
}

void RoomRunner::stop()
{
    if (!isBusy() || m_work == Work::Looking || *m_stop) return;
    *m_stop = true;
    emit progress();
}

void RoomRunner::askWatching(std::function<void(const QString&)> then)
{
    m_watching.clear();
    m_watchingProblem.clear();
    if (!m_jelly || !m_jelly->isSignedIn()) return then({});
    const QString silent = q("Jellyfin didn't say who is watching right now. Nothing is moved before it does.");
    if (m_jelly->state() != JellyfinClient::Ready) {
        m_watchingProblem = silent;
        return then(silent);
    }
    m_jelly->get(q("/Sessions"), {{q("activeWithinSeconds"), q("960")}}, [this, silent, then = std::move(then)](const JellyfinClient::Answer& a) {
        if (!a.ok() || !a.json().isArray()) {
            m_watchingProblem = silent;
            return then(silent);
        }
        for (const core::jelly::Session& s : core::jelly::parseSessions(a.json())) {
            if (!s.on) continue;
            const QString why = s.user.isEmpty() ? q("Somebody is watching it right now.") : QStringLiteral("%1 is watching it right now.").arg(s.user);
            const QString id = core::jelly::plainId(s.item.id);
            for (const core::check::FilmFiles& f : std::as_const(m_in.films))
                if (f.items.contains(id) || f.item == id)
                    for (const core::check::File& x : f.files) m_watching << Use{x.path, {}, why};
            if (!s.item.path.isEmpty()) m_watching << Use{s.item.path, s.item.path.section(QLatin1Char('/'), -1).section(QLatin1Char('\\'), -1), why};
        }
        then({});
    });
}

void RoomRunner::lookIfOlder(int minutes)
{
    if (isStale() || !m_at.isValid() || m_at.secsTo(now()) > minutes * 60) look();
}

void RoomRunner::look(std::function<void(bool)> then)
{
    if (m_sample || isBusy() || m_checker->isBusy() || !m_conn->isOpen()) {
        if (then) then(false);
        return;
    }
    begin(Work::Looking, q("Asking Jellyfin who is watching…"));
    const int round = m_round;
    const auto files = [this, round, then] {
        if (round != m_round || m_work != Work::Looking) {
            if (then) then(false);
            return;
        }
        fill();
        say(q("Looking at the files on the server…"), -1);
        struct Looked {
            Input in;
            QList<core::facts::Drive> drives;
            QList<Use> uses;
            bool ok = false;
        };
        const QStringList all = toLookAt(m_in);
        m_asked = QSet<QString>(all.cbegin(), all.cend());
        m_conn->run<Looked>([in = m_in, all, stop = m_stop](core::SshSession& s) {
            Looked r;
            r.in = in;
            const Shell sh = shellOf(s, stop);
            QByteArray out;
            r.ok = sh.look(core::facts::drivesCommand(), &out) && converting(sh, &r.uses) && lookAt(all, &r.in, sh);
            r.drives = core::facts::parseDrives(QString::fromUtf8(out));
            return r;
        }, [this, round, then](const Looked& r) {
            if (round != m_round) {
                if (then) then(false);
                return;
            }
            m_problem = r.ok ? QString() : m_conn->isOpen() ? q("The server didn't say how the files are now.") : LibraryChecker::lost(m_in.server);
            if (r.ok) {
                m_in.now = r.in.now;
                m_in.clock = r.in.clock;
                m_in.home = m_conn->home();
                m_at = now();
                // Only drives that something of the libraries is on
                QSet<QString> on;
                for (const Now& n : std::as_const(m_in.now))
                    if (!n.mount.isEmpty()) on << n.mount;
                m_drives = r.drives;
                m_drives.removeIf([&](const core::facts::Drive& d) {
                    if (on.contains(d.mount)) return false;
                    return std::none_of(m_in.folders.cbegin(), m_in.folders.cend(), [&](const QString& f) {
                        const int i = core::facts::driveOf(r.drives, f);
                        return i >= 0 && r.drives.at(i).mount == d.mount;
                    });
                });
                m_watching += r.uses;
            }
            end();
            fill();
            find();
            if (then) then(r.ok);
        });
    };
    askWatching([files](const QString&) { files(); });
}

// ---------------------------------------------------------------------------------------------------------------
// What was confirmed

void RoomRunner::carryOut(Work w, const QString& doing, std::function<Done(const Shell&)> what, std::function<void(const Done&)> then)
{
    m_conn->run<Done>([self = QPointer<RoomRunner>(this), what, w, doing, stop = m_stop](core::SshSession& s) {
        Shell sh = shellOf(s, stop);
        sh.step = [self, w, doing](int done, int of) {
            QMetaObject::invokeMethod(qApp, [self, w, doing, done, of] {
                if (self && self->m_work == w && !*self->m_stop) self->say(QStringLiteral("%1 %2 of %3…").arg(doing, fmt::count(done), fmt::count(of)), of > 0 ? double(done) / of : -1);
            }, Qt::QueuedConnection);
        };
        sh.keep = [self](const QList<Kept>& l) {
            QMetaObject::invokeMethod(qApp, [self, l] { if (self) self->remember(l); }, Qt::QueuedConnection);
        };
        return what(sh);
    }, std::move(then));
}

void RoomRunner::move(const Plan& confirmed, Then then)
{
    Outcome o;
    o.before = m_checker->report().findings;
    o.server = confirmed.server;
    o.error = whyNotOn(confirmed.server);
    if (!o.error.isEmpty()) return then(o);
    begin(Work::Moving, q("Looking whether they are still as they were…"));
    askWatching([this, confirmed, o, then](const QString& problem) mutable {
        if (!problem.isEmpty()) {
            end();
            o.error = problem;
            return then(o);
        }
        fill();
        if (!m_in.readOnly.isEmpty()) {                            // (switched on just now)
            end();
            o.error = m_in.readOnly;
            return then(o);
        }
        auto blind = std::make_shared<std::atomic_bool>(false);
        carryOut(Work::Moving, q("Moving to the Trash:"), [confirmed, in = m_in, blind](const Shell& sh) mutable {
            if (!converting(sh, &in.uses)) {
                *blind = true;
                return Done{};
            }
            return moveAll(confirmed, in, sh);
        }, [this, o, then, blind](const Done& d) mutable {
            o.done = d;
            if (*blind) o.error = m_conn->isOpen() ? q("The server didn't say what is being converted. Nothing was moved.") : LibraryChecker::lost(m_in.server);
            remember(d.kept);
            QStringList paths;
            for (const Kept& k : d.kept) paths << k.item.originalPath;
            for (const core::remote::TrashItem& i : d.unknown) paths << i.originalPath;
            for (const QString& p : std::as_const(paths)) m_in.now[p] = Now{.type = '-'};
            end();
            keepFindings(o.before, paths);
            m_checker->wentAway(paths);                            // (and checked() from there)
            o.at = m_checker->report().at;
            o.after = m_checker->report().findings.size();
            find();
            then(o);
        });
    });
}

void RoomRunner::undo(const Outcome& of, Then then)
{
    Outcome o;
    o.error = whyNotOn(of.server);
    if (!o.error.isEmpty()) return then(o);
    begin(Work::PuttingBack, q("Putting them back…"));
    carryOut(Work::PuttingBack, q("Putting back:"), [kept = of.done.kept, unknown = of.done.unknown, at = now(), files = of.done.unknownFiles, size = of.done.unknownSize](const Shell& sh) {
        Done d = putBackAll(kept, sh, at);
        if (unknown.isEmpty()) return d;
        if (d.lost || d.stopped) {
            for (const core::remote::TrashItem& i : unknown) d.stayed << qMakePair(i.originalPath, d.lost ? q("The connection to the server was lost.") : q("It was stopped before that."));
            return d;
        }
        const Done u = core::room::putBackMoved(unknown, sh);
        d.unknown = u.unknown;
        d.stayed += u.stayed;
        d.lost = u.lost;
        d.stopped = u.stopped;
        d.unknownFiles = u.stayed.isEmpty() ? files : int(u.unknown.size());
        d.unknownSize = u.stayed.isEmpty() ? size : 0;
        return d;
    }, [this, o, then, of](const Done& d) mutable {
        o.done = d;
        forget(d.kept + d.gone);
        end();
        // (Only some of them are back: then the next check finds them.)
        for (const Kept& k : d.kept) m_wentPaths.remove(k.item.originalPath);
        for (const core::remote::TrashItem& i : of.done.unknown) m_wentPaths.remove(i.originalPath);
        const core::check::Report& r = m_checker->report();
        const bool same = r.at == of.at && r.findings.size() == of.after;
        if (d.stayed.isEmpty() && !d.lost && !d.stopped) m_checker->cameBack(same ? of.before : QList<core::check::Finding>());
        then(o);
        look();
    });
}

// What the check had found of the files that go, for when they are put back before the next one.
void RoomRunner::keepFindings(const QList<core::check::Finding>& before, const QStringList& paths)
{
    if (m_wentOf != m_checker->report().at) m_went.clear(), m_wentPaths.clear();
    m_wentOf = m_checker->report().at;
    for (const QString& p : paths) m_wentPaths << p;
    for (const core::check::Finding& f : before) {
        const QStringList its = core::room::pathsOf(f);
        if (std::none_of(its.cbegin(), its.cend(), [&paths](const QString& p) { return paths.contains(p); })) continue;
        if (std::none_of(m_went.cbegin(), m_went.cend(), [&f](const core::check::Finding& o) { return o.id == f.id; })) m_went << f;
    }
}

bool RoomRunner::listAgain(const QList<Kept>& back)
{
    QStringList paths;
    for (const Kept& k : back) {
        paths << k.item.originalPath;
        m_wentPaths.remove(k.item.originalPath);
    }
    if (m_wentOf != m_checker->report().at) m_went.clear(), m_wentPaths.clear();
    const QList<core::check::Finding> now = core::room::listedAgain(m_checker->report().findings, m_went, m_wentPaths, paths);
    QStringList listed;
    for (const core::check::Finding& f : now) listed += core::room::pathsOf(f);
    for (const QString& p : std::as_const(paths)) m_in.now.remove(p);      // (looked at anew)
    m_checker->cameBack(now);
    return std::all_of(paths.cbegin(), paths.cend(), [&listed](const QString& p) { return listed.contains(p); });
}

void RoomRunner::putBack(const QList<Kept>& l, Then then)
{
    Outcome o;
    if (l.isEmpty()) o.error = whyNot();
    for (const Kept& k : l)
        if (o.error.isEmpty()) o.error = whyNotOn(k.server);
    if (!o.error.isEmpty()) return then(o);
    begin(Work::PuttingBack, q("Putting them back…"));
    carryOut(Work::PuttingBack, q("Putting back:"), [l, at = now()](const Shell& sh) { return putBackAll(l, sh, at); }, [this, o, then](const Done& d) mutable {
        o.done = d;
        forget(d.kept + d.gone);
        end();
        if (!d.kept.isEmpty()) o.listed = listAgain(d.kept);       // (and Jellyfin reads its folders again)
        find();
        then(o);
        look();
    });
}

void RoomRunner::empty(const QList<Kept>& l, Then then)
{
    Outcome o;
    if (l.isEmpty()) o.error = whyNot();
    for (const Kept& k : l)
        if (o.error.isEmpty()) o.error = whyNotOn(k.server);
    if (!o.error.isEmpty()) return then(o);
    begin(Work::Emptying, q("Looking whether they are still what was put there…"));
    carryOut(Work::Emptying, q("Deleting for good:"), [l, at = now()](const Shell& sh) { return emptyAll(l, sh, at); }, [this, o, then](const Done& d) mutable {
        o.done = d;
        forget(d.kept + d.gone);
        end();
        find();
        then(o);
        look();                                                    // (how much is free now)
    });
}

// ---------------------------------------------------------------------------------------------------------------
// What it put into a Trash

QString RoomRunner::file() { return appdata::folder().isEmpty() ? QString() : QDir(appdata::folder()).filePath(QStringLiteral("room.json")); }

void RoomRunner::load()
{
    if (m_loaded || m_sample) return;
    m_loaded = true;
    if (file().isEmpty()) return;
    for (const QJsonValue& v : core::kept::read(file()).value(q("kept")).toArray()) {
        const Kept k = Kept::fromJson(v.toObject());
        if (core::room::isSound(k)) m_kept << k;
    }
}

void RoomRunner::save()
{
    if (m_sample || file().isEmpty()) return;
    QJsonArray l;
    for (const Kept& k : std::as_const(m_kept)) l << k.toJson();
    core::kept::write(file(), QJsonDocument(QJsonObject{{q("kept"), l}}).toJson(QJsonDocument::Compact));
}

void RoomRunner::remember(const QList<Kept>& l)
{
    load();
    bool any = false;
    for (const Kept& k : l)
        if (!m_kept.contains(k)) {
            m_kept << k;
            any = true;
        }
    if (any) save();
}

void RoomRunner::forget(const QList<Kept>& l)
{
    load();
    if (m_kept.removeIf([&l](const Kept& k) { return l.contains(k); }) > 0) save();
}

QList<Kept> RoomRunner::kept() const
{
    const_cast<RoomRunner*>(this)->load();
    QList<Kept> l;
    for (const Kept& k : m_kept)
        if (k.server == m_in.server) l << k;
    return l;
}

QList<Kept> RoomRunner::due() const
{
    QList<Kept> l = kept();
    l.removeIf([at = now()](const Kept& k) { return !isDue(k, at); });
    return l;
}

void RoomRunner::showSample(const Sample& s)
{
    m_sample = true;
    m_in = s.in;
    m_drives = s.drives;
    m_kept = s.kept;
    m_at = s.now;
    m_clock = [at = s.now] { return at; };
    find();
}
