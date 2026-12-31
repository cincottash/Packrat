#include "Alerts.h"

#include "Jobs.h"
#include "NetAdapters.h"
#include "ServerDialog.h"
#include "Settings.h"
#include "SshConnection.h"
#include "core/JobBook.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSaveFile>
#include <QUrl>

#include <algorithm>
#include <utility>

namespace hl = core::health;
namespace sm = core::smart;

namespace {

QString part(QString name) { return name.replace(QLatin1Char('|'), QLatin1Char('/')); }
QString source(const char* what, const QString& server) { return QLatin1String(what) + QLatin1Char('|') + part(server); }

// The same computer and the same way in: a connection that is open can go on.
bool sameWay(const core::SshProfile& a, const core::SshProfile& b)
{
    return a.host == b.host && a.tailscaleHost == b.tailscaleHost && a.through == b.through && a.port == b.port && a.user == b.user && a.auth == b.auth && a.keyFile == b.keyFile;
}

bool isThisPc(const QString& host) { return host == QLatin1String("localhost") || host == QLatin1String("::1") || host.startsWith(QLatin1String("127.")); }

}  // namespace

struct Alerts::Line {
    SshConnection* conn = new SshConnection;
    std::shared_ptr<bool> wanted = std::make_shared<bool>(true);       // false: what still comes of it is nobody's any more
    ~Line()
    {
        *wanted = false;
        delete conn;
    }
};

Alerts* Alerts::it()
{
    static QPointer<Alerts> one;                        // (as Jobs: gone before the application is)
    if (!one) one = new Alerts(QCoreApplication::instance());
    return one;
}

Alerts::Alerts(QObject* parent) : QObject(parent)
{
    m_timer.setInterval(kTick * 1000);
    connect(&m_timer, &QTimer::timeout, this, &Alerts::tick);
    m_saveSoon.setSingleShot(true);
    m_saveSoon.setInterval(2000);
    connect(&m_saveSoon, &QTimer::timeout, this, &Alerts::save);
    m_changedSoon.setSingleShot(true);
    m_changedSoon.setInterval(0);
    connect(&m_changedSoon, &QTimer::timeout, this, &Alerts::changed);
    // Signed in to on some page: it can be watched from now on.
    connect(&SignIns::all(), &SignIns::worked, this, [this](const QString& name) {
        serversChanged();
        if (Server* s = find(name); s && s->watched && s->reach == Reach::NeedsYou) {
            s->reach = Reach::NotYet;
            s->why.clear();
            m_next = now();
            touch(false);
        }
    });
}

Alerts::~Alerts() = default;

void Alerts::forget()
{
    m_timer.stop();
    m_saveSoon.stop();
    m_lines.clear();
    m_s = nullptr;
    m_servers.clear();
    m_book = {};
    m_lastTick = m_next = {};
    m_started = m_sample = m_byHand = m_thisByHand = m_starting = m_inRound = m_unsaved = m_jellyfinAsked = false;
    m_hasNetwork = true;
    ++m_round;
    m_file.clear();
    m_untold.clear();
    m_reader = {};
    m_askJellyfin = {};
    m_network = {};
    m_clock = {};
    m_saver = {};
    touch(false);
}

void Alerts::touch(bool save)
{
    if (!m_changedSoon.isActive()) m_changedSoon.start();
    if (!save) return;
    m_unsaved = true;
    if (!m_saveSoon.isActive()) m_saveSoon.start();
}

// ---------------------------------------------------------------------------------------------------------------
// The servers

const Alerts::Server* Alerts::server(const QString& name) const
{
    for (const Server& s : m_servers)
        if (s.p.name == name) return &s;
    return nullptr;
}
Alerts::Server* Alerts::find(const QString& name) { return const_cast<Server*>(std::as_const(*this).server(name)); }

bool Alerts::usual(const core::SshProfile& p) const { return p.isValid() && (p.auth != QLatin1String("password") || !serverSecret(p).isEmpty()); }

void Alerts::setSettings(Settings* s)
{
    m_s = s;
    serversChanged();
}

