#include "SchedulerDialogs.h"

#include "Asks.h"
#include "CommandDialogs.h"
#include "Fields.h"
#include "FileIcons.h"
#include "FilesChrome.h"
#include "MenuHelp.h"
#include "PathCombo.h"
#include "SchedulerParts.h"
#include "Themes.h"
#include "core/Commands.h"
#include "core/MediaFolders.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

using core::commands::Command;
namespace cmds = core::commands;
namespace cron = core::cron;

namespace scheddialogs {

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }

const QList<int>& steps(const QString& every)
{
    static const QList<int> minutes{1, 2, 3, 5, 10, 15, 20, 30}, hours{1, 2, 3, 4, 6, 8, 12};
    return every == QLatin1String("hours") ? hours : minutes;
}

QFont mono(const QWidget* w)
{
    QFont f(themes::fixedFamily());
    f.setPointSizeF(w->font().pointSizeF());
    return f;
}

void choose(QComboBox* b, int value, const std::function<QString(int)>& text)
{
    int i = b->findData(value);
    if (i < 0) {                                                  // "3:07", as it stands in the table
        i = 0;
        while (i < b->count() && b->itemData(i).toInt() < value) ++i;
        b->insertItem(i, text(value), value);
    }
    b->setCurrentIndex(i);
}

QString twoDigits(int n) { return QString::number(n).rightJustified(2, QLatin1Char('0')); }

}  // namespace

QString fieldsOf(const When& w)
{
    const QString at = q("%1 %2").arg(w.minute).arg(w.hour);
    if (w.every == QLatin1String("minutes")) return w.step == 1 ? q("* * * * *") : q("*/%1 * * * *").arg(w.step);
    if (w.every == QLatin1String("hours")) return w.step == 1 ? q("%1 * * * *").arg(w.minute) : q("%1 */%2 * * *").arg(w.minute).arg(w.step);
    if (w.every == QLatin1String("weekdays")) return at + q(" * * 1-5");
    if (w.every == QLatin1String("week")) return at + q(" * * %1").arg(w.weekday);
    if (w.every == QLatin1String("month")) return at + q(" %1 * *").arg(w.day);
    if (w.every == QLatin1String("once")) return at + q(" %1 %2 *").arg(w.day).arg(w.month);
    if (w.every == QLatin1String("start")) return q("@reboot");
    if (w.every == QLatin1String("custom")) return w.custom.simplified();
    return at + q(" * * *");
}

When whenOf(const QString& fields, const QDate& once)
{
    When w;
    const QString s = fields.simplified();
    if (s == QLatin1String("@reboot")) {
        w.every = q("start");
        return w;
    }
    const QStringList f = s.split(QLatin1Char(' '));
    if (f.size() == 5) {
        // Read as each of them, and it is the one that writes the same again.
        const auto number = [](const QString& t) { return QString(t).remove(q("*/")).toInt(); };
        const int min = number(f.at(0)), h = number(f.at(1));
        for (const char* every : {"minutes", "hours", "day", "weekdays", "week", "month", "once"}) {
            When t;
            t.every = q(every);
            if (t.every == QLatin1String("once") && !once.isValid()) continue;
            if (t.every == QLatin1String("minutes")) t.step = f.at(0) == QLatin1String("*") ? 1 : min;
            else t.minute = min;
            if (t.every == QLatin1String("hours")) t.step = f.at(1) == QLatin1String("*") ? 1 : h;
            else if (t.every != QLatin1String("minutes")) t.hour = h;
            if (t.every == QLatin1String("week")) t.weekday = number(f.at(4)) % 7;
            if (t.every == QLatin1String("month") || t.every == QLatin1String("once")) t.day = number(f.at(2));
            if (t.every == QLatin1String("once")) t.month = number(f.at(3));
            if ((t.every == QLatin1String("minutes") || t.every == QLatin1String("hours")) && !steps(t.every).contains(t.step)) continue;
            if (fieldsOf(t) == s && cron::parse(s).isValid()) return t;
        }
    }
    w.every = q("custom");
    w.custom = s;
    return w;
}

QDate onceOf(const When& w, const QDateTime& now)
{
    for (int y = now.date().year(); y < now.date().year() + 9; ++y) {
        const QDate d(y, w.month, w.day);
        if (d.isValid() && QDateTime(d, QTime(w.hour, w.minute), now.timeZone()) > now) return d;
    }
    return {};
}

