// What Storage Cleanup is made of: a tile for each kind of thing that can go, the bar of what is chosen, and the exact list that
// is shown before anything is moved or deleted.
#pragma once

#include "TailscaleDialogs.h"
#include "core/MakeRoom.h"

#include <QAbstractButton>
#include <QDate>
#include <QList>
#include <QPair>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QWidget>

class ListTable;
class QStandardItemModel;
struct Settings;

namespace roomparts {

// "Left-Over Files   31.2 GB", what it is and how much of it is chosen, and that as a bar. One of them is the chosen one.
class KindRow : public QAbstractButton {
    Q_OBJECT
public:
    KindRow(const QString& icon, const QString& title);
    // off: nothing in it can be chosen; share: 0 to 1
    void show(const QString& under, const QString& size, const QString& state, double share, bool off);
    QString under() const { return m_under; }
    QString size() const { return m_size; }
    QString state() const { return m_state; }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return {120, sizeHint().height()}; }

protected:
    void paintEvent(QPaintEvent* e) override;
    void enterEvent(QEnterEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    QString m_icon, m_under, m_size, m_state;
    double m_share = 0;
    bool m_off = false;
};

class RoomBar : public QWidget {
public:
    struct Part {
        QString name, whole, tip;                 // whole: its name where there is room for it
        qint64 size = 0;
    };
    RoomBar();
    void show(const QList<Part>& parts, qint64 all, const QString& none);   // all: what can go; none: what stands there while nothing is chosen
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return {100, sizeHint().height()}; }

protected:
    void paintEvent(QPaintEvent* e) override;
    bool event(QEvent* e) override;

private:
    QList<QPair<QRectF, Part>> places() const;
    QList<Part> m_parts;
    QString m_none;
    qint64 m_all = 0;
};

// The exact list: every file, where it is, why, how large. Grouped, and nothing in it can be changed here: what isn't
// wanted is taken out on the page. Save the List… writes it into a file.
class ExactList : public AskDialog {
    Q_OBJECT
public:
    struct Row {
        QString path, why;
        qint64 size = 0;
        int files = 1;                            // of a folder: how many are in it
        bool folder = false;
        QString keeps;                            // above the first one that has it: which copy stays
    };
    struct Group {
        QString title;                            // "Left-Over Files"
        QList<Row> rows;
    };
    struct Words {
        QString title, text, ok;
        QStringList lines;                        // under the list: when, and what comes of it
        QStringList warn;                         // what somebody should know before, in amber
        bool harm = true;                         // Enter is Cancel
    };
    ExactList(const Words& w, const QList<Group>& groups, Settings& s, QWidget* parent);
    QString asText() const;                       // what Save the List… writes
    ListTable* table() const { return m_table; }

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void saveList();
    Words m_words;
    QList<Group> m_groups;
    ListTable* m_table;
    QStandardItemModel* m_model;
};

// What didn't go, and why.
void showStayed(const QString& title, const QString& about, const QList<QPair<QString, QString>>& stayed, Settings& s, QWidget* parent);

QString day(const QDate& d, const QDate& today);   // "March 4", with the year when that isn't clear
// What is in the Trash, for the exact list: by the day it went there, the oldest first.
QList<ExactList::Group> byDay(QList<core::room::Kept> l, const QDate& today);

}  // namespace roomparts
