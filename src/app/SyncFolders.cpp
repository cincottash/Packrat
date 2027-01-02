#include "SyncFolders.h"

#include "AppData.h"
#include "Asks.h"
#include "CardBoard.h"
#include "CardMover.h"
#include "FileIcons.h"
#include "FilesChrome.h"
#include "HalfFiles.h"
#include "Jobs.h"
#include "MenuHelp.h"
#include "Notice.h"
#include "ReadOnly.h"
#include "ServerDialog.h"
#include "SshConnection.h"
#include "SyncFoldersCard.h"
#include "SyncFoldersCompare.h"
#include "SyncFoldersDialogs.h"
#include "Themes.h"
#include "core/Format.h"

#include <QDir>
#include <QFile>
#include <QFrame>
#include <QHBoxLayout>
#include <QMenu>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>

using namespace core::sync;
using core::fmt::count;
using core::fmt::countOf;

namespace {

const QString kBoard = QStringLiteral("transfer_sync");
constexpr int kWarmMs = 60000;          // the line stays open that long for the next look
constexpr int kStuckMs = 8000;          // after Stop: a server that doesn't answer is cut off then

QString files(qint64 n) { return countOf(n, QStringLiteral("file"), QStringLiteral("files")); }

bool onWindows()
{
#ifdef Q_OS_WIN
    return true;
#else
    return false;
#endif
}

// How many files a plan comes to by its own rules: to copy, waiting for a choice, to the Trash.
void tally(const Plan& plan, const QSet<QString>& done, SyncPair* p)
{
    p->differ = p->clashes = p->gone = 0;
    for (const Row& r : plan.rows) {
        if (done.contains(r.path) || r.action == Do::Skip) continue;
        ++(r.action == Do::Ask ? p->clashes : deletes(r.action) ? p->gone : p->differ);
    }
}

}  // namespace

SyncFolders::SyncFolders(Settings& s, Page* page) : m_s(s), m_page(page), m_conn(new SshConnection(this))
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    m_pages = new QStackedWidget;
    m_notice = new Notice;
    m_pages->addWidget(m_notice);
    auto* holder = new QWidget;
    auto* h = new QVBoxLayout(holder);
    gaps::page(h);
    m_pages->addWidget(holder);
    v->addWidget(m_pages, 1);

    auto* bar = new QFrame;
    bar->setObjectName(QStringLiteral("bottomBar"));
    auto* b = new QHBoxLayout(bar);
    b->setContentsMargins(14, 10, 14, 10);
    b->setSpacing(10);
    m_summary = new ElideLabel;
    m_summary->setObjectName(QStringLiteral("muted"));
    m_add = new QPushButton(QStringLiteral("Add Pair…"));
    m_add->setToolTip(QStringLiteral("Another folder on this PC and one on a server to keep the same."));
    m_all = new QPushButton(QStringLiteral("Compare All…"));
    m_all->setObjectName(QStringLiteral("primary"));
    b->addWidget(m_summary, 1);
    b->addWidget(m_add);
    b->addWidget(m_all);
    v->addWidget(m_bar = bar);
    connect(m_add, &QPushButton::clicked, this, &SyncFolders::addPair);
    connect(m_all, &QPushButton::clicked, this, &SyncFolders::compareAll);

    connect(&ReadOnly::all(), &ReadOnly::changed, this, [this] {
        for (const SyncPair& p : std::as_const(m_s.syncPairs)) show(p.id);
        showBottom();
    });
    connect(&ReadOnly::all(), &ReadOnly::renamed, this, [this](const QString& from, const QString& to) {
        // What was the same is remembered under the server's name, too.
        for (SyncPair& p : m_s.syncPairs) {
            if (p.server != from) continue;
            syncrun::Job j = job(p);
            const State last = syncrun::readState(j);
            p.server = j.of.server = to;
            if (last.when.isValid() || !last.alike.isEmpty()) syncrun::saveState(j, last);
        }
        if (m_connected == from) m_connected = to;
        saveSoon();
        serversChanged();
    });
    ReadOnly::all().addWork(this, [this](const QString& name) {
        const SyncPair* p = m_task && m_task->runs ? pair(m_task->id) : nullptr;
        return p && p->server == name && p->direction != Direction::ToPc ? QStringLiteral("the folder %1 is being synced with it").arg(p->name) : QString();
    });
    m_warm.setSingleShot(true);
    m_warm.setInterval(kWarmMs);
    connect(&m_warm, &QTimer::timeout, this, [this] {
        if (busy()) return;
        m_connected.clear();
        m_conn->close();
    });
    m_clock.setInterval(20000);
    connect(&m_clock, &QTimer::timeout, this, [this] { if (!m_sample) runDue(QDateTime::currentDateTime()); });
    m_clock.start();
    for (const SyncPair& p : std::as_const(m_s.syncPairs)) plan(p.id);
    connect(this, &SyncFolders::stateChanged, this, &SyncFolders::reportJobs);
    connect(this, &SyncFolders::changed, this, &SyncFolders::reportJobs);
    connect(&ReadOnly::all(), &ReadOnly::changed, this, &SyncFolders::reportJobs);
    rebuild();
    applyLook();
    QTimer::singleShot(0, this, &SyncFolders::reportJobs);
}

SyncFolders::~SyncFolders()
{
    if (m_control) m_control->stop = true;
}

// ---- The pairs ----

