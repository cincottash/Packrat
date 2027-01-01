#include "Smart.h"

#include "NaturalOrder.h"
#include "ServerFacts.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace core::smart {

namespace {

QString number(qint64 n) { return QLocale(QLocale::English, QLocale::UnitedStates).toString(n); }
QString some(qint64 n, const char* one, const char* many) { return QStringLiteral("%1 %2").arg(number(n), QLatin1String(n == 1 ? one : many)); }

// smartctl writes big numbers as numbers and, those over 53 bits, as text too. Some makers keep other things in the upper
// half of a raw value: only the lower half counts.
qint64 raw(const QJsonObject& attribute, qint64 mask = 0xffffffffLL)
{
    return qint64(attribute.value(QLatin1String("raw")).toObject().value(QLatin1String("value")).toDouble(0)) & mask;
}

int whole(const QJsonValue& v) { return v.isDouble() ? int(qBound(-1.0, v.toDouble(), 2e9)) : -1; }
qint64 large(const QJsonValue& v)
{
    if (v.isString()) return v.toString().toLongLong();
    return v.isDouble() ? qint64(v.toDouble()) : -1;
}

// The newest test that came to an end: one that was stopped halfway says nothing.
void readTests(Disk& d, const QJsonArray& table, const char* result, const char* hours, const QList<int>& failed, int shift)
{
    for (const QJsonValue& v : table) {
        const QJsonObject o = v.toObject(), r = o.value(QLatin1String(result)).toObject();
        const int value = r.value(QLatin1String("value")).toInt(-1);
        if (value < 0) continue;
        const int what = value >> shift;
        const bool bad = failed.contains(what);
        if (what != 0 && !bad) continue;
        QString said = r.value(QLatin1String("string")).toString().trimmed();
        said.remove(QRegularExpression(QStringLiteral("^Completed( with)?:?\\s*"), QRegularExpression::CaseInsensitiveOption));
        d.testFailed = bad;
        d.test = !bad ? QStringLiteral("Passed") : said.isEmpty() ? QStringLiteral("Failed") : QStringLiteral("Failed: ") + said;
        d.testHours = whole(o.value(QLatin1String(hours)));
        return;
    }
}

bool isNoDisk(const QString& name)
{
    static const QRegularExpression own(QStringLiteral("^(loop|ram|zram|md|dm-|sr|fd|nbd|zd|rbd|drbd|mmcblk\\d+boot|mmcblk\\d+rpmb)"));
    return own.match(name).hasMatch();
}

bool isOwnFolder(const QString& mount)
{
    return !mount.startsWith(QLatin1Char('/')) || mount == QLatin1String("/boot") || mount.startsWith(QLatin1String("/boot/")) || mount.startsWith(QLatin1String("/efi")) ||
           mount.startsWith(QLatin1String("/snap/")) || mount.startsWith(QLatin1String("/var/lib/docker")) || mount.startsWith(QLatin1String("/usr/lib/wsl")) ||
           mount.startsWith(QLatin1String("/mnt/wsl"));
}

}  // namespace

QString driveName(const QString& mount)
{
    if (mount == QLatin1String("/")) return QStringLiteral("System Drive");
    QString n = mount.section(QLatin1Char('/'), -1);
    if (n.isEmpty()) return mount;
    static const QRegularExpression plain(QStringLiteral("^\\p{L}+$"));
    if (!plain.match(n).hasMatch() || n.contains(QLatin1String("drive"), Qt::CaseInsensitive) || n.contains(QLatin1String("disk"), Qt::CaseInsensitive)) return n;
    n[0] = n.at(0).toUpper();
    return n + QStringLiteral(" Drive");
}

QString Disk::id() const { return !serial.isEmpty() ? serial : model + QLatin1Char('@') + dev; }

QString Disk::about() const
{
    QStringList l;
    if (!kind.isEmpty()) l << kind;
    if (size > 0) l << facts::soldSize(size);
    return l.join(QStringLiteral(", "));
}

QString ageText(int hours)
{
    if (hours < 0) return {};
    const double days = hours / 24.0;
    if (days < 1) return some(hours, "hour", "hours");
    if (days < 60) return some(qint64(days), "day", "days");
    if (days < 365) return some(qint64(days / 30.44), "month", "months");
    return QLocale(QLocale::English, QLocale::UnitedStates).toString(days / 365.25, 'f', 1) + QStringLiteral(" years");
}