// ---------------------------------------------------------------------------------------------------------------
// A job

JobDialog::JobDialog(Scheduler& jobs, const QString& key, const Scheduler::Row* like, QWidget* parent)
    : AskDialog(key.isEmpty() ? q("New Job") : q("Edit Job"), key.isEmpty() ? q("Add Job") : q("Save"), parent), m_jobs(jobs), m_key(key)
{
    setObjectName(q("ask"));
    setAttribute(Qt::WA_DeleteOnClose);
    const Scheduler::Row* row = key.isEmpty() ? nullptr : jobs.row(key);
    if (row) m_job = row->job;
    m_line = row && !row->job.isOwn();
    m_asks = row && jobs.asksFirst(*row);
    // An id that neither a job there nor a saved command here has.
    m_id = row ? row->job.id : cmds::newId();
    while (!row && (jobs.row(m_id) || jobs.settings().savedCommands.find(m_id))) m_id = cmds::newId();
    confirm = [this](const QByteArray& was, const QByteArray& now, std::function<void(bool)> done) {
        commanddialogs::askLines(this, q("Change a Line of the Crontab"), q("Packrat didn't write this line. On %1 it is now, and will be:").arg(m_jobs.name()), was + "\n\n" + now,
                                 q("Every other line stays as it is, byte for byte. The crontab as it was before is kept there in ~/.local/share/packrat/crontab-before."), q("Change Line"), std::move(done));
    };

    QFormLayout* f = form();
    from = new PathCombo(30, nullptr, Qt::ElideRight);
    from->setAccessibleName(q("Start From"));
    from->addItem(q("An Empty Job"), QString());
    QList<QPair<QString, QString>> saved;
    for (const Command& c : jobs.settings().savedCommands.commands)
        if (cmds::blanks(c.line).isEmpty()) saved << qMakePair(q("Saved Command: %1").arg(c.name), c.id);
    if (!saved.isEmpty()) from->insertSeparator(from->count());
    for (const auto& [text, id] : std::as_const(saved)) from->addItem(text, q("saved/") + id);
    from->insertSeparator(from->count());
    const core::SshProfile* server = jobs.server();
    for (const cron::Example& e : cron::examples(server ? core::mediafolders::startFor(server->media(), q("movies")) : QString())) from->addItem(q("Example: %1").arg(e.name), q("example/") + e.name);
    from->setToolTip(q("What the fields below begin with. Saved commands that ask for a value aren't here: those go on a schedule in the Console."));
    from->setMaxVisibleItems(20);
    if (!row) f->addRow(q("Start From"), from);
    else from->setParent(this), from->hide();

    name = new QLineEdit;
    name->setAccessibleName(q("Name"));
    f->addRow(q("Name"), name);

    // The command with what is to be said about it, its label beside the first line of the field.
    command = new QPlainTextEdit;
    command->setObjectName(q("jobCommand"));
    command->setAccessibleName(q("Command"));
    command->setTabChangesFocus(true);
    command->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    command->setFont(mono(this));
    command->setPlaceholderText(q("What the server runs: one line or several"));
    command->setFixedHeight(QFontMetrics(command->font()).lineSpacing() * 4 + 18);
    command->setToolTip(q("With several lines, the job ends at the first one that fails."));
    auto* besideCommand = new QLabel(q("Command"));
    besideCommand->setBuddy(command);
    auto* column = new QWidget;
    auto* cv = new QVBoxLayout(column);
    cv->setContentsMargins(0, 6, 0, 0);
    cv->addWidget(besideCommand);
    cv->addStretch(1);
    auto* under = new QVBoxLayout;
    under->setSpacing(4);
    hintLine = new QLabel;
    hintLine->setObjectName(q("muted"));
    hintLine->setTextFormat(Qt::PlainText);
    hintLine->setWordWrap(true);
    hintLine->setVisible(false);
    under->addWidget(command);
    under->addWidget(hintLine);
    f->addRow(column, under);

    // When: a drop-down, and beside it the others that it needs.
    runs = new QComboBox;
    runs->setAccessibleName(q("Runs"));
    for (const auto& [text, data] : {std::pair{"Every Few Minutes…", "minutes"}, {"Every Few Hours…", "hours"}, {"Every Day", "day"}, {"Monday to Friday", "weekdays"}, {"Every Week, on…", "week"}, {"Every Month, on Day…", "month"}, {"At Server Start", "start"}, {"Once, on a Date…", "once"}})
        runs->addItem(q(text), q(data));
    runs->insertSeparator(runs->count());
    runs->addItem(q("Custom (Cron Fields)…"), q("custom"));
    runs->setMaxVisibleItems(12);
    step = new QComboBox;
    step->setAccessibleName(q("How Often"));
    month = new QComboBox;
    month->setAccessibleName(q("Month"));
    const QLocale english(QLocale::English);
    for (int m = 1; m <= 12; ++m) month->addItem(english.monthName(m), m);
    day = new QComboBox;
    day->setAccessibleName(q("Day"));
    hour = new QComboBox;
    hour->setAccessibleName(q("Hour"));
    for (int h = 0; h < 24; ++h) hour->addItem(schedparts::hourText(h), h);
    minute = new QComboBox;
    minute->setAccessibleName(q("Minute"));
    for (int m = 0; m < 60; m += 5) minute->addItem(twoDigits(m), m);
    custom = new QLineEdit;
    custom->setAccessibleName(q("Cron Fields"));
    custom->setProperty("code", true);
    custom->setPlaceholderText(q("0 3 * * *"));
    custom->setToolTip(q("Five fields with a space between them: the minute, the hour, the day of the month, the month and the day of the week (0 is Sunday).\n"
                         "* is every one, 1-5 is from 1 to 5, 1,15 is both, */6 is every sixth."));
    for (QComboBox* b : {month, hour}) b->setMaxVisibleItems(12);
    day->setMaxVisibleItems(16);
    m_at = new QLabel(q("at"));
    m_past = new QLabel(q("at minute"));
    for (QLabel* l : {m_at, m_past}) l->setObjectName(q("muted"));
    auto* when = new QHBoxLayout;
    when->setSpacing(8);
    runs->setMinimumWidth(runs->sizeHint().width());
    for (QWidget* w : QList<QWidget*>{runs, step, month, day, m_at, m_past, hour, minute}) when->addWidget(w);
    when->addWidget(custom, 1);
    when->addStretch(0);
    f->addRow(q("Runs"), when);

    still = new QComboBox;
    still->setAccessibleName(q("If Still Running"));
    still->addItem(q("Skip the Next Start"), false);
    still->addItem(q("Start It Afterwards"), true);
    still->setToolTip(q("When its time comes while the run before is still going on."));
    tell = new QComboBox;
    tell->setAccessibleName(q("Tell Me"));
    tell->addItem(q("When It Fails"), q("fail"));
    tell->addItem(q("Every Time"), q("always"));
    tell->addItem(q("Never"), q("never"));
    tell->setToolTip(q("Packrat tells you the next time it looks at the server."));
    for (QComboBox* b : {still, tell}) b->setMinimumWidth(runs->sizeHint().width());
    const auto left = [](QWidget* w) {
        auto* h = new QHBoxLayout;
        h->addWidget(w);
        h->addStretch(1);
        return h;
    };
    f->addRow(q("If Still Running"), left(still));
    f->addRow(q("Tell Me"), left(tell));
    if (m_line) {
        menus::setAvailable(name, false, q("The name is the comment right above the line, or the line itself. It stays as it is."));
        for (QComboBox* b : {still, tell}) menus::setAvailable(b, false, q("Only for jobs that Packrat added: this line is run by cron alone, which doesn't keep how it went."));
    }

    // The list that has to be made first
    first = new QFrame;
    first->setObjectName(q("vpnFrame"));
    auto* fv = new QVBoxLayout(first);
    fv->setContentsMargins(14, 11, 14, 12);
    fv->setSpacing(8);
    m_firstText = new QLabel;
    m_firstText->setWordWrap(true);
    m_firstText->setTextFormat(Qt::PlainText);
    auto* line1 = new QHBoxLayout;
    line1->setSpacing(8);
    line1->addWidget(schedparts::codeBox(&m_firstLine), 1);
    copyFirst = new QPushButton(q("Copy"));
    copyFirst->setAutoDefault(false);
    copyFirst->setToolTip(q("Copies the line, to be pasted into a session of the Console."));
    line1->addWidget(copyFirst, 0, Qt::AlignTop);
    fv->addWidget(m_firstText);
    fv->addLayout(line1);
    first->hide();
    copyFirst->setMinimumWidth(copyFirst->fontMetrics().horizontalAdvance(q("Copied")) + 30);
    connect(copyFirst, &QPushButton::clicked, this, [this] {
        QApplication::clipboard()->setText(m_firstLine->text());
        copyFirst->setText(q("Copied"));
        QTimer::singleShot(1600, copyFirst, [this] { copyFirst->setText(q("Copy")); });
    });
    body()->addWidget(first);

    // What comes of it
    auto* box = new QFrame;
    box->setObjectName(q("vpnFrame"));
    auto* g = new QGridLayout(box);
    g->setContentsMargins(14, 11, 14, 12);
    g->setHorizontalSpacing(14);
    g->setVerticalSpacing(7);
    next = new QLabel;                                            // (all of it: what custom fields mean is said here)
    next->setTextFormat(Qt::PlainText);
    next->setWordWrap(true);
    line = new ElideLabel;
    line->setObjectName(q("guideCommand"));
    others = new ElideLabel;
    int r = 0;
    for (const auto& [text, label] : {std::pair{"Next Runs", next}, {"New Line", line}, {"Other Lines", others}}) {
        auto* l = new QLabel(q(text));
        l->setObjectName(q("muted"));
        g->addWidget(l, r, 0, label == next ? Qt::AlignTop : Qt::Alignment());
        label->setSizePolicy(QSizePolicy::Ignored, label->sizePolicy().verticalPolicy());      // the window stays as wide as it is
        g->addWidget(label, r++, 1);
    }
    g->setColumnStretch(1, 1);
    body()->addSpacing(2);
    body()->addWidget(box);
    note = new QLabel;
    note->setTextFormat(Qt::PlainText);
    note->setWordWrap(true);
    body()->addWidget(note);

    tryIt = new QPushButton(q("Try It Once…"));
    tryIt->setAutoDefault(false);
    tryIt->setToolTip(q("Runs the command on the server now and shows what it writes. A command that may change something is asked about first. The crontab isn't touched."));
    foot()->setSpacing(8);
    foot()->insertWidget(0, tryIt);
    connect(tryIt, &QPushButton::clicked, this, &JobDialog::tryOnce);

    // What is in the fields at first
    if (const Scheduler::Row* of = row ? row : like) {
        name->setText(row ? of->job.name : q("%1, Copy").arg(of->job.name));
        command->setPlainText(of->job.command);
        setWhen(whenOf(of->job.atStart ? q("@reboot") : of->job.when, of->job.once));
        still->setCurrentIndex(of->job.after ? 1 : 0);
        tell->setCurrentIndex(qMax(0, tell->findData(of->tell)));
    } else {
        setWhen(When());
    }
    if (m_line && !cron::canRewrite(m_job)) command->setReadOnly(true), command->setToolTip(q("It has letters that can't be shown here, so only its time can be changed."));
    if (m_line) command->setToolTip(q("One line, as it stands in the crontab. A % has a \\ before it there."));

    connect(from, &QComboBox::activated, this, [this](int i) { start(from->itemData(i)); });
    connect(runs, &QComboBox::activated, this, [this] {
        if (custom->isHidden() && runs->currentData().toString() == QLatin1String("custom") && !m_fields.startsWith(QLatin1Char('@'))) custom->setText(m_fields);   // as it was chosen so far
        placeWhen();
        refresh();
    });
    connect(month, &QComboBox::activated, this, [this] { placeWhen(); });
    for (QComboBox* b : {step, month, day, hour, minute, still, tell}) connect(b, &QComboBox::activated, this, &JobDialog::refresh);
    connect(custom, &QLineEdit::textChanged, this, &JobDialog::refresh);
    connect(name, &QLineEdit::textChanged, this, &JobDialog::refresh);
    connect(command, &QPlainTextEdit::textChanged, this, [this] {
        refresh();
        checkSoon();
    });
    m_checkTimer.setSingleShot(true);
    m_checkTimer.setInterval(700);
    connect(&m_checkTimer, &QTimer::timeout, this, &JobDialog::check);
    connect(&m_jobs, &Scheduler::changed, this, &JobDialog::refresh);
    setWork([this](Tailnet::Done done) { keep(std::move(done)); });
    setBusyText(q("Saving…"));
    setFoot({});
    setMinimumWidth(740);
    refresh();
    checkSoon();
}

