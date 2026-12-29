// What a file on the server is, by its name (for its icon, its color and the word in the Type column), and which picture
// stands for it: a film's poster beside or inside its folder, as Jellyfin, Kodi and Plex name them. Shared by the PC
// app and the phone app.
#pragma once

#include "Ssh.h"

#include <QHash>
#include <QList>
#include <QString>

namespace core::files {

enum class Kind { Folder, Video, Picture, Music, Subtitles, Text, Archive, Disc, Other };

Kind kindOf(const QString& name, bool isDir);
inline Kind kindOf(const RemoteEntry& e) { return kindOf(e.name, e.isDir); }
// "Folder", "Video", "Picture", "Text"...; for any other file its extension: "PDF File", "File".
QString kindWord(const RemoteEntry& e);

bool isPicture(const QString& name);    // one the apps can show (jpg, png, webp...)
bool isText(const QString& name);       // shown in the details pane
bool isMedia(const QString& name);      // video or sound: ffprobe knows its length

// What ffprobe says about a video or a song (-show_entries format=duration:stream=codec_type,codec_name,width,height
// -of default=nw=1).
struct MediaFacts {
    int seconds = 0;
    QString video;        // "HEVC, 3840 × 2160"
    QString sound;        // "AAC"
    QString resolution;   // "4K", "1080p"
};
MediaFacts parseMedia(const QString& output);

// "Night of the Living Dead (1968)" -> the title and "1968"; false: no year in it.
bool splitYear(const QString& name, QString* title, QString* year);

// The picture that stands for an item: its path on the server, with what tells one version of it from the next.
struct Poster {
    QString path;
    qint64 size = 0;
    qint64 modified = 0;   // seconds since 1970; 0: not known
    bool isEmpty() const { return path.isEmpty(); }
};

// The pictures of a folder's own items as far as its listing tells: a picture is its own; a video has the one of the
// same name beside it (film.jpg, film-poster.jpg, film-thumb.jpg); a season's folder "season01-poster.jpg".
// By full path.
QHash<QString, Poster> postersIn(const QString& folder, const QList<RemoteEntry>& entries);

// Lists the posters inside the folders of `folder` (one look, never deeper), and what it printed as folder -> poster:
// poster, folder, cover, movie, show, in that order.
QString findPostersCommand(const QString& folder);
QHash<QString, Poster> parsePosters(const QString& folder, const QString& output);

}  // namespace core::files
