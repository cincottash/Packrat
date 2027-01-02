#include "RepeatDialog.h"

#include "FileIcons.h"
#include "GuideParts.h"
#include "IconButton.h"
#include "SyncFoldersCard.h"
#include "Themes.h"
#include "core/CronTable.h"

#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPointer>
#include <QToolTip>
#include <QVBoxLayout>

using core::Repeat;

namespace {

constexpr int kCellW = 44, kCellH = 34, kHead = 30;
const QString kPick = QStringLiteral("pick");

QColor themed(const char* name)
{
    const themes::Theme* t = themes::now();
    return t ? QColor(t->c(QLatin1String(name))) : QColor(Qt::gray);
}
QColor chosenFill() { return guideparts::mix(themed("accent"), themed("card"), 0.42); }
QLocale english() { return QLocale(QLocale::English, QLocale::UnitedStates); }
QDate firstOf(const QDate& d) { return QDate(d.year(), d.month(), 1); }

}  // namespace

// ---- A month ----

MonthCalendar::MonthCalendar(QWidget* parent) : QWidget(parent), m_today(QDate::currentDate())
{
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_current = m_today;
    m_month = firstOf(m_today);
    setAccessibleName(QStringLiteral("Calendar"));
}

QSize MonthCalendar::sizeHint() const { return {7 * kCellW, kHead + 6 * kCellH}; }

QDate MonthCalendar::firstShown() const { return m_month.addDays(-(m_month.dayOfWeek() % 7)); }

QRect MonthCalendar::rectOf(const QDate& d) const
{
    const qint64 n = firstShown().daysTo(d);
    if (n < 0 || n >= 42) return {};
    const int col = int(n % 7), row = int(n / 7), left = width() * col / 7, right = width() * (col + 1) / 7;
    return QRect(left, kHead + row * kCellH, right - left, kCellH).adjusted(2, 1, -2, -1);
}

QDate MonthCalendar::dayAt(const QPoint& p) const
{
    if (p.y() < kHead || p.x() < 0 || p.x() >= width() || p.y() >= kHead + 6 * kCellH) return {};
    return firstShown().addDays((p.y() - kHead) / kCellH * 7 + p.x() * 7 / qMax(1, width()));
}

void MonthCalendar::look()
{
    const QList<QDate> l = m_repeat.between(firstShown(), firstShown().addDays(41));
    m_marked = QSet<QDate>(l.cbegin(), l.cend());
    speak();
    update();
}

void MonthCalendar::setRepeat(const Repeat& r)
{
    m_repeat = r;
    look();
}

void MonthCalendar::setMonth(const QDate& anyDay)
{
    if (!anyDay.isValid() || firstOf(anyDay) == m_month) return;
    m_month = firstOf(anyDay);
    // The keys go on from the same day of the other month.
    if (firstOf(m_current) != m_month) m_current = QDate(m_month.year(), m_month.month(), qMin(m_current.day(), m_month.daysInMonth()));
    m_hot = {};
    look();
    emit monthChanged();
}

void MonthCalendar::setToday(const QDate& d)
{
    m_today = m_current = d;
    m_month = firstOf(d);
    look();
}

void MonthCalendar::setLeast(const QDate& d)
{
    m_least = d;
    update();
}

QString MonthCalendar::textOf(const QDate& d) const
{
    QStringList l{Repeat::longDay(d)};
    if (d == m_today) l << QStringLiteral("today");
    if (d == m_repeat.start) l << QStringLiteral("the first day");
    if (d == m_repeat.end) l << QStringLiteral("the last day");
    if (m_marked.contains(d)) l << QStringLiteral("on the schedule");
    return l.join(QStringLiteral(", "));
}

void MonthCalendar::speak() { setAccessibleDescription(textOf(m_current)); }

void MonthCalendar::go(const QDate& d)
{
    if (!d.isValid()) return;
    m_current = d;
    setMonth(d);
    speak();
    update();
}