When JobDialog::when() const
{
    When w;
    w.every = runs->currentData().toString();
    w.step = step->currentData().toInt();
    w.hour = hour->currentData().toInt();
    w.minute = minute->currentData().toInt();
    w.month = month->currentData().toInt();
    if (w.every == QLatin1String("week")) w.weekday = day->currentData().toInt();
    else w.day = day->currentData().toInt();
    w.custom = custom->text();
    return w;
}

void JobDialog::setWhen(const When& w)
{
    runs->setCurrentIndex(qMax(0, runs->findData(w.every)));
    month->setCurrentIndex(month->findData(w.month));
    placeWhen();
    choose(hour, w.hour, [](int h) { return twoDigits(h); });
    choose(minute, w.minute, twoDigits);
    if (const int i = step->findData(w.step); i >= 0) step->setCurrentIndex(i);
    if (const int i = day->findData(w.every == QLatin1String("week") ? w.weekday : w.day); i >= 0) day->setCurrentIndex(i);
    custom->setText(w.every == QLatin1String("custom") ? w.custom : fieldsOf(w).startsWith(QLatin1Char('@')) ? q("0 3 * * *") : fieldsOf(w));
}

// Only what this kind of time needs is there.
void JobDialog::placeWhen()
{
    const QString every = runs->currentData().toString();
    const auto is = [&every](std::initializer_list<const char*> l) { return std::any_of(l.begin(), l.end(), [&every](const char* one) { return every == QLatin1String(one); }); };
    if (is({"minutes", "hours"}) && step->property("of").toString() != every) {
        step->clear();
        for (const int n : steps(every)) step->addItem(every == QLatin1String("hours") ? (n == 1 ? q("Every Hour") : q("Every %1 Hours").arg(n)) : n == 1 ? q("Every Minute") : q("Every %1 Minutes").arg(n), n);
        step->setCurrentIndex(every == QLatin1String("hours") ? 0 : step->findData(5));
        step->setProperty("of", every);
    }
    const int days = is({"week"}) ? 7 : is({"once"}) ? QDate(2028, qMax(1, month->currentData().toInt()), 1).daysInMonth() : 31;
    const QString kind = q("%1/%2").arg(is({"week"}) ? q("week") : is({"once"}) ? q("once") : q("month")).arg(days);
    if (is({"week", "month", "once"}) && day->property("of").toString() != kind) {
        const int was = day->currentData().toInt();
        const bool same = day->property("of").toString().section(QLatin1Char('/'), 0, 0) == kind.section(QLatin1Char('/'), 0, 0);
        day->clear();
        if (is({"week"}))
            for (int d = 1; d <= 7; ++d) day->addItem(QLocale(QLocale::English).dayName(d), d % 7);
        else
            for (int d = 1; d <= days; ++d) day->addItem(is({"month"}) ? cron::ordinal(d) : QString::number(d), d);
        if (same) day->setCurrentIndex(qMax(0, day->findData(qMin(was, days))));
        day->setProperty("of", kind);
        if (is({"once"}) && !same) {                              // tomorrow, until another day is chosen
            const QDate t = m_jobs.now().date().addDays(1);
            month->setCurrentIndex(month->findData(t.month()));
            placeWhen();
            day->setCurrentIndex(qMax(0, day->findData(t.day())));
        }
    }
    step->setVisible(is({"minutes", "hours"}));
    month->setVisible(is({"once"}));
    day->setVisible(is({"week", "month", "once"}));
    m_at->setVisible(is({"day", "weekdays", "week", "month", "once"}));
    hour->setVisible(m_at->isVisibleTo(this));
    m_past->setVisible(is({"hours"}));
    minute->setVisible(hour->isVisibleTo(this) || is({"hours"}));
    custom->setVisible(is({"custom"}));
}

