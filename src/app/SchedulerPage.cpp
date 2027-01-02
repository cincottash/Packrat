#include "SchedulerPage.h"

#include "CardSnap.h"
#include "Asks.h"
#include "CommandDialogs.h"
#include "DashParts.h"
#include "Dashboard.h"
#include "Fields.h"
#include "FileIcons.h"
#include "FilesChrome.h"
#include "Jobs.h"
#include "ListTable.h"
#include "MenuHelp.h"
#include "Notice.h"
#include "PageTable.h"
#include "PathCombo.h"
#include "ReadOnly.h"
#include "SchedulerDialogs.h"
#include "SchedulerParts.h"
#include "SchedulerSample.h"
#include "ScrollArea.h"
#include "ServerDialog.h"
#include "Themes.h"
#include "core/CronJobs.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QVBoxLayout>

#include <algorithm>
#include <limits>
#include <utility>

namespace cron = core::cron;
using Row = Scheduler::Row;
using Stage = Scheduler::Stage;

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }

constexpr int kColumns = 240, kNarrow = 700;
constexpr int kOn = 0, kName = 1, kRuns = 2, kNext = 3, kLast = 4, kSource = 5;      // the list of jobs

QString sourceOf(const Row& r) { return r.here ? q("This PC") : r.job.isOwn() ? q("Packrat") : r.job.isLine() ? q("Crontab") : q("System"); }
QString tellText(const QString& tell) { return tell == QLatin1String("always") ? q("Every Time") : tell == QLatin1String("never") ? q("Never") : q("When It Fails"); }

QString nextText(const Row& r, const QDateTime& now)
{
    if (!r.job.problem.isEmpty()) return QString(QChar(0x2013));
    if (r.job.done) return q("Done");
    if (!r.job.on) return q("Switched off");
    if (r.job.atStart) return q("At the next start");
    return r.next.isValid() ? cron::shortMoment(r.here ? r.next.toLocalTime() : r.next, now) : q("Never");   // (what this PC does, by its own clock)
}

QString runOf(const Row& r) { return r.runs.isEmpty() ? QString() : r.job.id + QLatin1Char('\t') + QString::number(r.runs.first().start); }

QLabel* quiet(const QString& text)
{
    auto* l = new QLabel(text);
    l->setObjectName(q("muted"));
    return l;
}

}  // namespace

SchedulerPage::SchedulerPage(Settings& s, CommandHost& host, QWidget* parent) : Page(parent), m_s(s), m_jobs(new Scheduler(s, host, this))
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* body = new QWidget;
    auto* b = new QVBoxLayout(body);
    gaps::page(b);
    v->addWidget(body, 1);
    makeTop(b);
    m_notice = new Notice;
    b->addWidget(m_notice, 1);
    makeBoard();
    b->addWidget(m_board, 1);
    LineUp::with(this, {m_top});

    m_bottomBar = new QFrame;
    m_bottomBar->setObjectName(q("bottomBar"));
    auto* bb = new QHBoxLayout(m_bottomBar);
    bb->setContentsMargins(14, 10, 14, 10);
    bb->setSpacing(10);
    m_bottom = new ElideLabel;
    m_bottom->setObjectName(q("muted"));
    m_showIt = new QPushButton(q("Show It"));
    bb->addWidget(m_bottom, 1);
    bb->addWidget(m_showIt);
    v->addWidget(m_bottomBar);
    connect(m_showIt, &QPushButton::clicked, this, [this] {
        const auto failed = m_jobs->failedRows();
        if (failed.isEmpty()) return;
        const QString key = failed.first()->job.key;
        m_search->clear();
        if (!passes(*failed.first())) m_show->setCurrentIndex(m_show->findData(q("mine"))), fillJobs();
        choose(key);
        m_jobs->seen(key);
    });
    makeMenu();

    connect(m_jobs, &Scheduler::changed, this, [this] {
        showAll();
        emit statusChanged();
        emit badgeChanged();
    });
    connect(m_jobs, &Scheduler::told, this, [this](const QString& text, const QString& tone, const QString& key) {
        const Row* r = m_jobs->row(key);
        if (isVisible() && !QApplication::activeModalWidget()) return tell(text, tone, r ? q("Show Output…") : QString(), [this, key] { showOutput(key); });
        // Another page is open, or none: into the list of jobs, and told from there.
        Jobs::Job j;
        j.id = q("scheduler/") + key;
        j.page = this->key();
        j.icon = q("scheduler");
        j.title = r ? r->job.name : title();
        Jobs::it()->set(this, j);
        if (tone == QLatin1String("ok")) Jobs::it()->done(j.id, text, q("“%1” ran on the server").arg(j.title));
        else Jobs::it()->failed(j.id, text, q("“%1” failed on the server").arg(j.title));
    });
    m_minute.setInterval(30 * 1000);
    connect(&m_minute, &QTimer::timeout, this, [this] {
        if (isVisible() && !m_jobs->sample() && !QApplication::activeModalWidget()) showAll();
    });
    m_minute.start();
    serversChanged();
}

// ---------------------------------------------------------------------------------------------------------------
// The strip with the server

void SchedulerPage::makeTop(QVBoxLayout* b)
{
    m_top = new QFrame;
    m_top->setObjectName(q("card"));
    auto* h = new QHBoxLayout(m_top);
    h->setContentsMargins(14, 9, 10, 9);
    h->setSpacing(8);
    m_dot = new QLabel(q("●"));
    m_state = new QLabel;
    m_state->setObjectName(q("value"));
    m_about = new ElideLabel;
    m_about->setObjectName(q("muted"));
    m_servers = new PathCombo(14);
    m_servers->setAccessibleName(q("Server"));
    m_refresh = new QPushButton(q("Refresh"));
    m_refresh->setToolTip(q("Looks at the server again (F5)"));
    m_new = new QPushButton(q("New Job…"));
    m_new->setObjectName(q("primary"));
    h->addWidget(m_dot);
    h->addWidget(m_state);
    h->addWidget(m_about, 1);
    h->addWidget(m_servers);
    h->addWidget(m_refresh);
    h->addWidget(m_new);
    b->addWidget(m_top);
    connect(m_servers, &QComboBox::activated, this, [this] {
        m_key.clear();
        untell();
        m_jobs->chooseServer(m_servers->currentData().toString());
    });
    connect(m_refresh, &QPushButton::clicked, this, [this] { m_jobs->look(true); });
    connect(m_new, &QPushButton::clicked, this, [this] { newJob(); });
}