void MonthCalendar::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor text = themed("text"), muted = themed("muted"), accent = themed("accent"), card = themed("card");
    p.setPen(muted);
    for (int i = 0; i < 7; ++i) {
        const int left = width() * i / 7, right = width() * (i + 1) / 7;
        p.drawText(QRect(left, 0, right - left, kHead - 4), Qt::AlignCenter, english().dayName(i == 0 ? 7 : i, QLocale::NarrowFormat));
    }
    const QDate first = firstShown();
    for (int i = 0; i < 42; ++i) {
        const QDate d = first.addDays(i);
        const QRect r = rectOf(d);
        const bool on = m_marked.contains(d), start = d == m_repeat.start, inside = firstOf(d) == m_month;
        const QRectF box = QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5);
        QColor ink = inside ? text : guideparts::mix(muted, card, 0.6);
        p.setPen(Qt::NoPen);
        if (on) {
            p.setBrush(start ? accent : inside ? chosenFill() : guideparts::mix(accent, card, 0.18));
            p.drawRoundedRect(box, 5, 5);
            if (start) ink = themed("accent_text");
            else if (!inside) ink = muted;
        } else if (d == m_hot && canPick(d)) {
            p.setBrush(guideparts::mix(text, card, 0.10));
            p.drawRoundedRect(box, 5, 5);
        }
        if (!canPick(d)) ink = guideparts::mix(muted, card, 0.45);
        // The first and the last day when the schedule doesn't land on them, and where the keys are.
        const bool keys = hasFocus() && d == m_current;
        if (keys || ((start || d == m_repeat.end) && !(on && start))) {
            p.setPen(QPen(keys && on && start ? text : accent, keys ? 2 : 1));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(keys ? box.adjusted(0.5, 0.5, -0.5, -0.5) : box, 5, 5);
        }
        QFont f = font();
        f.setBold((on && start) || d == m_today);
        p.setFont(f);
        p.setPen(ink);
        p.drawText(r, Qt::AlignCenter, QString::number(d.day()));
        if (d == m_today) {
            p.setPen(Qt::NoPen);
            p.setBrush(on && start ? ink : accent);
            p.drawEllipse(QPointF(r.center().x() + 0.5, r.bottom() - 3.5), 1.6, 1.6);
        }
    }
}

void MonthCalendar::mousePressEvent(QMouseEvent* e)
{
    const QDate d = dayAt(e->position().toPoint());
    if (e->button() != Qt::LeftButton || !d.isValid() || !canPick(d)) return;
    m_current = d;
    emit picked(d);
    speak();
    update();
}

void MonthCalendar::mouseMoveEvent(QMouseEvent* e)
{
    const QDate d = dayAt(e->position().toPoint());
    if (d == m_hot) return;
    m_hot = d;
    setCursor(d.isValid() && canPick(d) ? Qt::PointingHandCursor : Qt::ArrowCursor);
    update();
}

void MonthCalendar::leaveEvent(QEvent*)
{
    m_hot = {};
    update();
}

void MonthCalendar::keyPressEvent(QKeyEvent* e)
{
    const bool back = layoutDirection() == Qt::RightToLeft;
    switch (e->key()) {
    case Qt::Key_Left: return go(m_current.addDays(back ? 1 : -1));
    case Qt::Key_Right: return go(m_current.addDays(back ? -1 : 1));
    case Qt::Key_Up: return go(m_current.addDays(-7));
    case Qt::Key_Down: return go(m_current.addDays(7));
    case Qt::Key_PageUp: return go(m_current.addMonths(-1));
    case Qt::Key_PageDown: return go(m_current.addMonths(1));
    case Qt::Key_Home: return go(m_month);
    case Qt::Key_End: return go(m_month.addDays(m_month.daysInMonth() - 1));
    case Qt::Key_Space:
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (canPick(m_current)) emit picked(m_current);
        speak();
        return;
    default: QWidget::keyPressEvent(e);
    }
}

