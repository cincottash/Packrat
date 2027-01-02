// Storage Cleanup: what can go from a drive of the server without losing a film (left-over files and second copies), worked out
// from what the last Media Inspection found, and every guard between a tick and a command. Nothing is chosen beforehand and nothing counts twice. What was confirmed goes
// to the Trash of its own drive (RemoteOps.h), never further; what this page put there is remembered, and only that can be
// emptied from here, after 7 days. No window and no network: commands are put together, their answers read.
//
// The guards, each a function of its own: whyNever() (where a file is), inUse() (who works on it), whyNot() (all of them, for
// one file), clash() (chosen under another kind already), round() (right before it goes: is it still what was confirmed),
// moveCommand() and emptyCommand() (nothing but what was confirmed), leftOut() (is it still what was put into the Trash).
#pragma once

#include "LibraryCheck.h"
#include "RemoteOps.h"

#include <QByteArray>
#include <QDate>
#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

namespace core::room {

inline constexpr char kPageTitle[] = "Storage Cleanup";    // the tab, its menu, its guide page: its name is only here
inline constexpr int kDays = 7;                   // so long everything stays in the Trash before it can go for good

enum class Kind { LeftOver, Twice };
const QList<Kind>& kinds();                       // in the order they are shown
QString key(Kind k);                              // "leftover"
QString title(Kind k);                            // "Left-Over Files"
QString shortTitle(Kind k);                       // "Left-Over": under the bar

// ---- how something is on the server now ----
struct Now {
    char type = '?';                              // f: file, d: folder, l: link, -: not there, o: something else, ?: not known
    qint64 size = 0, modified = 0;                // of a folder: of all files in it, the newest of all in it
    int count = 0;                                // files in a folder; 1
    bool closed = false;                          // something in the folder can't be read
    int twins = 0;                                // a file's other names (hard links); in a folder: files that have some
    QString number;                               // which file it is on its drive
    QString mount;                                // where its drive is
};
QString nowCommand(const QStringList& paths);     // only reads; the server's clock comes first
QHash<QString, Now> parseNow(const QStringList& paths, const QByteArray& output, qint64* clock);

// ---- what works on a file ----
struct Use {
    QString path;                                 // on the server: it, all in it, and the folders around it are in use
    QString name;                                 // where only the name is known: a file or folder called so
    QString why;                                  // "Kim is watching it right now."
};
QString inUse(const QString& path, const QList<Use>& uses);   // why; empty: nothing does

// ---- what can go ----
struct Thing {                                    // one file or folder, as it was at the check
    QString path;
    qint64 size = 0, modified = 0;
    bool isDir = false;
    int count = 1;
    QString of;                                   // the video it goes with, and never without it: a subtitle
};
struct Offer {                                    // a row of the list
    Kind kind = Kind::LeftOver;
    QString id, name;                             // name: "The Gold Rush (1925)", "sample.mkv"
    QString why;                                  // in the exact list: "Half Download", "Second Copy"
    QString place;                                // where it lies: the folder it is in, or of a film or show itself
    QString note;                                 // Worth Knowing: "1080p goes, 4K stays"
    QString keeps;                                // in the exact list, above its files: "Bonanza (1959): the copy in /drive1/TV/Bonanza stays"
    int texts = 0;                                // episodes that go with the only subtitles there are for them
    QDateTime when;                               // it was changed last, or came
    QList<Thing> things;
    QStringList stay;                             // the files of the copy that is kept (Duplicates)
    QString cannot;                               // why it can't be chosen, in a sentence; empty: it can
    qint64 size() const;
    int files() const;
};

struct Input {
    QString server;
    QString readOnly;                             // why nothing may be changed there; empty: it may
    QList<check::Finding> findings;               // of the last check, without what is ignored
    QList<check::FilmFiles> films;
    QList<check::File> copies;                    // of films that are there more than once, as the check saw them
    QStringList folders;                          // the libraries and download folders that were looked through
    QString home;                                 // of the user signed in on the server
    QList<Use> uses;
    QHash<QString, Now> now;                      // by path
    qint64 clock = 0;                             // the server's; 0: it wasn't looked at yet
    QString drive;                                // only what is on this one (where it is mounted); empty: all
};
QString whyNever(const QString& path, const QStringList& folders, const QString& home);   // why it is never offered; empty: it may be
// The list of a check after some files were put back: what it had said of them stands in it again. before: its findings as
// they were before files went, away: those that are still gone, back: those that came back.
QStringList pathsOf(const check::Finding& f);
QList<check::Finding> listedAgain(QList<check::Finding> now, const QList<check::Finding>& before, const QSet<QString>& away, const QStringList& back);
QStringList toLookAt(const Input& in);            // everything that could be offered, for nowCommand()
struct Found {
    QList<Offer> offers;                          // each kind's together, the largest first
    qint64 size(Kind k) const;                    // of those that can go
    int count(Kind k) const;
};
Found find(const Input& in);
// Why this one can't be chosen beside these: a file of it goes with one of them already, or one of them needs it to stay.
QString clash(const Offer& o, const QList<Offer>& chosen);
// The same for a whole list of them, however long it is.
class Taken {
public:
    void add(const Offer& o);
    QString why(const Offer& o) const;            // as clash()

private:
    struct Owner {
        QString id;
        Kind kind;
    };
    using Owners = QHash<QString, QList<Owner>>;
    static void note(Owners* to, const QString& path, const Offer& o);
    static const Owner* other(const Owners& in, const QString& path, const QString& id);
    static const Owner* meets(const Owners& itself, const Owners& around, const QString& path, const QString& id);
    Owners m_goes, m_aroundGoes, m_stays, m_aroundStays;   // the files and folders, and every folder around them
};

// ---- what was confirmed ----
struct Step {
    Thing thing;
    Kind kind = Kind::LeftOver;
    QString why, film;
    QStringList stay;
    QString keeps;
};
struct Plan {
    QString server, drive;
    QList<Step> steps;                            // the exact list
    QList<QPair<QString, QString>> left;          // what was chosen and isn't in it: its path, why
    qint64 size() const;
    int files() const;                            // those in folders one by one
    bool holds(const QString& path) const;
};
QString whyNot(const Step& s, const Input& in);   // every guard for one file or folder; empty: it may go
Plan plan(const QList<Offer>& chosen, const Input& in);

// Right before some of them go: looked at once more (in.now, in.clock, in.uses are new).
struct Round {
    QStringList going;
    QList<QPair<QString, QString>> stayed;        // path, why
};
QStringList toLookAt(const QList<Step>& some);    // with the copies that stay
Round round(const Plan& confirmed, const QList<Step>& some, const Input& in);
// To the Trash of their drive. What isn't in the confirmed list never gets into the command. Empty: nothing to do.
QString moveCommand(const Plan& confirmed, const QStringList& going);

// ---- what this page put into the Trash ----
struct Kept {
    QString server, drive;
    remote::TrashItem item;                       // its Trash, its name there, where it was
    Now was;                                      // as it lay there right after
    QString note;                                 // what the Trash itself wrote about it: where from, when
    qint64 clock = 0;                             // the server's, then
    QDateTime put;                                // this PC's
    QString why;                                  // "Half Download"
    QString path() const;                         // in the Trash
    QDate due() const;                            // from this day on it can go for good
    QJsonObject toJson() const;
    static Kept fromJson(const QJsonObject& o);
    bool operator==(const Kept& o) const { return server == o.server && item.trashDir == o.item.trashDir && item.name == o.item.name && note == o.note; }
};
// What lies in the Trash there now: only reads. (Also right after the move, to remember it.)
QString trashNowCommand(const QList<remote::TrashItem>& items);
struct InTrash {
    Now now;
    QString note;
};
// The drive whose Trash this is ("/srv/media"); empty: the one of the home folder, or no Trash at all.
QString trashTop(const QString& trashDir);
// Was it at this item's place? The note says it whole, or from the top of the drive on.
bool isNoteOf(const QString& note, const remote::TrashItem& item);
// What is read from this PC's file is looked at too: only a place in a Trash, and a path that can be sent.
bool isSound(const Kept& k);
QList<InTrash> parseTrashNow(const QList<remote::TrashItem>& items, const QByteArray& output, qint64* clock);
// One that can't be remembered (it couldn't be looked at) isn't: then it stays in the Trash until the user empties that.
bool remember(Kept* k, const InTrash& seen, qint64 clock);
bool isDue(const Kept& k, const QDateTime& now);  // 7 days are over
enum class For { Undo, Good };
// Why one of them is left out, by its place in the list: restored, changed, another one by now; For::Good: not 7 days yet, by
// the server's clock too. gone: it isn't in the Trash any more, so it can be forgotten.
struct LeftOut {
    QHash<int, QString> why;
    QList<int> gone;
};
LeftOut leftOut(const QList<Kept>& items, const QByteArray& trashNow, For what, const QDateTime& now);
// Deletes for good: only what is in the confirmed list, was put there by this page, and has been there for 7 days.
QString emptyCommand(const QList<Kept>& confirmed, const QList<Kept>& going, const QDateTime& now);
QString restoreCommand(const QList<Kept>& confirmed, const QList<Kept>& going);
qint64 sizeOf(const QList<Kept>& l);
int filesOf(const QList<Kept>& l);

}  // namespace core::room
