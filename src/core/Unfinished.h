// Files that are still being downloaded, told by the file itself: the endings programs give a half file (".!qB",
// ".part"), the control file aria2 keeps beside it, and parts of it that were never written (Windows, Linux). What a torrent
// program says about its own files is in app/HalfFiles.
#pragma once

#include <QString>
#include <QStringList>

namespace core::half {

// "Film.mkv.!qB" -> "Film.mkv"; a name without such an ending: empty.
QString finishedName(const QString& fileName);
// Its name or a control file beside it says that it isn't complete.
bool saysSo(const QString& path);
// It has gaps: room that was set aside for it and never written. Files that a drive keeps elsewhere (OneDrive, packed
// ones) don't count. False too when that can't be told. least: how much of the file has to be missing: some drives keep no
// room for long rows of zeros in a file that is complete.
bool hasGaps(const QString& path, double least = 0.01);
// Another program has it open to write in it. (Only for a file that seems to be complete: while it is asked, for the blink of
// an eye, nobody else can open it for writing.) False too when that can't be told.
bool isHeld(const QString& path);
// One file, whatever name it is asked by (hard links have the same id). Empty: it isn't there.
QString fileId(const QString& path);

}  // namespace core::half
