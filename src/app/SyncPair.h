// A pair of Sync Folders as it's kept in the settings: a folder on this PC, one on a server, and the rules between them.
// What was the same after the last sync isn't in here: that is a file of its own for each pair (sync/<id>.json).
#pragma once

#include "core/Repeat.h"
#include "core/SyncPlan.h"

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QString>

struct SyncPair {
    QString id;                         // never changes; the name may
    QString name;
    QString pc;                         // the folder on this PC, with "/"
    QString server;                     // by name
    QString serverFolder;
    core::sync::Direction direction = core::sync::Direction::Both;
    core::sync::Deletions deletions = core::sync::Deletions::Never;
    core::sync::Conflict conflict = core::sync::Conflict::Newer;
    bool newOnly = false;               // core::sync::Rules::newOnly; older settings don't have it: as they were
    QString when = QStringLiteral("hand");      // hand, quarter, hour, six, night, week, custom
    core::Repeat repeat;                // ... and that custom one; kept while another choice is in use

    // How it stood when it was looked at last.
    QDateTime looked;
    int differ = -1;                    // files to sync; -1: not known
    int clashes = 0;                    // besides, changed on both sides and waiting for a choice
    int gone = 0;                       // besides, deleted on one side, and the rules move the other one to the Trash
    QDateTime ran;                      // the last time it ran by itself

    static QString newId();
    core::sync::Folders folders() const { return {id, name, pc, server, serverFolder}; }
    core::sync::Rules rules() const;
    QJsonObject toJson() const;
    static SyncPair fromJson(const QJsonObject& o);
};

namespace syncpair {

struct When {
    QString key, text;                  // "night", "Every Day at 3:00 AM"
};
const QList<When>& whens();
// When it runs by itself next, seen from `now`. ran: the last time; r: the custom schedule. Not valid: only manually.
QDateTime nextRun(const QString& when, const QDateTime& ran, const QDateTime& now, const core::Repeat& r = {});

// How to Sync: the four choices that direction and "new only" come to.
enum class How { SendNew, SendChanged, Get, Same };
struct HowText {
    How how;
    QString title, about, icon;         // "Send New Files Only", and what that means, in a sentence or two
    QString brief;                      // ... in a few words, beside it in a list
};
const QList<HowText>& hows();
const HowText& text(How h);
How howOf(const SyncPair& p);
void give(SyncPair* p, How h);          // Send New Files Only never deletes: it takes that away too
bool canTrash(How h);                   // does moving deleted files to the Trash fit it?
QString trashText();                    // "Move Deleted Files to the Trash on the Other Side"
QString trashTip(How h);
bool canClash(How h);                   // does it matter what happens to a file that changed on both sides?

}  // namespace syncpair