void SchedulerPage::showTop()
{
    const Stage at = m_jobs->stage();
    m_top->setVisible(at != Stage::NoServer);
    if (!m_jobs->sample()) {
        const QSignalBlocker quiet(m_servers);
        QStringList names, now;
        for (const core::SshProfile& p : std::as_const(m_s.servers)) names << p.name;
        for (int i = 0; i < m_servers->count(); ++i) now << m_servers->itemData(i).toString();
        if (names != now) {
            m_servers->clear();
            for (const QString& n : std::as_const(names)) m_servers->addItem(n, n);
            ReadOnly::mark(m_servers);
        }
        m_servers->setCurrentIndex(m_servers->findData(m_jobs->name()));
    }
    const QString locked = m_jobs->sample() ? QString() : ReadOnly::why(m_jobs->name());
    QString tone = at == Stage::Ready ? q("ok") : at == Stage::Connecting ? q("accent") : at == Stage::Away ? QString() : q("warn");
    QString about = at == Stage::Connecting ? q("Looking at its jobs…")
                    : at == Stage::Away     ? q("Not connected")
                    : at == Stage::NoCron   ? q("It has no cron, which starts the jobs")
                    : at == Stage::Refused  ? q("Its crontab can't be read")
                                            : q("Runs its jobs itself, also while this PC is off");
    QString tip;
    if (at == Stage::Ready && !m_jobs->cronRuns()) {
        tone = q("warn");
        about = q("Nothing starts these jobs now: cron isn't running there. “sudo systemctl enable --now cron” starts it");
        tip = q("On Fedora and Arch the service is called crond or cronie.");
    } else if (at == Stage::Ready && !locked.isEmpty()) {
        tone = q("warn");
        about = locked;
    }
    m_dot->setStyleSheet(tone.isEmpty() ? QString() : q("color: %1;").arg(dash::dot(palette(), tone).name()));
    m_state->setText(m_jobs->name());
    m_about->setText(about);
    if (!tip.isEmpty()) m_about->setToolTip(about + QLatin1Char('\n') + tip);
    const bool busy = at == Stage::Connecting || m_jobs->looking();
    menus::setAvailable(m_refresh, !busy, q("The server is being looked at."));
    const QString no = m_jobs->whyNoChange();
    menus::setAvailable(m_new, no.isEmpty(), no);
}

void SchedulerPage::showNotice()
{
    const Stage at = m_jobs->stage();
    const bool ready = at == Stage::Ready;
    m_notice->setVisible(!ready);
    m_board->setVisible(ready);
    m_bottomBar->setVisible(ready);
    if (ready) return;
    const QString name = m_jobs->name();
    const Notice::Button again{q("Look Again"), [this] { m_jobs->look(true); }};
    const Notice::Button guide{q("Show Me How"), [this] { emit guideWanted(q("scheduler")); }, q("The guide: jobs on a schedule, step by step")};
    if (at == Stage::NoCron) {
        m_notice->say(q("No Cron on %1").arg(name), q("Cron is the program that starts jobs at their times, and this server doesn't have it. On Debian and Ubuntu, this line in the Console installs it:\n\nsudo apt install cron\n\nOn Fedora and Arch its package is called cronie."),
                      {again, {q("Copy the Line"), [] { QApplication::clipboard()->setText(q("sudo apt install cron")); }}, guide});
        return;
    }
    if (at == Stage::Refused) {
        m_notice->say(q("The Crontab of %1 Can't Be Read").arg(name), q("The server said: %1\n\nWho may have a crontab stands there in the files /etc/cron.allow and /etc/cron.deny. Where there is a cron.allow, your name has to be in it; else it must not be in cron.deny.").arg(m_jobs->problem()), {again, guide});
        return;
    }
    Notice::Server n;
    n.server = m_jobs->server();
    n.connecting = at == Stage::Connecting;
    n.error = at == Stage::Away ? m_jobs->problem() : QString();
    n.firstTime = n.error == notTrusted();
    n.asksSecret = n.server && !n.error.isEmpty() && wantsSecret(*n.server, n.error);
    if (wasCancelled(n.error) || n.firstTime) n.error.clear();
    n.what = at == Stage::NoServer ? q("%1 shows what a server does automatically at set times, and adds jobs of your own: checking films for damage every night, copying a folder to a second drive, tidying up.").arg(title())
                                   : q("Connected, this shows what the server does automatically at set times. Your own jobs are added here too, and run also while this PC is off.");
    n.connectNow = [this] { m_jobs->look(true); };
    n.add = [this] { emit serversWanted(); };
    n.edit = [this] { emit serverEditWanted(m_jobs->name()); };
    n.guide = [this, at] { emit guideWanted(at == Stage::NoServer ? q("server") : q("scheduler")); };
    m_notice->sayServer(n);
}

// ---------------------------------------------------------------------------------------------------------------
// The cards

void SchedulerPage::makeBoard()
{
    m_board = new Dashboard(m_s, q("scheduler"));
    m_board->setProperty("thin", true);
    m_board->grid()->setFine(kColumns, kNarrow);
    m_board->grid()->setRowHeights(7.5 - DashGrid::kGap, 26 - DashGrid::kGap, 8);
    connect(m_board, &Dashboard::changed, this, [this] { m_jobs->save(); });
    m_timeHead = new schedparts::HeadLine;
    m_jobsHead = new schedparts::HeadLine;
    m_jobHead = new schedparts::HeadLine;
    m_timeline = new schedparts::Timeline;
    m_timeline->setEmptyText(q("Nothing runs in the next 24 hours"));
    connect(m_timeline, &schedparts::Timeline::chosen, this, [this](const QString& key) {
        if (const Row* r = m_jobs->row(key); r && !passes(*r)) {       // the system's: the list shows them only when it shows all
            const QSignalBlocker quiet(m_search);
            m_search->clear();
            if (!passes(*r)) {
                m_show->setCurrentIndex(m_show->findData(q("all")));
                m_s.schedulerShow = q("all");
            }
            fillJobs();
        }
        choose(key);
    });
    connect(m_timeline, &schedparts::Timeline::opened, this, [this](const QString& key) { edit(key); });

    m_board->add({.id = q("timeline"), .name = q("The Next 24 Hours"), .usual = QRect(0, 0, 240, 36), .least = QSize(90, 16),
                  .fill = [this](QVBoxLayout* b) { b->addWidget(new schedparts::WholeRows(dash::scrolled(m_timeline), m_timeline), 1); },
                  .tip = q("When each job runs, and how long it usually takes."), .low = 22, .folds = true, .beside = [this] { return m_timeHead; }});
    m_board->add({.id = q("jobs"), .name = q("Jobs"), .usual = QRect(0, 36, 164, 66), .least = QSize(80, 24), .fill = [this](QVBoxLayout* b) { makeJobs(b); },
                  .tip = q("Every job of the server. The box switches it."), .folds = true, .beside = [this] { return m_jobsHead; }});
    m_board->add({.id = q("job"), .name = q("The Chosen Job"), .usual = QRect(164, 36, 76, 66), .least = QSize(54, 24), .fill = [this](QVBoxLayout* b) { makeJob(b); },
                  .tip = q("What the chosen job does, and how its last runs went."), .folds = true, .beside = [this] { return m_jobHead; }});
    m_board->start();
    for (const QString& id : {q("timeline"), q("jobs"), q("job")})       // taken away: its parts are needed all the same
        if (!m_board->grid()->card(id)) {
            m_board->grid()->setShown(id, true);
            m_board->grid()->setShown(id, false);
        }
}