void Alerts::serversChanged()
{
    if (!m_s || m_sample) return;
    // Renamed: the same way in under another name, and the old name is gone.
    for (Server& old : m_servers) {
        const auto named = [this](const QString& n) { return std::any_of(m_s->servers.cbegin(), m_s->servers.cend(), [&n](const core::SshProfile& p) { return p.name == n; }); };
        if (named(old.p.name)) continue;
        for (const core::SshProfile& p : std::as_const(m_s->servers)) {
            if (server(p.name) || !sameWay(old.p, p)) continue;
            m_book.rename(old.p.name, p.name);
            for (QString& h : m_s->healthServers)
                if (h.mid(1) == old.p.name) h = h.left(1) + p.name;
            if (const auto l = m_lines.find(old.p.name); l != m_lines.end()) {
                letGo(std::move(l->second));
                m_lines.erase(l);
            }
            old.p = p;
            old.looking = false;
            break;
        }
    }
    QList<Server> now;
    for (const core::SshProfile& p : std::as_const(m_s->servers)) {
        Server s;
        if (const Server* before = server(p.name)) {
            s = *before;
            if (!sameWay(s.p, p)) {                      // another address or sign-in: what was known of it doesn't count
                s.reach = Reach::NotYet;
                s.why.clear();
                s.looking = false;
                m_next = this->now();
            }
        }
        s.p = p;
        const bool was = s.watched;
        s.watched = m_s->healthServers.contains(QLatin1Char('+') + p.name) || (!m_s->healthServers.contains(QLatin1Char('-') + p.name) && usual(p));
        if (s.watched && !was) m_next = this->now();
        now << s;
    }
    QStringList gone;
    for (const Server& s : std::as_const(m_servers))
        if (std::none_of(now.cbegin(), now.cend(), [&s](const Server& n) { return n.p.name == s.p.name; })) gone << s.p.name;
    m_servers = now;
    for (const QString& n : std::as_const(gone)) dropServer(n, hl::End::Unwatched);
    touch();
}

void Alerts::dropServer(const QString& name, hl::End how)
{
    for (const char* what : {"look", "server", "drives", "jellyfin", "backup"}) m_book.drop(source(what, name), how, now());
    if (const auto l = m_lines.find(name); l != m_lines.end()) {
        letGo(std::move(l->second));
        m_lines.erase(l);
    }
}

int Alerts::watchedServers() const
{
    return int(std::count_if(m_servers.cbegin(), m_servers.cend(), [](const Server& s) { return s.watched; }));
}

void Alerts::setWatched(const QString& name, bool on)
{
    Server* s = find(name);
    if (!s || !m_s || s->watched == on) return;
    m_s->healthServers.removeAll(QLatin1Char('+') + name);
    m_s->healthServers.removeAll(QLatin1Char('-') + name);
    if (on != usual(s->p)) m_s->healthServers << (on ? QLatin1Char('+') : QLatin1Char('-')) + name;
    s->watched = on;
    s->looking = false;
    if (on) {
        s->reach = Reach::NotYet;
        s->drivesTried = {};                            // asked again with the first look: what they say is an alert again
        m_next = now();
    } else {
        dropServer(name, hl::End::Unwatched);
    }
    if (m_saver) m_saver();
    touch();
    if (on && m_started) QTimer::singleShot(0, this, &Alerts::tick);
}

bool Alerts::isOn() const { return m_sample || (m_s && m_s->healthOn); }

void Alerts::setOn(bool on)
{
    if (!m_s || m_s->healthOn == on) return;
    m_s->healthOn = on;
    if (m_saver) m_saver();
    optionsChanged();
}

void Alerts::optionsChanged()
{
    if (!m_s || m_sample) return;
    if (!m_s->healthOn) {
        // Off means off: no connection stays, and nothing is said about what nobody looks at.
        ++m_round;
        m_inRound = m_byHand = false;
        cutLines();
        for (Server& s : m_servers) {
            s.looking = false;
            s.reach = Reach::NotYet;
            dropServer(s.p.name, hl::End::Unwatched);
        }
        m_book.drop(source("jellyfin", QString()), hl::End::Unwatched, now());
        m_untold.clear();
    } else {
        for (Server& s : m_servers) s.drivesTried = {};
        m_next = now();
        if (m_started) QTimer::singleShot(0, this, &Alerts::tick);
    }
    touch();
}

