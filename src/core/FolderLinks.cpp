#include "FolderLinks.h"

#include <QDir>
#include <QJsonArray>
#include <QRegularExpression>

#include <algorithm>
#include <utility>

namespace core::links {

namespace {
#ifdef Q_OS_WIN
constexpr Qt::CaseSensitivity kCase = Qt::CaseInsensitive;
#else
constexpr Qt::CaseSensitivity kCase = Qt::CaseSensitive;
#endif
QString clean(const QString& path) { return path.trimmed().isEmpty() ? QString() : QDir::cleanPath(QDir::fromNativeSeparators(path.trimmed())); }
QString knownTakes(const QString& t) { return t == QLatin1String("movies") || t == QLatin1String("tv") ? t : QString(); }
bool same(const QString& a, const QString& b) { return clean(a).compare(clean(b), kCase) == 0; }

int innermost(const QStringList& roots, const QString& file)
{
    const QString f = clean(file);
    int best = -1;
    qsizetype longest = -1;
    for (int i = 0; i < int(roots.size()); ++i) {
        const QString root = clean(roots[i]);
        if (root.isEmpty() || root.size() <= longest) continue;
        if (f.compare(root, kCase) != 0 && !f.startsWith(root.endsWith(QLatin1Char('/')) ? root : root + QLatin1Char('/'), kCase)) continue;
        best = i;
        longest = root.size();
    }
    return best;
}
}  // namespace

QString Target::placeOf(const QString& name) const
{
    QString root = path;
    while (root.size() > 1 && root.endsWith(QLatin1Char('/'))) root.chop(1);
    const QString whole = QDir::cleanPath(name.isEmpty() ? root : root.endsWith(QLatin1Char('/')) ? root + name : root + QLatin1Char('/') + name);
    return server.isEmpty() ? whole : server + QLatin1Char(':') + whole;
}

// ---------------------------------------------------------------------------------------------------------------
// What feeds what

bool Links::isCut(const QString& from, const QString& to) const
{
    return std::any_of(cuts.cbegin(), cuts.cend(), [&](const Cut& c) { return same(c.staging, from) && same(c.source, to); });
}

int Links::sourceFor(const QString& kind, const QString& from) const
{
    int both = -1;
    for (int i = 0; i < int(sources.size()); ++i) {
        if (!from.isEmpty() && isCut(from, sources[i].path)) continue;
        if (!kind.isEmpty() && sources[i].takes == kind) return i;
        if (sources[i].takes.isEmpty() && both < 0) both = i;
    }
    return both;
}

int Links::source(const QString& path) const
{
    for (int i = 0; i < int(sources.size()); ++i)
        if (same(sources[i].path, path)) return i;
    return -1;
}

int Links::sourceOf(const QString& file) const
{
    QStringList roots;
    for (const Source& s : sources) roots << s.path;
    return innermost(roots, file);
}

int Links::stagingOf(const QString& file) const { return innermost(staging, file); }

bool Links::feeds(int from, int to) const
{
    if (from < 0 || from >= staging.size() || to < 0) return false;
    return sourceFor(QStringLiteral("movies"), staging[from]) == to || sourceFor(QStringLiteral("tv"), staging[from]) == to;
}

// ---------------------------------------------------------------------------------------------------------------
// Changes

bool Links::addStaging(const QString& path)
{
    const QString p = clean(path);
    if (p.isEmpty() || staging.contains(p, kCase)) return false;
    staging << p;
    return true;
}

bool Links::setStaging(int at, const QString& path)
{
    const QString p = clean(path);
    if (at < 0 || at >= staging.size() || p.isEmpty()) return false;
    if (same(staging[at], p)) return true;
    if (staging.contains(p, kCase)) return false;
    for (Cut& c : cuts)
        if (same(c.staging, staging[at])) c.staging = p;
    staging[at] = p;
    return true;
}

void Links::removeStaging(int at)
{
    if (at < 0 || at >= staging.size()) return;
    const QString p = staging.takeAt(at);
    cuts.removeIf([&p](const Cut& c) { return same(c.staging, p); });
}

bool Links::addSource(const QString& path, const QString& takes)
{
    const QString p = clean(path);
    if (p.isEmpty() || source(p) >= 0) return false;
    sources << Source{p, knownTakes(takes), {}};
    return true;
}

bool Links::setSource(int at, const QString& path)
{
    const QString p = clean(path);
    if (at < 0 || at >= sources.size() || p.isEmpty()) return false;
    if (const int there = source(p); there >= 0) return there == at;
    for (Cut& c : cuts)
        if (same(c.source, sources[at].path)) c.source = p;
    sources[at].path = p;
    return true;
}

void Links::setTakes(int at, const QString& takes, const std::function<QString(const Target&)>& holds)
{
    if (at < 0 || at >= sources.size() || sources[at].takes == knownTakes(takes)) return;
    const QString before = sources[at].takes, now = knownTakes(takes);
    sources[at].takes = now;
    if (now.isEmpty()) return;
    const QList<Target> linked = sources[at].targets;
    for (const Target& t : linked) {
        const QString its = holds ? holds(t) : holdsByName(t.path);
        if (its == now) continue;
        if (!its.isEmpty()) {
            unlink(at, t);
        } else if (before.isEmpty()) {       // the films have landed in its folder Movies so far: they still do
            const Target inside{t.server, t.placeOf(now == QLatin1String("tv") ? QStringLiteral("TV") : QStringLiteral("Movies")).mid(t.server.isEmpty() ? 0 : t.server.size() + 1)};
            unlink(at, t);
            link(at, inside);
            if (std::none_of(sources.cbegin(), sources.cend(), [&t](const Source& s) { return s.targets.contains(t); })) targets.removeAll(t);
        }
    }
}

void Links::removeSource(int at)
{
    if (at < 0 || at >= sources.size()) return;
    const QString p = sources.takeAt(at).path;
    cuts.removeIf([&p](const Cut& c) { return same(c.source, p); });
}

bool Links::addTarget(const Target& t)
{
    if (!t.isValid() || targets.contains(t)) return false;
    targets << t;
    return true;
}

bool Links::setTarget(const Target& from, const Target& to)
{
    if (!to.isValid()) return false;
    if (from == to) return true;
    const bool there = targets.contains(to);
    for (qsizetype i = targets.size() - 1; i >= 0; --i)
        if (targets[i] == from) there ? targets.removeAt(i) : void(targets[i] = to);
    for (Source& s : sources)
        if (const qsizetype i = s.targets.indexOf(from); i >= 0) s.targets.contains(to) ? s.targets.removeAt(i) : void(s.targets[i] = to);
    return true;
}

void Links::removeTarget(const Target& t)
{
    targets.removeAll(t);
    for (Source& s : sources) s.targets.removeAll(t);
}

bool Links::link(int at, const Target& t)
{
    if (at < 0 || at >= sources.size() || !t.isValid()) return false;
    addTarget(t);
    if (sources[at].targets.contains(t)) return false;
    sources[at].targets << t;
    return true;
}

bool Links::unlink(int at, const Target& t) { return at >= 0 && at < sources.size() && sources[at].targets.removeAll(t) > 0; }

void Links::feed(int from, int to)
{
    if (from < 0 || from >= staging.size() || to < 0 || to >= sources.size()) return;
    const QString st = staging[from], p = sources[to].path, takes = sources[to].takes;
    cuts.removeIf([&](const Cut& c) { return same(c.staging, st) && same(c.source, p); });
    // Those that are before it in line for the same: first the ones of its own kind; the ones for films or shows alone only
    // when a folder for both would get nothing otherwise.
    for (const bool alone : {false, true}) {
        if (feeds(from, to)) return;
        for (const Source& s : std::as_const(sources))
            if (!same(s.path, p) && (s.takes == takes || (alone && takes.isEmpty())) && !isCut(st, s.path)) cuts << Cut{st, s.path};
    }
}

void Links::starve(int from, int to)
{
    if (from < 0 || from >= staging.size() || to < 0 || to >= sources.size() || isCut(staging[from], sources[to].path)) return;
    cuts << Cut{staging[from], sources[to].path};
}

// ---------------------------------------------------------------------------------------------------------------
// Names

QString holdsByName(const QString& path) { return kindOf(clean(path).section(QLatin1Char('/'), -1)); }

QString kindOf(const QString& name)
{
    const QString first = name.section(QLatin1Char('/'), 0, 0);
    return first == QLatin1String("Movies") ? QStringLiteral("movies") : first == QLatin1String("TV") ? QStringLiteral("tv") : QString();
}

QString nameIn(const Source& s, const QString& name)
{
    return !s.takes.isEmpty() && kindOf(name) == s.takes ? name.section(QLatin1Char('/'), 1) : name;
}

QString fullName(const Source& s, const QString& inside)
{
    return s.takes.isEmpty() ? inside : (s.takes == QLatin1String("tv") ? QStringLiteral("TV/") : QStringLiteral("Movies/")) + inside;
}

QString itemOf(const QString& name) { return name.section(QLatin1Char('/'), 0, kindOf(name).isEmpty() ? 0 : 1); }

bool goesTo(const Source& s, const QString& name, const QString& holds)
{
    return !s.takes.isEmpty() || holds.isEmpty() || kindOf(name) == holds;
}

QString nameAt(const Source& s, const QString& name, const QString& holds)
{
    return s.takes.isEmpty() && !holds.isEmpty() && kindOf(name) == holds ? name.section(QLatin1Char('/'), 1) : name;
}

// ---------------------------------------------------------------------------------------------------------------
// What was kept before

Links takenOver(const Single& one)
{
    Links l;
    static const QRegularExpression ofWindows(QStringLiteral("^([A-Za-z]:|\\\\\\\\)"));
    QString to = one.to.trimmed(), folder = one.folder.trimmed();
    const bool here = one.target == QLatin1String("folder");
    if (here && folder.isEmpty()) folder = std::exchange(to, QString());
    if (ofWindows.match(to).hasMatch()) to.clear();
    if (!clean(one.staging).isEmpty()) l.staging << clean(one.staging);
    l.sources << Source{clean(one.ready), {}, {}};
    if (const QString from = clean(one.from); !from.isEmpty() && !same(from, l.sources[0].path)) l.sources << Source{from, {}, {}};
    l.server = one.server;
    const Target local{{}, clean(folder)}, remote{one.server, to.isEmpty() ? QString() : clean(to)};
    const Target active = here ? local : remote, other = here ? remote : local;
    if (active.isValid()) {
        for (int i = 0; i < l.sources.size(); ++i) l.link(i, active);
        l.usualTargets = false;
    }
    l.addTarget(other);                      // typed once and not in use: it stays a click away
    if (here && !active.isValid()) l.usualTargets = false;
    return l;
}

Links complete(Links l, const QString& usualStaging, const std::function<QString(const QString&)>& usualSource, const QList<Target>& usual,
               const std::function<QString(const Target&)>& holds)
{
    if (l.staging.isEmpty() && !clean(usualStaging).isEmpty()) l.staging << clean(usualStaging);
    if (l.sources.isEmpty()) l.sources << Source{};
    for (Source& s : l.sources)
        if (s.path.isEmpty() && usualSource) s.path = clean(usualSource(l.staging.value(0)));
    if (l.usualTargets)
        for (const Target& t : usual) {
            l.addTarget(t);
            const QString its = holds ? holds(t) : holdsByName(t.path);
            for (Source& s : l.sources)
                if ((s.takes.isEmpty() || its.isEmpty() || its == s.takes) && !s.targets.contains(t)) s.targets << t;
        }
    return l;
}

QJsonObject toJson(const Target& t) { return {{QStringLiteral("server"), t.server}, {QStringLiteral("path"), t.path}}; }
Target targetFrom(const QJsonObject& o) { return {o.value(QLatin1String("server")).toString(), o.value(QLatin1String("path")).toString()}; }

QJsonObject toJson(const Links& l)
{
    const auto list = [](const QList<Target>& all) {
        QJsonArray a;
        for (const Target& t : all) a << toJson(t);
        return a;
    };
    QJsonArray sources, cuts;
    for (const Source& s : l.sources) {
        QJsonObject o{{QStringLiteral("path"), s.path}, {QStringLiteral("takes"), s.takes}, {QStringLiteral("targets"), list(s.targets)}};
        if (s.path.isEmpty()) o[QStringLiteral("usual")] = true;
        sources << o;
    }
    for (const Cut& c : l.cuts) cuts << QJsonObject{{QStringLiteral("staging"), c.staging}, {QStringLiteral("source"), c.source}};
    return {{QStringLiteral("staging"), QJsonArray::fromStringList(l.staging)}, {QStringLiteral("sources"), sources}, {QStringLiteral("targets"), list(l.targets)},
            {QStringLiteral("cuts"), cuts}, {QStringLiteral("usual_targets"), l.usualTargets}, {QStringLiteral("server"), l.server}};
}

Links fromJson(const QJsonObject& o)
{
    Links l;
    for (const QJsonValue& v : o.value(QLatin1String("staging")).toArray())
        if (const QString s = v.toString(); !s.isEmpty() && !l.staging.contains(s, kCase)) l.staging << s;
    bool usual = false;
    for (const QJsonValue& v : o.value(QLatin1String("targets")).toArray()) l.addTarget(targetFrom(v.toObject()));
    for (const QJsonValue& v : o.value(QLatin1String("sources")).toArray()) {
        const QJsonObject so = v.toObject();
        Source s{so.value(QLatin1String("path")).toString(), knownTakes(so.value(QLatin1String("takes")).toString()), {}};
        for (const QJsonValue& tv : so.value(QLatin1String("targets")).toArray()) {
            const Target t = targetFrom(tv.toObject());
            if (t.isValid() && !s.targets.contains(t)) s.targets << t;
        }
        const bool its = s.path.isEmpty() && so.value(QLatin1String("usual")).toBool();
        if (s.path.isEmpty() ? !its || usual : l.source(s.path) >= 0) continue;
        usual |= its;
        for (const Target& t : std::as_const(s.targets)) l.addTarget(t);
        l.sources << s;
    }
    for (const QJsonValue& v : o.value(QLatin1String("cuts")).toArray())
        if (const Cut c{v.toObject().value(QLatin1String("staging")).toString(), v.toObject().value(QLatin1String("source")).toString()}; !c.staging.isEmpty() && !l.cuts.contains(c)) l.cuts << c;
    l.usualTargets = o.value(QLatin1String("usual_targets")).toBool(l.targets.isEmpty());
    l.server = o.value(QLatin1String("server")).toString();
    return l;
}

}  // namespace core::links