SyncPair* SyncFolders::own(const QString& id)
{
    for (SyncPair& p : m_s.syncPairs)
        if (p.id == id) return &p;
    return nullptr;
}
const SyncPair* SyncFolders::pair(const QString& id) const { return const_cast<SyncFolders*>(this)->own(id); }

const core::SshProfile* SyncFolders::server(const SyncPair& p) const
{
    for (const core::SshProfile& s : std::as_const(m_s.servers))
        if (s.name == p.server) return &s;
    return nullptr;
}

fixes::Place SyncFolders::placeFor(const SyncPair& p) const
{
    const QString why = problem(p);
    if (why.isEmpty()) return {};
    const fixes::Place own = fixes::find(why);                     // (the server's Read Only switch is in the server's settings)
    if (own && own.at != fixes::At::SyncPair) return own;
    return {.at = fixes::At::SyncPair, .item = p.id, .text = why};
}

QString SyncFolders::problem(const SyncPair& p) const
{
    if (m_sample) return {};                        // (its server isn't in the list)
    if (p.pc.isEmpty()) return QStringLiteral("Choose the folder on this PC first.");
    if (!QDir::isAbsolutePath(p.pc)) return QStringLiteral("The folder on this PC needs its whole path, with the drive.");
    if (!server(p)) return p.server.isEmpty() ? QStringLiteral("Choose a server first, with Edit Pair… in the card's menu.") : QStringLiteral("%1 isn't in the list of servers any more. Choose another one with Edit Pair… in the card's menu.").arg(p.server);
    if (p.serverFolder.isEmpty()) return QStringLiteral("Choose the folder on %1 first.").arg(p.server);
    if (!p.serverFolder.startsWith(QLatin1Char('/'))) return QStringLiteral("The folder on %1 needs its whole path, from the first / on.").arg(p.server);
    if (p.serverFolder == QLatin1String("/")) return QStringLiteral("That is all of %1. Choose a folder in it.").arg(p.server);
    QList<Folders> all;
    for (const SyncPair& o : std::as_const(m_s.syncPairs)) all << o.folders();
    if (const auto o = overlap(p.folders(), all, onWindows()))
        return QStringLiteral("One of its folders is also in the pair %1 (%2), and what one of them does the other would undo.").arg(o->other, o->side == Side::Pc ? QDir::toNativeSeparators(o->folder) : o->folder);
    if (const QString locked = ReadOnly::why(p.server); !locked.isEmpty() && p.direction != Direction::ToPc) return locked + QStringLiteral(" Only Get New Files From the Server works with it.");
    return {};
}

void SyncFolders::addPair()
{
    if (m_s.servers.isEmpty()) {
        emit serversWanted();
        return;
    }
    SyncPair p;
    p.server = m_s.currentServer;
    if (!server(p)) p.server = m_s.servers.first().name;
    syncpair::give(&p, ReadOnly::why(p.server).isEmpty() ? syncpair::How::SendNew : syncpair::How::Get);
    auto* d = new PairDialog(this, p, window());
    d->setAttribute(Qt::WA_DeleteOnClose);
    connect(d, &PairDialog::done, this, [this](SyncPair q) {
        q.id = SyncPair::newId();
        store(q);
    });
    d->open();
}

void SyncFolders::editPair(const QString& id)
{
    const SyncPair* p = pair(id);
    if (!p || now(id).phase != Now::Idle) return;
    auto* d = new PairDialog(this, *p, window());
    d->setAttribute(Qt::WA_DeleteOnClose);
    connect(d, &PairDialog::done, this, [this](const SyncPair& q) { if (pair(q.id)) store(q); });
    d->open();
}

void SyncFolders::removePair(const QString& id)
{
    const SyncPair* p = pair(id);
    if (!p) return;
    if (!asks::sure(window(), {QStringLiteral("Remove the pair %1?").arg(p->name), QStringLiteral("Both folders and everything in them stay as they are. They just aren't synced any more."), QStringLiteral("Remove Pair")})) return;
    if (!pair(id)) return;
    stop(id);
    QFile::remove(job(*pair(id)).stateFile);
    const QString key = kBoard + QLatin1Char('/') + id;
    for (QStringList* l : {&m_s.foldedCards, &m_s.lockedCards}) l->removeAll(key);
    for (const bool left : {true, false}) m_s.cardOrder(kBoard, left)->removeAll(id);
    const QString name = pair(id)->name;
    m_s.syncPairs.removeIf([&id](const SyncPair& q) { return q.id == id; });
    m_now.remove(id);
    m_next.remove(id);
    rebuild();
    saveSoon();
    emit stateChanged();
    m_page->tell(QStringLiteral("%1 isn't synced any more. Its files stay on both sides.").arg(name), QStringLiteral("ok"));
}

void SyncFolders::store(const SyncPair& p)
{
    SyncPair* was = own(p.id);
    if (!was) {
        m_s.syncPairs << p;
        plan(p.id);
        rebuild();
        saveSoon();
        emit stateChanged();
        return;
    }
    const SyncPair old = *was;
    *was = p;
    if (old.pc != p.pc || old.server != p.server || old.serverFolder != p.serverFolder) {   // another pair, in truth
        was->looked = {};
        was->differ = -1;
        was->clashes = was->gone = 0;
        m_now.remove(p.id);
    } else if (old.direction != p.direction || old.deletions != p.deletions || old.conflict != p.conflict || old.newOnly != p.newOnly) {
        was->differ = -1;
        m_now[p.id].problem.clear();
    }
    if (old.when != p.when || (p.when == QLatin1String("custom") && !(old.repeat.sameTimes(p.repeat) && old.repeat.chosen == p.repeat.chosen))) {
        plan(p.id);
        m_now[p.id].problem.clear();
    }
    // It runs by itself only once there was a sync by hand: said right here, not at 3:00.
    if (p.when != QLatin1String("hand") && problem(*was).isEmpty() && !syncrun::readState(job(*was)).when.isValid())
        setProblem(p.id, QStringLiteral("Compare and sync it once manually. After that it runs automatically, while " APP_NAME " is running."), false);
    show(p.id);
    showBottom();
    for (const SyncPair& o : std::as_const(m_s.syncPairs))
        if (o.id != p.id) show(o.id);                   // (they may have been in each other's way)
    saveSoon();
    emit stateChanged();
}

