// What is seen of Jobs (Jobs.h) in the window: the button in its header, with a ring for how far all of it is, and the list
// that button opens under it, over the page: what runs, waits, failed and is done today, each with what can be done about it.
#pragma once

#include "core/JobBook.h"

#include <QAbstractButton>
#include <QFrame>
#include <QHash>
#include <QPointer>
#include <QTimer>
#include <QWidget>

class ElideLabel;
class QLabel;
class QPushButton;
class QScrollArea;
class QToolButton;
class ToolIcon;

// "3 Jobs". In a narrow window only the ring and the number.
class JobsButton : public QAbstractButton {
    Q_OBJECT
public:
    explicit JobsButton(QWidget* parent = nullptr);
    void refresh();
    void setOpen(bool open);                          // its list is open
    void setKeys(const QString& keys);                // for its tooltip
    QString words() const { return m_words; }         // "3 Jobs", "1 Failed", "Jobs"
    bool isCompact() const { return width() < sizeHint().width(); }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* e) override;
    void enterEvent(QEnterEvent* e) override { QAbstractButton::enterEvent(e); update(); }
    void leaveEvent(QEvent* e) override { QAbstractButton::leaveEvent(e); update(); }
    void changeEvent(QEvent* e) override;
    void focusInEvent(QFocusEvent* e) override;

private:
    QFont bold() const;
    enum Look { Quiet, Busy, Paused, Failed } m_look = Quiet;
    QString m_words = QStringLiteral("Jobs"), m_number, m_keys;
    double m_share = -1;
    bool m_open = false, m_dot = false, m_ring = false;
    int m_turn = 0;
    QTimer m_turning;                                 // the ring turns while nobody knows how far it is
};

// The first line of the menu beside the clock: the ring, "3 jobs running" and under it "12 min left, 1 failed".
class TrayHead : public QWidget {
public:
    explicit TrayHead(QWidget* parent = nullptr);
    void refresh();
    QString words() const;
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    QString m_first, m_second;
    double m_share = 0;
};

// One line of the list. It paints its words and its bar; its buttons are real ones.
class JobRow : public QWidget {
    Q_OBJECT
public:
    explicit JobRow(QWidget* parent);
    void setJob(const core::jobs::Job& j, const QDateTime& now);
    qint64 number() const { return m_job.number; }
    const core::jobs::Job& job() const { return m_job; }
    QString detail() const { return m_detail; }
    QString fix() const { return m_fix; }
    int wantedHeight() const;
    void main();                                      // Space: pause, resume, start now or try again
    void away();                                      // Delete: stops it, or takes it out of the list
    void open();                                      // Enter, a click: its page, or where it is put right
    void openPage();                                  // its page, also if it can be put right elsewhere
    void menu(const QPoint& at);

signals:
    void opened();                                    // a page was opened

protected:
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void enterEvent(QEnterEvent* e) override;
    void leaveEvent(QEvent* e) override;
    bool event(QEvent* e) override;

private:
    void placeButtons();
    int textRight() const;                            // where the words and the bar end
    core::jobs::Job m_job;
    QString m_detail;
    QString m_fix;                                    // failed: the words of the link to where it is put right
    ToolIcon *m_pause, *m_close, *m_show;
    QPushButton* m_do;                                // Start Now, Try Again
    bool m_pressed = false;
};

class JobsView : public QFrame {
    Q_OBJECT
public:
    // over: the window's middle part, on which the list lies; button: opens it, and it hangs under that one's line.
    JobsView(QWidget* over, JobsButton* button);
    void open(bool byKey);
    void shut();
    bool isOpen() const { return !isHidden(); }
    void setAll(bool all);                            // every job finished today, not only the last ones
    QList<JobRow*> rows() const { return m_rows; }    // in the order they are seen
    QStringList texts() const;                        // tests: headings and rows, one line each
    void say(const QString& text);                    // what came of a click, for a moment

    static constexpr int kWidth = 474, kFewDone = 2, kUsualRows = 8;

signals:
    void settingsWanted();
    void shown(bool open);

protected:
    bool eventFilter(QObject* o, QEvent* e) override;
    void paintEvent(QPaintEvent* e) override;
    void changeEvent(QEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    bool focusNextPrevChild(bool next) override;
    bool event(QEvent* e) override;

private:
    class Sheet;                                      // what scrolls: headings, rows and the lines between them
    void refresh();
    void place();
    void choose(qsizetype to);
    void step(int by);                                // the arrow keys
    void reveal(JobRow* r);

    QWidget* m_over;
    JobsButton* m_button;
    QFrame* m_box;                                    // the panel itself, inside of its shadow
    QLabel *m_title, *m_counts;
    QPushButton* m_pauseAll = nullptr;
    ToolIcon* m_close;
    QScrollArea* m_scroll;
    Sheet* m_sheet;
    QFrame* m_foot;
    QToolButton *m_more, *m_settings, *m_clear;
    QList<JobRow*> m_rows;
    QPointer<QWidget> m_before;                       // had the keyboard when it was opened
    bool m_all = false;
    int m_doneAt = 0;                         // where the finished ones begin
    QTimer m_minute;                                  // "Tonight at 3:00" goes by the clock
    friend class Sheet;
};