void SchedulerPage::makeJobs(QVBoxLayout* b)
{
    auto* bar = new QHBoxLayout;
    bar->setSpacing(8);
    m_search = new SearchBox;
    m_search->setPlaceholderText(q("Search the Jobs"));
    m_search->setClearButtonEnabled(true);
    m_search->setAccessibleName(q("Search the Jobs"));
    m_search->setMinimumWidth(90);
    m_search->installEventFilter(this);
    m_show = new PathCombo(21, nullptr, Qt::ElideRight);
    m_show->setAccessibleName(q("Show"));
    m_show->addItem(q("Show: My Jobs"), q("mine"));
    m_show->addItem(q("Show: Packrat's Jobs"), q("packrat"));
    m_show->addItem(q("Show: Failed Last Time"), q("failed"));
    m_show->addItem(q("Show: Switched Off"), q("off"));
    m_show->insertSeparator(m_show->count());
    m_show->addItem(q("Show: All Jobs"), q("all"));
    m_show->setToolTip(q("All Jobs has those of the server's system too, only to look at."));
    m_show->setCurrentIndex(qMax(0, m_show->findData(m_s.schedulerShow)));
    m_sort = new PathCombo(14, nullptr, Qt::ElideRight);
    m_sort->setAccessibleName(q("Sort"));
    m_sort->addItem(q("Sort: Next Run"), kNext);
    m_sort->addItem(q("Sort: Last Run"), kLast);
    m_sort->addItem(q("Sort: Name"), kName);
    m_sort->addItem(q("Sort: Runs"), kRuns);
    m_sort->addItem(q("Sort: Source"), kSource);
    m_sort->addItem(q("Sort: On or Off"), kOn);
    bar->addWidget(m_search, 1);
    bar->addWidget(m_show);
    bar->addWidget(m_sort);
    b->addLayout(bar);
    b->addSpacing(2);

    m_list = pagetable::table(this, {q("On"), q("Name"), q("Runs"), q("Next Run"), q("Last Run"), q("Source")}, &m_rows);
    m_list->setObjectName(q("scheduledJobs"));
    m_list->setAccessibleName(q("Jobs"));
    m_list->setItemDelegate(new schedparts::JobCell(m_list));
    m_list->verticalHeader()->setDefaultSectionSize(33);
    m_list->setMinimumHeight(90);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setTabKeyNavigation(false);
    ListColumns c;
    c.key = q("scheduled_jobs");
    c.widths = {54, 260, 170, 158, 172, 78};
    c.fill = kName;
    c.fillMin = 190;
    c.minWidth = 40;
    c.sortColumn = kNext;
    c.goFirst = {kSource, kRuns, kLast};
    c.longest = {{kNext, q("Yesterday, 12:00 AM")}};
    c.least = {0, 0, 170, 0, 0, 0};                                // (the whole of it is in the tooltip and beside the list)
    c.most = {{kRuns, 230}};
    m_list->setColumns(c, &m_s.listStates[c.key], &m_s.tablesKeepWidths);
    m_empty = new pagetable::EmptyText(m_list);
    b->addWidget(m_list, 1);

    const auto sorted = [this] {
        const QSignalBlocker quiet(m_sort);
        m_sort->setCurrentIndex(m_sort->findData(m_list->horizontalHeader()->sortIndicatorSection()));
    };
    sorted();
    connect(m_list->horizontalHeader(), &QHeaderView::sortIndicatorChanged, this, sorted);
    connect(m_list, &ListTable::columnsChanged, this, [this] { m_jobs->save(); });
    connect(m_sort, &QComboBox::activated, this, [this] {
        const int column = m_sort->currentData().toInt();
        m_list->sortByColumn(column, column == kLast ? Qt::DescendingOrder : Qt::AscendingOrder);
        m_list->resortNow();
    });
    connect(m_show, &QComboBox::activated, this, [this] {
        m_s.schedulerShow = m_show->currentData().toString();
        m_jobs->save();
        fillJobs();
        showJob();
    });
    connect(m_search, &QLineEdit::textChanged, this, [this] {
        fillJobs();
        showJob();
    });
    connect(m_list->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        if (m_filling) return;
        const QStringList ids = pagetable::selectedIds(m_list);
        if (ids.isEmpty()) return;
        m_key = ids.first();
        showJob();
        m_jobs->seen(m_key);
    });
    connect(m_list, &QAbstractItemView::doubleClicked, this, [this](const QModelIndex& i) {
        if (i.column() != kOn) edit(i.siblingAtColumn(0).data(pagetable::kIdRole).toString());
    });
    connect(m_list, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        const QModelIndex i = m_list->indexAt(at);
        if (i.isValid()) jobMenu(i.siblingAtColumn(0).data(pagetable::kIdRole).toString(), m_list->viewport()->mapToGlobal(at));
    });
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    m_list->installEventFilter(this);
    m_list->viewport()->installEventFilter(this);
}

void SchedulerPage::makeJob(QVBoxLayout* b)
{
    m_jobNotice = new Notice;
    m_jobBody = new QWidget;
    auto* v = new QVBoxLayout(m_jobBody);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(10);
    m_jobIn = new QWidget;
    auto* in = new QVBoxLayout(m_jobIn);
    in->setContentsMargins(0, 0, 4, 0);
    in->setSpacing(0);
    auto* g = new QGridLayout;
    g->setHorizontalSpacing(14);
    g->setVerticalSpacing(6);
    g->setColumnStretch(1, 1);
    const auto fact = [g](const QString& name, QLabel** value) {
        const int r = g->rowCount();
        auto* l = quiet(name);
        *value = new QLabel;
        (*value)->setTextFormat(Qt::PlainText);
        (*value)->setWordWrap(true);
        g->addWidget(l, r, 0, Qt::AlignTop);
        g->addWidget(*value, r, 1);
        return l;
    };
    fact(q("Runs"), &m_runsText);
    fact(q("Usually Takes"), &m_takes);
    m_stillName = fact(q("If Still Running"), &m_still);
    m_tellName = fact(q("Tell Me"), &m_tell);
    m_fromName = fact(q("Source"), &m_from);
    in->addLayout(g);
    in->addSpacing(12);
    in->addWidget(quiet(q("Command")));
    in->addSpacing(5);
    in->addWidget(schedparts::codeBox(&m_command));
    in->addSpacing(12);
    in->addWidget(quiet(q("Last Runs")));
    in->addSpacing(5);
    m_runs = new schedparts::RunsView;
    in->addWidget(m_runs);
    in->addSpacing(12);
    m_outputAbout = quiet({});
    in->addWidget(m_outputAbout);
    in->addSpacing(5);
    m_outputBox = schedparts::codeBox(&m_output);
    in->addWidget(m_outputBox);
    in->addStretch(1);
    v->addWidget(dash::scrolled(m_jobIn), 1);

    m_run = new QPushButton(q("Run Now"));
    m_edit = new QPushButton(q("Edit…"));
    m_delete = new QPushButton(q("Delete…"));
    auto* foot = new QHBoxLayout;                              // (as far to the right as what stands above it)
    foot->setContentsMargins(0, 0, 4, 0);
    foot->addWidget(new schedparts::ButtonRow({m_run, m_edit, m_delete}));
    v->addLayout(foot);
    b->addWidget(m_jobNotice, 1);
    b->addWidget(m_jobBody, 1);
    connect(m_run, &QPushButton::clicked, this, [this] {
        const Row* r = m_jobs->row(m_key);
        if (r && !r->runs.isEmpty() && r->runs.first().now) {
            m_stopping = runOf(*r);
            QTimer::singleShot(15000, this, [this, was = m_stopping] {       // it goes on all the same: once more, then
                if (m_stopping != was) return;
                m_stopping.clear();
                showJob();
            });
            m_jobs->stop(m_key, [this, name = r->job.name](const QString& problem) {
                if (problem.isEmpty()) return tell(q("“%1” was told to stop.").arg(name), QString());
                m_stopping.clear();
                showJob();
                fail(problem);
            });
            showJob();
            return;
        }
        runNow(m_key);
    });
    m_rest.setSingleShot(true);
    m_rest.setInterval(1500);
    connect(&m_rest, &QTimer::timeout, this, &SchedulerPage::showJob);
    connect(m_edit, &QPushButton::clicked, this, [this] { edit(m_key); });
    connect(m_delete, &QPushButton::clicked, this, [this] { remove(m_key); });
    connect(m_runs, &schedparts::RunsView::picked, this, [this](int run) {
        const Row* r = m_jobs->row(m_key);
        m_picked = r && run > 0 && run < r->runs.size() ? r->runs.at(run).start : 0;      // (the newest one goes on being the newest)
        showRun(run);
    });
    connect(m_runs, &schedparts::RunsView::opened, this, [this](int run) { showOutput(m_key, run); });
}

