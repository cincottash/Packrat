#include "PhoneOverview.h"

#include "core/Format.h"
#include "core/ServerCare.h"

#include <QJsonArray>
#include <QJsonObject>

#include <algorithm>
#include <utility>

namespace hl = core::health;
namespace sm = core::smart;
namespace facts = core::facts;

namespace {

const QString kKept = QStringLiteral("overview");                    // in phone.json: each server's own part, by its name
constexpr int kEvery = 120;                                          // seconds between two looks, as on the PC
constexpr int kDay = 23 * 3600;                                      // the drives: once a day

QString iconOf(hl::Kind k)
{
    switch (k) {
    case hl::Kind::DriveFull:
    case hl::Kind::DriveFails: return QStringLiteral("drive");
    case hl::Kind::Container: return QStringLiteral("docker");
    case hl::Kind::Service: return QStringLiteral("activity");
    case hl::Kind::Server: return QStringLiteral("servers");
    case hl::Kind::Jellyfin: return QStringLiteral("jellyfin");
    case hl::Kind::Updates: return QStringLiteral("download");
    case hl::Kind::SignIns: return QStringLiteral("key");
    case hl::Kind::Heat:
    case hl::Kind::Backup: break;
    }
    return QStringLiteral("alert");
}

QVariantMap button(const char* key, const QString& text, bool changes = false)
{
    return {{QStringLiteral("key"), QString::fromLatin1(key)}, {QStringLiteral("text"), text}, {QStringLiteral("changes"), changes}};
}

QVariantList doesOf(const hl::Finding& f)
{
    switch (f.kind) {
    case hl::Kind::DriveFull: return {button("files", QStringLiteral("Show in Files"))};
    case hl::Kind::DriveFails: return {button("details", QStringLiteral("Show Details"))};
    case hl::Kind::Container: return {button("start", QStringLiteral("Start"), true), button("log", QStringLiteral("Show Log"))};
    case hl::Kind::Service: return {button("log", QStringLiteral("Show Log")), button("console", QStringLiteral("Start in the Console"), true)};
    case hl::Kind::Updates: return {button("console", QStringLiteral("Update in the Console"), true)};
    default: return {};
    }
}

// Under a title a single sentence stands without its full stop.
QString underTitle(QString text)
{
    if (text.endsWith(QLatin1Char('.')) && !text.contains(QLatin1String(". ")) && !text.contains(QLatin1String("? "))) text.chop(1);
    return text;
}

QJsonArray toJson(const QList<sm::Disk>& l)
{
    QJsonArray a;
    for (const sm::Disk& d : l) a << sm::toJson(d);
    return a;
}

QList<sm::Disk> disksOf(const QJsonValue& v)
{
    QList<sm::Disk> l;
    for (const QJsonValue& d : v.toArray()) l << sm::fromJson(d.toObject());
    return l;
}

}  // namespace

PhoneOverview::PhoneOverview(PhoneStore& store, PhoneServer& server, PhoneServices& services, PhoneDocker& docker, PhoneConsole& console,
                             std::function<void(const Question&, Answer)> ask, QObject* parent)
    : QObject(parent), m_store(store), m_server(server), m_services(services), m_docker(docker), m_console(console), m_ask(std::move(ask))
{
    recall();
    connect(&store, &PhoneStore::currentChanged, this, [this] {
        forget();
        recall();
    });
    connect(&store, &PhoneStore::serversChanged, this, &PhoneOverview::changed);
    connect(&store, &PhoneStore::serversChanged, this, [this] {       // what was known of a server that is gone goes with it
        QJsonObject all = m_store.object(kKept);
        const QStringList names = all.keys();
        for (const QString& n : names)
            if (!m_store.hasServer(n)) all.remove(n);
        if (all.size() != names.size()) m_store.set(kKept, all);
    });
    connect(&server, &PhoneServer::disconnected, this, [this] { m_meter.clear(); });
    // The user stops these: that is no trouble.
    const auto meant = [this](const QStringList& containers) {
        for (const QString& c : containers) m_memory.meant.insert(c, now());
        remember();
    };
    connect(&docker.host(), &DockerHost::stopping, this, meant);
    connect(&services, &PhoneServices::stopping, this, meant);
}

