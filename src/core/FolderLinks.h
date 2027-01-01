// What goes where: staging folders (downloads as they come) feed the source folders on this PC (named for Jellyfin), and
// each source folder is linked to one or more target folders, on a server or on a drive. With more than one target the
// user is asked which one it is: shows can lie on two drives because one of them is full.
//
// What nobody has chosen stays the usual one: no staging folder of one's own (the torrent program's download folder), a
// source folder without a path ("Ready for Jellyfin" beside the first staging folder), the media folders of the first server
// as targets (usualTargets). complete() fills them in; the app knows what they are (FolderFlow).
#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>

namespace core::links {

struct Target {
    QString server;                     // its name; empty: a folder of this PC (a mounted share, a drive)
    QString path;
    bool operator==(const Target&) const = default;
    bool isValid() const { return !path.isEmpty(); }
    QString placeOf(const QString& name) const;   // "Media Server:/srv/media/TV/..." or the path here, as it is remembered
};

struct Source {
    QString path;                       // empty: the usual one
    QString takes;                      // movies, tv; empty: both, each in a folder of its own inside ("Movies", "TV")
    QList<Target> targets;
    bool operator==(const Source&) const = default;
};

// No line between these two: the staging folder doesn't feed this source folder.
struct Cut {
    QString staging, source;
    bool operator==(const Cut&) const = default;
};

struct Links {
    QStringList staging;
    QList<Source> sources;
    QList<Target> targets;              // all target folders there are, linked or not
    QList<Cut> cuts;
    bool usualTargets = true;           // none was ever chosen: the media folders of the server are used
    QString server;                     // ... of this one; empty: the first

    // The source folder for a film or an episode ("movies", "tv"): the one made for it, else one that takes both. -1: none.
    // staging: only those that this staging folder feeds.
    int sourceFor(const QString& kind, const QString& staging = {}) const;
    // The one a file of this PC lies in; -1: none. The innermost one when they lie in each other.
    int sourceOf(const QString& file) const;
    int stagingOf(const QString& file) const;
    int source(const QString& path) const;   // by its path
    bool isCut(const QString& staging, const QString& source) const;
    bool feeds(int staging, int source) const;   // something goes from this one to that one
    bool operator==(const Links&) const = default;

    // ---- Changes. Each leaves the rest as it is, and nothing is there twice.
    bool addStaging(const QString& path);
    bool setStaging(int at, const QString& path);
    void removeStaging(int at);
    bool addSource(const QString& path, const QString& takes);
    bool setSource(int at, const QString& path);
    // Movies, shows or both. Where things land stays: films of "/srv/media" (in its folder Movies) go to "/srv/media/Movies"
    // once the folder takes only films. holds: what a target is known to hold.
    void setTakes(int at, const QString& takes, const std::function<QString(const Target&)>& holds);
    void removeSource(int at);
    bool addTarget(const Target& t);
    bool setTarget(const Target& from, const Target& to);   // also in the links
    void removeTarget(const Target& t);
    bool link(int source, const Target& t);
    bool unlink(int source, const Target& t);
    // The staging folder feeds this source folder; a file goes to one source folder only, so another one that got the same
    // from it doesn't any more.
    void feed(int staging, int source);
    void starve(int staging, int source);
};

// "Movies/Charade (1963)/Charade (1963).mkv" as it is called inside that source folder (and its targets): a folder that
// takes only films needs no folder "Movies" in it. fullName() is the way back.
QString nameIn(const Source& s, const QString& name);
QString fullName(const Source& s, const QString& inside);
// "movies" or "tv", by the first folder of such a name; empty: neither.
QString kindOf(const QString& name);
// What goes to one place together: a film or a show ("TV/Bonanza (1959)"); of other files the folder at the top, or the file.
QString itemOf(const QString& name);
// "Movies", "TV": what a folder of this name holds; empty: nothing that its name says.
QString holdsByName(const QString& path);

// Does what is called `name` in that source folder go to a target that holds `holds` (movies, tv; empty: everything), and
// what is it called there? From a folder that takes both, films only go to a folder for films, without "Movies" in front.
bool goesTo(const Source& s, const QString& name, const QString& holds);
QString nameAt(const Source& s, const QString& name, const QString& holds);

// The single folders that older versions kept: one of each, and whether it went to the server or to the folder here.
struct Single {
    QString staging, ready, from, target, server, to, folder;
    bool isEmpty() const { return staging.isEmpty() && ready.isEmpty() && from.isEmpty() && server.isEmpty() && to.isEmpty() && folder.isEmpty(); }
};
Links takenOver(const Single& one);

// With the usual ones filled in, where nothing was chosen. The places in the lists stay the same.
Links complete(Links l, const QString& usualStaging, const std::function<QString(const QString& staging)>& usualSource, const QList<Target>& usual,
               const std::function<QString(const Target&)>& holds);

QJsonObject toJson(const Links& l);
Links fromJson(const QJsonObject& o);
QJsonObject toJson(const Target& t);
Target targetFrom(const QJsonObject& o);

}  // namespace core::links