// A saved command, an example, or nothing.
void JobDialog::start(const QVariant& what)
{
    const QString s = what.toString();
    if (s == m_start && !s.isEmpty()) return;
    m_start = s;
    first->hide();
    const QSignalBlocker a(name), b(command), c(custom);
    hintLine->clear();
    if (s.startsWith(QLatin1String("saved/"))) {
        if (const Command* saved = m_jobs.settings().savedCommands.find(s.mid(6))) {
            name->setText(saved->name);
            command->setPlainText(saved->line);
        }
    } else if (s.startsWith(QLatin1String("example/"))) {
        const core::SshProfile* server = m_jobs.server();
        for (const cron::Example& e : cron::examples(server ? core::mediafolders::startFor(server->media(), q("movies")) : QString())) {
            if (e.name != s.mid(8)) continue;
            name->setText(e.name);
            command->setPlainText(e.command);
            setWhen(whenOf(e.when));
            if (e.first.isEmpty()) {
                hintLine->setText(e.note);
            } else {
                m_firstText->setText(e.note);
                m_firstLine->setText(e.first);
                first->show();
            }
        }
    } else {
        name->clear();
        command->clear();
        setWhen(When());
    }
    hintLine->setVisible(!hintLine->text().isEmpty());
    name->setCursorPosition(0);
    refresh();
    checkSoon();
}

