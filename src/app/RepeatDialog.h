// Custom Schedule: how often something is done automatically, chosen with drop-downs and a calendar that shows the days it
// lands on. CustomWhen puts it behind a "When" drop-down of any page, as its last choices.
#pragma once

#include "TailscaleDialogs.h"
#include "core/Repeat.h"

#include <QAbstractButton>

class QComboBox;
class QLabel;
class RuleCombo;

// One month, six weeks of it. The days a schedule lands on are marked, its first one in the full accent color; today has a
// dot. A click, or Enter on the day the arrow keys went to, picks a day.
class MonthCalendar : public QWidget {
    Q_OBJECT
public:
    explicit MonthCalendar(QWidget* parent = nullptr);
    void setRepeat(const core::Repeat& r);
    void setMonth(const QDate& anyDay);
    void setToday(const QDate& d);                       // tests, pictures
    void setLeast(const QDate& d);                       // days before it can't be picked; not valid: all can
    QDate month() const { return m_month; }              // its first day
    QDate current() const { return m_current; }          // the one the keys are on
    QRect rectOf(const QDate& d) const;                  // empty: not shown
    QDate dayAt(const QPoint& p) const;
    bool isMarked(const QDate& d) const { return m_marked.contains(d); }
    QString textOf(const QDate& d) const;                // "Monday, January 4, 2027, the first day"
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

signals:
    void picked(const QDate& d);
    void monthChanged();

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void focusInEvent(QFocusEvent* e) override;
    void focusOutEvent(QFocusEvent* e) override;
    bool event(QEvent* e) override;

private:
    QDate firstShown() const;
    bool canPick(const QDate& d) const { return !m_least.isValid() || d >= m_least; }
    void go(const QDate& d);
    void look();                                         // the marked days of the month that's shown
    void speak();
    core::Repeat m_repeat;
    QDate m_month, m_current, m_today, m_least, m_hot;
    QSet<QDate> m_marked;
};

// A day of the week that is on or off: "M".
class DayButton : public QAbstractButton {
    Q_OBJECT
public:
    DayButton(int dayOfWeek, QWidget* parent = nullptr);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent*) override;
    void enterEvent(QEnterEvent*) override { update(); }
    void leaveEvent(QEvent*) override { update(); }
};

class RepeatDialog : public AskDialog {
    Q_OBJECT
public:
    // from: what it starts with; not valid: every week on today's day. after: what the page does with it ("Packrat checks
    // while it's open; a check that was missed runs at the next start."), said after the next time.
    RepeatDialog(const core::Repeat& from, const QString& after, QWidget* parent, const QDateTime& now = QDateTime::currentDateTime());
    core::Repeat repeat() const { return m_r; }
    MonthCalendar* calendar() const { return m_calendar; }

private:
    void fillRepeat();
    void fillStart();
    void fillEnd();
    void pickStart(const QDate& d);
    void pickEnd(bool on);                               // the next click on the calendar is the last day
    void showAll();
    core::Repeat m_r;
    const QDateTime m_now;
    const QString m_after;
    RuleCombo *m_every, *m_time, *m_start, *m_end;
    QWidget* m_days;
    QLabel *m_daysName, *m_month, *m_next, *m_hint;
    QList<DayButton*> m_day;                             // from Sunday on
    MonthCalendar* m_calendar;
    bool m_pickEnd = false;
};

// The custom schedule in a "When" drop-down that has its usual times already: "Custom Schedule…" opens the dialog, and once
// there is one it stands in the list in words, with "Change Custom Schedule…" under it.
class CustomWhen : public QObject {
    Q_OBJECT
public:
    static QString key() { return QStringLiteral("custom"); }
    CustomWhen(QComboBox* box, const QString& after);
    void show(const QString& when, const core::Repeat& r);   // without a signal
    const core::Repeat& repeat() const { return m_r; }

signals:
    void picked(const QString& when, const core::Repeat& r);  // the user chose another one; r: the custom one, kept for later too

private:
    void fill();
    void chosen();
    void ask();
    QComboBox* m_box;
    const QString m_after;
    QString m_when;
    core::Repeat m_r;
};