void MonthCalendar::focusInEvent(QFocusEvent* e)
{
    QWidget::focusInEvent(e);
    update();
}

void MonthCalendar::focusOutEvent(QFocusEvent* e)
{
    QWidget::focusOutEvent(e);
    update();
}

bool MonthCalendar::event(QEvent* e)
{
    if (e->type() == QEvent::ToolTip) {
        auto* h = static_cast<QHelpEvent*>(e);
        const QDate d = dayAt(h->pos());
        if (d.isValid()) QToolTip::showText(h->globalPos(), canPick(d) ? textOf(d) : QStringLiteral("It's before the first day."), this, rectOf(d));
        else QToolTip::hideText();
        return true;
    }
    return QWidget::event(e);
}

// ---- A day of the week ----

DayButton::DayButton(int dayOfWeek, QWidget* parent) : QAbstractButton(parent)
{
    setCheckable(true);
    setText(english().dayName(dayOfWeek, QLocale::NarrowFormat));
    const QString name = english().dayName(dayOfWeek, QLocale::LongFormat);
    setAccessibleName(name);
    setToolTip(name);
    setFocusPolicy(Qt::TabFocus);                             // (after a click the frame of the focus looks like half a choice)
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QSize DayButton::sizeHint() const { return {32, fontMetrics().height() + 14}; }

void DayButton::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor accent = themed("accent"), input = themed("input");
    p.setBrush(isChecked() ? chosenFill() : underMouse() ? guideparts::mix(themed("text"), input, 0.08) : input);
    p.setPen(QPen(isChecked() || hasFocus() ? accent : themed("border"), hasFocus() ? 2 : 1));
    const qreal in = hasFocus() ? 1 : 0.5;
    p.drawRoundedRect(QRectF(rect()).adjusted(in, in, -in, -in), 5, 5);
    p.setPen(themed("text"));
    p.drawText(rect(), Qt::AlignCenter, text());
}

// ---- The dialog ----

