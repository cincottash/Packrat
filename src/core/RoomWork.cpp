#include "RoomWork.h"

#include <QHash>
#include <QLatin1Char>
#include <QLatin1String>
#include <QSet>

namespace core::room {

namespace {

constexpr int kLook = 200, kBatch = 25;           // so many at a time: a command stays short, and Stop comes soon

QString q(const char* s) { return QString::fromUtf8(s); }

QString whyOf(const QByteArray& err, const QString& otherwise)
{
    const QString raw = QString::fromUtf8(err).trimmed().section(QLatin1Char('\n'), 0, 0);
    return raw.isEmpty() ? otherwise : remote::plainWhy(raw);
}

QString lost() { return q("The connection to the server was lost."); }

QStringList refused(const QByteArray& out)
{
    QStringList l;
    for (const QString& line : QString::fromUtf8(out).split(QLatin1Char('\n')))
        if (line.startsWith(QLatin1String("FAIL\t")) || line.startsWith(QLatin1String("EXISTS\t"))) l << line.section(QLatin1Char('\t'), 1);
    return l;
}

// Put back, and deleted: the same but for the command and what is asked of an item.
Done fromTrash(const QList<Kept>& confirmed, For what, const Shell& sh, const QDateTime& now)
{
    Done r;
    for (qsizetype at = 0; at < confirmed.size(); at += kBatch) {
        if (sh.stopped()) {
            r.stopped = true;
            break;
        }
        const QList<Kept> some = confirmed.mid(at, kBatch);
        const auto stay = [&r](const QList<Kept>& l, const QString& why) {
            for (const Kept& k : l) r.stayed << qMakePair(k.item.originalPath, why);
        };
        QList<remote::TrashItem> items;
        for (const Kept& k : some) items << k.item;
        QByteArray out, err;
        if (!sh.look(trashNowCommand(items), &out)) {
            r.lost = true;
            stay(confirmed.mid(at), lost());
            break;
        }
        const LeftOut left = leftOut(some, out, what, now);
        QList<Kept> going;
        for (int i = 0; i < some.size(); ++i) {
            if (left.why.contains(i)) r.stayed << qMakePair(some.at(i).item.originalPath, left.why.value(i));
            else going << some.at(i);
            if (left.gone.contains(i)) r.gone << some.at(i);
        }
        const QString command = what == For::Good ? emptyCommand(confirmed, going, now) : restoreCommand(confirmed, going);
        if (command.isEmpty()) continue;
        out.clear();
        if (!sh.change(command, &out, &err)) {
            // Some of them may be done all the same. What isn't in the Trash any more is found out the next time.
            r.lost = !sh.stopped();
            r.stopped = !r.lost;
            stay(going, r.lost ? lost() : q("It was stopped before that was certain."));
            if (r.lost) stay(confirmed.mid(at + kBatch), lost());
            break;
        }
        // What is true is what lies there now, not what the command said.
        QByteArray after;
        items.clear();
        for (const Kept& k : std::as_const(going)) items << k.item;
        qint64 clock = 0;
        const QStringList no = refused(out);
        const bool saw = sh.look(trashNowCommand(items), &after);
        const QList<InTrash> then = parseTrashNow(items, after, &clock);
        for (int i = 0; i < going.size(); ++i) {
            const Kept& k = going.at(i);
            const bool there = saw && clock > 0 ? then.at(i).now.type != '-' : no.contains(k.item.originalPath);
            if (there) r.stayed << qMakePair(k.item.originalPath, whyOf(err, what == For::Good ? q("The server didn't delete it.") : q("There is something with that name now.")));
            else r.kept << k;
        }
        sh.step(int(qMin(at + kBatch, confirmed.size())), int(confirmed.size()));
    }
    return r;
}

}  // namespace

bool lookAt(const QStringList& paths, Input* in, const Shell& sh)
{
    QHash<QString, Now> all;
    qint64 clock = 0;
    for (qsizetype at = 0; at < paths.size() || at == 0; at += kLook) {
        if (sh.stopped()) return false;
        const QStringList some = paths.mid(at, kLook);
        QByteArray out;
        if (!sh.look(nowCommand(some), &out)) return false;
        all.insert(parseNow(some, out, &clock));
        if (clock <= 0) return false;
        sh.step(int(qMin(at + kLook, paths.size())), int(paths.size()));
    }
    in->now = all;
    in->clock = clock;
    return true;
}

Done moveAll(const Plan& confirmed, Input in, const Shell& sh)
{
    Done r;
    const QList<Step>& all = confirmed.steps;
    Shell quiet = sh;
    quiet.step = [](int, int) {};
    for (qsizetype at = 0; at < all.size(); at += kBatch) {
        if (sh.stopped()) {
            r.stopped = true;
            break;
        }
        const QList<Step> some = all.mid(at, kBatch);
        const auto stay = [&r](const QList<Step>& l, const QString& why) {
            for (const Step& s : l) r.stayed << qMakePair(s.thing.path, why);
        };
        if (!lookAt(toLookAt(some), &in, quiet)) {
            r.stopped = sh.stopped();
            r.lost = !r.stopped;
            if (r.lost) stay(all.mid(at), lost());
            break;
        }
        const Round now = round(confirmed, some, in);
        r.stayed += now.stayed;
        const QString command = moveCommand(confirmed, now.going);
        if (command.isEmpty()) continue;
        QByteArray out, err;
        const bool ran = sh.change(command, &out, &err);
        const remote::Trashed t = remote::parseTrashed(QString::fromUtf8(out));
        QSet<QString> moved;
        for (const remote::TrashItem& i : t.moved) moved << i.originalPath;
        if (!t.moved.isEmpty()) {
            QByteArray seen;
            qint64 clock = 0;
            const bool saw = ran && sh.look(trashNowCommand(t.moved), &seen);
            const QList<InTrash> there = parseTrashNow(t.moved, saw ? seen : QByteArray(), &clock);
            QList<Kept> kept;
            for (int i = 0; i < t.moved.size(); ++i) {
                const remote::TrashItem& item = t.moved.at(i);
                Kept k;
                k.server = confirmed.server;
                k.drive = confirmed.drive;
                k.item = item;
                k.put = QDateTime::currentDateTime();
                for (const Step& s : some) {
                    if (s.thing.path != item.originalPath) continue;
                    k.why = s.why;
                    if (remember(&k, there.at(i), clock)) {
                        kept << k;
                    } else {
                        r.unknown << item;
                        r.unknownFiles += s.thing.isDir ? s.thing.count : 1;
                        r.unknownSize += s.thing.size;
                    }
                    break;
                }
            }
            r.kept += kept;
            if (!kept.isEmpty()) sh.keep(kept);
        }
        const bool stopped = !ran && sh.stopped();
        if (!stopped) {
            const QString why = !ran ? lost() : !t.stayed.isEmpty() ? q("Its drive has no Trash, and none could be made there.") : whyOf(err, q("The server didn't move it."));
            for (const QString& p : now.going)
                if (!moved.contains(p)) r.stayed << qMakePair(p, why);
        }
        if (!ran) {
            r.stopped = stopped;
            r.lost = !stopped;
            if (r.lost) stay(all.mid(at + kBatch), lost());
            break;
        }
        sh.step(int(qMin(at + kBatch, all.size())), int(all.size()));
    }
    return r;
}

Done putBackAll(const QList<Kept>& confirmed, const Shell& sh, const QDateTime& now) { return fromTrash(confirmed, For::Undo, sh, now); }
Done putBackMoved(const QList<remote::TrashItem>& moved, const Shell& sh)
{
    Done r;
    for (qsizetype at = 0; at < moved.size(); at += kBatch) {
        const auto stay = [&r](const QList<remote::TrashItem>& l, const QString& why) {
            for (const remote::TrashItem& i : l) r.stayed << qMakePair(i.originalPath, why);
        };
        if (sh.stopped()) {
            r.stopped = true;
            stay(moved.mid(at), q("It was stopped before that."));
            break;
        }
        const QList<remote::TrashItem> some = moved.mid(at, kBatch);
        QByteArray out, err;
        qint64 clock = 0;
        if (!sh.look(trashNowCommand(some), &out)) {
            r.lost = true;
            stay(moved.mid(at), lost());
            break;
        }
        const QList<InTrash> is = parseTrashNow(some, out, &clock);
        QList<remote::TrashItem> going;
        for (int i = 0; i < some.size(); ++i) {
            const char type = is.at(i).now.type;
            if (clock <= 0 || (type != 'f' && type != 'd' && type != '-')) stay({some.at(i)}, q("The Trash couldn't be looked at."));
            else if (type == '-') stay({some.at(i)}, q("It isn't in the Trash any more."));
            else if (!isNoteOf(is.at(i).note, some.at(i))) stay({some.at(i)}, q("Something else has its place in the Trash now."));
            else going << some.at(i);
        }
        if (going.isEmpty()) continue;
        out.clear();
        if (!sh.change(remote::restoreCommand(going), &out, &err)) {
            r.lost = !sh.stopped();
            r.stopped = !r.lost;
            stay(going, r.lost ? lost() : q("It was stopped before that was certain."));
            if (r.lost) stay(moved.mid(at + kBatch), lost());
            break;
        }
        QByteArray after;
        const QStringList no = refused(out);
        const bool saw = sh.look(trashNowCommand(going), &after);
        const QList<InTrash> then = parseTrashNow(going, after, &clock);
        for (int i = 0; i < going.size(); ++i) {
            const bool there = saw && clock > 0 ? then.at(i).now.type != '-' : no.contains(going.at(i).originalPath);
            if (there) stay({going.at(i)}, whyOf(err, q("There is something with that name now.")));
            else r.unknown << going.at(i);
        }
    }
    return r;
}

Done emptyAll(const QList<Kept>& confirmed, const Shell& sh, const QDateTime& now) { return fromTrash(confirmed, For::Good, sh, now); }

}  // namespace core::room
