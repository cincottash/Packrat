#include "CommandSample.h"

#include "CommandHost.h"
#include "Settings.h"

#include <QDateTime>

using core::commands::Kind;
namespace cron = core::cron;

QByteArray sampleSession()
{
    const QByteArray prompt = "\x1b[1;32msam@media\x1b[0m:\x1b[1;34m~\x1b[0m$ ";
    return prompt + "df -h /srv/media\r\n"
                    "Filesystem      Size  Used Avail Use% Mounted on\r\n"
                    "/dev/sdb1       3.7T  3.3T  412G  89% /srv/media\r\n\r\n" +
           prompt + "docker logs --tail 8 jellyfin\r\n"
                    "[18:58:02] [INF] Scan Media Library completed after 0 minute(s)\r\n"
                    "[19:02:41] [INF] Playback stopped by sam, The General (1926)\r\n"
                    "[19:14:20] [INF] Library monitor: 1 new file in Movies\r\n"
                    "[19:14:21] [INF] Adding Nosferatu (1922)\r\n"
                    "[19:14:24] [INF] Downloading poster for Nosferatu (1922)\r\n"
                    "[19:20:00] [INF] Trigger fired for task: Clean Cache Directory\r\n"
                    "[19:20:00] [INF] Clean Cache Directory completed after 0 minute(s)\r\n"
                    "[19:31:12] [INF] User sam signed in from Living Room\r\n\r\n" +
           prompt;
}

void sampleCommands(Settings& s, CommandHost& host)
{
    if (s.servers.isEmpty()) return;
    const QString server = s.servers.first().name;
    s.savedCommands = core::commands::Store::fromJson({}, QStringList{QStringLiteral("/srv/media")});
    CommandHost::State st;
    st.looked = st.look.ok = true;
    st.look.zone = QString::fromLatin1(QTimeZone::systemTimeZoneId());
    st.look.now = QDateTime::currentSecsSinceEpoch();
    core::commands::Command* c = s.savedCommands.find(QStringLiteral("00000005"));
    core::commands::Plan p;
    p.server = server;
    p.when = QStringLiteral("0 4 * * 0");
    p.line = c->line;
    p.told = st.look.now;
    c->plan = p;
    st.look.table = cron::with("", c->id, cron::commentFor(c->id, c->name, c->line), cron::callFor(c->id, p.when));
    // The last three Sundays
    QDate day = QDate::currentDate();
    while (day.dayOfWeek() != Qt::Sunday || QDateTime(day, QTime(4, 5)) > QDateTime::currentDateTime()) day = day.addDays(-1);
    const auto run = [&](int weeks, int seconds, int code, const QString& output) {
        cron::Run r;
        r.start = QDateTime(day.addDays(-7 * weeks), QTime(4, 0)).toSecsSinceEpoch();
        r.end = r.start + seconds;
        r.code = code;
        r.output = output;
        st.runs[c->id] << r;
    };
    run(0, 6, 0, QStringLiteral("Deleted Images:\nuntagged: jellyfin/jellyfin:10.10.6\ndeleted: sha256:4f1c0a7de2b3\n\nTotal reclaimed space: 1.9GB"));
    run(1, 4, 0, QStringLiteral("Deleted Images:\nuntagged: lscr.io/linuxserver/sonarr:4.0.11\ndeleted: sha256:90b7e5d1c6fa\n\nTotal reclaimed space: 640MB"));
    run(2, 1, 1, QStringLiteral("Cannot connect to the Docker daemon at unix:///var/run/docker.sock. Is the docker daemon running?"));
    CommandHost::Known k;
    for (const QString& n : {QStringLiteral("jellyfin"), QStringLiteral("qbittorrent"), QStringLiteral("sonarr"), QStringLiteral("radarr")}) k.all[Kind::Container].append({n, n});
    k.all[Kind::Container].append({QStringLiteral("prowlarr"), QStringLiteral("prowlarr (stopped)")});
    k.all[Kind::Drive] = {{QStringLiteral("/dev/sda"), QStringLiteral("/dev/sda, SSD 870 EVO, 465.8G")}, {QStringLiteral("/dev/sdb"), QStringLiteral("/dev/sdb, WDC WD40EFRX, 3.6T")}};
    k.all[Kind::Service] = {{QStringLiteral("docker"), QStringLiteral("docker")}, {QStringLiteral("ssh"), QStringLiteral("ssh")}};
    k.all[Kind::Folder] = {{QStringLiteral("/srv/media"), QStringLiteral("/srv/media")}, {QStringLiteral("/srv/media/Movies"), QStringLiteral("/srv/media/Movies")}};
    for (const core::SshProfile& one : std::as_const(s.servers)) host.setSample(one.name, one.name == server ? st : CommandHost::State(), k);
}