// ---------------------------------------------------------------------------------------------------------------
// The question

QString command()
{
    // `sudo -n` never asks for a password: it works or it doesn't. Two refusals without an answer end it, so the server's
    // log gets two lines a day at most. Nothing here starts a self-test, changes a setting or wakes a drive up.
    return QStringLiteral(
        "PATH=\"$PATH:/usr/local/sbin:/usr/sbin:/sbin\"; export LC_ALL=C; t=; command -v timeout >/dev/null 2>&1 && t='timeout 30'; "
        "echo '@@disks'; lsblk -Pb -o NAME,KNAME,PKNAME,TYPE,SIZE,ROTA,TRAN,MODEL,SERIAL,FSTYPE,LABEL,MOUNTPOINT 2>/dev/null || lsblk -Pb -o NAME,KNAME,PKNAME,TYPE,SIZE,ROTA,MODEL,MOUNTPOINT 2>/dev/null; "
        "echo '@@tool'; s=$(command -v smartctl 2>/dev/null) && echo \"at:$s\"; echo \"user:$(id -un)\"; echo \"number:$(id -u)\"; "
        "for p in apt-get dnf yum pacman zypper apk; do command -v $p >/dev/null 2>&1 && { echo \"with:$p\"; break; }; done; "
        "echo '@@read'; [ -n \"$s\" ] && { r=; n=0; one=; [ \"$(id -u)\" = 0 ] || r='sudo -n'; "
        "for d in $(lsblk -dn -o KNAME,TYPE 2>/dev/null | awk '$2 == \"disk\" {print $1}'); do "
        "case $d in loop*|ram*|zram*|md*|dm-*|sr*|fd*|nbd*|zd*|vd*|xvd*|mmcblk*) continue;; esac; "
        "o=$($t $r \"$s\" -n standby -a -j \"/dev/$d\" 2>&1 </dev/null); "
        "case \"$o\" in *'\"smartctl\"'*|*'smartctl '[56].*|'') ;; *) [ -n \"$r\" ] && { echo \"#denied $d\"; n=$((n+1)); [ -z \"$one\" ] && [ $n -ge 2 ] && break; continue; };; esac; "
        "case \"$o\" in *'pecify device type'*|*'nknown USB bridge'*) p=$($t $r \"$s\" -n standby -a -j -d sat \"/dev/$d\" 2>&1 </dev/null); case \"$p\" in *'\"smartctl\"'*) o=$p;; esac;; esac; "
        "one=1; echo \"#disk $d\"; printf '%s\\n' \"$o\"; done; }; echo '@@end'");
}

QString Answer::command() const
{
    if (way == Way::Missing) {
        if (packages == QLatin1String("dnf")) return QStringLiteral("sudo dnf install smartmontools");
        if (packages == QLatin1String("yum")) return QStringLiteral("sudo yum install smartmontools");
        if (packages == QLatin1String("pacman")) return QStringLiteral("sudo pacman -S smartmontools");
        if (packages == QLatin1String("zypper")) return QStringLiteral("sudo zypper install smartmontools");
        if (packages == QLatin1String("apk")) return QStringLiteral("sudo apk add smartmontools");
        return QStringLiteral("sudo apt install smartmontools");
    }
    if (refused.isEmpty() || tool.isEmpty() || user.isEmpty()) return {};
    // Exactly these questions and nothing else: no pattern that would let more through. `visudo -c` checks the line before
    // it counts, since a broken one could lock everybody out of sudo.
    static const QRegularExpression plainPath(QStringLiteral("^/[A-Za-z0-9/_.-]+$")), plainName(QStringLiteral("^[A-Za-z0-9_][A-Za-z0-9_.-]*$|^#\\d+$")), plainDev(QStringLiteral("^[a-z0-9]+$"));
    if (!plainPath.match(tool).hasMatch() || !plainName.match(user).hasMatch()) return {};
    QStringList may;
    for (const Disk& d : disks) {
        if (isNoDisk(d.dev) || !plainDev.match(d.dev).hasMatch() || d.kind == QLatin1String("Virtual Disk") || d.kind == QLatin1String("Memory Card")) continue;
        may << QStringLiteral("%1 -n standby -a -j /dev/%2").arg(tool, d.dev);
        if (d.kind.startsWith(QLatin1String("USB"))) may << QStringLiteral("%1 -n standby -a -j -d sat /dev/%2").arg(tool, d.dev);
    }
    if (may.isEmpty()) return {};
    return QStringLiteral("f=$(mktemp) && echo '%1 ALL=(root) NOPASSWD: %2' > \"$f\" && sudo visudo -cf \"$f\" && sudo install -o root -g root -m 440 \"$f\" /etc/sudoers.d/packrat-drives; rm -f \"$f\"")
        .arg(user, may.join(QStringLiteral(", ")));
}

