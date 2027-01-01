// What goes where: a staging folder (downloads as they come) feeds the source folders on this PC (named for Jellyfin), and
// each source folder is linked to one or more target folders, on a server or on a drive. With more than one target the
// user is asked which one it is: shows can lie on two drives because one of them is full.
#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace core::links {

struct Target {
    QString server;                     // its name; empty: a folder of this PC (a mounted share, a drive)
    QString path;
    bool operator==(const Target&) const = default;
};

struct Source {
    QString path;
    QString takes;                      // movies, tv; empty: both, each in a folder of its own inside ("Movies", "TV")
    QList<Target> targets;
    bool operator==(const Source&) const = default;
};

struct Links {
    QStringList staging;
    QList<Source> sources;

    // The source folder for a film or an episode ("movies", "tv"): the one made for it, else one that takes both. -1: none.
    int sourceFor(const QString& kind) const;
    // The one a file of this PC lies in; -1: none. The innermost one when they lie in each other.
    int sourceOf(const QString& file) const;
    bool operator==(const Links&) const = default;
};

// "Movies/Charade (1963)/Charade (1963).mkv" as it is called inside that source folder (and its targets): a folder that
// takes only films needs no folder "Movies" in it.
QString nameIn(const Source& s, const QString& name);
// "movies" or "tv", by the first folder of such a name; empty: neither.
QString kindOf(const QString& name);

QJsonObject toJson(const Links& l);
Links fromJson(const QJsonObject& o);

}  // namespace core::links
