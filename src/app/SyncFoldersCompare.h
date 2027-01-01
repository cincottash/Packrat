// The Compare window of Sync Folders: everything that differs between the two folders, in groups, with an arrow for what
// happens to each file (a click changes it) and a tick for whether it happens. Nothing runs before Sync … Files… is
// pressed and confirmed, and nothing that deletes is ticked beforehand. For several pairs it has a tab for each.
#pragma once

#include "SyncFolders.h"

#include <QAbstractTableModel>
#include <QDialog>
#include <QTableView>

class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QTabBar;
class RuleCombo;

// One pair in the window: what was found, and what is chosen for it.
struct Compare {
    QString id, name, server;
    QString pcFolder, serverFolder;
    bool looking = true;
    syncrun::Compared found;
    core::sync::Rules rules;                                // found.rules, with what is chosen for this time
    QList<core::sync::Do> action;                           // for each of found.plan.rows
    QList<bool> tick;

    void take(const syncrun::Compared& c);
    void setConflict(core::sync::Conflict c);               // for the files changed on both sides
    bool does(int row) const { return tick.at(row) && action.at(row) != core::sync::Do::Skip && action.at(row) != core::sync::Do::Ask; }
    void setTick(int row, bool on);
    void turn(int row);                                     // the arrow, one further
    void set(int row, core::sync::Do action);
    core::sync::Totals totals() const;
    QList<syncrun::Choice> choices() const;
};

class CompareModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column { Tick, PcName, PcSize, PcTime, Arrow, ServerName, ServerSize, ServerTime, ColumnCount };
    enum Kind { Group, Row, Left, Same };
    static constexpr int kLeft = 5, kSame = 6;              // groups after those of core::sync::Group
    struct Ref {
        Kind kind;
        int group;
        int index;
    };
    explicit CompareModel(QObject* parent = nullptr);
    void show(Compare* c, bool all);                        // nullptr: nothing
    void refresh();                                         // ticks and arrows changed
    Compare* compare() const { return m_c; }
    const Ref& at(int row) const { return m_refs.at(row); }
    int rowOfGroup(int group) const;
    int filesIn(int group) const { return m_count[group]; }
    Qt::CheckState stateOf(int group) const;                // of a group's ticks; -1: of all, those that delete left out
    void tickGroup(int group, bool on);
    static QString groupName(int group, bool newOnly = false);
    QString groupNote(int group) const;                     // at the right end of its line
    static QString why(core::sync::Odd o);
    QString about(int row) const;                           // what the arrow does, as a sentence

    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : int(m_refs.size()); }
    int columnCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : ColumnCount; }
    QVariant data(const QModelIndex& i, int role) const override;
    QVariant headerData(int section, Qt::Orientation o, int role) const override;
    Qt::ItemFlags flags(const QModelIndex& i) const override;

private:
    Compare* m_c = nullptr;
    QList<Ref> m_refs;
    QStringList m_same;
    int m_count[7] = {};
};

class CompareTable : public QTableView {
    Q_OBJECT
public:
    explicit CompareTable(CompareModel* model, QWidget* parent = nullptr);
    void refit();                                           // the rows' heights, after other rows came
    RuleCombo* conflictBox() const { return m_conflict; }
    QPoint hot() const { return m_hot; }                    // the cell under the pointer (column, row)

signals:
    void changed();                                         // a tick or an arrow

protected:
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void updateGeometries() override;
    void scrollContentsBy(int dx, int dy) override;
    void changeEvent(QEvent* e) override;

private:
    void act(const QModelIndex& i);                         // a click on a tick or an arrow
    QList<int> chosenRows() const;                          // of the plan
    void placeBox();
    void widths();
    CompareModel* m_model;
    RuleCombo* m_conflict = nullptr;
    QPoint m_hot{-1, -1};
};

class SyncCompare : public QDialog {
    Q_OBJECT
public:
    SyncCompare(SyncFolders* tab, const QStringList& ids, QWidget* parent);
    void look();                                            // Refresh: all pairs once more
    void take(const QString& id, const syncrun::Compared& c);
    CompareTable* table() const { return m_table; }
    QPushButton* syncButton() const { return m_sync; }
    QList<Compare>& pairs() { return m_all; }

protected:
    void done(int result) override;

private:
    void showPair();
    void showWork();                                        // how far the look is
    void showTotals();
    void sync();
    Compare& now() { return m_all[m_at]; }
    SyncFolders* m_tab;
    QList<Compare> m_all;
    int m_at = 0;
    bool m_picked = false;                  // the pair shown is settled: by a click, or it's the first with something to sync
    CompareModel* m_model;
    CompareTable* m_table;
    QTabBar* m_bar;
    QLabel *m_head, *m_title, *m_doing, *m_totals;
    QComboBox* m_show;
    QPushButton *m_refresh, *m_sync, *m_cancel;
    QProgressBar* m_far;
    QStackedWidget* m_pages;
    QWidget* m_legend;
};