// ---------------------------------------------------------------------------------------------------------------
// The clock

void Alerts::start()
{
    if (m_started || m_sample) return;
    m_started = true;
    m_lastTick = now();
    m_next = now().addSecs(5);                          // the window comes first
    m_timer.start();
    QTimer::singleShot(5500, this, &Alerts::tick);
}

void Alerts::stop()
{
    m_timer.stop();
    m_started = false;
    ++m_round;
    if (m_unsaved) save();
    m_lines.clear();                                    // (the app closes: here it is waited for)
}

void Alerts::tick()
{
    if (m_sample || !m_s) return;
    const QDateTime t = now();
    const bool slept = m_lastTick.isValid() && (m_lastTick.secsTo(t) > kSleep || m_lastTick.secsTo(t) < -kSleep);     // (or the clock was set)
    m_lastTick = t;
    if (!m_s->healthOn) return;
    if (slept) {
        // What wasn't long enough for an alert yet begins again, and the connections are gone. The network needs a moment.
        ++m_round;
        m_inRound = false;
        for (Server& s : m_servers) s.looking = false;
        m_book.slept();
        cutLines();
        m_next = t.addSecs(m_byHand ? 0 : 20);
        touch(false);
    }
    if (!m_untold.isEmpty() && !core::jobs::isQuiet(m_s->quietHours, t.time())) {
        const QStringList keys = std::exchange(m_untold, {});
        for (const QString& k : keys)
            if (const hl::Alert* a = m_book.find(k); a && !a->hidden) tell(a->f);
    }
    if (!m_next.isValid() || t >= m_next) round(m_byHand);
}

void Alerts::lookNow()
{
    if (m_sample || !m_s) return;
    m_byHand = true;
    if (!m_inRound) {
        cutLines();                                     // signed in anew: what the user name was allowed meanwhile counts only then
        round(true);
    }
    touch(false);
}

void Alerts::lookAgain(const QString& name)
{
    if (Server* s = find(name); s && s->reach == Reach::NeedsYou) {
        s->reach = Reach::NotYet;
        s->why.clear();
    }
    m_next = now();
    touch(false);
    if (m_started) QTimer::singleShot(1500, this, &Alerts::tick);
}

bool Alerts::hasNetwork() const
{
    return m_hasNetwork || std::none_of(m_servers.cbegin(), m_servers.cend(), [](const Server& s) { return s.watched && !isThisPc(s.p.host); });
}

bool Alerts::isLooking() const { return m_inRound || m_byHand; }

QDateTime Alerts::lastLook() const
{
    QDateTime t;
    for (const Server& s : m_servers)
        if (s.watched && s.looked.isValid() && (!t.isValid() || s.looked > t)) t = s.looked;
    return t;
}

void Alerts::round(bool byHand)
{
    if (m_inRound || !isOn()) return;                   // the one before still goes on: a slow server gets no second question
    m_next = now().addSecs(kEvery);
    const bool network = m_network ? m_network() : netadapters::hasNetwork();
    if (!network) m_book.slept();                       // this PC has no network: nobody can say anything about a server
    if (network != m_hasNetwork) touch(false);
    m_hasNetwork = network;
    ++m_round;
    m_inRound = m_starting = true;
    m_thisByHand = byHand;
    m_jellyfinAsked = false;
    QStringList names;
    for (const Server& s : std::as_const(m_servers)) names << s.p.name;
    for (const QString& n : std::as_const(names))       // (an answer can come at once)
        if (Server* s = find(n)) lookAt(*s, byHand);
    m_starting = false;
    finish();
}

void Alerts::lookAt(Server& s, bool byHand)
{
    if (!s.watched || s.looking) return;
    if (s.reach == Reach::NeedsYou && !byHand) return;  // not again until the user signed in: each try is a refused one in its log
    if (!m_hasNetwork && !isThisPc(s.p.host)) return;
    s.looking = true;
    s.round = m_round;
    touch(false);
    const auto read = m_reader ? m_reader : Reader([this](const core::SshProfile& p, const QString& c, int sec, Then then) { overSsh(p, c, sec, std::move(then)); });
    read(s.p, hl::lookCommand(rules().of(hl::Kind::SignIns).on), 45,
         [self = QPointer<Alerts>(this), name = s.p.name, round = m_round, drives = byHand || drivesDue(s)](const Reply& r) {
             if (self) self->took(name, round, r, drives);
         });
}

