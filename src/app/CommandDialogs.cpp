#include "CommandDialogs.h"

#include "Asks.h"
#include "FilesChrome.h"
#include "Fields.h"
#include "FileIcons.h"
#include "MenuHelp.h"
#include "PathCombo.h"
#include "ReadOnly.h"
#include "Settings.h"
#include "Themes.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QFontDatabase>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QTableWidget>
#include <QTime>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

using core::commands::Command;
using core::commands::Kind;
using core::commands::Plan;
namespace cmds = core::commands;
namespace cron = core::cron;

namespace {

const QString kOther = QStringLiteral("\nother");             // no value can be this one

// The values used last, by server and name: the next time they are offered first.
QHash<QString, QString>& used()
{
    static QHash<QString, QString> l;
    return l;
}

// A button at the left of the window's row of buttons.
QPushButton* atLeft(AskDialog* d, const QString& text, int place)
{
    auto* foot = qobject_cast<QHBoxLayout*>(d->layout()->itemAt(d->layout()->count() - 1)->layout());
    auto* b = new QPushButton(text);
    b->setAutoDefault(false);
    foot->setSpacing(8);
    foot->insertWidget(place, b);
    return b;
}

void look(QPushButton* b, bool primary)
{
    const QString name = primary ? QStringLiteral("primary") : QString();
    if (b->objectName() == name) return;
    b->setObjectName(name);
    fields::repolish(b);
}

QColor tone(const QString& name)
{
    const themes::Theme t = themes::now() ? *themes::now() : themes::forChoice(QStringLiteral("dark"));
    return QColor(t.c(name));
}

// "4:30 AM", "16:30", "4.30": minutes since midnight; -1: none.
int timeTyped(const QString& typed)
{
    static const QRegularExpression at(QStringLiteral("^\\s*(\\d{1,2})(?:[:.h ](\\d{2}))?\\s*([ap])?\\.?m?\\.?\\s*$"), QRegularExpression::CaseInsensitiveOption);
    const auto m = at.match(typed);
    if (!m.hasMatch()) return -1;
    int h = m.captured(1).toInt();
    const int min = m.captured(2).toInt();
    const QString half = m.captured(3).toLower();
    if (!half.isEmpty()) {
        if (h < 1 || h > 12) return -1;
        h = h % 12 + (half == QLatin1String("p") ? 12 : 0);
    } else if (m.captured(2).isEmpty() && typed.contains(QLatin1Char('m'), Qt::CaseInsensitive)) {
        return -1;
    }
    return h < 24 && min < 60 ? h * 60 + min : -1;
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// The values in braces

ValueField::ValueField(const QString& name, const QString& start, QWidget* parent) : QWidget(parent), m_name(name), m_start(start), m_kind(cmds::kindOf(name))
{
    auto* h = new QHBoxLayout(this);
    h->setContentsMargins(0, 0, 0, 0);
    if (m_kind == Kind::Text) {
        m_field = new QLineEdit(start);
        m_field->setAccessibleName(name);
        h->addWidget(m_field);
        setFocusProxy(m_field);
        connect(m_field, &QLineEdit::textChanged, this, &ValueField::changed);
        return;
    }
    m_box = new PathCombo(20);
    m_box->setAccessibleName(name);
    h->addWidget(m_box);
    setFocusProxy(m_box);
    if (m_kind == Kind::Lines) {
        for (const int n : {50, 100, 200, 500, 1000}) add(QString::number(n), QStringLiteral("The Last %1").arg(QLocale(QLocale::English).toString(n)));
        m_box->addItem(QStringLiteral("Other…"), kOther);
        choose(start.isEmpty() ? QStringLiteral("200") : start);
    } else {
        m_box->setPlaceholderText(QStringLiteral("Looking…"));
        m_box->setEnabled(false);
        if (!start.isEmpty()) choose(start);
    }
    connect(m_box, &QComboBox::activated, this, [this] {
        if (m_box->currentData().toString() == kOther) return other();
        m_was = m_box->currentIndex();
        emit changed();
    });
}

QString ValueField::value() const
{
    if (m_field) return m_field->text();
    if (m_box->isEditable()) return m_box->currentText();
    return m_box->currentIndex() < 0 ? QString() : m_box->currentData().toString();
}

void ValueField::add(const QString& value, const QString& text)
{
    const int end = m_box->findData(kOther);
    m_box->insertItem(end < 0 ? m_box->count() : end, text, value);
}

void ValueField::choose(const QString& value)
{
    if (m_box->findData(value) < 0) add(value, m_kind == Kind::Lines ? QStringLiteral("The Last %1").arg(QLocale(QLocale::English).toString(value.toLongLong())) : value);
    m_box->setCurrentIndex(m_box->findData(value));
    m_was = m_box->currentIndex();
}

void ValueField::setKnown(const CommandHost::Known& k)
{
    if (!m_box || m_kind == Kind::Lines) return;
    const QString now = value();
    const auto all = k.all.value(m_kind);
    m_box->setEnabled(true);
    if (all.isEmpty()) {                                      // the server doesn't say: it is typed
        m_box->setEditable(true);
        m_box->setInsertPolicy(QComboBox::NoInsert);
        m_box->setEditText(now);
        m_box->lineEdit()->setPlaceholderText(QStringLiteral("Type It Here"));
        m_box->setToolTip(k.problem.isEmpty() ? QStringLiteral("The server didn't say which there are.") : k.problem);
        connect(m_box, &QComboBox::editTextChanged, this, &ValueField::changed);
        emit changed();
        return;
    }
    m_box->clear();
    for (const auto& one : all) m_box->addItem(one.text, one.value);
    m_box->insertSeparator(m_box->count());
    m_box->addItem(QStringLiteral("Other…"), kOther);
    if (!now.isEmpty()) {
        choose(now);
    } else {
        m_box->setCurrentIndex(0);
        m_was = 0;
    }
    emit changed();
}

void ValueField::other()
{
    QString typed;
    if (askOther) {
        typed = askOther();
    } else {
        const auto got = asks::name(window(), {m_name, m_name, m_was < 0 ? QString() : m_box->itemData(m_was).toString(), QStringLiteral("Use"), {}, false, false, [this](const QString& v) { return cmds::valueProblem(m_name, v); }});
        typed = got.value_or(QString());
    }
    if (typed.isEmpty() || !cmds::valueProblem(m_name, typed).isEmpty()) return m_box->setCurrentIndex(m_was);
    choose(typed);
    emit changed();
}

ValueFields::ValueFields(const QString& line, const QMap<QString, QString>& start, QFormLayout* form, QObject* parent) : QObject(parent), m_line(line)
{
    QStringList names = cmds::blanks(line);                   // how many lines comes after what they are of
    std::stable_partition(names.begin(), names.end(), [](const QString& n) { return cmds::kindOf(n) != Kind::Lines; });
    for (const QString& name : std::as_const(names)) {
        auto* f = new ValueField(name, start.value(name));
        all << f;
        form->addRow(name, f);
        connect(f, &ValueField::changed, this, &ValueFields::changed);
    }
}

QMap<QString, QString> ValueFields::values() const
{
    QMap<QString, QString> v;
    for (const ValueField* f : all) v.insert(f->name(), f->value());
    return v;
}

cmds::Filled ValueFields::filled() const
{
    for (const ValueField* f : all)
        if (const QString why = cmds::valueProblem(f->name(), f->value()); !why.isEmpty()) return {{}, why};
    return cmds::fill(m_line, values());
}

void ValueFields::setKnown(const CommandHost::Known& k)
{
    for (ValueField* f : std::as_const(all)) f->setKnown(k);
}

QFrame* commanddialogs::codeBox(QLabel** text)
{
    auto* box = new QFrame;
    box->setObjectName(QStringLiteral("guideCode"));
    auto* h = new QHBoxLayout(box);
    h->setContentsMargins(12, 9, 12, 9);
    auto* l = new QLabel;
    l->setObjectName(QStringLiteral("guideCommand"));
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    h->addWidget(l);
    *text = l;
    return box;
}

// ---------------------------------------------------------------------------------------------------------------
// Before it runs

FillDialog::FillDialog(const Command& c, const QString& server, CommandHost& host, QWidget* parent)
    : AskDialog(c.name, QStringLiteral("Run"), parent), m_c(c), m_server(server)
{
    QMap<QString, QString> start;
    for (const QString& b : cmds::blanks(c.line))
        if (const QString v = used().value(server + QLatin1Char('\n') + b); !v.isEmpty()) start.insert(b, v);
    m_values = new ValueFields(c.line, start, form(), this);
    body()->addSpacing(4);
    auto* what = new QVBoxLayout;
    what->setSpacing(6);
    auto* where = new QLabel(QStringLiteral("This runs on %1").arg(server));
    where->setObjectName(QStringLiteral("muted"));
    what->addWidget(where);
    what->addWidget(commanddialogs::codeBox(&m_line));
    body()->addLayout(what);
    body()->addSpacing(4);
    auto* tick = new QVBoxLayout;
    tick->setSpacing(2);
    m_ask = new QCheckBox(QStringLiteral("Ask Before Running"));
    m_ask->setToolTip(QStringLiteral("It is only typed into the session then, and runs when Enter is pressed there. Whether it is ticked at first is chosen under Edit…."));
    auto* why = new QLabel(QStringLiteral("It is on for every command that changes something."));
    why->setObjectName(QStringLiteral("muted"));
    why->setContentsMargins(26, 0, 0, 0);
    tick->addWidget(m_ask);
    tick->addWidget(why);
    body()->addLayout(tick);
    m_type = atLeft(this, QStringLiteral("Only Type It"), 0);
    connect(m_type, &QPushButton::clicked, this, [this] { take(false); });
    connect(this, &QDialog::accepted, this, [this] { take(true); });
    connect(m_ask, &QCheckBox::clicked, this, [this] {
        m_touched = true;
        refresh();
    });
    connect(m_values, &ValueFields::changed, this, &FillDialog::refresh);
    setMinimumWidth(500);
    refresh();
    host.know(server, [self = QPointer<FillDialog>(this)](const CommandHost::Known& k) {
        if (self) self->m_values->setKnown(k);
    });
}

QString FillDialog::line() const { return m_line->text(); }

void FillDialog::refresh()
{
    const cmds::Filled f = m_values->filled();
    // The braces stay in the line until there is something in them, so it can be read from the start.
    m_line->setText(f.problem.isEmpty() ? f.line : m_c.line);
    if (!m_touched) m_ask->setChecked(f.problem.isEmpty() ? cmds::asksNow(m_c, f.line) : m_c.asks);
    const bool ask = m_ask->isChecked(), ready = f.problem.isEmpty();
    setReady(ready && !ask, !ready ? f.problem : QStringLiteral("Ask Before Running is ticked: type it in, and press Enter in the session to run it."));
    menus::setAvailable(m_type, ready, f.problem);
    look(okButton(), !ask);
    look(m_type, ask);
    okButton()->setDefault(!ask);
    m_type->setDefault(ask);
}

void FillDialog::take(bool run)
{
    const cmds::Filled f = m_values->filled();
    if (!f.problem.isEmpty()) return;
    const QMap<QString, QString> v = m_values->values();
    for (auto i = v.cbegin(); i != v.cend(); ++i) used().insert(m_server + QLatin1Char('\n') + i.key(), i.value());
    emit ready(f.line, run && !m_ask->isChecked());
    if (!run) done(QDialog::Rejected);                        // (accepted means that it runs)
}

// ---------------------------------------------------------------------------------------------------------------
// The schedule

PlanDialog::PlanDialog(Settings& s, CommandHost& host, const QString& id, const QString& first, QWidget* parent)
    : AskDialog(QStringLiteral("%1, on a Schedule").arg(s.savedCommands.find(id) ? s.savedCommands.find(id)->name : QString()), QStringLiteral("Save"), parent), m_s(s), m_host(host), m_id(id)
{
    const Command c = command() ? *command() : Command();
    const Plan plan = c.plan.value_or(Plan());
    confirm = [this](const QString& title, const QString& text, const QByteArray& lines, const QString& more, const QString& ok, std::function<void(bool)> done) {
        commanddialogs::askLines(this, title, text, lines, more, ok, std::move(done));
    };
    if (!cmds::blanks(c.line).isEmpty()) {
        QMap<QString, QString> start = plan.values;
        for (const QString& b : cmds::blanks(c.line))
            if (const QString v = used().value(first + QLatin1Char('\n') + b); start.value(b).isEmpty() && !v.isEmpty()) start.insert(b, v);
        m_values = new ValueFields(c.line, start, form(), this);
        body()->addWidget(commanddialogs::codeBox(&m_code));
        body()->addSpacing(4);
        connect(m_values, &ValueFields::changed, this, &PlanDialog::refresh);
        connect(m_values, &ValueFields::changed, this, &PlanDialog::checkSoon);
    }
    auto* g = new QGridLayout;
    g->setHorizontalSpacing(14);
    g->setVerticalSpacing(8);
    const auto put = [g](int row, int column, const QString& label, QComboBox** box) {
        *box = new PathCombo(16);
        auto* l = new QLabel(label);
        l->setBuddy(*box);
        g->addWidget(l, row, column);
        g->addWidget(*box, row, column + 1);
    };
    put(0, 0, QStringLiteral("When"), &when);
    put(0, 3, QStringLiteral("At"), &at);
    put(1, 0, QStringLiteral("Server"), &server);
    put(1, 3, QStringLiteral("Tell"), &tell);
    g->setColumnStretch(1, 1);
    g->setColumnStretch(4, 1);
    g->setColumnMinimumWidth(2, 6);
    body()->addLayout(g);
    when->addItem(QStringLiteral("Every Hour"), QStringLiteral("hour"));
    when->addItem(QStringLiteral("Every Day"), QStringLiteral("day"));
    when->addItem(QStringLiteral("Every Weekday"), QStringLiteral("weekdays"));
    for (int d = 1; d <= 7; ++d) when->addItem(QStringLiteral("Every %1").arg(QLocale(QLocale::English).dayName(d)), QString::number(d % 7));
    when->addItem(QStringLiteral("On the 1st of Every Month"), QStringLiteral("month1"));
    when->addItem(QStringLiteral("On the 15th of Every Month"), QStringLiteral("month15"));
    when->addItem(QStringLiteral("Other…"), QStringLiteral("other"));
    when->setMaxVisibleItems(16);
    at->setMaxVisibleItems(16);
    tell->addItem(QStringLiteral("Only When It Fails"), QStringLiteral("fail"));
    tell->addItem(QStringLiteral("Every Time"), QStringLiteral("always"));
    tell->addItem(QStringLiteral("Never"), QStringLiteral("never"));
    tell->setToolTip(QStringLiteral("What Packrat tells you about a run, here in the Console, the next time it looks at the server."));
    tell->setCurrentIndex(qMax(0, tell->findData(plan.tell)));
    for (const core::SshProfile& p : std::as_const(s.servers)) server->addItem(p.name, p.name);
    ReadOnly::mark(server);
    const QString there = c.plan ? plan.server : first;
    if (server->findData(there) < 0 && !there.isEmpty()) server->addItem(there, there);
    server->setCurrentIndex(qMax(0, server->findData(there)));

    nextRun = new QLabel;
    nextRun->setObjectName(QStringLiteral("muted"));
    nextRun->setWordWrap(true);
    nextRun->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    nextRun->setMinimumHeight(nextRun->fontMetrics().lineSpacing() * 2 + 2);   // with what its clock is here: nothing moves
    body()->addWidget(nextRun);

    results = new QTableWidget(0, 3);
    results->setHorizontalHeaderLabels({QStringLiteral("Last Results"), QStringLiteral("Took"), QStringLiteral("Result")});
    for (int i = 0; i < 3; ++i) results->horizontalHeaderItem(i)->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    results->verticalHeader()->hide();
    results->verticalHeader()->setDefaultSectionSize(34);
    results->setShowGrid(false);
    results->setEditTriggers(QAbstractItemView::NoEditTriggers);
    results->setSelectionMode(QAbstractItemView::NoSelection);
    results->setFocusPolicy(Qt::NoFocus);
    results->setWordWrap(false);
    results->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    results->horizontalHeader()->setHighlightSections(false);
    results->horizontalHeader()->setSectionsClickable(false);
    results->horizontalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    results->horizontalHeader()->setStretchLastSection(true);
    results->setColumnWidth(0, results->fontMetrics().horizontalAdvance(QStringLiteral("Wednesday, September 30 at 12:30 AM")) + 24);
    results->setColumnWidth(1, results->fontMetrics().horizontalAdvance(cron::took(0)) + 24);
    results->setFixedHeight(34 * 3 + 36);
    body()->addWidget(results);

    note = new QLabel;
    note->setWordWrap(true);
    note->setTextFormat(Qt::PlainText);
    note->setProperty("tone", QStringLiteral("warn"));
    note->hide();
    body()->addWidget(note);

    output = atLeft(this, QStringLiteral("Show Output…"), 0);
    off = atLeft(this, QStringLiteral("Turn Off"), 1);
    connect(output, &QPushButton::clicked, this, [this] { emit outputWanted(m_id); });
    connect(off, &QPushButton::clicked, this, &PlanDialog::turnOff);

    const cron::Choice now = c.plan ? cron::choiceOf(plan.when) : cron::Choice{QStringLiteral("0"), 4, 0};
    if (now.every == QLatin1String("other")) m_other = plan.when;
    when->setCurrentIndex(qMax(0, when->findData(now.every)));
    m_lastWhen = now.every;
    fillAt();
    if (now.every != QLatin1String("other")) {
        const int m = now.every == QLatin1String("hour") ? now.minute : now.hour * 60 + now.minute;
        if (at->findData(m) < 0) at->insertItem(at->count() - 1, now.every == QLatin1String("hour") ? QStringLiteral("%1 Minutes Past").arg(m) : cron::clock(now.hour, now.minute), m);
        at->setCurrentIndex(at->findData(m));
    }
    connect(when, &QComboBox::activated, this, [this] {
        if (when->currentData().toString() != QLatin1String("other")) {
            m_lastWhen = when->currentData().toString();
            fillAt();
            return refresh();
        }
        commanddialogs::askWhen(this, m_lastWhen == QLatin1String("other") ? m_other : cron::fieldsOf(choice()), [this](const QString& f) {
            if (f.isEmpty()) {                                // given up: as it was
                when->setCurrentIndex(when->findData(m_lastWhen));
                return;
            }
            const cron::Choice c = cron::choiceOf(f);         // one of the usual ones after all
            m_other = c.every == QLatin1String("other") ? f : QString();
            m_lastWhen = c.every;
            when->setCurrentIndex(when->findData(c.every));
            fillAt();
            if (c.every != QLatin1String("other")) {
                const int m = c.every == QLatin1String("hour") ? c.minute : c.hour * 60 + c.minute;
                if (at->findData(m) < 0) at->insertItem(at->count() - 1, c.every == QLatin1String("hour") ? QStringLiteral("%1 Minutes Past").arg(m) : cron::clock(c.hour, c.minute), m);
                at->setCurrentIndex(at->findData(m));
            }
            refresh();
        });
    });
    connect(at, &QComboBox::activated, this, [this] {
        const bool hourly = m_lastWhen == QLatin1String("hour");
        if (at->currentData().toInt() >= 0) {
            m_lastAt[hourly] = at->currentData().toInt();
            return refresh();
        }
        const auto minute = [hourly](const QString& t) {
            if (!hourly) return timeTyped(t);
            bool ok = false;
            const int m = t.trimmed().toInt(&ok);
            return ok && m >= 0 && m < 60 ? m : -1;
        };
        const auto typed = asks::name(this, {hourly ? QStringLiteral("Minutes Past the Hour") : QStringLiteral("Another Time"), hourly ? QStringLiteral("Minutes, 0 to 59") : QStringLiteral("Time"), {}, QStringLiteral("Use"),
                                             hourly ? QString() : QStringLiteral("For example %1.").arg(cron::clock(6, 20)), false, false,
                                             [minute, hourly](const QString& t) { return minute(t) >= 0 ? QString() : hourly ? QStringLiteral("A number from 0 to 59.") : QStringLiteral("That isn't a time. %1 is one.").arg(cron::clock(6, 20)); }});
        const int m = typed ? minute(*typed) : -1;
        if (m >= 0) {
            if (at->findData(m) < 0) at->insertItem(at->count() - 1, hourly ? QStringLiteral("%1 Minutes Past").arg(m) : cron::clock(m / 60, m % 60), m);
            m_lastAt[hourly] = m;
        }
        at->setCurrentIndex(at->findData(m_lastAt[hourly]));
        refresh();
    });
    connect(server, &QComboBox::activated, this, [this] {
        m_checkedFor.clear();
        look(true);
    });
    connect(tell, &QComboBox::activated, this, &PlanDialog::refresh);
    connect(&host, &CommandHost::changed, this, [this](const QString& name) {
        if (name == server->currentData().toString()) showState();
    });
    connect(&ReadOnly::all(), &ReadOnly::changed, this, &PlanDialog::refresh);
    m_checkTimer.setSingleShot(true);
    m_checkTimer.setInterval(400);
    connect(&m_checkTimer, &QTimer::timeout, this, [this] {
        QString problem;
        const QString line = lineNow(&problem), name = server->currentData().toString();
        const CommandHost::State* st = m_host.state(name);
        if (!problem.isEmpty() || !st || !st->looked || !st->look.ok || m_checkedFor == name + QLatin1Char('\n') + line) return;
        m_checking = true;
        m_checkedFor = name + QLatin1Char('\n') + line;
        m_host.check(name, line, [self = QPointer<PlanDialog>(this), key = m_checkedFor](const cron::Check& c, const QString&) {
            if (!self || self->m_checkedFor != key) return;
            self->m_checking = false;
            self->m_check = c;
            self->refresh();
        });
    });
    setWork([this](Tailnet::Done done) { save(std::move(done)); });
    setBusyText(QStringLiteral("Saving…"));
    setMinimumWidth(660);
    showState();
    look(true);
}

Command* PlanDialog::command() const { return m_s.savedCommands.find(m_id); }

cron::Choice PlanDialog::choice() const
{
    cron::Choice c;
    c.every = m_lastWhen;
    const int m = qMax(0, at->currentData().toInt());
    if (c.every == QLatin1String("hour")) {
        c.minute = m;
    } else {
        c.hour = m / 60;
        c.minute = m % 60;
    }
    return c;
}

QString PlanDialog::fields() const { return m_lastWhen == QLatin1String("other") ? m_other : cron::fieldsOf(choice()); }

QString PlanDialog::lineNow(QString* problem) const
{
    const Command* c = command();
    if (!c) return {};
    const cmds::Filled f = m_values ? m_values->filled() : cmds::Filled{c->line, {}};
    if (problem) *problem = f.problem;
    return f.line;
}

void PlanDialog::fillAt()
{
    const bool hourly = m_lastWhen == QLatin1String("hour"), other = m_lastWhen == QLatin1String("other");
    const int keep = m_lastAt[hourly] >= 0 ? m_lastAt[hourly] : !hourly && at->count() && at->currentData().toInt() >= 0 && !at->property("hourly").toBool() ? at->currentData().toInt() : hourly ? 0 : 4 * 60;
    at->clear();
    at->setProperty("hourly", hourly);
    if (other) {
        at->addItem(QStringLiteral("See Below"), -1);
    } else if (hourly) {
        at->addItem(QStringLiteral("On the Hour"), 0);
        for (int m = 5; m < 60; m += 5) at->addItem(QStringLiteral("%1 Minutes Past").arg(m), m);
    } else {
        for (int m = 0; m < 24 * 60; m += 30) at->addItem(cron::clock(m / 60, m % 60), m);
    }
    if (!other) {
        at->addItem(QStringLiteral("Other…"), -1);
        if (at->findData(keep) < 0) at->insertItem(at->count() - 1, hourly ? QStringLiteral("%1 Minutes Past").arg(keep) : cron::clock(keep / 60, keep % 60), keep);
        at->setCurrentIndex(at->findData(keep));
        m_lastAt[hourly] = keep;
    }
    menus::setAvailable(at, !other, QStringLiteral("Other… under When has the time in it."));
}

void PlanDialog::look(bool ask)
{
    showState();
    m_host.look(server->currentData().toString(), ask);
    showState();
    if (m_values)
        m_host.know(server->currentData().toString(), [self = QPointer<PlanDialog>(this)](const CommandHost::Known& k) {
            if (self) self->m_values->setKnown(k);
        });
}

void PlanDialog::checkSoon() { m_checkTimer.start(); }

// The last runs, as the server has them.
void PlanDialog::showState()
{
    const CommandHost::State* st = m_host.state(server->currentData().toString());
    const QList<cron::Run> runs = st ? st->runs.value(m_id) : QList<cron::Run>();
    const QTimeZone zone = st ? cron::zoneOf(st->look) : QTimeZone::systemTimeZone();
    results->clearSpans();
    const bool otherClock = QDateTime::currentDateTime().offsetFromUtc() != QDateTime::currentDateTime(zone).offsetFromUtc();
    results->horizontalHeaderItem(0)->setText(otherClock ? QStringLiteral("Last Results, Server's Clock") : QStringLiteral("Last Results"));
    results->setRowCount(int(qMax<qsizetype>(runs.size(), 1)));
    if (runs.isEmpty()) {
        auto* none = new QTableWidgetItem(m_host.looking(server->currentData().toString()) ? QStringLiteral("Looking at the server…") : QStringLiteral("It hasn't run yet."));
        none->setForeground(tone(QStringLiteral("muted")));
        none->setFlags(Qt::ItemIsEnabled);
        results->setItem(0, 0, none);
        for (int c : {1, 2}) results->setItem(0, c, new QTableWidgetItem);
        results->setSpan(0, 0, 1, 3);
    }
    for (int r = 0; r < runs.size(); ++r) {
        const cron::Run& run = runs.at(r);
        const cron::Result res = cron::resultOf(run);
        auto* day = new QTableWidgetItem(cron::dayAndTime(QDateTime::fromSecsSinceEpoch(run.start, zone)));
        auto* took = new QTableWidgetItem(run.now || run.left || run.cut ? QStringLiteral("–") : cron::took(run.end - run.start));
        took->setForeground(tone(QStringLiteral("muted")));
        const QColor ink = tone(res.tone == QLatin1String("accent") ? QStringLiteral("text") : res.tone);
        auto* result = new QTableWidgetItem(res.text);
        result->setForeground(ink);
        result->setIcon(icons::icon(res.tone == QLatin1String("ok") ? QStringLiteral("check") : res.tone == QLatin1String("accent") ? QStringLiteral("clock") : QStringLiteral("alert"), ink, 16));
        result->setToolTip(res.text);
        int c = 0;
        for (QTableWidgetItem* it : {day, took, result}) {
            it->setFlags(Qt::ItemIsEnabled);
            results->setItem(r, c++, it);
        }
    }
    menus::setAvailable(output, !runs.isEmpty(), QStringLiteral("It hasn't run yet."));
    refresh();
    checkSoon();
}

void PlanDialog::refresh()
{
    const Command* c = command();
    if (!c) return;
    const QString name = server->currentData().toString();
    const CommandHost::State* st = m_host.state(name);
    const bool looking = m_host.looking(name), known = st && st->looked && st->look.ok, on = c->plan && c->plan->on;
    QString problem;
    const QString line = lineNow(&problem);
    if (m_code) m_code->setText(problem.isEmpty() ? line : c->line);
    const QString locked = ReadOnly::why(name);

    // When it runs next, on the server's clock and on this one.
    const cron::When w = cron::parse(fields());
    QString next = m_lastWhen == QLatin1String("other") ? cron::words(w) + QStringLiteral(". ") : QString();
    const QTimeZone zone = known ? cron::zoneOf(st->look) : QTimeZone::systemTimeZone();
    const QDateTime n = cron::next(w, QDateTime::currentDateTimeUtc(), zone);
    if (!n.isValid()) {
        next += QStringLiteral("There is no such day, so it never runs.");
    } else {
        next += QStringLiteral("Next run: %1").arg(cron::dayAndTime(n));
        const QDateTime here = n.toLocalTime();
        if (!known) next += looking ? QStringLiteral(". Looking at the server's clock…") : QStringLiteral(".");
        else if (here.offsetFromUtc() != n.offsetFromUtc()) next += QStringLiteral(" on the server's clock.\nOn this PC that is %1.").arg(cron::dayAndTime(here));
        else next += QLatin1Char('.');
    }
    nextRun->setText(next);

    // What keeps it from running there, or is worth a look.
    QString no, more;
    if (!problem.isEmpty()) no = problem;
    else if (!locked.isEmpty()) no = locked;
    else if (looking) no = QStringLiteral("Looking at the server's schedule…");
    else if (!st || !st->looked) no = st && !st->problem.isEmpty() ? QStringLiteral("%1 can't be reached: %2").arg(name, st->problem) : QStringLiteral("Not connected to %1.").arg(name);
    else if (st->look.none) no = QStringLiteral("%1 has no crontab, which runs commands at their times. Installing its package there brings it: “sudo apt install cron” on Debian and Ubuntu, “cronie” elsewhere.").arg(name);
    else if (!st->look.ok) no = st->look.problem;
    else if (!w.isValid()) no = w.problem;
    else if (!n.isValid()) no = QStringLiteral("There is no such day, so it never runs.");
    else if (const QString why = cmds::lineProblem(line); !why.isEmpty()) no = why;
    else if (!m_check.sudo.isEmpty()) no = QStringLiteral("“%1” asks for a password there, and on a schedule nobody is there to type it. It can go on the schedule once sudo runs it without one.").arg(QStringLiteral("sudo ") + m_check.sudo);
    if (no.isEmpty()) {
        const auto there = m_host.there(*c);
        const bool here = c->plan && c->plan->server == name;
        if (here && there == CommandHost::There::Gone) more = QStringLiteral("Its line isn't in the server's schedule any more: somebody took it out there. Save puts it back.");
        else if (here && there == CommandHost::There::Changed) more = QStringLiteral("Its line was changed on the server. Save makes it what is chosen here.");
        else if (here && there == CommandHost::There::StillThere) more = QStringLiteral("It is turned off here, but its line is still in the server's schedule.");
        else if (here && on && c->plan->line != line) more = QStringLiteral("The server still runs it as it was: %1. Save gives it the new line.").arg(c->plan->line);
        else if (const auto all = cron::entries(st->look.table); !c->plan && std::any_of(all.cbegin(), all.cend(), [c](const cron::Entry& e) { return e.id == c->id; }))
            more = QStringLiteral("%1 has this command on its schedule already, from another PC or from before. Save changes the lines it has there.").arg(name);
        else if (!m_check.missing.isEmpty()) more = QStringLiteral("The server doesn't find “%1” the way it runs commands on a schedule. With its whole path it would.").arg(m_check.missing.join(QStringLiteral("”, “")));
        else if (!st->look.running) more = QStringLiteral("Nothing seems to run the schedule on %1 now: its cron service is off.").arg(name);
    }
    const QString said = !no.isEmpty() && problem.isEmpty() && (!looking || !locked.isEmpty()) ? no : more;
    if (note->text() != said) {
        note->setText(said);
        note->setVisible(!said.isEmpty());                    // (the window grows by it: BaseStyle)
    }
    setReady(no.isEmpty(), no);
    menus::setAvailable(server, !c->plan || !on, QStringLiteral("Turn it off first, then it can go to another server."));
    const QString noOff = !c->plan ? QStringLiteral("It isn't on a schedule yet.") : !on && (!st || m_host.there(*c) != CommandHost::There::StillThere) ? QStringLiteral("It is off. Save turns it on again.") : !locked.isEmpty() ? locked : looking ? QStringLiteral("Looking at the server's schedule…") : QString();
    menus::setAvailable(off, noOff.isEmpty(), noOff);
}

void PlanDialog::save(std::function<void(bool, const QString&)> done)
{
    const QString name = server->currentData().toString(), when5 = fields(), line = lineNow(), told = tell->currentData().toString();
    const QMap<QString, QString> values = m_values ? m_values->values() : QMap<QString, QString>();
    // As the table is right now: what is asked about is what will be written.
    m_host.look(name, true, [self = QPointer<PlanDialog>(this), name, when5, line, told, values, done] {
        if (!self) return;
        const Command* c = self->command();
        const CommandHost::State* st = self->m_host.state(name);
        if (!c) return done(false, QStringLiteral("The command was removed in the meantime."));
        if (!st || !st->looked || !st->look.ok) return done(false, st && !st->problem.isEmpty() ? st->problem : QStringLiteral("The server's schedule couldn't be read."));
        const QByteArray comment = cron::commentFor(c->id, c->name, line), call = cron::callFor(c->id, when5), before = st->look.table, after = cron::with(before, c->id, comment, call);
        bool had = false;
        int others = 0;
        for (const cron::Entry& e : cron::entries(before)) had = had || e.id == c->id;
        for (const QByteArray& l : cron::without(before, c->id).split('\n'))
            if (!l.trimmed().isEmpty()) ++others;
        const auto keep = [self, name, when5, line, told, values, done] {
            Command* c = self->command();
            if (!c) return done(false, QStringLiteral("The command was removed in the meantime."));
            Plan p = c->plan.value_or(Plan());
            p.on = true;
            p.server = name;
            p.when = when5;
            p.tell = told;
            p.values = values;
            p.line = line;
            if (!p.told) p.told = QDateTime::currentSecsSinceEpoch();
            c->plan = p;
            emit self->saved();
            done(true, {});
        };
        const bool sameLine = c->plan && c->plan->line == line;
        if (after == before && sameLine) return keep();       // only whether it is told: nothing to write
        const core::SshProfile* p = self->m_host.profile(name);
        const QString user = p ? p->user : QString();
        self->confirm(had ? QStringLiteral("Change the Schedule") : QStringLiteral("Add to the Schedule"),
                      had ? QStringLiteral("On %1, these two lines take the place of the ones it has in the schedule (crontab) of %2:").arg(name, user)
                          : QStringLiteral("On %1, these two lines are added to the schedule (crontab) of %2:").arg(name, user),
                      comment + '\n' + call,
                      (others == 0 ? QStringLiteral("There is nothing else in it. ") : others == 1 ? QStringLiteral("The other line in it stays as it is. ") : QStringLiteral("The other %1 lines in it stay as they are. ").arg(others)) +
                          QStringLiteral("The command itself, its last ten results and the schedule as it was before are kept there in ~/.local/share/packrat."),
                      had ? QStringLiteral("Change Lines") : QStringLiteral("Add Lines"), [self, name, before, after, line, keep, done](bool yes) {
                          if (!self) return;
                          if (!yes) return done(false, notWanted());
                          self->m_host.write(name, {before, after, self->m_id, line, false}, [self, keep, done](const QString& problem) {
                              if (!self) return;
                              if (!problem.isEmpty()) return done(false, problem);
                              keep();
                          });
                      });
    });
}

// Its lines go out of the server's table; here it stays, to be turned on again.
void PlanDialog::turnOff()
{
    const QString name = server->currentData().toString();
    menus::setAvailable(off, false, QStringLiteral("Its lines are being taken out."));
    m_host.takeOut(name, m_id, false, [self = QPointer<PlanDialog>(this)](const QString& problem) {
        if (!self) return;
        self->hint(problem);
        if (Command* now = self->command(); now && now->plan && problem.isEmpty()) {
            now->plan->on = false;
            emit self->saved();
        }
        self->refresh();
    });
}

// ---------------------------------------------------------------------------------------------------------------
// What a run said

OutputDialog::OutputDialog(const QString& name, const QString& server, const QList<cron::Run>& runs, const QTimeZone& zone, QWidget* parent) : QDialog(parent)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName(QStringLiteral("textWindow"));
    setWindowTitle(QStringLiteral("%1, Its Output").arg(name));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 16);
    v->setSpacing(10);
    auto* top = new QHBoxLayout;
    top->setSpacing(12);
    const bool otherClock = QDateTime::currentDateTime().offsetFromUtc() != QDateTime::currentDateTime(zone).offsetFromUtc();
    top->addWidget(new QLabel(otherClock ? QStringLiteral("Run, Server's Clock") : QStringLiteral("Run")));
    which = new PathCombo(30);
    top->addWidget(which, 1);
    v->addLayout(top);
    for (const cron::Run& r : runs) {
        const cron::Result res = cron::resultOf(r);
        which->addItem(icons::icon(res.tone == QLatin1String("ok") ? QStringLiteral("check") : res.tone == QLatin1String("accent") ? QStringLiteral("clock") : QStringLiteral("alert"), tone(res.tone == QLatin1String("accent") ? QStringLiteral("text") : res.tone), 16),
                       QStringLiteral("%1: %2").arg(cron::dayAndTime(QDateTime::fromSecsSinceEpoch(r.start, zone)), res.text));
    }
    text = new QPlainTextEdit;
    text->setReadOnly(true);
    QFont f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    f.setPointSizeF(font().pointSizeF() + 0.5);
    text->setFont(f);
    v->addWidget(text, 1);
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    auto* where = new ElideLabel;
    where->setObjectName(QStringLiteral("muted"));
    where->setText(QStringLiteral("On %1. The last ten runs are kept, and the last lines of each.").arg(server));
    auto* copy = new QPushButton(QStringLiteral("Copy"));
    copy->setAutoDefault(false);
    auto* close = new QPushButton(QStringLiteral("Close"));
    close->setObjectName(QStringLiteral("primary"));
    close->setDefault(true);
    row->addWidget(where, 1);
    row->addWidget(copy);
    row->addWidget(close);
    v->addLayout(row);
    const auto showRun = [this, runs, copy](int i) {
        const cron::Run r = runs.value(i);
        text->setPlainText(r.output);
        text->setPlaceholderText(r.now ? QStringLiteral("It runs now, and hasn't said anything yet.") : r.left ? QStringLiteral("It wasn't started: the run before it was still going on.") : QStringLiteral("It said nothing."));
        text->moveCursor(QTextCursor::End);                   // how it ended is what one looks for
        copy->setEnabled(!r.output.isEmpty());
        copy->setToolTip(r.output.isEmpty() ? QStringLiteral("There is nothing to copy.") : QString());
    };
    connect(which, &QComboBox::currentIndexChanged, this, showRun);
    connect(copy, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(text->toPlainText()); });
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    showRun(0);
    resize(760, 520);
}

