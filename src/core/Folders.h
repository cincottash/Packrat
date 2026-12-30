// Folders as a person names them: what is wrong with a typed one, whether two names mean the same place, and whether
// files can be sent from one to the other (and taken out of the first) without losing any.
#pragma once

#include <QString>
#include <QStringList>

namespace core {

// What is wrong with a folder that was typed, in words for a person; empty: nothing. The folder needn't be there yet.
QString folderProblem(const QString& typed);

// The same folder on the disk, however it is named: other letters in upper case, a link, a second drive letter, a share of
// this computer. False when one of them isn't there.
bool sameFolder(const QString& a, const QString& b);

// Why files can't be sent from one folder of this computer to another; empty: they can. The two must not be the same place,
// and the target not inside the source, nor may a folder the files lie in (relative to the source) be one of the target's
// by a link: a file "sent" onto itself and then taken out of the source would be gone.
QString sendProblem(const QString& from, const QString& to, const QStringList& files = {});

// How much room is left where a folder is (or will be made); -1: not known.
qint64 freeSpace(const QString& folder);

// On a drive of this computer itself: not a network drive and not a server's folder shown as a drive (sshfs, rclone).
// Such a folder can be the very one on the server that files are sent to.
bool onOwnDrive(const QString& folder);

// Removes one file. Why it can't, in words and as the end of a sentence ("it is open in another program"); empty: it is gone.
// A file that is open here (a torrent that is shared) says so.
QString removeFile(const QString& path);

}  // namespace core