bool Alerts::drivesDue(const Server& s) const
{
    if (!rules().of(hl::Kind::DriveFails).on) return false;
    if (!s.drivesTried.isValid()) return true;
    const QDateTime t = now().toLocalTime();
    QDateTime today(t.date(), QTime(kDriveHour, 0));
    if (t < today) today = today.addDays(-1);
    return s.drivesTried < today;
}

void Alerts::took(const QString& name, int round, const Reply& r, bool drives)
{
    Server* s = find(name);
    if (!s || !s->looking || s->round != round || round != m_round) return;      // turned off, renamed, or the PC slept meanwhile
    const QDateTime t = now();
    const hl::Rules rs = rules();
    switch (r.what) {
    case Reply::Answered: {
        const hl::Look l = hl::parseLook(r.text);
        feed(source("server", name), {});
        s->reach = l.ok ? Reach::Fine : Reach::Slow;
        s->why = l.ok ? QString() : QStringLiteral("It answered, but not with everything that was asked.");
        if (!l.ok) break;
        s->look = l;
        s->looked = t;
        s->memory.note(l, t);
        feed(source("look", name), hl::findings(name, l, s->memory, rs, m_book.keys(), t));
        break;
    }
    case Reply::Silent:
        s->reach = Reach::Silent;
        s->why = r.why;
        feed(source("server", name), rs.of(hl::Kind::Server).on ? QList<hl::Finding>{hl::noAnswer(name)} : QList<hl::Finding>{});
        break;
    case Reply::NeedsYou:                               // it's there, it only wants to know who asks
        s->reach = Reach::NeedsYou;
        s->why = r.why;
        feed(source("server", name), {});
        break;
    case Reply::Failed:
        s->reach = Reach::Slow;
        s->why = r.why;
        feed(source("server", name), {});
        break;
    }
    if (rs.of(hl::Kind::Backup).on || s->backup.isValid()) feed(source("backup", name), hl::backupFindings(name, s->backup, rs, t));
    touch();
    if (s->reach != Reach::Fine || !drives) return lookOver(*s);
    s->drivesTried = t;                                 // (also if it comes to nothing: not every two minutes)
    const auto read = m_reader ? m_reader : Reader([this](const core::SshProfile& p, const QString& c, int sec, Then then) { overSsh(p, c, sec, std::move(then)); });
    read(s->p, sm::command(), 120, [self = QPointer<Alerts>(this), name, round](const Reply& a) {
        if (self) self->tookDrives(name, round, a);
    });
}

void Alerts::tookDrives(const QString& name, int round, const Reply& r)
{
    Server* s = find(name);
    if (!s || !s->looking || s->round != round || round != m_round) return;
    const QDateTime t = now();
    if (sm::Answer a = r.what == Reply::Answered ? sm::parse(r.text, t) : sm::Answer(); a.ok) {
        const QList<sm::Disk> before = s->drives.disks;
        sm::keep(a.disks, before);
        s->drives = a;
        s->drivesAt = t;
        if (a.way == sm::Way::Works || std::any_of(a.disks.cbegin(), a.disks.cend(), [](const sm::Disk& d) { return d.known(); }))
            feed(source("drives", name), hl::driveFindings(name, a.disks, before, rules(), m_book.keys()));
    }
    touch();
    lookOver(*s);
}

void Alerts::lookOver(Server& s)
{
    s.looking = false;
    finish();
}

QString Alerts::jellyfinAddress() const
{
    if (!m_s) return {};
    if (!m_s->jellyfinServer.isEmpty()) return m_s->jellyfinServer;
    // The address in Settings counts once it was used or changed: at first it's only a guess.
    return m_s->jellyfinRefresh || m_s->jellyfinUrl != Settings().jellyfinUrl ? m_s->jellyfinUrl : QString();
}

