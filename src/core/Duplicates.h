// Duplicates of Media Inspection: a film in two files, a show in two folders. Every copy is an entry of its own; what would go
// with one of them, and what is only in it, is worked out here. Nothing here changes anything.
//
// The rules: one copy of a title always stays. An episode goes only when one of the copies that stay has it too. What is only
// in the copy that goes stays where it is, unless it was asked for. A whole folder goes only when everything in it goes.
#pragma once

#include "LibraryCheck.h"

namespace core::check {

bool isShow(const Finding& f);                // a show in several folders (else: a film in several files)

// What one copy is, in words: the columns of the list.
QString copyTitle(const Version& v);          // "Bonanza (1959) [imdbid-tt0052451]", "Metropolis (1927) - 4K"
QString copyPlace(const Finding& f, int copy);   // the folder it is in: "/drive1/TV"
QString copyText(const Version& v);           // "Seasons 1-4", "4K, HEVC"
QString seasonsText(QList<int> seasons);      // "Seasons 1-3, 5", "Season 1 and Specials"; none: empty
QString episodesText(const QList<Episode>& l);   // "Season 2: episodes 4 and 5", one line for each season
// A copy as a row of the list: its name, its place, what is there; "missing" is what is only in it.
Finding copyRow(const Finding& f, int copy);

// What goes when these copies of a title go and the others stay.
struct Going {
    QStringList paths;                        // the videos
    QStringList stays;                        // those that hold the same, and have to be there
    QList<Episode> only;                      // of a show: in none of the copies that stay
    qint64 size = 0;
};
Going goingOf(const Finding& f, int copy, const QSet<int>& away);
QSet<int> others(const Finding& f, int keep);    // all copies but this one
QList<Episode> onlyIn(const Finding& f, int copy);   // in none of the other copies
// "Seasons 3, 4 plus 12 episodes": whole seasons where no other copy has any of it. None: empty.
QString onlyText(const Finding& f, int copy);
QString leftText(const Finding& f, int copy, const QSet<int>& away);    // the same for what stays when these go
QString goingText(const Finding& f, int copy, const QSet<int>& away);   // what goes: "Seasons 1, 2"; all of it: "Everything"

// The subtitles that lie beside the episodes of a show. files: by folder.
void markTexts(Finding& f, const QHash<QString, QList<const File*>>& files);
// Episodes that go with their subtitles, where no copy that stays has any for them.
int textsLost(const Finding& f, const QSet<int>& away);

// Files went, or came: what the title is now. false: it isn't there twice any more.
bool without(Finding& f, const std::function<bool(const QString& path)>& gone);
bool settle(Finding& f);

// The subtitles, texts and pictures of a folder that belong to these videos and to no other one of it. folder: all of its files.
QStringList besideOf(const QSet<QString>& videos, const QList<const File*>& folder);

// What is moved, file by file or folder by folder, with everything as it is on the server at this moment.
struct Removal {
    QList<Finding> go;                        // the size and the time of a folder are still to be asked for
    QStringList stays;
    QStringList files;                        // every one that is moved, also those in a folder that goes as one
    int videos = 0, left = 0;                 // left: files with episodes that stay because they are only there
    int texts = 0;                            // episodes that go with the only subtitles there are for them
    int linked = 0;                           // files that are the same as the one that stays, under a second name or through another path
    qint64 size = 0;
};
// also: what is only in these copies goes too. now: everything in their folders and in those of the copies that stay.
// open: folders that don't go as one, because there is more in them than the list says.
Removal removalOf(const Finding& f, const QSet<int>& away, bool also, const QList<File>& now, const QStringList& roots, const QSet<QString>& open = {});
QStringList foldersOf(const Finding& f);      // that have to be read for it

}  // namespace core::check
