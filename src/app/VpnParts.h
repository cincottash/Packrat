// What the VPN page is made of: the large round button with its arcs, the map of the world with a dot for each group of
// locations, flags, switches, the week's bars and the small cards. Painted in the palette's colors, so a theme (and its
// preview in the menu) is followed.
#pragma once

#include "core/Vpn.h"

#include <QAbstractButton>
#include <QLabel>
#include <QListView>
#include <QPixmap>
#include <QWidget>

class QVariantAnimation;

namespace vpnparts {

// A country's flag, at most `height` high and half as wide again, whole; null for a code there is none of.
QPixmap flag(const QString& code, int height, qreal dpr);

// Something that is on or off.
class Switch : public QAbstractButton {
    Q_OBJECT
public:
    explicit Switch(QWidget* parent = nullptr);
    QSize sizeHint() const override { return {36, 20}; }

protected:
    void paintEvent(QPaintEvent* e) override;
};

// A line with a switch: what it does, and a muted line under it.
class SwitchLine : public QWidget {
    Q_OBJECT
public:
    SwitchLine(const QString& title, const QString& note, QWidget* parent = nullptr);
    void setOn(bool on, bool known = true);         // not known: greyed out
    bool isOn() const { return m_switch->isChecked(); }
    void dropTitle();                               // the card it is in has the same one: the note alone says what it does
    void setWhyNot(const QString& why);             // can't be changed now (said in place of the note); empty: it can
    QString note() const { return m_note->text(); }
    Switch* button() const { return m_switch; }

signals:
    void switched(bool on);                         // by the user

private:
    QLabel *m_title, *m_note;
    QString m_usual;
    Switch* m_switch;
};

// The icon and name at the left of the frame: VPN, Locations ...
class RailButton : public QAbstractButton {
    Q_OBJECT
public:
    RailButton(const QString& icon, const QString& text, QWidget* parent = nullptr);
    QSize sizeHint() const override { return {84, 56}; }

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    QString m_icon;
};

// The large round button.
class PowerButton : public QAbstractButton {
    Q_OBJECT
public:
    explicit PowerButton(QWidget* parent = nullptr);
    void setLook(const QColor& color, bool busy);   // busy: a line runs around it
    bool isBusy() const { return m_busy; }
    void setDiameter(int d);
    QSize sizeHint() const override { return {m_diameter, m_diameter}; }

protected:
    void paintEvent(QPaintEvent* e) override;
    bool hitButton(const QPoint& at) const override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    QColor m_color;
    bool m_busy = false;
    int m_diameter = 92;
    QVariantAnimation* m_run;
};

// The top of the page: arcs, the button, and in words how it is. The line under the words has its place also while it is
// empty: nothing below moves when a connection is made or ended.
class Hero : public QWidget {
    Q_OBJECT
public:
    explicit Hero(QWidget* parent = nullptr);
    struct Says {
        core::vpn::Phase phase = core::vpn::Phase::Off;
        QString text, hint = {};                    // "Protected", "USA - Washington DC"
        QString action = {};                        // a button under them: "Sign In…"
        bool open = false;                          // the internet is reached without the VPN: the words warn
        bool bad = false;                           // the hint is what went wrong
        bool operator==(const Says&) const = default;
    };
    void set(const Says& s);
    void setCompact(bool on);                       // in a low window
    PowerButton* button() const { return m_power; }
    QString text() const;
    QString hint() const;
    QAbstractButton* action() const { return m_action; }

signals:
    void pressed();
    void actionWanted();

protected:
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void changeEvent(QEvent* e) override;

private:
    QColor color() const;
    void apply(const Says& s);
    void place();
    Says m_says;
    bool m_compact = false;
    PowerButton* m_power;
    QLabel *m_text, *m_hint;
    QAbstractButton* m_action;
};

// A small card's content: a muted line and what it's about under it, with a flag before them and an arrow after them.
// The mouse is left to the card (it can be dragged from here); the keyboard isn't.
class PlaceCard : public QWidget {
    Q_OBJECT
public:
    explicit PlaceCard(const QString& label, QWidget* parent = nullptr);
    void set(const QString& value, const QString& flag = {});
    void setLabel(const QString& label);
    void setAccent(bool on) { m_accent = on; }      // the value in the accent color: a click goes there
    void setArrow(bool on) { m_arrow = on; }
    void setClickable(bool on);
    QString value() const { return m_value; }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void activated();                               // Enter or Space

protected:
    void paintEvent(QPaintEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void enterEvent(QEnterEvent* e) override;
    void leaveEvent(QEvent* e) override;

private:
    QString m_label, m_value, m_flag;
    bool m_accent = false, m_arrow = false, m_clickable = false;
};

// How long it was on: this week's sum, and a bar for each day.
class WeekCard : public QWidget {
    Q_OBJECT
public:
    explicit WeekCard(QWidget* parent = nullptr);
    void setDays(const QList<qint64>& seconds, const QStringList& names, int today);   // the week's seven days
    QString sum() const;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return {160, 56}; }
    QString tip(int day) const;                     // "Wednesday: 2 h 14 min"

protected:
    void paintEvent(QPaintEvent* e) override;
    bool event(QEvent* e) override;

private:
    QFont letters() const;                          // of the days, under the bars
    int below() const;                              // their height; 0: no room for them
    QRectF bar(int day) const;
    QList<qint64> m_days;
    QStringList m_names;
    int m_today = 0;
};

// How much of the free plan's data is left.
class DataCard : public QWidget {
    Q_OBJECT
public:
    explicit DataCard(QWidget* parent = nullptr);
    void set(double left, double most, bool unlimited);   // bytes; below 0: not known
    QString text() const { return m_big; }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return {160, 56}; }

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    QString m_big, m_small;
    double m_share = -1;
    bool m_known = false;
};