QString Alerts::jellyfinServer() const
{
    const QString host = QUrl(jellyfinAddress()).host();
    for (const Server& s : m_servers)
        if (s.watched && !host.isEmpty() && (s.p.host.compare(host, Qt::CaseInsensitive) == 0 || s.p.tailscaleHost.compare(host, Qt::CaseInsensitive) == 0)) return s.p.name;
    return {};
}

void Alerts::askJellyfin()
{
    const QString address = jellyfinAddress(), on = jellyfinServer();
    const Server* s = on.isEmpty() ? nullptr : server(on);
    if (address.isEmpty() || !m_askJellyfin || (!m_hasNetwork && !isThisPc(QUrl(address).host()))) return finish();
    if (s && s->reach == Reach::Silent) return finish();        // the server is off: that is said already
    m_askJellyfin(address, [self = QPointer<Alerts>(this), round = m_round, on](bool there) {
        if (!self || round != self->m_round || !self->m_inRound) return;
        const hl::Rules rs = self->rules();
        self->feed(source("jellyfin", on), there || !rs.of(hl::Kind::Jellyfin).on ? QList<hl::Finding>{} : QList<hl::Finding>{hl::noJellyfin(on)});
        self->finish();
    });
}

// After each answer: when it was the last one, the round is over.
void Alerts::finish()
{
    if (!m_inRound || m_starting || std::any_of(m_servers.cbegin(), m_servers.cend(), [this](const Server& s) { return s.looking && s.round == m_round; })) return;
    if (!m_jellyfinAsked) {
        m_jellyfinAsked = true;
        return askJellyfin();
    }
    m_inRound = false;
    m_next = now().addSecs(kEvery);
    touch();
    if (m_byHand && !m_thisByHand) {                    // asked for while the usual one was under way: now all of it
        cutLines();
        return round(true);
    }
    if (!std::exchange(m_byHand, false)) return;
    QStringList silent, needs, slow;
    int fine = 0;
    for (const Server& s : std::as_const(m_servers)) {
        if (!s.watched || s.round != m_round) continue;      // (without a network only this PC itself is asked)
        if (s.reach == Reach::Silent) silent << s.p.name;
        else if (s.reach == Reach::NeedsYou) needs << s.p.name;
        else if (s.reach == Reach::Slow) slow << s.p.name;
        else ++fine;
    }
    const qsizetype n = m_book.open().size();
    if (!m_hasNetwork && !fine) emit looked(false, QStringLiteral("This PC has no network right now."));
    else if (!silent.isEmpty()) emit looked(false, QStringLiteral("%1 didn't answer.").arg(silent.join(QStringLiteral(", "))));
    else if (!needs.isEmpty()) emit looked(false, QStringLiteral("%1 can't be looked at before you connect to it.").arg(needs.join(QStringLiteral(", "))));
    else if (!slow.isEmpty()) emit looked(false, QStringLiteral("%1 took too long to answer.").arg(slow.join(QStringLiteral(", "))));
    else emit looked(true, n == 0 ? QStringLiteral("All is well.") : n == 1 ? QStringLiteral("One thing needs attention.") : QStringLiteral("%1 things need attention.").arg(n));
}

// ---------------------------------------------------------------------------------------------------------------
// The quiet connection

void Alerts::letGo(std::unique_ptr<Line> l)
{
    // Its thread can be in the middle of something (looking up a name takes seconds): it goes when that has ended, and the
    // window doesn't wait for it.
    *l->wanted = false;
    SshConnection* conn = std::exchange(l->conn, nullptr);
    conn->stop();
    conn->cut();
    conn->close();
    connect(conn, &SshConnection::idle, conn, [conn] {
        if (!conn->busy()) conn->deleteLater();
    });
}

void Alerts::cutLines()
{
    for (auto& [name, l] : m_lines) letGo(std::move(l));
    m_lines.clear();
}