Scheduler::Draft JobDialog::draft() const
{
    Scheduler::Draft d;
    d.id = m_id;
    d.name = name->text().simplified();
    d.command = command->toPlainText();
    while (d.command.endsWith(QLatin1Char('\n')) || d.command.endsWith(QLatin1Char(' '))) d.command.chop(1);
    const When w = when();
    d.when = fieldsOf(w);
    if (w.every == QLatin1String("once")) d.once = onceOf(w, m_jobs.now());
    if (w.every != QLatin1String("custom") || cron::parse(d.when).isValid()) d.when = d.when.simplified();
    d.after = still->currentData().toBool();
    d.tell = tell->currentData().toString();
    return d;
}

void JobDialog::refresh()
{
    const Scheduler::Draft d = draft();
    const bool start = d.when == QLatin1String("@reboot");
    m_fields = d.when;
    const cron::When w = start ? cron::When() : cron::parse(d.when);
    // The next three, on the server's clock.
    cron::Job j = m_job;
    j.on = true;
    j.done = false;
    j.atStart = start;
    j.when = d.when;
    j.time = w;
    j.once = d.once;
    const QDateTime now = m_jobs.now();
    QString text, no;
    if (start) {
        text = q("At the next start of the server");
    } else if (!w.isValid()) {
        text = QString(QChar(0x2013));
        no = d.when.isEmpty() ? q("There are no cron fields yet.") : w.problem;
    } else if (d.once.isValid()) {
        text = cron::longMoment(QDateTime(d.once, QTime(hour->currentData().toInt(), minute->currentData().toInt()), now.timeZone()), now);
    } else {
        QStringList l;
        for (const QDateTime& t : cron::nextRuns(j, now, m_jobs.zone(), 3)) l << cron::longMoment(t, now);
        text = l.join(q(", "));
        if (l.isEmpty()) no = q("There is no such day, so it never runs.");
        if (runs->currentData().toString() == QLatin1String("custom") && !l.isEmpty()) text = cron::words(w) + q(": ") + text;
    }
    next->setText(text);
    next->setToolTip(now.offsetFromUtc() != QDateTime::currentDateTime().offsetFromUtc() && !m_jobs.sample() ? q("%1\n%2").arg(text, schedparts::clockTip(now)) : text);

    // The line, and what becomes of the others.
    const QByteArray table = m_jobs.table();
    const QByteArray now1 = m_line ? cron::lineFor(m_job, d.when, d.command) : cron::callFor(m_id, d.when);
    line->setText(no.isEmpty() ? QString::fromUtf8(now1) : QString(QChar(0x2013)));
    line->setToolTip(!no.isEmpty() ? QString() : m_line ? QString::fromUtf8(now1) : q("%1\n%2").arg(QString::fromUtf8(cron::commentFor(m_id, d.name, cron::oneLine(d.command))), QString::fromUtf8(now1)));
    const int n = m_key.isEmpty() ? cron::otherLines(table, m_id) : cron::otherLines(table, m_job);
    others->setText(n <= 0 ? q("There is nothing else in the crontab") : n == 1 ? q("The line already in the crontab stays as it is") : q("The %1 lines already in the crontab stay as they are").arg(n));

    // What keeps it from being a job, or is worth a look.
    QString problem = cron::commandProblem(d.command);
    if (m_line && problem.isEmpty() && d.command.contains(QLatin1Char('\n'))) problem = q("A line of the crontab is one line. Several go into a job of Packrat's: New Job….");
    if (const QString why = m_jobs.whyNoChange(); !why.isEmpty() && !m_jobs.looking()) no = why;
    if (no.isEmpty() && d.name.isEmpty()) no = q("It has no name yet.");
    if (no.isEmpty() && !problem.isEmpty()) no = problem;
    QString said = m_key.isEmpty() || m_job.on ? q("The server itself runs the job. Nothing has to stay open on this PC or on the phone.") : q("The job is switched off and stays so. It runs again once its box in the list is ticked."), tone;
    if (!problem.isEmpty() && !d.command.trimmed().isEmpty()) said = problem, tone = q("warn");
    else if (!w.isValid() && !start && !d.when.isEmpty()) said = w.problem, tone = q("warn");
    else if (!m_check.sudo.isEmpty()) said = q("“%1” asks for a password there, and nobody is there to type it. The job fails until sudo runs it without one.").arg(q("sudo ") + m_check.sudo), tone = q("warn");
    else if (!m_check.missing.isEmpty()) said = q("The server doesn't find “%1” the way it runs jobs. With its whole path it would.").arg(m_check.missing.join(q("”, “"))), tone = q("warn");
    else if (!m_jobs.cronRuns()) said = q("Cron isn't running on %1 now, so nothing starts the job.").arg(m_jobs.name()), tone = q("warn");
    else if (runs->currentData().toString() == QLatin1String("month") && day->currentData().toInt() > 28) said = q("In a month without a %1 it doesn't run.").arg(cron::ordinal(day->currentData().toInt())), tone = q("warn");
    else if (m_jobs.hasName(d.name, m_key)) said = q("There is another job named “%1”.").arg(d.name), tone = q("warn");
    if (note->text() != said || note->property("tone").toString() != tone) fields::say(note, said, tone);
    setReady(no.isEmpty(), no);
    const QString noTry = m_line ? q("Run Now runs the line as cron does. Save it first.") : !problem.isEmpty() ? problem : m_jobs.whyNoChange();
    menus::setAvailable(tryIt, noTry.isEmpty(), noTry);
}

