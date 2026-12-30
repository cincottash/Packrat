#include "TailscaleWords.h"

#include "Format.h"

#include <QHostAddress>
#include <QLocale>
#include <QRegularExpression>
#include <QUrl>
#include <algorithm>

namespace core::ts {

const QString kTheirs = QStringLiteral("It belongs to somebody else's network, which shares it with you.");
const QString kOptionUnknown = QStringLiteral("Tailscale leaves this one out of its answer: the plan or the key doesn't include it.");

namespace {

QStringList words(const QString& text)
{
    static const QRegularExpression gap(QStringLiteral("[,\\s]+"));
    return text.split(gap, Qt::SkipEmptyParts);
}

QString machines(int n) { return fmt::countOf(n, QStringLiteral("machine"), QStringLiteral("machines")); }

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// What's typed

QStringList tagList(const QString& text)
{
    QStringList out;
    for (QString t : words(text)) {
        if (!t.startsWith(QLatin1String("tag:"))) t.prepend(QStringLiteral("tag:"));
        if (!out.contains(t)) out << t;
    }
    return out;
}

QString tagProblem(const QStringList& tags)
{
    static const QRegularExpression ok(QStringLiteral("^tag:[A-Za-z][A-Za-z0-9-]*$"));
    for (const QString& t : tags)
        if (!ok.match(t).hasMatch()) return QStringLiteral("\"%1\" isn't a tag: only letters, digits and dashes, a letter first.").arg(QString(t).remove(QLatin1String("tag:")));
    return {};
}

QStringList portList(const QString& text)
{
    QStringList out;
    for (const QString& p : words(text)) {
        const QString full = p.startsWith(QLatin1String("tcp:")) ? p : QStringLiteral("tcp:") + p;
        if (!out.contains(full)) out << full;
    }
    return out;
}

QString portProblem(const QString& text)
{
    const QStringList list = portList(text);
    if (list.isEmpty()) return QStringLiteral("Type at least one port.");
    for (const QString& p : list) {
        bool ok = false;
        const int n = p.mid(4).toInt(&ok);
        if (!ok || n < 1 || n > 65535) return QStringLiteral("\"%1\" isn't a port.").arg(p.mid(4));
    }
    return {};
}

QString addressProblem(const QString& text)
{
    const QHostAddress a(text);
    if (a.protocol() == QAbstractSocket::IPv4Protocol && a.isInSubnet(QHostAddress::parseSubnet(QStringLiteral("100.64.0.0/10")))) return {};
    return QStringLiteral("Type an address between 100.64.0.0 and 100.127.255.255.");
}

QString resolverProblem(const QString& text)
{
    if (!QHostAddress(text).isNull()) return {};
    const QUrl u(text);
    if (u.scheme() == QLatin1String("https") && !u.host().isEmpty()) return {};
    return QStringLiteral("Type an address, such as 192.168.1.1, or one that starts with https://.");
}

QString domainProblem(const QString& text)
{
    static const QRegularExpression ok(QStringLiteral("^([A-Za-z0-9_]([A-Za-z0-9_-]*[A-Za-z0-9_])?\\.)*[A-Za-z0-9_]([A-Za-z0-9_-]*[A-Za-z0-9_])?\\.?$"));
    return ok.match(text).hasMatch() ? QString() : QStringLiteral("Type a domain, such as example.org.");
}

QString serviceNameProblem(const QString& name, const QString& old, const QList<Service>& all)
{
    if (const QString bad = nameProblem(name); !bad.isEmpty()) return bad;
    const QString full = QStringLiteral("svc:") + name.toLower();
    if (full == old) return {};
    const bool there = std::any_of(all.begin(), all.end(), [&full](const Service& s) { return s.name == full; });
    return there ? QStringLiteral("There's a service with that name already.") : QString();
}
QString webhookProblem(const QString& url)
{
    const QUrl u(url);
    return u.scheme() == QLatin1String("https") && !u.host().isEmpty() ? QString() : QStringLiteral("Type an address that starts with https://.");
}

QString withoutPrefix(const QStringList& list, const char* prefix)
{
    const QLatin1String p(prefix);
    QStringList out;
    for (const QString& s : list) out << (s.startsWith(p) ? s.mid(p.size()) : s);
    return out.join(QStringLiteral(", "));
}

// ---------------------------------------------------------------------------------------------------------------
// DNS

void addResolver(QList<Resolver>& list, const QString& address)
{
    for (const Resolver& r : list)
        if (r.address == address) return;
    list << Resolver{address, false};
}

void addSplit(Dns& dns, const QString& domain, const QString& address)
{
    for (auto& s : dns.split)
        if (s.first.compare(domain, Qt::CaseInsensitive) == 0) return addResolver(s.second, address);
    dns.split << qMakePair(domain, QList<Resolver>{{address, false}});
}

QString splitText(const QPair<QString, QList<Resolver>>& one)
{
    QStringList to;
    for (const Resolver& r : one.second) to << r.address;
    return QStringLiteral("%1 → %2").arg(one.first, to.isEmpty() ? QStringLiteral("asked like all others") : to.join(QStringLiteral(", ")));
}

const QList<KnownResolver>& knownResolvers()
{
    static const QList<KnownResolver> all{{QStringLiteral("Cloudflare"), {QStringLiteral("1.1.1.1"), QStringLiteral("1.0.0.1")}},
                                          {QStringLiteral("Google"), {QStringLiteral("8.8.8.8"), QStringLiteral("8.8.4.4")}},
                                          {QStringLiteral("Quad9"), {QStringLiteral("9.9.9.9"), QStringLiteral("149.112.112.112")}}};
    return all;
}

QString resolverName(const QString& address)
{
    for (const KnownResolver& k : knownResolvers())
        if (k.addresses.contains(address)) return k.name;
    return {};
}

// ---------------------------------------------------------------------------------------------------------------
// A machine

QList<QPair<QString, QString>> facts(const Machine& m, const QString& usedFor, bool all)
{
    QList<QPair<QString, QString>> f;
    auto add = [&f](const char* k, const QString& v) {
        if (!v.isEmpty()) f << qMakePair(QString::fromLatin1(k), v);
    };
    add("Status", m.statusText());
    if (!m.self) add("Way There", !m.direct.isEmpty() ? QStringLiteral("Direct") : !m.relay.isEmpty() && m.online ? QStringLiteral("Not used right now") : QString());
    add("Address", m.ip);
    add("IPv6", m.ip6);
    add("Name", m.dnsName);
    if (all && m.hostname != m.name) add("Computer Name", m.hostname);
    add("System", m.system);
    add("Tailscale", m.version.isEmpty() ? QString() : m.version + (m.updateAvailable ? QStringLiteral(", update available") : QString()));
    if (m.expired()) add("Sign-In Ended", m.keyEndText());
    else add("Sign-In Ends", m.keyKnown || m.expires.isValid() ? m.keyText() : QString());
    add("Added", all ? fmt::moment(m.created) : fmt::when(m.created));
    if (all) add("Last Seen", m.online ? QStringLiteral("Now") : fmt::moment(m.lastSeen));
    add("Owner", m.tags.isEmpty() ? m.user : m.tags.join(QStringLiteral(", ")));
    if (m.keyKnown) {
        add("Tailscale SSH", m.sshOn ? QStringLiteral("On") : QStringLiteral("Off"));
        add("Routes", m.routesText());
    }
    if (all && m.keyKnown) {
        add("Incoming Connections", m.blocksIncoming ? QStringLiteral("Not allowed") : QStringLiteral("Allowed"));
        if (!m.authorized) add("Approval", QStringLiteral("Waiting"));
        if (m.ephemeral) add("Ephemeral", QStringLiteral("Removed when it goes offline"));
        add("ID", m.id);
    }
    add("Used For", usedFor);
    return f;
}

QString neverText(const Machine& m)
{
    if (m.keyNeverExpires) return QStringLiteral("It stays signed in for good. Right for a server that nobody sits at.");
    if (m.expired()) return QStringLiteral("Its sign-in has ended: sign in to Tailscale on it again.");
    return m.expires.isValid() ? QStringLiteral("Off: somebody has to sign in on it again by %1.").arg(m.keyText()) : QString();
}

QStringList routesOffered(const Machine& m)
{
    QStringList all = m.subnetRoutes();
    for (const QString& r : m.enabledRoutes)
        if (r != kExitV4 && r != kExitV6 && !all.contains(r)) all << r;
    return all;
}

// ---------------------------------------------------------------------------------------------------------------
// Questions

Ask askRemove(const Machine& m, const QString& server, const QString& self)
{
    QString text = QStringLiteral("After that, %1 can't reach your other machines, and they can't reach it. Nothing on the machine itself is deleted. To have it back, sign in to "
                                  "Tailscale on it again.").arg(m.name);
    if (m.self) text += QStringLiteral("\n\nIt's %1: away from home it loses the way to your server.").arg(self);
    if (!server.isEmpty()) text += QStringLiteral("\n\nIt's the way to %1 when you aren't at home: that stops working too.").arg(server);
    return {QStringLiteral("Remove %1 From Tailscale?").arg(m.name), text, QStringLiteral("Remove")};
}

Ask askEndSignIn(const Machine& m, const QString& self)
{
    return {QStringLiteral("End %1's Sign-In?").arg(m.name),
            QStringLiteral("%1 drops out of the network at once and stays out until somebody signs in to Tailscale on it again.%2")
                .arg(m.name, m.self ? QStringLiteral(" It's %1.").arg(self) : QString()),
            QStringLiteral("End Sign-In")};
}

Ask askSuspend(const User& u)
{
    return {QStringLiteral("Suspend %1?").arg(u.shown()), QStringLiteral("Their machines drop out of the network at once. Restore brings them back."), QStringLiteral("Suspend")};
}

Ask askRemove(const User& u)
{
    return {QStringLiteral("Remove %1 From Your Network?").arg(u.shown()),
            u.devices == 1 ? QStringLiteral("Their machine is removed too. Nothing on the machine itself is deleted. To come back they need a new invite.")
            : u.devices > 1 ? QStringLiteral("Their %1 are removed too. Nothing on the machines themselves is deleted. To come back they need a new invite.").arg(machines(u.devices))
                            : QStringLiteral("They have no machines in it. To come back they need a new invite."),
            QStringLiteral("Remove")};
}

Ask askRemove(const Service& s)
{
    return {QStringLiteral("Remove %1?").arg(s.shown()), QStringLiteral("Its name and address stop working in your network. The machines that ran it stay as they are."), QStringLiteral("Remove")};
}

Ask askRemove(const Key& k, bool own)
{
    return {QStringLiteral("Remove This Key?"),
            own ? QStringLiteral("It's the one this app uses: nothing here works any more until you connect with another.")
                : QStringLiteral("%1 stops working at once. Machines that signed in with it stay in the network.").arg(k.shown()),
            QStringLiteral("Remove")};
}

Ask askRemove(const Webhook& w)
{
    return {QStringLiteral("Remove the Webhook?"), QStringLiteral("Tailscale sends nothing to %1 any more.").arg(w.host()), QStringLiteral("Remove")};
}

// ---------------------------------------------------------------------------------------------------------------
// The settings

const QList<Option>& options()
{
    static const QList<Option> all{
        {"Machines", "devicesApprovalOn", "feature_settings", QStringLiteral("New Machines Need Approval"),
         QStringLiteral("A machine that signs in can reach nothing until you approve it."), {}},
        {"Machines", "devicesAutoUpdatesOn", "feature_settings", QStringLiteral("Machines Update Tailscale by Themselves"),
         QStringLiteral("For machines added from now on. Each machine can still say otherwise."), {}},
        {"Users", "usersApprovalOn", "feature_settings", QStringLiteral("New Users Need Approval"),
         QStringLiteral("Somebody who joins can reach nothing until you approve them."), {}},
        {"Users", "usersRoleAllowedToJoinExternalTailnets", "feature_settings", QStringLiteral("Users May Join Other Networks"), QString(),
         {{QStringLiteral("none"), QStringLiteral("Nobody")}, {QStringLiteral("admin"), QStringLiteral("Admins Only")}, {QStringLiteral("member"), QStringLiteral("Everybody")}}},
        {"Network", "routeSelection", "feature_settings", QStringLiteral("When Several Machines Offer the Same Route"), QString(),
         {{QStringLiteral("active-passive-failover"), QStringLiteral("The First, the Others When It Fails")},
          {QStringLiteral("regional-routing"), QStringLiteral("The Nearest")},
          {QStringLiteral("regional-routing-failover"), QStringLiteral("The Nearest, With Another When It Fails")},
          {QStringLiteral("magicroute"), QStringLiteral("Tailscale Picks (MagicRoute)")}}},
        {"Network", "networkFlowLoggingOn", "logs:network", QStringLiteral("Record Who Connects to Whom"),
         QStringLiteral("Network flow logs. Only some of Tailscale's plans have them."), {}},
        {"Network", "postureIdentityCollectionOn", "feature_settings", QStringLiteral("Collect Machines' Serial Numbers"),
         QStringLiteral("For rules that let in known machines only."), {}}};
    return all;
}

// ---------------------------------------------------------------------------------------------------------------
// Webhooks

const QList<EventGroup>& eventGroups()
{
    static const QList<EventGroup> all{
        {QStringLiteral("Machines Added, Approved and Removed"),
         {QStringLiteral("nodeCreated"), QStringLiteral("nodeNeedsApproval"), QStringLiteral("nodeApproved"), QStringLiteral("nodeDeleted")}, true},
        {QStringLiteral("A Sign-In Ends Tomorrow, or Has Ended"), {QStringLiteral("nodeKeyExpiringInOneDay"), QStringLiteral("nodeKeyExpired")}, true},
        {QStringLiteral("Users Added, Changed and Removed"),
         {QStringLiteral("userCreated"), QStringLiteral("userNeedsApproval"), QStringLiteral("userApproved"), QStringLiteral("userSuspended"), QStringLiteral("userRestored"),
          QStringLiteral("userDeleted"), QStringLiteral("userRoleUpdated")}, false},
        {QStringLiteral("The Access Rules Change"), {QStringLiteral("policyUpdate")}, false},
        {QStringLiteral("A Route or Exit Node Is Set Up Wrong"), {QStringLiteral("subnetIPForwardingNotEnabled"), QStringLiteral("exitNodeIPForwardingNotEnabled")}, false}};
    return all;
}

QString eventsText(const QStringList& events)
{
    QStringList about;
    for (const EventGroup& g : eventGroups())
        if (std::any_of(g.events.begin(), g.events.end(), [&events](const QString& e) { return events.contains(e); })) about << g.title;
    return about.isEmpty() ? fmt::countOf(events.size(), QStringLiteral("Kind of Event"), QStringLiteral("Kinds of Events")) : about.join(QStringLiteral("; "));
}

QList<QPair<QString, QString>> webhookKinds()
{
    return {{QString(), QStringLiteral("Any Program")},
            {QStringLiteral("discord"), QStringLiteral("Discord")},
            {QStringLiteral("slack"), QStringLiteral("Slack")},
            {QStringLiteral("mattermost"), QStringLiteral("Mattermost")},
            {QStringLiteral("googlechat"), QStringLiteral("Google Chat")}};
}

// ---------------------------------------------------------------------------------------------------------------
// The key this app is given

const QList<KeyKind>& keyKinds()
{
    static const QList<KeyKind> all{
        {QStringLiteral("Look and Change"),
         QStringLiteral("Also renames and removes machines, lets a sign-in never end, and changes DNS, users, rules and settings. The key runs out after 90 days at most; you're told in time."),
         {QStringLiteral("Open the website: the Keys page of its settings."), QStringLiteral("Under API access tokens, choose Generate access token."),
          QStringLiteral("Give it a name (Packrat) and 90 days, then copy it.")},
         "settings/keys", QStringLiteral("Open the Keys Page"), QStringLiteral("tskey-api-")},
        {QStringLiteral("Look Only"), QStringLiteral("Shows everything and changes nothing. This key never runs out."),
         {QStringLiteral("Open the website: the Trust credentials page of its settings."), QStringLiteral("Choose Credential, then OAuth."),
          QStringLiteral("Tick Read beside All, then Generate credential."), QStringLiteral("Copy the client secret.")},
         "settings/trust-credentials", QStringLiteral("Open the Trust Credentials Page"), QStringLiteral("tskey-client-")}};
    return all;
}

}  // namespace core::ts
