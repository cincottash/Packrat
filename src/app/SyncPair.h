// A pair of Sync Folders as it's kept in the settings: a folder on this PC, one on a server, and the rules between them.
// What was the same after the last sync isn't in here: that is a file of its own for each pair (sync/<id>.json).
#pragma once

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
    QString when = QStringLiteral("hand");      // hand, quarter, hour, six, night, week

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
    QString key, text;                  // "night", "Every Night at 3:00"
};
const QList<When>& whens();
// When it runs by itself next, seen from `now`. ran: the last time. Not valid: only by hand.
QDateTime nextRun(const QString& when, const QDateTime& ran, const QDateTime& now);

}  // namespace syncpair
