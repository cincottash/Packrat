#include "Way.h"

#include "Format.h"
#include "JobBook.h"
#include "NaturalOrder.h"

#include <QDate>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#include <QTime>

#include <algorithm>
#include <cmath>
#include <utility>

namespace core::way {

namespace {

constexpr int kPauses[] = {60, 5 * 60, 15 * 60};     // after the first, the second and every later try
constexpr int kFarthest = 60 * 60;                   // no pause is longer: a time beyond that is from a clock that was wrong
constexpr int kLookAgain = 15 * 60;
constexpr int kAsks[] = {15, 20, 30, 60, 60, 120, 120, 120};   // seconds between two questions to Jellyfin after its scan

int pauseAfter(int tries) { return kPauses[qBound(0, tries - 1, 2)]; }

QString folded(const QString& path)                  // the same file is the same key
{
#ifdef Q_OS_WIN
    return QDir::fromNativeSeparators(path).toLower();
#else
    return path;
#endif
}

QString numberWord(int n)
{
    static const QStringList w = {QStringLiteral("No"), QStringLiteral("One"), QStringLiteral("Two"), QStringLiteral("Three"), QStringLiteral("Four"),
                                  QStringLiteral("Five"), QStringLiteral("Six")};
    return n >= 0 && n < w.size() ? w.at(n) : fmt::count(n);
}

QString listed(const QStringList& l)                 // "1925, 1943 and 2004"
{
    if (l.size() < 2) return l.value(0);
    return l.mid(0, l.size() - 1).join(QStringLiteral(", ")) + QStringLiteral(" and ") + l.last();
}

// Whether a name is one that films are passed on with, not a video somebody filmed: "Vacation.mp4" isn't sure to be the film.
bool isReleaseName(const QString& name)
{
    static const QRegularExpression re(QStringLiteral("(?<![a-z0-9])(480p|576p|720p|1080p|1080i|2160p|4k|uhd|bluray|blu-ray|bdrip|brrip|web|webrip|web-dl|hdtv|dvdrip|"
                                                      "dvd|x264|x265|h264|h265|hevc|xvid|remux)(?![a-z0-9])"), QRegularExpression::CaseInsensitiveOption);
    return re.match(name).hasMatch();
}

QString timeText(const QDateTime& t)
{
    return QLocale::system().toString(t.toLocalTime().time(), QLocale::ShortFormat);
}

QString far(double share) { return fmt::percent(qBound(0.0, std::floor(share * 100), 100.0)); }

QString noDot(QString s)
{
    while (s.endsWith(QLatin1Char('.'))) s.chop(1);
    return s;
}

qint64 ms(const QDateTime& t) { return t.isValid() ? t.toMSecsSinceEpoch() : 0; }
QDateTime at(const QJsonValue& v)
{
    const qint64 x = v.toInteger();
    return x > 0 ? QDateTime::fromMSecsSinceEpoch(x) : QDateTime();
}

}  // namespace

QString stepName(int step)
{
    switch (step) {
    case Downloaded: return QStringLiteral("Downloaded");
    case Named: return QStringLiteral("Named");
    case Sent: return QStringLiteral("Sent");
    case Seen: return QStringLiteral("Seen");
    }
    return {};
}

bool heals(Trouble t)
{
    switch (t) {
    case Trouble::Room:
    case Trouble::Away:
    case Trouble::SignIn:
    case Trouble::ReadOnly:
    case Trouble::Cut:
    case Trouble::Method:
    case Trouble::NotSeen: return true;
    default: return false;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Is it sure?

Sureness sureness(const Release& r, const QString& fileName, const QList<ImdbTitle>& fits, bool listThere)
{
    const bool show = r.kind == Release::Episode;
    const auto no = [](Trouble t, const QString& why) { return Sureness{false, t, why}; };
    if (!listThere) return no(Trouble::NotSure, QStringLiteral("IMDb's list of titles isn't here, so it isn't sure what this is."));
    if (r.title.isEmpty() || fits.isEmpty()) return no(Trouble::NoMatch, QStringLiteral("No film or show has this name."));
    if (show && (r.season < 0 || r.episode < 0)) return no(Trouble::NotSure, QStringLiteral("The name doesn't say which episode it is."));

    const QString one = show ? QStringLiteral("show") : QStringLiteral("film"), many = one + QLatin1Char('s');
    // One that nearly nobody knows doesn't stand in the way of one that everybody does, where the rest fits as well.
    const auto known = [](QList<ImdbTitle> l) {
        int most = 0;
        for (const ImdbTitle& t : std::as_const(l)) most = std::max(most, t.votes);
        if (most >= 5000) l.removeIf([most](const ImdbTitle& t) { return t.votes < most / 100; });
        return l;
    };
    const auto within = [&fits](int year, int off) {
        QList<ImdbTitle> l;
        for (const ImdbTitle& t : fits)
            if (std::abs(t.year - year) <= off) l << t;
        return l;
    };
    const auto several = [&](const QList<ImdbTitle>& l) {
        QStringList years;
        for (const ImdbTitle& t : l)
            if (t.year > 0 && !years.contains(QString::number(t.year))) years << QString::number(t.year);
        std::sort(years.begin(), years.end());
        if (years.size() < l.size())
            return years.size() == 1 ? QStringLiteral("%1 %2 of %3 have this name.").arg(numberWord(int(l.size())), many, years.first())
                                     : QStringLiteral("%1 %2 have this name.").arg(numberWord(int(l.size())), many);
        if (years.size() > 4) return QStringLiteral("%1 %2 fit, from %3 to %4.").arg(numberWord(int(l.size())), many, years.first(), years.last());
        return QStringLiteral("%1 %2 fit: %3.").arg(numberWord(int(l.size())), many, listed(years));
    };

    if (r.year > 0) {
        QList<ImdbTitle> l = known(within(r.year, 0));
        if (l.isEmpty()) l = within(r.year, 1);      // films come out in two years, the one of the premiere and the one after it
        if (l.size() == 1) return {true, Trouble::None, {}};
        if (l.size() > 1) return no(Trouble::NotSure, several(l));
        // A show's name often has the year of the season in it.
        const ImdbTitle& t = fits.first();
        return no(Trouble::NotSure, QStringLiteral("The %1 of this name is from %2, the file says %3.").arg(one).arg(t.year).arg(r.year));
    }
    const QList<ImdbTitle> l = show ? known(fits) : fits;
    if (l.size() > 1) return no(Trouble::NotSure, several(l));
    if (!show && !isReleaseName(fileName))
        return no(Trouble::NotSure, QStringLiteral("Its name has no year. Is it %1 (%2)?").arg(l.first().title).arg(l.first().year));
    return {true, Trouble::None, {}};
}

// ---------------------------------------------------------------------------------------------------------------
// Small things

QString Book::keyOf(const QString& folder, const QString& path)
{
    return folded(QDir::cleanPath(folder)) + QLatin1Char('|') + folded(path);
}

bool Book::due(const QDateTime& t, const QDateTime& now)
{
    return !t.isValid() || t <= now || now.secsTo(t) > kFarthest;
}

bool Book::here(const File& f) const
{
    if (f.step >= Sent || m_folder.isEmpty()) return true;
    const QString own = folded(QDir::cleanPath(f.folder));
    return m_used.isEmpty() ? own == folded(QDir::cleanPath(m_folder)) : m_used.contains(own);
}

void Book::setFolders(const QStringList& all)
{
    m_used.clear();
    for (const QString& f : all) m_used << folded(QDir::cleanPath(f));
}

void Book::askTargets(const std::function<QString(const File&)>& why, const QDateTime& now)
{
    for (File& f : m_files) {
        if (f.step != Sent || f.state == State::Busy || (f.trouble != Trouble::Target && !goes(f))) continue;
        const QString no = why(f);
        if (!no.isEmpty()) {
            const bool asked = f.asked;
            look(f, Trouble::Target, no, now);
            f.asked = asked;                         // (a click on Send stays one)
        } else if (f.trouble == Trouble::Target) {
            const bool asked = f.asked;
            enter(f, Sent, now);
            f.asked = asked;
        }
    }
}

void Book::enter(File& f, int step, const QDateTime& now)
{
    ++m_changes;
    f.step = step;
    f.state = step >= StepCount ? State::Done : State::Rest;
    f.trouble = Trouble::None;
    f.why.clear();
    f.since = now;
    f.next = {};
    f.tries = 0;
    f.asked = false;
    f.share = -1;
    f.speed = 0;
    f.left = -1;
    f.checking = f.held = false;
    f.pausedBy.clear();
}

void Book::look(File& f, Trouble t, const QString& why, const QDateTime& now)
{
    if (f.state == State::Look && f.trouble == t && f.why == why) return;
    ++m_changes;
    if (f.state != State::Look || f.trouble != t) f.since = now;
    f.state = State::Look;
    f.trouble = t;
    f.why = why;
    f.asked = false;
    f.share = -1;
}

void Book::again(File& f, const QDateTime& now)
{
    m_targets.remove(folded(f.target), f.key);
    f.title.clear();
    f.target.clear();
    f.ready.clear();
    f.files.clear();
    f.to.clear();
    f.item.clear();
    f.poster = f.words = f.sure = f.before = false;
    f.sentAt = f.scannedAt = {};
    f.number = ++m_last;
    enter(f, Downloaded, now);
    m_still.remove(f.key);
}

void Book::setTarget(File& f, const Match& m)
{
    if (f.target != m.target) {
        ++m_changes;
        m_targets.remove(folded(f.target), f.key);
        if (!m.target.isEmpty()) m_targets.insert(folded(m.target), f.key);
    }
    f.target = m.target;
    f.files = m.files.isEmpty() && !m.target.isEmpty() ? QStringList{m.target} : m.files;
    f.ready = m.ready;
}

const File* Book::rival(const File& f, const QString& target) const
{
    if (target.isEmpty()) return nullptr;
    const auto [from, to] = m_targets.equal_range(folded(target));
    for (auto k = from; k != to; ++k) {
        const auto o = m_files.constFind(k.value());
        if (o == m_files.cend() || o->key == f.key || o->leftOut || o->before) continue;
        if (o->step > Named || (o->step == Named && (o->state == State::Busy || (o->sure && o->number < f.number)))) return &*o;
    }
    return nullptr;
}

const File* Book::find(const QString& key) const
{
    const auto k = m_files.constFind(key);
    return k == m_files.cend() ? nullptr : &*k;
}

bool Book::anyByItself() const
{
    return std::any_of(std::begin(m_self), std::end(m_self), [](bool on) { return on; });
}

void Book::setByItself(int step, bool on, const QDateTime&)
{
    if (step >= 0 && step < StepCount) m_self[step] = on;
}

int Book::startsWith(int step) const
{
    int n = 0;
    for (const File& f : m_files)
        n += f.step == step && !f.before && !f.leftOut && !f.asked && f.state == State::Rest && here(f) && (step != Named || f.sure);
    return n;
}

// ---------------------------------------------------------------------------------------------------------------
// The staging folder

bool Book::knows(const QString& folder) const { return m_folders.contains(folded(QDir::cleanPath(folder))); }

bool Book::look(const QString& folder, const QList<Found>& list, const QDateTime& now, bool takeNew)
{
    const QString own = folded(QDir::cleanPath(folder));
    const bool first = !m_folders.contains(own);
    bool changed = first;
    if (first) m_folders.insert(own, now);
    m_folder = folder;

    QList<const Found*> found;
    for (const Found& x : list) found << &x;
    std::sort(found.begin(), found.end(), [](const Found* a, const Found* b) { return naturalCompare(a->path, b->path) < 0; });
    QSet<QString> there;
    for (const Found* p : std::as_const(found)) {
        const Found& x = *p;
        const QString key = own + QLatin1Char('|') + folded(x.path);
        if (there.contains(key)) continue;           // (a half file beside the whole one)
        there.insert(key);
        auto it = m_files.find(key);
        if (it == m_files.end()) {
            if (!takeNew && !first) continue;
            File n;
            n.key = key;
            n.folder = folder;
            n.path = x.path;
            n.bytes = x.bytes;
            n.modified = x.modified;
            n.number = ++m_last;
            n.since = now;
            n.before = first && !(x.half && x.live);
            if (n.before && x.half) n.state = State::Busy;   // half: should it go on, it is a new one
            it = m_files.insert(key, n);
            changed = true;
            if (it->before) continue;
        }
        File& f = *it;
        if (f.gone.isValid()) {
            f.gone = {};
            changed = true;
        }
        if (f.before) {
            const bool goesOn = f.state == State::Busy && ((x.half && x.live) || !x.half);
            if (!goesOn && (x.half || x.bytes == f.bytes)) continue;
            again(f, now);
            f.bytes = x.bytes;
            f.modified = x.modified;
            changed = true;
        }

        if (x.half) {
            if (f.step >= Seen) continue;            // it is on the server, whole: what happens to the download doesn't matter there
            if (f.step != Downloaded) {
                again(f, now);
                changed = true;
            }
            m_still.remove(key);
            f.bytes = x.bytes;
            f.modified = x.modified;
            if (x.cutOff) {
                const State was = f.state;
                look(f, Trouble::CutOff, QStringLiteral("Only a part of it was downloaded."), now);
                changed |= was != f.state;
                continue;
            }
            const bool other = f.state != State::Busy || f.checking || f.share != x.share || f.left != x.left || f.speed != x.speed || f.pausedBy != x.pausedBy;
            if (f.state != State::Busy) f.since = now;
            f.state = State::Busy;
            f.trouble = Trouble::None;
            f.why.clear();
            f.checking = f.held = false;
            f.share = x.share;
            f.speed = x.speed;
            f.left = x.left;
            f.pausedBy = x.pausedBy;
            changed |= other;
            continue;
        }

        if (f.step > Downloaded) {
            const bool other = x.bytes != f.bytes, touched = ms(x.modified) != ms(f.modified);
            if (f.step >= Seen ? !other : !(other || touched)) continue;
            again(f, now);                           // another file under the same name, a better one
        }
        f.bytes = x.bytes;
        f.modified = x.modified;
        Still& s = m_still[key];
        if (s.bytes != x.bytes || ms(s.modified) != ms(x.modified) || !s.since.isValid() || now < s.since || x.held) s = {x.bytes, x.modified, now};
        changed |= !f.checking || f.held != x.held;
        if (x.complete || s.since.secsTo(now) >= kStill) {
            m_still.remove(key);
            enter(f, Named, now);
            changed = true;
            continue;
        }
        if (f.state != State::Busy) f.since = now;
        f.state = State::Busy;
        f.trouble = Trouble::None;
        f.why.clear();
        f.share = -1;
        f.pausedBy.clear();
        f.checking = true;
        f.held = x.held;
    }

    // What isn't there any more. Only after two looks: a network drive can be empty for a moment.
    for (auto it = m_files.begin(); it != m_files.end();) {
        File& f = *it;
        if (there.contains(f.key) || !f.key.startsWith(own + QLatin1Char('|'))) {
            ++it;
            continue;
        }
        if (!f.gone.isValid() || now < f.gone) {
            f.gone = now;
            changed = true;
            ++it;
            continue;
        }
        const qint64 since = f.gone.secsTo(now);
        const bool busy = f.step == Named && f.state == State::Busy;
        const qint64 wait = f.leftOut ? 30 * 86400 : f.arrived() ? 2 * 86400 : kGone;
        if (since >= wait && !busy && (f.leftOut || f.arrived() || f.step <= Named)) {
            m_targets.remove(folded(f.target), f.key);
            m_still.remove(f.key);
            it = m_files.erase(it);
            changed = true;
            continue;
        }
        ++it;
    }
    return changed;
}

bool Book::settling() const
{
    return std::any_of(m_files.cbegin(), m_files.cend(), [this](const File& f) { return f.step == Downloaded && f.checking && !f.before && !f.leftOut && here(f); });
}

QHash<QString, QPair<qint64, QDateTime>> Book::known() const
{
    QHash<QString, QPair<qint64, QDateTime>> h;
    for (const File& f : m_files)
        if (f.step > Downloaded) h.insert(f.key, {f.bytes, f.modified});
    return h;
}

// ---------------------------------------------------------------------------------------------------------------
// Named

QStringList Book::toMatch() const
{
    QStringList l;
    for (const File& f : m_files)
        if ((f.step == Named || f.step == Sent) && !f.before && f.state != State::Busy && here(f)) l << f.key;
    return l;
}

void Book::matched(const QString& key, const Match& m, const QDateTime& now)
{
    const auto it = m_files.find(key);
    if (it == m_files.end() || it->before || it->state == State::Busy || (it->step != Named && it->step != Sent)) return;
    File& f = *it;
    if (!m.title.isEmpty() && f.title != m.title) {
        f.title = m.title;
        ++m_changes;
    }
    if (m.is == Match::WasSent) {                    // somebody sent it on the Transfer page
        setTarget(f, m);
        enter(f, Seen, now);
        f.to = m.to;
        f.sentAt = now;
        f.scannedAt = {};
        return;
    }
    if (f.step == Sent) {
        if (m.is == Match::Added) {
            setTarget(f, m);                         // (or it has another name now)
            if (f.trouble == Trouble::TakenOut) enter(f, Sent, now);
            return;
        }
        if (m.sure && m.target == f.target) {
            look(f, Trouble::TakenOut, QStringLiteral("It isn't in the source folder any more."), now);
            return;
        }
        enter(f, Named, now);                        // another match was chosen: it gets the new name first
        f.sure = false;
    }
    if (m.is == Match::Added) {
        setTarget(f, m);
        f.sure = true;
        enter(f, Sent, now);
        return;
    }
    if (!m.sure) {
        f.sure = false;
        if (m.trouble == Trouble::NoMatch) f.title.clear();
        look(f, m.trouble == Trouble::None ? Trouble::NotSure : m.trouble, m.why, now);
        return;
    }
    const bool other = f.target != m.target;
    if (const File* o = rival(f, m.target)) {
        f.sure = false;
        look(f, Trouble::SameName, o->arrived() ? QStringLiteral("%1 has arrived already, from another file.").arg(f.title)
                                                : QStringLiteral("%1 is on its way already, from another file.").arg(f.title), now);
        return;
    }
    setTarget(f, m);
    m_changes += !f.sure;
    f.sure = true;
    if (f.state == State::Look && (other || f.trouble == Trouble::NoMatch || f.trouble == Trouble::NotSure || f.trouble == Trouble::SameName)) {
        const bool asked = f.asked;
        enter(f, Named, now);
        f.asked = asked;
    }
}

void Book::unmatch(const QStringList& keys, const QDateTime& now)
{
    for (const QString& k : keys) {
        const auto it = m_files.find(k);
        if (it == m_files.end() || it->before || it->state == State::Busy || (it->step != Named && it->step != Sent)) continue;
        if (it->step == Named && it->state == State::Look) enter(*it, Named, now);
    }
}

void Book::naming(const QStringList& keys, const QDateTime& now)
{
    for (const QString& k : keys)
        if (const auto it = m_files.find(k); it != m_files.end() && it->step == Named) {
            it->state = State::Busy;
            it->trouble = Trouble::None;
            it->why.clear();
            it->since = now;
        }
}

void Book::named(const QString& key, const QDateTime& now)
{
    if (const auto it = m_files.find(key); it != m_files.end() && it->step == Named) enter(*it, Sent, now);
}

void Book::notNamed(const QString& key, const QString& why, const QDateTime& now)
{
    const auto it = m_files.find(key);
    if (it == m_files.end() || it->step != Named) return;
    if (why.isEmpty()) {
        const bool sure = it->sure;
        enter(*it, Named, now);
        it->sure = sure;
        it->next = now.addSecs(kPauses[0]);          // whoever stopped it has a minute to pause the way, or to leave it out
    } else {
        look(*it, Trouble::NotNamed, why, now);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Sent

void Book::sending(const QString& key, const QDateTime& now)
{
    const auto it = m_files.find(key);
    if (it == m_files.end() || it->step != Sent) return;
    it->state = State::Busy;
    it->trouble = Trouble::None;
    it->why.clear();
    it->since = now;
    it->share = -1;
    it->left = -1;
    it->speed = 0;
}

void Book::progress(const QString& key, double share, double speed, qint64 left)
{
    const auto it = m_files.find(key);
    if (it == m_files.end() || it->state != State::Busy) return;
    it->share = share;
    it->speed = speed;
    it->left = left;
}

void Book::sent(const QString& key, const QString& to, const QDateTime& now)
{
    m_away = {};
    const auto it = m_files.find(key);
    if (it == m_files.end() || it->step != Sent) return;
    enter(*it, Seen, now);
    it->to = to;
    it->sentAt = now;
    it->scannedAt = {};
}

void Book::notSent(const QString& key, Trouble t, const QString& why, const QDateTime& now)
{
    const auto it = m_files.find(key);
    if (it == m_files.end() || it->step != Sent) return;
    File& f = *it;
    f.share = -1;
    f.left = -1;
    if (t == Trouble::None) {
        if (f.state == State::Busy) f.state = State::Rest;
        return;
    }
    if (t == Trouble::ReadOnly) {                    // somebody set it, and takes it away again
        if (f.state != State::Rest) f.since = now;
        f.state = State::Rest;
        f.trouble = t;
        f.why = why;
        f.next = now.addSecs(kPauses[0]);
        return;
    }
    if (t == Trouble::Away || t == Trouble::Cut || t == Trouble::NotSent) {
        ++f.tries;
        f.next = now.addSecs(pauseAfter(f.tries));
        if (t == Trouble::Away) m_away = f.next;
        if (f.tries >= kTries) {
            const bool asked = f.asked;
            look(f, t, t == Trouble::NotSent ? why : QStringLiteral("%1, tried %2 times.").arg(noDot(why)).arg(f.tries > 99 ? 99 : kTries), now);
            f.asked = asked && heals(t);             // what a click began goes on when the server is back
            return;
        }
        f.since = now;
        f.state = State::Rest;
        f.trouble = t;
        f.why = why;
        return;
    }
    const bool asked = f.asked;
    look(f, t, why, now);
    if (heals(t)) {
        f.next = now.addSecs(t == Trouble::Room ? 10 * 60 : kLookAgain);
        f.asked = asked;
    }
}

void Book::methodChanged(const QDateTime& now)
{
    for (File& f : m_files) {
        if (f.step != Sent || f.trouble != Trouble::Method) continue;
        const bool asked = f.asked;
        enter(f, Sent, now);
        f.asked = asked;
    }
}

void Book::serverBack(const QDateTime& now)
{
    m_away = {};
    for (File& f : m_files) {
        if (f.step != Sent || f.state == State::Busy) continue;
        if (f.trouble != Trouble::Away && f.trouble != Trouble::Cut && f.trouble != Trouble::SignIn && f.trouble != Trouble::ReadOnly && f.trouble != Trouble::Method) continue;
        const bool asked = f.asked;
        enter(f, Sent, now);
        f.asked = asked;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Seen

void Book::scanned(const QStringList& keys, const QDateTime& now)
{
    for (const QString& k : keys) {
        const auto it = m_files.find(k);
        if (it == m_files.end() || it->step != Seen) continue;
        const bool asked = it->asked;
        enter(*it, Seen, now);
        it->asked = asked;
        it->state = State::Busy;
        it->scannedAt = now;
        it->next = now.addSecs(kAsks[0]);
    }
    // The others that wait are asked about with them: a new look may have found those too.
    for (File& f : m_files)
        if (f.step == Seen && f.state == State::Busy && f.next.isValid() && f.next > now.addSecs(kAsks[0])) f.next = now.addSecs(kAsks[0]);
}

void Book::seen(const QString& key, const QString& item, bool poster, bool words, const QDateTime& now)
{
    const auto it = m_files.find(key);
    if (it == m_files.end() || it->step < Seen) return;
    if (!it->arrived()) enter(*it, StepCount, now);
    it->item = item;
    it->poster = poster;
    it->words = words;
    it->next = poster && words ? QDateTime() : now.addSecs(2 * 60);   // they come a little later
}

void Book::notSeen(const QString& key, bool stillLooking, const QDateTime& now, const QString& why)
{
    const auto it = m_files.find(key);
    if (it == m_files.end() || it->step < Seen) return;
    File& f = *it;
    if (f.arrived() || !f.scannedAt.isValid()) {
        f.next = now.addSecs(kLookAgain);
        return;
    }
    if (stillLooking) {
        f.next = now.addSecs(20);
        return;
    }
    constexpr int most = int(sizeof kAsks / sizeof *kAsks);
    ++f.tries;
    if (f.tries < most) {
        f.next = now.addSecs(kAsks[f.tries]);
        return;
    }
    const bool asked = f.asked;
    look(f, Trouble::NotSeen, QStringLiteral("Jellyfin has looked and doesn't show it.") + (why.isEmpty() ? QString() : QLatin1Char(' ') + why), now);
    f.asked = asked;
    f.next = now.addSecs(kLookAgain);
}

void Book::askAgain()
{
    for (File& f : m_files)
        if (f.step == Seen && !f.before && !f.leftOut && f.state != State::Busy) f.next = {};
}

// ---------------------------------------------------------------------------------------------------------------
// Clicks

void Book::ask(const QStringList& keys, const QDateTime& now)
{
    for (const QString& k : keys) {
        const auto it = m_files.find(k);
        if (it == m_files.end() || it->before || it->arrived() || it->state == State::Busy || it->step == Downloaded) continue;
        File& f = *it;
        if (f.step == Named && !f.sure) continue;    // it needs a match first
        if (f.trouble == Trouble::TakenOut) {
            enter(f, Named, now);
            f.sure = true;
        }
        if (f.trouble == Trouble::Away) m_away = {};
        const QDateTime since = f.since;
        const bool rested = f.state == State::Rest;
        f.scannedAt = {};
        enter(f, f.step, now);
        if (rested) f.since = since;
        f.asked = true;
    }
}

void Book::leaveOut(const QStringList& keys, const QDateTime& now)
{
    for (const QString& k : keys)
        if (const auto it = m_files.find(k); it != m_files.end() && !it->leftOut) {
            it->leftOut = true;
            it->before = false;
            it->asked = false;
            if (it->state == State::Busy && it->step != Downloaded && it->step < Seen) it->state = State::Rest;
            it->share = -1;
            it->since = now;
        }
}

void Book::putBack(const QStringList& keys, const QDateTime& now)
{
    QList<File*> l;
    for (const QString& k : keys)
        if (const auto it = m_files.find(k); it != m_files.end() && (it->leftOut || it->before)) l << &*it;
    std::sort(l.begin(), l.end(), [](const File* a, const File* b) { return naturalCompare(a->path, b->path) < 0; });
    for (File* f : std::as_const(l)) {
        const bool before = f->before;
        f->leftOut = f->before = false;
        f->since = now;
        if (before) again(*f, now);                  // it stands still a while first, as every other one
        else if (f->state == State::Look || f->state == State::Rest) f->next = {};
    }
}

void Book::forget(const QStringList& keys)
{
    for (const QString& k : keys) {
        if (const File* f = find(k)) m_targets.remove(folded(f->target), k);
        m_files.remove(k);
        m_still.remove(k);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// What comes next

bool Book::sendsNow(const File& f, const World& w, const QDateTime& now) const
{
    if (f.step != Sent || !goes(f) || !w.sendHold.isEmpty()) return false;
    if (f.state != State::Rest && !(f.state == State::Look && heals(f.trouble))) return false;
    if (!due(f.next, now) || !due(m_away, now)) return false;
    return f.asked || m_hours.isEmpty() || jobs::isQuiet(m_hours, now.toLocalTime().time());
}

Todo Book::plan(const World& w, const QDateTime& now) const
{
    Todo t;
    if (m_paused) return t;
    QList<const File*> name, scan;
    const File* send = nullptr;
    bool more = false, clicked = false;              // others are about to be sent; Jellyfin was asked for by a click
    QDateTime oldest;
    for (const File& f : m_files) {
        if (f.before || f.leftOut) continue;
        const bool asleep = f.state == State::Look && !heals(f.trouble);
        switch (f.step) {
        case Downloaded: break;
        case Named:
            if (goes(f) && f.sure && f.state == State::Rest && here(f) && due(f.next, now)) name << &f;
            break;
        case Sent:
            more |= f.state == State::Busy;
            if (!sendsNow(f, w, now)) break;
            more |= f.state == State::Rest;
            if (!send || (f.asked != send->asked ? f.asked : f.number < send->number)) send = &f;
            break;
        case Seen:
            if (asleep || !w.seeHold.isEmpty()) break;
            if (goes(f) && f.state == State::Rest && !f.scannedAt.isValid()) {
                scan << &f;
                clicked |= f.asked;
                if (!oldest.isValid() || f.sentAt < oldest) oldest = f.sentAt;
            } else if (due(f.next, now)) {
                t.ask << f.key;                      // also one that waits for a click: somebody may have done it in Jellyfin
            }
            break;
        default:
            // Its poster and its description come a little after the title.
            if ((!f.poster || !f.words) && f.next.isValid() && due(f.next, now) && f.since.secsTo(now) < 3600 && f.since <= now && w.seeHold.isEmpty()) t.ask << f.key;
        }
    }
    const auto order = [](const File* a, const File* b) { return a->number < b->number; };
    std::sort(name.begin(), name.end(), order);
    std::sort(scan.begin(), scan.end(), order);
    if (!w.naming && w.nameHold.isEmpty())
        for (const File* f : std::as_const(name)) t.name << f->key;
    if (!w.sending && send) t.send = send->key;
    // Once for many: not while others are on their way to the server, but no file waits for them longer than ten minutes.
    const bool waited = oldest.isValid() && (now < oldest || oldest.secsTo(now) >= kGather);
    if (!scan.isEmpty() && (!(more || w.sending) || clicked || waited))
        for (const File* f : std::as_const(scan)) t.scan << f->key;
    if (w.asking) {
        t.ask.clear();
        t.scan.clear();
    }
    return t;
}

// ---------------------------------------------------------------------------------------------------------------
// To be seen

QList<const File*> Book::all() const
{
    QList<const File*> l;
    l.reserve(m_files.size());
    for (const File& f : m_files)
        if (here(f)) l << &f;
    const auto group = [](const File* f) { return f->before ? 5 : f->leftOut ? 4 : f->arrived() ? 3 : f->state == State::Look ? 0 : f->state == State::Busy ? 1 : 2; };
    std::sort(l.begin(), l.end(), [&group](const File* a, const File* b) {
        const int ga = group(a), gb = group(b);
        if (ga != gb) return ga < gb;
        if ((ga == 0 || ga == 3) && ms(a->since) != ms(b->since)) return a->since > b->since;   // the latest first
        if (ga == 1 && a->step != b->step) return a->step > b->step;                            // what is nearest to the end
        return a->number < b->number;
    });
    return l;
}

Counts Book::counts(const QDateTime& now) const
{
    Counts c;
    for (const File& f : m_files) {
        if (!here(f)) continue;
        if (f.before) ++c.before;
        else if (f.leftOut) ++c.leftOut;
        else if (f.arrived()) {
            ++c.arrived;
            c.arrivedToday += f.since.toLocalTime().date() == now.toLocalTime().date();
        } else if (f.state == State::Look) ++c.look;
        else ++c.onWay;
    }
    return c;
}

QString Book::countText(const Counts& c)
{
    QStringList l;
    if (c.look) l << QStringLiteral("%1 %2 a look").arg(fmt::count(c.look), c.look == 1 ? QStringLiteral("needs") : QStringLiteral("need"));
    if (c.onWay) l << QStringLiteral("%1 on %2 way").arg(fmt::count(c.onWay), c.onWay == 1 ? QStringLiteral("its") : QStringLiteral("their"));
    if (c.arrivedToday) l << QStringLiteral("%1 arrived today").arg(fmt::count(c.arrivedToday));
    return l.join(QStringLiteral(", "));
}

Shown Book::shown(const File& f, int step) const
{
    if (step < f.step || f.arrived()) return Shown::Done;
    if (step > f.step || f.before) return Shown::Empty;
    switch (f.state) {
    case State::Busy: return Shown::Busy;
    case State::Look: return Shown::Look;
    case State::Done: return Shown::Done;
    case State::Rest: break;
    }
    return byItself(step) || f.asked || step == Downloaded || (step == Named && !f.sure) ? Shown::Waits : Shown::Click;
}

QString Book::nowText(const File& f, const World& w, const QDateTime& now) const
{
    if (f.before) return QStringLiteral("Was here already");
    if (f.arrived()) {
        if (f.poster && f.words) return QStringLiteral("In Jellyfin, with poster and description");
        if (f.poster) return QStringLiteral("In Jellyfin, with poster, without a description");
        if (f.words) return QStringLiteral("In Jellyfin, with description, without a poster");
        return QStringLiteral("In Jellyfin, without poster and description");
    }
    if (f.leftOut) return QStringLiteral("Left out");
    if (f.state == State::Look) return f.why;

    const auto running = [&f](const QString& what) {
        QStringList l{f.share >= 0 ? what + QStringLiteral(": ") + far(f.share) : what};
        if (f.speed > 0) l << fmt::speed(f.speed);
        if (f.left >= 0) l << jobs::leftText(f.left);
        return l.join(QStringLiteral(", "));
    };
    if (f.state == State::Busy) {
        switch (f.step) {
        case Downloaded:
            if (f.checking) return f.held ? QStringLiteral("Another program is still writing it") : QStringLiteral("Waiting a minute to see that it is complete");
            if (!f.pausedBy.isEmpty())
                return f.share >= 0 ? QStringLiteral("Paused in %1 at %2").arg(f.pausedBy, far(f.share)) : QStringLiteral("Paused in %1").arg(f.pausedBy);
            return running(QStringLiteral("Being downloaded"));
        case Named: return QStringLiteral("Being added to the source folder");
        case Sent: return running(QStringLiteral("Being sent"));
        default: return f.tries < 3 ? QStringLiteral("Jellyfin is looking for it") : QStringLiteral("Jellyfin is still looking for it, for up to 10 minutes");
        }
    }
    const bool self = byItself(f.step) || f.asked;
    if (f.step == Downloaded) return QStringLiteral("Waiting a minute to see that it is complete");
    if (f.step == Named && !f.sure) return QStringLiteral("Its name is being looked up");
    if (!self) {
        switch (f.step) {
        case Named: return QStringLiteral("Waits for a click: Add to Source Folder");
        case Sent: return QStringLiteral("Waits for a click: Send Now");
        default: return QStringLiteral("Waits for a click: Scan the Library");
        }
    }
    if (m_paused) return QStringLiteral("Paused");
    if (f.step == Named) return w.nameHold.isEmpty() ? QStringLiteral("Gets its name next") : w.nameHold;
    if (f.step == Seen) return w.seeHold.isEmpty() ? QStringLiteral("Jellyfin is asked when the others are there too") : w.seeHold;
    if (!w.sendHold.isEmpty()) return w.sendHold;
    if (f.trouble != Trouble::None && !due(f.next, now)) return QStringLiteral("%1 The next try is at %2.").arg(f.why, timeText(f.next));
    if (!due(m_away, now)) return QStringLiteral("Waits until %1 answers").arg(w.server);
    if (!f.asked && !m_hours.isEmpty() && !jobs::isQuiet(m_hours, now.toLocalTime().time()))
        return QStringLiteral("Waits until %1").arg(jobs::hourText(m_hours.section(QLatin1Char('-'), 0, 0).toInt()));
    return w.sending ? QStringLiteral("Is sent after the others") : QStringLiteral("Is sent next");
}

QString Book::headText(const File& f, const World& w, const QDateTime& now) const
{
    if (f.before) return QStringLiteral("This file was here before the first look, so it doesn't go on its way automatically.");
    if (f.leftOut) return QStringLiteral("Left out: nothing happens with this file until it is put back.");
    if (f.state == State::Look && !f.arrived()) {
        if (f.trouble == Trouble::NoMatch) return QStringLiteral("Stopped at Named: no film or show has this name, so Jellyfin couldn't show it.");
        return QStringLiteral("Stopped at %1. %2").arg(stepName(f.step), f.why);
    }
    const QString t = nowText(f, w, now);
    return t.endsWith(QLatin1Char('.')) || t.endsWith(QLatin1Char('?')) ? t : t + QLatin1Char('.');
}

QString Book::moreText(const File& f, const World& w, const QDateTime& now) const
{
    Q_UNUSED(now);
    const QString others = QStringLiteral("The other files go on meanwhile.");
    if (f.before) return QStringLiteral("Put on Its Way takes it in, and it goes through the four steps as a new one.");
    if (f.leftOut) return QStringLiteral("Nothing was deleted: the download is where it was, and so is everything that was made of it.");
    if (f.state == State::Look && !f.arrived()) {
        switch (f.trouble) {
        case Trouble::CutOff: return QStringLiteral("Its download was removed before it was complete. Download it again, or leave it out.");
        case Trouble::TakenOut: return QStringLiteral("Add to Source Folder makes it again. ") + others;
        case Trouble::SameName: return QStringLiteral("Leave out one of the two, and the other goes on. The downloads stay as they are.");
        case Trouble::Different: return QStringLiteral("Nothing was replaced. Look at both files on the Transfer page, or leave this one out. ") + others;
        case Trouble::Room: return QStringLiteral("It goes on automatically when there is room again.");
        case Trouble::Target: return QStringLiteral("Choose Target Folder asks where it goes. ") + others;
        case Trouble::Away:
        case Trouble::Cut: return QStringLiteral("It is tried again every 15 minutes, and goes on automatically when %1 answers.").arg(w.server);
        case Trouble::SignIn: return QStringLiteral("It goes on automatically after a sign-in to %1.").arg(w.server);
        case Trouble::NotSeen: return QStringLiteral("The file is on the server. Jellyfin is asked again every 15 minutes.");
        case Trouble::NotSent: return QStringLiteral("The file stays in the source folder. ") + others;
        case Trouble::Method: return QStringLiteral("Choose Built-In Copy as the method on the Transfer page, and it goes on automatically. ") + others;
        default: return QStringLiteral("The download stays as it is. ") + others;
        }
    }
    if (f.step >= Seen && !f.to.isEmpty()) return QStringLiteral("It is here: ") + f.to;
    if (!f.target.isEmpty()) return (f.step == Named ? QStringLiteral("Its new name: ") : QStringLiteral("In the source folder: ")) + f.target;
    return QStringLiteral("The download itself is never renamed or moved.");
}

// ---------------------------------------------------------------------------------------------------------------
// The file

QByteArray Book::toJson() const
{
    QJsonObject o;
    o[QStringLiteral("way")] = 1;
    QJsonArray self, said, files;
    for (int k = 0; k < StepCount; ++k) {
        self << m_self[k];
        said << m_explained[k];
    }
    o[QStringLiteral("self")] = self;
    o[QStringLiteral("said")] = said;
    o[QStringLiteral("hours")] = m_hours;
    o[QStringLiteral("paused")] = m_paused;
    o[QStringLiteral("folder")] = m_folder;
    QJsonObject folders;
    for (auto k = m_folders.cbegin(); k != m_folders.cend(); ++k) folders[k.key()] = ms(k.value());
    o[QStringLiteral("folders")] = folders;
    QList<const File*> l;
    for (const File& f : m_files) l << &f;
    std::sort(l.begin(), l.end(), [](const File* a, const File* b) { return a->number < b->number; });
    for (const File* f : std::as_const(l)) {
        QJsonObject x{{QStringLiteral("folder"), f->folder}, {QStringLiteral("path"), f->path}, {QStringLiteral("bytes"), f->bytes},
                      {QStringLiteral("modified"), ms(f->modified)}, {QStringLiteral("since"), ms(f->since)}};
        const auto put = [&x](const char* k, const QJsonValue& v) { x[QLatin1String(k)] = v; };
        if (f->gone.isValid()) put("gone", ms(f->gone));
        if (f->before) {
            put("before", f->state == State::Busy ? 2 : 1);
            files << x;
            continue;
        }
        put("step", f->step);
        put("state", int(f->state));
        if (f->trouble != Trouble::None) {
            put("trouble", int(f->trouble));
            put("why", f->why);
        }
        if (f->next.isValid()) put("next", ms(f->next));
        if (f->tries) put("tries", f->tries);
        if (f->asked) put("asked", true);
        if (f->leftOut) put("out", true);
        if (f->sure) put("sure", true);
        if (!f->title.isEmpty()) put("title", f->title);
        if (!f->target.isEmpty()) {
            put("target", f->target);
            put("ready", f->ready);
            if (f->files != QStringList{f->target}) put("files", QJsonArray::fromStringList(f->files));
        }
        if (!f->to.isEmpty()) put("to", f->to);
        if (f->sentAt.isValid()) put("sent", ms(f->sentAt));
        if (f->scannedAt.isValid()) put("scanned", ms(f->scannedAt));
        if (!f->item.isEmpty()) put("item", f->item);
        if (f->poster) put("poster", true);
        if (f->words) put("words", true);
        files << x;
    }
    o[QStringLiteral("files")] = files;
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

bool Book::fromJson(const QByteArray& json)
{
    QJsonParseError e;
    const QJsonDocument d = QJsonDocument::fromJson(json, &e);
    if (e.error != QJsonParseError::NoError || !d.isObject() || d.object().value(QStringLiteral("way")).toInt() < 1 ||
        !d.object().value(QStringLiteral("files")).isArray())
        return false;
    const QJsonObject o = d.object();
    Book b;
    const QJsonArray self = o.value(QStringLiteral("self")).toArray(), said = o.value(QStringLiteral("said")).toArray();
    for (int k = 0; k < StepCount; ++k) {
        b.m_self[k] = self.at(k).toBool();
        b.m_explained[k] = said.at(k).toBool();
    }
    b.m_hours = o.value(QStringLiteral("hours")).toString();
    static const QRegularExpression hours(QStringLiteral("^([01]?\\d|2[0-3])-([01]?\\d|2[0-3])$"));
    if (!hours.match(b.m_hours).hasMatch() || b.m_hours.section(QLatin1Char('-'), 0, 0).toInt() == b.m_hours.section(QLatin1Char('-'), 1, 1).toInt()) b.m_hours.clear();
    b.m_paused = o.value(QStringLiteral("paused")).toBool();
    b.m_folder = o.value(QStringLiteral("folder")).toString();
    const QJsonObject folders = o.value(QStringLiteral("folders")).toObject();
    for (auto k = folders.begin(); k != folders.end(); ++k) b.m_folders.insert(k.key(), at(k.value()));
    for (const QJsonValue& v : o.value(QStringLiteral("files")).toArray()) {
        const QJsonObject x = v.toObject();
        const auto get = [&x](const char* k) { return x.value(QLatin1String(k)); };
        File f;
        f.folder = get("folder").toString();
        f.path = get("path").toString();
        if (f.path.isEmpty() || f.folder.isEmpty()) continue;
        f.key = keyOf(f.folder, f.path);
        f.number = ++b.m_last;
        f.bytes = get("bytes").toInteger();
        f.modified = at(get("modified"));
        f.since = at(get("since"));
        f.gone = at(get("gone"));
        if (const int before = get("before").toInt()) {
            f.before = true;
            f.state = before == 2 ? State::Busy : State::Rest;
            b.m_files.insert(f.key, f);
            continue;
        }
        f.step = qBound(int(Downloaded), get("step").toInt(), int(StepCount));
        f.state = State(qBound(0, get("state").toInt(), int(State::Done)));
        f.trouble = Trouble(qBound(0, get("trouble").toInt(), int(Trouble::Target)));
        f.why = get("why").toString();
        f.next = at(get("next"));
        f.tries = qMax(0, get("tries").toInt());
        f.asked = get("asked").toBool();
        f.leftOut = get("out").toBool();
        f.sure = get("sure").toBool();
        f.title = get("title").toString();
        f.target = get("target").toString();
        f.ready = get("ready").toString();
        for (const QJsonValue& s : get("files").toArray()) f.files << s.toString();
        if (f.files.isEmpty() && !f.target.isEmpty()) f.files << f.target;
        f.to = get("to").toString();
        f.sentAt = at(get("sent"));
        f.scannedAt = at(get("scanned"));
        f.item = get("item").toString();
        f.poster = get("poster").toBool();
        f.words = get("words").toBool();
        // What was being done when the app ended is looked at again. A step past the third needs no more than the question.
        if (f.step >= StepCount) f.state = State::Done;
        else if (f.state == State::Done || (f.state == State::Busy && f.step != Seen)) f.state = State::Rest;
        if (f.step == Seen && f.state == State::Busy && !f.scannedAt.isValid()) f.state = State::Rest;
        if (f.state == State::Look && f.why.isEmpty()) f.state = State::Rest;
        if (f.step == Sent && f.target.isEmpty()) f.step = Named;
        if (!f.target.isEmpty()) b.m_targets.insert(folded(f.target), f.key);
        b.m_files.insert(f.key, f);
    }
    *this = b;
    return true;
}

}  // namespace core::way