void JobDialog::checkSoon() { m_checkTimer.start(); }

void JobDialog::check()
{
    const QString text = cron::forCheck(draft().command);
    if (text == m_checked || m_jobs.sample()) return;
    m_checked = text;
    m_check = {};
    if (text.isEmpty() || !m_jobs.whyNoChange().isEmpty()) return refresh();
    m_jobs.host().check(m_jobs.name(), text, [self = QPointer<JobDialog>(this), text](const cron::Check& c, const QString&) {
        if (!self || self->m_checked != text) return;
        self->m_check = c;
        self->refresh();
    });
}

void JobDialog::tryOnce()
{
    const Scheduler::Draft d = draft();
    if (!cmds::onlyReads(cron::forCheck(d.command)) &&
        !asks::sure(this, {q("Run this on %1 now?").arg(m_jobs.name()), q("The whole command runs once, as the job would, and may change something there. The crontab isn't touched."), q("Run It"), false, q("Try It Once")}))
        return;
    auto* t = new TryDialog(m_jobs, d.name.isEmpty() ? q("New Job") : d.name, {d.command, false, {}}, this);
    t->open();
}

void JobDialog::keep(Tailnet::Done done)
{
    const Scheduler::Draft d = draft();
    const auto end = [self = QPointer<JobDialog>(this), d, done](const QString& problem) {
        if (self && problem.isEmpty()) emit self->kept(d.name);
        done(problem.isEmpty(), problem);
    };
    if (m_key.isEmpty()) return m_jobs.add(d, end);
    const QByteArray was = m_line ? cron::lineFor(m_job, m_job.atStart ? q("@reboot") : m_job.when, m_job.command) : QByteArray(), now = m_line ? cron::lineFor(m_job, d.when, d.command) : QByteArray();
    if (!m_line || !m_asks || was == now) return m_jobs.edit(m_key, d, end);
    confirm(was, now, [self = QPointer<JobDialog>(this), d, end, done](bool yes) {
        if (!self) return;
        if (!yes) return done(false, notWanted());
        if (const Scheduler::Row* r = self->m_jobs.row(self->m_key)) self->m_jobs.asked(*r);
        self->m_asks = false;
        self->m_jobs.edit(self->m_key, d, end);
    });
}

