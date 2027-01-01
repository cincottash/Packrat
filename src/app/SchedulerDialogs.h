// The windows of the Task Scheduler page: a new job or one that is changed, and a try of it on the server before it is kept.
#pragma once

#include "Scheduler.h"
#include "TailscaleDialogs.h"
#include "core/CronJobs.h"

#include <QDate>
#include <QDialog>
#include <QString>
#include <QTimer>

#include <functional>

class QComboBox;
class QFrame;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;

namespace scheddialogs {

// When a job runs, as the drop-downs have it.
struct When {
    QString every = QStringLiteral("day");   // "minutes", "hours", "day", "weekdays", "week", "month", "start", "once", "custom"
    int step = 5;                            // minutes: 1 is every minute; hours: 1 is every hour
    int hour = 3, minute = 0;
    int weekday = 1;                         // 0: Sunday
    int day = 1, month = 1;
    QString custom;
    bool operator==(const When&) const = default;
};
QString fieldsOf(const When& w);                  // "0 3 * * *", "@reboot"
When whenOf(const QString& fields, const QDate& once = {});
QDate onceOf(const When& w, const QDateTime& now);   // the next day with this month and day that is still to come

class JobDialog : public AskDialog {
    Q_OBJECT
public:
    // key: the job that is changed; empty: a new one, which begins as `like` is (Make a Copy…).
    JobDialog(Scheduler& jobs, const QString& key, const Scheduler::Row* like, QWidget* parent);

    Scheduler::Draft draft() const;
    QComboBox *from, *runs, *step, *month, *day, *hour, *minute, *still, *tell;
    QLineEdit *name, *custom;
    QPlainTextEdit* command;
    QLabel *next, *line, *others, *note, *hintLine;
    QPushButton *tryIt, *copyFirst;
    QFrame* first;
    // The question before a line that isn't Packrat's is changed for the first time; tests give their own answer.
    std::function<void(const QByteArray& was, const QByteArray& now, std::function<void(bool)>)> confirm;

signals:
    void kept(const QString& name);

private:
    When when() const;
    void setWhen(const When& w);
    void start(const QVariant& what);
    void placeWhen();
    void refresh();
    void checkSoon();
    void check();
    void tryOnce();
    void keep(Tailnet::Done done);

    Scheduler& m_jobs;
    QString m_key, m_id, m_start, m_fields;
    bool m_line = false, m_asks = false;          // a line of the crontab that isn't Packrat's
    core::cron::Job m_job;
    core::cron::Check m_check;
    QString m_checked;
    QTimer m_checkTimer;
    QLabel *m_at, *m_past, *m_firstText, *m_firstLine;
};

// "Try It Once…": it runs on the server now, outside of the schedule, and what it writes is shown. Afterwards nothing of it is left.
class TryDialog : public QDialog {
    Q_OBJECT
public:
    TryDialog(Scheduler& jobs, const QString& name, const core::cron::Content& content, QWidget* parent);
    ~TryDialog() override;
    QLabel* state;
    QPlainTextEdit* text;
    QPushButton *stop, *close;

private:
    void begin();
    void look();
    void show(const core::cron::Run& r);
    Scheduler& m_jobs;
    QString m_server, m_id, m_file;
    QTimer m_poll;
    bool m_placed = false, m_over = false;
};

}  // namespace scheddialogs
