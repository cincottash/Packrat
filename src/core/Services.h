// What the Torrents and Network pages read from other programs and services: qBittorrent's Web API, ExpressVPN's
// expressvpnctl, Tailscale's tailscale, and Nginx Proxy Manager's API. Only the reading here; the talking is in the
// pages.
#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

namespace core {

struct QbtTorrent {
    QString hash, name, state, savePath, contentPath, category;
    qint64 size = 0, downloaded = 0, dlSpeed = 0, upSpeed = 0, eta = -1;
    double progress = 0, ratio = 0;
    int seeds = 0, peers = 0;
    QDateTime added;
    bool knowsFiles = false;    // the engine told which files aren't complete ...
    QStringList unfinished;     // ... these (absolute); else it is all of contentPath until isDone()
    bool isPaused() const;      // stopped or paused, in qBittorrent 4 or 5
    bool isDone() const { return progress >= 1.0; }
    QString stateText() const;  // plain words: "Downloading", "Seeding", "Paused", "Stalled"...
};
QList<QbtTorrent> parseQbtTorrents(const QByteArray& json);
// "v5.0.3" -> 5
int qbtMajorVersion(const QString& version);

// What can't be a name at DuckDNS, in words; empty: fine. Several with commas. checked: only asked where it points, so any
// address of the user's own will do ("home.example.org"); else DuckDNS is told, which knows only its own names.
QString duckNameProblem(const QString& names, bool checked);

struct TailscaleDevice {
    QString name, dnsName, ip, os;
    bool online = false;
    QDateTime lastSeen;
    QString id, ip6, user;      // user: who signed it in
    QStringList tags;
    QDateTime created, keyExpires;
    QString direct, relay;      // the way there from here: a direct address, or a relay's name
    bool exitNode = false;      // it may be the way to the internet for the others ...
    bool exitNodeUsed = false;  // ... and is this computer's now
};
struct TailscaleStatus {
    bool ok = false;
    QString version;            // "1.106.6"
    QString network;            // whose tailnet it is, "sam@example.com"
    QString suffix;             // its names' end, "tail1234.ts.net"
    QString state;              // "Running", "Stopped", "NeedsLogin"...
    TailscaleDevice self;
    QList<TailscaleDevice> peers;
    QString error;
};
TailscaleStatus parseTailscaleStatus(const QByteArray& json);

struct ProxyHost {
    QStringList domains;
    QString forwardTo;          // "http://192.168.1.20:8096"
    bool enabled = true;
    bool ssl = false;
    QDateTime certificateExpires;
};
QList<ProxyHost> parseNpmProxyHosts(const QByteArray& json);

}  // namespace core
