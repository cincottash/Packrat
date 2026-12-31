#include "SyncPair.h"

#include <QUuid>

using namespace core::sync;

namespace {
template <typename E>
struct Word { E value; const char* text; };
constexpr Word<Direction> kDirections[] = {{Direction::Both, "both"}, {Direction::ToServer, "to_server"}, {Direction::ToPc, "to_pc"}};
constexpr Word<Deletions> kDeletions[] = {{Deletions::Never, "never"}, {Deletions::Trash, "trash"}};
constexpr Word<Conflict> kConflicts[] = {{Conflict::Newer, "newer"}, {Conflict::Ask, "ask"}, {Conflict::Both, "both"}};

template <typename E, size_t N>
QString text(const Word<E> (&words)[N], E value)
{
    for (const auto& w : words)
        if (w.value == value) return QLatin1String(w.text);
    return QLatin1String(words[0].text);
}
// What isn't known (a file changed by hand, a later version's) is the first one, which is the careful one.
template <typename E, size_t N>
E value(const Word<E> (&words)[N], const QString& text)
{
    for (const auto& w : words)
        if (text == QLatin1String(w.text)) return w.value;
    return words[0].value;
}
}  // namespace

QString SyncPair::newId() { return QUuid::createUuid().toString(QUuid::Id128).left(12); }

Rules SyncPair::rules() const
{
    Rules r;
    r.direction = direction;
    r.deletions = deletions;
    r.conflict = conflict;
    return r;
}

QJsonObject SyncPair::toJson() const
{
    const auto time = [](const QDateTime& t) { return t.isValid() ? t.toUTC().toString(Qt::ISODate) : QString(); };
    return QJsonObject{{QStringLiteral("id"), id}, {QStringLiteral("name"), name}, {QStringLiteral("pc"), pc}, {QStringLiteral("server"), server},
                       {QStringLiteral("server_folder"), serverFolder}, {QStringLiteral("direction"), text(kDirections, direction)},
                       {QStringLiteral("deletions"), text(kDeletions, deletions)}, {QStringLiteral("conflict"), text(kConflicts, conflict)},
                       {QStringLiteral("when"), when}, {QStringLiteral("looked"), time(looked)}, {QStringLiteral("differ"), differ},
                       {QStringLiteral("clashes"), clashes}, {QStringLiteral("gone"), gone}, {QStringLiteral("ran"), time(ran)}};
}

SyncPair SyncPair::fromJson(const QJsonObject& o)
{
    const auto s = [&o](const char* k) { return o.value(QLatin1String(k)).toString(); };
    const auto time = [&s](const char* k) { return QDateTime::fromString(s(k), Qt::ISODate).toLocalTime(); };
    SyncPair p;
    p.id = s("id");
    p.name = s("name");
    p.pc = s("pc");
    p.server = s("server");
    p.serverFolder = s("server_folder");
    p.direction = value(kDirections, s("direction"));
    p.deletions = value(kDeletions, s("deletions"));
    p.conflict = value(kConflicts, s("conflict"));
    const QString w = s("when");
    for (const syncpair::When& known : syncpair::whens())
        if (known.key == w) p.when = w;
    p.looked = time("looked");
    p.differ = o.value(QLatin1String("differ")).toInt(-1);
    p.clashes = o.value(QLatin1String("clashes")).toInt();
    p.gone = o.value(QLatin1String("gone")).toInt();
    p.ran = time("ran");
    return p;
}

namespace syncpair {

const QList<When>& whens()
{
    static const QList<When> list{{QStringLiteral("hand"), QStringLiteral("By Hand")},
                                  {QStringLiteral("quarter"), QStringLiteral("Every 15 Minutes")},
                                  {QStringLiteral("hour"), QStringLiteral("Every Hour")},
                                  {QStringLiteral("six"), QStringLiteral("Every 6 Hours")},
                                  {QStringLiteral("night"), QStringLiteral("Every Night at 3:00")},
                                  {QStringLiteral("week"), QStringLiteral("Every Sunday at 3:00")}};
    return list;
}

QDateTime nextRun(const QString& when, const QDateTime& ran, const QDateTime& now)
{
    const int minutes = when == QLatin1String("quarter") ? 15 : when == QLatin1String("hour") ? 60 : when == QLatin1String("six") ? 360 : 0;
    if (minutes > 0) {
        // One that's overdue (Packrat was closed) runs a minute from now, not in the middle of the start. (A time that
        // lies ahead is from a clock that was wrong.)
        const QDateTime soon = now.addSecs(60);
        return ran.isValid() && ran <= now ? qMax(ran.addSecs(minutes * 60), soon) : soon;
    }
    if (when != QLatin1String("night") && when != QLatin1String("week")) return {};
    QDateTime at(now.date(), QTime(3, 0));
    if (at <= now) at = QDateTime(now.date().addDays(1), QTime(3, 0));
    if (when == QLatin1String("week"))
        while (at.date().dayOfWeek() != Qt::Sunday) at = QDateTime(at.date().addDays(1), QTime(3, 0));
    return at;
}

}  // namespace syncpair
