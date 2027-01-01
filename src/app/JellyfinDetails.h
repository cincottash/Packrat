// Pictures and Details: another poster, backdrop or logo for a title in Jellyfin, its title, year, overview and tags, and
// the collections it is in. A place of the Jellyfin page, reached from a title's page and from its menu.
//
// Nothing is sent before Save. Then the title is read fresh, what was changed here is put into it, and the rest goes back as
// it came; if somebody else changed it meanwhile, that is shown and nothing is written. The picture that was there is kept in
// memory, so Undo brings it back. The media files are never touched, and nothing of Jellyfin's is deleted but pictures: one that
// this page has put there itself a moment ago, and those that somebody has marked with Take This One Away.
#pragma once

#include "JellyfinPlaces.h"
#include "core/JellyDetails.h"

#include <QCache>
#include <QCheckBox>
#include <QFrame>
#include <QLabel>
#include <QListView>
#include <QPixmap>
#include <QSet>
#include <QTabBar>
#include <QTimer>

class QComboBox;
class QGridLayout;
class QLineEdit;
class QNetworkAccessManager;
class QNetworkReply;
class QPlainTextEdit;
class QPushButton;
class QStringListModel;
class QToolButton;
class WrapRow;

namespace jellyparts {

// The small pictures of what Jellyfin found: from the addresses that Jellyfin gave, only while they are looked at. Nothing
// about the user or the title is sent with it, no sign-in and no cookies.
class FarPictures : public QObject {
    Q_OBJECT
public:
    explicit FarPictures(QObject* parent = nullptr);
    QPixmap get(const QString& address);                          // at once if it is here, else ready() when it is
    bool isGone(const QString& address) const { return m_gone.contains(address); }
    void stop();                                                  // what is under way ends
    int asked() const { return m_count; }                         // tests

signals:
    void ready();

private:
    void next();
    QNetworkAccessManager* m_net;
    QCache<QString, QPixmap> m_all{64 * 1024};                    // cost: KB
    QStringList m_queue;                                          // the latest first
    QHash<QString, QPointer<QNetworkReply>> m_coming;
    QSet<QString> m_gone;
    int m_count = 0, m_round = 0;
};

// The pictures to choose from, as many side by side as fit.
class PictureTiles : public QListView {
    Q_OBJECT
public:
    struct Tile {
        QString id;                                               // "now", "there/1", "own/2", "found/<address>"
        QString first, second, tip;                               // the lines under it
        core::jelly::Picture picture = {};                        // one that Jellyfin has
        QString address = {};                                     // one that was found: its small picture
        QPixmap own = {};                                         // one from this computer
        bool now = false;                                         // the one in use
        bool away = false;                                        // it goes away with Save
        bool odd = false;                                         // too small, or of the wrong shape: the second line says so
        QString note = {};                                        // in words where the picture would be, if it can't be shown
        QSize size = {};                                          // of the one that Jellyfin has: a logo is asked for in its own shape
    };
    PictureTiles(JellyfinClient& c, FarPictures& far, QWidget* parent = nullptr);
    void setTiles(const QList<Tile>& all, core::jelly::details::Shape shape);
    const QList<Tile>& tiles() const { return m_tiles; }
    void setChosen(const QString& id);                            // marked, with a tick; empty: none
    QString chosen() const { return m_chosen; }
    void setEmpty(const QString& text);
    void setMay(bool on);                                         // may another one be chosen
    QRect pictureOf(const QRect& cell) const;
    void setDropping(const QString& text);                        // a file is held over them: what becomes of it; empty: not any more
    QString dropping() const { return m_dropping; }

signals:
    void picked(const QString& id);
    void awayWanted(const QString& id);                           // one that Jellyfin has: take it away, or keep it after all

protected:
    void resizeEvent(QResizeEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    bool viewportEvent(QEvent* e) override;
    void paintEvent(QPaintEvent* e) override;

private:
    friend class TileLook;
    void fit();
    void pick(int row);
    JellyfinClient& m_c;
    FarPictures& m_far;
    QStringListModel* m_model;
    QList<Tile> m_tiles;
    QString m_chosen, m_dropping;
    core::jelly::details::Shape m_shape = core::jelly::details::Tall;
    QLabel* m_empty;
    int m_hover = -1;
    bool m_keys = false, m_may = true;
};

// Tabs with a dot at those where something was changed. It stands in the tab's margin: nothing moves when it comes.
class DotTabs : public QTabBar {
public:
    using QTabBar::QTabBar;
    void setDots(const QSet<int>& on);
    bool hasDot(int tab) const { return m_on.contains(tab); }

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    QSet<int> m_on;
};

// A name with a dot after it (or before it) when something was changed. The dot has its room from the start.
class DotLabel : public QLabel {
public:
    explicit DotLabel(const QString& text, bool before = false, QWidget* parent = nullptr);
    void setOn(bool on);
    bool isOn() const { return m_on; }

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    bool m_on = false, m_before;
};

// Tags as chips, each with a cross, and a field for another one behind them.
class TagsEdit : public QFrame {
    Q_OBJECT
public:
    explicit TagsEdit(QWidget* parent = nullptr);
    void setTags(const QStringList& l);
    QStringList tags() const { return m_tags; }
    QLineEdit* field() const { return m_field; }
    QToolButton* cross(const QString& tag) const;                 // tests

signals:
    void changed();

protected:
    bool eventFilter(QObject* o, QEvent* e) override;
    void changeEvent(QEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;

private:
    void show(const QStringList& l);
    void add();
    void remove(const QString& tag);
    QStringList m_tags;
    WrapRow* m_row;
    QLineEdit* m_field;
    QList<QFrame*> m_chips;
};

}  // namespace jellyparts

class DetailsPlace : public JellyPlace {
    Q_OBJECT
public:
    DetailsPlace(JellyfinClient& c, Settings& s, JellyActions& a);
    ~DetailsPlace() override;

