#include "CommandHost.h"

#include "ServerDialog.h"
#include "SshConnection.h"
#include "core/Format.h"

#include <QRegularExpression>
#include <QTimer>

#include <utility>

using core::commands::Command;
using core::commands::Kind;
namespace cron = core::cron;

namespace {

// Everything a value in braces can be, in one look. Nothing in it changes anything.
QString knowCommand(const QString& media)
{
    return QStringLiteral(
               "LC_ALL=C; export LC_ALL; t=; command -v timeout >/dev/null 2>&1 && t='timeout 10'\n"
               "echo @containers; $t docker ps -a --format '{{.Names}}\t{{.State}}' 2>/dev/null\n"
               "echo @drives; lsblk -dPno NAME,SIZE,MODEL,TYPE 2>/dev/null\n"
               "echo @services; systemctl list-unit-files --type=service --no-legend --no-pager 2>/dev/null | awk '$2 == \"enabled\" || $2 == \"disabled\" {print $1}' | head -n 400\n"
               "echo @folders; m=%1; [ -n \"$m\" ] && [ -d \"$m\" ] && { printf '%s\\n' \"$m\"; $t find \"$m\" -mindepth 1 -maxdepth 2 -type d ! -name '.*' 2>/dev/null | sort | head -n 200; }\n"
               "exit 0")
        .replace(QLatin1String("%1"), core::commands::quoted(media).isEmpty() ? QStringLiteral("''") : core::commands::quoted(media));
}

CommandHost::Known parseKnown(const QByteArray& out)
{
    CommandHost::Known k;
    QString part;
    for (const QString& line : QString::fromUtf8(out).split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        if (line.startsWith(QLatin1Char('@'))) {
            part = line;
        } else if (part == QLatin1String("@containers")) {
            const QString name = line.section(QLatin1Char('\t'), 0, 0), state = line.section(QLatin1Char('\t'), 1);
            k.all[Kind::Container].append({name, state == QLatin1String("running") ? name : name + QStringLiteral(" (stopped)")});
        } else if (part == QLatin1String("@drives")) {
            static const QRegularExpression field(QStringLiteral("(\\w+)=\"([^\"]*)\""));
            QHash<QString, QString> f;
            for (auto it = field.globalMatch(line); it.hasNext();) {
                const auto m = it.next();
                f.insert(m.captured(1), m.captured(2).trimmed());
            }
            if (f.value(QStringLiteral("TYPE")) != QLatin1String("disk") || f.value(QStringLiteral("NAME")).startsWith(QLatin1String("zram"))) continue;
            QStringList text{QStringLiteral("/dev/") + f.value(QStringLiteral("NAME"))};
            if (const QString m = f.value(QStringLiteral("MODEL")); !m.isEmpty()) text << m;
            if (const QString s = f.value(QStringLiteral("SIZE")); !s.isEmpty()) text << s;
            k.all[Kind::Drive].append({text.first(), text.join(QStringLiteral(", "))});
        } else if (part == QLatin1String("@services")) {
            QString name = line.trimmed();
            if (name.endsWith(QLatin1String(".service"))) name.chop(8);
            if (!name.isEmpty() && !name.endsWith(QLatin1Char('@'))) k.all[Kind::Service].append({name, name});
        } else if (part == QLatin1String("@folders")) {
            k.all[Kind::Folder].append({line, line});
        }
    }
    auto& c = k.all[Kind::Container];
    std::stable_sort(c.begin(), c.end(), [](const auto& a, const auto& b) { return a.text.endsWith(QLatin1Char(')')) < b.text.endsWith(QLatin1Char(')')); });
    return k;
}

}  // namespace

CommandHost::CommandHost(Settings& s, QWidget* page) : QObject(page), m_s(s), m_page(page) {}

CommandHost::~CommandHost()
{
    for (auto& [name, l] : m_lines)
        if (l.conn) {
            l.conn->stop();
            l.conn->cut();
        }
}