void SchedulerPage::makeMenu()
{
    m_menu = new QMenu(title(), this);
    m_menu->setToolTipsVisible(true);
    QAction* add = m_menu->addAction(q("&New Job…"), this, [this] { newJob(); });
    m_menu->addSeparator();
    QAction* run = m_menu->addAction(q("&Run Now"), this, [this] { runNow(m_key); });
    QAction* on = m_menu->addAction(q("&Switch Off"), this, [this] { toggle(m_key); });
    QAction* change = m_menu->addAction(q("&Edit…"), this, [this] { edit(m_key); });
    QAction* copy = m_menu->addAction(q("&Make a Copy…"), this, [this] { newJob(m_key); });
    QAction* output = m_menu->addAction(q("Show &Output…"), this, [this] { showOutput(m_key); });
    QAction* away = m_menu->addAction(q("&Delete…"), this, [this] { remove(m_key); });
    m_menu->addSeparator();
    QAction* back = m_menu->addAction(q("&Undo"), this, &SchedulerPage::undo);
    back->setShortcut(QKeySequence::Undo);
    back->setProperty("undo", true);                           // (Edit > Undo is this one)
    m_menu->addSeparator();
    QAction* look = m_menu->addAction(q("&Look Again"), this, [this] { m_jobs->look(true); });
    QAction* cards = m_menu->addAction(q("C&ustomize Cards"), this, [this] { m_board->setCustomizing(!m_board->customizing()); });
    cards->setCheckable(true);
    connect(m_menu, &QMenu::aboutToShow, this, [this, add, run, on, change, copy, output, away, back, look, cards] {
        const Row* r = m_jobs->stage() == Stage::Ready ? m_jobs->row(m_key) : nullptr;
        const QString first = m_jobs->stage() == Stage::Ready ? q("Choose a job in the list first.") : m_jobs->whyNoChange(), no = m_jobs->whyNoChange();
        const auto set = [r, &first](QAction* a, const QString& why) { menus::setAvailable(a, r && why.isEmpty(), r ? why : first); };
        menus::setAvailable(add, no.isEmpty(), no);
        set(run, r ? m_jobs->whyNoRun(*r) : QString());
        on->setText(r && !r->job.on ? q("&Switch On") : q("&Switch Off"));
        set(on, r ? m_jobs->whyNoSwitch(*r) : QString());
        set(change, r ? m_jobs->whyNoEdit(*r) : QString());
        set(copy, r && (r->here || r->job.command.isEmpty()) ? q("It has no command that could be copied.") : no);
        set(output, r && r->runs.isEmpty() ? q("No run of it is kept yet.") : QString());
        set(away, r ? m_jobs->whyNoDelete(*r) : QString());
        const QString what = m_jobs->undoText();
        back->setText(what.isEmpty() ? q("&Undo") : q("&Undo: %1").arg(PopMenu::plain(what)));
        menus::setAvailable(back, !what.isEmpty() && no.isEmpty(), what.isEmpty() ? q("Nothing was changed here yet.") : no);
        menus::setAvailable(look, m_jobs->stage() != Stage::NoServer && !m_jobs->looking(), m_jobs->stage() == Stage::NoServer ? no : q("The server is being looked at."));
        cards->setChecked(m_board->customizing());
        menus::setAvailable(cards, !m_board->isHidden(), m_board->isHidden() ? q("The cards are there once the server's jobs are.") : QString());
    });
    menus::releaseOnHide(m_menu);
}

// ---------------------------------------------------------------------------------------------------------------
// What is shown

void SchedulerPage::serversChanged()
{
    m_jobs->serversChanged();
    showAll();
}

void SchedulerPage::showAll()
{
    showTop();
    showNotice();
    if (m_jobs->stage() != Stage::Ready) return;
    fillJobs();
    showTimeline();
    showJob();
    showBottom();
}

bool SchedulerPage::passes(const Row& r) const
{
    const QString show = m_show->currentData().toString();
    if (show != QLatin1String("all") && r.job.from == cron::From::System && !r.here) return false;
    if (show == QLatin1String("packrat") && !r.job.isOwn()) return false;
    if (show == QLatin1String("packrat") && r.here) return false;
    if (show == QLatin1String("failed") && !r.failed) return false;
    if (show == QLatin1String("off") && r.job.on) return false;
    const QString all = q("%1 %2 %3 %4").arg(r.job.name, r.job.command, cron::shortWords(r.job), sourceOf(r));
    for (const QString& w : m_search->text().split(QLatin1Char(' '), Qt::SkipEmptyParts))
        if (!all.contains(w, Qt::CaseInsensitive)) return false;
    return true;
}

