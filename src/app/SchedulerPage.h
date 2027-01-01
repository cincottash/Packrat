// Task Scheduler (Tools): the jobs that a server runs by itself, at their times, also while this PC is off. The next 24 hours as
// bars, every job in a list with a box that switches it, and the chosen one with its last runs. What is known and done is in
// Scheduler; this is how it looks and what it asks. Its name is in SchedulerName.h alone.
#pragma once

#include "GoSource.h"
#include "Page.h"
#include "Scheduler.h"
#include "SchedulerName.h"
#include "Settings.h"

#include <QString>
#include <QTimer>

class Dashboard;
class ElideLabel;
class ListTable;
class Notice;
class PathCombo;
class QComboBox;
class QFrame;
class QGridLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QStandardItemModel;
class QVBoxLayout;
class SearchBox;
namespace pagetable {
class EmptyText;
}
namespace schedparts {
class HeadLine;
class RunsView;
class Timeline;
}  // namespace schedparts
namespace scheddialogs {
class JobDialog;
}

class SchedulerPage : public Page, public GoSource {
    Q_OBJECT
public:
    // host: the Console's, so that one connection serves both.
    SchedulerPage(Settings& s, CommandHost& host, QWidget* parent = nullptr);

    QString key() const override { return QStringLiteral("scheduler"); }
    QString serverInUse() const override;
    QString title() const override { return QString::fromUtf8(kSchedulerTitle); }
    QMenu* toolsMenu() override { return m_menu; }
    QString badge() const override;
    QString statusText() const override;
    QString statusTone() const override;
    bool activityShown() const override { return false; }
    void applyLook() override;
    void setCardsLocked(bool locked) override;
    void resetView() override;
    void saveState() override;
    void focusSearch() override;
    void takeKeyboard() override;
    void log(const QString& text, bool detailed = false) override;
    void goEntries(QList<GoEntry>& to) const override;

    void serversChanged();
    void showSampleForScreenshot(const QString& what = {});

    // For the tests
    Scheduler* jobs() const { return m_jobs; }
    Dashboard* board() const { return m_board; }
    QString chosen() const { return m_key; }
    void choose(const QString& key);
    scheddialogs::JobDialog* newJob(const QString& like = {});
    void edit(const QString& key);
    void toggle(const QString& key);
    void runNow(const QString& key);
    void remove(const QString& key);
    void undo();
    void showOutput(const QString& key, int run = 0);
    QString listText() const;                     // every row as it is shown

signals:
    void serversWanted();
    void serverEditWanted(const QString& name);
    void guideWanted(const QString& page);
    void pageWanted(const QString& key);

protected:
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void makeTop(QVBoxLayout* b);
    void makeBoard();
    void makeJobs(QVBoxLayout* b);
    void makeJob(QVBoxLayout* b);
    void makeMenu();
    void showAll();
    void showTop();
    void showNotice();
    void fillJobs();
    void showTimeline();
    void showJob();
    void showRun(int run);
    void showBottom();
    void jobMenu(const QString& key, const QPoint& at);
    bool passes(const Scheduler::Row& r) const;
    void sortBy(const QString& what);
    void after(const QString& problem, const QString& text, bool canUndo);
    QString facts(const Scheduler::Row& r) const;

    Settings& m_s;
    Scheduler* m_jobs;
    QMenu* m_menu = nullptr;
    QString m_stopping;                          // the run that was told to stop: its job and start
    QString m_runOf, m_pickedOf;
    qint64 m_picked = 0;                         // the older run that was clicked: its start
    bool m_ran = false;                          // the button at the bottom was Stop
    QTimer m_rest;                               // it has just become Run Now, and doesn't answer yet
    bool m_runHeld = false;                      // Run Now had the keyboard when it was greyed out
    QString m_gone;                              // the job that was deleted last, chosen again after Undo
    QString m_key;
    bool m_filling = false;
    QTimer m_minute;                              // "Today, 2:55 PM" goes on

    QFrame* m_top = nullptr;
    QLabel *m_dot = nullptr, *m_state = nullptr;
    ElideLabel* m_about = nullptr;
    PathCombo* m_servers = nullptr;
    QPushButton *m_refresh = nullptr, *m_new = nullptr;
    Notice* m_notice = nullptr;
    Dashboard* m_board = nullptr;
    schedparts::HeadLine *m_timeHead = nullptr, *m_jobsHead = nullptr, *m_jobHead = nullptr;
    schedparts::Timeline* m_timeline = nullptr;
    SearchBox* m_search = nullptr;
    QComboBox *m_show = nullptr, *m_sort = nullptr;
    ListTable* m_list = nullptr;
    QStandardItemModel* m_rows = nullptr;
    pagetable::EmptyText* m_empty = nullptr;
    QWidget *m_jobBody = nullptr, *m_jobIn = nullptr;
    Notice* m_jobNotice = nullptr;
    QLabel *m_runsText = nullptr, *m_takes = nullptr, *m_still = nullptr, *m_tell = nullptr, *m_from = nullptr, *m_fromName = nullptr, *m_stillName = nullptr, *m_tellName = nullptr;
    QLabel *m_command = nullptr, *m_output = nullptr, *m_outputAbout = nullptr;
    QFrame* m_outputBox = nullptr;
    schedparts::RunsView* m_runs = nullptr;
    QPushButton *m_run = nullptr, *m_edit = nullptr, *m_delete = nullptr;
    QFrame* m_bottomBar = nullptr;
    ElideLabel* m_bottom = nullptr;
    QPushButton* m_showIt = nullptr;
};