// ---------------------------------------------------------------------------------------------------------------
// A try

TryDialog::TryDialog(Scheduler& jobs, const QString& name, const cron::Content& content, QWidget* parent)
    : QDialog(parent), m_jobs(jobs), m_server(jobs.name()), m_id(cmds::newId()), m_file(cron::fileOf(content))
{
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName(q("textWindow"));
    setWindowTitle(q("%1, Tried Once").arg(name));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 16);
    v->setSpacing(10);
    state = new QLabel(q("Starting on %1…").arg(m_server));
    state->setObjectName(q("muted"));
    v->addWidget(state);
    text = new QPlainTextEdit;
    text->setReadOnly(true);
    text->setFont(mono(this));
    text->setPlaceholderText(q("It hasn't said anything yet."));
    v->addWidget(text, 1);
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    auto* what = new ElideLabel;
    what->setObjectName(q("muted"));
    what->setText(q("The last lines it writes. Nothing of the try is kept."));
    stop = new QPushButton(q("Stop"));
    stop->setAutoDefault(false);
    close = new QPushButton(q("Close"));
    close->setObjectName(q("primary"));
    close->setDefault(true);
    row->addWidget(what, 1);
    row->addWidget(stop);
    row->addWidget(close);
    v->addLayout(row);
    menus::setAvailable(stop, false, q("It hasn't started yet."));
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    connect(stop, &QPushButton::clicked, this, [this] {
        menus::setAvailable(stop, false, q("It is being stopped."));
        m_jobs.host().send(m_server, true, cron::stopCommand(m_id), true, [](bool, int, const QByteArray&, const QByteArray&, const QString&) {});
    });
    m_poll.setSingleShot(true);
    connect(&m_poll, &QTimer::timeout, this, &TryDialog::look);
    resize(720, 420);
    begin();
}