    void showItem(const core::jelly::Item& i);
    const core::jelly::Item& item() const { return m_item; }
    void look() override;
    void refill() override;
    bool isBusy() const override { return m_saving || hasChanges(); }
    QFrame* foot() const override { return m_foot; }
    bool hasChanges() const { return !changedWords().isEmpty() || !awayWords().isEmpty(); }
    bool isSaving() const { return m_saving; }
    QString changes() const;                                      // "Poster and sorting title are changed."
    void drop();                                                  // what was changed here is forgotten

    void save();
    void undo();                                                  // what was changed here; else what was saved last
    void addOwn(const QString& path);                             // a picture of this computer among the tiles, and chosen
    void takeAway(const QString& id);                             // a tile that Jellyfin has: it goes with Save; again: it stays
    std::function<QString()> askPicture;                          // which file; tests set their own
    std::function<QString()> askName;                             // of a new collection

    // tests, and the robot
    QPushButton* saveButton() const { return m_save; }
    QPushButton* undoButton() const { return m_undoButton; }
    jellyparts::DotTabs* tabs() const { return m_tabs; }
    QToolButton* matchLink() const { return m_match; }
    bool hasDot(core::jelly::details::Fact f) const { return m_labels.value(f) && m_labels.value(f)->isOn(); }
    QComboBox* languageBox() const { return m_language; }
    QComboBox* orderBox() const { return m_order; }
    QComboBox* yearBox() const { return m_year; }
    jellyparts::PictureTiles* tiles() const { return m_tiles; }
    jellyparts::TagsEdit* tagsEdit() const { return m_tags; }
    QLineEdit* field(core::jelly::details::Fact f) const;
    QPlainTextEdit* overview() const { return m_overview; }
    QCheckBox* keepBox() const { return m_keep; }
    QCheckBox* collectionBox(const QString& name) const;
    QString footText() const { return m_said->text(); }
    QString sourceText() const { return m_from ? m_from->text() : QString(); }
    QString noteText() const { return m_note ? m_note->text() : QString(); }
    QString headText(const QString& card) const;
    jellyparts::FarPictures& far() { return m_far; }
    bool isReady() const { return m_known && (m_setsKnown || !core::jelly::details::takesCollections(m_item.type)) && !m_saving && m_setsWaiting == 0; }

protected:
    void hideEvent(QHideEvent* e) override;
    void changeEvent(QEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;             // a picture file from Windows, onto the card with the pictures
    void dragMoveEvent(QDragMoveEvent* e) override;
    void dragLeaveEvent(QDragLeaveEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    using Json = QJsonObject;
    struct Own {
        QString id, name;
        QByteArray bytes;
        core::jelly::details::Kind kind;
        QPixmap small;
    };
    struct Side {                                                 // Poster, Backdrop, Logo
        QList<core::jelly::details::Found> found;
        QStringList providers;                                    // those that Jellyfin asks for it
        QString problem;
        bool asking = false, known = false, slow = false;
        QList<Own> own;
        QString chosen;                                           // a tile's id; empty: the one in use stays
        QStringList away;                                         // the tags of those that go with Save
        QString language;
    };
    struct Set {                                                  // a collection
        QString id, name;                                         // id is empty: made when Save is pressed
        int count = 0;
        QStringList types;                                        // of what is in it
        bool in = false, now = false, known = false;              // in Jellyfin; as ticked here
    };
    struct Gone {                                                 // one that was taken away: where it was, and all of it
        int index = 0;
        QString tag;
        QByteArray bytes, type;
    };
    struct Put {                                                  // a picture that was put there or taken away, for Undo
        QString kind;
        enum How { Replaced, Added, Swapped, Removed } how = Replaced;
        QByteArray bytes, type;                                   // Replaced: the one that was there; empty: there was none
        int index = 0;                                            // Added, Swapped: where it is in the row of backdrops
        QStringList before, after;                                // the tags
        QList<Gone> gone = {};                                    // Removed: the first one first
    };
    struct Saved {
        QString id;
        int facts = 0;
        core::jelly::details::Facts before, after;
        core::jelly::details::Locks locksBefore, locksAfter;
        QList<Put> pictures;
        QList<QPair<QString, QString>> in, out, made;             // collections: id, name
        bool any() const { return facts || !pictures.isEmpty() || !in.isEmpty() || !out.isEmpty() || !made.isEmpty(); }
    };
    using Done = JellyfinClient::Done;
    struct Job {
        QString word;                                             // "poster"
        std::function<void(Done)> run;
    };

    void makePictures(QVBoxLayout* l);
    void makeDetails(QVBoxLayout* l);
    void makeSets(QVBoxLayout* l);
    QWidget* beside(const QString& card);

    QString whyNot() const;                                       // why nothing can be changed
    QString whyNoPicture() const;                                 // ... or no picture can be added right now
    QStringList changedWords() const;                             // without:
    QStringList awayWords() const;                                // "poster", "2 of 6 backdrops"
    int changedFacts() const;
    core::jelly::details::Facts typed() const { return core::jelly::details::tidy(m_facts); }
    Side& side() { return m_sides[m_kind]; }

    void askItem();
    void askSizes();
    void takeItem(const Json& o, int mine);                       // as it is in Jellyfin now; mine: the facts that stay as they were changed here
    void askFound(const QString& kind);
    void askSets();
    void nextSets();
    void showFacts();                                             // m_facts in the fields
    void showTabs();
    void showTiles();
    void showFrom();
    void showSets();
    void showIcons();
    void showChanges();                                           // dots, sentences, buttons
    void yearPicked();
    void fillYears(int year);
    void ownPicture();
    void newSet();

    void begin(const QString& doing);
    void run(QList<Job> jobs, std::function<void()> end);
    void send(const Json& fresh, const QStringList& kinds);
    void bringBack(const Json& fresh);
    void conflict(const Json& now, const core::jelly::details::Differs& d);
    void finish(bool undoing);
    Job factsJob(const Json& fresh, int which, const core::jelly::details::Facts& to, const core::jelly::details::Locks& locks, const QString& word);
    Job pictureJob(const QString& kind, const Json& fresh);
    Job awayJob(const QString& kind, const Json& fresh);
    void takeNext(const QString& kind, const QStringList& there, QList<int> at, Done done);
    void putBack(const QString& id, QList<Gone> all, Done done);  // backdrops, each where it was
    void moveUp(const QString& id, int from, int to, Done done);
    QStringList tagsOf(const Json& item, const QString& kind) const;
    bool isOverPictures(const QPoint& at) const;
    void swap(const QString& id, int from, int to, Done done);
    void tellDoing(const QString& text);

    core::jelly::Item m_item;
    Json m_shown;                                                 // as Jellyfin had it when it was shown here
    core::jelly::details::Facts m_facts;                          // as it is in the fields
    bool m_known = false, m_saving = false, m_filling = false;
    QString m_problem;
    QHash<QString, QSize> m_sizes;                                // "Primary/0"
    QHash<QString, QString> m_files;                              // ... where it lies on the server
    QStringList goneFiles() const;                                // of the pictures that go: those that lie beside the media
    QHash<QString, Side> m_sides;
    QString m_kind = QStringLiteral("Primary");
    QList<Set> m_sets, m_coming;                                  // shown; being asked for
    bool m_setsKnown = false;
    QStringList m_setsTodo;                                       // their ids: what is in them is asked for next
    int m_setsWaiting = 0, m_setsRound = 0, m_ownCount = 0;
    Saved m_saved, m_new;                                         // the last Save, for Undo; the one that is under way
    QPointer<QWidget> m_focus;                                    // where the keys were before Save
    QStringList m_good, m_bad;                                    // of the jobs of a Save
    QString m_factWords;                                          // of them: the job of the facts
    QString m_doing, m_after;                                     // said at the bottom

    jellyparts::FarPictures m_far;
    QFrame* m_foot;
    QLabel* m_said;
    QPushButton *m_undoButton, *m_save;
    jellyparts::DotTabs* m_tabs = nullptr;
    QComboBox *m_language = nullptr, *m_order = nullptr, *m_year = nullptr;
    jellyparts::PictureTiles* m_tiles = nullptr;
    QLabel *m_from = nullptr, *m_note = nullptr, *m_wrong = nullptr, *m_noSets = nullptr;
    QToolButton *m_again = nullptr, *m_match = nullptr;
    QPushButton *m_own = nullptr, *m_newSet = nullptr;
    QHash<int, QLineEdit*> m_fields;                              // Title, Original, Sorting
    QHash<int, jellyparts::DotLabel*> m_labels;
    QPlainTextEdit* m_overview = nullptr;
    jellyparts::TagsEdit* m_tags = nullptr;
    QCheckBox* m_keep = nullptr;
    QVBoxLayout* m_rows = nullptr;
    struct Row {
        QWidget* line;
        QCheckBox* box;
        jellyparts::DotLabel* dot;
        QLabel* count;
    };
    QList<Row> m_setRows;
    QHash<QString, QPointer<jellyparts::DotLabel>> m_heads;       // beside the cards' titles
};
