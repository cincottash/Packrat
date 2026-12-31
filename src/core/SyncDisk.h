// Sync Folders on this PC: the list of files in a folder, and how a file gets out of the way without being lost.
#pragma once

#include "SyncPlan.h"

#include <functional>

namespace core::sync {

// Everything below a folder. false: it isn't complete (*why says what couldn't be read), so nothing may run on it. A
// folder inside that can't be opened doesn't count as that: it's in the list as Closed. cancel: asked now and then.
bool listFolder(const QString& folder, Listing* out, QString* why, const std::function<bool()>& cancel = {});
// The drive a folder is on ("E:/", "/mnt/usb").
QString mountOf(const QString& folder);
// Size and time of one file as listFolder() has them; nothing when it isn't there (or is a folder or a link).
std::optional<File> fileNow(const QString& path);
bool setFileTime(const QString& path, qint64 seconds);
bool canRead(const QString& path, QString* why, bool* busy);
// Only another name on the same drive, never over something that's there and never by copying. *busy: another program
// has the file open.
bool giveName(const QString& from, const QString& to, QString* why = nullptr, bool* busy = nullptr);

// Where a file went that had to make room.
struct Away {
    enum Where { Stayed, Trash, Beside } where = Stayed;
    QString name;                               // Beside: its new name
    QString why;                                // Stayed: the system's words
    bool busy = false;                          // Stayed: another program has it open
};
// To the Recycle Bin (the system's Trash). One that can't take it (none on that drive, switched off, or too small, where
// Windows would delete the file for good) isn't asked at all: the file then stays beside, with its date in its name.
// before: the bytes this sync has put there already: the Recycle Bin makes room by deleting what came first.
Away putAway(const QString& path, qint64 before = 0);
// What the Recycle Bin of a file's drive takes without deleting anything for good, in bytes. -1: there is no limit.
// Tests put their own here, and in library's remover(), so that nothing reaches the real one.
std::function<qint64(const QString& path)>& binRoom();
QString besideName(const QString& path);        // "List (2026-12-29).m3u": free at the moment; only the name

}  // namespace core::sync