void SchedulerPage::fillJobs()
{
    m_filling = true;
    const QDateTime now = m_jobs->now();
    QList<QList<QStandardItem*>> rows;
    int on = 0, mine = 0;
    for (const Row& r : m_jobs->rows()) {
        const bool system = r.job.from == cron::From::System && !r.here;
        if (!system) ++mine;
        if (!passes(r)) continue;
        const bool off = !r.job.on || r.job.done || !r.job.problem.isEmpty();
        if (!off) ++on;                                           // (of those in the list)
        const QString noSwitch = m_jobs->whyNoSwitch(r), quietTone = off ? q("muted") : QString();
        auto* box = pagetable::cell({}, r.job.on ? 0 : 1);
        box->setData(r.job.key, pagetable::kIdRole);
        box->setData((!r.job.problem.isEmpty() ? 0 : r.job.on ? 2 : 1) | (noSwitch.isEmpty() ? 0 : 4), pagetable::kMoreRole);
        box->setToolTip(!noSwitch.isEmpty() ? noSwitch : r.job.on ? q("On. A click switches the job off; its line stays in the crontab as a comment.") : q("Off. A click switches the job on again."));
        auto* name = pagetable::cell(r.job.name);
        name->setData(quietTone, pagetable::kToneRole);
        name->setToolTip(r.job.command.isEmpty() ? r.job.name : r.job.name + QLatin1Char('\n') + r.job.command.left(400));
        const QString words = r.job.problem.isEmpty() ? cron::shortWords(r.job) : q("Can't be read");
        auto* runs = pagetable::cell(words);
        runs->setData(q("muted"), pagetable::kToneRole);
        runs->setToolTip(!r.job.problem.isEmpty() ? r.job.problem : r.job.when.isEmpty() ? cron::titleWords(r.job) : q("%1\n%2").arg(cron::titleWords(r.job), r.job.when));
        // Those that don't come by themselves are last: at the server's start, switched off, can't be read.
        const double later = double(std::numeric_limits<qint32>::max()) * 4;
        auto* next = pagetable::cell(nextText(r, now), r.next.isValid() && !off ? double(r.next.toSecsSinceEpoch()) : later + (r.job.atStart && !off ? 0 : off ? 2 : 1));
        next->setData(quietTone, pagetable::kToneRole);
        const bool two = r.here && r.next.isValid() && r.next.toLocalTime().offsetFromUtc() != now.offsetFromUtc();
        next->setToolTip(!r.next.isValid() || off ? next->text() : two ? q("%1 by this PC's clock, %2 on the server").arg(cron::longMoment(r.next.toLocalTime(), now), cron::shortMoment(r.next, now)) : cron::longMoment(r.next, now));
        const cron::Run* last = cron::lastRun(r.runs);
        const bool runsNow = !r.runs.isEmpty() && r.runs.first().now;
        QStandardItem* was = nullptr;
        if (runsNow) {
            was = pagetable::cell(q("Runs now"), double(now.toSecsSinceEpoch()));
            was->setData(q("accent"), pagetable::kToneRole);
            was->setData(q("clock"), pagetable::kStateRole);
            was->setToolTip(q("Since %1").arg(cron::shortMoment(QDateTime::fromSecsSinceEpoch(r.runs.first().start, now.timeZone()), now)));
        } else if (last) {
            const cron::Result res = cron::resultOf(*last);
            was = pagetable::cell(cron::shortMoment(QDateTime::fromSecsSinceEpoch(last->start, now.timeZone()), now), double(last->start));
            was->setData(schedparts::inkOf(res.tone), pagetable::kToneRole);
            was->setData(schedparts::iconOf(res.tone), pagetable::kStateRole);
            was->setToolTip(res.text);
        } else if (r.job.last > 0) {
            was = pagetable::cell(cron::shortMoment(QDateTime::fromSecsSinceEpoch(r.job.last, now.timeZone()), now), double(r.job.last));
            was->setData(q("muted"), pagetable::kToneRole);
            was->setToolTip(r.here ? q("The Server Config Backup page shows how it went.") : q("How it went, the server's system doesn't say here."));
        } else {
            const bool own = r.job.isOwn() && !r.here;
            was = pagetable::cell(own ? q("Not yet") : r.here ? q("Not yet") : q("Not kept"), 0.0);
            was->setData(q("muted"), pagetable::kToneRole);
            was->setToolTip(own || r.here ? q("It hasn't run yet.") : q("Cron doesn't keep how its jobs went. Of a job that Packrat added, the last ten runs are kept."));
        }
        auto* source = pagetable::cell(sourceOf(r));
        source->setData(q("muted"), pagetable::kToneRole);
        source->setToolTip(r.here ? q("Packrat makes this backup itself, while it runs on this PC.") : r.job.isOwn() ? (r.saved ? q("A saved command of the Console, run by the server.") : q("Added by Packrat, run by the server.")) : r.job.isLine() ? q("A line of your crontab on the server that Packrat didn't write.") : r.job.where);
        rows << QList<QStandardItem*>{box, name, runs, next, was, source};
    }
    pagetable::refill(m_list, m_rows, rows);
    m_jobsHead->setWord(q("%1 switched on").arg(on));
    // The first one is looked at until another one is chosen, and when the chosen one isn't in the list any more.
    const Row* was = m_jobs->row(m_key);
    if (!was || (m_rows->rowCount() > 0 && !passes(*was))) m_key = m_list->model()->rowCount() ? m_list->model()->index(0, 0).data(pagetable::kIdRole).toString() : QString();
    if (const QStringList now1 = pagetable::selectedIds(m_list); !m_key.isEmpty() && now1 != QStringList{m_key}) pagetable::selectId(m_list, m_key);
    const bool none = m_rows->rowCount() == 0;
    m_empty->show(mine == 0 && m_search->text().isEmpty() ? q("No Job Yet\nNew Job… adds the first one, for example one that checks your films for damage every night.")
                  : !m_search->text().isEmpty()           ? q("No Job Found\nNo job here has “%1” in it.").arg(m_search->text())
                                                          : m_show->currentData() == QVariant(q("off")) ? q("Nothing Here\nNo job is switched off.")
                  : m_show->currentData() == QVariant(q("failed")) ? q("Nothing Here\nNo job failed on its last run.")
                                                                  : q("Nothing Here\nPackrat has no job on this server yet."), none);
    m_filling = false;
}

void SchedulerPage::showTimeline()
{
    const QDateTime now = m_jobs->now(), from(now.date(), QTime(now.time().hour(), 0), now.timeZone());
    const qint64 begin = from.toSecsSinceEpoch(), end = begin + 24 * 3600;
    QList<schedparts::Timeline::Line> mine, others;
    for (const Row& r : m_jobs->rows()) {
        if (!r.job.on || r.job.done || !r.job.problem.isEmpty() || r.job.atStart) continue;
        schedparts::Timeline::Line l;
        l.key = r.job.key;
        l.name = r.job.name;
        l.words = cron::titleWords(r.job);
        l.tone = r.failed ? q("err") : r.job.isOwn() || r.here ? q("accent") : q("muted");
        l.length = qMax<qint64>(0, cron::usually(r.runs));
        if (!r.here && !r.job.once.isValid() && !r.job.time.fields.isEmpty() && r.job.time.isValid()) l.starts = cron::between(r.job.time, begin, end, cron::zoneFor(r.job, now.timeZone()));
        else if (r.next.isValid() && r.next.toSecsSinceEpoch() >= begin && r.next.toSecsSinceEpoch() < end) l.starts << r.next.toSecsSinceEpoch();
        if (l.starts.isEmpty()) continue;
        (r.job.from == cron::From::System && !r.here ? others : mine) << l;
    }
    const auto sooner = [now](const auto& a, const auto& b) {
        const auto next = [now](const auto& l) { return *std::find_if(l.starts.cbegin(), l.starts.cend() - 1, [now](qint64 t) { return t > now.toSecsSinceEpoch(); }); };
        return next(a) < next(b);
    };
    for (auto* l : {&mine, &others}) std::stable_sort(l->begin(), l->end(), sooner);
    m_timeline->setLines(mine + others, from, now);
    m_timeline->setChosen(m_key);
    const bool otherClock = !m_jobs->sample() && QDateTime::currentDateTime().offsetFromUtc() != now.offsetFromUtc();
    m_timeHead->setParts({{q("Packrat's Jobs"), q("accent")}, {q("Other Jobs"), q("muted")}, {q("Failed Last Time"), q("err")}}, (otherClock ? q("From %1, Server's Clock") : q("From %1")).arg(schedparts::hourText(from.time().hour())));
    m_timeHead->setToolTip(otherClock ? schedparts::clockTip(now) : QString());
}

QString SchedulerPage::facts(const Row& r) const
{
    if (r.here) return q("Packrat on this PC, while it runs");
    if (r.saved) return q("A saved command of the Console");
    if (r.job.isOwn()) return q("Added by Packrat");
    if (r.job.isLine()) return q("Your crontab on the server");
    return r.job.user.isEmpty() ? r.job.where : q("%1, as %2").arg(r.job.where, r.job.user);
}

