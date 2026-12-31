#include "ServerFacts.h"

#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace core::facts {

namespace {

// df of everything; one that hangs on a network folder that's gone is given up after a few seconds, and asked again
// for the drives in the server itself.
const char kDf[] =
    "t=''; command -v timeout >/dev/null 2>&1 && t='timeout 5'; "
    "d=$(LC_ALL=C $t df -PkT 2>/dev/null); [ -n \"$d\" ] || d=$(LC_ALL=C $t df -PkTl 2>/dev/null); "
    "[ -n \"$d\" ] || d=$(LC_ALL=C df -Pk 2>/dev/null); echo '@@df'; printf '%s\\n' \"$d\"; ";

// The parts that more than one of the commands below ask for.
const char kLsblk[] = "echo '@@lsblk'; lsblk -Pb -o NAME,KNAME,PKNAME,TYPE,SIZE,ROTA,TRAN,MODEL 2>/dev/null; ";
const char kSystem[] = "echo '@@system'; ( . /etc/os-release 2>/dev/null; echo \"n:$PRETTY_NAME\" ); echo \"k:$(uname -r)\"; echo \"m:$(uname -m)\"; echo \"h:$(uname -n)\"; ";
const char kUpdates[] = "echo '@@updates'; cat /var/lib/update-notifier/updates-available 2>/dev/null; ";
const char kFailed[] = "echo '@@failed'; systemctl --failed --no-legend --plain 2>/dev/null | awk '{print $1}' | while read -r u; do "
                       "echo \"$u $(systemctl show -p StateChangeTimestamp --value --timestamp=unix \"$u\" 2>/dev/null)\"; done; ";
const char kDocker[] =
    "echo '@@docker'; command -v docker >/dev/null 2>&1 && { $t docker ps -a --format '{{.Names}}\t{{.State}}\t{{.Status}}\t{{.Image}}' 2>/dev/null && echo '#answers' || echo '#denied'; }; ";
// (Not drivetemp's sensors: asking a hard disk for its temperature can keep it from going to sleep.)
const char kHeat[] =
    "echo '@@heat'; for h in /sys/class/hwmon/hwmon*; do c=$(cat \"$h/name\" 2>/dev/null); [ \"$c\" = drivetemp ] && continue; "
    "for t in \"$h\"/temp*_input; do [ -r \"$t\" ] && printf '%s\\t%s\\t%s\\n' \"$c\" \"$(cat \"${t%_input}_label\" 2>/dev/null)\" \"$(cat \"$t\" 2>/dev/null)\"; done; done; ";

}  // namespace

QHash<QString, QStringList> sections(const QString& output)
{
    QHash<QString, QStringList> all;
    QString now;
    for (QString l : output.split(QLatin1Char('\n'))) {
        if (l.endsWith(QLatin1Char('\r'))) l.chop(1);
        if (l.startsWith(QLatin1String("@@"))) {
            now = l.mid(2).trimmed();
            all.insert(now, {});
        } else if (!now.isEmpty() && !l.trimmed().isEmpty()) {
            all[now] << l;
        }
    }
    return all;
}

namespace {

QStringList words(const QString& l) { return l.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts); }

// Not a drive with the user's files on it.
bool isSystemsOwn(const QString& type, const QString& mount, const QString& device)
{
    static const QSet<QString> types = {
        QStringLiteral("tmpfs"),    QStringLiteral("devtmpfs"), QStringLiteral("overlay"),  QStringLiteral("squashfs"), QStringLiteral("efivarfs"),
        QStringLiteral("nsfs"),     QStringLiteral("proc"),     QStringLiteral("sysfs"),    QStringLiteral("cgroup"),   QStringLiteral("cgroup2"),
        QStringLiteral("devpts"),   QStringLiteral("mqueue"),   QStringLiteral("debugfs"),  QStringLiteral("tracefs"),  QStringLiteral("autofs"),
        QStringLiteral("ramfs"),    QStringLiteral("configfs"), QStringLiteral("aufs"),     QStringLiteral("erofs"),    QStringLiteral("devfs"),
        QStringLiteral("fuse.portal"), QStringLiteral("fuse.gvfsd-fuse"), QStringLiteral("fuse.lxcfs"), QStringLiteral("fuse.snapfuse"),
        QStringLiteral("fuse.gvfs-fuse-daemon"), QStringLiteral("fuse.squashfuse"), QStringLiteral("fuse.squashfuse_ll"), QStringLiteral("fuse.fuse-overlayfs")};
    if (types.contains(type)) return true;
    if (type.isEmpty() && (device == QLatin1String("tmpfs") || device == QLatin1String("udev") || device == QLatin1String("overlay") || device == QLatin1String("none") ||
                           device.startsWith(QLatin1String("/dev/loop"))))
        return true;
    for (const char* own : {"/boot", "/efi", "/snap", "/proc", "/sys", "/dev", "/var/lib/docker", "/var/lib/containers", "/var/lib/kubelet", "/var/snap", "/usr/lib/wsl", "/init"}) {
        const QString o = QString::fromLatin1(own);
        if (mount == o || mount.startsWith(o + QLatin1Char('/'))) return true;
    }
    // /run holds what the system has open for itself, and the USB drives somebody plugged in.
    return mount == QLatin1String("/run") || (mount.startsWith(QLatin1String("/run/")) && !mount.startsWith(QLatin1String("/run/media/")));
}

