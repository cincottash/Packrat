// The player: one film at a time in the whole program. Its picture (PlayerBox.h) is wherever it can be seen: in the card of
// the page it was opened on (PlayerCards.h), in a corner of the window while another page is shown, or on the whole screen.
#pragma once

#include "FilmSource.h"
#include "PlayerBox.h"
#include "PlayerLibrary.h"
#include "Settings.h"

#include <QObject>
#include <QPointer>
#include <QTimer>

class PlayerSlot;
class QWidget;

class Player : public QObject {
    Q_OBJECT
public:
    enum Step {
        Nothing,                                              // no film
        Fetching,                                             // the player itself, once
        Opening,
        Playing,                                              // or paused
        Over,                                                 // on its last picture
        Failed                                                // words(): why
    };
    struct Choice {
        QString key, name, whyNot = {};
        bool chosen = false;
    };
    // window: in whose corner the film goes on.
    Player(Settings& s, QWidget* window);
    ~Player() override;

    void open(FilmSource* film, double at = -1);              // it's the player's from now on. at: seconds; below 0: where it was left
    void close();
    FilmSource* film() const { return m_film; }
    bool goOn(const QString& page, const QString& id);        // this film plays already: it's shown and goes on. false: it doesn't
    Step step() const { return m_step; }
    QString words() const { return m_words; }
    double share() const { return m_share; }                  // of the fetching; below 0: not known
    int countdown() const { return m_countdown; }             // seconds until the next one begins; 0: it doesn't
    void stay();                                              // it doesn't begin by itself
    VideoEngine* engine() const { return m_engine; }          // null before the first film
    PlayerLibrary& library() const { return *m_library; }
    Settings& settings() const { return m_s; }

    void again();                                             // Play Again, Try Again
    void toggle();                                            // pause, go on
    void setPaused(bool on);
    void skip(double seconds);
    void seek(double at, bool exact = true);
    void goTo(double at);                                     // to a chapter: also when it couldn't be played, that's one more try
    void next(const QString& id = {});
    double at() const;
    double length() const;
    bool paused() const;

    QList<Choice> sounds() const;
    QList<Choice> subtitles() const;                          // the first: none
    QList<Choice> qualities() const;
    static QList<Choice> speeds(double now);
    QList<VideoEngine::Chapter> chapters() const;
    int chapterAt(double at) const;                           // -1: none
    void setSound(const QString& key);
    void setSubtitle(const QString& key);
    void setQuality(const QString& key);
    void setSpeed(const QString& key);
    void setVolume(int percent);
    void setMuted(bool on);
    void setTextSize(int percent);
    static QString nameOf(const VideoEngine::Track& t, bool sound);

    PlayerBox* box() const { return m_box; }
    void addSlot(PlayerSlot* slot);
    void placeSoon() { m_place.start(); }                     // a slot came or went
    void rest();                                              // its picture is hidden, and no page's any more
    bool isFull() const { return m_full != nullptr; }
    void setFull(bool on);
    bool inCorner() const { return m_corner; }
    void toCorner();                                          // the small player, also while its card is there; goBack() ends it
    void goBack();                                            // to the page with the film
    void keepSettings() { emit settingsChanged(); }
    static void setTryAgainMs(int ms);                        // tests: how long after the first try
    void quit();                                              // the program ends: Jellyfin still gets to know where it was left

signals:
    void changed();                                           // everything but the place in the film
    void moved();
    void filmChanged();                                       // another one, or none
    void backWanted(const QString& page);
    void settingsChanged();
    void said(const QString& text, bool problem);

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    bool wake();                                              // the engine
    void begin();
    void setStep(Step s, const QString& words = {});
    void ended(VideoEngine::End how, const QString& why);
    void failed(const QString& why);
    void place();
    void anew();
    QWidget* root() const;                                    // in whose corner the small player is
    void second();
    void keepAwake();
    QRect cornerRect() const;
    void letGo(double at, bool finished);

    Settings& m_s;
    QPointer<QWidget> m_window;
    PlayerLibrary* m_library;
    VideoEngine* m_engine = nullptr;
    QPointer<PlayerBox> m_box;                                // (its page may go first)
    QList<QPointer<PlayerSlot>> m_slots;
    QPointer<QWidget> m_full;                                 // the window on the whole screen
    QPointer<FilmSource> m_film;
    Step m_step = Nothing;
    QString m_words;
    double m_wanted = -1, m_share = -1;
    bool m_corner = false, m_wantCorner = false, m_awake = false, m_wasPaused = false, m_startPaused = false;
    bool m_wantKeys = false;                                  // the keyboard is for the film once it's in its place
    bool m_other = false;                                     // another quality or sound was chosen at its end: it begins anew with it
    int m_countdown = 0;
    int m_tries = 0;                                          // after a line that broke; 0: none did
    double m_brokeAt = -1;
    QTimer m_place, m_second, m_retry;
};