// ---------------------------------------------------------------------------------------------------------------
// Small windows

void commanddialogs::askWhen(QWidget* parent, const QString& now, std::function<void(const QString&)> done)
{
    auto* d = new AskDialog(QStringLiteral("Another Time"), QStringLiteral("Use"), parent);
    d->say(QStringLiteral("Five fields with a space between them: the minute, the hour, the day of the month, the month and the day of the week (0 is Sunday). "
                          "* is every one, 1-5 is from 1 to 5, 1,15 is both, */6 is every sixth."), true);
    auto* field = new QLineEdit(now);
    field->setAccessibleName(QStringLiteral("Cron Line"));
    field->setProperty("code", true);
    QLabel* line = d->over(QStringLiteral("Cron Line"), field);
    const auto show = [d, field, line] {
        const cron::When w = cron::parse(field->text());
        AskDialog::setHint(line, w.isValid() ? cron::words(w) + QLatin1Char('.') : w.problem, !w.isValid() && !field->text().trimmed().isEmpty());
        d->setReady(w.isValid(), w.problem);
    };
    QObject::connect(field, &QLineEdit::textChanged, d, show);
    QObject::connect(d, &QDialog::finished, d, [field, done](int r) { done(r == QDialog::Accepted ? cron::parse(field->text()).fields : QString()); });
    d->setMinimumWidth(480);
    show();
    d->open();
}

