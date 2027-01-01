// The media folders of a server: films on one drive, shows on two, music somewhere else. What a folder holds, whether it can
// be one beside the others, and a look on the server for those that haven't been named yet.
#pragma once

#include "Ssh.h"

namespace core::mediafolders {

QStringList holdsChoices();                        // movies, tv, music, empty (everything), in the order of a drop-down
QString holdsText(const QString& holds);           // "Movies", "TV Shows", "Music", "Everything"
QString guessHolds(const QString& folder);         // by its name: "/media_24/TV" is "tv"; empty: the name doesn't say
QString holdsOfLibrary(const QString& kind);       // by Jellyfin's word for a library: "tvshows" is "tv"

QString tidy(const QString& typed);                // without blanks around it and slashes at its end
// Why a folder can't be one of them; empty: it can. others: the ones there are, without this one itself.
QString problem(const QString& folder, const QList<MediaFolder>& others);
// The folder to start with for films ("movies") or shows ("tv"): one that holds them, else one for everything, else the first.
QString startFor(const QList<MediaFolder>& all, const QString& holds);
// What a folder is called where there is little room: "TV", and "TV (media_24)" when another one has that name too.
QString title(const QString& path, const QStringList& all);
// Where "Movies" and "TV" (tops) are sent together: the folder that holds most of them as the server has them.
QString targetFor(const QList<MediaFolder>& all, const QStringList& tops);
// "3 folders", with what they hold, for one line.
QString summary(const QList<MediaFolder>& all);

// ---- on the server ----
struct Seen {
    QString path;
    bool there = true;
    bool found = false;                            // looked for, not one of those asked about
    qint64 free = -1, total = -1;                  // of its drive, bytes; -1: not known
    int folders = -1;                              // right inside of it
};
// One command that only reads. It looks at these folders and, with find, for others whose names say what they hold: at most
// 3 levels deep on each mounted drive, 20 seconds and 40 folders.
QString lookCommand(const QStringList& folders, bool find);
QList<Seen> parseLook(const QString& output);

struct Library {                                   // one of Jellyfin's, its folders as the server has them
    QString name, kind;
    QStringList folders;
};
struct Found {                                     // "Found on This Server"
    MediaFolder folder;
    QString about;                                 // "412 folders, a Jellyfin library"
};
// What could be added: Jellyfin's folders that are there, then the others. Without those that are in the list.
QList<Found> suggestions(const QList<Seen>& seen, const QList<Library>& libraries, const QList<MediaFolder>& have);

}  // namespace core::mediafolders
