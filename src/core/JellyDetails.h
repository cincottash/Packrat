// Pictures and Details of a title in Jellyfin: which facts and pictures it has, what was changed, what is sent back, and
// how it is said. No network and no window here.
//
// Jellyfin's call for new facts takes the WHOLE item: what isn't in it is gone afterwards. So the item is read fresh right
// before, only what was changed is put into it, and everything else goes back exactly as it came (with()).
#pragma once

#include "Jellyfin.h"

#include <QByteArray>
#include <QSize>
#include <QUrl>

namespace core::jelly::details {

// ---- which titles, and what of them ----
bool offered(const QString& type);                    // "Movie", "Series", "Season", "Episode", "MusicAlbum" ...
bool takesCollections(const QString& type);           // not a season, an episode, a collection
QStringList pictureKinds(const QString& type);        // "Primary", "Backdrop", "Logo": as Jellyfin names them
QString pictureName(const QString& kind, const QString& type);   // "Poster", an album's "Cover", an episode's "Picture"
enum Shape { Tall, Square, Wide, Free };              // Free: a logo, shown whole
Shape shapeOf(const QString& kind, const QString& type);
QString kindWord(const QString& type);                // in a sentence: "film", "show", "season"

// ---- the facts ----
enum Fact { Title = 1, Original = 2, Sorting = 4, Year = 8, Overview = 16, Tags = 32 };
constexpr Fact kFacts[] = {Title, Original, Sorting, Year, Overview, Tags};
struct Facts {
    QString title, original, sorting, overview;       // sorting: only one that somebody has set; empty: Jellyfin makes it from the title
    int year = 0;                                     // 0: none
    QStringList tags;
    bool operator==(const Facts&) const = default;
};
int factsOf(const QString& type);                     // those that make sense, as flags
Facts factsIn(const QJsonObject& item);
Facts tidy(Facts f);                                  // as Jellyfin keeps them: no blanks around, no tag twice
int differing(const Facts& a, const Facts& b);        // flags
void take(Facts& into, const Facts& from, int which);
QString label(Fact f);                                // "Sorting Title"
QString word(Fact f);                                 // "sorting title"
QString valueText(const Facts& f, Fact which);        // "“Metropolis”", "1927", "Nothing"
QString problem(const Facts& f);                      // why it can't be saved like this; empty: it can
QString yearProblem(const QString& typed);

// The item with these facts of `to`, and else exactly as it came.
QJsonObject with(QJsonObject item, const Facts& to, int which);

// Keep This When Jellyfin Refreshes: Jellyfin can lock title, overview and tags one by one; the others only together with the
// whole item, which for a show or an album would lock everything in it too (so that isn't done).
struct Locks {
    QStringList fields;                               // "Name", "Overview", "Tags"
    bool whole = false;
    bool operator==(const Locks&) const = default;
};
Locks locksIn(const QJsonObject& item);
bool isFolder(const QString& type);
int lockable(int which);                              // of these, those that have a lock of their own
Locks locksFor(Locks now, const QString& type, int changed);
QJsonObject withLocks(QJsonObject item, const Locks& to);
QString lockNote(const Locks& now, const QString& type, int changed);   // what the tick does for these; empty: nothing to say

// ---- somebody else was faster ----
// What is different from what was shown here at first, a line each: "Title: “Metropolis” is “Metropolis (Restored)” now".
struct Differs {
    int facts = 0;
    QStringList pictures;                             // kinds
    bool any() const { return facts || !pictures.isEmpty(); }
};
// (backdrops: all of them count, not only the first: some are to be taken away)
Differs differs(const QJsonObject& shown, const QJsonObject& now, const QStringList& kinds, int facts, bool backdrops = false);
QString tagOf(const QJsonObject& item, const QString& kind);   // changes when the picture does; empty: it has none
QStringList backdropsOf(const QJsonObject& item);              // the tags of all of them, the first is the one that is shown

// ---- pictures that Jellyfin found ----
struct Found {
    QString provider, url, thumb, language;           // language: "de"; empty: none on it, or not given
    int width = 0, height = 0, votes = 0;
    double rating = 0;
};
QList<Found> parseFound(const QJsonDocument& d);      // the answer of /Items/{id}/RemoteImages; only addresses of the web
QStringList parseProviders(const QJsonDocument& d, const QString& kind);   // those that know such pictures
QString sourceName(const QString& provider);          // "TheMovieDb": "TMDb"
QString sources(const QStringList& providers);        // "TMDb and OMDb"
QString languageText(const Found& f);                 // "German", "No Text"
QStringList languagesIn(const QList<Found>& l);       // as texts, "No Text" last
enum Order { BestFirst, LargestFirst };
QList<Found> chosen(const QList<Found>& all, const QString& language, Order order);   // language: as text; empty: any
QString sizeText(int width, int height);              // "1000 × 1500"
// A small one of the same picture for the tile, where the place it comes from has small ones (TMDb): a page of posters in
// their full size would be a hundred megabytes.
QString smallAddress(const Found& f, const QString& kind);

// ---- a picture of one's own ----
constexpr qint64 kMostBytes = 20 * 1024 * 1024;       // Jellyfin takes 30 million bytes, and it goes there as text (a third longer)
struct Kind {
    QString type, name;                               // "image/jpeg", "JPG"; empty: none of the three
    QSize size;                                       // as its first bytes say
};
Kind kindOf(const QByteArray& bytes);                 // by the bytes, never by the name
// Is all of it there? Its parts are stepped through to the end: one that was only half copied, or whose rest is empty, has none.
bool isWhole(const QByteArray& bytes);
QString ownProblem(const QByteArray& bytes);          // empty: it can be used
// A picture that won't look good: "Wide" (a poster that is wider than high), "Tall" (a backdrop), "Small"; empty: it fits.
QString misfit(const QSize& size, Shape shape);
QString misfitText(const QSize& size, Shape shape);   // as a sentence

// ---- collections ----
QString membersText(int count, const QStringList& types);   // "4 films", "1 show", "12 titles"
// A collection that was deleted and is made again: the new one with the texts and the locks of the old one, and else as it is.
QJsonObject likeBefore(QJsonObject fresh, const QJsonObject& was);

// ---- in words ----
QString list(const QStringList& words);               // "poster, title and tags"
QString capital(QString s);
QString changedText(const QStringList& words);        // "Poster and sorting title are changed."
QString awayText(const QStringList& words);           // of "poster", "2 of 6 backdrops": "The poster and 2 of 6 backdrops go away."
QString awayWord(const QString& kind, const QString& type, int away, int all);   // "poster", "2 of 6 backdrops"
QString nameOf(const Item& i);                        // "Metropolis", "Season 2 of Silent Nights"
QString fileStays(const QString& type);               // "The film file stays as it is."
// What Jellyfin writes beside the files itself, if its library is set to do so.
struct Beside {
    bool pictures = false, facts = false;
};
Beside besideOf(const QList<Library>& all, const QString& path);
bool inLibrary(const QList<Library>& all, const QString& file);      // it lies in one of the folders of the media, not in Jellyfin's own
QString goneFilesText(const QStringList& files, const QString& type);   // Jellyfin deletes a picture's file wherever it lies: "Its file poster.jpg beside the film is deleted, too."
QString besideText(const Beside& b, bool pictures, bool facts, const QString& type);   // empty: nothing of what is saved now

}  // namespace core::jelly::details