QString PhoneOverview::summary() const
{
    if (!m_look.ok || m_alerts.isEmpty()) return {};
    return core::fmt::countOf(m_alerts.size(), QStringLiteral("alert"), QStringLiteral("alerts"));
}

QString PhoneOverview::fine() const
{
    const int n = m_look.ok ? hl::watched(m_look) : 0;
    return n > 0 ? QStringLiteral("%1 looked at, all of them fine").arg(core::fmt::countOf(n, QStringLiteral("thing"), QStringLiteral("things"))) : QString();
}

void PhoneOverview::forget()
{
    ++m_round;
    m_look = {};
    m_memory = {};
    m_disks.clear();
    m_before.clear();
    m_disksAsked = m_last = m_lastSample = {};
    m_found.clear();
    m_open.clear();
    m_meter.clear();
    m_problem.clear();
    m_starting.clear();
    m_looking = m_sampling = m_askingDrives = false;
    if (m_sample) return;
    m_alerts.clear();
    m_drives.clear();
    m_load.clear();
    emit changed();
    emit alertsChanged();
    emit drivesChanged();
    emit loadChanged();
}

void PhoneOverview::recall()
{
    const QJsonObject o = m_store.object(kKept).value(m_store.current()).toObject();
    m_memory = hl::Memory::fromJson(o.value(QLatin1String("memory")).toObject());
    m_disks = disksOf(o.value(QLatin1String("drives")));
    m_before = disksOf(o.value(QLatin1String("drives_before")));
    m_disksAsked = QDateTime::fromSecsSinceEpoch(qint64(o.value(QLatin1String("drives_asked")).toDouble()));
}

void PhoneOverview::remember()
{
    if (m_store.current().isEmpty() || m_sample) return;
    QJsonObject all = m_store.object(kKept);
    const QJsonObject mine{{QStringLiteral("memory"), m_memory.toJson()}, {QStringLiteral("drives"), toJson(m_disks)}, {QStringLiteral("drives_before"), toJson(m_before)},
                           {QStringLiteral("drives_asked"), m_disksAsked.isValid() ? m_disksAsked.toSecsSinceEpoch() : 0}};
    if (all.value(m_store.current()).toObject() == mine) return;
    all.insert(m_store.current(), mine);
    m_store.set(kKept, all);
}

// ---------------------------------------------------------------------------------------------------------------
// Asking

void PhoneOverview::look()
{
    if (m_sample) return;
    fillDrives();                                                     // Home knows them already
    if (!m_server.isOn()) return;
    if (!m_lastSample.isValid() || m_lastSample.secsTo(now()) > 12) m_meter.clear();   // the pause isn't part of the load
    sampleNow();
    if (!m_last.isValid() || m_last.secsTo(now()) >= 20) ask();       // back from the log: it is as it was
}

void PhoneOverview::refresh()
{
    if (m_sample) return;
    sampleNow();
    ask();
}

void PhoneOverview::tick()
{
    if (m_sample || !m_server.isOn()) return;
    sampleNow();
    if (!m_last.isValid() || m_last.secsTo(now()) >= kEvery) ask();
}

void PhoneOverview::sampleNow()
{
    if (!m_server.isOn() || m_sampling) return;
    m_sampling = true;
    const bool first = !m_meter.last().ok;
    m_server.run<QByteArray>([](core::SshSession& s) {
        QByteArray out;
        QString e;
        s.look(facts::sampleCommand(false), &out, nullptr, nullptr, &e);
        return out;
    }, [this, first, round = m_round](QByteArray out) {
        if (round != m_round) return;
        m_sampling = false;
        const facts::Sample s = facts::parseSample(QString::fromUtf8(out));
        if (!s.ok) return;
        m_lastSample = now();
        m_meter.add(s);
        fillLoad();
        // How busy the processor is takes two of them.
        if (first) QTimer::singleShot(1200, this, [this, round] {
            if (round == m_round && !m_meter.ready()) sampleNow();
        });
    });
}

void PhoneOverview::ask()
{
    if (!m_server.isOn() || m_looking) return;
    m_looking = true;
    emit changed();
    m_server.run<QByteArray>([](core::SshSession& s) {
        QByteArray out;
        QString e;
        s.look(hl::lookCommand(false), &out, nullptr, nullptr, &e);
        return out;
    }, [this, round = m_round](QByteArray out) {
        if (round != m_round) return;
        m_looking = false;
        took(hl::parseLook(QString::fromUtf8(out)));
    });
}

