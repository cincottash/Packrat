#include "Jobs.h"

#include "Settings.h"
#include "Tray.h"
#include "core/Format.h"

#include <QCoreApplication>
#include <QFile>
#include <QSaveFile>

#include <algorithm>
#include <utility>

namespace cj = core::jobs;

Jobs* Jobs::it()
{
    // Not a static object: its timers must be gone before the application is.
    static QPointer<Jobs> one;
    if (!one) one = new Jobs(QCoreApplication::instance());
    return one;
}

Jobs::Jobs(QObject* parent) : QObject(parent)
{
    m_tick.setSingleShot(true);
    connect(&m_tick, &QTimer::timeout, this, [this] {
        if (!std::exchange(m_due, false)) return;
        m_tick.start(kEvery);                  // the next one at the earliest
        emit changed();
    });
    m_saveSoon.setSingleShot(true);
    m_saveSoon.setInterval(1500);
    connect(&m_saveSoon, &QTimer::timeout, this, &Jobs::save);
    m_saySoon.setSingleShot(true);
    m_saySoon.setInterval(1200);
    connect(&m_saySoon, &QTimer::timeout, this, &Jobs::sayNow);
}

// The first change is shown at once, those that follow within kEvery ms together.
void Jobs::touch(bool ended)
{
    m_due = true;
    if (!m_tick.isActive()) m_tick.start(0);
    if (!ended) return;
    m_unsaved = true;
    if (!m_saveSoon.isActive()) m_saveSoon.start();
}

// ---------------------------------------------------------------------------------------------------------------
// The pages

void Jobs::set(QObject* page, const Job& job)
{
    if (job.id.isEmpty()) return;
    m_hands.insert(job.id, Hands{page, job});
    bool wasFailed = false;
    if (const cj::Job* there = m_book.find(job.id); job.state == State::Running && there && there->state != State::Running)
        for (const cj::Job& j : m_book.all())
            if (j.id == job.id && j.state == State::Failed) {
                wasFailed = true;
                m_before[job.id].seen = j.seen;
            }
    if (m_book.set(job, now())) touch(job.ended() || wasFailed);
}

void Jobs::end(const QString& id, State how, const QString& detail, const QString& headline)
{
    const cj::Job* there = m_book.find(id);
    if (!there || there->ended()) return;      // never reported, or told already
    cj::Job j = *there;
    j.state = how;
    j.detail = detail;
    j.at = now();
    if (!m_book.set(j, now())) return;
    touch(true);
    if (m_hands.size() > 2 * cj::Book::kMostKept)   // (of those that left the list long ago)
        m_hands.removeIf([this](const std::pair<const QString&, Hands&>& h) { return !m_book.find(h.first); });
    const cj::Job* ended = m_book.find(id);
    if (!ended) return;
    if (how != State::Failed) {
        m_before.remove(id);
        return tell(cj::Kind::Done, *ended, headline);
    }
    const Before was = m_before.value(id);
    // One that has its own say and failed in the quiet hours is told when it fails again after them.
    m_before.insert(id, {detail, false, !j.telling.isEmpty() && m_s && cj::isQuiet(m_s->quietHours, now().time())});
    if (was.sentence != detail || was.quiet) return tell(cj::Kind::Failed, *ended, headline);
    if (was.seen) m_book.markSeen(ended->number);
}

void Jobs::done(const QString& id, const QString& detail, const QString& headline) { end(id, State::Done, detail, headline); }
void Jobs::failed(const QString& id, const QString& sentence, const QString& headline, const fixes::Place& place)
{
    if (const auto it = m_hands.find(id); it != m_hands.end()) it->place = place;
    end(id, State::Failed, sentence, headline);
}

void Jobs::drop(const QString& id)
{
    const cj::Job* there = m_book.find(id);
    if (!there || there->ended()) return;
    m_book.remove(id);
    m_hands.remove(id);
    touch();
}

