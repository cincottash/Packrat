#include "FileJobs.h"

#include "FileIcons.h"
#include "FilesChrome.h"
#include "Themes.h"
#include "core/FileKinds.h"
#include "core/Format.h"

#include <QCoreApplication>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QProgressBar>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace {
bool within(const QString& path, const QString& folder)
{
    return path == folder || folder == QLatin1String("/") || (path.size() > folder.size() && path.startsWith(folder) && path.at(folder.size()) == QLatin1Char('/'));
}

QColor color(const char* key)
{
    const themes::Theme* t = themes::now();
    return t ? QColor(t->c(QString::fromLatin1(key))) : QColor(Qt::gray);
}

// A shade more than a card, so that it stands out from what it floats over (as the bubble).
QColor lifted()
{
    const QColor c = color("card"), t = color("text");
    const auto mix = [](int a, int b) { return int(a * 0.07 + b * 0.93 + 0.5); };
    return QColor(mix(t.red(), c.red()), mix(t.green(), c.green()), mix(t.blue(), c.blue()));
}

QProgressBar* thinBar()
{
    auto* b = new QProgressBar;
    b->setRange(0, 1000);
    b->setTextVisible(false);
    return b;
}

void showShare(QProgressBar* b, const FileJobs::Job& j)
{
    const double share = j.running ? j.share() : 0;
    if (share < 0) {   // busy, how long isn't known
        if (b->maximum() != 0) b->setRange(0, 0);
        return;
    }
    if (b->maximum() == 0) b->setRange(0, 1000);
    b->setValue(int(share * 1000));
}
}  // namespace

// ---------------------------------------------------------------------------------------------------------------

QString FileJobs::Job::facts() const
{
    if (stopping) return QStringLiteral("Stopping…");
    if (!running) return QStringLiteral("Waiting");
    if (total <= 0) return {};
    QStringList f{core::fmt::percent(double(done) * 100 / double(total))};
    if (speed > 0) {
        f << core::fmt::speed(speed);
        if (done < total) f << QStringLiteral("%1 left").arg(core::fmt::timeLeft(qint64(double(total - done) / speed)));
    }
    return f.join(QStringLiteral(", "));
}

FileJobs::FileJobs(SshConnection* page, QObject* parent) : QObject(parent), m_page(page) {}

FileJobs::~FileJobs() { close(); }

const FileJobs::Job* FileJobs::inTheWay(const QStringList& paths, bool changes) const
{
    const auto meets = [&paths](const QStringList& held) {
        for (const QString& h : held)
            for (const QString& p : paths)
                if (within(h, p) || within(p, h)) return true;
        return false;
    };
    for (const Job& j : m_jobs)
        if (meets(j.changes) || (changes && meets(j.reads))) return &j;
    return nullptr;
}

FileJobs::Job* FileJobs::find(int id)
{
    for (Job& j : m_jobs)
        if (j.id == id) return &j;
    return nullptr;
}

FileJobs::Plan* FileJobs::plan(int id)
{
    for (const auto& p : std::as_const(m_plans))
        if (p->id == id) return p.get();
    return nullptr;
}

void FileJobs::remove(int id)
{
    m_jobs.removeIf([id](const Job& j) { return j.id == id; });
    m_plans.removeIf([id](const std::shared_ptr<Plan>& p) { return p->id == id; });
}

int FileJobs::put(Job job, Work work, std::function<void()> dropped)
{
    job.id = ++m_last;
    job.running = job.stopping = false;
    auto p = std::make_shared<Plan>();
    p->id = job.id;
    p->work = std::move(work);
    p->dropped = std::move(dropped);
    p->stop = std::make_shared<std::atomic_bool>(false);
    m_plans << p;
    m_jobs << job;
    next();
    emit changed();
    return job.id;
}

void FileJobs::start()
{
    m_noMore = false;
    if (m_lines.isEmpty()) {
        m_lines << Line();
        openLine(0);
    }
}

