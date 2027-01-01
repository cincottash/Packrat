// The media half of the Jellyfin page: Home, a library, Favorites, a search, and the page of a movie, an episode, a show, an
// album, a collection or a person. Everything in a row or a grid of posters opens with a click.
#pragma once

#include "JellyfinPlaces.h"
#include "PathCells.h"
#include "JellyfinPosters.h"

class Player;
class PlayerCards;
class QComboBox;
class QPushButton;
class QStackedWidget;

namespace dash {
class Rows;
}

class MediaPlace : public JellyPlace {
    Q_OBJECT
public:
    using JellyPlace::JellyPlace;
    virtual void itemChanged(const core::jelly::Item& i);         // watched, a favorite: wherever it is shown
    virtual void renewed(const QString&) { look(); }              // looked up again
    QList<Posters*> shelves() const;
    QLabel* nothing() const { return m_nothing; }                 // tests

protected:
    bool eventFilter(QObject* o, QEvent* e) override;
    // A row or a grid of posters. none: said when there is nothing.
    Posters* shelf(QVBoxLayout* into, Posters::Shape shape, Posters::Way way, const QString& none);
    // Asks for what it shows; the ones after those are asked for when they're scrolled to. least: how many at first.
    // hold: what is shown stays until the answer is here, also when it's something else (a search, letter by letter).
    void fill(Posters* p, const QString& path, const JellyfinClient::Query& query, int least = 40, bool hold = false);
    void clear(Posters* p);
    // Its card is only there while something is in it, as in Jellyfin. nothing: said when all of these are empty.
    void onlyWithSomething(const QString& card, Posters* p);
    void setNothing(const QString& text);
    void startWithSomething();                                    // in place of start()
    static JellyfinClient::Query usualFields(), setFields();

private:
    struct Asked {
        QString path;
        JellyfinClient::Query query;
        int round = 0;
        bool waiting = false;
    };
    void ask(Posters* p, int from, int count);
    void showNothing();
    QHash<Posters*, Asked> m_asked;
    QList<QPointer<Posters>> m_shelves;
    QHash<QString, QPointer<Posters>> m_only;                     // by their cards
    QLabel* m_nothing = nullptr;
    QString m_nothingText;
    bool m_slow = false;                                          // the server takes its time: said
};

// The film that plays: the cards of the player (PlayerCards.h).
class PlayerPlace : public JellyPlace {
    Q_OBJECT
public:
    PlayerPlace(JellyfinClient& c, Settings& s, JellyActions& a, Player& p);
    PlayerCards* cards() const { return m_cards; }

private:
    PlayerCards* m_cards;
};

class HomePlace : public MediaPlace {
    Q_OBJECT
public:
    HomePlace(JellyfinClient& c, Settings& s, JellyActions& a);
    void look() override;
    void itemChanged(const core::jelly::Item& i) override;
    static QString libraries(const QList<core::jelly::Item>& views);   // with others Home is made anew

private:
    Posters *m_resume = nullptr, *m_next = nullptr, *m_favorites = nullptr;
    QHash<QString, Posters*> m_latest;                            // by the library's id
};

class LibraryPlace : public MediaPlace {
    Q_OBJECT
public:
    LibraryPlace(JellyfinClient& c, Settings& s, JellyActions& a);
    void setsChanged();                                           // a collection was made, changed or deleted
    void openLibrary(const core::jelly::Item& view, bool newest = false);   // or a folder in one; newest: what came last at the top, this time
    void look() override;
    Posters* posters() const { return m_posters; }
    QComboBox* sortBox() const { return m_sort; }
    QComboBox* showBox() const { return m_show; }
    QComboBox* genreBox() const { return m_genre; }
    QComboBox* whatBox() const { return m_what; }
    QPushButton* directionButton() const { return m_down; }
    QPushButton* allButton() const { return m_all; }              // there while the filters leave nothing
    QString countText() const;

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void ask();
    void fillBoxes();
    void keep();
    bool isFiltered() const;
    QStringList kept() const;                                     // sort, "down", show, what, genre, its name
    core::jelly::Item m_view;
    Posters* m_posters = nullptr;
    QComboBox *m_what = nullptr, *m_sort = nullptr, *m_show = nullptr, *m_genre = nullptr;
    QPushButton *m_down = nullptr, *m_all = nullptr;
    bool m_downwards = false, m_newest = false;                   // from Z, from the newest, from the best
    QLabel* m_count = nullptr;
    QElapsedTimer m_when;
};

class FavoritesPlace : public MediaPlace {
    Q_OBJECT
public:
    FavoritesPlace(JellyfinClient& c, Settings& s, JellyActions& a);
    void look() override;
    void itemChanged(const core::jelly::Item& i) override;

private:
    QList<QPair<QString, Posters*>> m_rows;                       // Jellyfin's type, its row
};

class SearchPlace : public MediaPlace {
    Q_OBJECT
public:
    SearchPlace(JellyfinClient& c, Settings& s, JellyActions& a);
    void open(const QString& text) override;
    void look() override;

private:
    QString m_text;
    QList<QPair<QString, Posters*>> m_rows;
};

// ---------------------------------------------------------------------------------------------------------------

