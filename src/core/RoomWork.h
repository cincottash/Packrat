// Storage Cleanup (MakeRoom.h) carried out: looked at, moved, put back, emptied, some at a time. Right before each batch it is
// looked at once more, and what isn't as it was confirmed stays. No network here: Shell runs a command on the server.
#pragma once

#include "MakeRoom.h"

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

#include <functional>

namespace core::room {

struct Shell {
    std::function<bool(const QString& command, QByteArray* out)> look;                      // only reads; false: the connection was lost
    std::function<bool(const QString& command, QByteArray* out, QByteArray* err)> change;   // false: lost, or stopped
    std::function<bool()> stopped = [] { return false; };
    std::function<void(int done, int of)> step = [](int, int) {};
    std::function<void(const QList<Kept>&)> keep = [](const QList<Kept>&) {};               // moved just now: written down at once
};

struct Done {
    QList<Kept> kept;                             // what was moved to the Trash, put back or deleted
    QList<remote::TrashItem> unknown;             // moved, but it couldn't be looked at in the Trash: Undo knows it, Empty never does
    QList<Kept> gone;                             // not in the Trash any more: to be forgotten
    QList<QPair<QString, QString>> stayed;        // path, why
    bool stopped = false, lost = false;
    int unknownFiles = 0;
    qint64 unknownSize = 0;
};

// How these are now: into in->now and in->clock. False: the server didn't say (all of it, or nothing).
bool lookAt(const QStringList& paths, Input* in, const Shell& sh);
Done moveAll(const Plan& confirmed, Input in, const Shell& sh);
Done putBackAll(const QList<Kept>& confirmed, const Shell& sh, const QDateTime& now);
// What moveAll() moved and couldn't look at afterwards (Done::unknown). Only Undo does this, and only right after the move.
Done putBackMoved(const QList<remote::TrashItem>& moved, const Shell& sh);
Done emptyAll(const QList<Kept>& confirmed, const Shell& sh, const QDateTime& now);

}  // namespace core::room