void FileJobs::openLine(int i)
{
    auto* c = new SshConnection(this);
    m_lines[i].c = c;
    m_lines[i].opening = true;
    c->openLike(*m_page, [this, c, round = m_round](const SshConnection::Opened& o) {
        if (round != m_round) return;
        for (qsizetype n = 0; n < m_lines.size(); ++n) {
            if (m_lines.at(n).c != c) continue;
            if (o.ok) {
                m_lines[n].opening = false;
                m_lines[n].ready = true;
                m_lines[n].idle.start();
            } else {   // the server takes no more: what there is has to do
                m_lines.removeAt(n);
                m_noMore = true;
                c->cut();
                c->deleteLater();
            }
            break;
        }
        next();
        emit changed();
    });
}

bool FileJobs::onThePagesLine() const
{
    for (const Line& l : m_lines)
        if (l.c == m_page && l.job != 0) return true;
    return false;
}

// Starts what can start: at most one long job and one short one at a time.
void FileJobs::next()
{
    if (!m_page->isOpen()) return;
    bool long_ = false, quick = false;
    for (const Job& j : std::as_const(m_jobs))
        if (j.running) (j.quick ? quick : long_) = true;
    for (Job& j : m_jobs) {
        if (j.running || (j.quick ? quick : long_)) continue;
        (j.quick ? quick : long_) = true;   // the ones after it wait for it, also while its line is being opened
        int free = -1;
        bool own = false, opening = false;
        for (int i = 0; i < m_lines.size(); ++i) {
            const Line& l = m_lines.at(i);
            own = own || l.c != m_page;
            opening = opening || l.opening;
            if (l.ready && l.job == 0 && l.c != m_page) free = i;
        }
        if (free < 0 && opening) continue;
        if (free < 0 && !m_noMore && m_lines.size() < 2) {
            m_lines << Line();
            openLine(int(m_lines.size()) - 1);
            continue;
        }
        if (free < 0 && (j.quick || !own)) {   // on the page's own line
            for (int i = 0; i < m_lines.size(); ++i)
                if (m_lines.at(i).c == m_page) free = m_lines.at(i).job == 0 ? i : -2;
            if (free == -1) {
                Line l;
                l.c = m_page;
                l.ready = true;
                l.idle.start();
                m_lines << l;
                free = int(m_lines.size()) - 1;
            }
        }
        if (free >= 0) run(free, &j);
    }
}

void FileJobs::run(int line, Job* job)
{
    Line& l = m_lines[line];
    l.job = job->id;
    job->running = true;
    Plan* p = plan(job->id);
    p->time.start();
    const int id = job->id;
    QPointer<FileJobs> self(this);
    Control c;
    c.stop = p->stop;
    auto last = std::make_shared<QElapsedTimer>();
    c.tell = [self, id, last](qint64 done, qint64 total) {
        if (last->isValid() && last->elapsed() < 150 && done < total) return;
        last->start();
        QMetaObject::invokeMethod(qApp, [self, id, done, total] { if (self) self->at(id, done, total); }, Qt::QueuedConnection);
    };
    struct Out {
        bool dead = false;
        std::function<void()> then;
    };
    const bool look = l.c != m_page && l.idle.elapsed() > 15000;   // is it still there? (a server that was started again, a PC that slept)
    SshConnection* on = l.c;
    on->run<Out>([work = p->work, c, look](core::SshSession& s) {
        Out o;
        QString e;
        if (look && s.realPath(QStringLiteral("."), &e).isEmpty()) {
            o.dead = true;
            return o;
        }
        o.then = work(s, c);
        return o;
    }, [this, id, on, round = m_round](const Out& o) {
        if (round != m_round) return;
        for (qsizetype n = 0; n < m_lines.size(); ++n) {
            if (m_lines.at(n).c != on) continue;
            m_lines[n].job = 0;
            m_lines[n].idle.start();
            if (on == m_page) m_lines.removeAt(n);
            else if (o.dead) {
                m_lines.removeAt(n);
                on->cut();
                on->deleteLater();
            }
            break;
        }
        if (Plan* p = plan(id); o.dead && p && !p->retried) {   // once more, over a new line
            p->retried = true;
            if (Job* j = find(id)) j->running = false;
        } else {
            const Job* was = find(id);
            const Job job = was ? *was : Job();
            const bool stopped = p && *p->stop;
            const auto dropped = p ? p->dropped : std::function<void()>();
            remove(id);
            m_wrong.clear();
            if (o.then) o.then();
            else if (dropped) dropped();
            if (!o.then && m_wrong.isEmpty()) m_wrong = QStringLiteral("The connection to the server was lost.");
            if (job.id) emit ended(job, stopped, m_wrong);
        }
        if (round != m_round) return;   // (what followed may have disconnected)
        next();
        emit changed();
    });
}

