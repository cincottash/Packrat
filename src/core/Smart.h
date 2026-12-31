// What a server's drives say about themselves (SMART): the command that asks them through the server's own smartctl, its
// answers read back, and what they mean in plain words. No GUI and no network here, and nothing that starts a test or
// changes a drive: it only reads, and a drive that sleeps isn't woken up (-n standby).
//
// The verdict is careful: only values that mean the same with every maker count (bad sectors, unreadable sectors, errors
// that couldn't be corrected, the wear an SSD reports, and what the drive says about itself).
#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace core::smart {

enum class State { Read, Asleep, Silent };      // Silent: it can't be asked (a virtual disk, a USB case that lets nothing through)

struct Disk {
    // From lsblk:
    QString dev;                                // "sda"
    QString kind, model, serial;                // "Hard Disk", "WDC WD120EMFZ-11A6JA0"
    qint64 size = 0;
    QStringList mounts;                         // what of it is mounted: "/", "/srv/media"
    QString name;                               // "System Drive", "Media Drive"
    // From smartctl:
    State state = State::Silent;
    QString why;                                // Silent: what smartctl said
    QDateTime read;                             // when the values below were read
    int passed = -1;                            // what it says about itself: 1 good, 0 failing, -1 nothing
    QString below;                              // a value that fell under the maker's limit: "Reallocated_Sector_Ct"
    int hours = -1, celsius = -1;               // -1, here and below: it doesn't say
    qint64 bad = -1;                            // sectors it replaced (5; SCSI: grown defects)
    qint64 pending = -1, unreadable = -1;       // sectors it can't read now (197), or couldn't in its own check (198)
    qint64 reported = -1;                       // errors it couldn't correct (187; SCSI's sum)
    qint64 timeouts = -1, cable = -1;           // commands that took too long (188), errors on the way to it (199)
    int wear = -1;                              // an SSD: % of what it was made for
    bool nvme = false;
    int warning = -1, spare = -1, spareLimit = -1;   // NVMe: critical_warning, the spare blocks left in %, and their limit
    qint64 mediaErrors = -1;
    QString test;                               // the last self-test: "Passed", "Failed: read failure"
    bool testFailed = false;
    int testHours = -1;                         // ... at this age

    bool known() const { return read.isValid(); }     // there are values (of a drive that sleeps: from the time before)
    QString id() const;                         // the same as long as it is the same drive: its serial number, else model and place
    QString about() const;                      // "Hard Disk, 12 TB"
};

enum class Level { Unknown, Good, Look, Failing };
struct Verdict {
    Level level = Level::Unknown;
    QString word;                               // "Good", "8 Bad Sectors"
    QString says;                               // behind the drive's name: "has 8 bad sectors"
    QString text;                               // what that means and what to do
    bool urgent = false;                        // it can cost files: told at night too
};
// before: the same drive's values of the time before; only what grew since says something about the cable.
Verdict judge(const Disk& d, const Disk* before = nullptr);

// The values that matter, each explained in a few words, for the window with the details.
struct Value {
    QString name, value, meaning;
    Level level = Level::Good;                  // Look and Failing are coloured
};
QList<Value> values(const Disk& d);
QString asText(const Disk& d, const Verdict& v);
QString ageText(int hours);                     // "1.1 years", "3 months", "12 days"
QString driveName(const QString& mount);        // "/" System Drive, "/srv/media" Media Drive, "/Media_10" Media_10

// One read of a server's drives.
enum class Way { Works, Missing, Denied, None };     // smartctl isn't installed; it may not be used without a password; no drives
struct Answer {
    bool ok = false;
    Way way = Way::None;
    QString user, tool, packages;               // "sam", "/usr/sbin/smartctl", "apt-get"
    QList<Disk> disks;                          // Missing and Denied too: what lsblk says about them
    QStringList refused;                        // the ones that may not be asked yet: "sda"
    // What the user types on the server, once. Packrat never does that itself.
    QString command() const;                    // empty: nothing to do
};
QString command();
Answer parse(const QString& output, const QDateTime& now);
void readJson(Disk& d, const QByteArray& json, const QDateTime& now);     // one drive's answer
// What stays known: a drive that sleeps, or can't be asked today, keeps its values of the time before.
void keep(QList<Disk>& now, const QList<Disk>& before);

QJsonObject toJson(const Disk& d);
Disk fromJson(const QJsonObject& o);

}  // namespace core::smart
