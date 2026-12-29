#include "TailnetSample.h"

#include <QJsonArray>
#include <QJsonDocument>

QHash<int, QByteArray> sampleTailnet()
{
    auto day = [](int days) { return QDateTime::currentDateTimeUtc().addDays(days).toString(Qt::ISODate); };
    auto machine = [&](const char* id, const char* name, const char* os, const char* distro, const char* release, const char* version, const char* ip, bool on, int seen, int expires) {
        QJsonObject o{{QStringLiteral("nodeId"), QLatin1String(id)}, {QStringLiteral("name"), QStringLiteral("%1.example.ts.net").arg(QLatin1String(name))}, {QStringLiteral("hostname"), QLatin1String(name)},
                      {QStringLiteral("addresses"), QJsonArray{QLatin1String(ip), QStringLiteral("fd7a:115c:a1e0::%1").arg(QLatin1String(id))}}, {QStringLiteral("os"), QLatin1String(os)},
                      {QStringLiteral("clientVersion"), QLatin1String(version)}, {QStringLiteral("user"), QStringLiteral("sam@example.com")}, {QStringLiteral("created"), day(-71)},
                      {QStringLiteral("lastSeen"), day(seen)}, {QStringLiteral("expires"), day(expires)}, {QStringLiteral("connectedToControl"), on}, {QStringLiteral("authorized"), true}};
        if (*distro) o[QStringLiteral("distro")] = QJsonObject{{QStringLiteral("name"), QLatin1String(distro)}, {QStringLiteral("version"), QLatin1String(release)}};
        return o;
    };
    QJsonObject old = machine("7", "old-phone", "android", "", "", "1.94.2", "100.101.5.9", false, -260, -80);
    old[QStringLiteral("updateAvailable")] = true;
    QJsonObject nas = machine("9", "nas", "linux", "debian", "13", "1.106.6", "100.101.5.30", true, 0, 150);
    nas[QStringLiteral("advertisedRoutes")] = QJsonArray{QStringLiteral("192.168.1.0/24"), QStringLiteral("0.0.0.0/0"), QStringLiteral("::/0")};
    nas[QStringLiteral("enabledRoutes")] = QJsonArray{QStringLiteral("0.0.0.0/0"), QStringLiteral("::/0")};
    auto json = [](const QString& name, const QJsonArray& a) { return QJsonDocument(QJsonObject{{name, a}}).toJson(QJsonDocument::Compact); };
    QHash<int, QByteArray> parts;
    parts[Tailnet::Machines] = json(QStringLiteral("devices"), {machine("5", "gaming-pc", "windows", "", "", "1.106.6", "100.101.5.11", true, 0, 120),
                                                                machine("6", "media", "linux", "ubuntu", "24.04", "1.106.6", "100.101.5.12", true, 0, 180),
                                                                machine("8", "my-phone", "android", "", "", "1.106.7", "100.101.5.20", true, 0, 170), old, nas});
    parts[Tailnet::Users] = json(QStringLiteral("users"),
                                 {QJsonObject{{QStringLiteral("id"), QStringLiteral("u1")}, {QStringLiteral("displayName"), QStringLiteral("Sam Example")}, {QStringLiteral("loginName"), QStringLiteral("sam@example.com")},
                                              {QStringLiteral("role"), QStringLiteral("owner")}, {QStringLiteral("status"), QStringLiteral("active")}, {QStringLiteral("type"), QStringLiteral("member")},
                                              {QStringLiteral("deviceCount"), 5}, {QStringLiteral("created"), day(-71)}, {QStringLiteral("currentlyConnected"), true}}});
    parts[Tailnet::Services] = json(QStringLiteral("vipServices"),
                                    {QJsonObject{{QStringLiteral("name"), QStringLiteral("svc:jellyfin")}, {QStringLiteral("displayName"), QStringLiteral("Jellyfin")}, {QStringLiteral("addrs"), QJsonArray{QStringLiteral("100.101.5.80")}},
                                                 {QStringLiteral("ports"), QJsonArray{QStringLiteral("tcp:443")}}, {QStringLiteral("tags"), QJsonArray{QStringLiteral("tag:media")}},
                                                 {QStringLiteral("comment"), QStringLiteral("Films and shows for everybody")}}});
    parts[Tailnet::Dns] = R"({"nameservers":[{"address":"1.1.1.1"},{"address":"9.9.9.9"}],"splitDNS":{"home.example.org":[{"address":"192.168.1.1"}]},"searchPaths":["example.org"],"preferences":{"magicDNS":true,"overrideLocalDNS":true}})";
    parts[Tailnet::Rules] = "// Everybody may reach everything of theirs.\n{\n\t\"grants\": [\n\t\t{\"src\": [\"*\"], \"dst\": [\"*\"], \"ip\": [\"*\"]},\n\t],\n\n\t// Tailscale SSH: to your own machines, asked again now and then.\n\t\"ssh\": [\n\t\t{\n\t\t\t\"action\": \"check\",\n\t\t\t\"src\": [\"autogroup:member\"],\n\t\t\t\"dst\": [\"autogroup:self\"],\n\t\t\t\"users\": [\"autogroup:nonroot\", \"root\"],\n\t\t},\n\t],\n}\n";
    auto change = [&](int days, const char* action, const char* type, const char* name, const char* property) {
        return QJsonObject{{QStringLiteral("eventTime"), day(days)}, {QStringLiteral("action"), QLatin1String(action)}, {QStringLiteral("origin"), QStringLiteral("ADMIN_CONSOLE")},
                           {QStringLiteral("actor"), QJsonObject{{QStringLiteral("displayName"), QStringLiteral("Sam Example")}, {QStringLiteral("loginName"), QStringLiteral("sam@example.com")}}},
                           {QStringLiteral("target"), QJsonObject{{QStringLiteral("type"), QLatin1String(type)}, {QStringLiteral("name"), QLatin1String(name)}, {QStringLiteral("property"), QLatin1String(property)}}}};
    };
    parts[Tailnet::Log] = json(QStringLiteral("logs"), {change(-1, "UPDATE", "NODE", "media.example.ts.net", "KEY_EXPIRY_TIME"), change(-2, "CREATE", "NODE", "my-phone.example.ts.net", ""), change(-6, "UPDATE", "TAILNET", "example.com", "ACL")});
    parts[Tailnet::Options] = R"({"devicesApprovalOn":false,"devicesAutoUpdatesOn":true,"devicesKeyDurationDays":180,"usersApprovalOn":true,"usersRoleAllowedToJoinExternalTailnets":"admin","networkFlowLoggingOn":false,"routeSelection":"active-passive-failover","postureIdentityCollectionOn":false,"httpsEnabled":true})";
    parts[Tailnet::Keys] = json(QStringLiteral("keys"), {QJsonObject{{QStringLiteral("id"), QStringLiteral("kSample1")}, {QStringLiteral("keyType"), QStringLiteral("api")}, {QStringLiteral("description"), QStringLiteral(APP_NAME)},
                                                                     {QStringLiteral("created"), day(-5)}, {QStringLiteral("expires"), day(85)}}});
    parts[Tailnet::Webhooks] = json(QStringLiteral("webhooks"), {});
    parts[Tailnet::Invites] = "[]";
    return parts;
}