void SyncFolders::serversChanged()
{
    rebuild();
    emit stateChanged();
}

void SyncFolders::rebuild()
{
    m_cards.clear();
    delete m_board;
    m_board = nullptr;
    if (!m_s.syncPairs.isEmpty()) {
        m_board = new CardBoard(m_s, kBoard);
        for (const SyncPair& p : std::as_const(m_s.syncPairs)) {
            QVBoxLayout* body = nullptr;
            QLabel* title = nullptr;
            const QString id = p.id;
            QFrame* f = m_board->add(CardBoard::Right, id, &body, &title);
            auto* card = new PairCard(this, id, title);
            body->addWidget(card);
            m_cards.insert(id, card);
            // The pair's own commands and what every card has: with a right click, and with the button beside Hide.
            auto* more = new ToolIcon(QStringLiteral("more"), QStringLiteral("More Commands"));
            more->setAccessibleName(QStringLiteral("More Commands"));
            more->setObjectName(QStringLiteral("cardMore"));   // (flat, and without the room that a tool bar's button has around it)
            more->setSize(20);
            more->setFixedSize(30, 22);                        // (no higher than the title row was)
            m_board->cards()->addToHead(id, more);
            connect(more, &QToolButton::clicked, this, [this, id, f, more] {
                QMenu* m = pairMenu(id, f);
                if (m) m->popup(more->mapToGlobal(QPoint(more->width() - m->sizeHint().width(), more->height() + 4)));
            });
            f->disconnect(SIGNAL(customContextMenuRequested(QPoint)));
            connect(f, &QWidget::customContextMenuRequested, this, [this, id, f](const QPoint& at) {
                if (QMenu* m = pairMenu(id, f)) m->popup(f->mapToGlobal(at));
            });
        }
        m_board->cards()->setMain(m_s.syncPairs.first().id);
        m_board->finish({});
        connect(m_board, &CardBoard::changed, this, &SyncFolders::changed);
        m_pages->widget(1)->layout()->addWidget(m_board);
        for (const SyncPair& p : std::as_const(m_s.syncPairs)) show(p.id);
    }
    m_pages->setCurrentIndex(m_board ? 1 : 0);
    showBottom();
}

QMenu* SyncFolders::pairMenu(const QString& id, QWidget* card)
{
    if (!m_board || !pair(id)) return nullptr;
    QMenu* m = m_board->cards()->menuFor(id, card);
    m->setAttribute(Qt::WA_DeleteOnClose);
    QAction* first = m->actions().value(0);
    const auto entry = [&](const QString& text, const std::function<void()>& run) {
        auto* a = new QAction(text, m);
        connect(a, &QAction::triggered, this, run);
        m->insertAction(first, a);
        return a;
    };
    const bool works = now(id).phase != Now::Idle;
    const QString wait = QStringLiteral("Wait until it's done, or stop it."), why = problem(*pair(id));
    menus::setAvailable(entry(QStringLiteral("Compare…"), [this, id] { compare({id}); }), !works && why.isEmpty(), works ? wait : why);
    menus::setAvailable(entry(QStringLiteral("Last Report…"), [this, id] { showReport(id); }), now(id).report.has_value(), QStringLiteral("It hasn't synced since " APP_NAME " was started."), QStringLiteral("What became of every file in the last sync."));
    menus::setAvailable(entry(QStringLiteral("Edit Pair…"), [this, id] { editPair(id); }), !works, wait, QStringLiteral("Its name, its folders and its server."));
    menus::setAvailable(entry(QStringLiteral("Remove Pair…"), [this, id] { removePair(id); }), !works, wait, QStringLiteral("The files stay on both sides."));
    m->insertSeparator(first);
    return m;
}

void SyncFolders::show(const QString& id)
{
    PairCard* c = m_cards.value(id);
    const SyncPair* p = pair(id);
    if (c && p) c->show(*p, now(id));
}

void SyncFolders::showBottom()
{
    const bool server = !m_s.servers.isEmpty() || m_sample;
    if (!m_board) {
        const QString what = QStringLiteral("New files go from a folder on this PC to one on a server. Files cleared from the PC stay on the server, unless the pair is set to keep both sides the same. Compare… lists everything first.");
        if (server) m_notice->say(QStringLiteral("No Pairs Yet"), what, {{QStringLiteral("Add Pair…"), [this] { addPair(); }, QString()}});
        else m_notice->say(QStringLiteral("No Server Yet"), what, {{QStringLiteral("Add Server…"), [this] { emit serversWanted(); }, QString()}});
    }
    m_bar->setVisible(m_board);
    menus::setAvailable(m_add, server, QStringLiteral("Add a server first."));
    int differ = 0, clashes = 0;
    for (const SyncPair& p : std::as_const(m_s.syncPairs)) {
        differ += qMax(0, p.differ);
        clashes += p.clashes;
    }
    QString text = m_s.syncPairs.isEmpty() ? QString() : countOf(m_s.syncPairs.size(), QStringLiteral("pair"), QStringLiteral("pairs"));
    if (differ > 0) text += QStringLiteral(", %1 to sync").arg(files(differ));
    else if (clashes > 0) text += QStringLiteral(", %1 changed on both sides").arg(files(clashes));
    m_summary->setText(text);
    const QString none = whyNotAll();
    m_all->setEnabled(none.isEmpty());
    m_all->setToolTip(none.isEmpty() ? QStringLiteral("Lists what differs in every pair, in one window. Nothing is changed before it's confirmed there.") : none);
}