// A few measured values beside each other, each with its name under it, all numbers equally large.
class Figures : public QWidget {
    Q_OBJECT
public:
    struct One {
        QString value, name, tone = {};
        bool operator==(const One&) const = default;
    };
    explicit Figures(QWidget* parent = nullptr);
    void set(const QList<One>& all);
    const QList<One>& all() const { return m_all; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;
    QSize sizeHint() const override { return {480, heightForWidth(480)}; }
    QSize minimumSizeHint() const override { return {200, heightForWidth(600)}; }

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    int columns(int width) const;                   // of one line; the rest goes on under it
    QFont big(int width) const;
    QList<One> m_all;
};

// The world, with the locations: one dot for those that are near each other, with their number (or, when there are only
// a few countries, one for each with its letters), and a green one where the VPN is.
class WorldMap : public QWidget {
    Q_OBJECT
public:
    explicit WorldMap(QWidget* parent = nullptr);
    void setPlaces(const QList<core::vpn::Place>& places);
    void setHere(const core::vpn::Place& p);        // not located: no green dot
    struct Dot {
        QPointF at;                                 // in the widget
        QStringList ids;                            // the locations
        QString text, name;                         // "71", "71 locations: USA, Canada"
        QString title;                              // of the locations in the list: "USA", "71 Locations"
        QStringList countries;                      // their codes
    };
    const QList<Dot>& dots() const;                 // for the size it has now
    int hereDot() const;                            // the green one, -1: none
    QSize sizeHint() const override { return {360, 200}; }
    QSize minimumSizeHint() const override { return {120, 60}; }

signals:
    void chosen(const QStringList& ids, const QString& name);

protected:
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;

private:
    double scale() const;
    QPointF at(double lat, double lon) const;
    int dotAt(const QPointF& p) const;
    void group() const;

    QList<core::vpn::Place> m_places;
    core::vpn::Place m_here;
    mutable QList<Dot> m_dots;
    mutable bool m_grouped = false;
    int m_hover = -1, m_pressed = -1;
    QPixmap m_land;                                 // drawn once for its size and color
    QColor m_landColor;
};

// Every location: the countries with their flags, opened to their cities, and a search over all of them. A double-click,
// Enter or the button at a row's end connects; a click chooses.
class PlaceList : public QListView {
    Q_OBJECT
public:
    enum Roles { IdRole = Qt::UserRole + 1, NameRole, NoteRole, FlagRole, KindRole, CountRole, OpenRole, StateRole, PaidRole };
    enum Kind { Country, City, Only, Message };     // Only: a country with one location
    explicit PlaceList(QWidget* parent = nullptr);
    void setPlaces(const QList<core::vpn::Place>& places);
    void setSpecial(const QString& id, const QString& name, const QString& note);   // the first row: Smart Location
    struct State {
        QString chosen, here;                       // the location Connect goes to, and where it is connected
        bool best = false;                          // ... through the first row, the best location
        QString going, goingText;                   // on its way there (or from there): "Connecting…"
        bool operator==(const State&) const = default;
    };
    void setState(const State& s);
    void find(const QString& text);
    void showOnly(const QStringList& ids, const QString& name);  // a dot of the map; empty: all of them again
    QString onlyName() const { return m_onlyName; }
    QStringList shown() const;                      // tests: the rows' names
    void setEmptyText(const QString& text);
    void setFlat(bool on);                          // each location a row of its own, in the order they came
    void setRemovable(bool on) { m_removable = on; }   // Delete, and the right click's menu, take a row out

signals:
    void connectWanted(const QString& id);
    void chooseWanted(const QString& id);           // without connecting
    void disconnectWanted();
    void removeWanted(const QString& id);
    void copied();                                  // a name, to the clipboard
    void refused(const QString& why, bool paid);    // one was asked for that can't be had; paid: only for money

protected:
    void paintEvent(QPaintEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;

private:
    class Model;
    class Delegate;
    static bool canConnect(const QString& state) { return state != QLatin1String("here") && state != QLatin1String("busy") && state != QLatin1String("off"); }
    static QString whyNot(const QModelIndex& i);    // a location that can't be had
    void want(const QModelIndex& i);                // to connect there
    QRect goRect(const QModelIndex& i) const;       // the button at the end of the row
    void toggle(const QModelIndex& i);
    void fill();
    Model* m_model;
    QList<core::vpn::Place> m_places;
    QString m_specialId, m_specialName, m_specialNote, m_text, m_onlyName, m_empty;
    State m_state;
    QStringList m_only, m_open;                     // ids; codes or names of the countries that are open
    QModelIndex m_over;
    bool m_overGo = false, m_pressedGo = false, m_flat = false, m_removable = false;
};

}  // namespace vpnparts
