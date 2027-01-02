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
    r.newOnly = newOnly;
    return r;
}

QJsonObject SyncPair::toJson() const
{
    const auto time = [](const QDateTime& t) { return t.isValid() ? t.toUTC().toString(Qt::ISODate) : QString(); };
    return QJsonObject{{QStringLiteral("id"), id}, {QStringLiteral("name"), name}, {QStringLiteral("pc"), pc}, {QStringLiteral("server"), server},
                       {QStringLiteral("server_folder"), serverFolder}, {QStringLiteral("direction"), text(kDirections, direction)},
                       {QStringLiteral("deletions"), text(kDeletions, deletions)}, {QStringLiteral("conflict"), text(kConflicts, conflict)},
                       {QStringLiteral("new_only"), newOnly}, {QStringLiteral("when"), when}, {QStringLiteral("repeat"), repeat.toJson()}, {QStringLiteral("looked"), time(looked)}, {QStringLiteral("differ"), differ},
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
    p.newOnly = o.value(QLatin1String("new_only")).toBool();
    p.repeat = core::Repeat::fromJson(o.value(QLatin1String("repeat")).toObject());
    const QString w = s("when");
    if (w == QLatin1String("custom") && p.repeat.isValid()) p.when = w;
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
    static const QList<When> list{{QStringLiteral("hand"), QStringLiteral("Manually")},
                                  {QStringLiteral("quarter"), QStringLiteral("Every 15 Minutes")},
                                  {QStringLiteral("hour"), QStringLiteral("Every Hour")},
                                  {QStringLiteral("six"), QStringLiteral("Every 6 Hours")},
                                  {QStringLiteral("night"), QStringLiteral("Every Day at 3:00 AM")},
                                  {QStringLiteral("week"), QStringLiteral("Every Sunday at 3:00 AM")}};
    return list;
}

const QList<HowText>& hows()
{
    static const QList<HowText> list{
        {How::SendNew, QStringLiteral("Send New Files Only"), QStringLiteral("Sends what the server doesn't have yet. Nothing is ever deleted or overwritten, and files you clear from the PC stay on the server."), QStringLiteral("forward"), QStringLiteral("Never changes or deletes anything")},
        {How::SendChanged, QStringLiteral("Send New and Changed Files"), QStringLiteral("Also replaces a file on the server when yours is newer. The older one goes to the server's Trash."), QStringLiteral("forward"), QStringLiteral("Nothing changes on the PC")},
        {How::Get, QStringLiteral("Get New Files From the Server"), QStringLiteral("The other direction: the PC receives new and changed files, also those you cleared from it, and the server stays as it is."), QStringLiteral("back"), QStringLiteral("Nothing changes on the server")},
        {How::Same, QStringLiteral("Keep Both Sides the Same"), QStringLiteral("New and changed files go both ways. Deleted files go to the Trash on the other side only if you also turn that on."), QStringLiteral("transfer"), QStringLiteral("Each side gets what's new on the other")}};
    return list;
}

const HowText& text(How h) { return hows().at(int(h)); }

How howOf(const SyncPair& p)
{
    if (p.direction == Direction::ToPc) return How::Get;
    if (p.direction == Direction::Both) return How::Same;
    return p.newOnly ? How::SendNew : How::SendChanged;
}

void give(SyncPair* p, How h)
{
    p->direction = h == How::Get ? Direction::ToPc : h == How::Same ? Direction::Both : Direction::ToServer;
    p->newOnly = h == How::SendNew;
    if (!canTrash(h)) p->deletions = Deletions::Never;
}

bool canTrash(How h) { return h != How::SendNew; }
bool canClash(How h) { return h != How::SendNew; }
QString trashText() { return QStringLiteral("Move Deleted Files to the Trash on the Other Side"); }

QString trashTip(How h)
{
    const QString what = h == How::Same ? QStringLiteral("A file that's deleted on one side goes to the Trash on the other.")
                         : h == How::Get ? QStringLiteral("A file that's deleted on the server goes to this PC's Trash.") : QStringLiteral("A file that's deleted on the PC goes to the server's Trash.");
    return what + QStringLiteral(" It can be put back from there.");
}

QDateTime nextRun(const QString& when, const QDateTime& ran, const QDateTime& now, const core::Repeat& r)
{
    if (when == QLatin1String("custom")) {
        // One that was missed is made up for, once, a minute from now: not in the middle of the start.
        const QDateTime at = r.due(ran, now);
        return at.isValid() && at <= now ? now.addSecs(60) : at;
    }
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