QString SyncFolders::whyNotAll() const
{
    if (m_s.syncPairs.isEmpty()) return QStringLiteral("There are no pairs yet.");
    for (const SyncPair& p : std::as_const(m_s.syncPairs))
        if (now(p.id).phase == Now::Idle && problem(p).isEmpty()) return {};
    return busy() ? QStringLiteral("Wait until the pairs are done.") : QStringLiteral("None of the pairs can be compared now. Their cards say why.");
}

void SyncFolders::applyLook()
{
    for (PairCard* c : std::as_const(m_cards)) c->applyLook();
    if (const themes::Theme* t = themes::now()) m_add->setIcon(icons::icon(QStringLiteral("plus"), QColor(t->c(QStringLiteral("text"))), 16));
}

void SyncFolders::resetView()
{
    if (m_board) m_board->cards()->resetView();
}

// ---- Comparing and syncing ----

void SyncFolders::compare(const QStringList& ids)
{
    if (m_compare) {
        m_compare->raise();
        m_compare->activateWindow();
        return;
    }
    QStringList can;
    for (const QString& id : ids)
        if (const SyncPair* p = pair(id); p && problem(*p).isEmpty() && now(id).phase == Now::Idle) can << id;
    if (can.isEmpty()) return;
    m_page->untell();
    m_compare = new SyncCompare(this, can, window());
    m_compare->open();
    m_compare->look();
}

void SyncFolders::compareAll()
{
    QStringList ids;
    for (const SyncPair& p : std::as_const(m_s.syncPairs)) ids << p.id;
    // In the order their cards have.
    if (m_board && m_board->cards()->mover()) {
        QStringList placed = m_board->cards()->mover()->order(QStringLiteral("left")) + m_board->cards()->mover()->order(QStringLiteral("right"));
        placed.removeIf([&ids](const QString& id) { return !ids.contains(id); });
        if (placed.size() == ids.size()) ids = placed;
    }
    compare(ids);
}

void SyncFolders::showReport(const QString& id)
{
    const SyncPair* p = pair(id);
    const Now n = now(id);
    if (p && n.report) (new SyncReport(p->name, p->server, *n.report, window()))->open();
}

syncrun::Job SyncFolders::job(const SyncPair& p) const
{
    syncrun::Job j;
    j.of = p.folders();
    j.rules = p.rules();
    j.unfinished = HalfFiles::all().paths();
    j.stateFile = QDir(appdata::folder()).filePath(QStringLiteral("sync/%1.json").arg(p.id));
    return j;
}

void SyncFolders::look(const QString& id, QWidget* asking, std::function<void(const syncrun::Compared&)> done)
{
    Task t;
    t.id = id;
    t.asking = asking;
    t.asks = asking;
    t.done = std::move(done);
    add(t);
}

void SyncFolders::run(const QString& id, const syncrun::Compared& what, const QList<syncrun::Choice>& choices)
{
    Task t;
    t.id = id;
    t.runs = true;
    t.asking = window();
    t.asks = true;
    t.what = what;
    t.choices = choices;
    add(t);
}

void SyncFolders::add(const Task& t)
{
    m_waiting << t;
    Now& n = m_now[t.id];
    n.phase = Now::Waiting;
    n.paused = false;
    n.speed = n.pace = 0;
    n.progress = {};
    n.byItself = t.byItself;
    if (!t.byItself) n.problem.clear();
    show(t.id);
    if (!m_task) next();
    showBottom();
    emit stateChanged();
}

void SyncFolders::next()
{
    if (m_task) return;
    if (m_waiting.isEmpty()) {
        m_warm.start();
        showBottom();
        return;
    }
    m_task = m_waiting.takeFirst();
    m_warm.stop();
    m_control = std::make_shared<syncrun::Control>();
    const SyncPair* p = pair(m_task->id);
    const QString why = p ? problem(*p) : QStringLiteral("The pair was removed.");
    if (!why.isEmpty()) {
        const Task t = *m_task;
        // (Never from inside add(): the one who asked isn't ready for the answer yet.)
        QTimer::singleShot(0, this, [this, t, why] { refused(t, why); });
        return;
    }
    const core::SshProfile s = *server(*p);
    if (m_connected == s.name && m_conn->isOpen() && m_conn->profile().address() == s.address()) {
        work(*m_task);
        return;
    }
    m_task->fresh = true;
    Now& n = m_now[m_task->id];
    n.phase = Now::Connecting;
    show(m_task->id);
    emit stateChanged();
    const auto done = [this, name = s.name](bool ok, const QString& error) {
        m_connected = ok ? name : QString();
        const Task t = *m_task;
        if (ok && !m_control->stop) work(t);
        else refused(t, m_control->stop ? QString() : error);
    };
    if (m_task->asks && m_task->asking)
        connectServer(m_conn, s, m_task->asking, done, [this](const core::SshProfile& changed) {
            storeServer(m_s.servers, changed);
            saveSoon();
        }, true);
    else connectQuietly(m_conn, s, done);
}

