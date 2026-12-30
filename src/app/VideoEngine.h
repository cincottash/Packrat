// The inside of the built-in player: libmpv, loaded while the program runs (it isn't part of the program), and drawn by
// a thread of its own into pictures. A widget only paints the newest picture (VideoView.h), so the window stays an
// ordinary one: it isn't made anew when a film starts, and nothing waits for the film.
#pragma once

#include <QImage>
#include <QMutex>
#include <QObject>
#include <QPointer>
#include <QSize>
#include <QStringList>
#include <QVector>

#include <memory>

class VideoPainter;
struct mpv_handle;
struct mpv_event_property;
struct mpv_stream_cb_info;

class VideoEngine : public QObject {
    Q_OBJECT

public:
    struct Track {
        int id = 0;
        int index = -1;                                       // which stream of the file it is; -1: from a file of its own
        QString title, language, codec;                       // "Commentary", "eng", "ac3"
        int channels = 0;
        bool chosen = false, isDefault = false, forced = false, external = false;
    };
    struct Chapter {
        double at = 0;                                        // seconds
        QString title;
    };
    // Where a film is read from when it is neither a file here nor an address: the library's own thread asks for the next
    // piece, and waits for it.
    class Reader {
    public:
        virtual ~Reader() = default;
        virtual qint64 size() = 0;                            // below 0: it can't be opened, problem() says why
        virtual qint64 read(char* to, qint64 most) = 0;       // 0: the end; below 0: it broke
        virtual bool seek(qint64 at) = 0;
        virtual void cancel() = 0;                            // from another thread: whatever waits comes back at once
        virtual QString problem() const = 0;
    };
    struct Film {
        QString address;                                      // http(s)://... or a file; with a reader: anything
        std::shared_ptr<Reader> reader = {};
        QString title = {};
        QStringList headers = {};                             // "X-Emby-Token: ...": never part of the address
        double start = 0;                                     // seconds
        QStringList subtitles = {};                           // more of them, from files of their own
        QString sound = {}, subtitle = {};                    // languages wanted: "eng,en"; subtitle "no": none
        int soundIndex = -1, subtitleIndex = -1;              // ... or which streams of the file; -1: by the languages
        bool paused = false;
        bool besides = false;                                 // subtitles in files of its name, beside it, are taken too
    };
    enum class End { Finished, Stopped, Failed, Broke };      // Broke: in the middle, the server sends no more
    Q_ENUM(End)

    // Loads the library from this file, or finds the system's own (Linux). false: *why says what is missing.
    static bool load(const QString& file, QString* why = nullptr);
    static bool isLoaded();
    static QString version();                                 // "mpv 0.41"
    static void setSilent(bool on);                           // for tests: no sound device is opened

    explicit VideoEngine(QObject* parent = nullptr);
    ~VideoEngine() override;

    void open(const Film& film);
    void stop();
    bool isOpen() const { return m_open; }

    void setPaused(bool on);
    void seek(double seconds, bool exact = true);
    void skip(double seconds);
    void setVolume(int percent);                              // 0 to 130
    void setMuted(bool on);
    void setSpeed(double times);
    void setSound(int track);
    void setSubtitle(int track);                              // 0: none
    void addSubtitle(const QString& address, const QString& title, const QString& language);   // from a file of its own, and chosen
    void setSubtitleSize(double times);
    void setSubtitleDelay(double seconds);
    void setSubtitleRoom(double share);                       // how much of the picture's height below them stays free

    bool paused() const { return m_paused; }
    bool held() const { return m_held; }                      // it was told to pause (at its end the library pauses by itself)
    bool waiting() const { return m_waiting; }                // for the network
    bool muted() const { return m_muted; }
    int volume() const { return m_volume; }
    double speed() const { return m_speed; }
    double subtitleSize() const { return m_subtitleSize; }
    double subtitleDelay() const { return m_subtitleDelay; }
    bool atEnd() const { return m_ended; }                    // over, on its last picture
    double at() const { return m_at; }
    double length() const { return m_length; }
    double loadedTo() const { return m_loadedTo; }            // how far it is read ahead
    QSize filmSize() const { return m_filmSize; }             // as it is to be shown
    const QVector<Track>& sounds() const { return m_sounds; }
    const QVector<Track>& subtitles() const { return m_subtitles; }
    const QVector<Chapter>& chapters() const { return m_chapters; }
    QString decoder() const;                                  // "nvdec", "" (the processor)
    int dropped() const;                                      // pictures left out because they came too late

    // The picture to paint now, of the size asked for (in real pixels). It has black where the film doesn't reach.
    void setPictureSize(const QSize& pixels);
    QImage picture() const;
    QString painter() const;                                  // "OpenGL" or "processor"

signals:
    void pictureChanged();
    void moved();                                             // at(), length() or loadedTo()
    void changed();                                           // everything else
    void opened();                                            // the first picture is there
    void ended(VideoEngine::End how, const QString& why);

private:
    void drain();
    void property(const mpv_event_property& p);
    void command(const QStringList& words);
    void letReaderGo();
    void forget();
    void set(const char* name, const QString& value);
    static int openReader(void* self, char* address, mpv_stream_cb_info* info);   // on a thread of the library

    mpv_handle* m_mpv = nullptr;
    std::unique_ptr<VideoPainter> m_painter;
    bool m_open = false, m_shown = false, m_paused = false, m_waiting = false, m_muted = false;
    int m_volume = 100;
    double m_subtitleSize = 1, m_subtitleDelay = 0;
    int m_subtitlePlace = 100;
    bool m_ended = false, m_held = false, m_far = false;                      // m_far: it comes from a server
    int m_wantSound = -1, m_wantSubtitle = -1;                // of the film being opened, until its streams are known
    QMutex m_readerLock;
    std::shared_ptr<Reader> m_reader;
    double m_speed = 1, m_at = 0, m_length = 0, m_loadedTo = 0;
    QSize m_filmSize;
    QVector<Track> m_sounds, m_subtitles;
    QVector<Chapter> m_chapters;
};