// ---------------------------------------------------------------------------------------------------------------
// The answers

void readJson(Disk& d, const QByteArray& json, const QDateTime& now)
{
    d.state = State::Silent;
    // (A warning of sudo or of a library can stand before it.)
    const qsizetype from = json.indexOf('{'), to = json.lastIndexOf('}');
    const QJsonObject o = from >= 0 && to > from ? QJsonDocument::fromJson(json.mid(from, to - from + 1)).object() : QJsonObject();
    if (o.isEmpty()) {
        static const QRegularExpression old(QStringLiteral("^smartctl [56]\\."), QRegularExpression::MultilineOption);
        const QString said = QString::fromUtf8(json).trimmed();
        d.why = said.contains(old) ? QStringLiteral("The server's smartctl is too old: version 7 or newer is needed.") : said.section(QLatin1Char('\n'), 0, 0).left(200);
        return;
    }
    const QJsonObject ctl = o.value(QLatin1String("smartctl")).toObject(), ata = o.value(QLatin1String("ata_smart_attributes")).toObject(),
                      nvme = o.value(QLatin1String("nvme_smart_health_information_log")).toObject();
    QString error;
    bool sleeps = false;
    for (const QJsonValue& v : ctl.value(QLatin1String("messages")).toArray()) {
        const QString s = v.toObject().value(QLatin1String("string")).toString();
        if (s.contains(QLatin1String("STANDBY")) || s.contains(QLatin1String("SLEEP"))) sleeps = true;
        else if (error.isEmpty() && v.toObject().value(QLatin1String("severity")).toString() == QLatin1String("error")) error = s;
    }
    const QJsonValue status = o.value(QLatin1String("smart_status")).toObject().value(QLatin1String("passed"));
    const bool says = !ata.isEmpty() || !nvme.isEmpty() || status.isBool() || o.contains(QLatin1String("scsi_grown_defect_list")) || o.contains(QLatin1String("scsi_error_counter_log"));
    if (!says) {
        // -n standby: a drive that sleeps ends it with the number 2 and no error; so does its power mode, where it is named.
        const QString mode = o.value(QLatin1String("power_mode")).toObject().value(QLatin1String("name")).toString();
        sleeps = sleeps || mode.contains(QLatin1String("STANDBY"), Qt::CaseInsensitive) || mode.contains(QLatin1String("SLEEP"), Qt::CaseInsensitive);
        if (!sleeps && error.isEmpty() && ctl.value(QLatin1String("exit_status")).toInt() == 2) sleeps = true;
        d.state = sleeps ? State::Asleep : State::Silent;
        if (!sleeps) d.why = error.left(200);
        return;
    }
    d.state = State::Read;
    d.read = now;
    d.passed = status.isBool() ? (status.toBool() ? 1 : 0) : -1;
    d.hours = whole(o.value(QLatin1String("power_on_time")).toObject().value(QLatin1String("hours")));
    d.celsius = whole(o.value(QLatin1String("temperature")).toObject().value(QLatin1String("current")));
    if (d.celsius <= 0 || d.celsius > 120) d.celsius = -1;      // (some USB cases say 0)
    if (d.model.isEmpty()) d.model = o.value(QLatin1String("model_name")).toString();
    if (d.serial.isEmpty()) d.serial = o.value(QLatin1String("serial_number")).toString().trimmed();

    for (const QJsonValue& v : ata.value(QLatin1String("table")).toArray()) {
        const QJsonObject a = v.toObject();
        switch (a.value(QLatin1String("id")).toInt()) {
        case 5: d.bad = raw(a); break;
        case 187: d.reported = raw(a); break;
        case 188: d.timeouts = raw(a, 0xffff); break;           // (Seagate counts three things in one number)
        case 197: d.pending = raw(a); break;
        case 198: d.unreadable = raw(a); break;
        case 199: d.cable = raw(a); break;
        default: break;
        }
        // Only those the maker calls a sign of failing: an old-age value under its limit is just old age.
        if (a.value(QLatin1String("when_failed")).toString() == QLatin1String("now") && a.value(QLatin1String("flags")).toObject().value(QLatin1String("prefailure")).toBool())
            d.below = a.value(QLatin1String("name")).toString();
    }
    d.wear = whole(o.value(QLatin1String("endurance_used")).toObject().value(QLatin1String("current_percent")));
    readTests(d, o.value(QLatin1String("ata_smart_self_test_log")).toObject().value(QLatin1String("standard")).toObject().value(QLatin1String("table")).toArray(), "status", "lifetime_hours",
              {3, 4, 5, 6, 7, 8}, 4);

    if (!nvme.isEmpty()) {
        d.nvme = true;
        d.warning = whole(nvme.value(QLatin1String("critical_warning")));
        d.spare = whole(nvme.value(QLatin1String("available_spare")));
        d.spareLimit = whole(nvme.value(QLatin1String("available_spare_threshold")));
        d.wear = whole(nvme.value(QLatin1String("percentage_used")));
        d.mediaErrors = large(nvme.value(QLatin1String("media_errors")));
        if (d.hours < 0) d.hours = whole(nvme.value(QLatin1String("power_on_hours")));
        readTests(d, o.value(QLatin1String("nvme_self_test_log")).toObject().value(QLatin1String("table")).toArray(), "self_test_result", "power_on_hours", {5, 6, 7}, 0);
    }

    if (o.contains(QLatin1String("scsi_grown_defect_list"))) d.bad = large(o.value(QLatin1String("scsi_grown_defect_list")));
    if (const QJsonObject log = o.value(QLatin1String("scsi_error_counter_log")).toObject(); !log.isEmpty()) {
        qint64 all = 0;
        for (const char* k : {"read", "write", "verify"}) all += qMax(0LL, large(log.value(QLatin1String(k)).toObject().value(QLatin1String("total_uncorrected_errors"))));
        d.reported = all;
    }
    if (const QJsonValue v = o.value(QLatin1String("scsi_percentage_used_endurance_indicator")); v.isDouble()) d.wear = whole(v);
}