// It didn't even begin. why empty: it was stopped.
void SyncFolders::refused(const Task& t, const QString& why)
{
    if (t.runs) {
        syncrun::Report r;
        r.began = r.ended = QDateTime::currentDateTime();
        r.stopped = why.isEmpty();
        r.halted = why;
        r.left = int(t.choices.size());
        ran(t, r);
    } else {
        syncrun::Compared c;
        c.stopped = why.isEmpty();
        c.why = c.stopped ? QStringLiteral("Stopped.") : why;
        looked(t, c);
    }
}

void SyncFolders::work(const Task& t)
{
    const SyncPair* p = pair(t.id);
    if (!p) return refused(t, QStringLiteral("The pair was removed."));
    Now& n = m_now[t.id];
    n.phase = t.runs ? Now::Running : Now::Looking;
    n.progress = {};
    if (t.runs) n.progress.phase = syncrun::Progress::Copying;
    show(t.id);
    emit stateChanged();
    m_since.start();
    m_sinceBytes = m_sinceSent = 0;
    m_control->tell = [self = QPointer<SyncFolders>(this), id = t.id](const syncrun::Progress& g) {
        QMetaObject::invokeMethod(qApp, [self, id, g] { if (self) self->progress(id, g); }, Qt::QueuedConnection);
    };
    const syncrun::Job j = job(*p);
    const auto control = m_control;
    if (!t.runs) {
        struct Looked {
            syncrun::Compared c;
            bool lost = false;
        };
        m_conn->run<Looked>([j, control](core::SshSession& s) {
            Looked l;
            l.c = syncrun::compare(s, j, *control);
            l.lost = !l.c.ok && !l.c.stopped && (s.lost() || !s.isConnected());
            return l;
        }, [this](const Looked& l) {
            const Task now = *m_task;
            if (l.lost && !now.fresh) {          // the line from before had gone dead meanwhile: once more, with a new one
                m_connected.clear();
                m_task.reset();
                m_waiting.prepend(now);
                next();
                return;
            }
            if (l.lost) m_connected.clear();
            looked(now, l.c);
        });
        return;
    }
    // A line that breaks is made again, with the password as it was typed.
    const core::SshProfile s = *server(*p);
    const QString secret = m_conn->secret(), known = knownHostsFile();
    m_conn->run<syncrun::Report>([j, control, what = t.what, choices = t.choices, s, secret, known](core::SshSession& session) {
        return syncrun::run(session, j, what, choices, *control, [s, secret, known](core::SshSession& x) {
            QString error;
            return x.connect(s, secret, known, false, &error);
        });
    }, [this](const syncrun::Report& r) { ran(*m_task, r); });
}

void SyncFolders::progress(const QString& id, const syncrun::Progress& g)
{
    if (!m_task || m_task->id != id) return;
    Now& n = m_now[id];
    n.progress = g;
    if (const qint64 ms = m_since.elapsed(); ms >= 1000) {
        const auto smooth = [&](double before, qint64 more) {
            const double now = double(qMax<qint64>(0, more)) * 1000 / double(ms);
            return n.paused || g.away ? 0 : before > 0 ? before * 0.6 + now * 0.4 : now;
        };
        n.speed = smooth(n.speed, g.sent() - m_sinceSent);
        n.pace = smooth(n.pace, g.bytes - m_sinceBytes);
        m_since.restart();
        m_sinceBytes = g.bytes;
        m_sinceSent = g.sent();
    }
    show(id);
    emit stateChanged();
}

void SyncFolders::took(const SyncPair& pair, const syncrun::Compared& c)
{
    SyncPair* p = own(pair.id);
    if (!p) return;
    tally(c.plan, {}, p);
    p->looked = QDateTime::currentDateTime();
    // Nothing to do at all: that is a sync, too, and what the next look compares with.
    if (p->differ + p->clashes + p->gone == 0) syncrun::remember(job(*p), c);
    saveSoon();
}

void SyncFolders::setProblem(const QString& id, const QString& text, bool bad)
{
    Now& n = m_now[id];
    n.problem = text;
    n.bad = bad;
}

void SyncFolders::looked(const Task& t, const syncrun::Compared& c)
{
    m_now[t.id].phase = Now::Idle;
    m_now[t.id].ran = false;
    const SyncPair* p = pair(t.id);
    const QString before = m_told.value(t.id);
    // By itself: what has to be looked at stands on its card, and once in Activity.
    const auto wait = [&](const QString& text, bool bad) {
        setProblem(t.id, text, bad);
        const QString job = QStringLiteral("sync/") + t.id;
        if (bad) Jobs::it()->failed(job, text, QStringLiteral("%1 wasn't synced").arg(p->name), placeFor(*p));
        else {
            Jobs::it()->drop(job);
            if (text != before) Jobs::it()->look(m_page->key(), QStringLiteral("Sync Folders: %1 needs a look").arg(p->name), text);
        }
        if (text != before) m_page->log(QStringLiteral("Sync Folders, %1: %2").arg(p->name, text));
        m_told[t.id] = text;
    };
    if (p) {
        if (c.ok) {
            took(*p, c);
            m_now[t.id].problem.clear();
        } else if (!c.stopped) {
            if (t.byItself) wait(c.why, true);
            else setProblem(t.id, c.why, true);
        }
        if (c.ok && t.byItself) {
            Totals all;
            QList<syncrun::Choice> choices;
            for (const Row& r : c.plan.rows) {
                if (r.action == Do::Skip || r.action == Do::Ask) continue;
                all.add(r, r.action, c.rules);
                choices.append({r, r.action});
            }
            if (!choices.isEmpty() && !c.last.when.isValid()) wait(QStringLiteral("Compare and sync it once manually. After that it runs automatically, while " APP_NAME " is running."), false);
            else if (tooManyForUnwatched(all, c.plan.files)) wait(QStringLiteral("It didn't run automatically: it would move %1 to the Trash. Compare… shows which, and syncs them if that's right.").arg(files(all.trashed())), false);
            else if (!choices.isEmpty()) {
                m_told.remove(t.id);
                Task run;
                run.id = t.id;
                run.runs = run.byItself = true;
                run.what = c;
                run.choices = choices;
                m_waiting.prepend(run);
                m_now[t.id].phase = Now::Waiting;
            } else m_told.remove(t.id);
        }
    }
    show(t.id);
    ended();
    if (t.done) t.done(c);
}