const core::SshProfile* CommandHost::profile(const QString& server) const
{
    for (const core::SshProfile& p : std::as_const(m_s.servers))
        if (p.name == server) return &p;
    return nullptr;
}

void CommandHost::forget(const QString& server)
{
    const auto it = m_lines.find(server);
    if (it == m_lines.end() || it->second.opening) return;
    if (it->second.conn) it->second.conn->cut();
    m_lines.erase(it);
    emit changed(server);
}

void CommandHost::with(const QString& server, bool ask, std::function<void(SshConnection*, const QString&)> then)
{
    const core::SshProfile* p = profile(server);
    if (!p) return then(nullptr, QStringLiteral("%1 isn't in the list of servers any more.").arg(server));
    Line& l = m_lines[server];
    if (!l.conn) l.conn = std::make_unique<SshConnection>();
    // Edited since: another address, or somebody else signs in.
    if (const core::SshProfile& q = l.conn->profile(); l.conn->isOpen() && !l.opening && (q.host != p->host || q.tailscaleHost != p->tailscaleHost || q.port != p->port || q.user != p->user)) l.conn->close();
    if (l.conn->isOpen() && !l.opening) return then(l.conn.get(), {});
    // Somebody waits for it now, and it is only being tried quietly: asked once more, if that comes to nothing.
    if (l.opening && ask && !l.asking) {
        l.waiting << [this, server, then](SshConnection* c, const QString& problem) {
            if (c) return then(c, {});
            Q_UNUSED(problem);
            QTimer::singleShot(0, this, [this, server, then] { with(server, true, then); });
        };
        return;
    }
    l.waiting << then;
    if (l.opening) return;
    l.opening = true;
    l.asking = ask;
    const auto done = [self = QPointer<CommandHost>(this), server](bool ok, const QString& error) {
        if (!self) return;
        const auto it = self->m_lines.find(server);
        if (it == self->m_lines.end()) return;
        Line& now = it->second;
        now.opening = now.asking = false;
        const auto waiting = std::exchange(now.waiting, {});
        SshConnection* c = ok ? now.conn.get() : nullptr;
        for (const auto& w : waiting) w(c, ok ? QString() : error.isEmpty() ? QStringLiteral("Couldn't connect to %1.").arg(server) : error);
    };
    if (connectForTests) return connectForTests(*p, l.conn.get(), done);
    if (ask) connectServer(l.conn.get(), *p, m_page, done);
    else connectQuietly(l.conn.get(), *p, done);
}

void CommandHost::run(const QString& server, bool ask, const QString& command, bool writes, std::function<void(const Answer&)> done)
{
    with(server, ask, [this, server, command, writes, done](SshConnection* c, const QString& problem) {
        if (!c) {
            Answer a;
            a.error = problem;
            return done(a);
        }
        c->run<Answer>(
            [command, writes](core::SshSession& s) {
                Answer a;
                a.ran = writes ? s.exec(command, &a.out, &a.err, &a.code, &a.error) : s.look(command, &a.out, &a.err, &a.code, &a.error);
                return a;
            },
            [this, server, done](const Answer& a) {
                if (!a.ran) {                                // it broke: opened again the next time
                    const auto it = m_lines.find(server);
                    if (it != m_lines.end() && it->second.conn && !it->second.opening) it->second.conn->close();
                }
                done(a);
            });
    });
}

void CommandHost::know(const QString& server, std::function<void(const Known&)> done)
{
    if (sample()) return done(m_samples.value(server));
    const core::SshProfile* p = profile(server);
    run(server, true, knowCommand(p ? p->mediaFolder : QString()), false, [done](const Answer& a) {
        Known k = parseKnown(a.out);
        if (!a.ran) k.problem = a.error;
        done(k);
    });
}

const CommandHost::State* CommandHost::state(const QString& server) const
{
    const auto it = m_lines.find(server);
    return it == m_lines.end() ? nullptr : &it->second.state;
}

bool CommandHost::looking(const QString& server) const
{
    const auto it = m_lines.find(server);
    return it != m_lines.end() && it->second.looking;
}

