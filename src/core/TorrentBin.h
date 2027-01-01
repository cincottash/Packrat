// A removed torrent's files go to the Recycle Bin (the Trash on Linux), never away for good: what can't go there stays.
// Only the torrent's own files are touched. Its folder goes as a whole when nothing else is in it, so that one Restore
// brings everything back; else file by file, and the folders that are empty then are taken away.
#pragma once

#include <QString>
#include <QStringList>

namespace core::torrents {

struct Binned {
    int went = 0;            // files
    QStringList stayed;      // files that are still there, with their whole paths
};

// `files`: relative to `folder`, as the torrent names them. Ones that aren't there (not chosen, moved away) don't count.
Binned toBin(const QString& folder, const QStringList& files);

// What to say about files that stayed, as a sentence; empty when none did.
QString stayedText(const Binned& b, const QString& bin);   // bin: "the Recycle Bin"

}  // namespace core::torrents