void Jobs::all(QObject* page, const QString& group, const QList<Job>& list)
{
    QStringList gone;
    for (const cj::Job& j : m_book.all())
        if (!j.ended() && j.id.startsWith(group) && std::none_of(list.cbegin(), list.cend(), [&j](const Job& n) { return n.id == j.id; })) gone << j.id;
    for (const QString& id : std::as_const(gone)) drop(id);
    for (const Job& j : list) set(page, j);
}

void Jobs::look(const QString& page, const QString& headline, const QString& text, Do show)
{
    cj::Job j;
    j.page = page;
    j.detail = text;
    tell(cj::Kind::Look, j, headline, std::move(show));
}

void Jobs::begun(const QString& page, const QString& headline, const QString& text)
{
    cj::Job j;
    j.page = page;
    j.detail = text;
    j.took = 24 * 3600;                                      // ("after so many minutes of work" is about work that ends)
    tell(cj::Kind::Done, j, headline);
}

void Jobs::alert(const QString& headline, const QString& text, bool urgent, Do show)
{
    cj::Job j;
    j.page = QStringLiteral("overview");
    j.detail = text;
    tell(urgent ? cj::Kind::Urgent : cj::Kind::Alert, j, headline, std::move(show));
}

// ---------------------------------------------------------------------------------------------------------------
// The window

cj::Overall Jobs::overall() const { return m_book.overall(now().date()); }

const Jobs::Hands* Jobs::hands(const cj::Job& j) const
{
    const auto it = m_hands.constFind(j.id);
    return it != m_hands.cend() && it->page ? &*it : nullptr;
}

fixes::Place Jobs::placeOf(const cj::Job& j) const
{
    if (j.state != State::Failed) return {};
    const auto it = m_hands.constFind(j.id);
    fixes::Place p = it != m_hands.cend() && it->place ? it->place : fixes::find(j.detail);
    if (p.text.isEmpty()) p.text = j.detail;
    if (p.hint.isEmpty()) p.hint = j.server;
    return p;
}

fixes::Place Jobs::placeOf(qint64 number) const
{
    const cj::Job* j = m_book.numbered(number);
    return j ? placeOf(*j) : fixes::Place();
}

bool Jobs::can(qint64 number, Action a) const
{
    const cj::Job* j = m_book.numbered(number);
    if (!j) return false;
    const Hands* h = hands(*j);
    switch (a) {
    case Pause: return h && j->state == State::Running && h->job.pause;
    case Resume: return h && j->state == State::Paused && h->job.resume;
    case Stop: return h && !j->ended() && h->job.stop;
    case Start: return h && j->state == State::Waiting && h->job.start;
    case Again: return h && j->state == State::Failed && h->job.again;
    case Show: return (h && h->job.show) || !j->page.isEmpty() || placeOf(*j);
    }
    return false;
}

void Jobs::run(qint64 number, Action a)
{
    if (!can(number, a)) return;
    const cj::Job j = *m_book.numbered(number);   // (what is called changes the list)
    const Hands* h = hands(j);
    if (const fixes::Place p = a == Show ? placeOf(j) : fixes::Place()) return fixes::go(p);
    Do f;
    if (a == Again) m_before.remove(j.id);     // (asked for: how it ends is told)
    if (h) f = a == Pause ? h->job.pause : a == Resume ? h->job.resume : a == Stop ? h->job.stop : a == Start ? h->job.start : a == Again ? h->job.again : h->job.show;
    if (f) f();
    else if (a == Show) emit wanted(j.page, j.state == State::Done ? j.server : QString(), j.state == State::Done ? j.place : QString());
}

QString Jobs::stopTip(qint64 number) const
{
    const cj::Job* j = m_book.numbered(number);
    const Hands* h = j ? hands(*j) : nullptr;
    return h ? h->job.stopTip : QString();
}

bool Jobs::canPauseAny() const
{
    const auto& l = m_book.all();
    return std::any_of(l.cbegin(), l.cend(), [this](const cj::Job& j) { return can(j.number, Pause); });
}

