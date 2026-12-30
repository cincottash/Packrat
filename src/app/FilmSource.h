// What the player plays: a movie or a song of Jellyfin (JellyFilm.h), a file on the server or one on this computer. It
// knows where the player reads it, what it is called, what can be done with it and what comes after it.
#pragma once

#include "RemoteFilm.h"
#include "VideoEngine.h"

#include <QObject>
#include <QPixmap>

#include <functional>

class QMenu;

class FilmSource : public QObject {
    Q_OBJECT
public:
    struct Act {                                              // a button under the film
        QString id, text, tip = {};
        std::function<void()> run = {};
        std::function<void(QMenu*)> fill = {};                // ... that opens a menu
    };
    struct Next {
        QString id, name, text;                               // "3. The Tent Show", "24 min"
    };
    struct Quality {
        QString id, name;                                     // "" for the original
    };
    struct Track {                                            // a sound or subtitles the engine doesn't have (yet)
        int id = 0;
        QString name, whyNot = {};
        bool chosen = false;
    };
    using QObject::QObject;

    virtual QString page() const = 0;                         // where it was opened: "jellyfin", "server", "staging"
    virtual QString id() const = 0;
    virtual QString title() const = 0;
    virtual QString beside() const { return {}; }             // after the title: "1926", "Season 1, Episode 4"
    virtual QString about() const { return {}; }
    virtual bool isSound() const { return false; }            // music: its cover is shown
    virtual QPixmap cover(QSize) { return {}; }               // device pixels
    virtual QList<Act> acts() { return {}; }

    // ready() or failed() follows. at: seconds; below 0: where it was left.
    virtual void begin(double at) = 0;
    virtual void opened(VideoEngine&) {}                      // its first picture is there
    virtual void report(const VideoEngine&, bool) {}          // every second; true: paused, went on or jumped
    virtual void over(double, bool) {}                        // where it was stopped; true: played to its end

    virtual QList<Quality> qualities() const { return {}; }
    virtual QString quality() const { return {}; }
    virtual void setQuality(const QString&) {}                // begin() follows
    // While the server converts, the engine knows only what is sent just now: then these lists hold.
    virtual bool hasOwnTracks() const { return false; }
    virtual QList<Track> sounds() const { return {}; }
    virtual QList<Track> subtitles() const { return {}; }     // also beside the engine's: files of their own
    virtual bool setSound(int) { return false; }              // true: begin() has to follow
    virtual void setSubtitle(VideoEngine&, int) {}            // of subtitles()
    virtual void soundChosen(int) {}                          // which stream of the file the engine plays now
    virtual void subtitleChosen(int) {}                       // ... and shows now; -1: none
    virtual QList<VideoEngine::Chapter> chapters() const { return {}; }   // when the engine has none

    virtual QList<Next> next() const { return {}; }           // what comes after it
    virtual bool goesOn() const { return false; }             // the next one starts by itself
    virtual bool go(const QString&) { return false; }         // to one of those: begin() follows
    virtual int openRequests() const { return 0; }            // words on their way to the server

signals:
    void ready(const VideoEngine::Film& film);
    void failed(const QString& why);
    void changed();                                           // its words, its buttons, what comes next
};

// A file: on this computer, or on the server over SSH.
class FileFilm : public FilmSource {
    Q_OBJECT
public:
    FileFilm(const QString& page, const QString& path, QObject* parent = nullptr);                                    // here
    FileFilm(const QString& page, const RemoteFilm::Login& login, const QString& path, QObject* parent = nullptr);    // there
    QString page() const override { return m_page; }
    QString id() const override { return m_path; }
    QString title() const override;
    QString about() const override;
    bool isSound() const override;
    QList<Act> acts() override { return actions; }
    void begin(double at) override;
    QList<Act> actions;                                       // given by its page

private:
    QString m_page, m_path;
    bool m_remote = false;
    RemoteFilm::Login m_login;
};
