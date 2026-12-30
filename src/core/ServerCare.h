// What a look at the server shows (drive space, how long it has been up, Jellyfin), and its services: Docker's
// containers and the usual systemd services, with starting, stopping, restarting and their logs. Shell commands to run
// over SSH and their output read back; no GUI, no network here. Also the code the phone app scans to add a server.
#pragma once

#include "Ssh.h"

#include <QDateTime>
#include <QList>
#include <QString>

namespace core::care {

struct Status {
    QString diskFree, diskSize, diskUsed, mount;   // "3.1T", "7.3T", "58%", "/srv/media"; empty: unknown
    int usedPercent = -1;
    QString up;                                    // "up 3 weeks, 2 days"
    QString jellyfin;                              // "running", "running in Docker (Up 3 weeks)", "inactive"; empty: not found
    bool jellyfinRuns = false;
};
QString statusCommand(const QString& mediaFolder);  // empty: the main drive
Status parseStatus(const QString& output);

struct Service {
    QString name;               // what the commands take: "jellyfin", "nginx-proxy-manager"
    bool docker = false;        // a container (else a systemd service)
    bool running = false;
    QString state;              // plain words: "Running, 3 weeks", "Stopped", "Restarting"
    QString image;              // a container's image
    QDateTime since;            // a systemd service: running since then
    QString title() const;      // shown: "Nginx Proxy Manager"
};
QString servicesCommand();
QList<Service> parseServices(const QString& output);   // running ones first, then by name

enum class Action { Start, Stop, Restart };
QString actionCommand(const Service& s, Action a);
QString logCommand(const Service& s, int lines);
// What a failed action means: administrator rights missing, or the server's own words.
QString actionError(const Service& s, const QString& stderrText);
// The service a config file belongs to, if it's plain from its path or name (else an empty name).
Service serviceForFile(const QString& path, const QList<Service>& services);

// After a docker-compose.yml (or the .env beside it) was saved: Docker makes the containers in its folder again with the
// new settings. A restart alone would go on with the old ones.
bool isComposeFile(const QString& path);
QString composeApplyCommand(const QString& path);

// The server's own place in Tailscale's network: prints `tailscale status --json`, or NONE when it has no Tailscale
// (core::parseTailscaleStatus reads it). And the internet address of the network it's in, for DuckDNS.
QString tailscaleCommand();
QString tailscalePingCommand(const QString& address);      // asks a machine of the network; core::ts::pingText reads the answer
QString publicAddressCommand();

// Add to Phone: a server's settings as a link in a QR code. No password and no key in it; the fingerprint of the
// server's key, so the phone knows the server without a question.
QString toPhoneCode(const SshProfile& p, const QString& fingerprint);
bool fromPhoneCode(const QString& code, SshProfile* p);

}  // namespace core::care