void FileJobs::at(int id, qint64 done, qint64 total)
{
    Job* j = find(id);
    Plan* p = plan(id);
    if (!j || !p || !j->running || total <= 0) return;
    j->done = qMin(done, total);
    j->total = total;
    const qint64 now = p->time.elapsed();
    if (now - p->markAt >= 700) {   // the speed of the last moments, evened out
        const double speed = double(done - p->mark) * 1000.0 / double(now - p->markAt);
        j->speed = j->speed > 0 ? j->speed * 0.7 + speed * 0.3 : speed;
        p->mark = done;
        p->markAt = now;
    }
    emit moved();
}

void FileJobs::stop(int id)
{
    Job* j = find(id);
    Plan* p = plan(id);
    if (!j || !p) return;
    *p->stop = true;
    if (j->running) {
        j->stopping = true;
    } else {
        const auto dropped = p->dropped;
        remove(id);
        if (dropped) dropped();
    }
    emit changed();
}

void FileJobs::stopAll()
{
    QList<int> ids;
    for (const Job& j : std::as_const(m_jobs)) ids << j.id;
    for (auto it = ids.crbegin(); it != ids.crend(); ++it) stop(*it);   // the waiting ones first, so none begins
}

void FileJobs::close()
{
    ++m_round;
    QList<std::function<void()>> dropped;
    for (const auto& p : std::as_const(m_plans)) {
        *p->stop = true;
        if (p->dropped) dropped << p->dropped;
    }
    m_plans.clear();
    m_jobs.clear();
    for (const Line& l : std::as_const(m_lines))
        if (l.c != m_page) {
            l.c->cut();
            l.c->deleteLater();
        }
    m_lines.clear();
    m_noMore = false;
    for (const auto& d : std::as_const(dropped)) d();
    emit changed();
}

// ---------------------------------------------------------------------------------------------------------------

JobsPanel::JobsPanel(FileJobs* jobs, QWidget* page) : QFrame(page), m_jobs(jobs), m_page(page)
{
    setObjectName(QStringLiteral("jobsPanel"));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 12, 10, 12);
    v->setSpacing(10);
    auto* head = new QHBoxLayout;
    m_title = new QLabel;
    m_title->setObjectName(QStringLiteral("value"));
    m_stopAll = new ToolIcon(QStringLiteral("close"), QStringLiteral("Hide This List"));
    m_stopAll->setSize(14);
    connect(m_stopAll, &QToolButton::clicked, this, &QWidget::hide);
    head->addWidget(m_title, 1);
    head->addWidget(m_stopAll);
    v->addLayout(head);
    m_list = new QVBoxLayout;
    m_list->setSpacing(12);
    v->addLayout(m_list);
    page->installEventFilter(this);
    hide();
}

void JobsPanel::fill(Row& r, const FileJobs::Job& j)
{
    r.id = j.id;
    if (r.drawn != j.icon) {
        r.drawn = j.icon;
        r.icon->setPixmap(icons::pixmap(j.icon, icons::colorOf(core::files::Kind::Folder, window()->palette()), 16, devicePixelRatioF()));
    }
    r.what->setText(j.what);
    r.facts->setText(j.running && j.facts().isEmpty() ? QStringLiteral("Running") : j.facts());
    showShare(r.bar, j);
    r.stop->setToolTip(j.running ? QStringLiteral("Stop") : QStringLiteral("Take It Out of the List"));
    r.stop->setEnabled(!j.stopping);
}

