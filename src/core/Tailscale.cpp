#include "Tailscale.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QRegularExpression>

#include <algorithm>

namespace core::ts {

namespace {

QString str(const QJsonObject& o, const char* k) { return o.value(QLatin1String(k)).toString(); }
bool flag(const QJsonObject& o, const char* k) { return o.value(QLatin1String(k)).toBool(); }

QStringList list(const QJsonValue& v)
{
    QStringList out;
    for (const QJsonValue& x : v.toArray()) out << x.toString();
    return out;
}
QStringList list(const QJsonObject& o, const char* k) { return list(o.value(QLatin1String(k))); }

QDateTime when(const QString& text)
{
    const QDateTime t = QDateTime::fromString(text, Qt::ISODateWithMs);
    return t.isValid() && t.date().year() > 2000 ? t : QDateTime();   // "0001-01-01" means never
}
QDateTime when(const QJsonObject& o, const char* k) { return when(str(o, k)); }

QJsonArray items(const QByteArray& json, const char* key)
{
    const QJsonDocument d = QJsonDocument::fromJson(json);
    return d.isArray() ? d.array() : d.object().value(QLatin1String(key)).toArray();
}

// A day the way the system writes it: in English with the month's name ("June 27, 2027", "27 June 2027" outside the US;
// brief: "Jun 27", with no year), in another language in its short form.
QString dayText(const QDate& d, bool brief)
{
    const QLocale l = QLocale::system();
    if (l.language() != QLocale::English) return l.toString(d, QLocale::ShortFormat);
    const bool us = l.territory() == QLocale::UnitedStates;
    return l.toString(d, brief ? (us ? QStringLiteral("MMM d") : QStringLiteral("d MMM")) : (us ? QStringLiteral("MMMM d, yyyy") : QStringLiteral("d MMMM yyyy")));
}

QString titled(QString s)
{
    s.replace(QLatin1Char('_'), QLatin1Char(' ')).replace(QLatin1Char('-'), QLatin1Char(' '));
    s = s.toLower();
    bool start = true;
    for (QChar& c : s) {
        if (start && c.isLetter()) c = c.toUpper();
        start = c == QLatin1Char(' ');
    }
    return s;
}

QJsonObject resolver(const Resolver& r)
{
    return {{QStringLiteral("address"), r.address}, {QStringLiteral("useWithExitNode"), r.withExitNode}};
}
QList<Resolver> resolvers(const QJsonValue& v)
{
    QList<Resolver> out;
    for (const QJsonValue& x : v.toArray()) {
        const QJsonObject o = x.toObject();
        if (const QString a = str(o, "address"); !a.isEmpty()) out << Resolver{a, flag(o, "useWithExitNode")};
    }
    return out;
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Machines

bool Machine::expired(const QDateTime& now) const { return !keyNeverExpires && expires.isValid() && expires <= now; }
bool Machine::expiresSoon(const QDateTime& now) const { return !keyNeverExpires && expires.isValid() && expires > now && now.daysTo(expires) < 30; }
bool Machine::offersExitNode() const { return advertisedRoutes.contains(kExitV4) || advertisedRoutes.contains(kExitV6); }
bool Machine::isExitNode() const { return enabledRoutes.contains(kExitV4) || enabledRoutes.contains(kExitV6); }

QStringList Machine::subnetRoutes() const
{
    QStringList out;
    for (const QString& r : advertisedRoutes)
        if (r != kExitV4 && r != kExitV6) out << r;
    return out;
}

QStringList Machine::routesToReview() const
{
    QStringList out;
    for (const QString& r : subnetRoutes())
        if (!enabledRoutes.contains(r)) out << r;
    if (offersExitNode() && !isExitNode()) out << QStringLiteral("exit node");
    return out;
}

bool Machine::needsAttention(const QDateTime& now) const
{
    return expired(now) || expiresSoon(now) || !authorized || updateAvailable || !routesToReview().isEmpty();
}

QString Machine::statusText(const QDateTime& now) const
{
    if (online) return QStringLiteral("Connected");
    if (!lastSeen.isValid()) return QStringLiteral("Not Connected");
    const QDateTime t = lastSeen.toLocalTime();
    if (t.date() == now.date()) return QStringLiteral("Seen %1").arg(QLocale::system().toString(t.time(), QLocale::ShortFormat));
    return QStringLiteral("Seen %1").arg(dayText(t.date(), t.date().year() == now.date().year()));
}

QString Machine::keyEndText() const { return expires.isValid() ? dayText(expires.toLocalTime().date(), false) : QString(); }

QString Machine::keyText(const QDateTime& now) const
{
    if (keyNeverExpires) return QStringLiteral("Never");
    if (!expires.isValid()) return QStringLiteral("Not Known");
    const QString text = keyEndText();
    return expired(now.toUTC()) ? QStringLiteral("Ended %1").arg(text) : text;
}

QString Machine::routesText() const
{
    QStringList on;
    for (const QString& r : enabledRoutes)
        if (r != kExitV4 && r != kExitV6) on << r;
    if (isExitNode()) on << QStringLiteral("exit node");
    const qsizetype waiting = routesToReview().size();
    if (on.isEmpty()) return waiting ? QStringLiteral("%1 waiting").arg(waiting) : QStringLiteral("None");
    return on.join(QStringLiteral(", ")) + (waiting ? QStringLiteral(", %1 waiting").arg(waiting) : QString());
}

bool Machine::isAt(const QString& address) const
{
    return !address.isEmpty() && (address == ip || address == ip6 || (!dnsName.isEmpty() && address.compare(dnsName, Qt::CaseInsensitive) == 0));
}

QList<Chip> chips(const Machine& m, const QString& server, const QString& selfText, const QDateTime& now)
{
    QList<Chip> out;
    if (m.self) out << Chip{selfText, QStringLiteral("info")};
    if (!server.isEmpty()) out << Chip{server, QStringLiteral("ok")};
    if (!m.authorized) out << Chip{QStringLiteral("Waiting for Approval"), QStringLiteral("warn")};
    if (m.expired(now.toUTC())) out << Chip{QStringLiteral("Sign-In Ended %1").arg(dayText(m.expires.toLocalTime().date(), true)), QStringLiteral("warn")};
    else if (m.expiresSoon(now.toUTC())) out << Chip{QStringLiteral("Sign-In Ends %1").arg(dayText(m.expires.toLocalTime().date(), true)), QStringLiteral("warn")};
    if (!m.routesToReview().isEmpty()) out << Chip{QStringLiteral("Routes to Review"), QStringLiteral("warn")};
    if (m.updateAvailable) out << Chip{QStringLiteral("Update Available"), QStringLiteral("idle")};
    if (m.isExitNode()) out << Chip{QStringLiteral("Exit Node"), QStringLiteral("idle")};
    if (m.external) out << Chip{QStringLiteral("Shared With You"), QStringLiteral("idle")};
    if (m.ephemeral) out << Chip{QStringLiteral("Ephemeral"), QStringLiteral("idle")};
    for (const QString& t : m.tags) out << Chip{t, QStringLiteral("idle")};
    return out;
}

QString systemName(const QString& os, const QString& distro, const QString& distroVersion)
{
    if (!distro.isEmpty()) {
        QString d = distro;
        d[0] = d.at(0).toUpper();
        return distroVersion.isEmpty() ? d : d + QLatin1Char(' ') + distroVersion;
    }
    static const QHash<QString, QString> known{{QStringLiteral("linux"), QStringLiteral("Linux")}, {QStringLiteral("windows"), QStringLiteral("Windows")},
                                               {QStringLiteral("android"), QStringLiteral("Android")}, {QStringLiteral("macos"), QStringLiteral("macOS")},
                                               {QStringLiteral("ios"), QStringLiteral("iOS")}, {QStringLiteral("ipados"), QStringLiteral("iPadOS")},
                                               {QStringLiteral("tvos"), QStringLiteral("tvOS")}, {QStringLiteral("freebsd"), QStringLiteral("FreeBSD")},
                                               {QStringLiteral("openbsd"), QStringLiteral("OpenBSD")}};
    return known.value(os.toLower(), os);
}

QList<Machine> parseMachines(const QByteArray& json)
{
    QList<Machine> out;
    for (const QJsonValue& v : items(json, "devices")) {
        const QJsonObject o = v.toObject();
        Machine m;
        m.id = str(o, "nodeId");
        if (m.id.isEmpty()) m.id = str(o, "id");
        m.dnsName = str(o, "name");
        m.hostname = str(o, "hostname");
        m.name = m.dnsName.section(QLatin1Char('.'), 0, 0);
        if (m.name.isEmpty()) m.name = m.hostname;
        for (const QString& a : list(o, "addresses")) (a.contains(QLatin1Char(':')) ? m.ip6 : m.ip) = a;
        m.os = str(o, "os");
        const QJsonObject distro = o.value(QLatin1String("distro")).toObject();
        m.system = systemName(m.os, str(distro, "name"), str(distro, "version"));
        m.version = str(o, "clientVersion");
        if (m.version.startsWith(QLatin1Char('v'))) m.version.remove(0, 1);
        m.version = m.version.section(QLatin1Char('-'), 0, 0);   // without the build's own part, "1.106.6-t0c1..."
        m.user = str(o, "user");
        m.tags = list(o, "tags");
        m.created = when(o, "created");
        m.lastSeen = when(o, "lastSeen");
        m.expires = when(o, "expires");
        m.online = flag(o, "connectedToControl");
        m.updateAvailable = flag(o, "updateAvailable");
        m.keyNeverExpires = flag(o, "keyExpiryDisabled");
        m.keyKnown = true;
        m.authorized = o.value(QLatin1String("authorized")).toBool(true);
        m.external = flag(o, "isExternal");
        m.blocksIncoming = flag(o, "blocksIncomingConnections");
        m.ephemeral = flag(o, "isEphemeral");
        m.sshOn = flag(o, "sshEnabled");
        m.advertisedRoutes = list(o, "advertisedRoutes");
        m.enabledRoutes = list(o, "enabledRoutes");
        out << m;
    }
    sortMachines(out);
    return out;
}

// This computer is connected when its own Tailscale says so: the website goes on calling it connected for a while.
static void asHere(Machine& m, const TailscaleStatus& s)
{
    m.online = s.state == QLatin1String("Running");
    if (!m.online) m.lastSeen = {};
}

static Machine machine(const TailscaleDevice& d, bool self, const TailscaleStatus& s)
{
    Machine m;
    m.name = d.name;
    m.dnsName = d.dnsName;
    m.hostname = d.name;
    m.ip = d.ip;
    m.ip6 = d.ip6;
    m.os = d.os;
    m.system = systemName(d.os);
    m.user = d.user;
    m.tags = d.tags;
    m.created = d.created;
    m.lastSeen = d.lastSeen;
    m.expires = d.keyExpires;
    m.online = d.online;
    m.self = self;
    if (self) asHere(m, s);
    m.direct = d.direct;
    m.relay = d.relay;
    if (d.exitNode) m.advertisedRoutes = m.enabledRoutes = {kExitV4, kExitV6};
    return m;
}

QList<Machine> fromStatus(const TailscaleStatus& s)
{
    QList<Machine> out;
    if (!s.ok) return out;
    if (!s.self.ip.isEmpty()) {
        Machine me = machine(s.self, true, s);
        me.version = s.version;
        out << me;
    }
    for (const TailscaleDevice& d : s.peers) out << machine(d, false, s);
    sortMachines(out);
    return out;
}

QList<Machine> merged(QList<Machine> api, const TailscaleStatus& here)
{
    if (api.isEmpty()) return fromStatus(here);
    for (Machine& m : api) {
        const TailscaleDevice* same = nullptr;
        auto fits = [&m](const TailscaleDevice& d) { return (!d.id.isEmpty() && d.id == m.id) || (!d.ip.isEmpty() && d.ip == m.ip); };
        m.self = here.ok && fits(here.self);
        if (m.self) {
            same = &here.self;
            asHere(m, here);
        }
        for (const TailscaleDevice& d : here.peers)
            if (!same && fits(d)) same = &d;
        if (!same) continue;
        m.direct = same->direct;
        m.relay = same->relay;
    }
    sortMachines(api);
    return api;
}

void sortMachines(QList<Machine>& list)
{
    std::stable_sort(list.begin(), list.end(), [](const Machine& a, const Machine& b) {
        if (a.self != b.self) return a.self;
        if (a.online != b.online) return a.online;
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
}

// ---------------------------------------------------------------------------------------------------------------
// Users

QList<QPair<QString, QString>> roles()
{
    return {{QStringLiteral("member"), QStringLiteral("Member")},
            {QStringLiteral("admin"), QStringLiteral("Admin")},
            {QStringLiteral("it-admin"), QStringLiteral("IT Admin")},
            {QStringLiteral("network-admin"), QStringLiteral("Network Admin")},
            {QStringLiteral("billing-admin"), QStringLiteral("Billing Admin")},
            {QStringLiteral("auditor"), QStringLiteral("Auditor")},
            {QStringLiteral("owner"), QStringLiteral("Owner")}};
}

QString User::roleText() const
{
    for (const auto& r : roles())
        if (r.first == role) return r.second;
    return titled(role);
}

QString User::statusText() const
{
    if (status == QLatin1String("needs-approval")) return QStringLiteral("Waiting for Approval");
    if (status == QLatin1String("over-billing-limit")) return QStringLiteral("Over the Plan's Limit");
    if (online) return QStringLiteral("Connected");
    return titled(status);
}

QList<User> parseUsers(const QByteArray& json)
{
    QList<User> out;
    for (const QJsonValue& v : items(json, "users")) {
        const QJsonObject o = v.toObject();
        User u;
        u.id = str(o, "id");
        u.login = str(o, "loginName");
        u.name = str(o, "displayName");
        if (u.name.isEmpty()) u.name = u.login;
        u.role = str(o, "role");
        u.status = str(o, "status");
        u.type = str(o, "type");
        u.devices = o.value(QLatin1String("deviceCount")).toInt();
        u.online = flag(o, "currentlyConnected");
        u.created = when(o, "created");
        u.lastSeen = when(o, "lastSeen");
        out << u;
    }
    std::stable_sort(out.begin(), out.end(), [](const User& a, const User& b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
    return out;
}

QList<Invite> parseInvites(const QByteArray& json)
{
    QList<Invite> out;
    for (const QJsonValue& v : items(json, "invites")) {
        const QJsonObject o = v.toObject();
        out << Invite{o.value(QLatin1String("id")).toVariant().toString(), str(o, "email"), str(o, "role"), str(o, "inviteUrl"), when(o, "lastEmailSentAt")};
    }
    return out;
}

// ---------------------------------------------------------------------------------------------------------------
// DNS

bool parseDns(const QByteArray& json, Dns* out)
{
    const QJsonDocument d = QJsonDocument::fromJson(json);
    if (!d.isObject()) return false;
    const QJsonObject o = d.object();
    Dns n;
    n.nameservers = resolvers(o.value(QLatin1String("nameservers")));
    const QJsonObject split = o.value(QLatin1String("splitDNS")).toObject();
    for (auto it = split.begin(); it != split.end(); ++it) n.split << qMakePair(it.key(), resolvers(it.value()));
    n.searchPaths = list(o, "searchPaths");
    const QJsonObject p = o.value(QLatin1String("preferences")).toObject();
    n.magicDns = flag(p, "magicDNS");
    n.overrideLocal = flag(p, "overrideLocalDNS");
    *out = n;
    return true;
}

QByteArray Dns::toJson() const
{
    QJsonArray ns;
    for (const Resolver& r : nameservers) ns << resolver(r);
    QJsonObject sp;
    for (const auto& s : split) {
        QJsonArray a;
        for (const Resolver& r : s.second) a << resolver(r);
        sp[s.first] = a.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(a);   // no server of its own: null, as it came
    }
    return QJsonDocument(QJsonObject{{QStringLiteral("nameservers"), ns}, {QStringLiteral("splitDNS"), sp},
                                     {QStringLiteral("searchPaths"), QJsonArray::fromStringList(searchPaths)},
                                     {QStringLiteral("preferences"), QJsonObject{{QStringLiteral("magicDNS"), magicDns}, {QStringLiteral("overrideLocalDNS"), overrideLocal}}}})
        .toJson(QJsonDocument::Compact);
}

// ---------------------------------------------------------------------------------------------------------------
// Services, keys, webhooks

QList<Service> parseServices(const QByteArray& json)
{
    QList<Service> out;
    for (const QJsonValue& v : items(json, "vipServices")) {
        const QJsonObject o = v.toObject();
        out << Service{str(o, "name"), str(o, "displayName"), list(o, "addrs"), list(o, "ports"), list(o, "tags"), str(o, "comment")};
    }
    std::stable_sort(out.begin(), out.end(), [](const Service& a, const Service& b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
    return out;
}

QByteArray Service::toJson() const
{
    QJsonObject o{{QStringLiteral("name"), name}, {QStringLiteral("displayName"), label}, {QStringLiteral("comment"), comment},
                  {QStringLiteral("ports"), QJsonArray::fromStringList(ports)}, {QStringLiteral("tags"), QJsonArray::fromStringList(tags)}};
    if (!addresses.isEmpty()) o[QStringLiteral("addrs")] = QJsonArray::fromStringList(addresses);
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

QString Key::kindText() const
{
    if (kind == QLatin1String("auth") || kind.isEmpty()) return QStringLiteral("Auth Key");
    if (kind == QLatin1String("api")) return QStringLiteral("Access Token");
    if (kind == QLatin1String("client")) return QStringLiteral("Trust Credential");
    if (kind == QLatin1String("federated")) return QStringLiteral("Federated Identity");
    return titled(kind);
}

QString Key::traits() const
{
    if (kind == QLatin1String("api")) return QStringLiteral("Everything its owner may");
    QStringList t;
    if (kind == QLatin1String("auth") || kind.isEmpty()) {
        t << (reusable ? QStringLiteral("Reusable") : QStringLiteral("One use"));
        if (ephemeral) t << QStringLiteral("ephemeral");
        if (preapproved) t << QStringLiteral("pre-approved");
    }
    t << scopes << tags;
    return t.join(QStringLiteral(", "));
}

Key parseKey(const QJsonObject& o)
{
    Key k;
    k.id = str(o, "id");
    k.kind = str(o, "keyType");
    k.description = str(o, "description");
    k.created = when(o, "created");
    k.expires = when(o, "expires");
    k.invalid = flag(o, "invalid");
    k.scopes = list(o, "scopes");
    k.tags = list(o, "tags");
    k.secret = str(o, "key");
    const QJsonObject create = o.value(QLatin1String("capabilities")).toObject().value(QLatin1String("devices")).toObject().value(QLatin1String("create")).toObject();
    k.reusable = flag(create, "reusable");
    k.ephemeral = flag(create, "ephemeral");
    k.preapproved = flag(create, "preauthorized");
    if (k.tags.isEmpty()) k.tags = list(create, "tags");
    return k;
}

QList<Key> parseKeys(const QByteArray& json)
{
    QList<Key> out;
    for (const QJsonValue& v : items(json, "keys")) out << parseKey(v.toObject());
    std::stable_sort(out.begin(), out.end(), [](const Key& a, const Key& b) { return a.created > b.created; });
    return out;
}

QList<Webhook> parseWebhooks(const QByteArray& json)
{
    QList<Webhook> out;
    for (const QJsonValue& v : items(json, "webhooks")) {
        const QJsonObject o = v.toObject();
        out << Webhook{str(o, "endpointId"), str(o, "endpointUrl"), str(o, "providerType"), list(o, "subscriptions")};
    }
    return out;
}

// ---------------------------------------------------------------------------------------------------------------
// The change log, in plain words

static QString thing(const QString& type)
{
    static const QHash<QString, QString> known{{QStringLiteral("NODE"), QStringLiteral("a machine")}, {QStringLiteral("TAILNET"), QStringLiteral("the network")},
                                               {QStringLiteral("USER"), QStringLiteral("a user")}, {QStringLiteral("API_KEY"), QStringLiteral("a key")},
                                               {QStringLiteral("INVITE"), QStringLiteral("an invite")}, {QStringLiteral("SHARE"), QStringLiteral("a shared machine")},
                                               {QStringLiteral("ADMIN_CONSOLE"), QStringLiteral("the website")}, {QStringLiteral("WEB_INTERFACE"), QStringLiteral("a web interface")},
                                               {QStringLiteral("WEBHOOK_ENDPOINT"), QStringLiteral("a webhook")}, {QStringLiteral("FAILED_REQUEST"), QStringLiteral("a request")}};
    return known.value(type, titled(type).toLower());
}

static QString property(const QString& p)
{
    static const QHash<QString, QString> known{{QStringLiteral("ACL"), QStringLiteral("the access rules")}, {QStringLiteral("ACL_TAGS"), QStringLiteral("the tags")},
                                               {QStringLiteral("ALLOWED_IPS"), QStringLiteral("the allowed routes")}, {QStringLiteral("AUTO_APPROVED_ROUTES"), QStringLiteral("the automatically allowed routes")},
                                               {QStringLiteral("DNS_CONFIG"), QStringLiteral("DNS")}, {QStringLiteral("HTTPS"), QStringLiteral("HTTPS certificates")},
                                               {QStringLiteral("MAGIC_DNS"), QStringLiteral("MagicDNS")}, {QStringLiteral("KEY_EXPIRY_TIME"), QStringLiteral("the sign-in's end")},
                                               {QStringLiteral("KEY_EXPIRY"), QStringLiteral("the sign-in's end")}, {QStringLiteral("MACHINE_NAME"), QStringLiteral("the name")},
                                               {QStringLiteral("MACHINE_AUTH_NEEDED"), QStringLiteral("device approval")}, {QStringLiteral("MACHINE_APPROVAL_NEEDED"), QStringLiteral("device approval")},
                                               {QStringLiteral("USER_APPROVAL_REQUIRED"), QStringLiteral("user approval")}, {QStringLiteral("MAX_KEY_DURATION"), QStringLiteral("how long a sign-in lasts")},
                                               {QStringLiteral("USER_ROLE"), QStringLiteral("the role")}, {QStringLiteral("EXIT_NODE"), QStringLiteral("the exit node")}};
    return known.value(p, QStringLiteral("the ") + titled(p).toLower());
}

static QString value(const QJsonValue& v)
{
    if (v.isBool()) return v.toBool() ? QStringLiteral("on") : QStringLiteral("off");
    if (v.isDouble()) return QLocale::c().toString(v.toDouble(), 'g', 12);
    if (v.isString()) {
        const QDateTime t = when(v.toString());
        return t.isValid() ? QLocale::system().toString(t.toLocalTime().date(), QLocale::ShortFormat) : v.toString();
    }
    if (v.isArray()) {
        QStringList l;
        for (const QJsonValue& x : v.toArray()) l << value(x);
        return l.join(QStringLiteral(", "));
    }
    return {};   // a whole object (the rules file, say) isn't read out
}

QList<LogEntry> parseLog(const QByteArray& json)
{
    static const QHash<QString, QString> did{
        {QStringLiteral("LOGIN"), QStringLiteral("Signed in")}, {QStringLiteral("LOGOUT"), QStringLiteral("Signed out")}, {QStringLiteral("CREATE"), QStringLiteral("Added")},
        {QStringLiteral("UPDATE"), QStringLiteral("Changed")}, {QStringLiteral("DELETE"), QStringLiteral("Removed")}, {QStringLiteral("CANCEL"), QStringLiteral("Cancelled")},
        {QStringLiteral("REVOKE"), QStringLiteral("Took back")}, {QStringLiteral("APPROVE"), QStringLiteral("Approved")}, {QStringLiteral("SUSPEND"), QStringLiteral("Suspended")},
        {QStringLiteral("RESTORE"), QStringLiteral("Restored")}, {QStringLiteral("ENABLE"), QStringLiteral("Turned on")}, {QStringLiteral("DISABLE"), QStringLiteral("Turned off")},
        {QStringLiteral("ACCEPT"), QStringLiteral("Accepted")}, {QStringLiteral("EXPIRED"), QStringLiteral("Ended")}, {QStringLiteral("INVITE"), QStringLiteral("Invited")},
        {QStringLiteral("JOIN"), QStringLiteral("Joined")}, {QStringLiteral("LEAVE"), QStringLiteral("Left")}, {QStringLiteral("RESEND"), QStringLiteral("Sent again")},
        {QStringLiteral("VERIFY"), QStringLiteral("Confirmed")}};
    static const QHash<QString, QString> from{
        {QStringLiteral("ADMIN_CONSOLE"), QStringLiteral("on the website")}, {QStringLiteral("CONFIG_API"), QStringLiteral("by a program")}, {QStringLiteral("CONTROL"), QStringLiteral("by Tailscale")},
        {QStringLiteral("IDENTITY_PROVIDER"), QStringLiteral("by the sign-in service")}, {QStringLiteral("NODE"), QStringLiteral("on the machine")},
        {QStringLiteral("SUPPORT_REQUEST"), QStringLiteral("by Tailscale's support")}, {QStringLiteral("STRIPE"), QStringLiteral("by the billing")}};
    QList<LogEntry> out;
    for (const QJsonValue& v : items(json, "logs")) {
        const QJsonObject o = v.toObject();
        const QJsonObject actor = o.value(QLatin1String("actor")).toObject(), target = o.value(QLatin1String("target")).toObject();
        const QString action = str(o, "action"), type = str(target, "type"), prop = str(target, "property");
        LogEntry e;
        e.time = when(o, "eventTime");
        e.who = str(actor, "displayName");
        if (e.who.isEmpty()) e.who = str(actor, "loginName");
        if (e.who.isEmpty()) e.who = titled(str(actor, "type"));
        const QString verb = did.value(action, titled(action));
        e.what = verb;
        if (!prop.isEmpty()) e.what += QLatin1Char(' ') + property(prop);
        else if (action != QLatin1String("LOGIN") && action != QLatin1String("LOGOUT")) e.what += QLatin1Char(' ') + thing(type);
        e.on = str(target, "name");
        if (type == QLatin1String("NODE")) e.on = e.on.section(QLatin1Char('.'), 0, 0);
        if (e.on.isEmpty() && type != QLatin1String("TAILNET")) e.on = str(target, "id");
        const QString before = value(o.value(QLatin1String("old"))), after = value(o.value(QLatin1String("new")));
        if (!before.isEmpty() && !after.isEmpty()) e.details = QStringLiteral("from %1 to %2").arg(before, after);
        else if (!after.isEmpty()) e.details = after;
        else if (!before.isEmpty()) e.details = QStringLiteral("Was %1").arg(before);
        if (e.details.size() > 200) e.details = e.details.left(199) + QStringLiteral("…");
        if (const QString more = str(o, "actionDetails"); !more.isEmpty()) e.details += (e.details.isEmpty() ? QString() : QStringLiteral(". ")) + more;
        if (const QString bad = str(o, "error"); !bad.isEmpty()) e.details = QStringLiteral("Failed: %1").arg(bad);
        e.where = from.value(str(o, "origin"), titled(str(o, "origin")));
        out << e;
    }
    std::stable_sort(out.begin(), out.end(), [](const LogEntry& a, const LogEntry& b) { return a.time > b.time; });
    return out;
}

// ---------------------------------------------------------------------------------------------------------------

QString Key::shown() const { return description.isEmpty() ? kindText() : QStringLiteral("%1 \"%2\"").arg(kindText(), description); }
bool Key::over() const { return invalid || (expires.isValid() && expires < QDateTime::currentDateTimeUtc()); }

QString LogEntry::detailText() const
{
    QString t = details.isEmpty() ? where : where.isEmpty() ? details : QStringLiteral("%1, %2").arg(details, where);
    if (!t.isEmpty()) t[0] = t.at(0).toUpper();
    return t;
}

QString message(const QByteArray& json)
{
    const QJsonDocument d = QJsonDocument::fromJson(json);
    if (!d.isObject()) return {};
    QString m = str(d.object(), "message");
    // What exactly is wrong with a rules file comes beside the message.
    for (const QJsonValue& v : d.object().value(QLatin1String("data")).toArray())
        for (const char* part : {"errors", "warnings"})
            for (const QJsonValue& x : v.toObject().value(QLatin1String(part)).toArray()) m += QLatin1Char('\n') + (x.isString() ? x.toString() : str(x.toObject(), "message"));
    return m.trimmed();
}

QString pingText(const QString& output)
{
    // pong from media (100.101.5.12) via 192.168.1.20:41641 in 2ms
    // pong from media (100.101.5.12) via DERP(nyc) in 31ms
    static const QRegularExpression re(QStringLiteral("pong from .* via (?:DERP\\(([^)]*)\\)|(peer-relay\\([^)]*\\)|\\S+)) in ([\\d.]+)(m?s)"));
    QString best;
    for (const QString& line : output.split(QLatin1Char('\n'))) {
        const auto m = re.match(line);
        if (!m.hasMatch()) continue;
        const double n = m.captured(3).toDouble() * (m.captured(4) == QLatin1String("s") ? 1000 : 1);
        const QString ms = QStringLiteral("%1 ms").arg(qMax(1, qRound(n)));
        if (!m.captured(1).isEmpty()) {
            best = QStringLiteral("Through a relay (%1), %2").arg(m.captured(1), ms);
        } else if (m.captured(2).startsWith(QLatin1String("peer-relay"))) {
            best = QStringLiteral("Through one of your machines, %1").arg(ms);
        } else {
            QString at = m.captured(2);
            at = at.startsWith(QLatin1Char('[')) ? at.mid(1).section(QLatin1Char(']'), 0, 0) : at.section(QLatin1Char(':'), 0, 0);
            best = QStringLiteral("Direct (%1), %2").arg(at, ms);
        }
    }
    return best;   // the last one: the first packets often go through a relay until the direct way is found
}

QString nameProblem(const QString& name)
{
    static const QRegularExpression ok(QStringLiteral("^[A-Za-z0-9]([A-Za-z0-9-]*[A-Za-z0-9])?$"));
    if (name.isEmpty()) return QStringLiteral("Type a name.");
    if (name.size() > 63) return QStringLiteral("At most 63 letters.");
    if (!ok.match(name).hasMatch()) return QStringLiteral("Only letters, digits and \"-\", with no \"-\" at the start or the end.");
    return {};
}

}  // namespace core::ts