void Alerts::overSsh(const core::SshProfile& p, const QString& command, int seconds, Then then)
{
    std::unique_ptr<Line>& slot = m_lines[p.name];
    if (!slot) slot = std::make_unique<Line>();
    SshConnection* conn = slot->conn;
    const std::shared_ptr<bool> wanted = slot->wanted;
    const QString secret = serverSecret(p);
    if (secret.isEmpty() && p.auth == QLatin1String("password")) return then({Reply::NeedsYou, QString(), notSignedIn()});

    struct Work {
        bool ended = false, late = false, opened = false;
        std::function<void()> open, read;
        void end() { ended = true; open = read = {}; }
    };
    struct Got {
        bool ok = false;
        QByteArray out;
        QString error;
    };
    auto w = std::make_shared<Work>();
    QTimer::singleShot(seconds * 1000, conn, [w, conn, wanted] {
        if (w->ended || !*wanted) return;
        w->late = true;                                 // it can be a server that hangs: the connection is given up, not waited for
        conn->cut();
    });
    w->read = [w, conn, command, then, wanted] {
        conn->run<Got>([command](core::SshSession& s) {
            Got g;
            g.ok = s.look(command, &g.out, nullptr, nullptr, &g.error);
            return g;
        }, [w, conn, then, wanted](const Got& g) {
            if (!*wanted) w->end();
            if (w->ended) return;
            if (g.ok) {
                w->end();
                return then({Reply::Answered, QString::fromUtf8(g.out), QString()});
            }
            if (w->late || w->opened) {
                w->end();
                conn->cut();
                return then({Reply::Failed, QString(), QStringLiteral("It took too long to answer.")});
            }
            conn->close();                              // the connection from the time before is gone: a new one, once
            w->open();
        });
    };
    w->open = [w, conn, p, secret, then, wanted] {
        w->opened = true;
        conn->open(p, secret, knownHostsFile(), false, [w, p, then, wanted](const SshConnection::Opened& o) {
            if (!*wanted) w->end();
            if (w->ended) return;
            if (o.ok) return w->read();
            w->end();
            using HostKey = core::SshSession::HostKey;
            if (o.hostKey == HostKey::Unknown) return then({Reply::NeedsYou, QString(), notTrusted()});
            if (o.hostKey != HostKey::Known || o.refused || wantsSecret(p, o.error)) return then({Reply::NeedsYou, QString(), o.error});
            then({Reply::Silent, QString(), o.error});
        });
    };
    if (conn->isOpen() && sameWay(conn->profile(), p)) w->read();
    else w->open();
}

// ---------------------------------------------------------------------------------------------------------------
// What was found

void Alerts::feed(const QString& from, const QList<hl::Finding>& found, hl::End how)
{
    const hl::Rules rs = rules();
    for (const hl::Book::Event& e : m_book.look(from, found, rs, now(), how))
        if (rs.of(e.f.kind).notify) tell(e.f);
}

void Alerts::tell(const hl::Finding& f)
{
    if (m_sample) return;
    if (m_s && !f.urgent && core::jobs::isQuiet(m_s->quietHours, now().time())) {
        if (!m_untold.contains(f.key)) m_untold << f.key;                 // in the morning, if it's still so
        return;
    }
    const bool several = watchedServers() > 1 && !f.server.isEmpty() && !f.title.contains(f.server);
    Jobs::it()->alert(several ? f.server + QStringLiteral(": ") + f.title : f.title, hl::wordsOf(f.text, f.since.isValid() ? f.since : now(), now()), f.urgent, [self = QPointer<Alerts>(this)] {
        if (self) emit self->shown();
    });
}

hl::Rules Alerts::rules() const { return m_s ? hl::Rules::from(m_s->healthRules) : hl::Rules(); }

void Alerts::setRule(hl::Kind k, const hl::Rule& r)
{
    if (!m_s) return;
    hl::Rules rs = rules();
    if (rs.of(k) == r) return;
    const hl::Rule before = rs.of(k);
    rs.set(k, r);
    m_s->healthRules = rs.saved();
    if (m_saver) m_saver();
    if (before.on != r.on || before.value != r.value) judgeAgain();
    touch();
}