Answer parse(const QString& output, const QDateTime& now)
{
    const QHash<QString, QStringList> s = facts::sections(output);
    Answer a;
    a.ok = s.contains(QStringLiteral("tool"));
    if (!a.ok) return a;
    QString uid;
    for (const QString& l : s.value(QStringLiteral("tool"))) {
        const QString k = l.section(QLatin1Char(':'), 0, 0), v = l.section(QLatin1Char(':'), 1).trimmed();
        if (k == QLatin1String("at")) a.tool = v;
        else if (k == QLatin1String("user")) a.user = v;
        else if (k == QLatin1String("number")) uid = v;
        else if (k == QLatin1String("with")) a.packages = v;
    }
    static const QRegularExpression plain(QStringLiteral("^[A-Za-z0-9_][A-Za-z0-9_.-]*$"));
    if (!plain.match(a.user).hasMatch() && !uid.isEmpty()) a.user = QLatin1Char('#') + uid;

    // The disks, and what is mounted of each: a partition, or something that is made of several of them (RAID, LVM).
    QList<QHash<QString, QString>> rows;
    QHash<QString, QStringList> parents;
    for (const QString& l : s.value(QStringLiteral("disks"))) {
        rows << facts::pairs(l);
        if (const QString up = rows.last().value(QStringLiteral("PKNAME")); !up.isEmpty()) parents[rows.last().value(QStringLiteral("KNAME"))] << up;
    }
    for (const QHash<QString, QString>& r : std::as_const(rows)) {
        const QString name = r.value(QStringLiteral("KNAME"));
        if (r.value(QStringLiteral("TYPE")) != QLatin1String("disk") || name.isEmpty() || isNoDisk(name) || r.value(QStringLiteral("SIZE")).toLongLong() <= 0) continue;
        if (std::any_of(a.disks.cbegin(), a.disks.cend(), [&name](const Disk& d) { return d.dev == name; })) continue;
        Disk d;
        d.dev = name;
        d.kind = facts::diskKind(r);
        d.model = r.value(QStringLiteral("MODEL"));
        d.model.replace(QLatin1Char('_'), QLatin1Char(' '));
        d.serial = r.value(QStringLiteral("SERIAL"));
        d.size = r.value(QStringLiteral("SIZE")).toLongLong();
        a.disks << d;
    }
    const auto disksOf = [&parents](const QString& name) {
        QSet<QString> all{name};
        QStringList next{name};
        while (!next.isEmpty())
            for (const QString& up : parents.value(next.takeFirst()))
                if (!all.contains(up)) {
                    all << up;
                    next << up;
                }
        return all;
    };
    QHash<QString, QString> labels;                                  // a pool's name, of a part of it that isn't mounted itself
    for (const QHash<QString, QString>& r : std::as_const(rows)) {
        const QString mount = r.value(QStringLiteral("MOUNTPOINT")), type = r.value(QStringLiteral("FSTYPE")), label = r.value(QStringLiteral("LABEL"));
        const bool part = type == QLatin1String("zfs_member") || type == QLatin1String("btrfs");
        const bool counts = !mount.isEmpty() && !isOwnFolder(mount);
        if (!counts && !(part && !label.isEmpty())) continue;
        const QSet<QString> of = disksOf(r.value(QStringLiteral("KNAME")));
        for (Disk& d : a.disks) {
            if (!of.contains(d.dev)) continue;
            if (counts && !d.mounts.contains(mount)) d.mounts << mount;
            if (part && !label.isEmpty()) labels.insert(d.dev, label);
        }
    }
    QHash<QString, int> many;
    for (Disk& d : a.disks) {
        std::sort(d.mounts.begin(), d.mounts.end(), [](const QString& x, const QString& y) { return x.size() != y.size() ? x.size() < y.size() : x < y; });
        d.name = !d.mounts.isEmpty() ? driveName(d.mounts.first()) : labels.contains(d.dev) ? driveName(QLatin1Char('/') + labels.value(d.dev)) : !d.model.isEmpty() ? d.model : d.dev;
        ++many[d.name];
    }
    QHash<QString, int> at;
    for (Disk& d : a.disks)                                          // the drives of a RAID: "Media Drive 1", "Media Drive 2"
        if (const QString n = d.name; many.value(n) > 1) d.name = QStringLiteral("%1 %2").arg(n).arg(++at[n]);
    std::stable_sort(a.disks.begin(), a.disks.end(), [](const Disk& x, const Disk& y) {
        const bool sx = x.mounts.contains(QLatin1String("/")), sy = y.mounts.contains(QLatin1String("/"));
        return sx != sy ? sx : naturalCompare(x.name, y.name) < 0;
    });

    QString of;
    QByteArray json;
    const auto finish = [&] {
        for (Disk& d : a.disks)
            if (d.dev == of) readJson(d, json, now);
        of.clear();
        json.clear();
    };
    for (const QString& l : s.value(QStringLiteral("read"))) {
        if (l.startsWith(QLatin1String("#disk "))) {
            finish();
            of = l.mid(6).trimmed();
        } else if (l.startsWith(QLatin1String("#denied"))) {
            finish();
            a.refused << l.mid(7).trimmed();
        } else if (!of.isEmpty()) {
            json += l.toUtf8() + '\n';
        }
    }
    finish();
    const bool any = std::any_of(a.disks.cbegin(), a.disks.cend(), [](const Disk& d) { return d.kind != QLatin1String("Virtual Disk") && d.kind != QLatin1String("Memory Card"); });
    a.way = !any ? Way::None : a.tool.isEmpty() ? Way::Missing : !a.refused.isEmpty() ? Way::Denied : Way::Works;
    return a;
}