void PhoneOverview::took(const hl::Look& l)
{
    m_last = now();
    if (l.ok) {
        m_look = l;
        m_memory.note(l, now());
        m_problem.clear();
        remember();
        fill();
    } else {
        m_problem = m_server.isOn() ? QStringLiteral("The server answered, but not with everything that was asked.") : QString();
    }
    emit changed();
    if (l.ok) askDrives();
}

void PhoneOverview::askDrives()
{
    const qint64 since = m_disksAsked.isValid() ? m_disksAsked.secsTo(now()) : kDay;
    if (m_askingDrives || !m_server.isOn() || (since >= 0 && since < kDay)) return;
    m_askingDrives = true;
    m_disksAsked = now();                                             // whatever comes of it: a refusal is a line in the server's log
    remember();
    m_server.run<QByteArray>([](core::SshSession& s) {
        QByteArray out;
        QString e;
        s.look(sm::command(), &out, nullptr, nullptr, &e);
        return out;
    }, [this, round = m_round](QByteArray out) {
        if (round != m_round) return;
        m_askingDrives = false;
        sm::Answer a = sm::parse(QString::fromUtf8(out), now());
        if (!a.ok) return;
        sm::keep(a.disks, m_disks);
        m_before = std::exchange(m_disks, a.disks);
        remember();
        fill();
        emit changed();
    });
}

// ---------------------------------------------------------------------------------------------------------------
// What is shown. Nothing changes under the finger unless it is something else now.

void PhoneOverview::fill()
{
    const QString server = this->server();
    const QDateTime t = now();
    m_found = hl::findings(server, m_look, m_memory, m_rules, m_open, t) + hl::driveFindings(server, m_disks, m_before, m_rules, m_open);
    std::stable_sort(m_found.begin(), m_found.end(), [](const hl::Finding& a, const hl::Finding& b) {
        if (a.bad != b.bad) return a.bad;
        if (a.err != b.err) return a.err;
        return a.since > b.since;
    });
    m_open.clear();
    QVariantList l;
    for (const hl::Finding& f : std::as_const(m_found)) {
        m_open << f.key;
        l << QVariantMap{{QStringLiteral("key"), f.key}, {QStringLiteral("icon"), iconOf(f.kind)}, {QStringLiteral("tone"), f.err ? QStringLiteral("err") : QStringLiteral("warn")},
                         {QStringLiteral("title"), f.title}, {QStringLiteral("text"), underTitle(hl::wordsOf(f.text, f.since.isValid() ? f.since : t, t))},
                         {QStringLiteral("does"), doesOf(f)}};
    }
    if (l != m_alerts) {
        m_alerts = l;
        emit alertsChanged();
    }
    fillDrives();
}

void PhoneOverview::fillDrives()
{
    QVariantList l;
    const auto add = [&l](const QString& name, const QString& path, const QString& free, int used, bool full) {
        l << QVariantMap{{QStringLiteral("name"), name}, {QStringLiteral("path"), path}, {QStringLiteral("free"), free}, {QStringLiteral("used"), used}, {QStringLiteral("full"), full}};
    };
    for (const facts::Drive& d : std::as_const(m_look.facts.drives)) {
        // Two of one name: their whole paths tell them apart.
        const QString name = sm::driveName(d.mount);
        const auto same = std::count_if(m_look.facts.drives.cbegin(), m_look.facts.drives.cend(), [&name](const facts::Drive& o) { return sm::driveName(o.mount) == name; });
        add(same > 1 ? d.mount : name, d.mount, QStringLiteral("%1 free").arg(core::fmt::size(d.free)), int(d.used() * 100), d.nearlyFull());
    }
    if (l.isEmpty())
        for (const QVariant& v : m_server.drives()) {
            const QVariantMap d = v.toMap();
            const QString path = d.value(QStringLiteral("path")).toString();
            add(sm::driveName(path), path, d.value(QStringLiteral("space")).toString().section(QStringLiteral(" of "), 0, 0), d.value(QStringLiteral("used")).toInt(), d.value(QStringLiteral("full")).toBool());
        }
    if (l == m_drives) return;
    m_drives = l;
    emit drivesChanged();
}

