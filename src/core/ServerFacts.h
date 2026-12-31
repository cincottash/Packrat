// How a server is doing, for the Overview page and the drives in Files: what it is (system, processor, board, graphics),
// its drives, and what changes all the time (load, memory, network, temperatures, what is being copied). Shell commands
// that only read, to run over SSH, and their output read back. Nothing is written down here about any one server: the
// drives, sensors and network cards are the ones it has when it's asked, so a new drive is there the next time.
#pragma once

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

namespace core::facts {

struct Drive {
    QString mount;               // "/srv/media"
    QString device, fileSystem;  // "/dev/sda1", "ext4"
    qint64 total = 0, free = 0;  // bytes; free: what the user may still write
    // Known only with facts() (Overview):
    QString kind;                // "Hard Disk", "SSD", "NVMe SSD", "USB Drive", "Network Folder"
    QString model;               // "WDC WD240KFGX-68CJRN0"
    qint64 diskSize = 0;         // of the whole disk, bytes

    QString title() const;       // "System Drive", or the name of the folder it's at
    double used() const { return total > 0 ? double(total - free) / double(total) : 0; }   // 0 to 1
    bool nearlyFull() const { return used() > 0.93; }
    QString about() const;       // "Hard Disk, 24 TB"
};

// Every drive that holds the user's files, the system's first, then by name. Not among them: memory, containers' own
// layers, start-up partitions. (NTFS and exFAT drives are "fuseblk": they do belong.)
QString drivesCommand();
QList<Drive> parseDrives(const QString& output);
// The drive a path is on (its longest mount), or -1.
int driveOf(const QList<Drive>& drives, const QString& path);

struct Service {
    QString name, state;         // "jellyfin", "active"
};
struct Container {
    QString name, state, status, image;
};
// What is built in, in GB: the system says a little less, because the kernel and a graphics chip in the processor keep some.
int memoryBuiltIn(qint64 total);

struct Person {
    QString name, from, since;   // signed in on the server
};

// What changes slowly: asked for once a minute.
struct Facts {
    bool ok = false;
    QString system, kernel, machine, host;      // "Ubuntu 24.04.3 LTS", "6.8.0-45-generic", "x86_64", "media"
    QString processor, board;                   // "AMD Ryzen 7 7800X3D", "ASUS PRIME B650M-A AX II"
    int threads = 0;
    QStringList graphics;                       // "GeForce RTX 2070 SUPER"
    double graphicsTemperature = -1;            // NVIDIA's; -1: not known
    int graphicsLoad = -1;
    QList<Drive> drives;
    int updates = -1, securityUpdates = -1;     // -1: this system doesn't say
    bool restartNeeded = false;
    QStringList failedServices;
    QHash<QString, QDateTime> failedSince;       // where the server says it
    QList<Person> people;
    double internet = -1;                       // the server's way to the internet: milliseconds; -1: no answer
    bool internetAsked = false;                 // it has a ping program
    QHash<QString, QString> services;           // systemd's: "jellyfin" -> "active"; missing: not installed
    bool docker = false, dockerDenied = false;  // Docker answers; it's there, but this user name may not ask it
    QList<Container> containers;
    QString tailscale;                          // its address there ("100.x.y.z"), "off", or empty: not installed
    QString jellyfinVersion;                    // it answered on its usual port
    int running() const;                        // containers
    // "active", "inactive", "container" ... as shown: Running, Stopped; empty: not there. runs: whether it does.
    QString jellyfin(bool* runs = nullptr) const;
    QString fileSharing(bool* runs = nullptr) const;
};
QString factsCommand();
Facts parseFacts(const QString& output);
// The same, but only what the watching needs every 2 minutes (Health.h): drives, updates, services, containers and
// temperatures. parseFacts() and parseSample() read it.
QString watchCommand();

// What a command's output is made of: "@@name" and the lines after it.
QHash<QString, QStringList> sections(const QString& output);
QHash<QString, QString> pairs(const QString& line);            // lsblk -P: NAME="sda1" SIZE="24000277250048" ...
QString diskKind(const QHash<QString, QString>& disk);         // of a disk's pairs: "Hard Disk", "NVMe SSD", "USB Drive" ...

// What changes all the time: asked for every few seconds while the page is looked at.
struct Moving {                                 // a file being read or written by a copying program
    QString program, path;
    bool in = false;                            // written: it comes in
    qint64 at = 0, size = 0;
    QString name() const;                       // rsync's ".Film.mkv.AbC123" is Film.mkv
};
struct Program {
    int pid = 0;
    QString name;
    quint64 ticks = 0;                          // processor time so far
    qint64 memory = 0;                          // bytes
};
struct Temperature {
    QString name;                               // "Processor", "Graphics", "NVMe SSD" ...
    double celsius = 0;
};
struct Sample {
    bool ok = false;
    double up = 0;                              // seconds since it started
    double load1 = 0, load5 = 0, load15 = 0;
    quint64 cpuBusy = 0, cpuAll = 0;            // ticks
    qint64 memoryTotal = 0, memoryFree = 0, swapTotal = 0, swapFree = 0;
    quint64 netIn = 0, netOut = 0;              // bytes, of its real network cards together
    QList<Temperature> temperatures;            // the processor's first
    QList<Moving> moving;
    QStringList upkeep;                         // "apt", "borg" ...: updates and backups that run now
    QList<Program> programs;
};
QString sampleCommand(bool withPrograms);
Sample parseSample(const QString& output);

// Two samples make a speed.
class Meter {
public:
    void add(const Sample& s);
    void clear();
    const Sample& last() const { return m_last; }
    bool ready() const { return m_cpu >= 0; }
    double cpu() const { return m_cpu; }                      // % of the whole processor; -1: not yet
    double in() const { return m_in; }                        // bytes a second; -1: not yet
    double out() const { return m_out; }
    double memory() const;                                    // % in use
    struct Busy {
        QString name;
        double percent = 0;                                   // of the whole processor
        qint64 memory = 0;
    };
    QList<Busy> busiest(int most) const;                      // by processor time since the sample before
    QList<Busy> largest(int most) const;                      // by memory
    // The last few minutes, the newest last.
    const QList<double>& cpuPast() const { return m_cpuPast; }
    const QList<double>& memoryPast() const { return m_memoryPast; }
    const QList<double>& inPast() const { return m_inPast; }
    const QList<double>& outPast() const { return m_outPast; }
    static constexpr int kKept = 90;

private:
    Sample m_last;
    QHash<int, quint64> m_before;                             // each program's ticks in the sample before
    quint64 m_allBetween = 0;
    double m_cpu = -1, m_in = -1, m_out = -1;
    QList<double> m_cpuPast, m_memoryPast, m_inPast, m_outPast;
};

QString upText(double seconds);                               // "22 days, 21 hours", "3 hours, 5 minutes"
QString upShort(double seconds);                              // "22 days", "3 hours"
QString soldSize(qint64 bytes);                               // a disk's size as it's sold: "24 TB"

}  // namespace core::facts