void SyncFolders::ran(const Task& t, const syncrun::Report& r)
{
    Now& n = m_now[t.id];
    n.phase = Now::Idle;
    n.paused = false;
    n.ran = true;
    if (SyncPair* p = own(t.id)) {
        n.report = r;
        QSet<QString> done;
        for (const auto& f : r.files)
            if (f.how == syncrun::Report::Done || f.how == syncrun::Report::Beside) done.insert(f.path);
        tally(t.what.plan, done, p);
        p->looked = QDateTime::currentDateTime();
        saveSoon();
        const int failed = r.count(syncrun::Report::Failed);
        QString text = SyncReport::summary(r, p->server);
        if (r.stopped) text = QStringLiteral("Stopped. ") + text;
        if (!r.halted.isEmpty()) {
            setProblem(t.id, r.halted, true);
            text = (r.done() > 0 ? text + QLatin1Char(' ') : QString()) + r.halted;
        } else if (failed > 0) setProblem(t.id, failed == 1 ? QStringLiteral("1 file didn't work.") : QStringLiteral("%1 files didn't work.").arg(core::fmt::count(failed)), false);
        const QString said = QStringLiteral("%1: %2").arg(p->name, text);
        const QString job = QStringLiteral("sync/") + t.id;
        if (r.stopped) Jobs::it()->drop(job);
        else if (!r.halted.isEmpty()) Jobs::it()->failed(job, text, QStringLiteral("%1 wasn't synced completely").arg(p->name), placeFor(*p));
        else if (failed > 0) Jobs::it()->failed(job, QStringLiteral("%1 The report on its card says why.").arg(failed == 1 ? QStringLiteral("1 file didn't work.") : QStringLiteral("%1 files didn't work.").arg(core::fmt::count(failed))),
                                                QStringLiteral("%1 wasn't synced completely").arg(p->name));
        else Jobs::it()->done(job, text.endsWith(QLatin1Char('.')) ? text.chopped(1) : text, QStringLiteral("%1 is synced").arg(p->name));
        const auto report = [this, id = t.id] { showReport(id); };
        if (!r.halted.isEmpty() && !t.byItself) m_page->failAt(said, placeFor(*p));
        else {
            m_page->log(QStringLiteral("Sync Folders, ") + said);
            if (!t.byItself) m_page->tell(said, failed > 0 || r.stopped ? QStringLiteral("warn") : QStringLiteral("ok"), QStringLiteral("Report…"), report);
        }
        // The first few that didn't work, by name; all of them are in the report.
        int named = 0;
        for (const auto& f : r.files)
            if (f.how == syncrun::Report::Failed && ++named <= 5) m_page->log(QStringLiteral("    %1: %2").arg(f.path, f.text));
    }
    show(t.id);
    ended();
}

void SyncFolders::ended()
{
    m_task.reset();
    m_control.reset();
    next();
    showBottom();
    emit stateChanged();
}

void SyncFolders::stop(const QString& id)
{
    const auto dropped = [this](const Task& t) {
        m_now[t.id].phase = Now::Idle;
        show(t.id);
        syncrun::Compared c;
        c.stopped = true;
        c.why = QStringLiteral("Stopped.");
        if (t.done) t.done(c);
    };
    for (qsizetype i = m_waiting.size() - 1; i >= 0; --i)
        if (m_waiting.at(i).id == id) dropped(m_waiting.takeAt(i));
    if (m_task && m_task->id == id && m_control) {
        m_control->stop = true;
        m_control->pause = false;
        if (now(id).phase == Now::Connecting) m_conn->cut();
        // A server that doesn't answer any more would hold it up for half a minute.
        const std::weak_ptr<syncrun::Control> mine = m_control;
        QTimer::singleShot(kStuckMs, this, [this, mine] { if (!mine.expired() && mine.lock() == m_control) m_conn->cut(), m_connected.clear(); });
    }
    showBottom();
    emit stateChanged();
}

void SyncFolders::pause(const QString& id, bool on)
{
    if (!m_task || m_task->id != id || !m_control) return;
    m_control->pause = on;
    m_now[id].paused = on;
    m_now[id].speed = m_now[id].pace = 0;
    m_since.restart();                      // (the pause isn't part of the speed)
    show(id);
    emit stateChanged();
}

void SyncFolders::stopAll()
{
    for (const SyncPair& p : QList<SyncPair>(m_s.syncPairs)) stop(p.id);
}

