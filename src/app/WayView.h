// The tab On the Way to Jellyfin of the Staging page: the four steps, each by hand or by itself; the files, how far each one
// is; and the chosen one, with what can be done about it. It only shows what the WayRunner knows and hands clicks to it.
#pragma once

#include "Page.h"
#include "core/Way.h"

#include <QAbstractTableModel>
#include <QFrame>
#include <QList>
#include <QSortFilterProxyModel>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QWidget>

class CardBoard;
class ElideLabel;
class ListTable;
class QComboBox;
class QFrame;
class QLabel;
class QMenu;
class QPushButton;
class QToolButton;
class StagingPage;
class WayRunner;
struct Settings;
namespace pagetable { class EmptyText; }

class WayRows : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column { File, Downloaded, Named, Sent, Seen, Now, Since, ColumnCount };
    enum Role { SortRole = Qt::UserRole + 1, KeyRole, UnderRole, ToneRole, ShownRole, NextRole };
    struct Row {
        QString key, title, under, now, tone, since, sinceTip;
        int shown[core::way::StepCount] = {};
        int rank = 0;                                // its place in the list as it comes: what needs a look first
        qint64 at = 0;
        bool operator==(const Row&) const = default;
    };
    using QAbstractTableModel::QAbstractTableModel;
    void setRows(const QList<Row>& rows);            // the same files in the same order: only what changed is painted again
    const QList<Row>& rows() const { return m_rows; }
    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : int(m_rows.size()); }
    int columnCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : ColumnCount; }
    QVariant data(const QModelIndex& index, int role) const override;
    QVariant headerData(int section, Qt::Orientation o, int role) const override;

private:
    QList<Row> m_rows;
};

// One of the four steps: its name, By Hand / By Itself, and what exactly happens.
class WayStep : public QFrame {
    Q_OBJECT
public:
    WayStep(int step, const QString& icon, const QString& name, const QString& shortName, QWidget* parent = nullptr);
    QComboBox* box() const { return m_box; }
    QLabel* line() const { return m_line; }
    void show(bool byItself, const QString& line, const QString& tip, const QString& whyNot);
    void applyLook();
    int leastWidth() const;                          // with the short name
    int heightFor(int width) const;

signals:
    void chosen(int step, bool byItself);            // by the person; the box shows it already
    void linkClicked();                              // in the line

protected:
    void resizeEvent(QResizeEvent* e) override;

private:
    int nameRoom(int width) const;
    int m_step;
    QString m_icon, m_name, m_short;
    bool m_self = false;
    QLabel *m_picture, *m_title, *m_line;
    QComboBox* m_box;
};

// The four side by side with arrows between them; two and two, or one under the other, where there is less room.
class WaySteps : public QWidget {
public:
    explicit WaySteps(const QList<WayStep*>& steps, QWidget* parent = nullptr);
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    int columns(int width) const;
    void again();                                    // what is said in them changed: maybe they need another height

protected:
    void resizeEvent(QResizeEvent* e) override;
    void paintEvent(QPaintEvent* e) override;

private:
    int rowHeight(int width) const;
    void place();
    QList<WayStep*> m_steps;
    int m_high = 0;
};

class WayView : public QWidget {
    Q_OBJECT
public:
    WayView(Settings& s, StagingPage* page, WayRunner* runner);

    QString statusText() const;                      // "3 Need a Look"; empty: nothing to say
    QString statusTone() const;
    void applyLook();
    void resetView();
    void selectAll();
    void keepState();
    void unitsChanged() { fill(); }
    QList<Page::Doing> doing() const;

    // What can be done with the chosen files: the button at the bottom right, a double click, Enter.
    enum Act { Nothing, Choose, Add, Send, SignIn, Look, Again, Back, Open, Method, Target };
    static QString words(Act a, bool before);
    Act act() const;                                 // of the chosen ones
    QString whyNot(Act a) const;                     // why it can't be done now; empty: it can
    void run(Act a);
    void refresh();
    QStringList chosen() const;                      // their keys
    QString onePath() const;                         // the one that is chosen, if it is here
    void choose(const QString& key);                 // tests, pictures
    void showSample(bool start);                     // made-up files; start: as it is the first time, with every step by hand
    void show(const QString& what);                  // the Show box: today, look, way, arrived, out, before
    WayStep* step(int i) const { return m_steps.value(i); }
    ListTable* table() const { return m_table; }
    void leaveOut();
    QString whyNoOut() const;                        // why Leave Out can't be done; empty: it can
    void undo();                                     // what was left out last is put back
    QString whyNoUndo() const;

signals:
    void settingsChanged();

protected:
    bool eventFilter(QObject* o, QEvent* e) override;
    void showEvent(QShowEvent* e) override;

private:
    static Act actOf(const core::way::File& f);
    QWidget* buildBottom();
    void buildSteps();
    void buildFiles();
    void buildDetails();
    void fill();                                     // everything, as the runner knows it now
    void fillSteps();
    void fillFiles();
    void fillDetails();
    void fillButtons();
    void stepChosen(int step, bool byItself);
    bool explain(int step);                          // before a step goes by itself the first time
    void hoursMenu();
    void rowMenu(const QPoint& pos);
    void signIn();
    void putAllOnTheirWay();
    void putBack(const QStringList& keys);
    void play();
    const core::way::File* first() const;            // of the chosen ones
    static bool isIn(const core::way::File& f, const QString& what, const QDateTime& now);

    Settings& m_s;
    StagingPage* m_page;
    WayRunner* m_way;
    CardBoard* m_board = nullptr;
    QStringList m_outNow;                            // what was left out last: Undo puts it back
    QList<WayStep*> m_steps;
    WaySteps* m_row = nullptr;
    ElideLabel *m_stepsNote = nullptr, *m_filesNote = nullptr;
    QLabel* m_showName = nullptr;
    QComboBox* m_show = nullptr;
    QFrame* m_before = nullptr;                      // "14 files were here already."
    QLabel* m_beforeText = nullptr;
    QToolButton *m_beforeShow = nullptr, *m_beforeAll = nullptr, *m_beforeHide = nullptr;
    WayRows* m_rows = nullptr;
    QSortFilterProxyModel* m_sort = nullptr;
    ListTable* m_table = nullptr;
    pagetable::EmptyText* m_empty = nullptr;
    QLabel *m_title = nullptr, *m_head = nullptr, *m_more = nullptr;
    QToolButton* m_fold = nullptr;                   // of the details: there only while they are folded
    QPushButton *m_play = nullptr, *m_out = nullptr;
    ElideLabel* m_note = nullptr;
    QPushButton *m_refresh = nullptr, *m_pause = nullptr, *m_scan = nullptr, *m_main = nullptr;
    bool m_opened = false, m_stale = true, m_filling = false;
    bool noJellyfin() const;                         // neither a sign-in nor a key: nothing can be asked
    int m_nextRow = -1;                              // chosen once the ones just left out are gone from the list
};