void SchedulerPage::showJob()
{
    const Row* r = m_jobs->row(m_key);
    m_jobBody->setVisible(r);
    m_jobNotice->setVisible(!r);
    m_timeline->setChosen(m_key);
    m_board->grid()->setTitle(q("job"), r ? r->job.name : q("The Chosen Job"), r != nullptr);   // (a command in capitals is another command)
    if (!r) {
        m_jobHead->setWord({});
        const QString no = m_jobs->whyNoChange();
        m_jobNotice->say(q("No Job Yet"), q("Once there is one, this shows what it does and how its last runs went."), {{q("New Job…"), [this] { newJob(); }, no, no.isEmpty()}});
        return;
    }
    const bool runsNow = !r->runs.isEmpty() && r->runs.first().now;
    m_jobHead->setWord(!r->job.problem.isEmpty() ? q("Can't Be Read") : runsNow ? q("Runs Now") : r->job.done ? q("Done") : r->job.on ? q("On") : q("Off"),
                       !r->job.problem.isEmpty() ? q("warn") : runsNow ? q("accent") : r->job.on && !r->job.done ? q("ok") : QString());
    const bool own = r->job.isOwn() && !r->here;
    const auto text = [](QLabel* l, const QString& t) { if (l->text() != t) l->setText(t); };
    text(m_runsText, r->job.problem.isEmpty() ? cron::titleWords(r->job) : r->job.problem);
    const qint64 takes = cron::usually(r->runs);
    text(m_takes, takes >= 0 ? cron::took(takes) : own ? q("Not known yet") : q("Not known"));
    text(m_still, r->job.after ? q("Start It Afterwards") : q("Skip the Next Start"));
    text(m_tell, tellText(r->tell));
    for (QWidget* w : QList<QWidget*>{m_still, m_stillName, m_tell, m_tellName}) w->setVisible(own);
    text(m_from, facts(*r));
    for (QWidget* w : {m_from, m_fromName}) w->setVisible(!own || r->saved);
    text(m_command, r->here ? q("Copies the files that make up the server's set-up to this PC") : !r->job.command.isEmpty() ? r->job.command : !r->job.problem.isEmpty() ? QString::fromUtf8(r->job.raw).trimmed() : q("Its file isn't on the server any more"));
    m_runs->setRuns(r->runs, m_jobs->zone(), m_jobs->now(), own ? q("It hasn't run yet.") : r->here ? q("The Server Config Backup page shows how they went.") : r->job.isLine() ? q("Cron doesn't keep how its jobs went. Run Now keeps it.") : q("The system doesn't say here how they went."));
    // The newest one, also when another has come meanwhile; or the one that was clicked.
    if (m_pickedOf != m_key) m_picked = 0;
    m_pickedOf = m_key;
    int at = r->runs.isEmpty() ? -1 : 0;
    for (int i = 0; m_picked && i < r->runs.size(); ++i)
        if (r->runs.at(i).start == m_picked) at = i;
    m_runs->setCurrent(at);
    showRun(m_runs->current());

    // Stop becomes Run Now when the run ends: a click that was meant for Stop must not start the job again.
    const bool stopping = runsNow && m_stopping == runOf(*r);
    if (runsNow) m_rest.stop();
    else if (m_ran && m_runOf == m_key) m_rest.start();
    m_ran = runsNow;
    m_runOf = m_key;
    const QString noRun = stopping ? q("It was told to stop.") : m_rest.isActive() && !runsNow ? q("It has just ended.") : runsNow ? (m_jobs->sample() ? QString() : m_jobs->whyNoChange()) : m_jobs->whyNoRun(*r), noEdit = m_jobs->whyNoEdit(*r), noDelete = m_jobs->whyNoDelete(*r);
    const bool held = m_run->hasFocus();                      // greyed out for a moment, it would hand the keyboard on to Edit
    m_run->setText(stopping ? q("Stopping…") : runsNow ? q("Stop") : q("Run Now"));
    if (!runsNow) m_run->setMinimumWidth(m_run->sizeHint().width());   // "Stop" is as wide: its neighbours stay where they are
    m_edit->setText(r->here ? q("Open Its Page") : q("Edit…"));
    menus::setAvailable(m_run, noRun.isEmpty(), noRun);
    if (held || m_runHeld) noRun.isEmpty() ? m_run->setFocus() : void();
    m_runHeld = !noRun.isEmpty() && (held || m_runHeld);
    menus::setAvailable(m_edit, noEdit.isEmpty(), noEdit);
    menus::setAvailable(m_delete, noDelete.isEmpty(), noDelete);
    if (const themes::Theme* t = themes::now()) m_run->setIcon(icons::icon(runsNow ? q("stop") : q("play"), QColor(t->c(noRun.isEmpty() ? q("text") : q("muted"))), 15));
}

void SchedulerPage::showRun(int run)
{
    const Row* r = m_jobs->row(m_key);
    const bool any = r && run >= 0 && run < r->runs.size();
    m_outputBox->setVisible(any);
    m_outputAbout->setVisible(any);
    if (!any) return;
    const cron::Run& one = r->runs.at(run);
    m_outputAbout->setText(q("What It Wrote, %1").arg(cron::shortMoment(QDateTime::fromSecsSinceEpoch(one.start, m_jobs->zone()), m_jobs->now())));
    QStringList l = one.output.trimmed().split(QLatin1Char('\n'));
    constexpr int kMost = 8;
    if (l.size() > kMost) l = QStringList{QString(QChar(0x2026))} + l.mid(l.size() - kMost);
    m_output->setText(!one.output.trimmed().isEmpty() ? l.join(QLatin1Char('\n')) : one.now ? q("It is shown when the run has ended.") : one.left ? q("Nothing: the run before was still going on") : q("Nothing"));
    m_output->setToolTip(r->runs.size() > 3 || l.size() > kMost ? q("A double-click on a run shows all of it.") : QString());
}

void SchedulerPage::showBottom()
{
    const auto failed = m_jobs->failedRows();
    int all = 0;
    for (const Row& r : m_jobs->rows()) all += r.failed && r.job.from != cron::From::System;
    m_bottom->setText(failed.size() == 1 ? q("1 job failed on its last run: %1").arg(failed.first()->job.name)
                      : failed.size() > 1 ? q("%1 jobs failed on their last run: %2").arg(failed.size()).arg([&failed] { QStringList l; for (const Row* r : failed) l << r->job.name; return l.join(q(", ")); }())
                      : all               ? q("Every failed run was looked at")
                                          : q("No job failed on its last run"));
    menus::setAvailable(m_showIt, !failed.isEmpty(), all ? q("Every failed run was looked at. Show: Failed Last Time lists them again.") : q("There is nothing to show: no job failed on its last run."));
}

QString SchedulerPage::listText() const
{
    QStringList l;
    for (int r = 0; r < m_list->model()->rowCount(); ++r) {
        QStringList c;
        const int box = m_list->model()->index(r, 0).data(pagetable::kMoreRole).toInt();
        c << (box & 3 ? (box & 3) == 2 ? q("on") : q("off") : q("-"));
        for (int i = 1; i < 6; ++i) c << m_list->model()->index(r, i).data().toString();
        l << c.join(q(" | "));
    }
    return l.join(QLatin1Char('\n'));
}

