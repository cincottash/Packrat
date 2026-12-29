// New files in the phone's own Download folder, under "Packrat", where every file app finds them. Android asks for no
// permission for that (from Android 10 on; on 9 they go into the app's own folder on the shared storage). Nothing is
// written over: a name that's taken gets a number. Any thread.
#pragma once

#include <QFile>
#include <QString>

namespace saved_files {

// Opens *file to write `name` in Download/Packrat/<folder> (folder: empty, or "Charade (1963)/Extras"). *made: its
// address, for finish() and remove().
bool create(QFile* file, const QString& folder, const QString& name, QString* made, QString* error);
bool hasFolder(const QString& name);           // one of that name is in Download/Packrat (Android may not say)
void finish(const QString& made);              // it's whole: other apps see it from now on
void remove(const QString& made);              // the half of one that was stopped; only what create() made

qint64 freeSpace();                            // bytes on the phone
void setFolderForPc(const QString& folder);    // the preview and the tests: a folder of their own

}  // namespace saved_files