void Alerts::judgeAgain()
{
    if (m_sample) return;
    const hl::Rules rs = rules();
    const QDateTime t = now();
    const auto names = [this] {
        QStringList l;
        for (const Server& s : m_servers)
            if (s.watched) l << s.p.name;
        return l;
    }();
    for (const QString& n : names) {
        const Server* s = server(n);
        // (What a rule says now, of what was seen last. How long something lasts goes on as it was.)
        if (s->look.ok) feed(source("look", n), hl::findings(n, s->look, s->memory, rs, {}, t), hl::End::Rule);
        if (s->drives.ok) feed(source("drives", n), hl::driveFindings(n, s->drives.disks, {}, rs, {}), hl::End::Rule);
        feed(source("backup", n), hl::backupFindings(n, s->backup, rs, t), hl::End::Rule);
        if (!rs.of(hl::Kind::Server).on) feed(source("server", n), {}, hl::End::Rule);
        if (!rs.of(hl::Kind::Jellyfin).on) feed(source("jellyfin", n), {}, hl::End::Rule);
    }
    if (!rs.of(hl::Kind::Jellyfin).on) feed(source("jellyfin", QString()), {}, hl::End::Rule);
}

QString Alerts::ruleWhy(hl::Kind k) const
{
    QList<const Server*> l;                             // the ones that have answered
    for (const Server& s : m_servers)
        if (s.watched && s.look.ok) l << &s;
    const auto none = [&l](auto has) { return !l.isEmpty() && std::none_of(l.cbegin(), l.cend(), has); };
    switch (k) {
    case hl::Kind::DriveFails:
        if (none([](const Server* s) { return !s->drives.ok || std::any_of(s->drives.disks.cbegin(), s->drives.disks.cend(), [](const sm::Disk& d) { return d.known(); }); }))
            return std::all_of(l.cbegin(), l.cend(), [](const Server* s) { return s->drives.way == sm::Way::None; }) ? QStringLiteral("This server has virtual disks. Their health can't be read here.")
                                                                                                                     : QStringLiteral("The drives can't be read yet. The Drives card says why.");
        break;
    case hl::Kind::Container:
        if (none([](const Server* s) { return s->look.facts.docker; }))
            return std::any_of(l.cbegin(), l.cend(), [](const Server* s) { return s->look.facts.dockerDenied; }) ? QStringLiteral("Docker doesn't let this user name in. The Docker page says what to do.")
                                                                                                                 : QStringLiteral("There is no Docker on the server.");
        break;
    case hl::Kind::Jellyfin:
        if (!m_sample && jellyfinAddress().isEmpty()) return QStringLiteral("Sign in on the Jellyfin page first: Packrat doesn't know its address yet.");
        break;
    case hl::Kind::Heat:
        if (none([](const Server* s) { return !s->look.temperatures.isEmpty(); })) return QStringLiteral("The server has no sensor that can be read.");
        break;
    case hl::Kind::Updates:
        if (none([](const Server* s) { return s->look.facts.securityUpdates >= 0; })) return QStringLiteral("The server doesn't say how many updates are waiting.");
        break;
    case hl::Kind::SignIns:
        if (none([](const Server* s) { return !s->look.logDenied; }))
            return QStringLiteral("The user name %1 may not read the server's log.").arg(l.first()->p.user);
        break;
    case hl::Kind::Backup:
        if (std::none_of(m_servers.cbegin(), m_servers.cend(), [](const Server& s) { return s.backup.isValid(); })) return QStringLiteral("There is no backup yet.");
        break;
    default: break;
    }
    return {};
}

int Alerts::watchedThings() const
{
    int n = 0;
    for (const Server& s : m_servers)
        if (s.watched) n += hl::watched(s.look);
    if (m_sample || !jellyfinAddress().isEmpty()) ++n;
    return n;
}

bool Alerts::hide(const QString& key, bool on)
{
    if (!m_book.hide(key, on)) return false;
    m_untold.removeAll(key);
    touch();
    return true;
}

bool Alerts::removeFromHistory(qint64 number)
{
    if (!m_book.remove(number)) return false;
    touch();
    return true;
}

void Alerts::clearHistory()
{
    if (m_book.clear()) touch();
}

void Alerts::meant(const QString& name, const QStringList& containers)
{
    Server* s = find(name);
    if (!s) return;
    for (const QString& c : containers) s->memory.meant.insert(c, now());
    touch();
}

void Alerts::setLastBackup(const QString& name, const QDateTime& when)
{
    Server* s = find(name);
    if (!s || s->backup == when) return;
    s->backup = when;
    if (isOn() && s->watched) feed(source("backup", name), hl::backupFindings(name, when, rules(), now()));
    touch();
}