void JobsPanel::refresh()
{
    const QList<FileJobs::Job>& all = m_jobs->jobs();
    if (all.isEmpty()) {
        hide();
        return;
    }
    if (!isVisibleTo(m_page)) return;
    const int waiting = int(std::count_if(all.cbegin(), all.cend(), [](const FileJobs::Job& j) { return !j.running; }));
    const int running = int(all.size()) - waiting;
    m_title->setText(waiting == 0 ? core::fmt::countOf(running, QStringLiteral("Job Running"), QStringLiteral("Jobs Running"))
                                  : QStringLiteral("%1 Running, %2 Waiting").arg(running).arg(waiting));
    const bool other = m_rows.size() != all.size();
    while (m_rows.size() > all.size()) {
        const Row r = m_rows.takeLast();
        m_list->removeWidget(r.box);
        r.box->hide();
        r.box->deleteLater();
    }
    while (m_rows.size() < all.size()) {
        Row r;
        r.box = new QWidget;
        auto* g = new QGridLayout(r.box);
        g->setContentsMargins(0, 0, 0, 0);
        g->setHorizontalSpacing(10);
        g->setVerticalSpacing(5);
        r.icon = new QLabel;
        r.icon->setFixedSize(16, 16);
        r.what = new ElideLabel(Qt::ElideMiddle);
        r.what->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        r.facts = new QLabel;
        r.facts->setObjectName(QStringLiteral("muted"));
        r.bar = thinBar();
        r.stop = new ToolIcon(QStringLiteral("close"), QStringLiteral("Stop"));
        r.stop->setSize(14);
        g->addWidget(r.icon, 0, 0, Qt::AlignVCenter);
        g->addWidget(r.what, 0, 1);
        g->addWidget(r.stop, 0, 2);
        g->addWidget(r.bar, 1, 1);
        g->addWidget(r.facts, 2, 1);
        g->setColumnStretch(1, 1);
        connect(r.stop, &QToolButton::clicked, this, [this, box = r.box] {
            for (const Row& x : std::as_const(m_rows))
                if (x.box == box) {
                    m_jobs->stop(x.id);
                    return;
                }
        });
        m_list->addWidget(r.box);
        m_rows << r;
    }
    for (int i = 0; i < m_rows.size(); ++i) fill(m_rows[i], all.at(i));
    if (other) place();
}

QStringList JobsPanel::texts() const
{
    QStringList t;
    for (const Row& r : m_rows) t << r.what->text() + QStringLiteral(": ") + r.facts->text();
    return t;
}

void JobsPanel::openOver(QWidget* strip)
{
    m_over = strip;
    show();
    refresh();
    place();
    raise();
}

void JobsPanel::place()
{
    if (!m_over) return;
    layout()->invalidate();
    layout()->activate();
    const int w = qMin(420, m_page->width() - 24);
    const int h = qMin(layout()->sizeHint().height(), m_page->height() - 60);
    const QPoint corner = m_over->mapTo(m_page, QPoint(m_over->width(), 0));
    setGeometry(qBound(8, corner.x() - w, m_page->width() - w - 12), qMax(8, corner.y() - h - 14), w, h);
}

bool JobsPanel::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_page && e->type() == QEvent::Resize && !isHidden()) QTimer::singleShot(0, this, [this] { place(); });
    return QFrame::eventFilter(o, e);
}

void JobsPanel::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor m = color("muted"), c = color("card");
    p.setPen(QPen(QColor((m.red() + c.red()) / 2, (m.green() + c.green()) / 2, (m.blue() + c.blue()) / 2), 1));
    p.setBrush(lifted());
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 10, 10);
}

// ---------------------------------------------------------------------------------------------------------------