namespace jellyparts {

// The card with the poster, the facts and the buttons.
class About : public QWidget {
    Q_OBJECT
public:
    About(JellyfinClient& c, JellyActions& a, QWidget* parent = nullptr);
    void set(const core::jelly::Item& i);
    QPushButton* button(const QString& id) const { return m_buttons.value(id); }   // watched, favorite, files
    QToolButton* play() const { return m_play; }
    QToolButton* more() const { return m_more; }
    QLabel* where() const { return m_where; }                     // an episode's show (a link) and season, over its name
    QString text() const;                                         // tests

signals:
    void opened(const QString& what);                             // "series", "artist"

protected:
    void resizeEvent(QResizeEvent* e) override;

private:
    QString whyNoFiles() const;
    class Picture;
    void fit();
    JellyfinClient& m_c;
    JellyActions& m_do;
    core::jelly::Item m_item;
    Picture* m_picture;
    QLabel *m_where, *m_title, *m_facts, *m_overview;
    QToolButton *m_play, *m_more;
    QHash<QString, QPushButton*> m_buttons;
    dash::Rows* m_rows;
};

// What the file is, and what is right or wrong with it.
class Checks : public QWidget {
public:
    explicit Checks(QWidget* parent = nullptr);
    void set(const core::jelly::Item& i, bool whole, bool away);  // whole: everything about it is known; away: it can't be asked for
    QString text() const;                                         // tests

private:
    dash::Rows* m_rows;
    QLabel* m_later;
    QVBoxLayout* m_lines;
    QList<pathcells::SignLabel*> m_labels;
};

// VLC, the browser and every device that can be told to play, each with a button.
class PlayOn : public QWidget {
public:
    PlayOn(JellyActions& a, QWidget* parent = nullptr);
    void set(const core::jelly::Item& i);                         // also: the devices are other ones
    QPushButton* button(const QString& target) const { return m_buttons.value(target); }

private:
    JellyActions& m_do;
    core::jelly::Item m_item;
    QVBoxLayout* m_v;
    QStringList m_shown;
    QHash<QString, QPushButton*> m_buttons;
};

}  // namespace jellyparts

// The page of one thing: what is known of it is shown at once, the rest when it's here.
class ItemPlace : public MediaPlace {
    Q_OBJECT
public:
    using MediaPlace::MediaPlace;
    void showItem(const core::jelly::Item& i);
    const core::jelly::Item& item() const { return m_item; }
    void look() override;
    void itemChanged(const core::jelly::Item& i) override;
    void renewed(const QString& id) override;
    void refill() override;                                       // the devices are other ones
    jellyparts::About* about() const { return m_about; }
    jellyparts::Checks* checks() const { return m_checks; }
    jellyparts::PlayOn* playOn() const { return m_playOn; }

protected:
    virtual void shown() = 0;                                     // m_item has new values
    virtual void related() {}                                     // m_item is another one, or it's looked at again: its rows
    void addAbout(const QRect& usual);
    void addChecks(const QRect& usual, const QString& name);
    void addPlayOn(const QRect& usual, bool atStart = true);
    void addLike(const QRect& usual, bool atStart);
    void addCast(const QRect& usual);
    void askLike();
    core::jelly::Item m_item;
    bool m_whole = false;                                         // everything about it is known
    jellyparts::About* m_about = nullptr;
    jellyparts::Checks* m_checks = nullptr;
    jellyparts::PlayOn* m_playOn = nullptr;
    Posters *m_like = nullptr, *m_cast = nullptr;
};

class TitlePlace : public ItemPlace {                             // a movie, a video
    Q_OBJECT
public:
    TitlePlace(JellyfinClient& c, Settings& s, JellyActions& a);

protected:
    void shown() override;
    void related() override;
};

class EpisodePlace : public ItemPlace {
    Q_OBJECT
public:
    EpisodePlace(JellyfinClient& c, Settings& s, JellyActions& a);

protected:
    void shown() override;
    void related() override;

private:
    Posters* m_others = nullptr;                                  // the season's episodes
};

class ShowPlace : public ItemPlace {
    Q_OBJECT
public:
    ShowPlace(JellyfinClient& c, Settings& s, JellyActions& a);
    void chooseSeason(const QString& id);
    QString season() const { return m_season; }
    Posters* seasons() const { return m_seasons; }
    Posters* episodes() const { return m_episodes; }
    void itemChanged(const core::jelly::Item& i) override;

protected:
    void shown() override;
    void related() override;

private:
    void askEpisodes();
    Posters *m_next = nullptr, *m_seasons = nullptr, *m_episodes = nullptr;
    QString m_season, m_wanted;                                   // whose episodes are shown; which one was asked for
};

class SetPlace : public ItemPlace {                               // an album, a collection, a playlist, an artist, a person
    Q_OBJECT
public:
    SetPlace(JellyfinClient& c, Settings& s, JellyActions& a, bool person = false);   // (a person's cards are arranged on their own)
    jellyparts::List* songs() const { return m_songs; }
    Posters* posters() const { return m_posters; }

protected:
    void shown() override;
    void related() override;

private:
    QStackedWidget* m_stack = nullptr;
    jellyparts::List* m_songs = nullptr;
    Posters* m_posters = nullptr;
    QList<core::jelly::Item> m_tracks;
};
