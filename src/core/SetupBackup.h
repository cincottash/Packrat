// Server Config Backup on this PC: a backup is a folder of its own, named by its date and time, with the files and manifest.json,
// which says for each one where it was, how big it is, what its bytes add up to and whose it was. Here is all that needs no
// server: writing a backup so that half of one never looks like a whole one, checking it, comparing two sets of files, when
// the next one is due, and which old ones may go. What reads the server and writes to it: SetupServer.h.
#pragma once

#include "Repeat.h"
#include "SecretText.h"

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTime>

#include <functional>
#include <optional>

namespace core::backup {

// The parts of a backup, by their keys.
inline constexpr QLatin1String kDocker("docker"), kNpm("npm"), kJellyfin("jellyfin"), kMore("more"), kPackrat("packrat"), kLocked("locked");
QStringList allParts();
QString partName(const QString& part);                       // "Docker Compose Files"
// Its files are the server's own, at their places: they can be compared line by line, and put back.
bool isOfServer(const QString& part);

struct File {
    QString path;                                            // on the server: "/home/sam/docker/media/compose.yml"; else a name: "Packrat/settings.json"
    QString file;                                            // in the backup's folder: "Server/home/sam/docker/media/compose.yml"
    QString part, name;                                      // name: as it is shown, "media/compose.yml"
    qint64 size = 0;                                         // in the backup, without what was left out
    QByteArray sum;                                          // its SHA-256 there, in hex
    int mode = -1;                                           // 0644; below 0: not known
    QString owner, group;
    QDateTime changed;
    QString real;                                            // the file itself where the path is a link to it
    QString stack;                                           // Docker: the project it belongs to
    QList<secrettext::Left> left;                            // the passwords left out, in their order
    bool canGoBack() const { return isOfServer(part) && path.startsWith(QLatin1Char('/')); }
};
struct Missed {                                              // one that should be in it and isn't
    QString path, part, name, why;
};

struct Manifest {
    QString server;
    QDateTime made;
    QString how;                                             // hand, itself, before (a restore)
    QStringList parts, extra;                                // what was asked for: to tell a file that is new from one that wasn't asked for
    QList<File> files;
    QList<Missed> missed;
    bool finished = true;

    const File* at(const QString& path) const;
    qint64 size() const;
    bool lacksPart() const;                                  // a whole part of it couldn't be had (Docker didn't answer)
    QByteArray toJson() const;
    // Nothing: it isn't one of ours, or it names files outside of its folder.
    static std::optional<Manifest> fromJson(const QByteArray& json);
};
inline constexpr QLatin1String kManifest("manifest.json");

// A server's path as a path in the backup's folder, which has to be possible on every system. taken: those in use (lower case).
QString placeFor(const QString& path, const QString& folder, QSet<QString>* taken);

// ---- Writing one ----

// Writes a backup into "<folder>/<its date>.part" and gives it its name when everything in it was read back and is right.
class Writer {
public:
    Writer() = default;
    ~Writer();                                               // one that wasn't finished: only its own half files go
    Writer(const Writer&) = delete;
    Writer& operator=(const Writer&) = delete;

