// The parts of the Task Scheduler page that are painted by themselves: the next 24 hours with a bar for each run, the words beside
// a card's title, the cells of the list, and the last runs of a job.
#pragma once

#include "ListTable.h"
#include "core/CronJobs.h"

#include <QDateTime>
#include <QFrame>
#include <QHash>
#include <QList>
#include <QRect>
#include <QString>
#include <QStyledItemDelegate>
#include <QTimeZone>
#include <QWidget>

class QLabel;
class QPushButton;

namespace schedparts {

// The next 24 hours: a row for each job that runs in them, and a bar where it runs, as long as the job usually takes.
class Timeline;
// Shows the strip in its scroll area, as high as whole rows are.
class WholeRows : public QWidget {
public:
    WholeRows(QWidget* area, Timeline* strip);

protected:
    void resizeEvent(QResizeEvent*) override { place(); }
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void place();
    QWidget* m_area;
    Timeline* m_strip;
};

class Timeline : public QWidget {
    Q_OBJECT
public:
    struct Line {
        QString key, name;
        QString tone;                     // "accent": Packrat's; "muted": others; "err": it failed last time
        QList<qint64> starts;             // seconds since 1970
        qint64 length = 0;                // how long it usually takes
        QString words;                    // "Every 5 Minutes"
        bool operator==(const Line&) const = default;
    };
    explicit Timeline(QWidget* parent = nullptr);
    int wholeRows(int room) const;        // the most height within this room that cuts no row in half
    void setLines(const QList<Line>& lines, const QDateTime& from, const QDateTime& now);   // from: a full hour, in the server's time zone
    const QList<Line>& lines() const { return m_lines; }
    void setChosen(const QString& key);
    void setEmptyText(const QString& text);
    QString tipAt(const QPoint& at) const;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void chosen(const QString& key);
    void opened(const QString& key);

protected:
    void paintEvent(QPaintEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    bool event(QEvent* e) override;

private:
    struct Mark {
        QRectF box;
        qint64 from = 0, to = 0;          // the runs that it stands for: the first and the last start
        int runs = 1;
    };
    int headHeight() const;
    int rowHeight() const;
    int namesWidth() const;
    int rowAt(const QPoint& at) const;
    double xOf(qint64 t) const;
    // Worked out once for each size and each set of jobs, not at every move of the pointer: a job of every minute has 1,440
    // starts, and each of them asked for the width of all names.
    const QList<Mark>& marksOf(int row) const;
    int namesWide() const;
    void forget();
    void updateRow(int row);
    mutable int m_names = -1;
    mutable QHash<int, QList<Mark>> m_marks;
    QList<Line> m_lines;
    QDateTime m_from, m_now;
    QString m_chosen, m_empty;
    int m_hover = -1;
};

// Beside a card's title: what the colors mean, or a word in a color; at the right, quietly, something more.
class HeadLine : public QWidget {
public:
    struct Part {
        QString text, tone;               // tone: of the small square before it
        bool operator==(const Part&) const = default;
    };
    HeadLine();
    void setParts(const QList<Part>& parts, const QString& right = {});
    void setWord(const QString& text, const QString& tone = {});
    QString text() const;
    QSize sizeHint() const override { return {60, 20}; }
    QSize minimumSizeHint() const override { return {20, 20}; }

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    QList<Part> m_parts;
    QString m_word, m_tone, m_right;
};

// The cells of the list of jobs: the box in the first one, a text in a tone (pagetable::kToneRole), an icon before it (kStateRole).
class JobCell : public HoverDelegate {
public:
    using HoverDelegate::HoverDelegate;
    static QRect box(const QRect& cell, const QWidget* w);

protected:
    void initStyleOption(QStyleOptionViewItem* o, const QModelIndex& i) const override;
    void paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override;
};

// Started, Took, Result: the last runs, the newest first.
class RunsView : public QWidget {
    Q_OBJECT
public:
    explicit RunsView(QWidget* parent = nullptr);
    void setRuns(const QList<core::cron::Run>& runs, const QTimeZone& zone, const QDateTime& now, const QString& none);
    int current() const { return m_current; }
    void setCurrent(int i);
    QString shownText() const;            // tests: every row's words
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void picked(int run);
    void opened(int run);

protected:
    void paintEvent(QPaintEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    bool event(QEvent* e) override;

private:
    static constexpr int kMost = 3;       // the others are in the window with the output
    struct Cells {
        QString started, took, result, tone, icon;
    };
    int rowHeight() const;
    int rowAt(const QPoint& at) const;
    int shown() const { return int(qMin<qsizetype>(m_cells.size(), kMost)); }
    QList<Cells> m_cells;
    QString m_none;
    int m_current = -1, m_hover = -1;
};

// Buttons of which the last one is at the right; where they don't fit beside each other they go on in a second row.
class ButtonRow : public QWidget {
public:
    explicit ButtonRow(const QList<QPushButton*>& buttons);
    QSize sizeHint() const override { return {240, place(qMax(width(), 1), false)}; }
    QSize minimumSizeHint() const override { return {80, place(qMax(width(), 1), false)}; }

protected:
    bool event(QEvent* e) override;

private:
    int place(int width, bool really) const;     // how high that is
    QList<QPushButton*> m_buttons;
};

QString hourText(int hour);               // "3 AM", as this system writes it
QString clockTip(const QDateTime& server);// "Times are on the server's clock, 6 hours ahead of this PC's."
QString tookWords(qint64 seconds);        // within a sentence: "under 1 second"
QString iconOf(const QString& tone);      // "check", "alert", "clock"
QString inkOf(const QString& tone);       // the color of a result: "ok", "err", "text"

// A text in the letters of a console in a box; it has no more lines than `most`, and the last ones are what is seen.
QFrame* codeBox(QLabel** text);

}  // namespace schedparts
