// A Tailscale network ("tailnet") as its website shows it: machines, users, DNS, services, keys, the change log and the
// settings, read from Tailscale's API (api.tailscale.com) and from a computer's own `tailscale status`. Only the reading
// and the wording here; the talking is in app/Tailnet, which the PC app and the phone app share.
#pragma once

#include "Services.h"

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QUrl>

namespace core::ts {

struct Machine {
    QString id;                      // what a change is asked for with; empty: no key, only seen from this computer
    QString name;                    // "media"
    QString dnsName;                 // "media.tail1234.ts.net"
    QString hostname;                // what the machine calls itself
    QString ip, ip6;
    QString os;                      // "linux", "windows", "android"...
    QString system;                  // "Ubuntu 24.04", "Windows", "Android"
    QString version;                 // Tailscale's, "1.106.6"
    QString user;                    // who signed it in
    QStringList tags;
    QDateTime created, lastSeen, expires;
    bool online = false;
    bool self = false;               // this computer (or this phone)
    bool updateAvailable = false;
    bool keyNeverExpires = false;
    bool keyKnown = false;           // the two about the key come from the API (without a key they aren't known for all)
    bool authorized = true;
    bool external = false;           // shared into this tailnet by someone else
    bool blocksIncoming = false;
    bool ephemeral = false;
    bool sshOn = false;
    QStringList advertisedRoutes, enabledRoutes;
    QString direct;                  // the way there from here: a direct address, or ...
    QString relay;                   // ... the relay's name

    bool expired(const QDateTime& now = QDateTime::currentDateTimeUtc()) const;
    bool expiresSoon(const QDateTime& now = QDateTime::currentDateTimeUtc()) const;    // within 30 days
    bool offersExitNode() const;     // it offers to be the way to the internet
    bool isExitNode() const;         // ... and may
    QStringList subnetRoutes() const;                   // the advertised ones without the exit node's two
    QStringList routesToReview() const;                 // offered and not allowed yet
    bool needsAttention(const QDateTime& now = QDateTime::currentDateTimeUtc()) const;
    QString statusText(const QDateTime& now = QDateTime::currentDateTime()) const;     // "Connected", "Seen Apr 9"
    QString keyText(const QDateTime& now = QDateTime::currentDateTime()) const;        // "June 27, 2027", "Never", "Ended April 9"
    QString keyEndText() const;                         // the day alone
    QString routesText() const;                         // "None", "192.168.1.0/24, exit node"
    bool isAt(const QString& address) const;            // it's reached by this address or name
    QString key() const { return !id.isEmpty() ? id : !ip.isEmpty() ? ip : name; }      // what a list knows it by
};
const QString kExitV4 = QStringLiteral("0.0.0.0/0");
const QString kExitV6 = QStringLiteral("::/0");

QList<Machine> parseMachines(const QByteArray& json);
QList<Machine> fromStatus(const TailscaleStatus& s);
// The API's machines with what only this computer knows (which one it is, the way there); without any from the API: the
// computer's own list.
QList<Machine> merged(QList<Machine> api, const TailscaleStatus& here);
// The small labels beside a machine's name. server: the app's server that is reached through it, if any.
struct Chip {
    QString text, tone;              // tone: info, ok, warn, idle
};
QList<Chip> chips(const Machine& m, const QString& server, const QString& selfText, const QDateTime& now = QDateTime::currentDateTime());
void sortMachines(QList<Machine>& list);                // this one, then the connected ones, then the others, by name
QString systemName(const QString& os, const QString& distro = QString(), const QString& distroVersion = QString());

struct User {
    QString id, name, login, role, status, type;
    int devices = 0;
    bool online = false;
    QDateTime created, lastSeen;
    QString shown() const { return name.isEmpty() ? login : name; }
    QString roleText() const;        // "Owner", "Network Admin"
    QString statusText() const;      // "Active", "Waiting for Approval"
};
QList<User> parseUsers(const QByteArray& json);
QList<QPair<QString, QString>> roles();                 // key, shown

struct Invite {
    QString id, email, role, url;
    QDateTime sent;
};
QList<Invite> parseInvites(const QByteArray& json);

struct Resolver {
    QString address;
    bool withExitNode = false;
};
struct Dns {
    QList<Resolver> nameservers;
    QList<QPair<QString, QList<Resolver>>> split;       // a domain and who is asked about it
    QStringList searchPaths;
    bool magicDns = false;
    bool overrideLocal = false;
    QByteArray toJson() const;       // the whole of it, as Tailscale takes it back
};
bool parseDns(const QByteArray& json, Dns* out);

struct Service {
    QString name;                    // "svc:media"
    QString label;                   // its display name
    QStringList addresses, ports, tags;
    QString comment;
    QString shown() const { return label.isEmpty() ? QString(name).remove(QLatin1String("svc:")) : label; }
    QByteArray toJson() const;
};
QList<Service> parseServices(const QByteArray& json);

struct Key {
    QString id, kind, description;   // kind: auth, api, client, federated
    QDateTime created, expires;
    bool reusable = false, ephemeral = false, preapproved = false, invalid = false;
    QStringList tags, scopes;
    QString secret;                  // only in the answer to making one
    QString kindText() const;        // "Auth Key", "Access Token"
    QString traits() const;          // "Reusable, pre-approved", "all:read"
    QString shown() const;           // "Auth Key "laptops""
    bool over() const;               // it doesn't work any more
};
Key parseKey(const QJsonObject& o);
QList<Key> parseKeys(const QByteArray& json);

struct LogEntry {
    QDateTime time;
    QString who, what, on, details, where;   // "Sam", "Turned off the key expiry", "media", "on to off", "on the website"
    QString detailText() const;      // "On to off (on the website)"
};
QList<LogEntry> parseLog(const QByteArray& json);       // the newest first

struct Webhook {
    QString id, url, provider;
    QStringList events;
    // Without what follows the host: in a webhook's address that's as good as a password.
    QString host() const { return QUrl(url).host(); }
};
QList<Webhook> parseWebhooks(const QByteArray& json);

// The "message" of an answer that said no, or nothing.
QString message(const QByteArray& json);
// What `tailscale ping` found out: "Direct, 2 ms (192.168.1.20)", "Through the relay in New York (nyc), 31 ms"; empty: no answer.
QString pingText(const QString& output);
// A name Tailscale takes: letters, digits and "-", at most 63, no "-" at either end. Empty: fine.
QString nameProblem(const QString& name);

}  // namespace core::ts
