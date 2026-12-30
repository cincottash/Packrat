// What the PC app and the phone app both say and check about a Tailscale network: a machine's facts, the question before
// something is taken away, the network's settings, and what's typed into a box.
#pragma once

#include "Tailscale.h"

namespace core::ts {

// ---- What's typed ---- (each ...Problem: empty when it's fine)
QStringList tagList(const QString& text);                // "server, tag:media" -> tag:server, tag:media
QString tagProblem(const QStringList& tags);
QStringList portList(const QString& text);               // "443, 8096" -> tcp:443, tcp:8096
QString portProblem(const QString& text);
QString addressProblem(const QString& text);             // a machine's own address in the network
QString resolverProblem(const QString& text);            // an address, or DNS over HTTPS ("https://dns.nextdns.io/abc")
QString domainProblem(const QString& text);
QString webhookProblem(const QString& url);
// name: as typed, "jellyfin"; old: the one that is changed, empty for a new one. Saved under a name that exists, it would
// take that one's place.
QString serviceNameProblem(const QString& name, const QString& old, const QList<Service>& all);
QString withoutPrefix(const QStringList& list, const char* prefix);    // tag:server, tag:media -> "server, media"

// ---- Changes to the DNS settings ----
void addResolver(QList<Resolver>& list, const QString& address);
void addSplit(Dns& dns, const QString& domain, const QString& address);
QString splitText(const QPair<QString, QList<Resolver>>& one);         // "home.example.org → 192.168.1.1"
struct KnownResolver {
    QString name;
    QStringList addresses;
};
const QList<KnownResolver>& knownResolvers();
QString resolverName(const QString& address);                          // "Cloudflare", or nothing

// ---- A machine ----
// usedFor: "Media Server in Packrat". all: also what's rarely wanted.
QList<QPair<QString, QString>> facts(const Machine& m, const QString& usedFor, bool all);
QString neverText(const Machine& m);                     // what its Sign-In Never Ends switch means right now
extern const QString kTheirs;                            // why a machine shared by somebody else can't be changed
// Every network it offers or is allowed to offer, without the exit node's two
QStringList routesOffered(const Machine& m);

// ---- Questions before something ends ----
struct Ask {
    QString title, text, yes;
};
// server: the app's server that is reached through it. self: "this computer", "this phone".
Ask askRemove(const Machine& m, const QString& server, const QString& self);
Ask askEndSignIn(const Machine& m, const QString& self);
Ask askSuspend(const User& u);
Ask askRemove(const User& u);
Ask askRemove(const Service& s);
Ask askRemove(const Key& k, bool own);                   // own: the one this app uses
Ask askRemove(const Webhook& w);

// ---- The network's settings, as they are on their page ----
struct Option {
    const char* group;                                   // "Machines", "Users", "Network"
    const char *name, *scope;                            // in the API, and what a key needs for changing it
    QString title, about;
    QList<QPair<QString, QString>> choices;              // key, shown; none: it's on or off
};
const QList<Option>& options();
extern const QString kOptionUnknown;                     // why one can't be shown

// ---- Webhooks ----
struct EventGroup {
    QString title;
    QStringList events;
    bool usual;                                          // ticked at first
};
const QList<EventGroup>& eventGroups();
QString eventsText(const QStringList& events);           // what a webhook tells about: the groups' titles
QList<QPair<QString, QString>> webhookKinds();           // key, shown

// ---- The key this app is given ----
struct KeyKind {
    QString title, about;
    QStringList steps;
    const char* page;                                    // of Tailscale's website
    QString button;
    QString begins;                                      // what a key of this kind starts with
};
const QList<KeyKind>& keyKinds();                        // Look and Change, Look Only

}  // namespace core::ts
