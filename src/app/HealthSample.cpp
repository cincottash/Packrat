// Health and Alerts with a made-up server, for pictures of the app and to try the page without a server (--alerts).
#include "Alerts.h"

#include <QDateTime>

namespace hl = core::health;
namespace sm = core::smart;

void Alerts::showSample(const QDateTime& now)
{
    m_timer.stop();
    m_sample = true;
    m_servers.clear();
    m_book = {};
    const QDateTime today(now.toLocalTime().date(), QTime(0, 0));
    const auto q = [](const char* t) { return QString::fromUtf8(t); };
    // Before 3 AM the morning's times were yesterday's.
    const QDateTime night = now.toLocalTime().time() < QTime(3, 5) ? today.addDays(-1) : today;

    Server s;
    s.p.name = q("Media Server");
    s.p.host = q("media.local");
    s.p.user = q("sam");
    s.watched = true;
    s.reach = Reach::Fine;
    s.looked = now.addSecs(-70);
    s.look.ok = true;
    s.look.facts.ok = true;
    s.look.facts.docker = true;
    s.look.facts.securityUpdates = 0;
    s.look.temperatures = {{q("Processor"), 52}};
    for (const char* m : {"/", "/srv/media", "/srv/archive"}) {
        core::facts::Drive d;
        d.mount = q(m);
        d.total = 100;
        d.free = 40;
        s.look.facts.drives << d;
    }
    for (const char* c : {"photos", "jellyfin", "proxy"}) s.look.facts.containers << core::facts::Container{q(c), q("running"), {}, {}};

    const auto disk = [&](const char* dev, const char* name, const char* mount, const char* kind, const char* model, const char* serial, double tb, int hours, int celsius) {
        sm::Disk d;
        d.dev = q(dev);
        d.name = q(name);
        d.mounts = {q(mount)};
        d.kind = q(kind);
        d.model = q(model);
        d.serial = q(serial);
        d.size = qint64(tb * 1e12);
        d.state = sm::State::Read;
        d.read = night.addSecs(3 * 3600);
        d.passed = 1;
        d.hours = hours;
        d.celsius = celsius;
        d.test = q("Passed");
        d.testHours = hours - 20;
        return d;
    };
    sm::Disk system = disk("nvme0n1", "System Drive", "/", "NVMe SSD", "Samsung SSD 970 EVO Plus 500GB", "S4EVNX0R000001", 0.5, 9643, 41);
    system.nvme = true;
    system.warning = 0;
    system.spare = 100;
    system.spareLimit = 10;
    system.wear = 4;
    system.mediaErrors = 0;
    sm::Disk media = disk("sda", "Media Drive", "/srv/media", "Hard Disk", "WDC WD40EFRX-68N32N0", "WD-WCC7K0000001", 4, 20161, 36);
    media.bad = media.pending = media.unreadable = 0;
    media.cable = 3;
    sm::Disk archive = disk("sdb", "Archive Drive", "/srv/archive", "Hard Disk", "ST12000NM0008-2H3101", "ZHZ0000A", 12, 50842, 44);
    archive.bad = 8;
    archive.pending = archive.unreadable = archive.reported = 0;
    archive.timeouts = 1;
    archive.cable = 0;
    s.drives.ok = true;
    s.drives.way = sm::Way::Works;
    s.drives.disks = {system, media, archive};
    s.drivesAt = s.drivesTried = night.addSecs(3 * 3600);
    m_servers << s;

    const QString name = s.p.name;
    const auto was = [&](const char* title, const QDateTime& began, qint64 seconds, hl::Kind k) {
        hl::Entry e;
        e.kind = k;
        e.server = name;
        e.title = q(title);
        e.began = began;
        e.ended = began.addSecs(seconds);
        e.end = hl::End::Over;
        m_book.add(e);
    };
    was("Service “nginx” failed", today.addDays(-19).addSecs(43000), 70, hl::Kind::Service);
    was("Jellyfin didn't answer", today.addDays(-11).addSecs(72000), 190, hl::Kind::Jellyfin);
    was("Media Drive over 90%", today.addDays(-6).addSecs(40000), 2 * 86400 + 900, hl::Kind::DriveFull);
    was("Media Server didn't answer", today.addDays(-2).addSecs(30000), 380, hl::Kind::Server);
    hl::Finding photos;
    photos.key = q("container|Media Server|photos");
    photos.kind = hl::Kind::Container;
    photos.server = name;
    photos.thing = q("photos");
    photos.title = photos.past = q("Container “photos” stopped");
    photos.text = q("{when}, it ran for 12 days before");
    photos.err = true;
    m_book.addOpen(photos, night.addSecs(2 * 3600 + 14 * 60), q("look|Media Server"));
    for (const hl::Finding& f : hl::driveFindings(name, s.drives.disks, {}, hl::Rules(), {})) m_book.addOpen(f, night.addSecs(3 * 3600), q("drives|Media Server"));
    touch(false);
}