void commanddialogs::askLines(QWidget* parent, const QString& title, const QString& text, const QByteArray& lines, const QString& more, const QString& ok, std::function<void(bool)> done)
{
    auto* d = new AskDialog(title, ok, parent);
    d->say(text);
    QLabel* code = nullptr;
    d->body()->addWidget(codeBox(&code));
    code->setText(QString::fromUtf8(lines));
    code->setAccessibleName(QStringLiteral("Lines"));
    d->say(more, true);
    d->setMinimumWidth(640);
    QObject::connect(d, &QDialog::finished, d, [done](int r) { done(r == QDialog::Accepted); });
    d->open();
}

AskDialog* commanddialogs::edit(QWidget* parent, const Command& c, bool isNew, const QStringList& folders, std::function<void(const Command&)> done)
{
    auto* d = new AskDialog(isNew ? QStringLiteral("New Command") : QStringLiteral("Edit Command"), isNew ? QStringLiteral("Add") : QStringLiteral("Save"), parent);
    QFormLayout* f = d->form();
    auto* name = new QLineEdit(c.name);
    name->setObjectName(QStringLiteral("commandName"));
    f->addRow(QStringLiteral("Name"), name);
    auto* line = new QLineEdit(c.line);
    line->setObjectName(QStringLiteral("commandLine"));
    line->setProperty("code", true);
    line->setCursorPosition(0);
    auto* under = new QVBoxLayout;                           // the line with what is to be said about it, its label beside the field alone
    under->setSpacing(4);
    auto* lineLine = new QLabel;
    lineLine->setObjectName(QStringLiteral("muted"));
    lineLine->setWordWrap(true);
    lineLine->setTextFormat(Qt::PlainText);
    lineLine->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    lineLine->setMinimumHeight(lineLine->fontMetrics().lineSpacing() * 2 + 1);
    lineLine->setProperty("field", QVariant::fromValue<QObject*>(line));
    under->addWidget(line);
    under->addWidget(lineLine);
    auto* beside = new QLabel(QStringLiteral("Command"));
    beside->setBuddy(line);
    auto* besides = new QVBoxLayout;
    besides->setContentsMargins(0, 0, 0, 0);
    line->ensurePolished();
    beside->setFixedHeight(line->sizeHint().height());
    auto* column = new QWidget;
    column->setLayout(besides);
    besides->addWidget(beside);
    besides->addStretch(1);
    f->addRow(column, under);
    auto* folder = new PathCombo(20);
    folder->setObjectName(QStringLiteral("commandFolder"));
    for (const QString& one : folders) folder->addItem(one, one);
    folder->addItem(QStringLiteral("No Folder"), QString());
    folder->setCurrentIndex(folder->findData(c.folder));
    f->addRow(QStringLiteral("Folder"), folder);
    auto* tick = new QVBoxLayout;
    tick->setSpacing(2);
    auto* ask = new QCheckBox(QStringLiteral("Ask Before Running"));
    auto* why = new QLabel;
    why->setObjectName(QStringLiteral("muted"));
    why->setWordWrap(true);
    why->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    why->setContentsMargins(26, 0, 0, 0);
    why->setMinimumHeight(why->fontMetrics().lineSpacing() * 2 + 2);
    ask->setChecked(c.asks);
    tick->addWidget(ask);
    tick->addWidget(why);
    d->body()->addLayout(tick);
    // The guess goes along with the line until somebody ticks it by hand; a line that now changes something asks again.
    const auto byHand = std::make_shared<bool>(!isNew && c.asks == cmds::onlyReads(c.line));
    const auto was = std::make_shared<QString>(c.line);
    const auto show = [=] {
        const QString text = cmds::tidy(line->text()), title = name->text().trimmed();
        const QString problem = text.isEmpty() ? QString() : cmds::lineProblem(text);
        const QStringList blanks = cmds::blanks(text);
        AskDialog::setHint(lineLine, !problem.isEmpty() ? problem : blanks.isEmpty() ? QStringLiteral("What stands in braces is asked for each time: {Container}, {Drive}, {Lines}.")
                                                                                      : QStringLiteral("Asks each time for: %1.").arg(blanks.join(QStringLiteral(", "))), !problem.isEmpty());
        const bool reads = cmds::onlyReads(text);
        if (!*byHand && !text.isEmpty()) ask->setChecked(!reads);
        const bool warn = !ask->isChecked() && !reads && !text.isEmpty();
        fields::say(why, warn ? QStringLiteral("This may change something on the server, and one click will run it.")
                                : ask->isChecked() ? QStringLiteral("It is only typed into the session, and runs when Enter is pressed there. This is on for every command that changes something.")
                                                   : QStringLiteral("It runs on one click. This is on for every command that changes something."), warn ? QStringLiteral("warn") : QString());
        d->setReady(!title.isEmpty() && !text.isEmpty() && problem.isEmpty(), !problem.isEmpty() ? problem : title.isEmpty() ? QStringLiteral("It has no name yet.") : QStringLiteral("There is no command yet."));
    };
    QObject::connect(name, &QLineEdit::textChanged, d, show);
    QObject::connect(line, &QLineEdit::textChanged, d, [=](const QString& t) {
        const QString text = cmds::tidy(t);
        // Pasted with its prompt, or over several lines that belong together: as the one line it is.
        if (t.contains(QLatin1Char('\n')) && !text.contains(QLatin1Char('\n')) && text != t) return line->setText(text);
        if (*byHand && !ask->isChecked() && text != *was && !cmds::onlyReads(text)) *byHand = false;
        *was = text;
        show();
    });
    QObject::connect(ask, &QCheckBox::clicked, d, [=] {
        *byHand = true;
        show();
    });
    QObject::connect(d, &QDialog::accepted, d, [=] {
        Command now = c;
        now.name = name->text().trimmed();
        now.line = cmds::tidy(line->text());
        now.folder = folder->currentData().toString();
        now.asks = ask->isChecked();
        done(now);
    });
    d->setMinimumWidth(560);
    show();
    d->open();
    return d;
}
