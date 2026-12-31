// The Files page's work on the server that takes a while: copies, moves, uploads, downloads, archives, the Trash. It runs
// over connections of its own, so the folders can be used meanwhile: one can go on looking, opening, making folders. Long
// jobs run one after the other, in the order given; short ones (a new name, the Trash) don't wait for them.
//
// JobsStrip is what shows them: the job that runs, how far it is and Stop; a click on it opens the list of all of them
// upwards. It has its place in the bar at the bottom, or floats at the lower right (the quiet look), so nothing moves
// when a job starts or ends.
#pragma once

#include "SshConnection.h"

#include <QElapsedTimer>
#include <QFrame>
#include <QObject>
#include <QStringList>
#include <atomic>
#include <functional>
#include <memory>

class ElideLabel;
class QHBoxLayout;
class QLabel;
class QProgressBar;
class QToolButton;
class QVBoxLayout;
class ToolIcon;

class FileJobs : public QObject {
    Q_OBJECT
public:
    // What the work gets with the session: whether it is to stop, and whom to tell how far it is (from its own thread).
    struct Control {
        std::shared_ptr<std::atomic_bool> stop;
        std::function<void(qint64 done, qint64 total)> tell;
        bool stopped() const { return stop->load(); }
    };
    struct Job {
        QString what;                             // "Copying Movies to Documents"
        QString icon;                             // FileIcons.h
        QStringList reads, changes;               // what it works on: paths that must stay as they are until it is done
        bool quick = false;                       // short: it doesn't wait for the long ones
        QString place;                            // where what comes of it is to be seen: a folder on the server ...
        bool onPc = false;                        // ... or on this PC
        // Set here:
        int id = 0;
        bool running = false, stopping = false;
        qint64 done = 0, total = 0;               // total 0: how far it is can't be told
        double speed = 0;                         // bytes a second
        double share() const { return total > 0 ? qBound(0.0, double(done) / double(total), 1.0) : -1; }
        QString facts() const;                    // "42 %, 88 MB/s, ~3 min left"
    };

    explicit FileJobs(SshConnection* page, QObject* parent = nullptr);   // page: the page's own connection, to open more like it
    ~FileJobs() override;

    // work runs on the connection's thread, done on the window's with what it gave back. dropped: it was taken out of the
    // queue before it began (then done isn't called).
    template <typename R>
    int add(const Job& job, std::function<R(core::SshSession&, const Control&)> work, std::function<void(const R&)> done, std::function<void()> dropped = {})
    {
        return put(job, [work, done](core::SshSession& s, const Control& c) -> std::function<void()> {
            auto r = std::make_shared<R>(work(s, c));
            return [done, r] { if (done) done(*r); };
        }, std::move(dropped));
    }

    const QList<Job>& jobs() const { return m_jobs; }   // the running ones first, then the waiting ones
    bool busy() const { return !m_jobs.isEmpty(); }
    // The job that a command would disturb: it reads or changes one of these paths, something in it or a folder above it.
    // changes: the command changes the paths itself (a new name, the Trash); else it only reads them (a copy).
    const Job* inTheWay(const QStringList& paths, bool changes) const;
    void stop(int id);                            // running: it ends as soon as it can; waiting: it is taken out
    void stopAll();
    // Said by the page while it is told how a job ended (done): it didn't work, and this is why. Else it did.
    void wentWrong(const QString& why) { m_wrong = why; }
    void start();                                 // the page is connected: a line for the first job is opened ahead
    void close();                                 // it isn't any more: everything stops, the lines go
    // No line of its own could be had (the server takes no more): the jobs run on the page's, which has to wait then.
    bool onThePagesLine() const;

signals:
    void changed();                               // a job came, began or went
    void moved();                                 // how far they are
    void ended(const FileJobs::Job& job, bool stopped, const QString& wrong);   // after the page was told; before changed()

private:
    QString m_wrong;
    using Work = std::function<std::function<void()>(core::SshSession&, const Control&)>;
    struct Line {
        SshConnection* c = nullptr;
        int job = 0;                              // 0: free
        bool opening = false, ready = false;
        QElapsedTimer idle;
    };
    struct Plan {
        int id = 0;
        Work work;
        std::function<void()> dropped;
        std::shared_ptr<std::atomic_bool> stop;
        bool retried = false;
        QElapsedTimer time;
        qint64 mark = 0, markAt = 0;
    };
    int put(Job job, Work work, std::function<void()> dropped);
    void next();
    void run(int line, Job* job);
    void openLine(int line);
    void at(int id, qint64 done, qint64 total);
    Job* find(int id);
    Plan* plan(int id);
    void remove(int id);

    SshConnection* m_page;
    QList<Job> m_jobs;
    QList<std::shared_ptr<Plan>> m_plans;
    QList<Line> m_lines;
    int m_last = 0;
    int m_round = 0;                              // goes up with close(): answers from before don't count
    bool m_noMore = false;                        // the server takes no more connections
};

// The list of all jobs, over the bar: each with its progress and its ×.
class JobsPanel : public QFrame {
public:
    explicit JobsPanel(FileJobs* jobs, QWidget* page);
    void refresh();                               // rows for the jobs there are; it hides when there are none
    void openOver(QWidget* strip);                // its lower right corner over the strip
    QStringList texts() const;                    // tests

protected:
    bool eventFilter(QObject* o, QEvent* e) override;
    void paintEvent(QPaintEvent* e) override;

private:
    struct Row {
        int id = 0;
        QWidget* box = nullptr;
        QLabel* icon = nullptr;
        ElideLabel* what = nullptr;
        QLabel* facts = nullptr;
        QProgressBar* bar = nullptr;
        ToolIcon* stop = nullptr;
        QString drawn;
    };
    void fill(Row& r, const FileJobs::Job& j);
    void place();
    FileJobs* m_jobs;
    QWidget* m_page;
    QWidget* m_over = nullptr;
    QLabel* m_title;
    ToolIcon* m_stopAll;
    QVBoxLayout* m_list;
    QList<Row> m_rows;
    friend class JobsStrip;
};

class JobsStrip : public QFrame {
public:
    explicit JobsStrip(FileJobs* jobs, QWidget* page);
    void setFloating(QWidget* over);              // null: it stands in a bar; else over this, at its lower right
    void refresh();
    void place(int lift);                         // floating: that much above the bottom
    int lift() const { return m_lift; }
    JobsPanel* panel() const { return m_panel; }
    // The README picture: as if this one was on its way.
    void showSample(const FileJobs::Job& job);

protected:
    void mousePressEvent(QMouseEvent* e) override;
    void paintEvent(QPaintEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void show(const FileJobs::Job* first, int others);
    void toggle();
    FileJobs* m_jobs;
    QWidget* m_page;
    QWidget* m_over = nullptr;
    int m_lift = 0;
    JobsPanel* m_panel;
    QHBoxLayout* m_row;
    QLabel* m_icon;
    ElideLabel* m_what;
    QProgressBar* m_bar;
    QLabel* m_facts;
    ToolIcon* m_all;                              // "2 waiting": opens the list
    ToolIcon* m_stop;
    QString m_drawn;
    bool m_sample = false;
};