RepeatDialog::RepeatDialog(const Repeat& from, const QString& after, QWidget* parent, const QDateTime& now)
    : AskDialog(QStringLiteral("Custom Schedule"), QStringLiteral("Save"), parent), m_r(from), m_now(now), m_after(after)
{
    if (!m_r.isValid()) {
        m_r = {};
        m_r.start = now.date();
        m_r.days = Repeat::bit(now.date().dayOfWeek());
    }
    auto* both = new QHBoxLayout;
    both->setSpacing(24);
    auto* side = new QVBoxLayout;
    auto* form = new QGridLayout;
    form->setHorizontalSpacing(14);
    form->setVerticalSpacing(9);
    form->setColumnStretch(1, 1);
    const auto row = [form](int at, const QString& name, QWidget* field) {
        auto* l = new QLabel(name);
        l->setBuddy(field);
        field->setAccessibleName(name);
        form->addWidget(l, at, 0);
        form->addWidget(field, at, 1);
        return l;
    };
    const auto box = [](const QString& tip) {
        auto* b = new RuleCombo;
        b->setToolTip(tip);
        b->setMaxVisibleItems(12);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        return b;
    };
    m_every = box(QStringLiteral("How often it comes. For a day of the month, choose that day as the first one."));
    row(0, QStringLiteral("Repeat"), m_every);
    m_days = new QWidget;
    auto* h = new QHBoxLayout(m_days);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(6);
    for (const int d : {7, 1, 2, 3, 4, 5, 6}) {
        auto* b = new DayButton(d);
        b->setChecked(m_r.days & Repeat::bit(d));
        h->addWidget(b);
        m_day << b;
        connect(b, &QAbstractButton::toggled, this, [this, d](bool on) {
            m_r.days = on ? m_r.days | Repeat::bit(d) : m_r.days & ~Repeat::bit(d);
            showAll();
        });
    }
    m_daysName = row(1, QStringLiteral("On"), m_days);
    m_days->setAccessibleName(QStringLiteral("Days of the Week"));
    m_time = box(QStringLiteral("The time of day, by this PC's clock."));
    row(2, QStringLiteral("Time"), m_time);
    QList<QTime> times;
    for (int i = 0; i < 48; ++i) times << QTime(i / 2, i % 2 * 30);
    if (!times.contains(m_r.at)) times << m_r.at;                       // (one from elsewhere)
    std::sort(times.begin(), times.end());
    for (const QTime& t : std::as_const(times)) m_time->add(core::cron::clock(t.hour(), t.minute()), t);
    m_time->choose(m_r.at);
    m_start = box(QStringLiteral("The first day it may land on. A click on a day in the calendar chooses it, too."));
    row(3, QStringLiteral("Starting"), m_start);
    m_end = box(QStringLiteral("The last day it may land on."));
    row(4, QStringLiteral("Ending"), m_end);
    side->addLayout(form);
    side->addSpacing(8);
    m_next = new QLabel;
    m_next->setObjectName(QStringLiteral("muted"));
    m_next->setTextFormat(Qt::PlainText);
    m_next->setWordWrap(true);
    m_next->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_next->setFixedHeight(m_next->fontMetrics().lineSpacing() * 4);    // (nothing moves when the sentence is another one)
    side->addWidget(m_next);
    side->addStretch(1);
    both->addLayout(side, 5);

    auto* right = new QVBoxLayout;
    right->setSpacing(6);
    auto* head = new QHBoxLayout;
    auto* back = new IconButton(QStringLiteral("<path d='M14.5 6l-6 6 6 6'/>"));
    auto* on = new IconButton(QStringLiteral("<path d='M9.5 6l6 6-6 6'/>"));
    back->setToolTip(QStringLiteral("The month before"));
    back->setAccessibleName(QStringLiteral("Previous Month"));
    on->setToolTip(QStringLiteral("The month after"));
    on->setAccessibleName(QStringLiteral("Next Month"));
    for (IconButton* b : {back, on}) b->setFocusPolicy(Qt::TabFocus);
    m_month = new QLabel;
    m_month->setAlignment(Qt::AlignCenter);
    QFont f = m_month->font();
    f.setBold(true);
    m_month->setFont(f);
    head->addWidget(back);
    head->addWidget(m_month, 1);
    head->addWidget(on);
    right->addLayout(head);
    m_calendar = new MonthCalendar;
    m_calendar->setToday(now.date());
    m_calendar->setMonth(m_r.start >= now.date() ? m_r.start : now.date());
    right->addWidget(m_calendar);
    m_hint = new QLabel;
    m_hint->setObjectName(QStringLiteral("muted"));
    m_hint->setAlignment(Qt::AlignCenter);
    right->addWidget(m_hint);
    right->addStretch(1);
    both->addLayout(right, 4);
    body()->addLayout(both);

    connect(back, &QAbstractButton::clicked, this, [this] { m_calendar->setMonth(m_calendar->month().addMonths(-1)); });
    connect(on, &QAbstractButton::clicked, this, [this] { m_calendar->setMonth(m_calendar->month().addMonths(1)); });
    connect(m_calendar, &MonthCalendar::monthChanged, this, &RepeatDialog::showAll);
    connect(m_calendar, &MonthCalendar::picked, this, [this](const QDate& d) {
        if (!m_pickEnd) return pickStart(d);
        m_r.end = d;
        pickEnd(false);
    });
    connect(m_every, &QComboBox::activated, this, [this] {
        const int k = m_every->currentData().toInt();
        m_r.every = Repeat::Every(k / 10);
        m_r.step = k % 10;
        if (m_r.every == Repeat::Week && m_r.days == 0) m_day.at(m_r.start.dayOfWeek() % 7)->setChecked(true);
        showAll();
    });
    connect(m_time, &QComboBox::activated, this, [this] {
        m_r.at = m_time->currentData().toTime();
        showAll();
    });
    connect(m_start, &QComboBox::activated, this, [this] {
        const QDate d = m_start->currentData().toDate();
        pickStart(d);
        m_calendar->setMonth(d);
    });
    connect(m_end, &QComboBox::activated, this, [this] {
        if (m_end->currentData().toString() == kPick) return pickEnd(true);
        m_r.end = m_end->currentData().toDate();
        pickEnd(false);
    });
    showAll();
    setMinimumWidth(720);
}

