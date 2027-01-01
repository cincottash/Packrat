// What is inside a film or a sound file: its container, length, picture, sound tracks, subtitles and chapters, and which
// devices play it as it is (by Media Inspection's rules, LibraryCheck.h). ffprobe tells it, as JSON: Jellyfin's own on the
// server, the one that came with ffmpeg on this PC. Here is only how it is asked and how its answer is read and said:
// no program is started and there is no network.
#pragma once

#include "Jellyfin.h"
#include "LibraryCheck.h"

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

namespace core::media {

struct Track {
    enum Kind { Picture, Sound, Subtitles, Cover } kind = Picture;   // Cover: a picture kept in the file, not the film's
    jelly::Stream s;                          // as Jellyfin has it: codec, size, language, range ("HDR10", "DOVIWithHDR10")
    QString profile;                          // "DTS-HD MA", "Main 10"
    QString layout;                           // "5.1(side)"
    double fps = 0;
    bool interlaced = false, comment = false, forDeaf = false;
};
struct Chapter {
    int at = 0;                               // seconds
    QString name;
};
struct Info {
    QString why;                              // nothing is known, and why, in a sentence; empty: all is well
    QString path, container;                  // "MKV"
    double seconds = 0;
    qint64 size = 0, bitRate = 0;             // of the whole file
    QDateTime made;
    QString title;
    QList<Track> tracks;
    QList<Chapter> chapters;
    int attached = 0;                         // fonts and other files in it
    bool ok() const { return why.isEmpty(); }
    const Track* picture() const;
    const Track* sound() const;               // the one that is taken first
    QList<Track> of(Track::Kind k) const;
    check::Version version() const;           // for the rules
    QList<check::Plays> plays() const { return check::playsOn(version()); }
};

// What a list's row says of a file, worked out once.
struct Brief {
    QString picture, sound;                   // "4K, HDR10", "TrueHD 7.1"
    qint64 pixels = 0;                        // what the pictures are sorted by
    int playing = 0, of = 0;                  // "2 of 3" devices play it as it is; of 0: not known
    bool ok = false;
};
Brief brief(const Info& i);

// ffprobe's answer to arguments(). size: the file's, as its folder tells it.
Info parse(const QByteArray& json, const QString& path, qint64 size = 0);
QStringList arguments();                      // for ffprobe; the file comes last

// ---- in words ----
QString hdr(const Track& t);                  // "HDR10", "Dolby Vision", "HLG"; empty: none
QString framesText(double fps);               // "24 fps", "23.976 fps"
QString channels(const Track& t, bool title); // "5.1", "Mono" (in a line of its own words: "mono")
QString codec(const Track& t);                // "HEVC", "DTS-HD", "SRT"
QString pictureShort(const Info& i);          // "4K, HDR10", "4K, 60 fps", "1080p"
QString soundShort(const Info& i);            // "TrueHD 7.1"
QString languageOf(const Track& t);           // "English", "Unknown"
QString trackName(const Track& t);            // "Picture", "Sound", "Subtitles", "Cover"
QString trackText(const Info& i, const Track& t);   // "HEVC, 3840 × 2160, 24 fps, 10-bit, HDR10"
qint64 pictureRate(const Info& i);            // the picture's bits per second; 0: not known
QString dimensions(const Track& t);           // "3840 × 2160"
using Facts = QList<QPair<QString, QString>>;
Facts facts(const Info& i);                   // "Size", "Length", "Bit Rate", "Container", "Chapters", "Made"
QString kindWord(const QString& name, bool sound);   // "Film", "Episode", "Video", "Music"
QString shortName(const QString& name);       // "Charade (1963)" of "Charade (1963) - 4K.mkv"
QString asText(const Info& i, const QString& name);  // all of it, to be pasted somewhere

// ---- asking a server ----
// What on a server can look into films. Jellyfin brings its own ffprobe along; in Docker that is in its container, which
// sees some of the server's folders under names of their own.
struct Tools {
    struct Container {
        QString docker;                       // "docker", or "sudo -n docker"
        QString id, program;
        QString folders;                      // "its folder|the server's", a line each
    };
    QList<Container> containers;
    QString program;                          // on the server itself; empty: none
    bool asked = false;                       // the answer came to its end
    bool none() const { return containers.isEmpty() && program.isEmpty(); }
};
QString findCommand();                        // only reads
Tools parseTools(const QString& output);
QString inContainer(const QString& path, const QString& folders);   // empty: it can't see it
// The command for these files (few of them, one after the other, at the lowest priority), and its answers by path. One that
// can't be asked about has its reason in `cannot`.
QString readCommand(const Tools& t, const QStringList& paths, QHash<QString, QString>* cannot = nullptr);
QHash<QString, QByteArray> answers(const QByteArray& output, const QStringList& paths);
QString noTools();                            // "Nothing on this server can look into films..."

}  // namespace core::media