QString SchedulerPage::badge() const
{
    const int n = m_jobs->failedOnes();
    return n ? QString::number(n) : QString();
}

QString SchedulerPage::statusText() const
{
    switch (m_jobs->stage()) {
    case Stage::NoServer: return q("● No Server Yet");
    case Stage::Connecting: return q("● Connecting…");
    case Stage::Away: return q("● Not Connected");
    default: return q("● ") + m_jobs->name();
    }
}

QString SchedulerPage::statusTone() const
{
    switch (m_jobs->stage()) {
    case Stage::NoServer:
    case Stage::Away: return m_jobs->problem().isEmpty() ? q("idle") : q("err");
    case Stage::Connecting: return q("busy");
    case Stage::Ready: return m_jobs->cronRuns() ? q("ok") : q("warn");
    default: return q("warn");
    }
}

void SchedulerPage::applyLook()
{
    m_list->viewport()->update();
    showAll();
}
void SchedulerPage::setCardsLocked(bool locked) { m_board->setLocked(locked); }
void SchedulerPage::resetView()
{
    m_board->resetView();
    m_list->resetColumns();
}
void SchedulerPage::saveState() { m_list->keepState(); }
void SchedulerPage::focusSearch()
{
    m_search->setFocus();
    m_search->selectAll();
}
void SchedulerPage::takeKeyboard()
{
    if (m_jobs->stage() == Stage::Ready) m_list->setFocus();
}
void SchedulerPage::log(const QString& text, bool) { m_bottom->setText(text); takeTone(); }

void SchedulerPage::goEntries(QList<GoEntry>& to) const
{
    auto* self = const_cast<SchedulerPage*>(this);
    const QString no = m_jobs->whyNoChange();
    to << GoEntry{.group = GoEntry::Commands, .id = q("do/scheduler/new"), .title = q("New Job…"), .detail = title(), .also = q("cron crontab schedule timer task add"), .icon = q("plus"), .whyNot = no, .run = [self] { self->newJob(); }};
    if (m_jobs->stage() != Stage::Ready) return;
    for (const Row& r : m_jobs->rows())
        if (r.job.from != cron::From::System || r.here)
            to << GoEntry{.group = GoEntry::Pages, .id = q("job/") + r.job.key, .title = r.job.name, .detail = title(), .also = q("cron job schedule"), .icon = q("scheduler"), .run = [self, key = r.job.key] {
                       self->m_search->clear();
                       if (const Row* now = self->m_jobs->row(key); now && !self->passes(*now)) self->m_show->setCurrentIndex(self->m_show->findData(q("mine"))), self->fillJobs();
                       self->choose(key);
                   }};
}

void SchedulerPage::showEvent(QShowEvent* e)
{
    Page::showEvent(e);
    m_jobs->setSeenNow(true);
    if ((m_jobs->known() || (m_jobs->server() && SshConnection::isAnyOpen(*m_jobs->server()))) && !m_jobs->looking()) QTimer::singleShot(0, this, [this] { if (isVisible()) m_jobs->look(false); });
}
void SchedulerPage::hideEvent(QHideEvent* e)
{
    m_jobs->setSeenNow(false);
    Page::hideEvent(e);
}

bool SchedulerPage::eventFilter(QObject* o, QEvent* e)
{
    if (!m_list) return Page::eventFilter(o, e);                  // (it is being built)
    if (o == m_list->viewport() && e->type() == QEvent::MouseButtonRelease) {
        auto* m = static_cast<QMouseEvent*>(e);
        const QModelIndex i = m_list->indexAt(m->position().toPoint());
        // The whole cell is the box: nobody has to hit it exactly.
        if (m->button() == Qt::LeftButton && i.isValid() && i.column() == kOn && !m_list->selecting()) {
            const QString key = i.siblingAtColumn(0).data(pagetable::kIdRole).toString();
            QTimer::singleShot(0, this, [this, key] { toggle(key); });
        }
    }
    if (o == m_list && (e->type() == QEvent::KeyPress || e->type() == QEvent::ShortcutOverride)) {
        auto* k = static_cast<QKeyEvent*>(e);
        const bool enter = k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter, del = k->matches(QKeySequence::Delete), space = k->key() == Qt::Key_Space;
        if (!enter && !del && !space) return Page::eventFilter(o, e);
        if (e->type() == QEvent::KeyPress) {
            if (del) remove(m_key);
            else if (space) toggle(m_key);
            else edit(m_key);
        }
        k->accept();
        return true;
    }
    if (o == m_search && e->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Down) {
        m_list->setFocus();
        return true;
    }
    return Page::eventFilter(o, e);
}

// ---------------------------------------------------------------------------------------------------------------
// What is done

void SchedulerPage::choose(const QString& key)
{
    pagetable::selectId(m_list, key);
    for (int r = 0; r < m_list->model()->rowCount(); ++r)
        if (m_list->model()->index(r, 0).data(pagetable::kIdRole).toString() == key) m_list->scrollTo(m_list->model()->index(r, kName));
}

void SchedulerPage::jobMenu(const QString& key, const QPoint& at)
{
    const Row* r = m_jobs->row(key);
    if (!r) return;
    auto* m = new PopMenu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    const QString noRun = m_jobs->whyNoRun(*r), noSwitch = m_jobs->whyNoSwitch(*r), noEdit = m_jobs->whyNoEdit(*r), noDelete = m_jobs->whyNoDelete(*r), no = m_jobs->whyNoChange();
    menus::setAvailable(m->add(q("play"), q("Run Now"), [this, key] { runNow(key); }), noRun.isEmpty(), noRun);
    menus::setAvailable(m->add(q("scheduler"), r->job.on ? q("Switch Off") : q("Switch On"), [this, key] { toggle(key); }, Qt::Key_Space), noSwitch.isEmpty(), noSwitch);
    menus::setAvailable(m->add(q("rename"), r->here ? q("Open Its Page") : q("Edit…"), [this, key] { edit(key); }, Qt::Key_Return), noEdit.isEmpty(), noEdit);
    const bool none = r->here || r->job.command.isEmpty();
    menus::setAvailable(m->add(q("duplicate"), q("Make a Copy…"), [this, key] { newJob(key); }), !none && no.isEmpty(), none ? q("It has no command that could be copied.") : no);
    m->addSeparator();
    menus::setAvailable(m->add(q("log"), q("Show Output…"), [this, key] { showOutput(key); }), !r->runs.isEmpty(), q("No run of it is kept yet."));
    menus::setAvailable(m->add(q("copy"), q("Copy Command"), [command = r->job.command] { QApplication::clipboard()->setText(command); }), !none, q("It has no command that could be copied."));
    menus::setAvailable(m->add(q("copy"), q("Copy Crontab Line"), [line = QString::fromUtf8(r->job.raw).trimmed()] { QApplication::clipboard()->setText(line); }), !r->job.raw.isEmpty(), q("It has no line in your crontab now."));
    m->addSeparator();
    menus::setAvailable(m->add(q("trash"), q("Delete…"), [this, key] { remove(key); }, QKeySequence::Delete, true), noDelete.isEmpty(), noDelete);
    m->popup(at);
}

void SchedulerPage::after(const QString& problem, const QString& text, bool canUndo)
{
    if (!problem.isEmpty()) return fail(problem);
    if (!canUndo || m_jobs->undoText().isEmpty()) return tell(text, q("ok"));
    tell(text, q("ok"), q("Undo"), [this] { undo(); });
}

