#include "ServerCare.h"

#include "ServerJob.h"

#include <QDate>
#include <QHash>
#include <QRegularExpression>
#include <QTimeZone>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>

namespace core::care {

QString statusCommand(const QString& mediaFolder)
{
    // One command for all of it; each part says nothing if its tool isn't there.
    return QStringLiteral(
               "echo DISK; df -hP %1 2>/dev/null | tail -n 1; echo UP; uptime -p 2>/dev/null; echo JF; "
               "(systemctl is-active jellyfin 2>/dev/null || docker ps --filter name=jellyfin --format '{{.Status}}' 2>/dev/null) | head -n 1")
        .arg(shellQuote(mediaFolder.isEmpty() ? QStringLiteral("/") : mediaFolder));
}

Status parseStatus(const QString& output)
{
    Status s;
    QString section;
    for (const QString& line : output.split(QLatin1Char('\n'))) {
        const QString l = line.trimmed();
        if (l == QLatin1String("DISK") || l == QLatin1String("UP") || l == QLatin1String("JF")) {
            section = l;
            continue;
        }
        if (l.isEmpty()) continue;
        if (section == QLatin1String("DISK")) {
            const QStringList f = l.split(QLatin1Char(' '), Qt::SkipEmptyParts);   // Filesystem Size Used Avail Use% Mounted
            if (f.size() < 6) continue;
            s.diskSize = f.at(1);
            s.diskFree = f.at(3);
            s.diskUsed = f.at(4);
            s.mount = QStringList(f.mid(5)).join(QLatin1Char(' '));
            bool ok = false;
            const int percent = QString(f.at(4)).remove(QLatin1Char('%')).toInt(&ok);
            s.usedPercent = ok ? qBound(0, percent, 100) : -1;
        } else if (section == QLatin1String("UP")) {
            s.up = l;
        } else if (section == QLatin1String("JF")) {
            // "inactive" from systemctl, then Docker's status: the last line that says something.
            if (l == QLatin1String("active")) {
                s.jellyfin = QStringLiteral("running");
                s.jellyfinRuns = true;
            } else if (l.startsWith(QLatin1String("Up"))) {
                s.jellyfin = QStringLiteral("running in Docker (%1)").arg(l);
                s.jellyfinRuns = true;
            } else if (s.jellyfin.isEmpty()) {
                s.jellyfin = l;
            }
        }
    }
    return s;
}

QString Service::title() const
{
    static const QHash<QString, QString> known{
        {QStringLiteral("jellyfin"), QStringLiteral("Jellyfin")},
        {QStringLiteral("nginx"), QStringLiteral("nginx")},
        {QStringLiteral("nginx-proxy-manager"), QStringLiteral("Nginx Proxy Manager")},
        {QStringLiteral("duckdns"), QStringLiteral("DuckDNS")},
        {QStringLiteral("qbittorrent"), QStringLiteral("qBittorrent")},
        {QStringLiteral("qbittorrent-nox"), QStringLiteral("qBittorrent")},
        {QStringLiteral("smbd"), QStringLiteral("Samba (Windows Shares)")},
        {QStringLiteral("tailscaled"), QStringLiteral("Tailscale")},
        {QStringLiteral("docker"), QStringLiteral("Docker")},
        {QStringLiteral("watchtower"), QStringLiteral("Watchtower")},
        {QStringLiteral("portainer"), QStringLiteral("Portainer")}};
    return known.value(name.toLower(), name);
}

QString servicesCommand()
{
    return QStringLiteral(
        "echo DOCKER; if command -v docker >/dev/null 2>&1; then "
        "docker ps -a --format '{{.Names}}\t{{.State}}\t{{.Status}}\t{{.Image}}' 2>&1; fi; "
        "echo SYSTEMD; if command -v systemctl >/dev/null 2>&1; then "
        "TZ=UTC systemctl show jellyfin nginx qbittorrent-nox smbd tailscaled docker "
        "-p Id -p LoadState -p ActiveState -p ActiveEnterTimestamp 2>/dev/null; fi; true");
}

QList<Service> parseServices(const QString& output)
{
    QList<Service> all;
    QString section;
    QHash<QString, QString> unit;
    auto endUnit = [&] {
        if (unit.value(QStringLiteral("LoadState")) == QLatin1String("loaded")) {
            Service s;
            s.name = unit.value(QStringLiteral("Id"));
            if (s.name.endsWith(QLatin1String(".service"))) s.name.chop(8);
            const QString active = unit.value(QStringLiteral("ActiveState"));
            s.running = active == QLatin1String("active");
            if (s.running) {
                // "Mon 2026-12-07 10:12:13 UTC" -> since when, by this device's clock (the server's may be in another time zone)
                const QStringList t = unit.value(QStringLiteral("ActiveEnterTimestamp")).split(QLatin1Char(' '), Qt::SkipEmptyParts);
                QDate since = t.size() >= 2 ? QDate::fromString(t.at(1), Qt::ISODate) : QDate();
                const QTime at = t.size() >= 3 ? QTime::fromString(t.at(2), Qt::ISODate) : QTime();
                if (since.isValid()) {
                    s.since = t.value(3) == QLatin1String("UTC") ? QDateTime(since, at, QTimeZone::UTC).toLocalTime() : QDateTime(since, at);
                    since = s.since.date();
                }
                s.state = since.isValid() ? QStringLiteral("Running since %1").arg(since.toString(QStringLiteral("M/d/yyyy"))) : QStringLiteral("Running");
            } else {
                s.state = active == QLatin1String("failed") ? QStringLiteral("Failed")
                          : active == QLatin1String("activating") ? QStringLiteral("Starting")
                          : active == QLatin1String("deactivating") ? QStringLiteral("Stopping") : QStringLiteral("Stopped");
            }
            if (!s.name.isEmpty()) all << s;
        }
        unit.clear();
    };
    for (const QString& line : output.split(QLatin1Char('\n'))) {
        const QString l = line.trimmed();
        if (l == QLatin1String("DOCKER") || l == QLatin1String("SYSTEMD")) {
            section = l;
            continue;
        }
        if (section == QLatin1String("DOCKER")) {
            const QStringList f = line.split(QLatin1Char('\t'));
            if (f.size() < 4) continue;   // an error message
            Service s;
            s.docker = true;
            s.name = f.at(0).trimmed();
            const QString state = f.at(1).trimmed(), status = f.at(2).trimmed();
            s.running = state == QLatin1String("running");
            s.image = f.at(3).trimmed();
            if (s.running) {
                QString since = status.startsWith(QLatin1String("Up ")) ? status.mid(3) : status;   // "Up 3 weeks (healthy)"
                const bool unhealthy = since.contains(QLatin1String("(unhealthy)"));
                since.remove(QRegularExpression(QStringLiteral("\\s*\\((un)?healthy\\)|\\s*\\(health: starting\\)"))).replace(QLatin1String("About a"), QLatin1String("a"));
                s.state = (unhealthy ? QStringLiteral("Running, not healthy") : QStringLiteral("Running")) + QStringLiteral(", ") + since.toLower();
            } else {
                // The same words as for the container on the Docker page: "Exited (1) 2 hours ago". (137 and 143: somebody stopped it.)
                static const QRegularExpression exited(QStringLiteral("^Exited \\((\\d+)\\)"));
                const int code = exited.match(status).captured(1).toInt();
                s.state = state == QLatin1String("exited") && code != 0 && code != 137 && code != 143 ? QStringLiteral("Ended With Error %1").arg(code)
                          : state == QLatin1String("restarting") ? QStringLiteral("Keeps Restarting")
                          : state == QLatin1String("paused") ? QStringLiteral("Paused")
                          : state == QLatin1String("created") ? QStringLiteral("Never Started") : QStringLiteral("Stopped");
            }
            all << s;
        } else if (section == QLatin1String("SYSTEMD")) {
            if (l.isEmpty()) {
                endUnit();
                continue;
            }
            const int eq = int(l.indexOf(QLatin1Char('=')));
            if (eq > 0) unit.insert(l.left(eq), l.mid(eq + 1));
        }
    }
    endUnit();
    std::stable_sort(all.begin(), all.end(), [](const Service& a, const Service& b) {
        if (a.running != b.running) return a.running;
        return a.title().compare(b.title(), Qt::CaseInsensitive) < 0;
    });
    return all;
}

QString actionCommand(const Service& s, Action a)
{
    const QString what = a == Action::Start ? QStringLiteral("start") : a == Action::Stop ? QStringLiteral("stop") : QStringLiteral("restart");
    const QString name = shellQuote(s.name);
    if (s.docker) return QStringLiteral("docker %1 %2").arg(what, name);
    // systemd wants administrator rights: sudo without a question, when this user may do that.
    return QStringLiteral("if [ \"$(id -u)\" = 0 ]; then systemctl %1 %2; else sudo -n systemctl %1 %2; fi").arg(what, name);
}

QString logCommand(const Service& s, int lines)
{
    const QString name = shellQuote(s.name);
    if (s.docker) return QStringLiteral("docker logs --tail %1 %2 2>&1").arg(lines).arg(name);
    return QStringLiteral("journalctl -u %2 -n %1 --no-pager -o short-iso 2>&1").arg(lines).arg(name);
}

QString actionError(const Service& s, const QString& stderrText)
{
    const QString e = stderrText.trimmed();
    if (e.contains(QLatin1String("password is required")) || e.contains(QLatin1String("sudo:")) || e.contains(QLatin1String("not permitted")))
        return QStringLiteral("%1 needs administrator rights on the server. Use the console: sudo systemctl restart %2").arg(s.title(), s.name);
    if (e.contains(QLatin1String("permission denied"), Qt::CaseInsensitive) && s.docker)
        return QStringLiteral("This user name may not use Docker on the server (it isn't in the docker group).");
    return e.isEmpty() ? QStringLiteral("The server gave no reason.") : e;
}

Service serviceForFile(const QString& path, const QList<Service>& services)
{
    const QString p = path.toLower();
    // The longest name that is part of the path: nginx-proxy-manager before nginx.
    Service best;
    for (const Service& s : services) {
        const QString n = s.name.toLower();
        if (n.size() < 3 || n.size() <= best.name.size()) continue;
        const bool inPath = p.contains(QLatin1Char('/') + n + QLatin1Char('/')) || p.section(QLatin1Char('/'), -1).section(QLatin1Char('.'), 0, 0) == n;
        if (inPath) best = s;
    }
    return best;
}

bool isComposeFile(const QString& path)
{
    const QString name = path.section(QLatin1Char('/'), -1).toLower();
    return name == QLatin1String(".env") ||
           ((name.startsWith(QLatin1String("docker-compose")) || name.startsWith(QLatin1String("compose"))) &&
            (name.endsWith(QLatin1String(".yml")) || name.endsWith(QLatin1String(".yaml"))));
}

QString composeApplyCommand(const QString& path)
{
    // Docker's own part first, the older separate program when that isn't there.
    return job::toTheEnd(QStringLiteral("cd %1 && if docker compose version >/dev/null 2>&1; then docker compose up -d; else docker-compose up -d; fi 2>&1")
                             .arg(shellQuote(parentRemote(path))));
}

QString tailscaleCommand()
{
    return QStringLiteral("if command -v tailscale >/dev/null 2>&1; then tailscale status --json 2>&1; "
                          "elif docker exec tailscale tailscale version >/dev/null 2>&1; then docker exec tailscale tailscale status --json 2>&1; "
                          "else echo NONE; fi");
}

QString tailscalePingCommand(const QString& address)
{
    const QString ask = QStringLiteral("tailscale ping --c 5 --timeout 3s %1 2>&1").arg(shellQuote(address));
    return QStringLiteral("if command -v tailscale >/dev/null 2>&1; then %1; else docker exec tailscale %1; fi").arg(ask);
}

QString publicAddressCommand()
{
    return QStringLiteral("curl -fsS -4 --max-time 10 https://api.ipify.org 2>/dev/null || wget -q -4 -T 10 -O - https://api.ipify.org 2>/dev/null");
}

// ---- Add to Phone ----

QString toPhoneCode(const SshProfile& p, const QString& fingerprint)
{
    QUrlQuery q;
    auto add = [&q](const char* key, const QString& value) {
        if (!value.isEmpty()) q.addQueryItem(QString::fromLatin1(key), QString::fromLatin1(QUrl::toPercentEncoding(value)));
    };
    add("v", QStringLiteral("1"));
    add("name", p.name);
    add("host", p.host);
    add("tailscale", p.tailscaleHost);
    if (p.port != 22) add("port", QString::number(p.port));
    add("user", p.user);
    add("media", p.mediaFolder);
    add("holds", p.mediaHolds);
    for (const MediaFolder& m : p.moreMedia) add("more", m.holds + QLatin1Char(':') + m.path);
    add("key", fingerprint);
    return QStringLiteral("packrat://server?") + q.query(QUrl::FullyEncoded);
}

bool fromPhoneCode(const QString& code, SshProfile* p)
{
    const QUrl u(code.trimmed(), QUrl::StrictMode);
    // "yt-arch": what the PC app wrote up to v0.1.1, before it was renamed.
    const bool ours = u.scheme() == QLatin1String("packrat") || u.scheme() == QLatin1String("yt-arch");
    if (!u.isValid() || !ours || u.host() != QLatin1String("server")) return false;
    const QUrlQuery q(u);
    auto get = [&q](const char* key) { return q.queryItemValue(QString::fromLatin1(key), QUrl::FullyDecoded).trimmed(); };
    if (get("v").toInt() != 1) return false;
    SshProfile s;
    s.name = get("name");
    s.host = get("host");
    s.tailscaleHost = get("tailscale");
    s.user = get("user");
    QList<MediaFolder> media{{get("media"), get("holds")}};
    for (const QString& m : q.allQueryItemValues(QStringLiteral("more"), QUrl::FullyDecoded))
        if (const qsizetype colon = m.indexOf(QLatin1Char(':')); colon >= 0) media << MediaFolder{m.mid(colon + 1), m.left(colon)};
    s.setMedia(media);
    s.trustedKey = get("key");
    const QString port = get("port");
    s.port = port.isEmpty() ? 22 : port.toInt();
    if (!s.isValid() || s.port < 1 || s.port > 65535) return false;
    if (s.name.isEmpty()) s.name = s.host.isEmpty() ? s.tailscaleHost : s.host;
    *p = s;
    return true;
}

}  // namespace core::care