void PhoneOverview::fillLoad()
{
    const facts::Sample& s = m_meter.last();
    QVariantMap m;
    if (m_meter.ready()) {
        QString cpu = core::fmt::percent(m_meter.cpu());
        if (!s.temperatures.isEmpty() && s.temperatures.first().name == QLatin1String("Processor")) cpu += QStringLiteral(", %1 °C").arg(qRound(s.temperatures.first().celsius));
        m = {{QStringLiteral("cpu"), cpu}, {QStringLiteral("cpuShare"), m_meter.cpu()}};
    }
    if (s.memoryTotal > 0) {
        m[QStringLiteral("memory")] = QStringLiteral("%1 of %2 GB").arg(core::fmt::size(s.memoryTotal - s.memoryFree)).arg(facts::memoryBuiltIn(s.memoryTotal));
        m[QStringLiteral("memoryShare")] = m_meter.memory();
    }
    if (m == m_load) return;
    m_load = m;
    emit loadChanged();
}

// ---------------------------------------------------------------------------------------------------------------
// Doing something about it

void PhoneOverview::act(const QString& key, const QString& what)
{
    const auto it = std::find_if(m_found.cbegin(), m_found.cend(), [&key](const hl::Finding& f) { return f.key == key; });
    if (it == m_found.cend()) return;
    const hl::Finding f = *it;
    if (what == QLatin1String("files")) return emit folderWanted(f.thing);
    if (what == QLatin1String("log")) {
        if (f.kind == hl::Kind::Container) return m_docker.showLogOf(f.thing);
        core::care::Service s;
        s.name = f.thing;
        m_services.openLogOf(s);
        return emit pageWanted(QStringLiteral("LogPage"));
    }
    if (what == QLatin1String("console")) {
        if (!m_server.mayChange()) return;
        // Typed in, for the user to press Enter: both need the server's password.
        m_console.typeLater(f.kind == hl::Kind::Updates ? QStringLiteral("sudo apt update && sudo apt upgrade") : QStringLiteral("sudo systemctl restart %1").arg(core::shellQuote(f.thing)));
        return emit pageWanted(QStringLiteral("ConsolePage"));
    }
    if (what == QLatin1String("details")) {
        for (const sm::Disk& d : std::as_const(m_disks))
            if (d.id() == f.thing)
                m_ask(Question{QStringLiteral("%1 %2").arg(d.name, sm::judge(d).says), f.text + QStringLiteral("\n\n") + sm::asText(d, sm::judge(d)).section(QLatin1Char('\n'), 1), {}, {}, {QStringLiteral("Close")}}, {});
        return;
    }
    if (what == QLatin1String("start") && m_starting.isEmpty()) {
        m_docker.startByName(f.thing, [this, key, round = m_round](bool began) {
            if (round != m_round) return;
            m_starting = began ? key : QString();
            emit changed();
            if (!began) ask();
        });
    }
}

// ---------------------------------------------------------------------------------------------------------------
// For pictures

void PhoneOverview::showSample()
{
    m_sample = true;
    m_look.ok = true;
    const auto drive = [](const char* mount, double total, double free) {
        facts::Drive d;
        d.mount = QString::fromLatin1(mount);
        d.total = qint64(total * 1073741824.0);
        d.free = qint64(free * 1073741824.0);
        return d;
    };
    m_look.facts.docker = true;
    m_look.facts.drives = {drive("/", 468, 127), drive("/srv/media", 3717, 361), drive("/srv/archive", 10900, 2662)};
    hl::Stopped photos;
    photos.name = QStringLiteral("photos");
    photos.state = QStringLiteral("exited");
    photos.finished = QDateTime(now().date(), QTime(2, 14));
    if (photos.finished > now()) photos.finished = photos.finished.addDays(-1);
    photos.started = photos.finished.addDays(-12);
    m_look.stopped = {photos};
    m_memory.running << photos.name;
    fill();
    m_load = {{QStringLiteral("cpu"), QStringLiteral("18%, 52 °C")}, {QStringLiteral("cpuShare"), 18}, {QStringLiteral("memory"), QStringLiteral("6.1 GB of 16 GB")}, {QStringLiteral("memoryShare"), 38}};
    emit loadChanged();
    emit changed();
}
