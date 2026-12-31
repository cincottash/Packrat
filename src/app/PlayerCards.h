// The cards around a film: the film itself with its title and buttons, its sound and subtitles, its chapters and what comes
// next. The same ones on Jellyfin's page and on that of a file (FilmPage).
#pragma once

#include "Dashboard.h"
#include "Page.h"
#include "Player.h"

#include <QListWidget>
#include <QPointer>

class QComboBox;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QToolButton;
class WrapRow;

// The place in a card where the film is, while the card can be seen.
class PlayerSlot : public QWidget {
    Q_OBJECT
public:
    PlayerSlot(Player& p, const QString& page, QWidget* parent = nullptr);
    ~PlayerSlot() override;
    QString page() const { return m_page; }                   // whose films: "jellyfin"; empty: files

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void showEvent(QShowEvent*) override;
    void hideEvent(QHideEvent*) override;

private:
    QPointer<Player> m_p;                                     // (the window's player goes before its pages)
    QString m_page;
};

// The chapters, or what comes next: a time or nothing, a name, a length. One can be the one that plays now.
class FilmList : public QListWidget {
    Q_OBJECT
public:
    struct Line {
        QString key, before, name, after;
        bool operator==(const Line&) const = default;
    };
    explicit FilmList(QWidget* parent = nullptr);
    void setLines(const QList<Line>& l);
    const QList<Line>& lines() const { return m_lines; }
    void setNow(int row);                                     // -1: none
    int now() const { return m_now; }

signals:
    void chosen(const QString& key);
    void clickedOn();                                         // ... with the pointer

protected:
    void leaveEvent(QEvent* e) override;

private:
    QList<Line> m_lines;
    int m_now = -1;
};

class PlayerCards : public QObject {
    Q_OBJECT
public:
    PlayerCards(Dashboard* board, Player& p, const QString& page);   // adds them; the board is started by its owner
    void refresh();
    PlayerSlot* slot() const { return m_slot; }
    QComboBox* box(const QString& id) const { return m_boxes.value(id); }   // subtitles, sound, quality, speed
    FilmList* chapters() const { return m_chapters; }
    FilmList* next() const { return m_next; }
    QPushButton* button(const QString& id) const { return m_buttons.value(id); }
    QLabel* title() const { return m_title; }
    bool mine() const;                                        // the film that plays belongs here

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void giveKeys();                                          // Space and the arrows are the film's again
    void showFilm();
    void showBoxes();
    void showLists();
    Dashboard* m_board;
    Player& m_p;
    QString m_page;
    PlayerSlot* m_slot = nullptr;
    QLabel *m_title = nullptr, *m_about = nullptr;
    WrapRow* m_row = nullptr;
    QHash<QString, QPushButton*> m_buttons;
    QHash<QString, QComboBox*> m_boxes;
    FilmList *m_chapters = nullptr, *m_next = nullptr;
    bool m_pointed = false;                                   // chosen from a drop-down list with the pointer
};

// The page of a film from Files or Staging: in place of that page, with the way back to it.
class FilmPage : public Page {
    Q_OBJECT
public:
    FilmPage(Settings& s, Player& p, QWidget* parent = nullptr);
    QString key() const override { return QStringLiteral("film"); }
    QString title() const override { return m_from; }
    QString statusText() const override { return m_status; }
    QString statusTone() const override { return m_tone; }
    bool hasCards() const override { return true; }
    bool activityShown() const override { return false; }
    void setCardsLocked(bool locked) override;
    void resetView() override;
    void applyLook() override { showHead(); }
    void log(const QString&, bool = false) override {}
    void takeKeyboard() override;
    // The page it lies over: its name stays at the top, and what it says about its server.
    void setFrom(const Page* page);
    Dashboard* board() const { return m_board; }
    PlayerCards* cards() const { return m_cards; }
    QToolButton* backButton() const { return m_back; }

signals:
    void backWanted();
    void settingsChanged();

private:
    void showHead();
    Player& m_p;
    Dashboard* m_board;
    PlayerCards* m_cards;
    QToolButton *m_back, *m_place;
    QLabel* m_name;
    QString m_from, m_status, m_tone;
};