bool Jobs::canResumeAny() const
{
    const auto& l = m_book.all();
    return std::any_of(l.cbegin(), l.cend(), [this](const cj::Job& j) { return can(j.number, Resume); });
}

QString Jobs::pauseAll(bool onlyWhatGoesOn)
{
    QList<qint64> which;
    QStringList goesOn;
    for (const cj::Job& j : m_book.active()) {
        if (can(j.number, Pause)) which << j.number;
        else if (j.state == State::Running) goesOn << j.title;
    }
    // One call can pause several (the whole queue of a page): the ones it took along aren't called again.
    int paused = 0;
    for (const qint64 n : std::as_const(which)) {
        run(n, Pause);
        ++paused;
    }
    touch();
    const QString rest = goesOn.isEmpty()   ? QString()
                         : goesOn.size() == 1 ? QStringLiteral("%1 can't be paused and goes on.").arg(goesOn.first())
                         : goesOn.size() == 2 ? QStringLiteral("%1 and %2 can't be paused and go on.").arg(goesOn.at(0), goesOn.at(1))
                                              : QStringLiteral("%1 and %2 others can't be paused and go on.").arg(goesOn.first(), core::fmt::count(goesOn.size() - 1));
    if (!paused || onlyWhatGoesOn) return rest;
    return QStringLiteral("Paused %1.").arg(core::fmt::countOf(paused, QStringLiteral("job"), QStringLiteral("jobs"))) + (rest.isEmpty() ? QString() : QLatin1Char(' ') + rest);
}

QString Jobs::resumeAll()
{
    int n = 0;
    for (const cj::Job& j : m_book.active())
        if (can(j.number, Resume)) {
            run(j.number, Resume);
            ++n;
        }
    touch();
    return n ? QStringLiteral("%1 %2 on.").arg(core::fmt::countOf(n, QStringLiteral("job"), QStringLiteral("jobs")), n == 1 ? QStringLiteral("goes") : QStringLiteral("go")) : QString();
}

void Jobs::dismiss(qint64 number)
{
    const cj::Job* j = m_book.numbered(number);
    if (!j || !j->ended()) return;
    m_book.removeNumbered(number);
    touch(true);
}

void Jobs::clearDone()
{
    if (m_book.clearDone()) touch(true);
}

void Jobs::seen()
{
    if (m_book.markSeen()) touch(true);
}

bool Jobs::isSeen(qint64 number) const
{
    const cj::Job* j = m_book.numbered(number);
    return j && j->seen;
}

// ---------------------------------------------------------------------------------------------------------------
// The file

void Jobs::setFile(const QString& path)
{
    m_file = path;
    if (path.isEmpty()) return;
    QFile f(path);
    if (!f.exists()) return;
    if (!f.open(QIODevice::ReadOnly)) {        // (it can't be read now: nor is it written over)
        m_file.clear();
        return;
    }
    const QByteArray all = f.read(8 * 1024 * 1024);
    f.close();
    if (!all.trimmed().isEmpty() && !m_book.fromJson(all)) {
        // Not one of ours, or broken: put aside, not written over.
        const QString aside = path + QStringLiteral(".broken");
        QFile::remove(aside);
        QFile::rename(path, aside);
    }
    touch();
}

void Jobs::save()
{
    m_saveSoon.stop();
    if (!m_unsaved || m_file.isEmpty()) return;
    m_unsaved = false;
    QSaveFile f(m_file);
    // A folder that can't be written to: the list goes on without the file (the settings say so themselves).
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(m_book.toJson());
    f.commit();
}

void Jobs::forget()
{
    m_book = {};
    m_hands.clear();
    m_said.clear();
    m_before.clear();
    m_saveSoon.stop();
    m_saySoon.stop();
    m_file.clear();
    m_unsaved = false;
    m_s = nullptr;
    m_inFront = {};
    m_clock = {};
    touch();
}