void RepeatDialog::pickStart(const QDate& d)
{
    // Once a week on the start's own day: the day goes along. With several days chosen they stay.
    if (m_r.every == Repeat::Week && m_r.days == Repeat::bit(m_r.start.dayOfWeek()) && d.dayOfWeek() != m_r.start.dayOfWeek()) {
        m_r.days = Repeat::bit(d.dayOfWeek());
        for (int i = 0; i < 7; ++i) {
            const QSignalBlocker quiet(m_day.at(i));
            m_day.at(i)->setChecked(i == d.dayOfWeek() % 7);
        }
    }
    m_r.start = d;
    showAll();
}

void RepeatDialog::pickEnd(bool on)
{
    m_pickEnd = on;
    m_calendar->setLeast(on ? m_r.start : QDate());
    if (on) m_calendar->setFocus();
    showAll();
}

void RepeatDialog::fillRepeat()
{
    const QSignalBlocker quiet(m_every);
    m_every->clear();
    const auto add = [this](Repeat::Every e, int step) {
        Repeat r = m_r;
        r.every = e;
        r.step = step;
        m_every->add(r.everyText(), int(e) * 10 + step);
    };
    for (int i = 1; i <= 3; ++i) add(Repeat::Day, i);
    for (int i = 1; i <= 4; ++i) add(Repeat::Week, i);
    add(Repeat::Month, 1);
    // "On the Fourth Friday", and "on the Last Friday" where that's the same day now and another one in other months.
    const int nth = (m_r.start.day() - 1) / 7 + 1;
    const bool last = m_r.start.day() + 7 > m_r.start.daysInMonth();
    if (nth < 5) add(Repeat::MonthWeekday, 1);
    if (last) add(Repeat::MonthLast, 1);
    // The choice goes along with the start: the fifth Friday is the last one, and what isn't the last any more is the third.
    if (m_r.every == Repeat::MonthWeekday && nth == 5) m_r.every = Repeat::MonthLast;
    if (m_r.every == Repeat::MonthLast && !last) m_r.every = Repeat::MonthWeekday;
    m_every->choose(int(m_r.every) * 10 + m_r.step);
}

void RepeatDialog::fillStart()
{
    const QSignalBlocker quiet(m_start);
    m_start->clear();
    const QDate today = m_now.date();
    QMap<QDate, QString> days{{today, QStringLiteral("Today")}, {today.addDays(1), QStringLiteral("Tomorrow")}};
    const auto more = [&days](const QDate& d, const QString& about) { if (!days.contains(d)) days.insert(d, about); };
    more(today.addDays(8 - today.dayOfWeek()), QStringLiteral("Next Monday"));
    more(firstOf(today).addMonths(1), QStringLiteral("Next Month"));
    more(m_r.start, {});
    for (auto it = days.cbegin(); it != days.cend(); ++it) m_start->add(Repeat::longDay(it.key()), it.key(), it.value());
    m_start->choose(m_r.start);
}