void keep(QList<Disk>& now, const QList<Disk>& before)
{
    for (Disk& d : now) {
        if (d.state == State::Read) continue;
        for (const Disk& b : before) {
            if (b.id() != d.id() || !b.known()) continue;
            Disk k = b;
            k.dev = d.dev;
            k.kind = d.kind;
            k.model = d.model;
            k.serial = d.serial;
            k.size = d.size;
            k.mounts = d.mounts;
            k.name = d.name;
            k.state = d.state;
            k.why = d.why;
            d = k;
            break;
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------
// What it means

Verdict judge(const Disk& d, const Disk* before)
{
    Verdict v;
    if (!d.known()) {
        v.word = d.state == State::Asleep ? QStringLiteral("Asleep") : QStringLiteral("Doesn't Say");
        return v;
    }
    const auto is = [&v](Level level, const QString& word, const QString& says, const QString& text, bool urgent) {
        v.level = level;
        v.word = word;
        v.says = says;
        v.text = text;
        v.urgent = urgent;
        return v;
    };
    const QString replace = QStringLiteral("It still works. Copy what matters, then replace it."), now = QStringLiteral("Copy what matters off it now, then replace it.");
    // NVMe: bit 1 only says it is too hot now; the others are about the drive itself.
    const bool warns = d.warning > 0 && (d.warning & ~0x02) != 0;
    if (d.spare >= 0 && d.spareLimit > 0 && d.spare < d.spareLimit) return is(Level::Failing, QStringLiteral("Failing"), QStringLiteral("has no spare room left for broken blocks"), now, true);
    if (warns || (d.passed == 0 && !d.nvme)) {
        if (d.warning > 0 && (d.warning & 0x08)) return is(Level::Failing, QStringLiteral("Read Only"), QStringLiteral("can't be written to any more"), now, true);
        return is(Level::Failing, QStringLiteral("Failing"), QStringLiteral("says that it is failing"), now, true);
    }
    if (!d.below.isEmpty()) return is(Level::Failing, QStringLiteral("Failing"), QStringLiteral("is under its maker's limit"), now, true);
    const qint64 lost = qMax(d.pending, d.unreadable);
    if (d.bad > 0) {
        QString text = replace;
        if (lost > 0) text = QStringLiteral("%1 more can't be read: a file there may be damaged. Copy what matters, then replace it.").arg(some(lost, "sector", "sectors"));
        return is(Level::Look, some(d.bad, "Bad Sector", "Bad Sectors"), QStringLiteral("has ") + some(d.bad, "bad sector", "bad sectors"), text, true);
    }
    if (lost > 0)
        return is(Level::Look, some(lost, "Unreadable Sector", "Unreadable Sectors"), QStringLiteral("has ") + some(lost, "sector it can't read", "sectors it can't read"),
                  QStringLiteral("A file there may be damaged. Copy what matters, then replace it."), true);
    if (const qint64 errors = d.nvme ? d.mediaErrors : d.reported; errors > 0)
        return is(Level::Look, some(errors, "Read Error", "Read Errors"), QStringLiteral("had ") + some(errors, "error it couldn't correct", "errors it couldn't correct"), replace, true);
    if (d.testFailed) return is(Level::Look, QStringLiteral("Self-Test Failed"), QStringLiteral("failed its self-test"), replace, true);
    if (d.wear >= 100)
        return is(Level::Look, QStringLiteral("Worn Out"), QStringLiteral("is worn out"), QStringLiteral("It has written all it was made for. It can go on for a while, but plan for a new one."), false);
    if (d.wear >= 90) return is(Level::Look, QStringLiteral("%1% Worn").arg(d.wear), QStringLiteral("is almost worn out"), QStringLiteral("It has written most of what it was made for. Plan for a new one."), false);
    if (before && before->cable >= 0 && d.cable > before->cable)
        return is(Level::Look, QStringLiteral("Check the Cable"), QStringLiteral("has trouble with its cable"),
                  QStringLiteral("%1 on the way to it since the last look. Turn the server off and push the cable in, or use a new one.").arg(some(d.cable - before->cable, "error", "errors")), false);
    v.level = Level::Good;
    v.word = QStringLiteral("Good");
    v.text = QStringLiteral("Nothing it says about itself is a reason to worry.");
    return v;
}

QList<Value> values(const Disk& d)
{
    QList<Value> l;
    const auto add = [&l](const QString& name, const QString& value, const QString& meaning, Level level = Level::Good) { l << Value{name, value, meaning, level}; };
    if (!d.known()) return l;
    if (d.passed >= 0)
        add(QStringLiteral("Its Own Verdict"), d.passed ? QStringLiteral("Good") : QStringLiteral("Failing"), QStringLiteral("What the drive says about itself. Many fail without ever saying so."),
            d.passed ? Level::Good : Level::Failing);
    if (!d.below.isEmpty()) add(QStringLiteral("Under Its Limit"), d.below, QStringLiteral("A value the maker calls a sign of failing."), Level::Failing);
    if (d.nvme && d.warning >= 0) {
        QStringList w;
        if (d.warning & 0x01) w << QStringLiteral("Spare Blocks Low");
        if (d.warning & 0x02) w << QStringLiteral("Too Hot");
        if (d.warning & 0x04) w << QStringLiteral("Not Reliable");
        if (d.warning & 0x08) w << QStringLiteral("Read Only");
        if (d.warning & ~0x0f) w << QStringLiteral("Its Memory Backup Failed");
        add(QStringLiteral("Warnings"), w.isEmpty() ? QStringLiteral("None") : w.join(QStringLiteral(", ")), QStringLiteral("What the drive warns about right now."),
            d.warning == 0 ? Level::Good : (d.warning & ~0x02) ? Level::Failing : Level::Look);
    }
    const auto count = [&](const char* name, qint64 n, const char* meaning, Level bad = Level::Look) {
        if (n >= 0) add(QString::fromLatin1(name), number(n), QString::fromLatin1(meaning), n > 0 ? bad : Level::Good);
    };
    count("Bad Sectors", d.bad, "Places that broke and were replaced by spare ones. More than none: it is getting old.");
    count("Waiting Sectors", d.pending, "Places it couldn't read. They are replaced when they are written to again.");
    count("Unreadable Sectors", d.unreadable, "Places it couldn't read when it checked itself.");
    count("Errors Not Corrected", d.nvme ? d.mediaErrors : d.reported, "Times it couldn't give back what was written.");
    if (d.wear >= 0)
        add(QStringLiteral("Worn"), QStringLiteral("%1%").arg(d.wear), QStringLiteral("How much it has written, of what it was made for. It can go past 100%."), d.wear >= 90 ? Level::Look : Level::Good);
    if (d.spare >= 0)
        add(QStringLiteral("Spare Blocks Left"), QStringLiteral("%1%").arg(d.spare), d.spareLimit > 0 ? QStringLiteral("For blocks that break. Under %1% it should be replaced.").arg(d.spareLimit) : QStringLiteral("For blocks that break."),
            d.spareLimit > 0 && d.spare < d.spareLimit ? Level::Failing : Level::Good);
    count("Cable Errors", d.cable, "Errors on the way to the drive, since it was new. Only a number that grows means a bad cable.", Level::Good);
    count("Slow Commands", d.timeouts, "Commands that took too long. A few are normal, often after the power went off.", Level::Good);
    if (d.celsius >= 0) add(QStringLiteral("Temperature"), QStringLiteral("%1 °C").arg(d.celsius), d.nvme ? QStringLiteral("Up to about 70 °C is normal.") : QStringLiteral("Up to about 50 °C is normal."));
    if (d.hours >= 0) add(QStringLiteral("In Use For"), ageText(d.hours), QStringLiteral("%1 with the power on.").arg(some(d.hours, "hour", "hours")));
    if (!d.test.isEmpty()) {
        const qint64 ago = d.testHours >= 0 && d.hours >= d.testHours ? d.hours - d.testHours : -1;
        add(QStringLiteral("Last Self-Test"), d.test, ago < 0 ? QStringLiteral("A check the drive does automatically.") : ago < 1 ? QStringLiteral("Less than an hour ago.") : QStringLiteral("%1 of running time ago.").arg(ageText(int(ago))),
            d.testFailed ? Level::Look : Level::Good);
    } else {
        add(QStringLiteral("Last Self-Test"), QStringLiteral("None"), QStringLiteral("Nobody has started one yet, or the drive doesn't tell."));
    }
    return l;
}

QString asText(const Disk& d, const Verdict& v)
{
    QStringList l{d.name};
    if (const QString a = d.about(); !a.isEmpty()) l << a;
    if (!d.model.isEmpty()) l << QStringLiteral("Model: ") + d.model;
    if (!d.serial.isEmpty()) l << QStringLiteral("Serial Number: ") + d.serial;
    l << QStringLiteral("Place: /dev/") + d.dev;
    if (!d.mounts.isEmpty()) l << QStringLiteral("Folders: ") + d.mounts.join(QStringLiteral(", "));
    l << QStringLiteral("Health: ") + v.word;
    if (d.read.isValid()) l << QStringLiteral("Read: ") + d.read.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm"));
    l << QString();
    for (const Value& x : values(d)) l << QStringLiteral("%1: %2").arg(x.name, x.value);
    return l.join(QLatin1Char('\n'));
}

// ---------------------------------------------------------------------------------------------------------------
// Kept in alerts.json, for the next start

namespace {

template <typename F>
void numbers(F f)
{
    f("passed", &Disk::passed);
    f("hours", &Disk::hours);
    f("celsius", &Disk::celsius);
    f("wear", &Disk::wear);
    f("warning", &Disk::warning);
    f("spare", &Disk::spare);
    f("spareLimit", &Disk::spareLimit);
    f("testHours", &Disk::testHours);
    f("bad", &Disk::bad);
    f("pending", &Disk::pending);
    f("unreadable", &Disk::unreadable);
    f("reported", &Disk::reported);
    f("timeouts", &Disk::timeouts);
    f("cable", &Disk::cable);
    f("mediaErrors", &Disk::mediaErrors);
}
template <typename F>
void texts(F f)
{
    f("dev", &Disk::dev);
    f("kind", &Disk::kind);
    f("model", &Disk::model);
    f("serial", &Disk::serial);
    f("name", &Disk::name);
    f("why", &Disk::why);
    f("below", &Disk::below);
    f("test", &Disk::test);
}

}  // namespace

QJsonObject toJson(const Disk& d)
{
    QJsonObject o;
    texts([&](const char* k, QString Disk::*m) {
        if (!(d.*m).isEmpty()) o.insert(QLatin1String(k), d.*m);
    });
    numbers([&](const char* k, auto m) {
        if (d.*m >= 0) o.insert(QLatin1String(k), qint64(d.*m));
    });
    o.insert(QLatin1String("size"), d.size);
    o.insert(QLatin1String("mounts"), QJsonArray::fromStringList(d.mounts));
    o.insert(QLatin1String("state"), int(d.state));
    if (d.read.isValid()) o.insert(QLatin1String("read"), d.read.toSecsSinceEpoch());
    if (d.nvme) o.insert(QLatin1String("nvme"), true);
    if (d.testFailed) o.insert(QLatin1String("testFailed"), true);
    return o;
}

Disk fromJson(const QJsonObject& o)
{
    Disk d;
    texts([&](const char* k, QString Disk::*m) { d.*m = o.value(QLatin1String(k)).toString().left(300); });
    numbers([&](const char* k, auto m) {
        using T = std::remove_reference_t<decltype(d.*m)>;
        d.*m = T(qBound(-1.0, o.value(QLatin1String(k)).toDouble(-1), sizeof(T) > 4 ? 9e15 : 2e9));
    });
    d.size = qint64(qBound(0.0, o.value(QLatin1String("size")).toDouble(), 9e15));
    for (const QJsonValue& v : o.value(QLatin1String("mounts")).toArray()) d.mounts << v.toString();
    d.state = State(qBound(0, o.value(QLatin1String("state")).toInt(2), 2));
    if (const double t = o.value(QLatin1String("read")).toDouble(); t > 0) d.read = QDateTime::fromSecsSinceEpoch(qint64(t));
    d.nvme = o.value(QLatin1String("nvme")).toBool();
    d.testFailed = o.value(QLatin1String("testFailed")).toBool();
    return d;
}

}  // namespace core::smart