void CommandHost::look(const QString& server, bool ask, std::function<void()> done)
{
    if (sample()) return done ? done() : void();
    m_lines[server].looking = true;
    run(server, ask, cron::lookCommand(), false, [this, server, ask, done](const Answer& a) {
        if (!m_lines.contains(server)) return;
        const auto end = [this, server, done] {
            m_lines[server].looking = false;
            emit changed(server);
            if (done) done();
        };
        State& s = m_lines[server].state;
        if (!a.ran) {
            s.problem = a.error;
            s.looked = false;
            return end();
        }
        s.look = cron::parseLook(a.out, a.err, a.code);
        s.problem.clear();
        s.looked = true;
        QStringList ids;
        for (const Command& c : std::as_const(m_s.savedCommands.commands))
            if (c.plan && c.plan->server == server) ids << c.id;
        if (ids.isEmpty()) return end();
        run(server, ask, cron::runsCommand(ids), false, [this, server, end](const Answer& r) {
            if (!m_lines.contains(server)) return;
            if (r.ran) m_lines[server].state.runs = cron::parseRuns(r.out);
            end();
        });
    });
}

void CommandHost::lookAll()
{
    QStringList all;
    for (const Command& c : std::as_const(m_s.savedCommands.commands))
        if (c.plan && !all.contains(c.plan->server) && profile(c.plan->server)) all << c.plan->server;
    for (const QString& s : std::as_const(all))
        if (!looking(s)) look(s, false);
}

void CommandHost::check(const QString& server, const QString& line, std::function<void(const cron::Check&, const QString&)> done)
{
    if (sample()) return done({}, {});
    run(server, true, cron::checkCommand(line), false, [done](const Answer& a) { done(a.ran ? cron::parseCheck(a.out) : cron::Check(), a.ran ? QString() : a.error); });
}

void CommandHost::write(const QString& server, const cron::Write& w, std::function<void(const QString&)> done)
{
    if (sample()) return done(QStringLiteral("This is a sample: nothing is written anywhere."));
    run(server, true, cron::writeCommand(w), true, [this, server, done](const Answer& a) {
        const QString problem = a.ran ? cron::writeProblem(a.code, a.err) : a.error;
        look(server, false, [done, problem] { done(problem); });   // as it is now, whatever came of it
    });
}

void CommandHost::takeOut(const QString& server, const QString& id, bool forget, std::function<void(const QString&)> done)
{
    look(server, true, [this, server, id, forget, done] {
        const State* s = state(server);
        if (!s || !s->looked || !s->look.ok) return done(s && !s->problem.isEmpty() ? s->problem : s && !s->look.problem.isEmpty() ? s->look.problem : QStringLiteral("The server's schedule couldn't be read."));
        const QByteArray before = s->look.table;
        write(server, {before, cron::without(before, id), id, {}, forget}, done);
    });
}

void CommandHost::send(const QString& server, bool ask, const QString& command, bool writes, std::function<void(bool, int, const QByteArray&, const QByteArray&, const QString&)> done)
{
    if (sample()) return done(false, 0, {}, {}, QStringLiteral("This is a sample: no server is asked."));
    run(server, ask, command, writes, [done](const Answer& a) { done(a.ran, a.code, a.out, a.err, a.error); });
}

CommandHost::There CommandHost::there(const Command& c) const
{
    const State* s = c.plan ? state(c.plan->server) : nullptr;
    if (!s || !s->looked || !s->look.ok) return There::Unknown;
    for (const cron::Entry& e : cron::entries(s->look.table)) {
        if (e.id != c.id || e.call.isEmpty()) continue;
        if (!c.plan->on) return There::StillThere;
        return e.call == cron::callFor(c.id, c.plan->when) ? There::Fine : There::Changed;
    }
    return c.plan->on ? There::Gone : There::Fine;
}

void CommandHost::setSample(const QString& server, const State& s, const Known& k)
{
    m_samples.insert(server, k);
    m_lines[server].state = s;
    emit changed(server);
}
