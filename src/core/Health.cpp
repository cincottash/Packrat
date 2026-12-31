#include "Health.h"

#include "Format.h"

#include <QJsonArray>
#include <QJsonValue>
#include <QLocale>
#include <QRegularExpression>

#include <algorithm>
#include <utility>

namespace core::health {

namespace {

QLocale english() { return QLocale(QLocale::English, QLocale::UnitedStates); }
QString some(qint64 n, const char* one, const char* many) { return QStringLiteral("%1 %2").arg(english().toString(n), QLatin1String(n == 1 ? one : many)); }
QString quoted(const QString& name) { return QStringLiteral("“%1”").arg(name); }

QString keyOf(Kind k, QString server, const QString& thing)
{
    server.replace(QLatin1Char('|'), QLatin1Char('/'));
    return info(k).id + QLatin1Char('|') + server + QLatin1Char('|') + thing;
}

// "2026-12-30T08:14:02.123456789Z"; "0001-01-01T00:00:00Z": never.
QDateTime stamp(const QString& s)
{
    static const QRegularExpression iso(QStringLiteral("^(\\d{4}-\\d\\d-\\d\\dT\\d\\d:\\d\\d:\\d\\d)(?:\\.\\d+)?(Z|[+-]\\d\\d:?\\d\\d)?$"));
    const auto m = iso.match(s.trimmed());
    if (!m.hasMatch() || s.startsWith(QLatin1String("0001"))) return {};
    const QString zone = m.captured(2);
    return QDateTime::fromString(m.captured(1) + (zone.isEmpty() ? QStringLiteral("Z") : zone), Qt::ISODate);
}

QDateTime timeOf(const QJsonValue& v)
{
    const double t = v.toDouble();
    return t > 0 && t < 1e11 ? QDateTime::fromSecsSinceEpoch(qint64(t)) : QDateTime();
}

Finding make(Kind k, const QString& server, const QString& thing, const QString& title, const QString& past, const QString& text)
{
    Finding f;
    f.key = keyOf(k, server, thing);
    f.kind = k;
    f.server = server;
    f.thing = thing;
    f.title = title;
    f.past = past;
    f.text = text;
    return f;
}

QJsonObject toJson(const Finding& f)
{
    QJsonObject o{{QStringLiteral("key"), f.key}, {QStringLiteral("rule"), info(f.kind).id}, {QStringLiteral("server"), f.server}, {QStringLiteral("thing"), f.thing},
                  {QStringLiteral("title"), f.title}, {QStringLiteral("past"), f.past}, {QStringLiteral("text"), f.text}, {QStringLiteral("weight"), f.weight}};
    if (f.since.isValid()) o.insert(QStringLiteral("since"), f.since.toSecsSinceEpoch());
    if (f.err) o.insert(QStringLiteral("red"), true);
    if (f.bad) o.insert(QStringLiteral("bad"), true);
    if (f.urgent) o.insert(QStringLiteral("urgent"), true);
    return o;
}

bool kindOf(const QString& id, Kind& k)
{
    for (const RuleInfo& r : rules())
        if (r.id == id) {
            k = r.kind;
            return true;
        }
    return false;
}

int delayOf(Kind k, const Rules& r)                // seconds; the rest are about an amount, and count at once
{
    switch (k) {
    case Kind::Container:
    case Kind::Service:
    case Kind::Server:
    case Kind::Jellyfin: return r.of(k).value * 60;
    default: return 0;
    }
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// The rules

const QList<RuleInfo>& rules()
{
    static const QList<RuleInfo> all = [] {
        const auto steps = [](std::initializer_list<std::pair<int, const char*>> l) {
            QList<Step> s;
            for (const auto& [v, t] : l) s << Step{v, QString::fromUtf8(t)};
            return s;
        };
        const auto text = [](const char* t) { return QString::fromUtf8(t); };
        const QList<Step> silent = steps({{2, "After 2 Minutes"}, {5, "After 5 Minutes"}, {10, "After 10 Minutes"}, {30, "After 30 Minutes"}, {60, "After an Hour"}});
        return QList<RuleInfo>{
            {Kind::DriveFull, text("full"), text("Drive Almost Full"), steps({{80, "Over 80%"}, {85, "Over 85%"}, {90, "Over 90%"}, {95, "Over 95%"}, {98, "Over 98%"}}), 90, true, true},
            {Kind::DriveFails, text("fails"), text("Drive About to Fail"), steps({{0, "At the First Sign"}, {1, "When It Is Failing"}}), 0, true, true},
            {Kind::Container, text("container"), text("Container Stopped"),
             steps({{0, "At Once"}, {2, "After 2 Minutes"}, {5, "After 5 Minutes"}, {15, "After 15 Minutes"}, {60, "After an Hour"}}), 2, true, true},
            {Kind::Service, text("service"), text("Service Failed"), steps({{0, "At Once"}, {2, "After 2 Minutes"}, {5, "After 5 Minutes"}, {15, "After 15 Minutes"}}), 0, true, true},
            {Kind::Server, text("server"), text("Server Doesn't Answer"), silent, 5, true, true},
            {Kind::Jellyfin, text("jellyfin"), text("Jellyfin Doesn't Answer"), silent, 5, true, true},
            {Kind::Heat, text("heat"), text("Too Hot"),
             steps({{70, "Over 70 °C"}, {75, "Over 75 °C"}, {80, "Over 80 °C"}, {85, "Over 85 °C"}, {90, "Over 90 °C"}, {95, "Over 95 °C"}}), 80, true, false},
            {Kind::Updates, text("updates"), text("Security Updates"),
             steps({{0, "At Once"}, {3, "Over 3 Days"}, {7, "Over a Week"}, {14, "Over 2 Weeks"}, {30, "Over a Month"}}), 7, true, false},
            {Kind::SignIns, text("signins"), text("Sign-In That Failed"),
             steps({{3, "Over 3 in an Hour"}, {10, "Over 10 in an Hour"}, {30, "Over 30 in an Hour"}, {50, "Over 50 in an Hour"}}), 10, false, false},
            {Kind::Backup, text("backup"), text("Backup Too Old"), steps({{3, "Over 3 Days"}, {7, "Over a Week"}, {10, "Over 10 Days"}, {14, "Over 2 Weeks"}, {30, "Over a Month"}}), 10, true, false},
        };
    }();
    return all;
}

const RuleInfo& info(Kind k)
{
    for (const RuleInfo& r : rules())
        if (r.kind == k) return r;
    return rules().first();
}

Rules::Rules()
{
    for (const RuleInfo& r : rules()) m_rules[int(r.kind)] = {r.on, r.value, r.notify};
}

Rules Rules::from(const QStringList& saved)
{
    Rules r;
    for (const QString& s : saved) {
        const QStringList p = s.section(QLatin1Char('='), 1).split(QLatin1Char(','));
        Kind k{};
        if (p.size() != 3 || !kindOf(s.section(QLatin1Char('='), 0, 0).trimmed(), k)) continue;
        const RuleInfo& i = info(k);
        Rule one = r.of(k);
        one.on = p.at(0).trimmed() == QLatin1String("on");
        bool good = false;
        const int value = p.at(1).trimmed().toInt(&good);
        if (good && std::any_of(i.steps.cbegin(), i.steps.cend(), [value](const Step& st) { return st.value == value; })) one.value = value;
        one.notify = p.at(2).trimmed() == QLatin1String("notify");
        r.set(k, one);
    }
    return r;
}

QStringList Rules::saved() const
{
    QStringList l;
    const Rules first;
    for (const RuleInfo& i : rules()) {
        const Rule& r = of(i.kind);
        if (r == first.of(i.kind)) continue;
        l << QStringLiteral("%1=%2,%3,%4").arg(i.id, r.on ? QStringLiteral("on") : QStringLiteral("off"), QString::number(r.value), r.notify ? QStringLiteral("notify") : QStringLiteral("window"));
    }
    return l;
}

// ---------------------------------------------------------------------------------------------------------------
// One look

bool Stopped::failed() const
{
    // 137 and 143: it was told to stop (as docker::Container::failed() has it).
    return state == QLatin1String("dead") || state == QLatin1String("restarting") || outOfMemory || !error.isEmpty() || (code != 0 && code != 137 && code != 143);
}

QString lookCommand(bool signIns)
{
    QString c = facts::watchCommand() + QStringLiteral(
        "echo '@@now'; date -u +%Y-%m-%dT%H:%M:%SZ; t=; command -v timeout >/dev/null 2>&1 && t='timeout 8'; "   // (the part before used that name)
        "echo '@@stopped'; command -v docker >/dev/null 2>&1 && { i=$($t docker ps -aq -f status=exited -f status=dead -f status=restarting 2>/dev/null | head -n 100); [ -n \"$i\" ] && "
        "$t docker inspect --format '{{.Name}}{{\"\\t\"}}{{.State.Status}}{{\"\\t\"}}{{.State.StartedAt}}{{\"\\t\"}}{{.State.FinishedAt}}{{\"\\t\"}}{{.State.ExitCode}}{{\"\\t\"}}{{.State.OOMKilled}}{{\"\\t\"}}{{.HostConfig.RestartPolicy.Name}}{{\"\\t\"}}{{.State.Error}}' $i 2>/dev/null; }; ");
    // May this user name read the server's log? (Asked in any case: the rule says so before it is ticked.)
    c += QStringLiteral(
        "echo '@@log'; command -v journalctl >/dev/null 2>&1 && case \"$(LC_ALL=C journalctl -n 1 --no-pager 2>&1 >/dev/null </dev/null)\" in *'not seeing'*|*nsufficient*|*ermission*) ;; *) echo yes;; esac; ");
    if (signIns)
        // Only a number and the address most of them come from: no names. One try can write several lines (an unknown name,
        // the wrong password, the end of the connection), so the kind of line with the most of them counts, for each address.
        c += QStringLiteral(
            "echo '@@signins'; command -v journalctl >/dev/null 2>&1 && LC_ALL=C $t journalctl -q --no-pager -o cat --since '1 hour ago' _COMM=sshd _COMM=sshd-session 2>/dev/null | tail -n 20000 | awk '"
            "{a=\"\"; for (i=1; i<NF; i++) if ($(i+1) == \"port\") a=$i; if (a == \"\") next; k=0; "
            "if ($0 ~ /^Failed (password|keyboard)/) k=1; else if ($0 ~ /^Invalid user/) k=2; else if ($0 ~ /^(Connection (closed|reset) by|Disconnected from) (authenticating|invalid) user/) k=3; "
            "if (!k) next; n[a, k]++; s[a]=1} "
            "END {t=0; b=0; w=\"\"; for (a in s) {m=0; for (k=1; k<4; k++) if (n[a, k]+0 > m) m=n[a, k]; t+=m; if (m > b) {b=m; w=a}} print \"n:\" t; print \"from:\" w}'; ");
    return c + QStringLiteral("echo '@@end'");
}

Look parseLook(const QString& output)
{
    const QHash<QString, QStringList> s = facts::sections(output);
    Look l;
    l.facts = facts::parseFacts(output);
    // Cut off in the middle, it isn't a look: what is missing would seem to be over.
    l.ok = l.facts.ok && s.contains(QStringLiteral("end"));
    l.temperatures = facts::parseSample(output).temperatures;
    l.there = stamp(s.value(QStringLiteral("now")).value(0));
    for (const QString& line : s.value(QStringLiteral("stopped"))) {
        const QStringList p = line.split(QLatin1Char('\t'));
        if (p.size() < 7) continue;
        Stopped c;
        c.name = p.at(0).startsWith(QLatin1Char('/')) ? p.at(0).mid(1) : p.at(0);
        c.state = p.at(1);
        c.started = stamp(p.at(2));
        c.finished = stamp(p.at(3));
        c.code = p.at(4).toInt();
        c.outOfMemory = p.at(5) == QLatin1String("true");
        c.restart = p.at(6);
        c.error = p.mid(7).join(QLatin1Char(' ')).trimmed();
        if (!c.name.isEmpty()) l.stopped << c;
    }
    l.logDenied = s.value(QStringLiteral("log")).value(0).trimmed() != QLatin1String("yes");
    l.signInsAsked = s.contains(QStringLiteral("signins"));
    for (const QString& line : s.value(QStringLiteral("signins"))) {
        if (line.startsWith(QLatin1String("n:"))) l.signIns = line.mid(2).toInt();
        else if (line.startsWith(QLatin1String("from:"))) l.signInsFrom = line.mid(5).trimmed().left(60);
    }
    return l;
}

int watched(const Look& l)
{
    if (!l.ok) return 1;
    return 2 + (l.temperatures.isEmpty() ? 0 : 1) + (l.facts.securityUpdates >= 0 ? 1 : 0) + int(l.facts.drives.size() + l.facts.containers.size());
}

// ---------------------------------------------------------------------------------------------------------------
// What is wrong

void Memory::note(const Look& l, const QDateTime& now)
{
    if (!l.ok) return;
    if (l.facts.docker) {
        QSet<QString> there;
        for (const facts::Container& c : l.facts.containers) {
            there << c.name;
            if (c.state != QLatin1String("running")) continue;
            running << c.name;
            // It was started again: the next stop is news. (Right after the click it may still be on its way down.)
            if (const QDateTime at = meant.value(c.name); at.isValid() && at.secsTo(now) > 300) meant.remove(c.name);
        }
        running.intersect(there);
        meant.removeIf([&there](const auto& it) { return !there.contains(it.key()); });
    }
    if (l.facts.securityUpdates > 0 && !updatesSince.isValid()) updatesSince = now;
    if (l.facts.securityUpdates == 0) updatesSince = {};
}

QJsonObject Memory::toJson() const
{
    QStringList r(running.cbegin(), running.cend());
    r.sort();
    QJsonObject o, m;
    for (auto it = meant.cbegin(); it != meant.cend(); ++it) m.insert(it.key(), it.value().toSecsSinceEpoch());
    if (!r.isEmpty()) o.insert(QStringLiteral("ran"), QJsonArray::fromStringList(r));
    if (!m.isEmpty()) o.insert(QStringLiteral("stoppedHere"), m);
    if (updatesSince.isValid()) o.insert(QStringLiteral("updatesSince"), updatesSince.toSecsSinceEpoch());
    return o;
}

Memory Memory::fromJson(const QJsonObject& o)
{
    Memory m;
    for (const QJsonValue& v : o.value(QLatin1String("ran")).toArray()) m.running << v.toString();
    const QJsonObject meant = o.value(QLatin1String("stoppedHere")).toObject();
    for (auto it = meant.begin(); it != meant.end(); ++it)
        if (const QDateTime t = timeOf(it.value()); t.isValid()) m.meant.insert(it.key(), t);
    m.updatesSince = timeOf(o.value(QLatin1String("updatesSince")));
    return m;
}

QList<Finding> findings(const QString& server, const Look& l, const Memory& m, const Rules& r, const QSet<QString>& open, const QDateTime& now)
{
    QList<Finding> all;
    if (!l.ok) return all;

    if (const Rule& rule = r.of(Kind::DriveFull); rule.on)
        for (const facts::Drive& d : l.facts.drives) {
            const double used = d.used() * 100;
            const bool isOpen = open.contains(keyOf(Kind::DriveFull, server, d.mount));
            if (used < (isOpen ? rule.value - 2 : rule.value)) continue;
            const QString name = smart::driveName(d.mount);
            const bool full = used >= 98;
            // Rounded down: "100% full" is only said of one that is.
            Finding f = make(Kind::DriveFull, server, d.mount, QStringLiteral("%1 is %2% full").arg(name).arg(int(used)), QStringLiteral("%1 over %2%").arg(name).arg(rule.value),
                             full ? QStringLiteral("Only %1 of %2 are free. Programs can stop working when nothing is left.").arg(fmt::size(d.free), fmt::size(d.total))
                                  : QStringLiteral("%1 of %2 are free.").arg(fmt::size(d.free), fmt::size(d.total)));
            f.err = f.bad = full;
            f.weight = full ? 1 : 0;
            all << f;
        }

    if (const Rule& rule = r.of(Kind::Container); rule.on && l.facts.docker) {
        // The server's clock can be wrong: only how long ago it was counts.
        const qint64 skew = l.there.isValid() ? l.there.secsTo(now) : 0;
        const auto here = [skew](const QDateTime& t) { return t.isValid() && qAbs(skew) > 90 ? t.addSecs(skew) : t; };
        for (const Stopped& c : l.stopped) {
            const QDateTime finished = here(c.finished);
            // Counted: one that ran while Packrat was watching, or that failed by itself lately. Not one that has been off
            // for long, and not one that was stopped with the button here.
            const bool lately = finished.isValid() && finished.secsTo(now) < 7 * 86400;
            if (m.meant.contains(c.name) || !(m.running.contains(c.name) || (c.failed() && lately))) continue;
            if (c.state == QLatin1String("restarting")) {
                Finding f = make(Kind::Container, server, c.name, QStringLiteral("Container %1 keeps restarting").arg(quoted(c.name)), QStringLiteral("Container %1 kept restarting").arg(quoted(c.name)),
                                 c.code != 0 ? QStringLiteral("It ends with error %1 each time. Its log says why.").arg(c.code) : QStringLiteral("It ends again each time. Its log says why."));
                f.err = true;
                all << f;
                continue;
            }
            QString text = QStringLiteral("{when}");
            if (c.outOfMemory) text += QStringLiteral(", it needed more memory than it may use");
            else if (!c.error.isEmpty()) text += QStringLiteral(", it couldn't start: ") + c.error.left(160);
            else {
                if (c.failed()) text += QStringLiteral(" with error %1").arg(c.code);
                if (const qint64 ran = c.started.isValid() && c.finished.isValid() ? c.started.secsTo(c.finished) : -1; ran >= 60) text += QStringLiteral(", it ran for %1 before").arg(spanText(ran));
            }
            text += QLatin1Char('.');
            Finding f = make(Kind::Container, server, c.name, QStringLiteral("Container %1 stopped").arg(quoted(c.name)), QStringLiteral("Container %1 stopped").arg(quoted(c.name)), text);
            f.since = finished;
            f.err = true;
            all << f;
        }
    }

    if (r.of(Kind::Service).on)
        for (const QString& s : l.facts.failedServices) {
            Finding f = make(Kind::Service, server, s, QStringLiteral("Service %1 failed").arg(quoted(s)), QStringLiteral("Service %1 failed").arg(quoted(s)), QStringLiteral("It doesn't run now. Its log says why."));
            f.since = l.facts.failedSince.value(s);
            if (f.since.isValid()) f.text = QStringLiteral("{when}. Its log says why.");
            f.err = true;
            all << f;
        }

    if (const Rule& rule = r.of(Kind::Heat); rule.on)
        for (const facts::Temperature& t : l.temperatures) {
            const bool isOpen = open.contains(keyOf(Kind::Heat, server, t.name));
            if (t.celsius < (isOpen ? rule.value - 5 : rule.value)) continue;
            all << make(Kind::Heat, server, t.name, QStringLiteral("%1 at %2 °C").arg(t.name).arg(qRound(t.celsius)), QStringLiteral("%1 over %2 °C").arg(t.name).arg(rule.value),
                        QStringLiteral("Check that the fans turn and that no dust keeps the air out."));
        }

    if (const Rule& rule = r.of(Kind::Updates); rule.on && l.facts.securityUpdates > 0 && m.updatesSince.isValid() && m.updatesSince.secsTo(now) >= qint64(rule.value) * 86400) {
        const QString what = some(l.facts.securityUpdates, "security update is waiting", "security updates are waiting");
        Finding f = make(Kind::Updates, server, QString(), what, l.facts.securityUpdates == 1 ? QStringLiteral("A security update was waiting") : QStringLiteral("Security updates were waiting"),
                         rule.value == 0 ? QStringLiteral("They close holes that others could use.") : QStringLiteral("For %1 now. They close holes that others could use.").arg(spanText(m.updatesSince.secsTo(now))));
        f.since = m.updatesSince;
        all << f;
    }

    if (const Rule& rule = r.of(Kind::SignIns); rule.on && l.signInsAsked && !l.logDenied && l.signIns > rule.value) {
        Finding f = make(Kind::SignIns, server, QString(), QStringLiteral("%1 sign-ins failed in the last hour").arg(english().toString(l.signIns)),
                         QStringLiteral("Over %1 failed sign-ins in an hour").arg(rule.value),
                         (l.signInsFrom.isEmpty() ? QString() : QStringLiteral("Most of them from %1. ").arg(l.signInsFrom)) + QStringLiteral("Somebody may be trying passwords: a key keeps them out."));
        all << f;
    }
    return all;
}

QList<Finding> driveFindings(const QString& server, const QList<smart::Disk>& now, const QList<smart::Disk>& before, const Rules& r, const QSet<QString>& open)
{
    QList<Finding> all;
    const Rule& rule = r.of(Kind::DriveFails);
    if (!rule.on) return all;
    for (const smart::Disk& d : now) {
        const smart::Disk* old = nullptr;
        for (const smart::Disk& b : before)
            if (b.id() == d.id() && b.known()) old = &b;
        const smart::Verdict v = smart::judge(d, old);
        if (v.level != smart::Level::Failing && !(v.level == smart::Level::Look && rule.value == 0)) continue;
        Finding f = make(Kind::DriveFails, server, d.id(), d.name + QLatin1Char(' ') + v.says, d.name + QLatin1Char(' ') + v.says, v.text);
        f.err = f.bad = v.level == smart::Level::Failing;
        f.urgent = v.urgent;
        f.weight = v.level == smart::Level::Failing ? 1000000000000LL : qMax(0LL, d.bad) + qMax(0LL, qMax(d.pending, d.unreadable)) + qMax(0LL, d.nvme ? d.mediaErrors : d.reported);
        all << f;
    }
    Q_UNUSED(open)
    return all;
}

Finding noAnswer(const QString& server)
{
    Finding f = make(Kind::Server, server, QString(), QStringLiteral("%1 doesn't answer").arg(server), QStringLiteral("%1 didn't answer").arg(server),
                     QStringLiteral("Is it switched on, and is its network cable in?"));
    f.err = f.bad = true;
    return f;
}

Finding noJellyfin(const QString& server)
{
    Finding f = make(Kind::Jellyfin, server, QString(), QStringLiteral("Jellyfin doesn't answer"), QStringLiteral("Jellyfin didn't answer"),
                     QStringLiteral("The server is on, but Jellyfin can't be reached at its address."));
    f.err = true;
    return f;
}

QList<Finding> backupFindings(const QString& server, const QDateTime& last, const Rules& r, const QDateTime& now)
{
    const Rule& rule = r.of(Kind::Backup);
    if (!rule.on || !last.isValid() || last.secsTo(now) < qint64(rule.value) * 86400) return {};
    Finding f = make(Kind::Backup, server, QString(), QStringLiteral("The last backup is %1 old").arg(spanText(last.secsTo(now))), QStringLiteral("Backup over %1 days old").arg(rule.value),
                     QStringLiteral("Of %1. Start one, or look at why the last one didn't run.").arg(server));
    f.since = last.addSecs(qint64(rule.value) * 86400);
    return {f};
}

// ---------------------------------------------------------------------------------------------------------------
// The book

Entry* Book::entry(qint64 number)
{
    for (Entry& e : m_history)
        if (e.number == number) return &e;
    return nullptr;
}

void Book::close(Alert& a, End how, const QDateTime& at)
{
    if (Entry* e = entry(a.entry)) {
        e->end = how;
        e->ended = at;
    }
    if (how == End::Over) m_recent.insert(a.f.key, {a.entry, a.times});
}

void Book::trim()
{
    // The oldest go first, but never one that is still open.
    for (qsizetype i = m_history.size() - 1; i >= 0 && m_history.size() > kMostKept; --i)
        if (m_history.at(i).end != End::Open) m_history.removeAt(i);
}

QList<Book::Event> Book::look(const QString& source, const QList<Finding>& found, const Rules& rules, const QDateTime& now, End how)
{
    QList<Event> news;
    // (The drives are only asked once a day: that is no break.)
    const bool afterBreak = m_last.contains(source) && m_last.value(source).secsTo(now) > kBreak && !source.startsWith(QLatin1String("drives|")) && !source.startsWith(QLatin1String("backup|"));
    m_last.insert(source, now);
    m_recent.removeIf([this, &now](const auto& it) {
        const Entry* e = entry(it.value().first);
        return !e || e->ended.secsTo(now) > kAgain;
    });

    QSet<QString> there;
    for (const Finding& f : found) {
        there << f.key;
        if (auto it = m_open.find(f.key); it != m_open.end()) {
            Alert& a = it.value();
            if (a.gone.isValid()) {                               // it was away for a moment, once more
                a.gone = {};
                ++a.times;
            }
            const bool worse = f.weight > a.f.weight;
            const qint64 most = qMax(a.f.weight, f.weight);
            a.f = f;
            a.f.weight = most;
            if (Entry* e = entry(a.entry)) {
                e->title = f.past;
                e->text = f.text;
                e->err = f.err;
            }
            if (worse) {
                a.hidden = false;
                news << Event{Event::Worse, f};
            }
            continue;
        }
        Pending& p = m_pending[f.key];
        if (!p.first.isValid()) p.first = now;
        ++p.looks;
        p.f = f;
        p.source = source;
        const QDateTime began = f.since.isValid() && f.since < p.first ? f.since : p.first;
        // (The looks don't come to the second: 1:58 is 2 minutes.) A hot moment isn't too hot yet: it takes a second look.
        if (began.secsTo(now) < delayOf(f.kind, rules) - 10 || (f.kind == Kind::Heat && p.looks < 2)) continue;
        m_pending.remove(f.key);
        Alert a;
        a.f = f;
        a.began = began;
        a.source = source;
        const auto again = m_recent.constFind(f.key);
        if (Entry* e = again == m_recent.cend() ? nullptr : entry(again->first)) {      // the same one: no new line, no new word
            a.entry = e->number;
            a.times = again->second + 1;
            a.began = e->began;
            e->end = End::Open;
            e->ended = {};
            e->text = f.text;
            m_recent.remove(f.key);
        } else {
            Entry n;
            n.number = a.entry = ++m_number;
            n.key = f.key;
            n.kind = f.kind;
            n.server = f.server;
            n.title = f.past;
            n.text = f.text;
            n.began = began;
            n.err = f.err;
            // By its time: a container can have stopped before something that was found earlier.
            const auto at = std::find_if(m_history.begin(), m_history.end(), [&began](const Entry& e) { return e.began <= began; });
            m_history.insert(at, n);
            news << Event{Event::Opened, f};
        }
        m_open.insert(f.key, a);
        trim();
    }

    m_pending.removeIf([&](const auto& it) { return it.value().source == source && !there.contains(it.key()); });
    QStringList over;
    for (auto it = m_open.begin(); it != m_open.end(); ++it) {
        Alert& a = it.value();
        if (a.source != source || there.contains(it.key())) continue;
        if (how == End::Over && !afterBreak && a.times >= kOften) {
            if (!a.gone.isValid()) a.gone = now;
            if (a.gone.secsTo(now) < kAgain) continue;
            close(a, End::Over, a.gone);
        } else {
            close(a, how == End::Over && afterBreak ? End::Away : how, now);
        }
        over << it.key();
    }
    for (const QString& k : std::as_const(over)) m_open.remove(k);
    return news;
}

void Book::slept() { m_pending.clear(); }

void Book::drop(const QString& source, End how, const QDateTime& now)
{
    m_pending.removeIf([&](const auto& it) { return it.value().source == source; });
    m_open.removeIf([&](const auto& it) {
        if (it.value().source != source) return false;
        close(it.value(), how, now);
        return true;
    });
    m_last.remove(source);
}

void Book::rename(const QString& from, const QString& to)
{
    const auto part = [](QString s) { return s.replace(QLatin1Char('|'), QLatin1Char('/')); };
    const QString a = part(from), b = part(to);
    // "full|Media Server|/srv/media", "look|Media Server"
    const auto other = [&](const QString& key) {
        if (key.section(QLatin1Char('|'), 1, 1) != a) return key;
        const QString rest = key.section(QLatin1Char('|'), 2);
        return key.section(QLatin1Char('|'), 0, 0) + QLatin1Char('|') + b + (key.count(QLatin1Char('|')) > 1 ? QLatin1Char('|') + rest : QString());
    };
    QHash<QString, Alert> open;
    for (Alert v : std::as_const(m_open)) {
        v.f.key = other(v.f.key);
        v.source = other(v.source);
        if (v.f.server == from) v.f.server = to;
        if (v.f.kind == Kind::Server && v.f.server == to) {
            v.f.title = noAnswer(to).title;
            v.f.past = noAnswer(to).past;
        }
        open.insert(v.f.key, v);
    }
    m_open = open;
    m_pending.clear();
    m_recent.clear();
    QHash<QString, QDateTime> last;
    for (auto it = m_last.cbegin(); it != m_last.cend(); ++it) last.insert(other(it.key()), it.value());
    m_last = last;
    for (Entry& e : m_history) {
        e.key = other(e.key);
        if (e.server == from) e.server = to;
    }
}

bool Book::hide(const QString& key, bool on)
{
    const auto it = m_open.find(key);
    if (it == m_open.end() || it->hidden == on) return false;
    it->hidden = on;
    return true;
}

int Book::hidden() const { return int(std::count_if(m_open.cbegin(), m_open.cend(), [](const Alert& a) { return a.hidden; })); }

QList<Alert> Book::open() const
{
    QList<Alert> l;
    for (const Alert& a : m_open)
        if (!a.hidden) l << a;
    std::sort(l.begin(), l.end(), [](const Alert& a, const Alert& b) {
        if (a.f.bad != b.f.bad) return a.f.bad;
        return a.began != b.began ? a.began > b.began : a.f.key < b.f.key;
    });
    return l;
}

const Alert* Book::find(const QString& key) const
{
    const auto it = m_open.constFind(key);
    return it == m_open.cend() ? nullptr : &it.value();
}

QSet<QString> Book::keys() const { return QSet<QString>(m_open.keyBegin(), m_open.keyEnd()); }

QList<Finding> Book::waiting(const QString& source) const
{
    QList<Finding> l;
    for (const Pending& p : m_pending)
        if (p.source == source) l << p.f;
    return l;
}

bool Book::remove(qint64 number)
{
    const Entry* e = entry(number);
    if (!e || e->end == End::Open) return false;
    m_history.removeIf([number](const Entry& x) { return x.number == number; });
    return true;
}

bool Book::clear() { return m_history.removeIf([](const Entry& e) { return e.end != End::Open; }) > 0; }

void Book::add(Entry e)
{
    e.number = ++m_number;
    const auto at = std::find_if(m_history.begin(), m_history.end(), [&e](const Entry& o) { return o.began <= e.began; });
    m_history.insert(at, e);
}

void Book::addOpen(const Finding& f, const QDateTime& began, const QString& source)
{
    Entry e;
    e.key = f.key;
    e.kind = f.kind;
    e.server = f.server;
    e.title = f.past;
    e.text = f.text;
    e.began = began;
    e.err = f.err;
    add(e);
    Alert a;
    a.f = f;
    a.began = began;
    a.source = source;
    a.entry = m_number;
    m_open.insert(f.key, a);
}

QJsonObject Book::toJson() const
{
    QJsonArray history, open;
    for (const Entry& e : m_history) {
        QJsonObject o{{QStringLiteral("number"), e.number}, {QStringLiteral("key"), e.key}, {QStringLiteral("rule"), info(e.kind).id}, {QStringLiteral("server"), e.server},
                      {QStringLiteral("title"), e.title}, {QStringLiteral("text"), e.text}, {QStringLiteral("began"), e.began.toSecsSinceEpoch()}, {QStringLiteral("end"), int(e.end)}};
        if (e.ended.isValid()) o.insert(QStringLiteral("ended"), e.ended.toSecsSinceEpoch());
        if (e.err) o.insert(QStringLiteral("red"), true);
        history << o;
    }
    for (const Alert& a : m_open) {
        QJsonObject o = health::toJson(a.f);
        o.insert(QStringLiteral("began"), a.began.toSecsSinceEpoch());
        o.insert(QStringLiteral("source"), a.source);
        o.insert(QStringLiteral("entry"), a.entry);
        o.insert(QStringLiteral("times"), a.times);
        if (a.hidden) o.insert(QStringLiteral("hidden"), true);
        open << o;
    }
    QJsonObject last;
    for (auto it = m_last.cbegin(); it != m_last.cend(); ++it) last.insert(it.key(), it.value().toSecsSinceEpoch());
    return {{QStringLiteral("history"), history}, {QStringLiteral("open"), open}, {QStringLiteral("looked"), last}};
}

void Book::fromJson(const QJsonObject& o)
{
    *this = Book();
    for (const QJsonValue& v : o.value(QLatin1String("history")).toArray()) {
        const QJsonObject h = v.toObject();
        Entry e;
        e.number = qint64(h.value(QLatin1String("number")).toDouble());
        e.key = h.value(QLatin1String("key")).toString();
        e.server = h.value(QLatin1String("server")).toString();
        e.title = h.value(QLatin1String("title")).toString().left(300);
        e.text = h.value(QLatin1String("text")).toString().left(600);
        e.began = timeOf(h.value(QLatin1String("began")));
        e.ended = timeOf(h.value(QLatin1String("ended")));
        e.end = End(qBound(0, h.value(QLatin1String("end")).toInt(), int(End::Unwatched)));
        e.err = h.value(QLatin1String("red")).toBool();
        if (!kindOf(h.value(QLatin1String("rule")).toString(), e.kind) || e.number <= 0 || e.title.isEmpty() || !e.began.isValid() || entry(e.number)) continue;
        m_number = qMax(m_number, e.number);
        m_history << e;
    }
    std::stable_sort(m_history.begin(), m_history.end(), [](const Entry& a, const Entry& b) { return a.began > b.began; });
    for (const QJsonValue& v : o.value(QLatin1String("open")).toArray()) {
        const QJsonObject h = v.toObject();
        Alert a;
        a.f.key = h.value(QLatin1String("key")).toString();
        a.f.server = h.value(QLatin1String("server")).toString();
        a.f.thing = h.value(QLatin1String("thing")).toString();
        a.f.title = h.value(QLatin1String("title")).toString().left(300);
        a.f.past = h.value(QLatin1String("past")).toString().left(300);
        a.f.text = h.value(QLatin1String("text")).toString().left(600);
        a.f.weight = qint64(h.value(QLatin1String("weight")).toDouble());
        a.f.since = timeOf(h.value(QLatin1String("since")));
        a.f.err = h.value(QLatin1String("red")).toBool();
        a.f.bad = h.value(QLatin1String("bad")).toBool();
        a.f.urgent = h.value(QLatin1String("urgent")).toBool();
        a.began = timeOf(h.value(QLatin1String("began")));
        a.source = h.value(QLatin1String("source")).toString();
        a.entry = qint64(h.value(QLatin1String("entry")).toDouble());
        a.times = qBound(1, h.value(QLatin1String("times")).toInt(1), 1000);
        a.hidden = h.value(QLatin1String("hidden")).toBool();
        const Entry* e = entry(a.entry);
        if (!kindOf(h.value(QLatin1String("rule")).toString(), a.f.kind) || a.f.key.isEmpty() || a.source.isEmpty() || !a.began.isValid() || !e || e->end != End::Open) continue;
        m_open.insert(a.f.key, a);
    }
    // A line that says it's open, without an alert that could end it (a file somebody changed): it is over.
    for (Entry& e : m_history)
        if (e.end == End::Open && std::none_of(m_open.cbegin(), m_open.cend(), [&e](const Alert& a) { return a.entry == e.number; })) {
            e.end = End::Away;
            e.ended = e.began;
        }
    const QJsonObject last = o.value(QLatin1String("looked")).toObject();
    for (auto it = last.begin(); it != last.end(); ++it)
        if (const QDateTime t = timeOf(it.value()); t.isValid()) m_last.insert(it.key(), t);
    trim();
}

// ---------------------------------------------------------------------------------------------------------------
// In words

namespace {

QString dayText(const QDate& day, const QDate& today)
{
    const QString format = QLocale::system().dateFormat(QLocale::ShortFormat);
    const bool dayFirst = format.indexOf(QLatin1Char('d')) < format.indexOf(QLatin1Char('M')) && !format.startsWith(QLatin1Char('y'));
    const qint64 ago = day.daysTo(today);
    const bool year = ago < 0 || ago > 300;
    return english().toString(day, dayFirst ? (year ? QStringLiteral("d MMMM yyyy") : QStringLiteral("d MMMM")) : (year ? QStringLiteral("MMMM d, yyyy") : QStringLiteral("MMMM d")));
}
QString clockText(const QDateTime& t) { return QLocale::system().toString(t.toLocalTime().time(), QLocale::ShortFormat); }

}  // namespace

QString whenText(const QDateTime& t, const QDateTime& now)
{
    if (!t.isValid()) return {};
    const QDate day = t.toLocalTime().date(), today = now.toLocalTime().date();
    if (day == today) return QStringLiteral("Today, ") + clockText(t);
    if (day.addDays(1) == today) return QStringLiteral("Yesterday, ") + clockText(t);
    return dayText(day, today);
}

QString atText(const QDateTime& t, const QDateTime& now)
{
    if (!t.isValid()) return {};
    const QDate day = t.toLocalTime().date(), today = now.toLocalTime().date();
    const QString d = day == today ? QStringLiteral("Today") : day.addDays(1) == today ? QStringLiteral("Yesterday") : dayText(day, today);
    return d + QStringLiteral(" at ") + clockText(t);
}

QString spanText(qint64 seconds)
{
    if (seconds < 60) return QStringLiteral("a moment");
    if (seconds < 3600) return QStringLiteral("%1 min").arg(seconds / 60);
    if (seconds < 86400) return some(seconds / 3600, "hour", "hours");
    return some(seconds / 86400, "day", "days");
}

QString agoText(const QDateTime& t, const QDateTime& now)
{
    const qint64 s = t.secsTo(now);
    if (s < 50) return QStringLiteral("just now");
    if (s < 3570) return some(qMax(1LL, (s + 30) / 60), "minute ago", "minutes ago");
    if (s < 86400) return some((s + 30) / 3600, "hour ago", "hours ago");
    return some(s / 86400, "day ago", "days ago");
}

QString endText(const Entry& e)
{
    switch (e.end) {
    case End::Open: return QStringLiteral("Not yet");
    case End::Away: return QStringLiteral("While away");
    case End::Rule: return QStringLiteral("Rule changed");
    case End::Unwatched: return QStringLiteral("Not watched");
    case End::Over: break;
    }
    return QStringLiteral("After ") + spanText(e.began.secsTo(e.ended));
}

QString wordsOf(const QString& text, const QDateTime& when, const QDateTime& now)
{
    QString t = text;
    return t.replace(QLatin1String("{when}"), atText(when, now));
}

QString textOf(const Alert& a, const QDateTime& now)
{
    const QString t = wordsOf(a.f.text, a.f.since.isValid() ? a.f.since : a.began, now);
    return a.times >= Book::kOften ? QStringLiteral("It comes and goes. ") + t : t;
}

}  // namespace core::health