    bool begin(const QString& folder, const Manifest& about, QString* why);
    // f: its size, sum and place are filled in.
    bool add(File f, const QByteArray& bytes, QString* why);
    // One that comes in pieces (Jellyfin's): give() is called with a function that takes them.
    using Take = std::function<bool(const char* data, qint64 size)>;
    bool add(File f, const std::function<bool(const Take& take, QString* why)>& give, QString* why);
    void miss(const Missed& m) { m_about.missed << m; }
    // Gives the folder's path. Nothing: it stays unfinished, and is gone with this object.
    QString finish(QString* why);
    const Manifest& manifest() const { return m_about; }

private:
    bool open(File* f, QString* full, QString* why);
    Manifest m_about;
    QString m_folder, m_part, m_name;                        // the chosen folder; the half one in it; its name later
    QSet<QString> m_taken;
    QStringList m_written, m_made;                           // files and folders, by their full paths
};
// The words for a write that failed there. Tests: a disk that is full after so many bytes (below 0: none).
QString whyNoRoom(const QString& folder, qint64 needed);
void setFullAfter(qint64 bytes);

// ---- Those that are there ----

struct Backup {
    QString folder;                                          // its own, with its full path
    Manifest manifest;
    bool good = true;                                        // all of its files are there with their sizes
    bool ofItself() const { return manifest.how == QLatin1String("itself"); }
    QString id() const { return folder.section(QLatin1Char('/'), -1); }
};
QList<Backup> list(const QString& folder);                   // the newest first; folders of anything else aren't in it
QStringList halfOnes(const QString& folder);                 // left by a program that was ended: ours by their manifest
struct Check {
    int fine = 0;
    QStringList missing, damaged;                            // names
    bool good() const { return missing.isEmpty() && damaged.isEmpty(); }
    QString text() const;
};
Check check(const Backup& b, const std::function<bool()>& cancel = {});
QByteArray read(const Backup& b, const File& f, QString* why = nullptr);   // checked against its sum

// Which of them have to make room: made by itself, of this server, whole, older than the newest `keep` of those, and never the
// last good one. keep: 0: all stay.
QList<Backup> tooOld(const QList<Backup>& all, const QString& server, int keep);
// To the Recycle Bin, never for good: only a folder that holds nothing but one of our backups. False (*why): it stays.
// before: bytes that were put there just now.
bool putAway(const QString& folder, qint64 before, QString* why);
qint64 sizeOnDisk(const QString& folder);

// ---- When ----

struct When {
    int day = -1;                                            // 0: every day, 1 to 7: Monday to Sunday; below 0: by hand
    QTime at = QTime(4, 0);
    Repeat often;                                            // a custom schedule: then it alone counts
    bool isCustom() const { return often.isValid(); }
    bool byHand() const { return day < 0 && !isCustom(); }
    bool operator==(const When& o) const { return isCustom() || o.isCustom() ? isCustom() && o.isCustom() && often.sameTimes(o.often) : day == o.day && at == o.at; }
};
When whenOf(const QString& key, const Repeat& custom = {});  // "hand", "0@04:00", "7@04:00", "custom"
QString keyOf(const When& w);
QString textOf(const When& w);                               // "Every Sunday at 4:00 AM"
QDateTime nextAfter(const When& w, const QDateTime& t);      // the first time after it; not valid: never
// Is one due now? last: the last one that was made by itself, or tried. since: when this time was chosen. One whose time came
// while the app was closed is due at once, and only one.
bool isDue(const When& w, const QDateTime& since, const QDateTime& last, const QDateTime& now);

// ---- One against another ----

enum class State { Same, Changed, New, Gone, Unknown };      // Unknown: it can't be read now
struct Pair {
    State state = State::Same;
    File then, now;                                          // one of them may be without a path
    QString why;                                             // Unknown
    const File& file() const { return then.path.isEmpty() ? now : then; }
};
struct Against {
    QList<Pair> files;                                       // what's different, the changed ones first; then the same ones
    int changed = 0, added = 0, gone = 0, same = 0, unknown = 0;
    int more = 0, fewer = 0;                                 // files that were chosen for one of them only: no change on the server
    bool nothing() const { return changed + added + gone + unknown == 0; }
    QString text() const;                                    // "2 changed, 1 new, 1 gone, 38 the same"
    QString chosenText() const;                              // "1 more file", "2 files fewer"
    QString shortText() const;                               // "2 files changed", "1 new, 4 changed", "Nothing changed"
};
// Only the server's own files, and only what both were asked for: a part that was added later isn't "new".
Against compare(const Manifest& then, const Manifest& now);

struct Line {
    enum Kind { Same, Then, Now, Gap } kind = Same;
    int number = 0;                                          // Then: in the older one; else in the newer one
    QString text;
    bool operator==(const Line&) const = default;
};
struct Lines {
    QList<Line> lines;                                       // what differs, with a few lines around it
    int different = 0;
    bool tooMuch = false;                                    // so much is different that not all of it was looked at
    bool onlyEnds = false;                                   // only the ends of the lines are
};
Lines differences(const QString& then, const QString& now, int around = 3);

QString dayText(const QDateTime& t, const QDateTime& now = {});   // "December 27", "December 27, 2024"
QString momentText(const QDateTime& t, const QDateTime& now = {});// "Sunday, December 27 at 4:00 AM"
QString howText(const QString& how);                         // "By Hand"

}  // namespace core::backup