bool SyncFolders::running() const { return m_task && m_task->runs; }

QList<Page::Doing> SyncFolders::doing() const
{
    if (!running()) return {};
    const Now n = now(m_task->id);
    const auto& g = n.progress;
    return {{QStringLiteral("Sync"), g.path.isEmpty() ? QStringLiteral("Starting") : g.path.section(QLatin1Char('/'), -1), g.allBytes > 0 ? double(g.bytes) / double(g.allBytes) : -1, n.speed}};
}

QStringList SyncFolders::serversAtWork() const
{
    QStringList l;
    for (const SyncPair& p : std::as_const(m_s.syncPairs))
        if (m_task && m_task->id == p.id) l << p.server;
    return l;
}

QString SyncFolders::statusText() const
{
    if (!m_task) return {};
    return now(m_task->id).phase == Now::Connecting ? QStringLiteral("● Connecting") : m_task->runs ? QStringLiteral("● Syncing") : QStringLiteral("● Comparing");
}

// ---- By itself ----

void SyncFolders::plan(const QString& id)
{
    const SyncPair* p = pair(id);
    if (!p) return;
    const QDateTime at = syncpair::nextRun(p->when, p->ran, QDateTime::currentDateTime(), p->repeat);
    if (at.isValid()) m_next[id] = at;
    else m_next.remove(id);
}

void SyncFolders::runNow(const QString& id)
{
    SyncPair* p = own(id);
    if (!p || m_compare || now(id).phase != Now::Idle || !problem(*p).isEmpty()) return;
    p->ran = QDateTime::currentDateTime();
    plan(id);
    saveSoon();
    Task t;
    t.id = id;
    t.byItself = true;
    add(t);
}

void SyncFolders::reportJobs()
{
    if (m_sample) return;
    QList<Jobs::Job> l;
    for (const SyncPair& p : std::as_const(m_s.syncPairs)) {
        const Now n = now(p.id);
        const bool works = m_task && m_task->id == p.id;
        const auto waits = std::find_if(m_waiting.cbegin(), m_waiting.cend(), [&p](const Task& t) { return t.id == p.id; });
        Jobs::Job j;
        j.id = QStringLiteral("sync/") + p.id;
        j.page = m_page->key();
        j.icon = QStringLiteral("transfer");
        j.title = QStringLiteral("Sync: %1").arg(p.name);
        j.show = [this, page = m_page->key()] {
            emit Jobs::it()->wanted(page, QString(), QString());
            emit wanted();
        };
        if (works && (m_task->runs || m_task->byItself)) {
            const auto& g = n.progress;
            const bool looks = n.phase != Now::Running;
            QStringList d;
            if (n.phase == Now::Connecting || g.away) d << QStringLiteral("Connecting to %1").arg(p.server);
            else if (looks) d << QStringLiteral("Comparing with %1").arg(p.server);
            else d << (g.allFiles > 0 ? QStringLiteral("%1 of %2 with %3").arg(core::fmt::count(g.files), files(g.allFiles), p.server) : QStringLiteral("With %1").arg(p.server));
            if (!looks && !n.paused && n.speed > 0) d << core::fmt::speed(n.speed);
            j.detail = d.join(QStringLiteral(", "));
            j.state = n.paused ? Jobs::State::Paused : Jobs::State::Running;
            if (!looks && g.allBytes > 0) j.share = double(g.bytes) / double(g.allBytes);
            if (!looks && !n.paused && n.pace > 0) j.left = qint64(double(g.allBytes - g.bytes) / n.pace);
            if (!looks) {
                j.pause = [this, id = p.id] { pause(id, true); };
                j.resume = [this, id = p.id] { pause(id, false); };
            }
            j.stop = [this, id = p.id] { stop(id); };
            j.stopTip = QStringLiteral("Stop. What is copied so far stays, and the next run goes on from there.");
        } else if (waits != m_waiting.cend() && (waits->runs || waits->byItself)) {
            j.state = Jobs::State::Waiting;
            j.detail = QStringLiteral("Starts when the pair before it is done");
            j.stop = [this, id = p.id] { stop(id); };
        } else if (n.phase == Now::Idle && m_next.value(p.id).isValid() && problem(p).isEmpty()) {
            j.state = Jobs::State::Waiting;
            j.at = m_next.value(p.id);
            j.start = [this, id = p.id] { runNow(id); };
        } else continue;
        l << j;
    }
    Jobs::it()->all(this, QStringLiteral("sync/"), l);
}

void SyncFolders::runDue(const QDateTime& now)
{
    if (m_compare) return;                              // what's being looked at there mustn't change under it
    for (SyncPair& p : m_s.syncPairs) {
        const QDateTime at = m_next.value(p.id);
        if (!at.isValid() || at > now || m_now.value(p.id).phase != Now::Idle) continue;
        p.ran = now;
        m_next[p.id] = syncpair::nextRun(p.when, p.ran, now, p.repeat);
        saveSoon();
        if (!problem(p).isEmpty()) continue;            // (its card says it already)
        Task t;
        t.id = p.id;
        t.byItself = true;
        add(t);
    }
}

// ---- For pictures ----