bool inside(const QString& path, const QString& folder)
{
    return folder == QLatin1String("/") || path == folder || path.startsWith(folder + QLatin1Char('/'));
}

QList<Drive> readDf(const QStringList& lines)
{
    QList<Drive> all;
    if (lines.isEmpty()) return all;
    const bool typed = words(lines.first()).value(1) == QLatin1String("Type");
    for (int i = 1; i < lines.size(); ++i) {
        // Device, type, 1K blocks, used, free, percent, then the folder, which may have spaces (and so may the device).
        static const QRegularExpression withType(QStringLiteral("^(.+?)\\s+(\\S+)\\s+(\\d+)\\s+(\\d+)\\s+(-?\\d+)\\s+(\\S+)\\s+(/.*)$"));
        static const QRegularExpression without(QStringLiteral("^(.+?)()\\s+(\\d+)\\s+(\\d+)\\s+(-?\\d+)\\s+(\\S+)\\s+(/.*)$"));
        const QRegularExpressionMatch m = (typed ? withType : without).match(lines.at(i));
        if (!m.hasMatch()) continue;
        Drive d;
        d.device = m.captured(1);
        d.fileSystem = m.captured(2);
        d.total = m.captured(3).toLongLong() * 1024;
        d.free = qMax(0LL, m.captured(5).toLongLong() * 1024);
        d.mount = m.captured(7);
        if (d.total <= 0 || isSystemsOwn(d.fileSystem, d.mount, d.device)) continue;
        all << d;
    }
    // One disk that is at several places (parts of a btrfs drive, a folder bound to a second place, the datasets of a
    // ZFS pool): once, at the outermost of them.
    std::stable_sort(all.begin(), all.end(), [](const Drive& a, const Drive& b) { return a.mount.size() < b.mount.size(); });
    const auto disk = [](const Drive& d) { return d.fileSystem == QLatin1String("zfs") ? QStringLiteral("zfs:") + d.device.section(QLatin1Char('/'), 0, 0) : d.device; };
    QList<Drive> kept;
    for (const Drive& d : std::as_const(all)) {
        const bool again = std::any_of(kept.cbegin(), kept.cend(), [&](const Drive& k) {
            if (disk(k) != disk(d)) return false;
            return d.fileSystem == QLatin1String("zfs") ? inside(d.mount, k.mount) : d.total == k.total;
        });
        if (!again) kept << d;
    }
    std::stable_sort(kept.begin(), kept.end(), [](const Drive& a, const Drive& b) {
        const bool sa = a.mount == QLatin1String("/"), sb = b.mount == QLatin1String("/");
        if (sa != sb) return sa;
        return a.title().compare(b.title(), Qt::CaseInsensitive) < 0;
    });
    return kept;
}

}  // namespace

QHash<QString, QString> pairs(const QString& line)
{
    QHash<QString, QString> p;
    static const QRegularExpression one(QStringLiteral("([A-Z-]+)=\"([^\"]*)\""));
    for (auto it = one.globalMatch(line); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        p.insert(m.captured(1), m.captured(2).trimmed());
    }
    return p;
}

QString diskKind(const QHash<QString, QString>& disk)
{
    const QString name = disk.value(QStringLiteral("KNAME")), way = disk.value(QStringLiteral("TRAN"));
    const bool turns = disk.value(QStringLiteral("ROTA")) == QLatin1String("1");
    if (name.startsWith(QLatin1String("vd")) || name.startsWith(QLatin1String("xvd")) || disk.value(QStringLiteral("MODEL")).contains(QLatin1String("Virtual"), Qt::CaseInsensitive))
        return QStringLiteral("Virtual Disk");
    if (way == QLatin1String("usb")) return turns ? QStringLiteral("USB Hard Disk") : QStringLiteral("USB Drive");
    if (name.startsWith(QLatin1String("nvme"))) return QStringLiteral("NVMe SSD");
    if (name.startsWith(QLatin1String("mmcblk"))) return QStringLiteral("Memory Card");
    return turns ? QStringLiteral("Hard Disk") : QStringLiteral("SSD");
}

