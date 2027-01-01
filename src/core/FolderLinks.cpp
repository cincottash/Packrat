#include "FolderLinks.h"

#include <QDir>
#include <QJsonArray>

namespace core::links {

namespace {
#ifdef Q_OS_WIN
constexpr Qt::CaseSensitivity kCase = Qt::CaseInsensitive;
#else
constexpr Qt::CaseSensitivity kCase = Qt::CaseSensitive;
#endif
QString clean(const QString& path) { return path.trimmed().isEmpty() ? QString() : QDir::cleanPath(QDir::fromNativeSeparators(path.trimmed())); }
QString knownTakes(const QString& t) { return t == QLatin1String("movies") || t == QLatin1String("tv") ? t : QString(); }
}  // namespace

int Links::sourceFor(const QString& kind) const
{
    int both = -1;
    for (int i = 0; i < int(sources.size()); ++i) {
        if (!kind.isEmpty() && sources[i].takes == kind) return i;
        if (sources[i].takes.isEmpty() && both < 0) both = i;
    }
    return both;
}

int Links::sourceOf(const QString& file) const
{
    const QString f = clean(file);
    int best = -1;
    qsizetype longest = -1;
    for (int i = 0; i < int(sources.size()); ++i) {
        const QString root = clean(sources[i].path);
        if (root.isEmpty() || root.size() <= longest) continue;
        const bool in = f.compare(root, kCase) == 0 || f.startsWith(root.endsWith(QLatin1Char('/')) ? root : root + QLatin1Char('/'), kCase);
        if (!in) continue;
        best = i;
        longest = root.size();
    }
    return best;
}

QString kindOf(const QString& name)
{
    const QString first = name.section(QLatin1Char('/'), 0, 0);
    return first == QLatin1String("Movies") ? QStringLiteral("movies") : first == QLatin1String("TV") ? QStringLiteral("tv") : QString();
}

QString nameIn(const Source& s, const QString& name)
{
    return !s.takes.isEmpty() && kindOf(name) == s.takes ? name.section(QLatin1Char('/'), 1) : name;
}

QJsonObject toJson(const Links& l)
{
    QJsonArray sources;
    for (const Source& s : l.sources) {
        QJsonArray targets;
        for (const Target& t : s.targets) targets << QJsonObject{{QStringLiteral("server"), t.server}, {QStringLiteral("path"), t.path}};
        sources << QJsonObject{{QStringLiteral("path"), s.path}, {QStringLiteral("takes"), s.takes}, {QStringLiteral("targets"), targets}};
    }
    return {{QStringLiteral("staging"), QJsonArray::fromStringList(l.staging)}, {QStringLiteral("sources"), sources}};
}

Links fromJson(const QJsonObject& o)
{
    Links l;
    for (const QJsonValue& v : o.value(QLatin1String("staging")).toArray())
        if (const QString s = v.toString(); !s.isEmpty() && !l.staging.contains(s, kCase)) l.staging << s;
    for (const QJsonValue& v : o.value(QLatin1String("sources")).toArray()) {
        const QJsonObject so = v.toObject();
        Source s{so.value(QLatin1String("path")).toString(), knownTakes(so.value(QLatin1String("takes")).toString()), {}};
        for (const QJsonValue& tv : so.value(QLatin1String("targets")).toArray()) {
            const Target t{tv.toObject().value(QLatin1String("server")).toString(), tv.toObject().value(QLatin1String("path")).toString()};
            if (!t.path.isEmpty() && !s.targets.contains(t)) s.targets << t;
        }
        if (!s.path.isEmpty()) l.sources << s;
    }
    return l;
}

}  // namespace core::links