void SyncFolders::showSample(int window)
{
    m_sample = true;
    const QString server = m_s.servers.isEmpty() ? QStringLiteral("Media Server") : m_s.servers.first().name;
    const auto make = [&](const char* id, const char* name, const char* pc, const char* there, Direction d, Deletions x, const char* when) {
        SyncPair p;
        p.id = QLatin1String(id);
        p.name = QLatin1String(name);
        p.pc = QLatin1String(pc);
        p.server = server;
        p.serverFolder = QLatin1String(there);
        p.direction = d;
        p.deletions = x;
        p.when = QLatin1String(when);
        p.differ = 0;
        return p;
    };
    const QDate today = QDate::currentDate();
    // (Music is as most are when several PCs add to it, Audiobooks as a new pair starts.)
    SyncPair music = make("music", "Music", "E:/Media/Music", "/srv/media/Music", Direction::Both, Deletions::Never, "night");
    music.differ = 14;
    music.clashes = 2;
    music.conflict = Conflict::Ask;
    music.looked = QDateTime(today, QTime(9, 0));
    SyncPair books = make("books", "Audiobooks", "E:/Media/Audiobooks", "/srv/media/Audiobooks", Direction::ToServer, Deletions::Never, "hour");
    syncpair::give(&books, syncpair::How::SendNew);
    books.looked = QDateTime(today, QTime(9, 0));
    SyncPair phone = make("phone", "Phone Photos", "E:/Pictures/Phone", "/srv/media/Phone Photos", Direction::ToPc, Deletions::Never, "hand");
    phone.looked = QDateTime(today.addDays(-9), QTime(20, 15));
    m_s.syncPairs = {music, books, phone};
    m_next.clear();
    rebuild();
    emit stateChanged();
    if (window != 1) return;

    // What differs in Music.
    const auto at = [](int y, int m, int d) { return QDateTime(QDate(y, m, d), QTime(12, 0)).toSecsSinceEpoch(); };
    const auto mb = [](double n) { return qint64(n * 1000 * 1000); };
    const qint64 d30 = at(2026, 12, 30), d29 = at(2026, 12, 29), d28 = at(2026, 12, 28), d27 = at(2026, 12, 27), spring = at(2026, 3, 4), winter = at(2026, 2, 11), may = at(2026, 5, 2);
    syncrun::Compared c;
    c.ok = true;
    c.rules = music.rules();
    c.rules.conflict = Conflict::Ask;                   // (two that need a choice)
    c.last.when = QDateTime(QDate(2026, 12, 26), QTime(3, 0));
    const auto both = [&](const QString& path, std::optional<File> pc, std::optional<File> there, std::optional<Known> was = {}) {
        if (pc) c.pc.files.insert(path, *pc);
        if (there) c.server.files.insert(path, *there);
        if (was) c.last.files.insert(path, *was);
    };
    const auto text = [](const char* s) { return QString::fromUtf8(s); };
    both(text("Scott Joplin/Maple Leaf Rag.flac"), File{mb(31.2), d30}, {});
    both(text("Scott Joplin/The Entertainer.flac"), File{mb(28.7), d30}, {});
    both(text("Bessie Smith/St. Louis Blues.flac"), File{mb(26.4), d29}, {});
    both(text("Bessie Smith/Downhearted Blues.flac"), File{mb(25.8), d29}, {});
    both(text("Ma Rainey/See See Rider.flac"), File{mb(24.1), d30}, {});
    both(text("Fats Waller/Ain't Misbehavin'.flac"), {}, File{mb(27.9), d28});
    both(text("Fats Waller/Handful of Keys.flac"), {}, File{mb(22.3), d28});
    both(text("Fats Waller/Honeysuckle Rose.flac"), {}, File{mb(26.0), d28});
    both(text("King Oliver/Dipper Mouth Blues.flac"), {}, File{mb(19.8), d28});
    both(text("King Oliver/Snake Rag.flac"), {}, File{mb(21.6), d28});
    both(text("King Oliver/cover.jpg"), {}, File{mb(1.4), d28});
    const File vesti{mb(21.7), spring}, cover{mb(0.8), spring}, memphis{mb(24.4), winter}, swanee{mb(20.9), may}, nobody{mb(18.2), may}, list{mb(0.1), spring}, stomp{mb(23.1), spring};
    both(text("Enrico Caruso/Vesti la Giubba.flac"), File{mb(22.9), d30}, vesti, Known{vesti, vesti});
    both(text("Enrico Caruso/cover.jpg"), File{mb(1.1), d30}, cover, Known{cover, cover});
    both(text("W. C. Handy/Memphis Blues.flac"), memphis, File{mb(25.2), d27}, Known{memphis, memphis});
    both(text("playlist.m3u"), File{mb(0.1) + 40, d30}, File{mb(0.1) + 25, d29}, Known{list, list});
    both(text("Jelly Roll Morton/Black Bottom Stomp.flac"), File{mb(23.3), d29}, File{mb(23.8), d28}, Known{stomp, stomp});
    both(text("Al Jolson/Swanee.flac"), swanee, {}, Known{swanee, swanee});
    both(text("Bert Williams/Nobody.flac"), {}, nobody, Known{nobody, nobody});
    for (int i = 1; i <= 951; ++i) {
        const File f{mb(20) + i * 7919, may};
        both(QStringLiteral("Sousa Band/Side %1.flac").arg(i, 3, 10, QLatin1Char('0')), f, f, Known{f, f});
    }
    c.at = music.looked;
    c.plan = core::sync::plan(c.pc, c.server, c.last, c.rules);
    m_compare = new SyncCompare(this, {music.id}, this->window());
    if (this->window()->testAttribute(Qt::WA_DontShowOnScreen)) m_compare->setAttribute(Qt::WA_DontShowOnScreen);
    m_compare->open();
    m_compare->take(music.id, c);
}