void RepeatDialog::fillEnd()
{
    const QSignalBlocker quiet(m_end);
    m_end->clear();
    m_end->add(QStringLiteral("Never"), QDate());
    const QDate from = qMax(m_r.start, m_now.date());
    QMap<QDate, QString> days{{from.addMonths(1), QStringLiteral("After 1 Month")}, {from.addMonths(3), QStringLiteral("After 3 Months")},
                              {from.addMonths(6), QStringLiteral("After 6 Months")}, {from.addYears(1), QStringLiteral("After 1 Year")}};
    if (m_r.end.isValid() && !days.contains(m_r.end)) days.insert(m_r.end, {});
    for (auto it = days.cbegin(); it != days.cend(); ++it) m_end->add(Repeat::longDay(it.key()), it.key(), it.value());
    m_end->add(QStringLiteral("Choose in the Calendar…"), kPick);
    const QSignalBlocker too(m_end);
    m_end->setCurrentIndex(m_pickEnd ? m_end->count() - 1 : m_r.end.isValid() ? m_end->findData(m_r.end) : 0);
}

void RepeatDialog::showAll()
{
    fillRepeat();
    fillStart();
    fillEnd();
    const bool weeks = m_r.every == Repeat::Week;
    m_days->setVisible(weeks);
    m_daysName->setVisible(weeks);
    m_calendar->setRepeat(m_r);
    m_month->setText(english().toString(m_calendar->month(), QStringLiteral("MMMM yyyy")));
    m_hint->setText(m_pickEnd ? QStringLiteral("Click the last day.") : QStringLiteral("Click a day to start on it."));
    const QString no = m_pickEnd ? QStringLiteral("Choose the last day in the calendar first.") : m_r.problem(m_now);
    m_next->setText(no.isEmpty() ? QStringLiteral("Next: %1. %2").arg(Repeat::longMoment(m_r.next(m_now), m_now.date()), m_after) : no);
    setReady(no.isEmpty(), no);
}

// ---- Behind a drop-down ----

CustomWhen::CustomWhen(QComboBox* box, const QString& after) : QObject(box), m_box(box), m_after(after)
{
    m_when = box->itemData(0).toString();
    // A long schedule mustn't make the drop-down wider than its place.
    box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    box->setMinimumContentsLength(16);
    box->setProperty("tip", box->toolTip());
    fill();
    connect(box, &QComboBox::activated, this, &CustomWhen::chosen);
}

void CustomWhen::show(const QString& when, const Repeat& r)
{
    m_r = r;
    m_when = when == key() && !r.isValid() ? m_box->itemData(0).toString() : when;
    fill();
}

void CustomWhen::fill()
{
    const QSignalBlocker quiet(m_box);
    for (const QString& k : {key(), QStringLiteral("change")})
        if (const int i = m_box->findData(k); i >= 0) m_box->removeItem(i);
    m_box->addItem(m_r.isValid() ? m_r.label() : QStringLiteral("Custom Schedule…"), key());
    if (m_r.isValid()) m_box->addItem(QStringLiteral("Change Custom Schedule…"), QStringLiteral("change"));
    m_box->setCurrentIndex(qMax(0, m_box->findData(m_when)));
    const QString tip = m_box->property("tip").toString();
    m_box->setToolTip(m_when == key() ? m_r.label() + QStringLiteral(".\n") + tip : tip);
}

void CustomWhen::chosen()
{
    const QString k = m_box->currentData().toString();
    if (k == QLatin1String("change") || (k == key() && !m_r.isValid())) return ask();
    if (k == m_when) return;
    m_when = k;
    if (k == key()) m_r.chosen = QDateTime::currentDateTime();
    fill();
    emit picked(m_when, m_r);
}

void CustomWhen::ask()
{
    fill();                                                             // as it was, until it's saved
    auto* d = new RepeatDialog(m_r, m_after, m_box->window());
    d->setAttribute(Qt::WA_DeleteOnClose);
    connect(d, &QDialog::accepted, this, [this, d] {
        Repeat r = d->repeat();
        if (m_when == key() && r.sameTimes(m_r)) return;
        r.chosen = QDateTime::currentDateTime();
        m_r = r;
        m_when = key();
        fill();
        emit picked(m_when, m_r);
    });
    d->open();
}
