#include "PhoneTailscale.h"

#include "app/TailnetSample.h"
#include "core/Format.h"
#include "core/ServerCare.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QHostAddress>
#include <QLocale>
#include <QPointer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>

#include <memory>
#include <utility>

namespace ts = core::ts;
using ts::Machine;

namespace {

const QString kSecret = QStringLiteral("tailscale-key");
constexpr int kKeySoon = 14;                 // days before the key's end that the screen says so
const QString kPhone = QStringLiteral("this phone");

QString dayOf(const QDateTime& t) { return t.isValid() ? QLocale::system().toString(t.toLocalTime().date(), QLocale::ShortFormat) : QString(); }
QString timeOf(const QDateTime& t) { return t.isValid() ? QLocale::system().toString(t.toLocalTime(), QLocale::ShortFormat) : QString(); }

QVariantMap action(const char* key, const QString& text, const char* icon, const QString& whyNot = QString(), bool danger = false)
{
    return {{QStringLiteral("key"), QLatin1String(key)}, {QStringLiteral("text"), text}, {QStringLiteral("icon"), QLatin1String(icon)},
            {QStringLiteral("info"), whyNot}, {QStringLiteral("off"), !whyNot.isEmpty()}, {QStringLiteral("danger"), danger}};
}
QVariantMap choice(const QString& key, const QString& text, bool chosen)
{
    return {{QStringLiteral("key"), key}, {QStringLiteral("text"), text}, {QStringLiteral("icon"), QString()}, {QStringLiteral("checked"), chosen}};
}

QVariantMap textField(const char* key, const QString& label, const QString& value, const QString& placeholder, const QString& info = QString())
{
    return {{QStringLiteral("key"), QLatin1String(key)}, {QStringLiteral("kind"), QStringLiteral("text")}, {QStringLiteral("label"), label},
            {QStringLiteral("value"), value}, {QStringLiteral("placeholder"), placeholder}, {QStringLiteral("info"), info}};
}
QVariantMap numberField(const char* key, const QString& label, int value, const QString& info)
{
    QVariantMap f = textField(key, label, QString::number(value), QString(), info);
    f[QStringLiteral("kind")] = QStringLiteral("number");
    return f;
}
QVariantMap switchField(const QString& key, const QString& label, bool on, const QString& info = QString(), bool off = false)
{
    return {{QStringLiteral("key"), key}, {QStringLiteral("kind"), QStringLiteral("switch")}, {QStringLiteral("label"), label},
            {QStringLiteral("value"), on}, {QStringLiteral("info"), info}, {QStringLiteral("off"), off}};
}
QVariantMap choiceField(const char* key, const QString& label, const QString& value, const QList<QPair<QString, QString>>& all)
{
    QVariantList options;
    for (const auto& one : all) options << QVariantMap{{QStringLiteral("key"), one.first}, {QStringLiteral("text"), one.second}};
    return {{QStringLiteral("key"), QLatin1String(key)}, {QStringLiteral("kind"), QStringLiteral("choice")}, {QStringLiteral("label"), label},
            {QStringLiteral("value"), value}, {QStringLiteral("options"), options}};
}
QString textOf(const QVariantMap& v, const char* key) { return v.value(QLatin1String(key)).toString().trimmed(); }
bool onOf(const QVariantMap& v, const char* key) { return v.value(QLatin1String(key)).toBool(); }

template <typename T>
bool changeTo(T& have, const T& now)
{
    if (have == now) return false;
    have = now;
    return true;
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// The access rules in the editor

PhoneRules::PhoneRules(Tailnet& net, std::function<void(const Question&, Answer)> ask, QObject* parent) : QObject(parent), m_net(net), m_ask(std::move(ask))
{
    connect(&net, &Tailnet::changed, this, [this](int part) {
        if (part == Tailnet::Rules && m_opening && !m_net.isLoading(Tailnet::Rules)) ready();
    });
    connect(&net, &Tailnet::keyChanged, this, &PhoneRules::fileChanged);
}

void PhoneRules::open()
{
    m_opening = true;
    emit fileChanged();
    m_net.load(Tailnet::Rules);                                      // as they are now, not as they were a while ago
    if (!m_net.isLoading(Tailnet::Rules)) QTimer::singleShot(0, this, &PhoneRules::ready);
}

void PhoneRules::ready()
{
    if (!m_opening) return;
    m_opening = false;
    emit fileChanged();
    if (const QString why = m_net.problem(Tailnet::Rules); !why.isEmpty()) {
        emit said(why);
        emit openFailed();
        return;
    }
    m_tag = m_net.rulesTag();
    emit textReady(m_net.rules());
}

void PhoneRules::save(const QString& text)
{
    if (m_saving || !writable()) return;
    m_saving = true;
    emit fileChanged();
    m_net.saveRules(text, m_tag, [this, text](bool ok, const QString& error) {
        m_saving = false;
        emit fileChanged();
        if (ok) {
            m_tag = m_net.rulesTag();
            emit saved(text);
            emit said(QStringLiteral("Saved: the rules count from now on."));
        } else {
            m_ask(Question{QStringLiteral("The Rules Weren't Saved"), error, {}, {}, {QStringLiteral("Close")}, false}, {});
        }
    });
}

void PhoneRules::check(const QString& text)
{
    if (m_saving || !writable()) return;
    m_saving = true;
    emit fileChanged();
    m_net.checkRules(text, [this](bool ok, const QString& error) {
        m_saving = false;
        emit fileChanged();
        if (ok) emit said(QStringLiteral("The rules are right."));
        else m_ask(Question{QStringLiteral("Something Is Wrong in the Rules"), error, {}, {}, {QStringLiteral("Close")}, false}, {});
    });
}

void PhoneRules::close() { m_opening = false; }

// ---------------------------------------------------------------------------------------------------------------

PhoneTailscale::PhoneTailscale(PhoneStore& store, PhoneServer& server, PhoneNetwork& network, std::function<void(const Question&, Answer)> ask, QObject* parent)
    : QObject(parent), m_store(store), m_server(server), m_network(network), m_ask(ask), m_rules(m_net, std::move(ask))
{
    connect(&m_net, &Tailnet::changed, this, &PhoneTailscale::partChanged);
    connect(&m_net, &Tailnet::keyChanged, this, [this] {
        fillMachine();
        fillDns();
        fillOptions();
        emit keyChanged();
        emit noticesChanged();
    });
    connect(&network, &PhoneNetwork::serverStatus, this, &PhoneTailscale::serverSaid);
    connect(&store, &PhoneStore::serversChanged, this, &PhoneTailscale::fillMachines);
    connect(&server, &PhoneServer::changed, this, &PhoneTailscale::fillMachine);
    connect(&m_rules, &PhoneRules::said, this, &PhoneTailscale::said);
}

void PhoneTailscale::partChanged(int part)
{
    switch (part) {
    case Tailnet::Machines:
        fillMachines();
        fillDns();                                                   // (the network's name comes with the machines)
        break;
    case Tailnet::Services: {
        QVariantList l;
        for (const ts::Service& s : m_net.services())
            l << QVariantMap{{QStringLiteral("id"), s.name}, {QStringLiteral("name"), s.shown()}, {QStringLiteral("address"), s.addresses.value(0)},
                             {QStringLiteral("ports"), ts::withoutPrefix(s.ports, "tcp:")}, {QStringLiteral("comment"), s.comment}};
        if (changeTo(m_services, l)) emit servicesChanged();
        break;
    }
    case Tailnet::Dns: fillDns(); break;
    case Tailnet::Users:
    case Tailnet::Invites: fillUsers(); break;
    case Tailnet::Rules: emit rulesChanged(); break;
    case Tailnet::Log: {
        QVariantList l;
        for (const ts::LogEntry& e : m_net.log()) {
            if (!found({e.who, e.what, e.on, e.details})) continue;
            l << QVariantMap{{QStringLiteral("what"), e.on.isEmpty() ? e.what : QStringLiteral("%1: %2").arg(e.on, e.what)},
                             {QStringLiteral("who"), QStringLiteral("%1, %2").arg(timeOf(e.time), e.who)}, {QStringLiteral("details"), e.detailText()}};
        }
        m_log = l;
        emit logChanged();
        break;
    }
    case Tailnet::Options: fillOptions(); fillDns(); break;
    case Tailnet::Keys: {
        QVariantList l;
        const QString own = m_net.key().section(QLatin1Char('-'), 2, 2);
        for (const ts::Key& k : m_net.keys()) {
            QStringList info{k.over() ? QStringLiteral("Ended") : k.expires.isValid() ? QStringLiteral("Until %1").arg(dayOf(k.expires)) : QStringLiteral("Never ends")};
            if (const QString may = k.traits(); !may.isEmpty()) info << may;
            l << QVariantMap{{QStringLiteral("id"), k.id}, {QStringLiteral("name"), k.id == own ? k.shown() + QStringLiteral(" (This App's)") : k.shown()},
                             {QStringLiteral("info"), info.join(QStringLiteral(", "))}, {QStringLiteral("over"), k.over()}};
        }
        if (changeTo(m_keys, l)) emit keysChanged();
        break;
    }
    case Tailnet::Webhooks: {
        QVariantList l;
        for (const ts::Webhook& w : m_net.webhooks())
            l << QVariantMap{{QStringLiteral("id"), w.id}, {QStringLiteral("name"), w.host()},
                             {QStringLiteral("info"), core::fmt::countOf(w.events.size(), QStringLiteral("kind of event"), QStringLiteral("kinds of events"))}};
        if (changeTo(m_webhooks, l)) emit webhooksChanged();
        break;
    }
    default: break;
    }
    emit noticesChanged();
}

// ---------------------------------------------------------------------------------------------------------------
// The key

QString PhoneTailscale::keyText() const
{
    if (!hasKey()) return {};
    const QString may = mayChange() ? QStringLiteral("Look and change") : QStringLiteral("Look only");
    return m_net.keyEnds().isValid() ? QStringLiteral("%1, until %2").arg(may, dayOf(m_net.keyEnds())) : may;
}

QString PhoneTailscale::keyNotice() const
{
    if (!hasKey()) return {};
    if (const QString problem = m_net.problem(Tailnet::Machines); !problem.isEmpty()) return problem;
    if (!m_net.keyEnds().isValid()) return {};
    const qint64 days = QDateTime::currentDateTimeUtc().daysTo(m_net.keyEnds());
    if (days > kKeySoon) return {};
    return days < 1 ? QStringLiteral("The key this app uses ends today: make a new one.")
                    : QStringLiteral("The key this app uses ends in %1: make a new one.").arg(core::fmt::countOf(days, QStringLiteral("day"), QStringLiteral("days")));
}

QVariantList PhoneTailscale::keyKinds() const
{
    QVariantList l;
    for (const ts::KeyKind& k : ts::keyKinds()) {
        QStringList steps = k.steps;
        steps.last() += QStringLiteral(" It starts with %1.").arg(k.begins);
        l << QVariantMap{{QStringLiteral("title"), k.title}, {QStringLiteral("about"), k.about}, {QStringLiteral("steps"), steps},
                         {QStringLiteral("page"), QLatin1String(k.page)}, {QStringLiteral("button"), k.button}};
    }
    return l;
}

void PhoneTailscale::openSite(const QString& page) { QDesktopServices::openUrl(QUrl(Tailnet::page(page.toLatin1().constData()))); }

void PhoneTailscale::useKey(const QString& key)
{
    if (m_keyBusy) return;
    m_keyBusy = true;
    m_keyError.clear();
    emit keyStateChanged();
    m_net.tryKey(key, [this](bool ok, const QString& text) {
        m_keyBusy = false;
        m_keyError = ok ? QString() : text;
        emit keyStateChanged();
        if (!ok) return;
        m_busy = 0;                                                  // what the old key was asked for has no answer any more
        emit busyChanged();
        if (m_store.setSecret(kSecret, m_net.key())) emit said(mayChange() ? QStringLiteral("Connected: this app may look and change.") : QStringLiteral("Connected: this app may look."));
        else emit said(QStringLiteral("Connected, but Android couldn't lock the key away: it's needed again after the next start."));
        m_asked.clear();
        refresh(QStringLiteral("machines"));
        emit keyTaken();
    });
}

void PhoneTailscale::forgetKey()
{
    m_ask(Question{QStringLiteral("Forget the Key?"),
                   QStringLiteral("The app then shows only the machines your server knows. On Tailscale's website the key goes on working until you remove it there."), {}, {},
                   {QStringLiteral("Forget"), QStringLiteral("Cancel")}, true},
          [this](int button, const QString&) {
              if (button != 0) return;
              m_store.setSecret(kSecret, QString());
              m_net.setKey(QString());
              m_busy = 0;
              emit busyChanged();
              emit said(QStringLiteral("The key is forgotten."));
              m_network.look();
          });
}

// ---------------------------------------------------------------------------------------------------------------
// Asking

static QList<Tailnet::Part> partsOf(const QString& tab)
{
    if (tab == QLatin1String("services")) return {Tailnet::Services};
    if (tab == QLatin1String("dns")) return {Tailnet::Dns, Tailnet::Options};
    if (tab == QLatin1String("users")) return {Tailnet::Users, Tailnet::Invites};
    if (tab == QLatin1String("rules")) return {Tailnet::Rules};
    if (tab == QLatin1String("log")) return {Tailnet::Log};
    if (tab == QLatin1String("settings")) return {Tailnet::Options, Tailnet::Keys, Tailnet::Webhooks};
    return {Tailnet::Machines};
}

void PhoneTailscale::look(const QString& tab)
{
    if (m_sample) return;
    if (!m_started) {                                                // the key is unlocked when it's first wanted, not at the app's start
        m_started = true;
        m_net.setKey(m_store.secret(kSecret));
    }
    const QDateTime last = m_asked.value(tab);
    if (!last.isValid() || last.secsTo(QDateTime::currentDateTime()) > 60) refresh(tab);
}

void PhoneTailscale::refresh(const QString& tab)
{
    if (m_sample) return;
    m_asked[tab] = QDateTime::currentDateTime();
    if (tab == QLatin1String("machines")) m_network.look();          // the server's own word: which one is this phone, and all of them without a key
    if (!hasKey()) return;
    for (Tailnet::Part p : partsOf(tab)) m_net.load(p);
}

QVariantMap PhoneTailscale::notices() const
{
    static const QHash<QString, QString> needsKey{
        {QStringLiteral("services"), QStringLiteral("Services give something your machines offer a name and an address of its own. A key shows them here.")},
        {QStringLiteral("dns"), QStringLiteral("How your machines find each other by name, and who is asked for all other names. A key shows and changes it here.")},
        {QStringLiteral("users"), QStringLiteral("Who is in your network, and what they may do. A key shows it here.")},
        {QStringLiteral("rules"), QStringLiteral("Which machine may reach which. A key shows the rules here.")},
        {QStringLiteral("log"), QStringLiteral("What was changed in your network, when and by whom. A key shows it here.")},
        {QStringLiteral("settings"), QStringLiteral("The settings of your whole network: approval, updates, how long a sign-in lasts, keys and webhooks. A key shows them here.")}};
    QVariantMap all;
    for (auto it = needsKey.begin(); it != needsKey.end(); ++it) {
        const Tailnet::Part first = partsOf(it.key()).first();
        all[it.key()] = !hasKey() ? it.value() : m_net.has(first) ? QString()
                        : m_net.isLoading(first) || m_net.problem(first).isEmpty() ? QStringLiteral("Asking Tailscale...") : m_net.problem(first);
    }
    QString none;
    if (m_net.machines().isEmpty())
        none = m_net.isLoading(Tailnet::Machines) ? QStringLiteral("Asking Tailscale...")
               : hasKey() ? m_net.problem(Tailnet::Machines)
               : m_server.isOn() ? (m_network.serverTailscale().isEmpty() ? QStringLiteral("Asking your server...") : m_network.serverTailscale())
                                 : QStringLiteral("Your machines are shown here once the app is connected to your server, or to Tailscale with a key.");
    else if (m_machines.isEmpty())
        none = QStringLiteral("No machines found.");
    all[QStringLiteral("machines")] = none;
    return all;
}

// The server's own list. To it the server is "this machine", and the ways are the ways from there.
void PhoneTailscale::serverSaid(const core::TailscaleStatus& said)
{
    if (m_sample) return;
    core::TailscaleStatus s = said;
    QString mine = PhoneNetwork::phoneTailscaleAddress(nullptr);
    if (!mine.isEmpty() && mine != m_store.text(QStringLiteral("tailscale_ip"))) m_store.set(QStringLiteral("tailscale_ip"), mine);
    if (mine.isEmpty()) mine = m_store.text(QStringLiteral("tailscale_ip"));             // off right now: the one it had
    QList<core::TailscaleDevice> all = s.peers;
    if (!s.self.ip.isEmpty()) all.prepend(s.self);
    s.self = {};
    s.peers.clear();
    for (core::TailscaleDevice& d : all) {
        d.direct.clear();
        d.relay.clear();
        if (!mine.isEmpty() && d.ip == mine) s.self = d;
        else s.peers << d;
    }
    s.version.clear();
    m_net.setHere(s);
}

void PhoneTailscale::setSearch(const QString& text)
{
    if (text == m_search) return;
    m_search = text;
    emit searchChanged();
    fillMachines();
    fillUsers();
    partChanged(Tailnet::Log);
}

bool PhoneTailscale::found(const QStringList& in) const
{
    const QString all = in.join(QLatin1Char(' '));
    for (const QString& word : m_search.split(QLatin1Char(' '), Qt::SkipEmptyParts))
        if (!all.contains(word, Qt::CaseInsensitive)) return false;
    return true;
}

// ---------------------------------------------------------------------------------------------------------------
// Machines

core::SshProfile PhoneTailscale::serverOf(const Machine& m) const
{
    for (const core::SshProfile& p : m_store.servers())
        if (m.isAt(p.tailscaleHost) || m.isAt(p.host)) return p;
    return {};
}

QString PhoneTailscale::whyNotMachine(const Machine& m, const char* scope) const { return m.external ? ts::kTheirs : m_net.whyNot(scope); }

static QVariantList chipsOf(const Machine& m, const QString& server)
{
    QVariantList l;
    for (const ts::Chip& c : ts::chips(m, server, QStringLiteral("This Phone"))) l << QVariantMap{{QStringLiteral("text"), c.text}, {QStringLiteral("tone"), c.tone}};
    return l;
}

void PhoneTailscale::fillMachines()
{
    QVariantList l;
    for (const Machine& m : m_net.machines()) {
        const QVariantList chips = chipsOf(m, serverOf(m).name);
        QStringList words{m.name, m.dnsName, m.hostname, m.ip, m.ip6, m.system, m.version, m.user};
        for (const QVariant& c : chips) words << c.toMap().value(QStringLiteral("text")).toString();
        if (!found(words)) continue;
        l << QVariantMap{{QStringLiteral("id"), m.key()}, {QStringLiteral("name"), m.name}, {QStringLiteral("ip"), m.ip}, {QStringLiteral("system"), m.system},
                         {QStringLiteral("status"), m.statusText()}, {QStringLiteral("online"), m.online}, {QStringLiteral("chips"), chips}};
    }
    m_machines = l;
    emit machinesChanged();
    fillMachine();
}

QString PhoneTailscale::summary() const
{
    const QList<Machine> all = m_net.machines();
    if (all.isEmpty()) return {};
    qsizetype on = 0;
    for (const Machine& m : all) on += m.online;
    return QStringLiteral("%1, %2 connected").arg(core::fmt::countOf(all.size(), QStringLiteral("machine"), QStringLiteral("machines"))).arg(on);
}

QString PhoneTailscale::network() const
{
    if (!m_net.here().suffix.isEmpty()) return m_net.here().suffix;
    for (const Machine& m : m_net.machines())
        if (!m.external && m.dnsName.contains(QLatin1Char('.'))) return m.dnsName.section(QLatin1Char('.'), 1);
    return {};
}

void PhoneTailscale::openMachine(const QString& id)
{
    if (id != m_open) {
        m_open = id;
        setTest(QString(), 0);
    }
    fillMachine();
}

void PhoneTailscale::fillMachine()
{
    QVariantMap now;
    const Machine m = m_open.isEmpty() ? Machine() : m_net.machine(m_open);
    if (!m.name.isEmpty()) {
        const core::SshProfile p = serverOf(m);
        QVariantList facts;
        for (const auto& f : ts::facts(m, p.name.isEmpty() ? QString() : QStringLiteral("%1 in " APP_NAME).arg(p.name), true)) {
            const bool soon = f.first.startsWith(QLatin1String("Sign-In End")) && (m.expired() || m.expiresSoon());
            const bool copies = f.first == QLatin1String("Address") || f.first == QLatin1String("IPv6") || f.first == QLatin1String("Name");
            facts << QVariantMap{{QStringLiteral("name"), f.first}, {QStringLiteral("value"), f.second}, {QStringLiteral("copies"), copies},
                                 {QStringLiteral("tone"), soon ? QStringLiteral("warn") : f.first == QLatin1String("Status") && m.online ? QStringLiteral("ok") : QString()}};
        }
        const QString why = whyNotMachine(m, "devices:core");
        const QString test = m.self ? QStringLiteral("It's this phone.") : p.name.isEmpty() && !m_server.isOn() ? QStringLiteral("Connect to your server first: it asks for this phone.") : QString();
        now = {{QStringLiteral("id"), m.key()}, {QStringLiteral("name"), m.name}, {QStringLiteral("server"), p.name}, {QStringLiteral("online"), m.online},
               {QStringLiteral("ip"), m.ip}, {QStringLiteral("facts"), facts}, {QStringLiteral("chips"), chipsOf(m, p.name)},
               {QStringLiteral("neverShown"), m.keyKnown && m.tags.isEmpty()}, {QStringLiteral("never"), m.keyNeverExpires}, {QStringLiteral("neverText"), m.external ? QString() : ts::neverText(m)},
               {QStringLiteral("whyNot"), why}, {QStringLiteral("testWhyNot"), test}, {QStringLiteral("authorized"), m.authorized}};
    }
    if (changeTo(m_machine, now)) emit machineChanged();
}

void PhoneTailscale::setTest(const QString& text, int state)
{
    ++m_testRound;
    m_testText = text;
    m_testState = state;
    emit testChanged();
}

void PhoneTailscale::test()
{
    const Machine m = m_net.machine(m_open);
    if (m.name.isEmpty() || m.self || m.ip.isEmpty()) return;
    setTest(QStringLiteral("Asking %1...").arg(m.name), 0);
    const int round = m_testRound;
    const core::SshProfile p = serverOf(m);
    if (!p.name.isEmpty()) {                                         // one of the app's servers: straight from this phone, at the port it signs in at
        auto* s = new QTcpSocket(this);
        auto clock = std::make_shared<QElapsedTimer>();
        clock->start();
        auto over = [this, s, m, round](int ms) {
            if (s->property("over").toBool()) return;
            s->setProperty("over", true);
            s->abort();
            s->deleteLater();
            if (round != m_testRound) return;
            if (ms >= 0) return setTest(QStringLiteral("%1 answers this phone in %2 ms.").arg(m.name).arg(qMax(1, ms)), 1);
            setTest(m_network.tailscaleOn() ? QStringLiteral("%1 doesn't answer this phone. Is it on, and is Tailscale connected on it?").arg(m.name)
                                            : QStringLiteral("%1 doesn't answer: Tailscale is off on this phone.").arg(m.name), -1);
        };
        connect(s, &QTcpSocket::connected, this, [over, clock] { over(int(clock->elapsed())); });
        connect(s, &QTcpSocket::errorOccurred, this, [over] { over(-1); });
        QTimer::singleShot(10000, s, [over] { over(-1); });
        s->connectToHost(m.ip, quint16(p.port));
        return;
    }
    if (!m_server.isOn()) return setTest(QStringLiteral("Connect to your server first: it asks for this phone."), -1);
    m_server.run<QByteArray>([ip = m.ip](core::SshSession& s) {
        QByteArray out;
        QString e;
        s.exec(core::care::tailscalePingCommand(ip), &out, nullptr, nullptr, &e);
        return out;
    }, [this, m, round, server = m_server.name()](QByteArray out) {
        if (round != m_testRound) return;
        const QString text = ts::pingText(QString::fromUtf8(out));
        if (text.isEmpty()) setTest(QStringLiteral("%1 doesn't answer %2. Is it on, and is Tailscale connected on it?").arg(m.name, server), -1);
        else setTest(QStringLiteral("%1 answers %2. %3.").arg(m.name, server, text), 1);
    });
}

void PhoneTailscale::copy(const QString& text)
{
    QGuiApplication::clipboard()->setText(text);
    emit said(QStringLiteral("%1 was copied.").arg(text.size() > 60 ? QStringLiteral("It") : text));
}

// ---------------------------------------------------------------------------------------------------------------
// The other lists

void PhoneTailscale::fillDns()
{
    QVariantMap now;
    if (m_net.has(Tailnet::Dns)) {
        const ts::Dns d = m_net.dns();
        QVariantList servers, splits, searches;
        for (const ts::Resolver& r : d.nameservers)
            servers << QVariantMap{{QStringLiteral("id"), r.address}, {QStringLiteral("text"), r.address + (r.withExitNode ? QStringLiteral(" (also with an exit node)") : QString())}};
        for (const auto& s : d.split) splits << QVariantMap{{QStringLiteral("id"), s.first}, {QStringLiteral("text"), ts::splitText(s)}};
        for (const QString& s : d.searchPaths) searches << QVariantMap{{QStringLiteral("id"), s}, {QStringLiteral("text"), s}};
        const QJsonValue https = m_net.options().value(QLatin1String("httpsEnabled"));
        now = {{QStringLiteral("magic"), d.magicDns}, {QStringLiteral("override"), d.overrideLocal}, {QStringLiteral("servers"), servers}, {QStringLiteral("splits"), splits},
               {QStringLiteral("searches"), searches}, {QStringLiteral("whyNot"), m_net.whyNot("dns")}, {QStringLiteral("https"), https.toBool()},
               {QStringLiteral("httpsWhyNot"), https.isBool() ? m_net.whyNot("networking_settings") : ts::kOptionUnknown}};
    }
    if (changeTo(m_dns, now)) emit dnsChanged();
}

void PhoneTailscale::fillUsers()
{
    QVariantList l;
    for (const ts::User& u : m_net.users()) {
        if (!found({u.name, u.login, u.roleText(), u.statusText()})) continue;
        QStringList info{u.roleText(), core::fmt::countOf(u.devices, QStringLiteral("machine"), QStringLiteral("machines"))};
        l << QVariantMap{{QStringLiteral("id"), u.id}, {QStringLiteral("name"), u.shown()}, {QStringLiteral("login"), u.login == u.shown() ? QString() : u.login},
                         {QStringLiteral("info"), info.join(QStringLiteral(", "))}, {QStringLiteral("status"), u.statusText()},
                         {QStringLiteral("good"), u.status == QLatin1String("active") || u.status == QLatin1String("idle") || u.online}, {QStringLiteral("invite"), false}};
    }
    for (const ts::Invite& i : m_net.invites()) {
        ts::User as;
        as.role = i.role;
        if (!found({i.email, as.roleText(), QStringLiteral("Invited")})) continue;
        l << QVariantMap{{QStringLiteral("id"), i.id}, {QStringLiteral("name"), i.email.isEmpty() ? QStringLiteral("Whoever Has the Link") : i.email}, {QStringLiteral("login"), QString()},
                         {QStringLiteral("info"), as.roleText()}, {QStringLiteral("status"), QStringLiteral("Invited")}, {QStringLiteral("good"), false}, {QStringLiteral("invite"), true}};
    }
    if (changeTo(m_users, l)) emit usersChanged();
}

QString PhoneTailscale::logDays() const { return m_net.logDays() == 1 ? QStringLiteral("The Last Day") : QStringLiteral("The Last %1 Days").arg(m_net.logDays()); }

void PhoneTailscale::fillOptions()
{
    const QJsonObject o = m_net.options();
    QVariantList l;
    for (const ts::Option& one : ts::options()) {
        const QJsonValue v = o.value(QLatin1String(one.name));
        QString shown;
        for (const auto& c : one.choices)
            if (c.first == v.toString()) shown = c.second;
        const bool known = one.choices.isEmpty() ? v.isBool() : v.isString();
        l << QVariantMap{{QStringLiteral("group"), QLatin1String(one.group)}, {QStringLiteral("name"), QLatin1String(one.name)}, {QStringLiteral("title"), one.title},
                         {QStringLiteral("about"), one.about}, {QStringLiteral("choice"), !one.choices.isEmpty()}, {QStringLiteral("shown"), shown}, {QStringLiteral("on"), v.toBool()},
                         {QStringLiteral("whyNot"), known ? m_net.whyNot(one.scope) : ts::kOptionUnknown}};
    }
    const int days = o.value(QLatin1String("devicesKeyDurationDays")).toInt(180);
    const QVariantMap d{{QStringLiteral("text"), core::fmt::countOf(days, QStringLiteral("day"), QStringLiteral("days"))}, {QStringLiteral("whyNot"), m_net.whyNot("feature_settings")}};
    const bool a = changeTo(m_options, l), b = changeTo(m_signInDays, d);
    if (a || b) emit optionsChanged();
}

// ---------------------------------------------------------------------------------------------------------------
// What can be done

QVariantList PhoneTailscale::actions(const QString& kind, const QString& id) const
{
    QVariantList l;
    if (kind == QLatin1String("machine")) {
        const Machine m = m_net.machine(id);
        const QString core = whyNotMachine(m, "devices:core"), routes = whyNotMachine(m, "devices:routes");
        const QString key = !core.isEmpty() ? core : !m.tags.isEmpty() ? QStringLiteral("A tagged machine's sign-in never ends.") : QString();
        if (!m.authorized) l << action("approve", QStringLiteral("Approve"), "check", core);
        l << action("copy", QStringLiteral("Copy Address"), "copy");
        if (!m.dnsName.isEmpty()) l << action("copyName", QStringLiteral("Copy Name"), "copy");
        l << action("use", QStringLiteral("Use for Server..."), "servers", m.self ? QStringLiteral("It's this phone.") : m_store.servers().isEmpty() ? QStringLiteral("Add a server first.") : QString());
        l << action("rename", QStringLiteral("Rename..."), "edit", core);
        l << action("routes", QStringLiteral("Review Routes..."), "network", routes);
        l << action("tags", QStringLiteral("Tags..."), "bookmark", core);
        l << action("address", QStringLiteral("Change Address..."), "home", core);
        l << action("share", QStringLiteral("Share..."), "open", m.external ? ts::kTheirs : !hasKey() ? core : m_net.isPersonal() ? QString()
                       : QStringLiteral("Tailscale lets only an access token share a machine, not a trust credential."));
        l << action("end", QStringLiteral("End Its Sign-In..."), "lock", key, true);
        l << action("remove", QStringLiteral("Remove From Tailscale..."), "trash", core, true);
    } else if (kind == QLatin1String("use")) {
        const Machine m = m_net.machine(id);
        for (const core::SshProfile& p : m_store.servers()) l << choice(p.name, p.name, p.tailscaleHost == m.ip);
    } else if (kind == QLatin1String("service")) {
        const QString why = m_net.whyNot("services");
        l << action("copy", QStringLiteral("Copy Address"), "copy") << action("copyName", QStringLiteral("Copy Name"), "copy") << action("change", QStringLiteral("Change..."), "edit", why)
          << action("remove", QStringLiteral("Remove..."), "trash", why, true);
    } else if (kind == QLatin1String("nameserver") || kind == QLatin1String("split") || kind == QLatin1String("searchDomain")) {
        l << action("copy", QStringLiteral("Copy"), "copy") << action("remove", QStringLiteral("Remove"), "trash", m_net.whyNot("dns"), true);
    } else if (kind == QLatin1String("addNameserver")) {
        for (const ts::KnownResolver& k : ts::knownResolvers()) l << choice(k.name, QStringLiteral("%1 (%2)").arg(k.name, k.addresses.first()), false);
        l << choice(QStringLiteral("other"), QStringLiteral("Another..."), false);
    } else if (kind == QLatin1String("user")) {
        ts::User u;
        for (const ts::User& one : m_net.users())
            if (one.id == id) u = one;
        const QString why = u.role == QLatin1String("owner") ? QStringLiteral("The owner can't be changed here.")
                            : u.type == QLatin1String("shared") ? QStringLiteral("Not a member: a machine was shared with them.") : m_net.whyNot("users");
        l << action("copy", QStringLiteral("Copy Email"), "copy", u.login.isEmpty() ? QStringLiteral("It isn't known.") : QString());
        if (u.status == QLatin1String("needs-approval")) l << action("approve", QStringLiteral("Approve"), "check", why);
        l << action("role", QStringLiteral("Role..."), "key", why);
        if (u.status == QLatin1String("suspended")) l << action("restore", QStringLiteral("Restore"), "undo", why);
        else l << action("suspend", QStringLiteral("Suspend..."), "stop", why, true);
        l << action("remove", QStringLiteral("Remove..."), "trash", why, true);
    } else if (kind == QLatin1String("role")) {
        QString now;
        for (const ts::User& one : m_net.users())
            if (one.id == id) now = one.role;
        for (const auto& r : ts::roles())
            if (r.first != QLatin1String("owner")) l << choice(r.first, r.second, r.first == now);
    } else if (kind == QLatin1String("invite")) {
        QString url;
        for (const ts::Invite& one : m_net.invites())
            if (one.id == id) url = one.url;
        l << action("copy", QStringLiteral("Copy Link"), "copy", url.isEmpty() ? QStringLiteral("Tailscale didn't say the link.") : QString())
          << action("cancel", QStringLiteral("Cancel the Invite"), "trash", QString(), true);
    } else if (kind == QLatin1String("option")) {
        for (const ts::Option& o : ts::options())
            if (id == QLatin1String(o.name))
                for (const auto& c : o.choices) l << choice(c.first, c.second, m_net.options().value(id).toString() == c.first);
    } else if (kind == QLatin1String("logDays")) {
        for (const int n : {1, 7, 30, 90})
            l << choice(QString::number(n), n == 1 ? QStringLiteral("The Last Day") : QStringLiteral("The Last %1 Days").arg(n), n == m_net.logDays());
    } else if (kind == QLatin1String("key")) {
        QString of;
        for (const ts::Key& k : m_net.keys())
            if (k.id == id) of = k.kind;
        l << action("remove", QStringLiteral("Remove..."), "trash",
                    m_net.whyNot(of == QLatin1String("auth") ? "auth_keys" : of == QLatin1String("api") ? "api_access_tokens" : "oauth_keys"), true);
    } else if (kind == QLatin1String("webhook")) {
        const QString why = m_net.whyNot("webhooks");
        l << action("test", QStringLiteral("Send a Test"), "upload", why) << action("remove", QStringLiteral("Remove..."), "trash", why, true);
    } else if (kind == QLatin1String("ownKey")) {
        l << action("new", QStringLiteral("Use Another Key..."), "key") << action("site", QStringLiteral("Open Tailscale's Website"), "open")
          << action("forget", QStringLiteral("Forget the Key..."), "trash", QString(), true);
    }
    return l;
}

Tailnet::Done PhoneTailscale::told(const QString& done)
{
    ++m_busy;
    emit busyChanged();
    return [this, done](bool ok, const QString& text) {
        m_busy = qMax(0, m_busy - 1);
        emit busyChanged();
        emit said(ok ? done : text);
    };
}

void PhoneTailscale::sure(const ts::Ask& ask, std::function<void()> yes)
{
    m_ask(Question{ask.title, ask.text, {}, {}, {ask.yes, QStringLiteral("Cancel")}, true}, [yes](int button, const QString&) {
        if (button == 0) yes();
    });
}

void PhoneTailscale::once(const QString& title, const QString& text, const QString& secret)
{
    m_ask(Question{title, text + QStringLiteral("\n\n") + secret, {}, {}, {QStringLiteral("Copy"), QStringLiteral("Close")}, false}, [this, secret](int button, const QString&) {
        if (button != 0) return;
        QGuiApplication::clipboard()->setText(secret);
        emit said(QStringLiteral("Copied."));
    });
}

void PhoneTailscale::act(const QString& kind, const QString& id, const QString& key)
{
    if (kind == QLatin1String("machine")) return actMachine(m_net.machine(id), key);
    if (kind == QLatin1String("user")) return actUser(id, key);
    if (kind == QLatin1String("service")) return actService(id, key);
    if (kind == QLatin1String("use")) {
        const Machine m = m_net.machine(id);
        core::SshProfile p = m_store.server(key);
        if (m.ip.isEmpty() || p.name.isEmpty()) return;
        p.tailscaleHost = m.ip;                                      // the address, not the name: it works without Tailscale's own DNS too
        m_store.putServer(p, p.name);
        emit said(QStringLiteral("%1 is %2 in Tailscale (%3): used when its home address doesn't answer.").arg(p.name, m.name, m.ip));
        return;
    }
    if (kind == QLatin1String("role")) {
        for (const ts::User& u : m_net.users())
            if (u.id == id)
                for (const auto& r : ts::roles())
                    if (r.first == key) m_net.setRole(id, key, told(QStringLiteral("%1 is now: %2.").arg(u.shown(), r.second)));
        return;
    }
    if (kind == QLatin1String("invite")) {
        for (const ts::Invite& i : m_net.invites()) {
            if (i.id != id) continue;
            if (key == QLatin1String("copy")) copy(i.url);
            else if (key == QLatin1String("cancel")) m_net.cancelInvite(id, told(QStringLiteral("The invite is cancelled: its link doesn't work any more.")));
            return;
        }
        return;
    }
    if (kind == QLatin1String("addNameserver")) {
        if (key == QLatin1String("other")) {
            Form f;
            f.title = QStringLiteral("Add a Nameserver");
            f.yes = QStringLiteral("Add");
            f.done = QStringLiteral("The nameserver is added.");
            f.fields << textField("address", QStringLiteral("Address"), QString(), QStringLiteral("192.168.1.1"));
            f.problem = [](const QVariantMap& v) { return ts::resolverProblem(textOf(v, "address")); };
            f.work = [this](const QVariantMap& v, Tailnet::Done done) {
                ts::Dns d = m_net.dns();
                ts::addResolver(d.nameservers, textOf(v, "address"));
                m_net.setDns(d, done);
            };
            return open(f);
        }
        ts::Dns d = m_net.dns();
        for (const ts::KnownResolver& k : ts::knownResolvers())
            if (k.name == key)
                for (const QString& a : k.addresses) ts::addResolver(d.nameservers, a);
        return saveDns(d, QStringLiteral("%1 is asked now.").arg(key));
    }
    if (kind == QLatin1String("nameserver") || kind == QLatin1String("split") || kind == QLatin1String("searchDomain")) {
        if (key == QLatin1String("copy")) return copy(id);
        if (key != QLatin1String("remove")) return;
        ts::Dns d = m_net.dns();                                     // found by its name: the list may have changed meanwhile
        if (kind == QLatin1String("nameserver")) {
            d.nameservers.removeIf([&](const ts::Resolver& r) { return r.address == id; });
            if (d.nameservers.isEmpty()) d.overrideLocal = false;
            return saveDns(d, QStringLiteral("%1 isn't asked any more.").arg(id));
        }
        if (kind == QLatin1String("split")) {
            d.split.removeIf([&](const QPair<QString, QList<ts::Resolver>>& s) { return s.first == id; });
            return saveDns(d, QStringLiteral("%1 has no nameserver of its own any more.").arg(id));
        }
        d.searchPaths.removeAll(id);
        return saveDns(d, QStringLiteral("%1 isn't a search domain any more.").arg(id));
    }
    if (kind == QLatin1String("option")) {
        for (const ts::Option& o : ts::options())
            if (id == QLatin1String(o.name))
                for (const auto& c : o.choices)
                    if (c.first == key) m_net.setOption(id, key, told(QStringLiteral("%1: %2.").arg(o.title, c.second)));
        return;
    }
    if (kind == QLatin1String("logDays")) return m_net.setLogDays(key.toInt());
    if (kind == QLatin1String("key") && key == QLatin1String("remove")) {
        const QString own = m_net.key().section(QLatin1Char('-'), 2, 2);
        for (const ts::Key& k : m_net.keys())
            if (k.id == id) sure(ts::askRemove(k, k.id == own), [this, id] { m_net.removeKey(id, told(QStringLiteral("The key is removed."))); });
        return;
    }
    if (kind == QLatin1String("webhook")) {
        for (const ts::Webhook& w : m_net.webhooks()) {
            if (w.id != id) continue;
            if (key == QLatin1String("test")) m_net.testWebhook(id, told(QStringLiteral("A test message is on its way to %1.").arg(w.host())));
            else if (key == QLatin1String("remove")) sure(ts::askRemove(w), [this, id] { m_net.removeWebhook(id, told(QStringLiteral("The webhook is removed."))); });
        }
        return;
    }
    // Something new: a sheet of ready-made ones, or a form
    if (kind == QLatin1String("add")) {
        if (key == QLatin1String("nameserver")) return emit sheetWanted(QStringLiteral("Add a Nameserver"), QStringLiteral("Who is asked for the names of the internet."), QStringLiteral("addNameserver"), QString());
        if (key == QLatin1String("service")) return openServiceForm({});
        if (key == QLatin1String("invite")) return openInvite();
        if (key == QLatin1String("authKey")) return openMakeKey();
        if (key == QLatin1String("webhook")) return openWebhook();
        Form f;
        f.yes = QStringLiteral("Add");
        if (key == QLatin1String("split")) {
            f.title = QStringLiteral("Add a Domain");
            f.text = QStringLiteral("Names that end in it are asked of their own server, for example a home network's.");
            f.done = QStringLiteral("The domain is added.");
            f.fields << textField("domain", QStringLiteral("Names That End in"), QString(), QStringLiteral("example.org"))
                     << textField("address", QStringLiteral("Are Asked of"), QString(), QStringLiteral("192.168.1.1"));
            f.problem = [](const QVariantMap& v) {
                const QString bad = ts::domainProblem(textOf(v, "domain"));
                return bad.isEmpty() ? ts::resolverProblem(textOf(v, "address")) : bad;
            };
            f.work = [this](const QVariantMap& v, Tailnet::Done done) {
                ts::Dns d = m_net.dns();
                ts::addSplit(d, textOf(v, "domain"), textOf(v, "address"));
                m_net.setDns(d, done);
            };
            return open(f);
        }
        if (key == QLatin1String("searchDomain")) {
            f.title = QStringLiteral("Add a Search Domain");
            f.text = QStringLiteral("Tried at the end of a short name: with example.org here, \"wiki\" finds wiki.example.org.");
            f.done = QStringLiteral("The search domain is added.");
            f.fields << textField("domain", QStringLiteral("Domain"), QString(), QStringLiteral("example.org"));
            f.problem = [](const QVariantMap& v) { return ts::domainProblem(textOf(v, "domain")); };
            f.work = [this](const QVariantMap& v, Tailnet::Done done) {
                ts::Dns d = m_net.dns();
                if (!d.searchPaths.contains(textOf(v, "domain"))) d.searchPaths << textOf(v, "domain");
                m_net.setDns(d, done);
            };
            return open(f);
        }
        if (key == QLatin1String("signInDays")) {
            f.title = QStringLiteral("How Long a Sign-In Lasts");
            f.text = QStringLiteral("After that somebody signs in on the machine again. For a server, Sign-In Never Ends is the better way.");
            f.yes = QStringLiteral("Save");
            f.done = QStringLiteral("A new sign-in lasts that long now.");
            f.fields << numberField("days", QStringLiteral("Days"), m_net.options().value(QLatin1String("devicesKeyDurationDays")).toInt(180), QStringLiteral("1 to 180"));
            f.problem = [](const QVariantMap& v) {
                bool ok = false;
                const int n = textOf(v, "days").toInt(&ok);
                return ok && n >= 1 && n <= 180 ? QString() : QStringLiteral("Type a number from 1 to 180.");
            };
            f.work = [this](const QVariantMap& v, Tailnet::Done done) { m_net.setOption(QStringLiteral("devicesKeyDurationDays"), textOf(v, "days").toInt(), done); };
            return open(f);
        }
    }
    if (kind == QLatin1String("ownKey")) {
        if (key == QLatin1String("new")) emit keyWanted();
        else if (key == QLatin1String("site")) openSite(QStringLiteral("machines"));
        else if (key == QLatin1String("forget")) forgetKey();
    }
}

void PhoneTailscale::set(const QString& name, bool on)
{
    if (name == QLatin1String("never")) {
        const Machine m = m_net.machine(m_open);
        m_net.setKeyNeverExpires(m.id, on, told(on ? QStringLiteral("%1 stays signed in for good.").arg(m.name) : QStringLiteral("%1's sign-in ends again.").arg(m.name)));
    } else if (name == QLatin1String("magic")) {
        ts::Dns d = m_net.dns();
        d.magicDns = on;
        saveDns(d, on ? QStringLiteral("Machines are reached by their names.") : QStringLiteral("Machines are reached by their addresses only."));
    } else if (name == QLatin1String("override")) {
        ts::Dns d = m_net.dns();
        d.overrideLocal = on;
        saveDns(d, on ? QStringLiteral("Every machine asks these nameservers.") : QStringLiteral("Every machine asks its own nameservers first."));
    } else if (name == QLatin1String("httpsEnabled")) {
        m_net.setOption(name, on, told(on ? QStringLiteral("Machines may get certificates.") : QStringLiteral("Machines get no certificates any more.")));
    } else {
        for (const ts::Option& o : ts::options())
            if (name == QLatin1String(o.name)) m_net.setOption(name, on, told(QStringLiteral("%1: %2.").arg(o.title, on ? QStringLiteral("on") : QStringLiteral("off"))));
    }
}

void PhoneTailscale::actMachine(const Machine& m, const QString& key)
{
    if (m.name.isEmpty()) return;
    const QString server = serverOf(m).name;
    if (key == QLatin1String("copy")) return copy(m.ip);
    if (key == QLatin1String("copyName")) return copy(m.dnsName);
    if (key == QLatin1String("use")) return emit sheetWanted(QStringLiteral("Use %1 for a Server").arg(m.name), QStringLiteral("Its Tailscale address is then used whenever the server's home address doesn't answer."), QStringLiteral("use"), m.key());
    if (key == QLatin1String("console")) {
        if (server.isEmpty()) return;
        if (server != m_store.current()) m_server.use(server);
        return emit consoleWanted();
    }
    if (key == QLatin1String("approve")) return m_net.setAuthorized(m.id, true, told(QStringLiteral("%1 may join the network.").arg(m.name)));
    if (key == QLatin1String("end")) return sure(ts::askEndSignIn(m, kPhone), [this, m] { m_net.endSignIn(m.id, told(QStringLiteral("%1 is signed out.").arg(m.name))); });
    if (key == QLatin1String("remove")) return sure(ts::askRemove(m, server, kPhone), [this, m] { m_net.removeMachine(m.id, told(QStringLiteral("%1 is removed from Tailscale.").arg(m.name))); });
    Form f;
    f.yes = QStringLiteral("Save");
    if (key == QLatin1String("rename")) {
        const QString end = m.dnsName.section(QLatin1Char('.'), 1);
        f.title = QStringLiteral("Rename %1").arg(m.name);
        f.text = QStringLiteral("The name changes in the whole network at once. Links with the old name stop working; the address stays.");
        f.yes = QStringLiteral("Rename");
        f.done = QStringLiteral("%1 has its new name.").arg(m.name);
        f.fields << textField("name", QStringLiteral("Name"), m.name, QString(), end.isEmpty() ? QString() : QStringLiteral("Reached as <name>.%1").arg(end));
        f.problem = [m](const QVariantMap& v) {
            const QString bad = ts::nameProblem(textOf(v, "name"));
            return bad.isEmpty() && textOf(v, "name") == m.name ? QStringLiteral("That's its name already.") : bad;
        };
        f.work = [this, m](const QVariantMap& v, Tailnet::Done done) { m_net.renameMachine(m.id, textOf(v, "name"), done); };
    } else if (key == QLatin1String("routes")) {
        const QStringList all = ts::routesOffered(m);
        const bool exit = m.offersExitNode() || m.isExitNode();
        f.title = QStringLiteral("Routes of %1").arg(m.name);
        f.text = all.isEmpty() ? QStringLiteral("It offers no networks. On the machine: tailscale set --advertise-routes=192.168.1.0/24")
                               : QStringLiteral("Networks your other machines reach through it:");
        f.done = QStringLiteral("The routes of %1 are saved.").arg(m.name);
        for (const QString& r : all) f.fields << switchField(r, r, m.enabledRoutes.contains(r), m.advertisedRoutes.contains(r) ? QString() : QStringLiteral("Not offered by the machine now"));
        f.fields << switchField(QStringLiteral("exit"), QStringLiteral("Use as Exit Node"), m.isExitNode(),
                                exit ? QStringLiteral("As an exit node, your other machines may send all of their internet traffic through it.")
                                     : QStringLiteral("It doesn't offer to be an exit node. On the machine: tailscale set --advertise-exit-node"), !exit);
        f.problem = [all, exit](const QVariantMap&) { return all.isEmpty() && !exit ? QStringLiteral("The machine offers nothing to allow.") : QString(); };
        f.work = [this, m, all](const QVariantMap& v, Tailnet::Done done) {
            QStringList on;
            for (const QString& r : all)
                if (v.value(r).toBool()) on << r;
            if (onOf(v, "exit")) on << ts::kExitV4 << ts::kExitV6;
            m_net.setRoutes(m.id, on, done);
        };
    } else if (key == QLatin1String("tags")) {
        f.title = QStringLiteral("Tags of %1").arg(m.name);
        f.text = QStringLiteral("A tagged machine belongs to its tags instead of to you: the access rules for the tag count, and its sign-in never ends. Each tag has to be in the access rules "
                                "first, under tagOwners. A machine can't go back to having no tags here: sign in on it again for that.");
        f.done = QStringLiteral("The tags of %1 are saved.").arg(m.name);
        f.fields << textField("tags", QStringLiteral("Tags"), ts::withoutPrefix(m.tags, "tag:"), QStringLiteral("server, media"));
        f.problem = [m](const QVariantMap& v) {
            const QStringList t = ts::tagList(textOf(v, "tags"));
            if (t.isEmpty()) return QStringLiteral("Type at least one tag.");
            const QString bad = ts::tagProblem(t);
            return bad.isEmpty() && t == m.tags ? QStringLiteral("Those are its tags already.") : bad;
        };
        f.work = [this, m](const QVariantMap& v, Tailnet::Done done) { m_net.setTags(m.id, ts::tagList(textOf(v, "tags")), done); };
    } else if (key == QLatin1String("address")) {
        f.title = QStringLiteral("Address of %1").arg(m.name);
        f.text = QStringLiteral("An address between 100.64.0.0 and 100.127.255.255 that no other machine has. Everything connected to it now is cut off, and whatever has the old address needs the new one.");
        f.yes = QStringLiteral("Change");
        f.done = QStringLiteral("%1 has its new address.").arg(m.name);
        f.fields << textField("ip", QStringLiteral("IPv4 Address"), m.ip, QStringLiteral("100.101.102.103"));
        f.problem = [m](const QVariantMap& v) {
            const QString bad = ts::addressProblem(textOf(v, "ip"));
            return bad.isEmpty() && textOf(v, "ip") == m.ip ? QStringLiteral("That's its address already.") : bad;
        };
        f.work = [this, m](const QVariantMap& v, Tailnet::Done done) { m_net.setAddress(m.id, textOf(v, "ip"), done); };
    } else if (key == QLatin1String("share")) {
        f.title = QStringLiteral("Share %1").arg(m.name);
        f.text = QStringLiteral("Makes a link for one person. Whoever opens it can reach %1 from their own Tailscale network, and nothing else of yours. The link works once.").arg(m.name);
        f.yes = QStringLiteral("Make the Link");
        f.done = QStringLiteral("The link for %1 is made.").arg(m.name);
        f.fields << switchField(QStringLiteral("exit"), QStringLiteral("Also as an Exit Node"), false, m.isExitNode() ? QString() : QStringLiteral("It isn't an exit node."), !m.isExitNode());
        f.work = [this, m](const QVariantMap& v, Tailnet::Done done) { m_net.shareMachine(m.id, onOf(v, "exit"), done); };
        f.after = [this, m](const QString& link) { once(QStringLiteral("Share %1").arg(m.name), QStringLiteral("Send this link to the person who should reach %1. It works once.").arg(m.name), link); };
    } else {
        return;
    }
    open(f);
}

void PhoneTailscale::actUser(const QString& id, const QString& key)
{
    ts::User u;
    for (const ts::User& one : m_net.users())
        if (one.id == id) u = one;
    if (u.id.isEmpty()) return;
    const QString name = u.shown();
    if (key == QLatin1String("copy")) copy(u.login);
    else if (key == QLatin1String("role")) emit sheetWanted(QStringLiteral("Role of %1").arg(name), QString(), QStringLiteral("role"), id);
    else if (key == QLatin1String("approve")) m_net.userAction(id, "approve", told(QStringLiteral("%1 may join.").arg(name)));
    else if (key == QLatin1String("restore")) m_net.userAction(id, "restore", told(QStringLiteral("%1 is back in the network.").arg(name)));
    else if (key == QLatin1String("suspend")) sure(ts::askSuspend(u), [this, id, name] { m_net.userAction(id, "suspend", told(QStringLiteral("%1 is suspended.").arg(name))); });
    else if (key == QLatin1String("remove")) sure(ts::askRemove(u), [this, id, name] { m_net.userAction(id, "delete", told(QStringLiteral("%1 is removed.").arg(name))); });
}

void PhoneTailscale::actService(const QString& name, const QString& key)
{
    ts::Service s;
    for (const ts::Service& one : m_net.services())
        if (one.name == name) s = one;
    if (s.name.isEmpty()) return;
    if (key == QLatin1String("copy")) copy(s.addresses.value(0));
    else if (key == QLatin1String("copyName")) copy(QString(s.name).remove(QLatin1String("svc:")));
    else if (key == QLatin1String("change")) openServiceForm(s);
    else if (key == QLatin1String("remove")) sure(ts::askRemove(s), [this, s] { m_net.removeService(s.name, told(QStringLiteral("%1 is removed.").arg(s.shown()))); });
}

// ---------------------------------------------------------------------------------------------------------------
// Forms

void PhoneTailscale::openServiceForm(const ts::Service& s)
{
    const bool fresh = s.name.isEmpty();
    Form f;
    f.title = fresh ? QStringLiteral("Add a Service") : QStringLiteral("Change %1").arg(s.shown());
    f.text = QStringLiteral("A service has a name and an address of its own, whichever machine runs it. Then, on that machine: tailscale serve --service=svc:<name> <port>");
    f.yes = fresh ? QStringLiteral("Add") : QStringLiteral("Save");
    f.done = fresh ? QStringLiteral("The service is added.") : QStringLiteral("The service is saved.");
    f.fields << textField("name", QStringLiteral("Name"), QString(s.name).remove(QLatin1String("svc:")), QStringLiteral("jellyfin"))
             << textField("label", QStringLiteral("Shown As"), s.label, QStringLiteral("Optional: Jellyfin"))
             << textField("ports", QStringLiteral("Ports"), ts::withoutPrefix(s.ports, "tcp:"), QStringLiteral("443, 8096"))
             << textField("tags", QStringLiteral("Tags"), ts::withoutPrefix(s.tags, "tag:"), QStringLiteral("Optional: media"))
             << textField("comment", QStringLiteral("Comment"), s.comment, QStringLiteral("Optional"));
    f.problem = [this, old = s.name](const QVariantMap& v) {
        QString bad = ts::serviceNameProblem(textOf(v, "name"), old, m_net.services());
        if (bad.isEmpty()) bad = ts::portProblem(textOf(v, "ports"));
        return bad.isEmpty() ? ts::tagProblem(ts::tagList(textOf(v, "tags"))) : bad;
    };
    f.work = [this, s](const QVariantMap& v, Tailnet::Done done) {
        ts::Service n = s;
        n.name = QStringLiteral("svc:") + textOf(v, "name").toLower();
        n.label = textOf(v, "label").left(64);
        n.ports = ts::portList(textOf(v, "ports"));
        n.tags = ts::tagList(textOf(v, "tags"));
        n.comment = textOf(v, "comment");
        m_net.saveService(s.name, n, done);
    };
    open(f);
}

void PhoneTailscale::openInvite()
{
    if (!m_net.isPersonal()) return emit said(QStringLiteral("Tailscale lets only an access token invite people, not a trust credential."));
    Form f;
    f.title = QStringLiteral("Invite Someone");
    f.text = QStringLiteral("They join your network with their own sign-in, and reach what the access rules allow. With no email address you get a link to pass on. To let somebody reach one "
                            "machine only, share that machine instead.");
    f.yes = QStringLiteral("Invite");
    f.done = QStringLiteral("The invite is made.");
    QList<QPair<QString, QString>> roles;
    for (const auto& r : ts::roles())
        if (r.first != QLatin1String("owner")) roles << r;
    f.fields << textField("email", QStringLiteral("Email"), QString(), QStringLiteral("Optional: an email address")) << choiceField("role", QStringLiteral("Role"), QStringLiteral("member"), roles);
    f.problem = [](const QVariantMap& v) {
        const QString t = textOf(v, "email");
        return t.isEmpty() || (t.contains(QLatin1Char('@')) && !t.contains(QLatin1Char(' '))) ? QString() : QStringLiteral("That isn't an email address.");
    };
    f.work = [this](const QVariantMap& v, Tailnet::Done done) { m_net.inviteUser(textOf(v, "email"), textOf(v, "role"), done); };
    f.after = [this](const QString& link) {
        if (!link.isEmpty()) once(QStringLiteral("Invite Someone"), QStringLiteral("Send this link to the person. It's in the list as invited until they have joined."), link);
    };
    open(f);
}

void PhoneTailscale::openMakeKey()
{
    Form f;
    f.title = QStringLiteral("Make an Auth Key");
    f.text = QStringLiteral("Signs a machine in without a browser: tailscale up --auth-key=<the key>. Whoever has the key can add a machine to your network while it works.");
    f.yes = QStringLiteral("Make the Key");
    f.done = QStringLiteral("The auth key is made.");
    f.fields << textField("what", QStringLiteral("Description"), QString(), QStringLiteral("Optional: what it's for"))
             << numberField("days", QStringLiteral("Works For (Days)"), 1, QStringLiteral("1 to 90"))
             << textField("tags", QStringLiteral("Tags"), QString(), m_net.isPersonal() ? QStringLiteral("Optional: server") : QStringLiteral("server"))
             << switchField(QStringLiteral("again"), QStringLiteral("Works More Than Once"), false)
             << switchField(QStringLiteral("brief"), QStringLiteral("Its Machines Are Removed When They Go Offline"), false)
             << switchField(QStringLiteral("ready"), QStringLiteral("Its Machines Need No Approval"), true);
    f.problem = [](const QVariantMap& v) {
        bool ok = false;
        const int n = textOf(v, "days").toInt(&ok);
        return !ok || n < 1 || n > 90 ? QStringLiteral("Type a number of days from 1 to 90.") : ts::tagProblem(ts::tagList(textOf(v, "tags")));
    };
    f.work = [this](const QVariantMap& v, Tailnet::Done done) {
        m_net.makeAuthKey(textOf(v, "what"), textOf(v, "days").toInt(), onOf(v, "again"), onOf(v, "brief"), onOf(v, "ready"), ts::tagList(textOf(v, "tags")), done);
    };
    f.after = [this](const QString& key) { once(QStringLiteral("Your New Auth Key"), QStringLiteral("Copy it now: Tailscale shows it only this once. On the new machine: tailscale up --auth-key=<the key>"), key); };
    open(f);
}

void PhoneTailscale::openWebhook()
{
    Form f;
    f.title = QStringLiteral("Add a Webhook");
    f.text = QStringLiteral("Tailscale sends a message to this address when something happens in your network.");
    f.yes = QStringLiteral("Add");
    f.done = QStringLiteral("The webhook is added.");
    f.fields << textField("url", QStringLiteral("Address"), QString(), QStringLiteral("https://example.org/hook")) << choiceField("kind", QStringLiteral("Written For"), QString(), ts::webhookKinds());
    for (int i = 0; i < ts::eventGroups().size(); ++i) f.fields << switchField(QString::number(i), ts::eventGroups().at(i).title, ts::eventGroups().at(i).usual);
    auto events = [](const QVariantMap& v) {
        QStringList l;
        for (int i = 0; i < ts::eventGroups().size(); ++i)
            if (v.value(QString::number(i)).toBool()) l << ts::eventGroups().at(i).events;
        return l;
    };
    f.problem = [events](const QVariantMap& v) {
        const QString bad = ts::webhookProblem(textOf(v, "url"));
        return !bad.isEmpty() ? bad : events(v).isEmpty() ? QStringLiteral("Turn at least one on.") : QString();
    };
    f.work = [this, events](const QVariantMap& v, Tailnet::Done done) { m_net.addWebhook(textOf(v, "url"), textOf(v, "kind"), events(v), done); };
    f.after = [this](const QString& secret) {
        if (!secret.isEmpty())
            once(QStringLiteral("The Webhook's Secret"), QStringLiteral("A program can tell with it that a message really comes from Tailscale. It's shown only this once; Discord and Slack don't need it."), secret);
    };
    open(f);
}

void PhoneTailscale::open(Form f)
{
    ++m_formRound;
    m_form = std::move(f);
    m_formBusy = false;
    m_formError.clear();
    emit formChanged();
    emit formStateChanged();
    emit formOpened();
}

QVariantMap PhoneTailscale::form() const
{
    return {{QStringLiteral("title"), m_form.title}, {QStringLiteral("text"), m_form.text}, {QStringLiteral("yes"), m_form.yes}, {QStringLiteral("fields"), m_form.fields}};
}

QString PhoneTailscale::formProblem(const QVariantMap& values) const { return m_form.problem ? m_form.problem(values) : QString(); }

void PhoneTailscale::submitForm(const QVariantMap& values)
{
    if (m_formBusy || !m_form.work || !formProblem(values).isEmpty()) return;
    m_formBusy = true;
    m_formError.clear();
    emit formStateChanged();
    m_form.work(values, [this, round = m_formRound, done = m_form.done, after = m_form.after](bool ok, const QString& text) {
        // Another form is open by now: this one's end is only said.
        if (round != m_formRound) return emit said(ok ? done : text);
        m_formBusy = false;
        m_formError = ok ? QString() : text.isEmpty() ? QStringLiteral("That didn't work.") : text;
        emit formStateChanged();
        if (!ok) return;
        emit formDone();
        emit said(done);
        if (after) after(text);
    });
}

// ---------------------------------------------------------------------------------------------------------------

void PhoneTailscale::showSample()
{
    m_sample = m_started = true;
    core::TailscaleStatus here;
    here.ok = true;
    here.state = QStringLiteral("Running");
    here.suffix = QStringLiteral("example.ts.net");
    here.self.ip = QStringLiteral("100.101.5.20");
    m_net.showSample(QStringLiteral("tskey-api-") + QStringLiteral("kSample1"), sampleTailnet());     // (in one piece, scanners take it for a real key)
    m_net.setHere(here);
}
