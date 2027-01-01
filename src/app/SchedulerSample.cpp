#include "SchedulerSample.h"

#include <QDate>
#include <QTime>

namespace cron = core::cron;

namespace schedsample {

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }
QDateTime on(int month, int day, int hour, int minute = 0) { return QDateTime(QDate(2026, month, day), QTime(hour, minute)); }

cron::Run run(const QDateTime& start, int seconds, int code = 0, const QString& said = {})
{
    cron::Run r;
    r.start = start.toSecsSinceEpoch();
    r.end = r.start + seconds;
    r.code = code;
    r.output = said;
    return r;
}

}  // namespace

Scheduler::Sample make()
{
    Scheduler::Sample s;
    s.server = q("Media Server");
    s.now = on(12, 31, 14, 52);
    const auto own = [&s](const char* id, const QString& name, const QString& when, const QString& command, const QString& tell = q("fail"), bool on = true) {
        QByteArray call = cron::callFor(q(id), when);
        if (!on) call.prepend(cron::kOff);
        s.table += cron::commentFor(q(id), name, cron::oneLine(command)) + '\n' + call + '\n';
        s.files.insert(q(id), cron::fileOf({command, false, {}}));
        s.tell.insert(q(id), tell);
    };
    s.table = "# Refresh DuckDNS Address\n*/5 * * * * /home/sam/duckdns/duck.sh >/dev/null 2>&1\n# Check Drive Health\n0 2 * * 6 sudo smartctl -H /dev/sda\n";
    own("2f80c6d1", q("Copy Photos to the Second Drive"), q("0 1 * * *"), q("mountpoint /mnt/backup\nrsync -a --stats /media/Photos/ /mnt/backup/Photos/"));
    own("7c41e9b2", q("Check Films for Damage"), q("0 3 * * *"), q("cd /media/films\nsha256sum --quiet -c films.sha256"));
    own("b90d3e57", q("Tidy Up Docker"), q("30 4 1 * *"), q("docker image prune -f"), q("never"));
    own("e1a64c08", q("Write Down Free Space"), q("@reboot"), q("{ date; df -h; } >> \"$HOME/free-space.txt\""));
    own("58f2b7ca", q("Restart Jellyfin"), q("0 5 * * 1"), q("docker restart jellyfin"), q("fail"), false);

    s.runs.insert(q("2f80c6d1"), {run(on(12, 31, 1), 2, 32, q("/mnt/backup is not a mountpoint")), run(on(12, 30, 1), 2880, 0, q("Number of files: 48,211\nNumber of created files: 36")), run(on(12, 29, 1), 2810)});
    s.runs.insert(q("7c41e9b2"), {run(on(12, 31, 3), 2460), run(on(12, 30, 3), 2460), run(on(12, 29, 3), 2580, 1, q("./Nosferatu (1922).mkv: FAILED\nsha256sum: WARNING: 1 computed checksum did NOT match")),
                                  run(on(12, 28, 3), 2400), run(on(12, 27, 3), 2400), run(on(12, 26, 3), 2460)});
    s.runs.insert(q("b90d3e57"), {run(on(12, 1, 4, 30), 9, 0, q("Total reclaimed space: 1.9GB"))});
    s.runs.insert(q("e1a64c08"), {run(on(12, 19, 8, 12), 1)});
    s.runs.insert(q("58f2b7ca"), {run(on(12, 14, 5), 12, 0, q("jellyfin"))});
    s.backup = on(12, 31, 4).addDays(3);
    s.backedUp = on(12, 27, 4);

    const auto system = [&s](const char* key, const QString& name, const QString& when, const QString& command, const QString& where, const QDateTime& last) {
        cron::Job j;
        j.key = q("system/") + q(key);
        j.from = cron::From::System;
        j.name = name;
        j.when = when;
        j.time = cron::parse(when);
        j.command = command;
        j.where = where;
        j.user = q("root");
        j.last = last.toSecsSinceEpoch();
        s.system << j;
    };
    system("apt", q("Update Package Lists"), q("20 6 * * *"), q("/usr/lib/apt/apt.systemd.daily update"), q("apt-daily.timer"), on(12, 31, 6, 20));
    system("logs", q("Rotate System Logs"), q("0 0 * * *"), q("/usr/sbin/logrotate /etc/logrotate.conf"), q("logrotate.timer"), on(12, 31, 0));
    system("trim", q("Trim Solid State Drives"), q("0 1 * * 1"), q("/sbin/fstrim --listed-in /etc/fstab:/proc/self/mountinfo"), q("fstrim.timer"), on(12, 28, 1));
    return s;
}

Scheduler::Sample make(const QString& what)
{
    Scheduler::Sample s = make();
    if (what == QLatin1String("empty")) {
        s.table.clear();
        s.runs.clear();
        s.backup = {};
    } else if (what == QLatin1String("nocron")) {
        s.stage = Scheduler::Stage::NoCron;
    } else if (what == QLatin1String("refused")) {
        s.stage = Scheduler::Stage::Refused;
        s.problem = q("You (sam) are not allowed to use this program (crontab)");
    }
    return s;
}

}  // namespace schedsample