// Closed: what still runs is stopped, and its file and its results go.
TryDialog::~TryDialog()
{
    if (!m_placed) return;
    const QString id = m_id;
    if (!m_over) m_jobs.host().send(m_server, false, cron::stopCommand(id), true, [](bool, int, const QByteArray&, const QByteArray&, const QString&) {});
    m_jobs.host().send(m_server, false, cron::dropCommand(id), true, [](bool, int, const QByteArray&, const QByteArray&, const QString&) {});
}

void TryDialog::begin()
{
    const auto wrong = [this](const QString& why) {
        m_over = true;
        fields::say(state, why.isEmpty() ? q("The server didn't start it.") : why, q("err"));
        menus::setAvailable(stop, false, q("It isn't running."));
    };
    m_jobs.host().send(m_server, true, cron::placeCommand(m_id, m_file), true, [self = QPointer<TryDialog>(this), wrong](bool ran, int code, const QByteArray&, const QByteArray& err, const QString& error) {
        if (!self) return;
        if (!ran || code) return wrong(ran ? QString::fromUtf8(err).trimmed() : error);
        self->m_placed = true;
        self->m_jobs.host().send(self->m_server, true, cron::startCommand(self->m_id), true, [self, wrong](bool started, int exit, const QByteArray&, const QByteArray& said, const QString& why) {
            if (!self) return;
            if (!started || exit) return wrong(started ? QString::fromUtf8(said).trimmed() : why);
            menus::setAvailable(self->stop, true, {});
            self->m_poll.start(500);
        });
    });
}

void TryDialog::look()
{
    m_jobs.host().send(m_server, false, cron::runsCommand({m_id}), false, [self = QPointer<TryDialog>(this)](bool ran, int, const QByteArray& out, const QByteArray&, const QString&) {
        if (!self) return;
        const QList<cron::Run> runs = ran ? cron::parseRuns(out).value(self->m_id) : QList<cron::Run>();
        if (!runs.isEmpty()) self->show(runs.first());
        if (!self->m_over) self->m_poll.start(1200);
    });
}

void TryDialog::show(const cron::Run& r)
{
    if (text->toPlainText() != r.output) {
        text->setPlainText(r.output);
        text->moveCursor(QTextCursor::End);
    }
    if (r.now) return fields::say(state, q("It runs on %1, for %2 so far…").arg(m_server, schedparts::tookWords(qMax<qint64>(0, m_jobs.now().toSecsSinceEpoch() - r.start))));
    m_over = true;
    const cron::Result res = cron::resultOf(r);
    text->setPlaceholderText(q("It said nothing."));
    text->viewport()->update();
    fields::say(state, q("%1. It took %2.").arg(res.text, schedparts::tookWords(r.end - r.start)), res.tone == QLatin1String("ok") ? q("ok") : q("err"));
    menus::setAvailable(stop, false, q("It has ended."));
}

}  // namespace scheddialogs