// ---------------------------------------------------------------------------------------------------------------
// Notifications

void Jobs::tell(cj::Kind kind, const cj::Job& job, const QString& headline, Do show)
{
    cj::Telling t;
    if (m_s) t = {m_s->tellFailed, m_s->tellDone, m_s->tellLook, m_s->quietHours};
    if (job.telling == QLatin1String("never") || (job.telling == QLatin1String("failed") && kind == cj::Kind::Done)) return;
    if (!job.telling.isEmpty()) (kind == cj::Kind::Done ? t.done : t.failed) = QStringLiteral("always");
    if (!cj::shouldTell(t, kind, job.took, now().time(), m_inFront && m_inFront())) return;
    m_said << Said{kind, job, headline, std::move(show)};
    if (!m_saySoon.isActive()) m_saySoon.start();
}

void Jobs::sayNow()
{
    const QList<Said> l = std::exchange(m_said, {});
    if (l.isEmpty() || (m_inFront && m_inFront())) return;   // (looked at meanwhile)
    const auto bold = [](const Said& s) {
        if (!s.headline.isEmpty()) return s.headline;
        return s.kind == cj::Kind::Failed ? QStringLiteral("Failed: %1").arg(s.job.title) : QStringLiteral("Finished: %1").arg(s.job.title);
    };
    Tray::Note n;
    if (l.size() == 1) {
        const Said& s = l.first();
        n.title = bold(s);
        n.text = s.job.detail;
        n.tone = s.kind == cj::Kind::Failed || s.kind == cj::Kind::Alert || s.kind == cj::Kind::Urgent ? QStringLiteral("err") : s.kind == cj::Kind::Done ? QStringLiteral("ok") : QString();
        const cj::Job j = s.job;
        n.open = [this, j, show = s.show] {
            emit windowWanted();
            if (show) show();
            else if (const fixes::Place p = placeOf(j)) fixes::go(p);
            else if (const Hands* h = hands(j); h && h->job.show) h->job.show();
            else emit wanted(j.page, QString(), QString());
        };
    } else {
        const auto failed = std::count_if(l.cbegin(), l.cend(), [](const Said& s) { return s.kind == cj::Kind::Failed; });
        const auto looks = std::count_if(l.cbegin(), l.cend(), [](const Said& s) { return s.kind == cj::Kind::Look; });
        const auto isAlert = [](const Said& s) { return s.kind == cj::Kind::Alert || s.kind == cj::Kind::Urgent; };
        const auto alerts = std::count_if(l.cbegin(), l.cend(), isAlert);
        const auto done = l.size() - failed - looks - alerts;
        QStringList head;
        if (alerts) head << core::fmt::countOf(alerts, QStringLiteral("alert"), QStringLiteral("alerts"));
        if (done) head << QStringLiteral("%1 finished").arg(core::fmt::countOf(done, QStringLiteral("job"), QStringLiteral("jobs")));
        if (failed) head << (done ? QStringLiteral("%1 failed").arg(core::fmt::count(failed)) : QStringLiteral("%1 failed").arg(core::fmt::countOf(failed, QStringLiteral("job"), QStringLiteral("jobs"))));
        if (looks) head << QStringLiteral("files need a look");
        n.title = head.join(QStringLiteral(", "));
        n.title[0] = n.title.at(0).toUpper();
        QStringList lines;
        for (const Said& s : l) lines << bold(s);
        const qsizetype more = lines.size() - 3;
        if (more > 0) lines = lines.mid(0, 3) << QStringLiteral("and %1 more").arg(core::fmt::count(more));
        n.text = lines.join(QLatin1Char('\n'));
        n.tone = failed || alerts ? QStringLiteral("err") : QStringLiteral("ok");
        n.open = [this, show = alerts == l.size() ? l.first().show : Do()] {
            emit windowWanted();
            if (show) show();
            else emit listWanted();
        };
    }
    Tray::it()->say(n);
}