void SchedulerPage::undo()
{
    const QString what = m_jobs->undoText();
    m_jobs->undo([this, what](const QString& problem) {
        if (problem.isEmpty() && m_jobs->row(m_gone)) pagetable::selectId(m_list, m_gone);   // the deleted job, back again
        m_gone.clear();
        after(problem, q("Taken back: %1. The crontab is as it was before.").arg(what), false);
    });
}

scheddialogs::JobDialog* SchedulerPage::newJob(const QString& like)
{
    if (const QString no = m_jobs->whyNoChange(); !no.isEmpty()) {
        fail(no);
        return nullptr;
    }
    untell();
    auto* d = new scheddialogs::JobDialog(*m_jobs, {}, like.isEmpty() ? nullptr : m_jobs->row(like), this);
    connect(d, &scheddialogs::JobDialog::kept, this, [this, d](const QString& name) {
        const QString key = d->draft().id;
        if (const Row* r = m_jobs->row(key)) {
            if (!passes(*r)) m_search->clear();
            choose(key);
            return after({}, r->next.isValid() ? q("“%1” is added. It runs %2.").arg(name, cron::longMoment(r->next, m_jobs->now()).replace(0, 1, cron::longMoment(r->next, m_jobs->now()).startsWith(q("To")) ? q("t") : cron::longMoment(r->next, m_jobs->now()).left(1))) : q("“%1” is added.").arg(name), true);
        }
        after({}, q("“%1” is added.").arg(name), true);
    });
    d->open();
    return d;
}

void SchedulerPage::edit(const QString& key)
{
    const Row* r = m_jobs->row(key);
    if (!r) return;
    if (r->here) return emit pageWanted(q("backup"));
    if (const QString no = m_jobs->whyNoEdit(*r); !no.isEmpty()) return fail(no);
    untell();
    if (r->saved) {                                               // the Console's window, as from there
        auto* d = new PlanDialog(m_s, m_jobs->host(), r->job.id, m_jobs->name(), this);
        d->setAttribute(Qt::WA_DeleteOnClose);
        connect(d, &PlanDialog::saved, this, [this] { m_jobs->save(); });
        connect(d, &PlanDialog::outputWanted, this, [this](const QString& id) { showOutput(id); });
        connect(d, &QDialog::finished, this, [this] { m_jobs->look(false); });
        d->open();
        return;
    }
    auto* d = new scheddialogs::JobDialog(*m_jobs, key, nullptr, this);
    connect(d, &scheddialogs::JobDialog::kept, this, [this](const QString& name) { after({}, q("“%1” is changed.").arg(name), true); });
    d->open();
}

void SchedulerPage::toggle(const QString& key)
{
    const Row* r = m_jobs->row(key);
    if (!r) return;
    if (const QString no = m_jobs->whyNoSwitch(*r); !no.isEmpty()) return fail(no);
    const bool on = !r->job.on;
    const QString name = r->job.name;
    const auto go = [this, key, on, name] {
        m_jobs->setOn(key, on, [this, on, name](const QString& problem) { after(problem, (on ? q("“%1” is switched on.") : q("“%1” is switched off.")).arg(name), true); });
    };
    if (!m_jobs->asksFirst(*r)) return go();
    const QByteArray was = r->job.raw.trimmed();
    const QByteArray will = on ? (was.startsWith(cron::kOff) ? was.mid(qsizetype(qstrlen(cron::kOff))) : was) : QByteArray(cron::kOff) + was;
    commanddialogs::askLines(this, on ? q("Switch On a Line of the Crontab") : q("Switch Off a Line of the Crontab"), q("Packrat didn't write this line. On %1 it is now, and will be:").arg(m_jobs->name()), was + "\n\n" + will,
                             on ? q("Every other line stays as it is, byte for byte.") : q("As a comment it stays in its place, and switched on again it is what it was, byte for byte. Every other line stays as it is."), on ? q("Switch On") : q("Switch Off"), [this, key, go](bool yes) {
                                 if (!yes) return;
                                 if (const Row* now = m_jobs->row(key)) m_jobs->asked(*now);
                                 go();
                             });
}

void SchedulerPage::runNow(const QString& key)
{
    const Row* r = m_jobs->row(key);
    if (!r) return;
    if (const QString no = m_jobs->whyNoRun(*r); !no.isEmpty()) return fail(no);
    if (r->job.isLine() && !asks::sure(this, {q("Run “%1” now?").arg(r->job.name), q("It runs once on %1, the way cron does it: %2\n\nHow it goes is kept there and shown here.").arg(m_jobs->name(), r->job.command.size() > 300 ? r->job.command.left(299) + QChar(0x2026) : r->job.command), q("Run Now"), false, q("Run a Line of the Crontab")})) return;
    untell();
    m_jobs->start(key, [this, name = r->job.name](const QString& problem) {
        if (!problem.isEmpty()) return fail(problem);
        tell(q("“%1” was started on %2.").arg(name, m_jobs->name()), q("ok"));
    });
}

void SchedulerPage::remove(const QString& key)
{
    const Row* r = m_jobs->row(key);
    if (!r) return;
    if (const QString no = m_jobs->whyNoDelete(*r); !no.isEmpty()) return fail(no);
    const QString name = r->job.name;
    QString more = r->saved ? q("Its lines go out of the crontab of %1, and the server doesn't run it any more. In the Console the saved command stays.").arg(m_jobs->name())
                   : r->job.isOwn() ? q("Its lines go out of the crontab of %1, and the server doesn't run it any more.").arg(m_jobs->name())
                                    : q("Packrat didn't write this line. It goes out of the crontab of %1:\n\n%2").arg(m_jobs->name(), QString::fromUtf8(r->job.raw).trimmed());
    if (r->job.isOwn()) more = q("%1: %2\n\n%3").arg(cron::titleWords(r->job), r->job.command.section(QLatin1Char('\n'), 0, 0).left(200), more);      // (two can have one name)
    more += q("\n\nUndo brings it back. The last five crontabs are kept on the server too, in ~/.local/share/packrat/crontab-before.");
    if (!asks::sure(this, {q("Delete “%1”?").arg(name), more, q("Delete Job"), true, q("Delete Job")})) return;
    m_gone = key;
    m_jobs->remove(key, [this, name](const QString& problem) { after(problem, q("“%1” is deleted.").arg(name), true); });
}

void SchedulerPage::showOutput(const QString& key, int run)
{
    const Row* r = m_jobs->row(key);
    if (!r || r->runs.isEmpty()) return;
    QWidget* over = QApplication::activeModalWidget();
    auto* d = new OutputDialog(r->job.name, m_jobs->name(), r->runs, m_jobs->zone(), over ? over : this);
    if (run > 0 && run < r->runs.size()) d->which->setCurrentIndex(run);
    d->open();
    m_jobs->seen(key);
}

void SchedulerPage::showSampleForScreenshot(const QString& what)
{
    {
        const QSignalBlocker a(m_servers);
        m_servers->clear();
        m_servers->addItem(q("Media Server"));
    }
    m_key = q("7c41e9b2");
    m_jobs->showSample(schedsample::make(what));
    emit statusChanged();
    emit badgeChanged();
}
