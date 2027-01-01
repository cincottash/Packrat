// Watch Statistics, an entry of the Jellyfin page for administrators: who watches now, the hours of each week, who watched
// what, what is watched most and what nobody ever started. All of it is read from Jellyfin, whose activity log knows every
// start and stop (core/WatchStats.h). Nothing on the server is changed, but for the one setting how long it keeps its
// activity, and that only after a question. Nothing is kept on this PC.
#pragma once

#include "JellyfinPlaces.h"
#include "core/WatchStats.h"

#include <QByteArray>
#include <QColor>
#include <QDate>
#include <QList>
#include <QPair>
#include <QPointer>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QWidget>

#include <functional>
#include <memory>

class ElideLabel;
class ListTable;
class QComboBox;
class QFrame;
class QLabel;
class QMenu;
class QPalette;
class QPushButton;
class QStandardItemModel;
class QToolButton;
namespace pagetable {
class EmptyText;
}

namespace watchparts {

// A user's color on a card of this color: eight that are told apart, also by those who see red and green alike, made
// lighter or darker until they stand out from the card. The ninth, for the others, is a gray.
QColor color(int lane, const QColor& card);
QColor color(int lane, const QPalette& pal);

// Users with their colors ("■ Sam 30.5 h"), or a line of words. One line shows all of them or none: fits() says which.
class Names : public QWidget {
    Q_OBJECT
public:
    struct Name {
        int lane = -1;                                            // -1: words alone
        QString text, value = {};
        bool operator==(const Name&) const = default;
    };
    explicit Names(bool wraps, QWidget* parent = nullptr);        // wraps: as many lines as it takes
    void set(const QList<Name>& names);
    QString shownText() const;                                    // "Sam 30.5 h, Kim 19.5 h"
    bool fitsHere() const;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    bool hasHeightForWidth() const override { return m_wraps; }
    int heightForWidth(int width) const override;

signals:
    void fits(bool on);

protected:
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;

private:
    QList<QRect> places(int width) const;
    int wide(const Name& n) const;
    void check();
    QList<Name> m_names;
    bool m_wraps;
    int m_fits = -1;
};

// The hours of each day, week or month as bars, one part for each user, and what the weeks add up to.
class HoursChart : public QWidget {
    Q_OBJECT
public:
    explicit HoursChart(QWidget* parent = nullptr);
    // none: said over the empty chart
    void set(const core::watch::Chart& c, const core::watch::Lanes& l, core::watch::Range r, const QDate& today, const QString& none);
    const core::watch::Chart& chart() const { return m_chart; }
    QString tipOf(int bar) const;                                 // "<b>Tuesday, December 29</b>..."
    QRect slotOf(int bar) const;                                  // where the pointer means it
    QSize sizeHint() const override { return {300, 160}; }
    QSize minimumSizeHint() const override { return {160, 60}; }

protected:
    void paintEvent(QPaintEvent* e) override;
    void leaveEvent(QEvent* e) override;
    bool event(QEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;

private:
    struct Shape {
        QRectF plot;
        double slot = 0;
        int under = 0;                                            // the height of the words under it; 0: no room
    };
    Shape shape() const;
    QStringList ticks() const;
    core::watch::Chart m_chart;
    core::watch::Lanes m_lanes;
    core::watch::Range m_range = core::watch::Weeks4;
    core::watch::Scale m_scale;
    QDate m_today;
    QString m_none;
    int m_hover = -1;
};

// What is watched most: films at the left, shows at the right, each with a bar of the users' colors.
class TopBars : public QWidget {
    Q_OBJECT
public:
    explicit TopBars(QWidget* parent = nullptr);
    void set(const core::watch::Most& m, const core::watch::Lanes& l, const QString& none);
    int shownRows() const;                                        // of each: as many as there is room for
    QRect rowRect(bool shows, int row) const;
    QString tipOf(bool shows, int row) const;
    QSize sizeHint() const override { return {300, 200}; }
    QSize minimumSizeHint() const override { return {200, 70}; }
    std::function<QMenu*(const QString& id, bool show)> menuFor;

signals:
    void opened(const QString& id, bool show);

protected:
    void paintEvent(QPaintEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    bool event(QEvent* e) override;

private:
    const QList<core::watch::Top>& list(bool shows) const { return shows ? m_most.shows : m_most.films; }
    QPair<bool, int> at(const QPoint& p) const;                   // the row under it; -1: none
    int headHeight() const;
    int rowHeight() const;
    core::watch::Most m_most;
    core::watch::Lanes m_lanes;
    QString m_none;
    QPair<bool, int> m_hover{false, -1};
};

}  // namespace watchparts

// Reads everything from Jellyfin, a page of each list after the other; what comes is taken apart in another thread.
class StatsReader : public QObject {
    Q_OBJECT
public:
    explicit StatsReader(JellyfinClient& c, QObject* parent = nullptr);
    void read();                                                  // from the start
    void stop();                                                  // what was read before stays
    bool isReading() const { return m_reading; }
    QString doing() const { return m_doing; }                     // "the activity, 3,000 of 12,400 entries"
    QString problem() const { return m_problem; }                 // why the last reading came to nothing
    std::shared_ptr<const core::watch::All> all() const { return m_all; }   // null: nothing was read yet

signals:
    void changed();                                               // further, or stopped
    void done();                                                  // all() is new

private:
    void ask(const QString& path, const JellyfinClient::Query& query, std::function<void(const QByteArray&)> then, bool needed = true);
    template <class T>
    void away(std::function<T()> work, std::function<void(T)> then);
    void say(const QString& doing);
    void fail(const QString& why);
    void devices();
    void people();
    void log(int from);
    void person(int which, bool played, int from);
    void films(int from);
    void missing(const QStringList& ids, int from);
    void pair();
    void sizes(const QStringList& ids, int from);
    void take(const core::watch::ItemPage& p, const QString& user);

