// Media Inspection: Find Subtitles…. What Jellyfin's own search finds for a film, the best match on top, with how well each fits
// this very file; Play With These shows the film with them right here. Nothing is saved before its button is pressed.
#pragma once

#include "FilmSource.h"
#include "LibraryChecker.h"
#include "RemoteFilm.h"
#include "Settings.h"
#include "TailscaleDialogs.h"
#include "core/LibraryCheck.h"
#include "core/SubtitleHits.h"

#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QPointer>
#include <QString>
#include <QTemporaryDir>

class ListTable;
class Player;
class PlayerSlot;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QStandardItemModel;
namespace pagetable {
class EmptyText;
}

namespace librarycheck {

// The film on the server with subtitles from a file here. Jellyfin isn't told: it is only to look whether they fit.
class TrialFilm : public FileFilm {
public:
    TrialFilm(const RemoteFilm::Login& login, const QString& path, const QString& subtitles, const QString& name);
    void opened(VideoEngine& e) override;
    void show(VideoEngine* e, const QString& subtitles, const QString& name);   // other ones, at the same place

private:
    QString m_subtitles, m_name;
};

class SubtitlesDialog : public AskDialog {
    Q_OBJECT
public:
    SubtitlesDialog(LibraryChecker& c, Settings& s, const QList<core::check::Finding>& l, QWidget* parent);
    ~SubtitlesDialog() override;
    void setPlayer(Player* p, const RemoteFilm::Login& login);        // without: why films don't play here
    // Pictures: with these answers instead of Jellyfin's.
    void showSample(const QList<QJsonArray>& hits, double rate);

    QList<LibraryChecker::Subtitles> chosen() const;                  // what the button gets
    QComboBox* languageBox() const { return m_language; }
    QLineEdit* words() const { return m_words; }
    QPushButton* searchButton() const { return m_search; }
    QPushButton* playButton() const { return m_play; }
    ListTable* films() const { return m_films; }
    ListTable* hits() const { return m_hits; }
    QString note() const;                                             // "Saved in the film's folder as …"
    QString emptyText() const;                                        // in place of the hits
    bool isSearching() const { return m_asking >= 0; }
    void choose(int film, int hit);                                   // hit: in the order shown without words; -1: none
    void accept() override;
    void done(int result) override;

signals:
    void pluginsWanted();                                             // the Jellyfin page's place for them

private:
    struct One {
        core::check::Finding of;
        QString path, item, name;                                     // its file on the server; Jellyfin's id of it; "Detour (1945)"
        core::subtitles::Film film;
        bool known = false, asked = false;                            // its item was read; it was searched for
        QList<core::subtitles::Hit> hits;
        int chosen = -1;
        QString problem;
    };
    void askWhoSearches();
    void needPlugin();
    void searchAll();
    void askNext();
    void askItem(int i);
    void askHits(int i);
    void took(int i, const QJsonArray& a);
    void stopped(const QString& problem);                             // for all of them: signed out, no answer
    int now() const { return m_now; }                                 // whose hits are shown
    void pick(One& o);                                                // the one that fits for sure, among those that are shown
    void showFilms();
    void showHits();
    void showState();
    void play();
    void playThese(const One& o, const core::subtitles::Hit& h, const QByteArray& text);
    QString language() const;

    LibraryChecker& m_c;
    Settings& m_s;
    QList<One> m_all;
    int m_asking = -1, m_round = 0, m_now = 0, m_files = 0;
    bool m_filling = false, m_fetching = false, m_sample = false, m_noPlugin = false, m_askedWho = false;
    QString m_problem, m_playProblem;
    QHash<QString, QByteArray> m_texts;                               // fetched already, by the subtitles' id
    QPointer<Player> m_player;
    RemoteFilm::Login m_login;
    QPointer<TrialFilm> m_trial;
    QTemporaryDir m_here;

    QWidget* m_main;
    QComboBox* m_language;
    QLineEdit* m_words;
    QPushButton *m_search, *m_play;
    PlayerSlot* m_slot = nullptr;
    ListTable *m_films = nullptr, *m_hits;
    QStandardItemModel *m_filmRows = nullptr, *m_hitRows = nullptr;
    pagetable::EmptyText* m_empty;
    QLabel *m_whose, *m_note;
};

}  // namespace librarycheck