JobsStrip::JobsStrip(FileJobs* jobs, QWidget* page) : m_jobs(jobs), m_page(page)
{
    setObjectName(QStringLiteral("jobsStrip"));
    setCursor(Qt::PointingHandCursor);
    setToolTip(QStringLiteral("Shows everything that runs or waits."));
    m_panel = new JobsPanel(jobs, page);
    m_row = new QHBoxLayout(this);
    m_row->setContentsMargins(0, 0, 0, 0);
    m_row->setSpacing(9);
    m_icon = new QLabel;
    m_icon->setFixedSize(15, 15);
    m_what = new ElideLabel(Qt::ElideMiddle);
    m_bar = thinBar();
    m_bar->setFixedWidth(130);
    m_facts = new QLabel;
    m_facts->setObjectName(QStringLiteral("muted"));
    m_all = new ToolIcon(QStringLiteral("fold"), QStringLiteral("Everything That Runs or Waits"));
    m_all->setSize(14);
    m_stop = new ToolIcon(QStringLiteral("close"), QStringLiteral("Stop"));
    m_stop->setSize(14);
    for (QWidget* w : QList<QWidget*>{m_icon, m_what, m_bar, m_facts, m_all, m_stop}) m_row->addWidget(w);
    m_row->setStretchFactor(m_what, 1);
    connect(m_all, &QToolButton::clicked, this, [this] { toggle(); });
    connect(m_stop, &QToolButton::clicked, this, [this] {
        for (const FileJobs::Job& j : m_jobs->jobs())
            if (j.running) return m_jobs->stop(j.id);
        if (m_jobs->busy()) m_jobs->stop(m_jobs->jobs().first().id);
    });
    connect(jobs, &FileJobs::changed, this, [this] { refresh(); });
    connect(jobs, &FileJobs::moved, this, [this] { refresh(); });
    qApp->installEventFilter(this);   // a click elsewhere closes the list
    hide();
}

void JobsStrip::setFloating(QWidget* over)
{
    m_over = over;
    m_panel->hide();
    m_row->setContentsMargins(over ? 16 : 0, over ? 7 : 0, over ? 8 : 0, over ? 7 : 0);
    m_bar->setFixedWidth(over ? 90 : 130);
}

void JobsStrip::show(const FileJobs::Job* first, int others)
{
    if (!first) {
        hide();
        return;
    }
    if (m_drawn != first->icon) {
        m_drawn = first->icon;
        m_icon->setPixmap(icons::pixmap(first->icon, icons::colorOf(core::files::Kind::Folder, window()->palette()), 15, devicePixelRatioF()));
    }
    m_what->setText(first->what);
    showShare(m_bar, *first);
    const QString facts = first->running ? first->facts() : QString();
    m_facts->setText(others > 0 ? (facts.isEmpty() ? QString() : facts + QStringLiteral("  ·  ")) + QStringLiteral("%1 more").arg(others) : facts);
    m_facts->setVisible(!m_facts->text().isEmpty());
    m_stop->setEnabled(!first->stopping);
    if (isHidden()) QFrame::show();
    if (m_over) place(m_lift);
}

void JobsStrip::refresh()
{
    if (m_sample) return;
    const QList<FileJobs::Job>& all = m_jobs->jobs();
    const FileJobs::Job* first = all.isEmpty() ? nullptr : &all.first();
    for (const FileJobs::Job& j : all)   // the long one that runs says the most
        if (j.running && (!first->running || (first->quick && !j.quick))) first = &j;
    show(first, int(all.size()) - 1);
    m_panel->refresh();
}

void JobsStrip::showSample(const FileJobs::Job& job)
{
    m_sample = true;
    show(&job, 0);
}

void JobsStrip::place(int lift)
{
    m_lift = lift;
    if (!m_over) return;
    m_row->activate();
    const int most = qMin(560, m_over->width() - 32);
    const QSize s = sizeHint();
    const int w = qMin(s.width(), most);
    setGeometry(m_over->width() - w - 16, m_over->height() - s.height() - 16 - lift, w, s.height());
    raise();
}

void JobsStrip::toggle()
{
    if (m_panel->isVisible()) m_panel->hide();
    else if (m_jobs->busy()) m_panel->openOver(this);
}

void JobsStrip::mousePressEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton) toggle();
    e->accept();
}

bool JobsStrip::eventFilter(QObject* o, QEvent* e)
{
    if (e->type() == QEvent::MouseButtonPress && m_panel->isVisible()) {
        auto* w = qobject_cast<QWidget*>(o);
        if (w && w->window() == window() && w != m_panel && !m_panel->isAncestorOf(w) && w != this && !isAncestorOf(w)) m_panel->hide();
    }
    if (e->type() == QEvent::KeyPress && m_panel->isVisible() && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape && qobject_cast<QWidget*>(o)) {
        m_panel->hide();
        return true;
    }
    return QFrame::eventFilter(o, e);
}

void JobsStrip::paintEvent(QPaintEvent*)
{
    if (!m_over) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(color("border"), 1));
    p.setBrush(lifted());
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
}