    JellyfinClient& m_c;
    int m_round = 0;                                              // a new reading: answers to the last one are thrown away
    bool m_reading = false;
    QString m_doing, m_problem;
    std::shared_ptr<const core::watch::All> m_all;
    std::shared_ptr<core::watch::All> m_new;
    QList<core::watch::Entry> m_log;
    QList<core::watch::Playing> m_now;
    QStringList m_devices;
};

class StatsPlace : public JellyPlace {
    Q_OBJECT
public:
    StatsPlace(JellyfinClient& c, Settings& s, JellyActions& a);
    ~StatsPlace() override;
    void look() override;
    void refill() override;
    QFrame* foot() const override { return m_foot; }
    StatsReader& reader() { return m_reader; }

    enum Table { WhatTable, HoursTable, MostTable, NeverTable };
    bool save(Table t, const QString& file);                      // as a table for a spreadsheet; false: it said why not
    static QChar separator();                                     // what stands between two values in a list on this PC
    std::function<QString(const QString& suggested)> askFile;     // where to; tests set their own
    AskDialog* keepLonger();                                      // Keep a Year…

private:
    // Beside a card's title: words or colors, and a drop-down (one of the kept choices).
    QWidget* beside(watchparts::Names** names, QComboBox** box, const QString& name, const QList<QPair<QString, QString>>& choices, int which);
    void makeHours(QVBoxLayout* l);
    void makeWhat(QVBoxLayout* l);
    void makeMost(QVBoxLayout* l);
    void makeNever(QVBoxLayout* l);
    QString kept(int which, const QString& usual) const;          // what the drop-downs were set to last
    void keep(int which, const QString& value);
    core::watch::Range range(int which) const;
    QString none(const QString& words) const;                     // what an empty card says: still reading, or these words
    void fillAll();
    void fillHours();
    void fillWhat();
    void fillMost();
    void fillNever();
    void showKept();
    void showPlugin();
    void showFoot();
    int keptDays() const;                                         // of the activity; 0: for ever, -1: not known
    QString readOnly() const;                                     // why nothing can be changed there
    QMenu* menuFor(const core::jelly::Item& i);
    core::jelly::Item itemOf(const QString& id) const;
    void openList(ListTable* t, std::function<QString(const QModelIndex&)> idOf);
    void saveMenu();

    StatsReader m_reader;
    QFrame* m_foot;
    ElideLabel* m_said;
    QPushButton *m_save, *m_again;
    jellyparts::Watching* m_watching = nullptr;
    // (null while their card was never shown)
    watchparts::Names *m_hoursText = nullptr, *m_hoursNames = nullptr, *m_mostNames = nullptr, *m_mostUnder = nullptr, *m_neverText = nullptr;
    QComboBox *m_hoursRange = nullptr, *m_who = nullptr, *m_mostRange = nullptr, *m_neverAge = nullptr;
    watchparts::HoursChart* m_chart = nullptr;
    QLabel *m_keeps = nullptr, *m_plugin = nullptr;
    QToolButton* m_keepYear = nullptr;
    ListTable *m_what = nullptr, *m_never = nullptr;
    QStandardItemModel *m_whatRows = nullptr, *m_neverRows = nullptr;
    pagetable::EmptyText *m_noWhat = nullptr, *m_noNever = nullptr;
    watchparts::TopBars* m_most = nullptr;
    core::watch::Lanes m_lanes;
    QDate m_day;                                                  // the day that is called today on the cards
    QTimer m_clock;
};
