#include "JobBook.h"

#include "Format.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>

namespace core::jobs {

namespace {

QDate dayOf(const QDateTime& t) { return t.toLocalTime().date(); }

bool same(const Job& a, const Job& b)
{
    return a.id == b.id && a.page == b.page && a.icon == b.icon && a.title == b.title && a.detail == b.detail && a.state == b.state && a.share == b.share
           && a.left == b.left && a.at == b.at && a.server == b.server && a.place == b.place;
}

QString text(const QJsonObject& o, const char* key, int most)
{
    return o.value(QLatin1String(key)).toString().left(most);
}

}  // namespace

bool Book::set(Job job, const QDateTime& now)
{
    if (job.id.isEmpty()) return false;
    job.share = job.share < 0 || job.share != job.share ? -1 : qMin(job.share, 1.0);
    if (job.left < 0) job.left = -1;
    Job* there = nullptr;
    for (Job& j : m_jobs)
        if (j.id == job.id && !j.ended()) there = &j;
    if (job.ended()) {
        job.share = job.left = -1;
        if (!job.at.isValid()) job.at = now;
        job.since = there && there->since.isValid() ? there->since : job.at;
        job.took = int(qBound(qint64(0), qint64(job.since.secsTo(job.at)), qint64(1000000000)));
        job.seen = false;
        // Tried twice, failed twice: the newer one says it.
        for (qsizetype i = m_jobs.size() - 1; i >= 0; --i)
            if (m_jobs.at(i).id == job.id && m_jobs.at(i).state == State::Failed) m_jobs.removeAt(i);
        for (qsizetype i = m_jobs.size() - 1; i >= 0; --i)
            if (m_jobs.at(i).id == job.id && !m_jobs.at(i).ended()) m_jobs.removeAt(i);
        job.number = ++m_last;
        m_jobs << job;
        trim();
        return true;
    }
    // At work again: it isn't among the failed ones any more.
    const bool starts = job.state == State::Running && (!there || there->state != State::Running);
    if (starts && m_jobs.removeIf([&job](const Job& j) { return j.id == job.id && j.state == State::Failed; }) > 0) {
        there = nullptr;
        for (Job& j : m_jobs)
            if (j.id == job.id && !j.ended()) there = &j;
    }
    if (there) {
        job.since = there->since;
        job.number = there->number;
        if (!job.since.isValid() && job.state == State::Running) job.since = now;
        // What waited and runs now comes after the ones that run already.
        if (there->state == State::Waiting && job.state != State::Waiting) job.number = ++m_last;
        const bool changed = !same(*there, job);
        *there = job;
        return changed;
    }
    if (job.state == State::Running) {
        job.since = now;
    }
    job.number = ++m_last;
    m_jobs << job;
    return true;
}

bool Book::remove(const QString& id)
{
    // The one at work first: a finished one can have the same id, from an earlier time.
    for (const bool ended : {false, true})
        for (qsizetype i = m_jobs.size() - 1; i >= 0; --i)
            if (m_jobs.at(i).id == id && m_jobs.at(i).ended() == ended) {
                m_jobs.removeAt(i);
                return true;
            }
    return false;
}

const Job* Book::find(const QString& id) const
{
    const Job* found = nullptr;
    for (const Job& j : m_jobs)
        if (j.id == id && (!found || !j.ended() || found->ended())) found = &j;
    return found;
}

const Job* Book::numbered(qint64 number) const
{
    for (const Job& j : m_jobs)
        if (j.number == number) return &j;
    return nullptr;
}

bool Book::removeNumbered(qint64 number)
{
    return m_jobs.removeIf([number](const Job& j) { return j.number == number; }) > 0;
}

QList<Job> Book::active() const
{
    QList<Job> l;
    for (const Job& j : m_jobs)
        if (j.state == State::Running || j.state == State::Paused) l << j;
    std::sort(l.begin(), l.end(), [](const Job& a, const Job& b) { return a.number < b.number; });
    return l;
}

QList<Job> Book::waiting() const
{
    QList<Job> l;
    for (const Job& j : m_jobs)
        if (j.state == State::Waiting) l << j;
    std::sort(l.begin(), l.end(), [](const Job& a, const Job& b) {
        if (a.at.isValid() != b.at.isValid()) return !a.at.isValid();
        if (a.at != b.at) return a.at < b.at;
        return a.number < b.number;
    });
    return l;
}

static void latestFirst(QList<Job>& l)
{
    std::sort(l.begin(), l.end(), [](const Job& a, const Job& b) { return a.at != b.at ? a.at > b.at : a.number > b.number; });
}

QList<Job> Book::failed(const QDate& today) const
{
    QList<Job> l;
    for (const Job& j : m_jobs)
        if (j.state == State::Failed && (!j.seen || dayOf(j.at) == today)) l << j;
    latestFirst(l);
    return l;
}

QList<Job> Book::done(const QDate& today) const
{
    QList<Job> l;
    for (const Job& j : m_jobs)
        if (j.state == State::Done && dayOf(j.at) == today) l << j;
    latestFirst(l);
    return l;
}

Overall Book::overall(const QDate& today) const
{
    Overall o;
    double sum[2] = {0, 0};
    int known[2] = {0, 0};
    for (const Job& j : m_jobs) {
        switch (j.state) {
        case State::Running: ++o.running; break;
        case State::Paused: ++o.paused; break;
        case State::Waiting: ++o.waiting; break;
        case State::Failed:
            o.failed += !j.seen || dayOf(j.at) == today;
            o.unseen += !j.seen;
            break;
        case State::Done: o.doneToday += dayOf(j.at) == today; break;
        }
        if (j.state == State::Running) o.left = qMax(o.left, j.left);
        if ((j.state == State::Running || j.state == State::Paused) && j.share >= 0) {
            const int i = j.state == State::Paused;
            sum[i] += j.share;
            ++known[i];
        }
    }
    const int i = o.running ? 0 : 1;
    if (known[i]) o.share = sum[i] / known[i];
    return o;
}

bool Book::markSeen()
{
    bool any = false;
    for (Job& j : m_jobs)
        if (j.state == State::Failed && !j.seen) any = j.seen = true;
    return any;
}

bool Book::markSeen(qint64 number)
{
    for (Job& j : m_jobs)
        if (j.number == number && j.state == State::Failed && !j.seen) return j.seen = true;
    return false;
}

bool Book::clearDone()
{
    const qsizetype before = m_jobs.size();
    m_jobs.removeIf([](const Job& j) { return j.state == State::Done; });
    return m_jobs.size() != before;
}

// The oldest go first. A failure that nobody has seen yet stays as long as there is something else to drop.
void Book::trim()
{
    QList<Job*> ended;
    for (Job& j : m_jobs)
        if (j.ended()) ended << &j;
    if (ended.size() <= kMostKept) return;
    std::sort(ended.begin(), ended.end(), [](const Job* a, const Job* b) {
        const bool ka = a->state == State::Failed && !a->seen, kb = b->state == State::Failed && !b->seen;
        if (ka != kb) return ka;
        return a->at != b->at ? a->at > b->at : a->number > b->number;
    });
    QList<qint64> drop;
    for (qsizetype i = kMostKept; i < ended.size(); ++i) drop << ended.at(i)->number;
    m_jobs.removeIf([&drop](const Job& j) { return drop.contains(j.number); });
}

QByteArray Book::toJson() const
{
    QList<Job> l;
    for (const Job& j : m_jobs)
        if (j.ended()) l << j;
    latestFirst(l);
    QJsonArray a;
    for (const Job& j : l) {
        QJsonObject o{{QStringLiteral("id"), j.id}, {QStringLiteral("page"), j.page}, {QStringLiteral("icon"), j.icon}, {QStringLiteral("title"), j.title},
                      {QStringLiteral("detail"), j.detail}, {QStringLiteral("state"), j.state == State::Done ? QStringLiteral("done") : QStringLiteral("failed")},
                      {QStringLiteral("at"), j.at.toUTC().toString(Qt::ISODate)}, {QStringLiteral("took"), j.took}};
        if (!j.server.isEmpty()) o.insert(QStringLiteral("server"), j.server);
        if (!j.place.isEmpty()) o.insert(QStringLiteral("place"), j.place);
        if (j.seen) o.insert(QStringLiteral("seen"), true);
        a << o;
    }
    return QJsonDocument(QJsonObject{{QStringLiteral("version"), 1}, {QStringLiteral("jobs"), a}}).toJson(QJsonDocument::Indented);
}

bool Book::fromJson(const QByteArray& json)
{
    const QJsonDocument d = QJsonDocument::fromJson(json);
    if (!d.isObject() || !d.object().value(QStringLiteral("jobs")).isArray()) return false;
    QList<Job> l;
    for (const QJsonValue& v : d.object().value(QStringLiteral("jobs")).toArray()) {
        const QJsonObject o = v.toObject();
        Job j;
        j.id = text(o, "id", 400);
        j.title = text(o, "title", 400);
        j.at = QDateTime::fromString(o.value(QStringLiteral("at")).toString(), Qt::ISODate);
        const QString state = o.value(QStringLiteral("state")).toString();
        if (j.id.isEmpty() || j.title.isEmpty() || !j.at.isValid() || (state != QLatin1String("done") && state != QLatin1String("failed"))) continue;   // the others are still good
        j.state = state == QLatin1String("done") ? State::Done : State::Failed;
        j.page = text(o, "page", 60);
        j.icon = text(o, "icon", 60);
        j.detail = text(o, "detail", 2000);
        j.server = text(o, "server", 400);
        j.place = text(o, "place", 4000);
        j.took = qMax(0, o.value(QStringLiteral("took")).toInt());
        j.seen = o.value(QStringLiteral("seen")).toBool();
        j.since = j.at.addSecs(-qint64(j.took));
        l << j;
    }
    // The file has the latest first.
    for (qsizetype i = l.size() - 1; i >= 0; --i) {
        l[i].number = ++m_last;
        m_jobs << l.at(i);
    }
    trim();
    return true;
}

// ---------------------------------------------------------------------------------------------------------------

bool isQuiet(const QString& hours, const QTime& now)
{
    const QStringList l = hours.split(QLatin1Char('-'));
    if (l.size() != 2) return false;
    bool ok1 = false, ok2 = false;
    const int from = l.at(0).toInt(&ok1), to = l.at(1).toInt(&ok2), h = now.hour();
    if (!ok1 || !ok2 || from < 0 || from > 23 || to < 0 || to > 23 || from == to) return false;
    return from < to ? h >= from && h < to : h >= from || h < to;
}

bool shouldTell(const Telling& t, Kind kind, int took, const QTime& now, bool inFront)
{
    if (kind == Kind::App) return true;                      // the answer to a click: where the window went
    if (kind == Kind::Urgent) return !inFront;
    if (inFront || isQuiet(t.quiet, now)) return false;      // the list has it
    if (kind == Kind::Alert) return true;
    const QString& how = kind == Kind::Failed ? t.failed : kind == Kind::Look ? t.look : t.done;
    if (how == QLatin1String("never")) return false;
    bool minutes = false;
    const int least = how.toInt(&minutes);
    return !minutes || took >= least * 60;
}

QString hourText(int hour)
{
    const QTime t(qBound(0, hour, 23), 0);
    const QLocale l = QLocale::system();
    const QString format = l.timeFormat(QLocale::ShortFormat);
    if (!format.contains(QLatin1Char('a'), Qt::CaseInsensitive)) return l.toString(t, QLocale::ShortFormat);
    return QStringLiteral("%1 %2").arg(hour % 12 ? hour % 12 : 12).arg(hour < 12 ? QStringLiteral("AM") : QStringLiteral("PM"));
}

QString quietText(const QString& hours)
{
    const QStringList l = hours.split(QLatin1Char('-'));
    if (l.size() != 2) return QStringLiteral("None");
    return QStringLiteral("From %1 to %2").arg(hourText(l.at(0).toInt()), hourText(l.at(1).toInt()));
}

QString startText(const QDateTime& at, const QDateTime& now)
{
    const QDateTime t = at.toLocalTime(), n = now.toLocalTime();
    if (t <= n.addSecs(30)) return QStringLiteral("In a moment");
    const QString time = QLocale::system().toString(t.time(), QLocale::ShortFormat);
    const qint64 days = n.date().daysTo(t.date());
    const QLocale en(QLocale::English, QLocale::UnitedStates);       // the words in English, as everything else
    if (days == 0) return (t.time().hour() >= 18 ? QStringLiteral("Tonight at ") : QStringLiteral("Today at ")) + time;
    if (days == 1) return (t.time().hour() < 5 ? QStringLiteral("Tonight at ") : QStringLiteral("Tomorrow at ")) + time;
    if (days < 7) return en.toString(t.date(), QStringLiteral("dddd")) + QStringLiteral(" at ") + time;
    return fmt::moment(at, now);
}

QString commonFolder(const QStringList& files)
{
    if (files.isEmpty()) return {};
    QStringList c = files.first().split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (!c.isEmpty()) c.removeLast();
    for (const QString& f : files) {
        const QStringList l = f.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        qsizetype n = 0;
        while (n < c.size() && n < l.size() - 1 && l.at(n) == c.at(n)) ++n;
        c = c.mid(0, n);
    }
    return c.join(QLatin1Char('/'));
}

QString titleOf(const QStringList& files)
{
    if (files.isEmpty()) return {};
    if (files.size() == 1) {
        const QString name = files.first().section(QLatin1Char('/'), -1);
        const qsizetype dot = name.lastIndexOf(QLatin1Char('.'));
        return dot > 0 && name.size() - dot <= 6 ? name.left(dot) : name;
    }
    const QString count = fmt::countOf(files.size(), QStringLiteral("file"), QStringLiteral("files"));
    const QStringList c = commonFolder(files).split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (c.isEmpty()) return count;
    // A season alone says nothing: its show goes with it.
    static const QRegularExpression season(QStringLiteral("^(season|staffel|series|specials|disc|cd)\\b"), QRegularExpression::CaseInsensitiveOption);
    if (c.size() > 1 && season.match(c.last()).hasMatch()) return QStringLiteral("%1, %2").arg(c.at(c.size() - 2), c.last());
    // Several things below it: "Movies, 12 files".
    const bool below = std::any_of(files.cbegin(), files.cend(), [&c](const QString& f) { return f.count(QLatin1Char('/')) > c.size(); });
    return below ? QStringLiteral("%1, %2").arg(c.last(), count) : c.last();
}

QString leftText(qint64 seconds) { return fmt::timeLeft(seconds).remove(QLatin1Char('~')) + QStringLiteral(" left"); }

QString countText(const Overall& o)
{
    QStringList l;
    if (o.running) l << QStringLiteral("%1 running").arg(fmt::count(o.running));
    if (o.paused) l << QStringLiteral("%1 paused").arg(fmt::count(o.paused));
    if (o.waiting) l << QStringLiteral("%1 waiting").arg(fmt::count(o.waiting));
    return l.isEmpty() ? QStringLiteral("Nothing is running") : l.join(QStringLiteral(", "));
}

QString detailText(const Job& j, const QDateTime& now)
{
    QStringList l;
    if (j.state == State::Waiting && j.at.isValid()) l << startText(j.at, now);
    if (j.state == State::Paused) l << QStringLiteral("Paused");
    if (!j.detail.isEmpty()) l << j.detail;
    if (j.state == State::Running && j.left >= 0) l << leftText(j.left);
    return l.join(QStringLiteral(", "));
}

}  // namespace core::jobs