namespace {

void addDisks(QList<Drive>& drives, const QStringList& lsblk)
{
    QHash<QString, QHash<QString, QString>> byName;
    for (const QString& l : lsblk) {
        const QHash<QString, QString> p = pairs(l);
        byName.insert(p.value(QStringLiteral("KNAME")), p);
        if (!byName.contains(p.value(QStringLiteral("NAME")))) byName.insert(p.value(QStringLiteral("NAME")), p);
    }
    for (Drive& d : drives) {
        if (d.fileSystem.startsWith(QLatin1String("nfs")) || d.fileSystem == QLatin1String("cifs") || d.fileSystem == QLatin1String("smb3") ||
            d.fileSystem == QLatin1String("fuse.sshfs") || d.fileSystem == QLatin1String("fuse.rclone")) {
            d.kind = QStringLiteral("Network Folder");
            continue;
        }
        if (d.fileSystem == QLatin1String("fuse.mergerfs") || d.fileSystem == QLatin1String("fuse.mhddfs") || d.fileSystem == QLatin1String("fuse.unionfs") ||
            d.fileSystem == QLatin1String("fuse.shfs")) {
            d.kind = QStringLiteral("Several Drives as One");
            continue;
        }
        QHash<QString, QString> p = byName.value(d.device.section(QLatin1Char('/'), -1));
        for (int up = 0; up < 6 && !p.isEmpty() && p.value(QStringLiteral("TYPE")) != QLatin1String("disk"); ++up) {   // from the partition to its disk
            const QString parent = p.value(QStringLiteral("PKNAME"));
            if (parent.isEmpty() || !byName.contains(parent)) break;
            p = byName.value(parent);
        }
        if (p.isEmpty()) continue;
        d.model = p.value(QStringLiteral("MODEL"));
        d.model.replace(QLatin1Char('_'), QLatin1Char(' '));
        d.diskSize = p.value(QStringLiteral("SIZE")).toLongLong();
        d.kind = diskKind(p);
    }
}

// "Micro-Star International Co., Ltd." is too long for a line, and "To Be Filled By O.E.M." says nothing.
QString maker(QString s)
{
    s = s.trimmed();
    if (s.contains(QLatin1String("O.E.M"), Qt::CaseInsensitive) || s.contains(QLatin1String("default string"), Qt::CaseInsensitive) || s.contains(QLatin1String("not specified"), Qt::CaseInsensitive) ||
        s.contains(QLatin1String("system manufacturer"), Qt::CaseInsensitive) || s.contains(QLatin1String("system product"), Qt::CaseInsensitive))
        return {};
    static const std::pair<const char*, const char*> shorter[] = {
        {"ASUSTeK", "ASUS"}, {"Micro-Star", "MSI"}, {"Gigabyte", "Gigabyte"}, {"Hewlett", "HP"}, {"LENOVO", "Lenovo"}, {"Dell", "Dell"}, {"Super Micro", "Supermicro"}, {"ASRock", "ASRock"}};
    for (const auto& [from, to] : shorter)
        if (s.startsWith(QLatin1String(from), Qt::CaseInsensitive)) return QString::fromLatin1(to);
    return s;
}

// "AMD Ryzen 7 7800X3D 8-Core Processor" -> "AMD Ryzen 7 7800X3D"
QString processorName(QString s)
{
    s.remove(QStringLiteral("(R)")).remove(QStringLiteral("(TM)")).remove(QStringLiteral("(tm)"));
    s.remove(QRegularExpression(QStringLiteral("\\s+(\\S+-Core\\s+)?Processor\\b.*$"))).remove(QRegularExpression(QStringLiteral("\\s+CPU\\b"))).remove(QRegularExpression(QStringLiteral("\\s*@.*$")));
    return s.simplified();
}

// "01:00.0 VGA compatible controller: NVIDIA Corporation TU104 [GeForce RTX 2070 SUPER] (rev a1)" -> "GeForce RTX 2070 SUPER"
QString graphicsName(const QString& line)
{
    QString s = line.section(QStringLiteral(": "), 1);
    s.remove(QRegularExpression(QStringLiteral("\\s*\\(rev \\w+\\)\\s*$")));
    const bool amd = s.contains(QLatin1String("AMD")) || s.contains(QLatin1String("ATI"));
    s.remove(QStringLiteral("[AMD/ATI]"));
    const int open = int(s.lastIndexOf(QLatin1Char('['))), close = int(s.lastIndexOf(QLatin1Char(']')));
    if (open >= 0 && close > open) {
        const QString in = s.mid(open + 1, close - open - 1).trimmed();
        return amd && !in.startsWith(QLatin1String("Radeon")) && !in.contains(QLatin1String("AMD")) ? QStringLiteral("AMD ") + in : in;
    }
    s.replace(QStringLiteral("Advanced Micro Devices, Inc."), QStringLiteral("AMD")).replace(QStringLiteral("Intel Corporation"), QStringLiteral("Intel")).replace(QStringLiteral("NVIDIA Corporation"), QStringLiteral("NVIDIA"));
    return s.simplified();
}

// What a sensor measures, in plain words; empty: one that says nothing useful.
QString sensorName(const QString& chip, const QString& label)
{
    if (chip == QLatin1String("k10temp") || chip == QLatin1String("zenpower")) return label.isEmpty() || label == QLatin1String("Tctl") || label == QLatin1String("Tdie") ? QStringLiteral("Processor") : QString();
    if (chip == QLatin1String("coretemp")) return label.startsWith(QLatin1String("Package")) ? QStringLiteral("Processor") : QString();
    if (chip == QLatin1String("cpu_thermal") || chip == QLatin1String("soc_thermal") || chip == QLatin1String("cpu-thermal")) return QStringLiteral("Processor");
    if (chip == QLatin1String("nvme")) return label.isEmpty() || label == QLatin1String("Composite") ? QStringLiteral("NVMe SSD") : QString();
    if (chip == QLatin1String("amdgpu") || chip == QLatin1String("nouveau") || chip == QLatin1String("radeon")) return label.isEmpty() || label == QLatin1String("edge") ? QStringLiteral("Graphics") : QString();
    if (chip.startsWith(QLatin1String("spd5118")) || chip.startsWith(QLatin1String("jc42"))) return QStringLiteral("Memory");
    if (chip.startsWith(QLatin1String("iwlwifi")) || chip.startsWith(QLatin1String("mt79")) || chip.startsWith(QLatin1String("ath"))) return QStringLiteral("Wi-Fi");
    if (chip.startsWith(QLatin1String("r8169"))) return QStringLiteral("Network Card");
    if (chip == QLatin1String("acpitz")) return QStringLiteral("Board");
    return {};
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Drives

QString Drive::title() const
{
    if (mount == QLatin1String("/")) return QStringLiteral("System Drive");
    return mount.section(QLatin1Char('/'), -1);
}

QString Drive::about() const
{
    QStringList l;
    if (!kind.isEmpty()) l << kind;
    if (diskSize > 0) l << soldSize(diskSize);
    return l.join(QStringLiteral(", "));
}

QString drivesCommand() { return QString::fromLatin1(kDf) + QStringLiteral("true"); }

QList<Drive> parseDrives(const QString& output) { return readDf(sections(output).value(QStringLiteral("df"))); }

int driveOf(const QList<Drive>& drives, const QString& path)
{
    int best = -1;
    for (int i = 0; i < drives.size(); ++i)
        if (inside(path, drives.at(i).mount) && (best < 0 || drives.at(i).mount.size() > drives.at(best).mount.size())) best = i;
    return best;
}

// ---------------------------------------------------------------------------------------------------------------
// What changes slowly

QString factsCommand()
{
    // Each part says nothing when its tool isn't there. Only questions: nothing is started, installed or changed.
    return QString::fromLatin1(kDf) + QLatin1String(kLsblk) + QLatin1String(kSystem) + QString::fromLatin1(
               "echo '@@board'; for f in board_vendor board_name sys_vendor product_name; do echo \"$f:$(cat /sys/class/dmi/id/$f 2>/dev/null)\"; done; "
               "echo \"model:$(tr -d '\\000' < /proc/device-tree/model 2>/dev/null)\"; "
               "echo '@@cpu'; grep -m1 'model name' /proc/cpuinfo 2>/dev/null; echo \"threads:$(nproc 2>/dev/null)\"; "
               "echo '@@gpu'; lspci 2>/dev/null | grep -iE 'vga|3d controller|display controller'; "
               "echo '@@nvidia'; command -v nvidia-smi >/dev/null 2>&1 && $t nvidia-smi --query-gpu=name,temperature.gpu,utilization.gpu --format=csv,noheader,nounits 2>/dev/null; ") + QLatin1String(kUpdates) + QString::fromLatin1(
               "echo '@@restart'; [ -e /var/run/reboot-required ] && echo yes; ") + QLatin1String(kFailed) + QString::fromLatin1(
               "echo '@@who'; LC_ALL=C who 2>/dev/null; "
               "echo '@@ping'; command -v ping >/dev/null 2>&1 && { echo asked; LC_ALL=C ping -n -c 1 -W 2 1.1.1.1 2>/dev/null | grep -o 'time=[0-9.]*'; }; "
               "echo '@@services'; for s in jellyfin smbd nfs-server tailscaled docker qbittorrent-nox nginx; do "
               "l=$(systemctl show -p LoadState -p ActiveState \"$s\" 2>/dev/null | tr '\\n' ' '); case \"$l\" in *LoadState=loaded*) echo \"$s ${l##*ActiveState=}\";; esac; done; ") + QLatin1String(kDocker) + QString::fromLatin1(
               "echo '@@tailscale'; command -v tailscale >/dev/null 2>&1 && { a=$($t tailscale ip -4 2>/dev/null | head -n 1); $t tailscale status --peers=false >/dev/null 2>&1 && echo \"${a:-off}\" || echo off; }; "
               "echo '@@jellyfin'; command -v curl >/dev/null 2>&1 && curl -fsS -m 3 http://localhost:8096/System/Info/Public 2>/dev/null | grep -o '\"Version\":\"[^\"]*\"'; "
               "echo '@@end'");
}

QString watchCommand()
{
    return QString::fromLatin1(kDf) + QLatin1String(kLsblk) + QLatin1String(kSystem) + QLatin1String(kUpdates) + QLatin1String(kFailed) + QLatin1String(kDocker) + QLatin1String(kHeat);
}

int memoryBuiltIn(qint64 total)
{
    const double gb = double(total) / 1073741824.0;
    for (int size : {1, 2, 3, 4, 6, 8, 12, 16, 20, 24, 32, 40, 48, 64, 80, 96, 128, 160, 192, 256, 384, 512, 768, 1024})
        if (gb <= size && gb > size * 0.9) return size;
    return qMax(1, qRound(gb + 0.4));                         // a virtual one with any number
}

Facts parseFacts(const QString& output)
{
    const QHash<QString, QStringList> s = sections(output);
    Facts f;
    f.ok = s.contains(QStringLiteral("system"));
    if (!f.ok) return f;
    f.drives = readDf(s.value(QStringLiteral("df")));
    addDisks(f.drives, s.value(QStringLiteral("lsblk")));

    const auto keyed = [&s](const char* section) {
        QHash<QString, QString> h;
        for (const QString& l : s.value(QString::fromLatin1(section))) h.insert(l.section(QLatin1Char(':'), 0, 0).trimmed(), l.section(QLatin1Char(':'), 1).trimmed());
        return h;
    };
    const QHash<QString, QString> sys = keyed("system"), board = keyed("board"), cpu = keyed("cpu");
    f.system = sys.value(QStringLiteral("n"));
    f.kernel = sys.value(QStringLiteral("k"));
    f.machine = sys.value(QStringLiteral("m"));
    f.host = sys.value(QStringLiteral("h"));
    if (f.system.isEmpty()) f.system = QStringLiteral("Linux");

    QString name = board.value(QStringLiteral("board_name")), by = maker(board.value(QStringLiteral("board_vendor")));
    if (maker(name).isEmpty()) {
        name = maker(board.value(QStringLiteral("product_name")));
        by = maker(board.value(QStringLiteral("sys_vendor")));
    }
    f.board = name.isEmpty() ? board.value(QStringLiteral("model")) : name.startsWith(by, Qt::CaseInsensitive) ? name : (by + QLatin1Char(' ') + name).trimmed();
    f.processor = processorName(cpu.value(QStringLiteral("model name")));
    f.threads = cpu.value(QStringLiteral("threads")).toInt();

    for (const QString& l : s.value(QStringLiteral("gpu")))
        if (const QString g = graphicsName(l); !g.isEmpty() && !f.graphics.contains(g)) f.graphics << g;
    if (const QString l = s.value(QStringLiteral("nvidia")).value(0); !l.isEmpty()) {
        const QStringList p = l.split(QLatin1Char(','));
        bool warm = false, busy = false;
        const double c = p.value(1).trimmed().toDouble(&warm);
        const int percent = p.value(2).trimmed().toInt(&busy);
        if (warm) f.graphicsTemperature = c;
        if (busy) f.graphicsLoad = percent;
    }

    // "192 updates can be applied immediately." and "6 of these updates are standard security updates."
    const QStringList updates = s.value(QStringLiteral("updates"));
    if (!updates.isEmpty()) {
        f.updates = 0;
        f.securityUpdates = 0;
        static const QRegularExpression first(QStringLiteral("^\\s*(\\d+)\\s+(update|package|additional security)")), security(QStringLiteral("^\\s*(\\d+)\\s+of these updates"));
        bool counted = false;
        for (const QString& l : updates) {
            if (const auto m = security.match(l); m.hasMatch()) f.securityUpdates = m.captured(1).toInt();
            else if (const auto n = first.match(l); n.hasMatch() && !counted) {   // (the lines after it are about Ubuntu Pro)
                f.updates = n.captured(1).toInt();
                counted = true;
            }
        }
    }
    f.restartNeeded = s.value(QStringLiteral("restart")).value(0).trimmed() == QLatin1String("yes");
    for (const QString& l : s.value(QStringLiteral("failed"))) {
        QString n = l.trimmed().section(QLatin1Char(' '), 0, 0);              // "nginx.service @1798707383"; older systems don't say when
        if (n.endsWith(QLatin1String(".service"))) n.chop(8);
        if (n.isEmpty()) continue;
        f.failedServices << n;
        const QString at = l.section(QLatin1Char('@'), -1).trimmed();
        if (const qint64 s = l.contains(QLatin1String(" @")) ? at.toLongLong() : 0; s > 0) f.failedSince.insert(n, QDateTime::fromSecsSinceEpoch(s));
    }
    for (const QString& l : s.value(QStringLiteral("who"))) {   // sam  pts/0  2026-12-29 10:12 (192.168.1.5)
        const QStringList w = words(l);
        if (w.size() < 3) continue;
        Person p;
        p.name = w.first();
        static const QRegularExpression where(QStringLiteral("\\(([^)]*)\\)\\s*$")), when(QStringLiteral("(\\d{4}-\\d\\d-\\d\\d \\d\\d:\\d\\d|[A-Z][a-z]{2} +\\d+ \\d\\d:\\d\\d)"));
        if (const auto m = where.match(l); m.hasMatch()) p.from = m.captured(1);
        if (const auto m = when.match(l); m.hasMatch()) p.since = m.captured(1).simplified();
        // Its own screen: "seat0 (login screen)" and ":0 (:0)" are the same person at the desk.
        if (p.from.startsWith(QLatin1Char(':')) || p.from == QLatin1String("login screen") || w.at(1).startsWith(QLatin1String("tty")) || w.at(1).startsWith(QLatin1String("seat"))) p.from.clear();
        if (p.from.isEmpty() && std::any_of(f.people.begin(), f.people.end(), [&p](const Person& o) { return o.name == p.name && o.from.isEmpty(); })) continue;
        f.people << p;
    }
    for (const QString& l : s.value(QStringLiteral("ping"))) {
        if (l.trimmed() == QLatin1String("asked")) f.internetAsked = true;
        else if (l.startsWith(QLatin1String("time="))) f.internet = l.mid(5).toDouble();
    }
    for (const QString& l : s.value(QStringLiteral("services"))) {
        const QStringList w = words(l);
        if (w.size() >= 2) f.services.insert(w.at(0), w.at(1));
    }
    for (const QString& l : s.value(QStringLiteral("docker"))) {
        if (l == QLatin1String("#answers")) f.docker = true;
        else if (l == QLatin1String("#denied")) f.dockerDenied = true;
        else if (const QStringList p = l.split(QLatin1Char('\t')); p.size() >= 4) f.containers << Container{p.at(0), p.at(1), p.at(2), p.at(3)};
    }
    std::stable_sort(f.containers.begin(), f.containers.end(), [](const Container& a, const Container& b) {
        const bool ra = a.state == QLatin1String("running"), rb = b.state == QLatin1String("running");
        return ra != rb ? !ra : a.name.compare(b.name, Qt::CaseInsensitive) < 0;   // the ones that don't run first: they matter
    });
    f.tailscale = s.value(QStringLiteral("tailscale")).value(0).trimmed();
    f.jellyfinVersion = s.value(QStringLiteral("jellyfin")).value(0).section(QLatin1Char('"'), 3, 3);
    return f;
}

int Facts::running() const
{
    return int(std::count_if(containers.cbegin(), containers.cend(), [](const Container& c) { return c.state == QLatin1String("running"); }));
}

QString Facts::jellyfin(bool* runs) const
{
    if (runs) *runs = false;
    const auto yes = [runs](const QString& t) {
        if (runs) *runs = true;
        return t;
    };
    if (services.value(QStringLiteral("jellyfin")) == QLatin1String("active")) return yes(QStringLiteral("Running"));
    for (const Container& c : containers)
        if (c.name.contains(QLatin1String("jellyfin"), Qt::CaseInsensitive) || c.image.contains(QLatin1String("jellyfin"), Qt::CaseInsensitive))
            return c.state == QLatin1String("running") ? yes(QStringLiteral("Running")) : QStringLiteral("Stopped");
    if (!jellyfinVersion.isEmpty()) return yes(QStringLiteral("Running"));
    return services.contains(QStringLiteral("jellyfin")) ? QStringLiteral("Stopped") : QString();
}

QString Facts::fileSharing(bool* runs) const
{
    if (runs) *runs = false;
    bool any = false;
    for (const char* s : {"smbd", "nfs-server"}) {
        const QString state = services.value(QString::fromLatin1(s));
        any = any || !state.isEmpty();
        if (state != QLatin1String("active")) continue;
        if (runs) *runs = true;
        return QStringLiteral("Running");
    }
    return any ? QStringLiteral("Stopped") : QString();
}

// ---------------------------------------------------------------------------------------------------------------
// What changes all the time

QString sampleCommand(bool withPrograms)
{
    QString c = QStringLiteral(
        "echo '@@up'; cat /proc/uptime 2>/dev/null; echo '@@load'; cat /proc/loadavg 2>/dev/null; echo '@@stat'; head -n 1 /proc/stat 2>/dev/null; "
        "echo '@@memory'; grep -E '^(MemTotal|MemAvailable|MemFree|SwapTotal|SwapFree):' /proc/meminfo 2>/dev/null; "
        // The real network cards. A server without one it can see (some virtual ones): the way to the internet.
        "echo '@@net'; n=0; for i in /sys/class/net/*; do [ -e \"$i/device\" ] || continue; n=1; "
        "echo \"${i##*/} $(cat \"$i/statistics/rx_bytes\") $(cat \"$i/statistics/tx_bytes\")\"; done 2>/dev/null; "
        "if [ $n = 0 ]; then i=$(ip route show default 2>/dev/null | sed -n 's/.* dev \\([^ ]*\\).*/\\1/p' | head -n 1); "
        "[ -n \"$i\" ] && echo \"$i $(cat /sys/class/net/$i/statistics/rx_bytes) $(cat /sys/class/net/$i/statistics/tx_bytes)\"; fi 2>/dev/null; ") + QLatin1String(kHeat) + QStringLiteral(
        // The files that copying programs of this user have open, how far they are, and whether they are written.
        "echo '@@moving'; ps -eo pid=,comm= 2>/dev/null | awk '$2 ~ /^(rsync|sftp-server|scp|cp|mv|curl|wget|wget2|aria2c|yt-dlp|ffmpeg|dd|rclone|unzip|unrar|7z|7za|7zz|tar)$/ {print $1, $2}' | head -n 24 | "
        "while read -r p c; do [ -r /proc/$p/fd ] || continue; for f in /proc/$p/fd/*; do l=$(readlink \"$f\" 2>/dev/null); "
        "case \"$l\" in ''|/dev/*|/proc/*|/sys/*|/run/*|/etc/*|/usr/*|/lib*|/var/log/*|/var/lib/*|*' (deleted)'|*.log) continue;; /*) ;; *) continue;; esac; [ -f \"$f\" ] || continue; "
        "printf '%s\\t%s\\t%s\\t%s\\n' \"$c\" \"$(awk '/^pos:/{p=$2} /^flags:/{f=$2} END{print p, f}' /proc/$p/fdinfo/${f##*/} 2>/dev/null)\" \"$(stat -Lc %s \"$f\" 2>/dev/null)\" \"$l\"; done; done | head -n 30; "
        "echo '@@upkeep'; ps -eo comm= 2>/dev/null | grep -xE 'apt|apt-get|aptitude|dpkg|dnf|yum|pacman|zypper|borg|restic|duplicity|snapraid|rsnapshot|fsck.*|e2fsck|ntfsfix' | sort -u; ");
    if (withPrograms)
        c += QStringLiteral(
            "echo '@@programs'; cat /proc/[0-9]*/stat 2>/dev/null | sed -E 's/^([0-9]+) \\((.*)\\) [A-Za-z] /\\1\\t\\2\\t/' | "
            "awk -F'\\t' '{n=split($3,a,\" \"); if (n > 20 && a[11] + a[12] > 0) print $1 \"\\t\" $2 \"\\t\" a[11] + a[12] \"\\t\" a[21]}'; ");
    return c + QStringLiteral("echo '@@end'");
}

Sample parseSample(const QString& output)
{
    const QHash<QString, QStringList> s = sections(output);
    Sample a;
    const QStringList stat = words(s.value(QStringLiteral("stat")).value(0));   // cpu user nice system idle iowait irq softirq steal
    a.up = words(s.value(QStringLiteral("up")).value(0)).value(0).toDouble();
    a.ok = a.up > 0;
    const QStringList load = words(s.value(QStringLiteral("load")).value(0));
    a.load1 = load.value(0).toDouble();
    a.load5 = load.value(1).toDouble();
    a.load15 = load.value(2).toDouble();
    for (int i = 1; i < stat.size() && i <= 8; ++i) {
        const quint64 t = stat.at(i).toULongLong();
        a.cpuAll += t;
        if (i != 4 && i != 5) a.cpuBusy += t;   // (waiting for a disk is no work for the processor)
    }
    QHash<QString, qint64> memory;
    for (const QString& l : s.value(QStringLiteral("memory"))) memory.insert(l.section(QLatin1Char(':'), 0, 0), words(l.section(QLatin1Char(':'), 1)).value(0).toLongLong() * 1024);
    a.memoryTotal = memory.value(QStringLiteral("MemTotal"));
    a.memoryFree = memory.value(QStringLiteral("MemAvailable"), memory.value(QStringLiteral("MemFree")));
    a.swapTotal = memory.value(QStringLiteral("SwapTotal"));
    a.swapFree = memory.value(QStringLiteral("SwapFree"));
    for (const QString& l : s.value(QStringLiteral("net"))) {
        const QStringList w = words(l);
        a.netIn += w.value(1).toULongLong();
        a.netOut += w.value(2).toULongLong();
    }
    QHash<QString, int> seen;
    for (const QString& l : s.value(QStringLiteral("heat"))) {
        const QStringList p = l.split(QLatin1Char('\t'));
        bool good = false;
        const double c = p.value(2).trimmed().toDouble(&good) / 1000.0;
        QString name = sensorName(p.value(0).trimmed(), p.value(1).trimmed());
        if (!good || c <= 0 || c > 150 || name.isEmpty()) continue;
        if (const int n = ++seen[name]; n > 1) name += QStringLiteral(" %1").arg(n);
        a.temperatures << Temperature{name, c};
    }
    std::stable_sort(a.temperatures.begin(), a.temperatures.end(), [](const Temperature& x, const Temperature& y) {
        return (x.name == QLatin1String("Processor")) > (y.name == QLatin1String("Processor"));
    });
    for (const QString& l : s.value(QStringLiteral("moving"))) {
        const QStringList p = l.split(QLatin1Char('\t'));
        if (p.size() < 4) continue;
        Moving m;
        m.program = p.at(0);
        const QStringList w = words(p.at(1));
        m.at = w.value(0).toLongLong();
        m.in = (w.value(1).toLongLong(nullptr, 8) & 3) != 0;   // O_WRONLY or O_RDWR
        m.size = p.at(2).toLongLong();
        m.path = QStringList(p.mid(3)).join(QLatin1Char('\t'));
        // One file, however often it's open.
        if (std::none_of(a.moving.cbegin(), a.moving.cend(), [&m](const Moving& o) { return o.path == m.path && o.in == m.in; })) a.moving << m;
    }
    for (const QString& l : s.value(QStringLiteral("upkeep"))) a.upkeep << l.trimmed();
    for (const QString& l : s.value(QStringLiteral("programs"))) {
        const QStringList p = l.split(QLatin1Char('\t'));
        if (p.size() < 4) continue;
        a.programs << Program{p.at(0).toInt(), p.at(1), p.at(2).toULongLong(), p.at(3).toLongLong() * 4096};
    }
    return a;
}

QString Moving::name() const
{
    const QString n = path.section(QLatin1Char('/'), -1);
    static const QRegularExpression part(QStringLiteral("^\\.(.+)\\.[A-Za-z0-9]{6}$"));   // rsync's name while it writes
    const QRegularExpressionMatch m = part.match(n);
    return in && m.hasMatch() ? m.captured(1) : n;
}

// ---------------------------------------------------------------------------------------------------------------

void Meter::clear() { *this = Meter(); }

void Meter::add(const Sample& s)
{
    if (!s.ok) return;
    const double seconds = s.up - m_last.up;
    // The server started again, or it's another one: from the start.
    if (m_last.ok && (seconds < 0 || s.cpuAll < m_last.cpuAll)) clear();
    if (m_last.ok && seconds > 0.2) {
        m_allBetween = s.cpuAll - m_last.cpuAll;
        if (m_allBetween > 0) m_cpu = qBound(0.0, 100.0 * double(s.cpuBusy - m_last.cpuBusy) / double(m_allBetween), 100.0);
        // (A network card that went away takes its numbers with it.)
        m_in = s.netIn >= m_last.netIn ? double(s.netIn - m_last.netIn) / seconds : 0;
        m_out = s.netOut >= m_last.netOut ? double(s.netOut - m_last.netOut) / seconds : 0;
        const auto keep = [](QList<double>& l, double v) {
            l << v;
            while (l.size() > kKept) l.removeFirst();
        };
        keep(m_cpuPast, qMax(0.0, m_cpu));
        keep(m_inPast, m_in);
        keep(m_outPast, m_out);
        m_before.clear();
        for (const Program& p : std::as_const(m_last.programs)) m_before.insert(p.pid, p.ticks);
        m_last = s;
        keep(m_memoryPast, memory());
        return;
    }
    if (!m_last.ok) {
        m_last = s;
        m_memoryPast = {memory()};
    }
}

double Meter::memory() const { return m_last.memoryTotal > 0 ? 100.0 * double(m_last.memoryTotal - m_last.memoryFree) / double(m_last.memoryTotal) : 0; }

QList<Meter::Busy> Meter::busiest(int most) const
{
    QHash<QString, Busy> byName;   // a program with several processes counts once
    if (m_allBetween > 0)
        for (const Program& p : m_last.programs) {
            const auto before = m_before.constFind(p.pid);
            if (before == m_before.cend() || p.ticks <= *before) continue;
            Busy& b = byName[p.name];
            b.name = p.name;
            b.percent += 100.0 * double(p.ticks - *before) / double(m_allBetween);
            b.memory += p.memory;
        }
    QList<Busy> l = byName.values();
    std::sort(l.begin(), l.end(), [](const Busy& a, const Busy& b) { return a.percent != b.percent ? a.percent > b.percent : a.name < b.name; });
    return l.mid(0, most);
}

QList<Meter::Busy> Meter::largest(int most) const
{
    QHash<QString, Busy> byName;
    for (const Program& p : m_last.programs) {
        Busy& b = byName[p.name];
        b.name = p.name;
        b.memory += p.memory;
    }
    QList<Busy> l = byName.values();
    std::sort(l.begin(), l.end(), [](const Busy& a, const Busy& b) { return a.memory != b.memory ? a.memory > b.memory : a.name < b.name; });
    return l.mid(0, most);
}

// ---------------------------------------------------------------------------------------------------------------

namespace {
QString some(qint64 n, const char* one, const char* many) { return QStringLiteral("%1 %2").arg(n).arg(QLatin1String(n == 1 ? one : many)); }
}

QString upText(double seconds)
{
    const qint64 minutes = qint64(seconds) / 60, hours = minutes / 60, days = hours / 24;
    if (days > 0) return hours % 24 ? some(days, "day", "days") + QStringLiteral(", ") + some(hours % 24, "hour", "hours") : some(days, "day", "days");
    if (hours > 0) return minutes % 60 ? some(hours, "hour", "hours") + QStringLiteral(", ") + some(minutes % 60, "minute", "minutes") : some(hours, "hour", "hours");
    return minutes > 0 ? some(minutes, "minute", "minutes") : QStringLiteral("less than a minute");
}

QString upShort(double seconds)
{
    const QString t = upText(seconds);
    return t.section(QStringLiteral(", "), 0, 0);
}

QString soldSize(qint64 bytes)
{
    // Disks are sold by 1000s: 24,000,277,250,048 bytes is a 24 TB disk.
    const double gb = double(bytes) / 1e9;
    if (gb >= 950) {
        const double tb = gb / 1000, half = std::round(tb * 2) / 2;
        const double shown = std::abs(tb - half) < 0.06 ? half : std::round(tb * 10) / 10;
        return QStringLiteral("%1 TB").arg(QString::number(shown, 'g', 4));
    }
    return QStringLiteral("%1 GB").arg(qRound(gb));
}

}  // namespace core::facts