// ---------------------------------------------------------------------------------------------------------------
// The file

void Alerts::setFile(const QString& path)
{
    m_file = path;
    QFile f(path);
    if (path.isEmpty() || !f.exists()) return;
    if (!f.open(QIODevice::ReadOnly)) {                 // (it can't be read now: nor is it written over)
        m_file.clear();
        return;
    }
    const QByteArray all = f.read(16 * 1024 * 1024);
    f.close();
    const QJsonDocument d = QJsonDocument::fromJson(all);
    if (!all.trimmed().isEmpty() && !d.object().contains(QLatin1String("history"))) {
        // Not one of ours, or broken: put aside, not written over.
        const QString aside = path + QStringLiteral(".broken");
        QFile::remove(aside);
        QFile::rename(path, aside);
        return;
    }
    m_book.fromJson(d.object());
    const QJsonObject servers = d.object().value(QLatin1String("servers")).toObject();
    const auto time = [](const QJsonValue& v) { return v.toDouble() > 0 ? QDateTime::fromSecsSinceEpoch(qint64(v.toDouble())) : QDateTime(); };
    for (Server& s : m_servers) {
        const QJsonObject o = servers.value(s.p.name).toObject();
        s.memory = hl::Memory::fromJson(o);
        s.drivesAt = time(o.value(QLatin1String("drivesAt")));
        s.drivesTried = time(o.value(QLatin1String("drivesTried")));
        s.backup = time(o.value(QLatin1String("backup")));
        for (const QJsonValue& v : o.value(QLatin1String("drives")).toArray()) s.drives.disks << sm::fromJson(v.toObject());
        s.drives.ok = s.drivesAt.isValid();
        s.drives.way = sm::Way(qBound(0, o.value(QLatin1String("way")).toInt(3), 3));
        s.drives.user = o.value(QLatin1String("user")).toString();
        s.drives.tool = o.value(QLatin1String("tool")).toString();
        s.drives.packages = o.value(QLatin1String("packages")).toString();
        for (const QJsonValue& v : o.value(QLatin1String("refused")).toArray()) s.drives.refused << v.toString();
    }
    // Alerts of a server that is gone, or isn't watched any more.
    for (const hl::Alert& a : m_book.open())
        if (const Server* s = server(a.f.server); !isOn() || (!a.f.server.isEmpty() && (!s || !s->watched))) m_book.drop(a.source, hl::End::Unwatched, now());
    touch(false);
}

void Alerts::save()
{
    m_saveSoon.stop();
    if (!m_unsaved || m_file.isEmpty() || m_sample) return;
    m_unsaved = false;
    QJsonObject all = m_book.toJson(), servers;
    for (const Server& s : std::as_const(m_servers)) {
        QJsonObject o = s.memory.toJson();
        if (s.drivesAt.isValid()) o.insert(QStringLiteral("drivesAt"), s.drivesAt.toSecsSinceEpoch());
        if (s.drivesTried.isValid()) o.insert(QStringLiteral("drivesTried"), s.drivesTried.toSecsSinceEpoch());
        if (s.backup.isValid()) o.insert(QStringLiteral("backup"), s.backup.toSecsSinceEpoch());
        if (s.drives.ok) {
            QJsonArray d;
            for (const sm::Disk& x : s.drives.disks) d << sm::toJson(x);
            o.insert(QStringLiteral("drives"), d);
            o.insert(QStringLiteral("way"), int(s.drives.way));
            o.insert(QStringLiteral("user"), s.drives.user);
            o.insert(QStringLiteral("tool"), s.drives.tool);
            o.insert(QStringLiteral("packages"), s.drives.packages);
            if (!s.drives.refused.isEmpty()) o.insert(QStringLiteral("refused"), QJsonArray::fromStringList(s.drives.refused));
        }
        if (!o.isEmpty()) servers.insert(s.p.name, o);
    }
    all.insert(QStringLiteral("version"), 1);
    all.insert(QStringLiteral("servers"), servers);
    QSaveFile f(m_file);
    if (!f.open(QIODevice::WriteOnly)) return;          // a folder that can't be written to: it goes on without the file
    f.write(QJsonDocument(all).toJson(QJsonDocument::Compact));
    f.commit();
}
