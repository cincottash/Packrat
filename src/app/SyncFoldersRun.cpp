#include "SyncFoldersRun.h"

#include "core/Folders.h"
#include "core/Format.h"
#include "core/RemoteOps.h"
#include "core/SyncDisk.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStorageInfo>
#include <QThread>

using namespace core;
using namespace core::sync;

namespace syncrun {

namespace {

constexpr int SwapAtOnce = 40;                  // files that change places with older ones, in one command

QString native(const QString& p) { return QDir::toNativeSeparators(p); }
QString parentOf(const QString& path) { return path.contains(QLatin1Char('/')) ? path.section(QLatin1Char('/'), 0, -2) : QString(); }
QString inside(const QString& folder, const QString& name) { return folder.isEmpty() ? name : folder + QLatin1Char('/') + name; }
QString filesWord(qint64 n) { return n == 1 ? QStringLiteral("1 file") : QStringLiteral("%1 files").arg(fmt::count(n)); }

// A server command that only looks, and its words when it fails.
bool look(SshSession& s, const QString& command, QByteArray* out, QString* why, Control& c)
{
    QByteArray err;
    int code = 0;
    if (!s.look(command, out, &err, &code, why, [&c] { return !c.go(); })) return false;
    if (code == 0) return true;
    if (why) *why = remote::plainWhy(QString::fromUtf8(err).trimmed().section(QLatin1Char('\n'), 0, 0));
    return false;
}

QByteArray hashOf(const QString& path, bool sha, Control& c, const std::function<void(qint64)>& read)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash h(sha ? QCryptographicHash::Sha256 : QCryptographicHash::Md5);
    qint64 done = 0;
    const qint64 all = f.size();
    QByteArray buffer(1024 * 1024, Qt::Uninitialized);
    while (done < all) {
        const qint64 n = f.read(buffer.data(), buffer.size());
        if (n <= 0 || !c.go()) return {};
        h.addData(QByteArrayView(buffer.constData(), n));
        done += n;
        if (read) read(n);
    }
    return h.result().toHex();
}

}  // namespace

QString serversTrash(const QString& server) { return QStringLiteral("the Trash on %1").arg(server); }
QString pcTrash()
{
#ifdef Q_OS_WIN
    return QStringLiteral("the Recycle Bin");
#else
    return QStringLiteral("the Trash");
#endif
}

bool Control::go()
{
    while (pause && !stop) QThread::msleep(50);
    return !stop;
}

void Control::say(const Progress& p, bool now)
{
    if (!tell || (!now && m_last.isValid() && m_last.elapsed() < 100)) return;
    m_last.start();
    tell(p);
}

int Report::count(How h) const
{
    return int(std::count_if(files.begin(), files.end(), [h](const File& f) { return f.how == h; }));
}

State readState(const Job& j)
{
    QFile f(j.stateFile);
    return f.open(QIODevice::ReadOnly) ? fromJson(f.readAll(), j.of) : State();
}

bool saveState(const Job& j, const State& s)
{
    if (j.stateFile.isEmpty()) return true;
    QDir().mkpath(QFileInfo(j.stateFile).absolutePath());
    QSaveFile f(j.stateFile);
    const QByteArray data = toJson(s, j.of);
    return f.open(QIODevice::WriteOnly) && f.write(data) == data.size() && f.commit();
}

bool remember(const Job& j, const Compared& c)
{
    State s = after(c.plan, {}, c.at);
    s.serverMount = c.last.serverMount;
    s.pcMount = c.last.pcMount;
    s.serverDrives = c.last.serverDrives;
    for (const QString& p : c.last.aside)
        if (c.pc.files.contains(p) || c.server.files.contains(p)) s.aside << p;
    return saveState(j, s);
}

// ---- Looking ----

Compared compare(SshSession& s, const Job& j, Control& c)
{
    Compared r;
    r.at = QDateTime::currentDateTime();
    r.rules = j.rules;
    r.last = readState(j);
    const QString pcFolder = QDir::cleanPath(j.of.pc), serverFolder = QDir::cleanPath(j.of.serverFolder);
    const auto no = [&r, &c](const QString& why) {
        r.stopped = c.stop;
        r.why = r.stopped ? QStringLiteral("Stopped.") : why;
        return r;
    };
#ifdef Q_OS_WIN
    r.rules.windows = true;
#else
    r.rules.windows = false;
#endif
    r.rules.pcRoot = int(pcFolder.size() - (pcFolder.endsWith(QLatin1Char('/')) ? 1 : 0));

    Progress p;
    c.say(p, true);
    const QString goneFor = QStringLiteral(" If it's gone for good, remove this pair and add it again.");
    if (!QFileInfo(pcFolder).isDir()) return no(QStringLiteral("There's no folder %1 on this PC now. Check that its drive is connected.").arg(native(pcFolder)));
    const QString pcMount = mountOf(pcFolder);
    // The folder is there, but the drive that was in its place isn't: what's seen now is the empty place under it.
    const auto lower = [](const QString& was, const QString& now) { return !was.isEmpty() && was != now && (was.startsWith(now) || now.isEmpty()); };
    if (lower(r.last.pcMount, pcMount)) return no(QStringLiteral("The drive at %1 isn't connected now, so nothing was compared.").arg(native(r.last.pcMount)) + goneFor);

    QString why;
    if (!listFolder(pcFolder, &r.pc, &why, [&c] { return !c.go(); }))
        return no(QStringLiteral("The files in %1 couldn't all be read, so nothing was compared: %2").arg(native(pcFolder), why));
    for (const QString& path : j.unfinished) {
        const QString clean = QDir::cleanPath(QDir::fromNativeSeparators(path)), top = pcFolder.endsWith(QLatin1Char('/')) ? pcFolder : pcFolder + QLatin1Char('/');
        if (clean.startsWith(top, r.rules.windows ? Qt::CaseInsensitive : Qt::CaseSensitive)) r.pc.odd.insert(clean.mid(top.size()), Odd::Unfinished);
    }

    QByteArray out;
    const qint64 before = QDateTime::currentSecsSinceEpoch();
    if (!look(s, remote::stoppable(listCommand(serverFolder)), &out, &why, c))
        return no(s.lost() ? QStringLiteral("The connection to %1 was lost.").arg(j.of.server) : QStringLiteral("The files on %1 couldn't be listed, so nothing was compared: %2").arg(j.of.server, why));
    const qint64 after = QDateTime::currentSecsSinceEpoch();
    ServerListing l = parseList(out);
    out.clear();
    if (l.missing) return no(QStringLiteral("There's no folder %1 on %2 now. Check that its drive is mounted there, or make the folder on the Files page.").arg(serverFolder, j.of.server));
    if (!l.ok) return no(QStringLiteral("The files in %1 on %2 couldn't all be read, so nothing was compared.").arg(serverFolder, j.of.server));
    if (lower(r.last.serverMount, l.mount)) return no(QStringLiteral("The drive at %1 isn't mounted on %2 now, so nothing was compared.").arg(r.last.serverMount, j.of.server) + goneFor);
    r.drives = l.drives;
    missDrives(&l, &r.last);
    r.server = l.list;
    // Its clock was read somewhere between the two moments; only what's outside of them is a difference.
    r.rules.clock = l.clock <= 0 ? 0 : l.clock < before ? l.clock - before : l.clock > after ? l.clock - after : 0;

    if (const auto empty = suddenlyEmpty(r.pc, r.server, r.last, r.rules)) {
        const bool pc = *empty == Side::Pc;
        return no(QStringLiteral("%1 is empty now, but it had %2 after the last sync. Nothing was changed. Check that its drive is %3.")
                      .arg(pc ? native(pcFolder) : QStringLiteral("%1 on %2").arg(serverFolder, j.of.server), filesWord(r.last.files.size()), pc ? QStringLiteral("connected") : QStringLiteral("mounted")) +
                  QStringLiteral(" If the files were deleted on purpose, remove this pair and add it again."));
    }

    // The same size at another time: only the contents tell. The server works out its own checksums.
    const QStringList check = toCheck(r.pc, r.server, r.last, r.rules);
    QSet<QString> same;
    if (!check.isEmpty()) {
        p.phase = Progress::Checking;
        p.allFiles = int(check.size());
        for (const QString& path : check) p.allBytes += r.pc.files.value(path).size + PerFile;
        qsizetype from = 0;
        while (from < check.size()) {
            QStringList some;
            qint64 bytes = 0;
            QString command = QStringLiteral("cd -- %1 || exit 1; if command -v sha256sum >/dev/null 2>&1; then k=sha256sum; else k=md5sum; fi; printf '%s\\n' $k; ").replace(QLatin1String("%1"), shellQuote(serverFolder)) +
                              QStringLiteral("h() { printf '%s\\n' \"$($k < \"$1\" 2>/dev/null | cut -d' ' -f1)\"; }; ");
            for (; from < check.size() && some.size() < 200 && (some.isEmpty() || bytes < 512LL * 1024 * 1024); ++from) {
                some << check.at(from);
                bytes += r.pc.files.value(check.at(from)).size;
                command += QStringLiteral("h ") + shellQuote(QStringLiteral("./") + check.at(from)) + QStringLiteral("; ");
            }
            p.path = some.first();
            c.say(p, true);
            QByteArray sums;
            if (!look(s, remote::stoppable(command), &sums, &why, c)) {
                if (s.lost() || c.stop) {
                    if (!r.last.alike.isEmpty()) saveState(j, r.last);              // what's known by now stays known
                    return no(QStringLiteral("The connection to %1 was lost.").arg(j.of.server));
                }
                sums.clear();                                                       // then they count as different
            }
            const QList<QByteArray> lines = sums.split('\n');
            const bool sha = lines.value(0).trimmed() == "sha256sum";
            for (int i = 0; i < some.size(); ++i) {
                const QString& path = some.at(i);
                const QByteArray theirs = lines.value(i + 1).trimmed();
                p.path = path;
                const QByteArray ours = theirs.isEmpty() ? QByteArray() : hashOf(pcFolder + QLatin1Char('/') + path, sha, c, [&](qint64 n) { p.bytes += n; c.say(p); });
                if (c.stop) break;
                ++p.files;
                p.bytes += PerFile;
                ++r.looked;
                if (theirs.isEmpty() || ours != theirs) continue;
                same.insert(path);
                r.last.alike.insert(path, {r.pc.files.value(path), r.server.files.value(path)});
            }
            if (c.stop) {
                if (!r.last.alike.isEmpty()) saveState(j, r.last);
                return no({});
            }
        }
        saveState(j, r.last);                                                       // so the next look doesn't read them all again
    }
    r.last.serverMount = l.mount;
    r.last.pcMount = pcMount;
    r.plan = plan(r.pc, r.server, r.last, r.rules, same);
    r.ok = true;
    return r;
}

// ---- Doing ----

namespace {

class Runner {
public:
    Runner(SshSession& s, const Job& j, const Compared& what, Control& c, const std::function<bool(SshSession&)>& again)
        : m_s(s), m_j(j), m_what(what), m_c(c), m_again(again), m_pc(QDir::cleanPath(j.of.pc)), m_server(QDir::cleanPath(j.of.serverFolder))
    {
        for (const Listing* l : {&what.pc, &what.server}) {
            QSet<QString>& to = l == &what.pc ? m_pcFolders : m_serverFolders;
            to = l->folders;
            for (auto it = l->files.constBegin(); it != l->files.constEnd(); ++it)
                for (QString p = parentOf(it.key()); !p.isEmpty() && !to.contains(p); p = parentOf(p)) to.insert(p);
        }
    }
    Report go(const QList<Choice>& choices);

private:
    enum Did { Yes, No, Halt };                 // No: this file stays as it is; Halt: nothing goes on
    QString onPc(const QString& path) const { return m_pc.endsWith(QLatin1Char('/')) ? m_pc + path : m_pc + QLatin1Char('/') + path; }
    QString onServer(const QString& path) const { return path.isEmpty() ? m_server : joinRemote(m_server, path); }
    QString onTheServer(const QString& path) const { return QStringLiteral("%1 on %2").arg(onServer(path), m_j.of.server); }

    bool room(const Totals& t);
    bool there(QString* why);                   // both folders, on the drives they were on
    bool serverFolder(const QString& path);
    bool pcFolder(const QString& path);
    std::optional<File> serverNow(const QString& path, int* mode = nullptr);

    Did step(const Row& row, const Step& s);
    Did up(const QString& path, const File& from, std::optional<File> over);
    Did down(const QString& path, const File& from, std::optional<File> over);
    Did trashOnPc(const QString& path, const File& expected);
    Did swap();                                 // what waits on the server: the older ones to the Trash, the new ones in their place
    Did broke(const QString& why, bool changesServer);   // a server call failed. Yes: connected again, so once more
    Did notNow(const QString& text) { m_how = Report::Later; m_text = text; return No; }
    Did failed(const QString& text) { m_how = Report::Failed; m_text = text; return No; }
    Did halt(const QString& text) { m_r.halted = text; return Halt; }

    void say(bool now = false) { m_c.say(m_p, now); }
    void copied(const QString& path, const QString& text, Report::How how = Report::Done);
    void tidy();

    SshSession& m_s;
    const Job& m_j;
    const Compared& m_what;
    Control& m_c;
    std::function<bool(SshSession&)> m_again;
    const QString m_pc, m_server;
    QSet<QString> m_pcFolders, m_serverFolders;
    Report m_r;
    Progress m_p;
    QMap<QString, std::optional<Known>> m_done;
    QStringList m_aside;                        // older versions kept beside
    qint64 m_binned = 0;
    Report::How m_how = Report::Done;           // of the file it's at
    QString m_text;
    Do m_action = Do::Skip;
    QElapsedTimer m_looked;

    struct Waiting {
        QString path, half;                     // half: the finished copy beside it; empty: it only goes to the Trash
        File from, over;
        Do action = Do::Skip;
    };
    QList<Waiting> m_wait;
    QElapsedTimer m_since;
    QSet<QString> m_emptied[2];                 // folders something was taken out of, by side
};

std::optional<File> Runner::serverNow(const QString& path, int* mode)
{
    RemoteEntry e;
    if (!m_s.stat(onServer(path), &e, nullptr) || e.isDir) return {};
    if (mode) *mode = int(e.permissions & 07777);
    return File{e.size, e.modified.toSecsSinceEpoch()};
}

bool Runner::there(QString* why)
{
    m_looked.start();
    if (!QFileInfo(m_pc).isDir() || mountOf(m_pc) != m_what.last.pcMount) {
        *why = QStringLiteral("The folder %1 isn't there any more. Check that its drive is connected.").arg(native(m_pc));
        return false;
    }
    QByteArray out;
    int code = 0;
    if (!m_s.look(QStringLiteral("[ -d %1 ] && cd -- %1 && { printf 'M%s\\0' \"$(stat -c %m . 2>/dev/null)\"; %2}").replace(QLatin1String("%2"), drivesCommand()).replace(QLatin1String("%1"), shellQuote(m_server)), &out, nullptr, &code, nullptr) && m_s.lost())
        return true;                            // the next call finds out, and connects again
    const QList<QByteArray> said = out.split('\0');
    if (!out.startsWith('M') || QString::fromUtf8(said.first().mid(1)).trimmed() != m_what.last.serverMount) {
        *why = QStringLiteral("The folder %1 on %2 isn't there any more. Check that its drive is mounted.").arg(m_server, m_j.of.server);
        return false;
    }
    for (const QString& d : m_what.drives) {
        if (said.contains('D' + d.toUtf8())) continue;
        *why = QStringLiteral("The drive at %1 on %2 isn't there any more. Check that it is mounted.").arg(joinRemote(m_server, d), m_j.of.server);
        return false;
    }
    return true;
}

bool Runner::room(const Totals& t)
{
    qint64 halves[2] = {0, 0};                  // what's there of cut-off copies is carried on with
    for (const File& f : m_what.server.halves) halves[0] += f.size;
    for (const File& f : m_what.pc.halves) halves[1] += f.size;
    const auto enough = [&](qint64 needed, qint64 free, const QString& where) {
        if (needed <= 0 || free < 0 || needed <= free) return true;
        m_r.halted = QStringLiteral("There isn't enough room %1: the files need %2, and %3 is free. Nothing was changed.").arg(where, fmt::size(needed), fmt::size(free));
        return false;
    };
    if (t.toServer > 0) {
        QByteArray out;
        m_s.look(remote::freeRoomCommand(m_server), &out, nullptr, nullptr, nullptr);
        if (!enough(t.bytesToServer - halves[0], remote::parseRoom(QString::fromUtf8(out)).free, QStringLiteral("on ") + m_j.of.server)) return false;
    }
    return t.toPc == 0 || enough(t.bytesToPc - halves[1], QStorageInfo(m_pc).bytesAvailable(), QStringLiteral("on this PC"));
}

// The folder a file goes into. One that was there and isn't now is a drive that went away: nothing is made in its place.
bool Runner::serverFolder(const QString& path)
{
    if (path.isEmpty() || m_serverFolders.contains(path)) return true;
    if (!serverFolder(parentOf(path))) return false;
    QString why;
    if (!m_s.makeFolder(onServer(path), &why)) {
        m_text = why;
        return false;
    }
    m_serverFolders.insert(path);
    return true;
}

bool Runner::pcFolder(const QString& path)
{
    if (path.isEmpty() || m_pcFolders.contains(path)) return true;
    if (!pcFolder(parentOf(path))) return false;
    if (!QDir().mkdir(onPc(path)) && !QFileInfo(onPc(path)).isDir()) return false;
    m_pcFolders.insert(path);
    return true;
}

Runner::Did Runner::broke(const QString& why, bool changesServer)
{
    if (m_c.stop) {
        m_r.stopped = true;
        return Halt;
    }
    if (changesServer && SshSession::isReadOnly(m_j.of.server)) return halt(QStringLiteral("Read Only was switched on for %1, so nothing more is copied there.").arg(m_j.of.server));
    if (m_s.lost() || !m_s.isConnected()) {
        // Once more, a few times: what's half there is carried on with.
        m_p.away = true;
        for (const int wait : {1, 3, 5, 10, 20, 30}) {
            say(true);
            for (int i = 0; i < wait * 10 && !m_c.stop; ++i) QThread::msleep(100);
            if (m_c.stop) {
                m_r.stopped = true;
                return Halt;
            }
            if (!m_again || !m_again(m_s)) continue;
            m_p.away = false;
            QString gone;
            if (!there(&gone)) return halt(gone);
            return Yes;
        }
        m_p.away = false;
        return halt(QStringLiteral("The connection to %1 was lost. The next sync carries on where this one ended.").arg(m_j.of.server));
    }
    if (why.contains(QLatin1String("drive is full"))) return halt(QStringLiteral("The drive on %1 is full.").arg(m_j.of.server));
    if (why.endsWith(QLatin1String("Permission denied.")) || why.contains(QLatin1String("Permission denied")))
        return failed(QStringLiteral("The user on %1 has no right to write there.").arg(m_j.of.server));
    return failed(remote::plainWhy(why));
}

void Runner::copied(const QString& path, const QString& text, Report::How how)
{
    m_r.files.append({path, m_action, how, text});
}

Runner::Did Runner::up(const QString& path, const File& from, std::optional<File> over)
{
    const QString local = onPc(path);
    const QString busy = QStringLiteral("Another program is using it, so it waits for the next sync.");
    const QString changed = QStringLiteral("It changed since the comparison, so it waits for the next sync.");
    QString why;
    for (;;) {
        if (const auto now = fileNow(local); !now || !(*now == from)) return notNow(now ? changed : QStringLiteral("It isn't on the PC any more."));
        const QDateTime exact = QFileInfo(local).lastModified();
        bool inUse = false;
        if (!canRead(local, &why, &inUse)) return inUse ? notNow(busy) : failed(why);
        if (!serverFolder(parentOf(path))) {
            const Did d = broke(m_text, true);
            if (d == Yes) continue;
            return d;
        }
        const qint64 before = m_p.bytes;
        const QString half = SshSession::uploadPart(local, onServer(inside(parentOf(path), halfName(path))));
        const bool ok = m_s.upload(local, half, [&](qint64 done, qint64) {
            m_p.bytes = before + done;
            say();
            return m_c.go();
        }, &why);
        if (!ok) {
            m_p.bytes = before;
            const bool full = why.contains(QLatin1String("drive is full"));
            if (full) m_s.removeFile(half, nullptr);                                // the app's own copy, not whole: it would fill the drive
            if (const auto now = fileNow(local); !m_s.lost() && !m_c.stop && (!now || !(*now == from))) return notNow(changed);
            const Did d = broke(why, true);
            if (d == Yes) continue;
            return d;
        }
        // Whole, and of the same file as at the beginning?
        RemoteEntry there;
        if (const auto now = fileNow(local); !now || !(*now == from) || QFileInfo(local).lastModified() != exact) {
            m_s.removeFile(half, nullptr);
            return notNow(QStringLiteral("It changed while it was copied, so it waits for the next sync."));
        }
        int mode = -1;
        const auto target = serverNow(path, &mode);
        const bool stated = m_s.stat(half, &there, &why);
        if (!stated && (m_s.lost() || m_c.stop)) {
            const Did d = broke(why, true);
            if (d == Yes) continue;
            return d;
        }
        if (!stated || there.size != from.size) {
            m_s.removeFile(half, nullptr);
            return failed(QStringLiteral("The copy didn't have the same size, so it was thrown away."));
        }
        if (target != over) {
            m_s.removeFile(half, nullptr);
            return notNow(QStringLiteral("It changed on %1 since the comparison, so it waits for the next sync.").arg(m_j.of.server));
        }
        m_s.setTime(half, from.time, target ? mode : -1, nullptr);                  // (where that isn't allowed, it has the time of now)
        m_wait.append({path, half, from, over.value_or(File{}), m_action});
        if (!m_since.isValid()) m_since.start();
        if (over) return Yes;
        // Nothing to replace: it only gets its name.
        const Waiting w = m_wait.takeLast();
        if (!m_s.rename(w.half, onServer(path), &why)) {
            const Did d = broke(why, true);
            if (d == Yes) continue;
            return d;
        }
        const auto now = serverNow(path);
        m_done.insert(path, Known{from, now.value_or(from)});
        m_text = QStringLiteral("Copied to %1.").arg(m_j.of.server);
        return Yes;
    }
}

Runner::Did Runner::swap()
{
    if (m_wait.isEmpty()) return Yes;
    m_since.invalidate();
    QList<Waiting> todo = std::exchange(m_wait, {});
    const QString trash = serversTrash(m_j.of.server);
    const auto report = [&](const Waiting& w, Report::How how, const QString& text) { m_r.files.append({w.path, w.action, how, text}); };
    for (int round = 0; !todo.isEmpty(); ++round) {
        // Still what was seen at the comparison?
        QList<Waiting> sure;
        for (const Waiting& w : std::as_const(todo)) {
            const auto now = m_s.lost() ? std::nullopt : serverNow(w.path);
            if (m_s.lost() || (now && *now == w.over)) sure << w;
            else if (!now && !w.half.isEmpty() && round > 0) sure << w;             // the line broke after the older one went
            else if (now && !w.half.isEmpty() && round > 0 && *now == w.from && !m_s.stat(w.half, nullptr, nullptr) && !m_s.lost()) {
                m_done.insert(w.path, Known{w.from, *now});                         // ... or after the new one had its name
                report(w, Report::Done, QStringLiteral("Copied to %1. The older one is in %2.").arg(m_j.of.server, trash));
            }
            else if (!now && w.half.isEmpty() && round > 0) {
                m_done.insert(w.path, std::nullopt);
                report(w, Report::Done, QStringLiteral("Moved to %1.").arg(trash));
            } else {
                if (!w.half.isEmpty()) m_s.removeFile(w.half, nullptr);
                report(w, Report::Later, QStringLiteral("It changed on %1 since the comparison, so it waits for the next sync.").arg(m_j.of.server));
            }
        }
        todo = sure;
        QString why;
        QStringList paths;
        for (const Waiting& w : std::as_const(sure)) paths << onServer(w.path);
        QByteArray out, err;
        int code = 0;
        const bool ran = !m_s.lost() && (paths.isEmpty() || m_s.exec(remote::trashCommand(paths), &out, &err, &code, &why));
        if (!ran) {
            const Did d = broke(why, true);
            if (d == Yes) continue;                                                 // connected again: the same once more
            for (const Waiting& w : std::as_const(todo)) if (d == No) report(w, m_how, m_text);
            if (d == No) return Yes;
            m_r.left += int(todo.size());
            return d;
        }
        const remote::Trashed t = remote::parseTrashed(QString::fromUtf8(out));
        QSet<QString> gone, none(t.stayed.begin(), t.stayed.end());
        for (const auto& i : t.moved) gone.insert(i.originalPath);
        QList<Waiting> again;
        bool lost = false;
        for (const Waiting& w : std::as_const(sure)) {
            const QString full = onServer(w.path);
            QString beside;
            if (lost) { again << w; continue; }
            const bool wasGone = !serverNow(w.path) && !m_s.lost();                 // (its name can have letters the command's words don't show)
            if (!gone.contains(full) && !wasGone) {
                if (!none.contains(full)) {                                         // this one may not be moved
                    if (!w.half.isEmpty()) m_s.removeFile(w.half, nullptr);
                    if (m_s.lost()) { lost = true; again << w; continue; }
                    const QString say = QString::fromUtf8(err).trimmed().section(QLatin1Char('\n'), 0, 0);
                    report(w, Report::Failed, say.contains(QLatin1String("Permission denied")) || say.contains(QLatin1String("nothing can be taken out"))
                                                  ? QStringLiteral("The user on %1 has no right to change it.").arg(m_j.of.server) : remote::plainWhy(say));
                    continue;
                }
                // No Trash on that drive: the older one stays, under its name with its date.
                bool named = false;
                for (int n = 1; n < 100 && !named && !m_s.lost(); ++n) {
                    beside = datedPath(w.path, QDateTime::fromSecsSinceEpoch(w.over.time), n);
                    if (serverNow(beside)) continue;
                    named = m_s.rename(full, onServer(beside), &why);
                    if (!named) break;
                }
                if (!named) {
                    if (m_s.lost()) { lost = true; again << w; continue; }
                    if (!w.half.isEmpty()) m_s.removeFile(w.half, nullptr);
                    report(w, Report::Failed, remote::plainWhy(why));
                    continue;
                }
                m_aside << beside;
            }
            const QString where = beside.isEmpty() ? QStringLiteral("is in %1").arg(trash)
                                                   : QStringLiteral("stays beside it as %1, because that drive has no Trash").arg(beside.section(QLatin1Char('/'), -1));
            if (w.half.isEmpty()) {
                m_done.insert(w.path, std::nullopt);
                m_emptied[1].insert(parentOf(w.path));
                report(w, beside.isEmpty() ? Report::Done : Report::Beside, beside.isEmpty() ? QStringLiteral("Moved to %1.").arg(trash)
                           : QStringLiteral("That drive has no Trash, so it stays there as %1.").arg(beside.section(QLatin1Char('/'), -1)));
                continue;
            }
            if (!m_s.rename(w.half, full, &why)) {
                if (m_s.lost()) { lost = true; again << w; continue; }
                report(w, Report::Failed, QStringLiteral("The new one couldn't get its name: %1 The older one %2.").arg(remote::plainWhy(why), where));
                continue;
            }
            const auto now = serverNow(w.path);
            m_done.insert(w.path, Known{w.from, now.value_or(w.from)});
            report(w, beside.isEmpty() ? Report::Done : Report::Beside, QStringLiteral("Copied to %1. The older one %2.").arg(m_j.of.server, where));
        }
        todo = again;
        if (!todo.isEmpty()) {
            const Did d = broke({}, true);
            if (d == Yes) continue;
            m_r.left += int(todo.size());
            return d == No ? Yes : d;
        }
    }
    return Yes;
}

Runner::Did Runner::trashOnPc(const QString& path, const File& expected)
{
    const QString local = onPc(path);
    const auto now = fileNow(local);
    if (!now) return notNow(QStringLiteral("It isn't on the PC any more."));
    if (!(*now == expected)) return notNow(QStringLiteral("It changed since the comparison, so it waits for the next sync."));
    const Away a = putAway(local, m_binned);
    if (a.where == Away::Stayed) return a.busy ? notNow(QStringLiteral("Another program is using it, so it waits for the next sync.")) : failed(a.why);
    if (a.where == Away::Trash) {
        m_binned += expected.size;
        m_text.clear();
    } else {
        m_text = a.name;
        m_aside << inside(parentOf(path), a.name);
    }
    return Yes;
}

Runner::Did Runner::down(const QString& path, const File& from, std::optional<File> over)
{
    const QString local = onPc(path), folder = parentOf(path).isEmpty() ? m_pc : onPc(parentOf(path)), half = onPc(inside(parentOf(path), halfName(path)));
    QString why;
    for (;;) {
        const auto theirs = serverNow(path);
        if (m_s.lost() || !m_s.isConnected()) {
            const Did d = broke({}, false);
            if (d == Yes) continue;
            return d;
        }
        if (!theirs || !(*theirs == from))
            return notNow(theirs ? QStringLiteral("It changed since the comparison, so it waits for the next sync.") : QStringLiteral("It isn't on %1 any more.").arg(m_j.of.server));
        if (!pcFolder(parentOf(path))) return failed(QStringLiteral("The folder %1 couldn't be made.").arg(native(folder)));
        if (!QFileInfo(folder).isDir()) return halt(QStringLiteral("The folder %1 isn't there any more. Check that its drive is connected.").arg(native(folder)));
        const qint64 before = m_p.bytes;
        QFile::remove(half);                    // (this app's own copy, from a run that was cut off just before the end)
        const bool ok = m_s.download(onServer(path), half, [&](qint64 done, qint64) {
            m_p.bytes = before + done;
            say();
            return m_c.go();
        }, &why);
        if (!ok) {
            m_p.bytes = before;
            if (!m_s.lost() && !m_c.stop) {
                const QStorageInfo drive(m_pc);
                if (drive.isValid() && drive.bytesAvailable() < 1024 * 1024) {
                    // The app's own copy, not whole: it would keep the drive full.
                    for (const QString& f : QDir(folder).entryList({halfName(path) + QStringLiteral("*")}, QDir::Files | QDir::Hidden)) QFile::remove(QDir(folder).filePath(f));
                    return halt(QStringLiteral("The drive with %1 is full.").arg(native(m_pc)));
                }
                if (why.contains(QLatin1String("Permission denied")) && !fileNow(half)) {
                    QFile probe(half);
                    if (!probe.open(QIODevice::WriteOnly)) return failed(QStringLiteral("Nothing can be written to %1: %2").arg(native(folder), probe.errorString()));
                    probe.remove();
                    return failed(QStringLiteral("The user on %1 may not read it.").arg(m_j.of.server));
                }
            }
            const Did d = broke(why, false);
            if (d == Yes) continue;
            return d;
        }
        const auto then = serverNow(path);
        if (m_s.lost()) {
            const Did d = broke({}, false);
            if (d == Yes) continue;
            return d;
        }
        if (!then || !(*then == from)) {
            QFile::remove(half);
            return notNow(QStringLiteral("It changed while it was copied, so it waits for the next sync."));
        }
        if (const auto got = fileNow(half); !got || got->size != from.size) {
            QFile::remove(half);
            return failed(QStringLiteral("The copy didn't have the same size, so it was thrown away."));
        }
        setFileTime(half, from.time);
        const auto now = fileNow(local);
        if (now != over || (!now && QFileInfo::exists(local))) {
            QFile::remove(half);
            return notNow(QStringLiteral("It changed on the PC since the comparison, so it waits for the next sync."));
        }
        QString beside;
        if (over) {
            const Did d = trashOnPc(path, *over);
            if (d != Yes) {
                QFile::remove(half);
                return d;
            }
            beside = m_text;
        }
        bool named = false;
        for (int i = 0; i < 20 && !(named = giveName(half, local, &why)); ++i) QThread::msleep(100);   // (a virus scanner has a new file open for a moment)
        const QString where = beside.isEmpty() ? QStringLiteral("is in %1").arg(pcTrash()) : QStringLiteral("stays beside it as %1, because %2 can't take it").arg(beside, pcTrash());
        if (!named) return failed(QStringLiteral("The new one couldn't get its name: %1").arg(why) + (over ? QStringLiteral(" The older one %1.").arg(where) : QString()));
        m_done.insert(path, Known{fileNow(local).value_or(from), from});
        if (!beside.isEmpty()) m_how = Report::Beside;
        m_text = over ? QStringLiteral("Copied to the PC. The older one %1.").arg(where) : QStringLiteral("Copied to the PC.");
        return Yes;
    }
}

Runner::Did Runner::step(const Row& row, const Step& s)
{
    QString why;
    switch (s.kind) {
    case Step::Copy: {
        const auto& from = row.on(other(s.side));                       // (the dated one, too: there it has its new name by now)
        const std::optional<File> over = s.trashFirst ? row.on(s.side) : std::nullopt;
        if (!from) return failed(QStringLiteral("There is nothing to copy."));
        return s.side == Side::Server ? up(s.path, *from, over) : down(s.path, *from, over);
    }
    case Step::Rename: {
        const auto& f = row.on(s.side);
        if (s.side == Side::Pc) {
            bool busy = false;
            if (const auto now = fileNow(onPc(s.path)); !now || now != f) return notNow(QStringLiteral("It changed since the comparison, so it waits for the next sync."));
            if (giveName(onPc(s.path), onPc(s.to), &why, &busy)) return Yes;
            return busy ? notNow(QStringLiteral("Another program is using it, so it waits for the next sync.")) : failed(why);
        }
        for (;;) {
            const auto now = serverNow(s.path);
            if (!m_s.lost() && now != f) {
                if (!now && serverNow(s.to) == f) return Yes;                               // the line broke after it had its name
                return notNow(QStringLiteral("It changed since the comparison, so it waits for the next sync."));
            }
            if (!m_s.lost() && m_s.rename(onServer(s.path), onServer(s.to), &why)) return Yes;
            if (const Did d = broke(why, true); d != Yes) return d;
        }
    }
    case Step::Trash:
        if (s.side == Side::Pc) {
            // Still missing on the server? Its folder has to be there for that to mean anything.
            for (;;) {
                const bool gone = !serverNow(s.path);
                if (!m_s.lost()) {
                    if (!gone) return notNow(QStringLiteral("It's on %1 again, so it stays.").arg(m_j.of.server));
                    if (!there(&why) && !m_s.lost()) return halt(why);
                }
                if (!m_s.lost()) break;
                if (const Did d = broke({}, false); d != Yes) return d;
            }
            const Did d = trashOnPc(s.path, *row.pc);
            if (d != Yes) return d;
            m_emptied[0].insert(parentOf(s.path));
            m_done.insert(s.path, std::nullopt);
            if (!m_text.isEmpty()) m_how = Report::Beside;
            m_text = m_text.isEmpty() ? QStringLiteral("Moved to %1.").arg(pcTrash()) : QStringLiteral("%1 can't take it, so it stays there as %2.").arg(pcTrash().replace(0, 1, QStringLiteral("T")), m_text);
            return Yes;
        }
        if (fileNow(onPc(s.path))) return notNow(QStringLiteral("It's on the PC again, so it stays."));
        if (!QFileInfo(m_pc).isDir()) return halt(QStringLiteral("The folder %1 isn't there any more. Check that its drive is connected.").arg(native(m_pc)));
        m_wait.append({s.path, {}, {}, *row.server, m_action});
        if (!m_since.isValid()) m_since.start();
        return Yes;
    }
    return No;
}

// Folders that the Trash left empty, and that the other side doesn't have: only empty ones can be taken away like this.
void Runner::tidy()
{
    for (const int side : {0, 1}) {
        const QSet<QString>& others = side == 0 ? m_serverFolders : m_pcFolders;
        QSet<QString> all;
        for (QString f : std::as_const(m_emptied[side]))
            for (; !f.isEmpty() && !others.contains(f); f = parentOf(f)) all.insert(f);
        QStringList list(all.begin(), all.end());
        std::sort(list.begin(), list.end(), [](const QString& a, const QString& b) { return a.count(QLatin1Char('/')) > b.count(QLatin1Char('/')); });
        if (side == 0) {
            for (const QString& f : std::as_const(list)) QDir().rmdir(onPc(f));
        } else if (!list.isEmpty()) {
            QString command;
            for (const QString& f : std::as_const(list)) command += QStringLiteral("rmdir -- %1 2>/dev/null; ").arg(shellQuote(onServer(f)));
            m_s.exec(command + QStringLiteral("true"), nullptr, nullptr, nullptr, nullptr);
        }
    }
    // Copies of the app's own that were cut off days ago and that no sync came back to.
    const qint64 old = QDateTime::currentSecsSinceEpoch() - 3 * 24 * 3600;
    for (auto it = m_what.pc.halves.constBegin(); it != m_what.pc.halves.constEnd(); ++it)
        if (it->time < old) QFile::remove(onPc(it.key()));
    if (m_j.rules.direction != Direction::ToPc && !SshSession::isReadOnly(m_j.of.server))
        for (auto it = m_what.server.halves.constBegin(); it != m_what.server.halves.constEnd(); ++it)
            if (it->time < old + m_what.rules.clock) m_s.removeFile(onServer(it.key()), nullptr);
}

Report Runner::go(const QList<Choice>& choices)
{
    m_r.began = QDateTime::currentDateTime();
    Totals t;
    QList<Choice> todo;
    for (const Choice& c : choices)
        if (!steps(c.row, c.action, m_what.rules).isEmpty()) {
            todo << c;
            t.add(c.row, c.action, m_what.rules);
        }
    m_p.phase = Progress::Copying;
    m_p.allFiles = int(todo.size());
    m_p.allBytes = t.bytesToServer + t.bytesToPc + qint64(todo.size()) * PerFile;
    say(true);
    QString why;
    bool halted = !there(&why);
    if (halted) m_r.halted = why;
    else if (!room(t)) halted = true;
    const bool changesServer = std::any_of(todo.begin(), todo.end(), [&](const Choice& c) {
        const auto l = steps(c.row, c.action, m_what.rules);
        return std::any_of(l.begin(), l.end(), [](const Step& s) { return s.side == Side::Server; });
    });
    if (!halted && changesServer && SshSession::isReadOnly(m_j.of.server)) {
        m_r.halted = QStringLiteral("%1 is Read Only, so nothing is copied there.").arg(m_j.of.server);
        halted = true;
    }
    int at = 0;
    for (; at < todo.size() && !halted; ++at) {
        if (!m_c.go()) {
            m_r.stopped = true;
            break;
        }
        if (m_looked.elapsed() > 20000 && !there(&why)) {
            m_r.halted = why;
            break;
        }
        const Choice& c = todo.at(at);
        const QList<Step> list = steps(c.row, c.action, m_what.rules);
        m_action = c.action;
        m_how = Report::Done;
        m_text.clear();
        m_p.files = at;
        m_p.path = c.row.path;
        m_p.toServer = c.action == Do::ToServer || c.action == Do::TrashServer;
        say();
        const qint64 before = m_p.bytes;
        const qsizetype waiting = m_wait.size();
        Did d = Yes;
        for (const Step& s : list) {
            m_p.toServer = s.side == Side::Server;
            d = step(c.row, s);
            if (d != Yes) break;
        }
        Totals one;
        one.add(c.row, c.action, m_what.rules);
        if (d == Halt) break;
        if (d == No) copied(c.row.path, m_text, m_how);
        else if (m_wait.size() == waiting) {                                                // (what waits is reported when it's done)
            if (c.action == Do::KeepBoth) m_text = QStringLiteral("Both are kept. The older one is now %1.").arg(c.row.dated.section(QLatin1Char('/'), -1));
            copied(c.row.path, m_text, m_how);
        }
        m_p.bytes = before + one.bytesToServer + one.bytesToPc + PerFile;
        m_r.bytes += d == Yes ? one.bytesToServer + one.bytesToPc : 0;
        if (!m_wait.isEmpty() && (m_wait.size() >= SwapAtOnce || (m_since.isValid() && m_since.elapsed() > 3000)) && swap() == Halt) {
            ++at;
            break;
        }
    }
    // What was copied whole still takes its place, also after a Stop.
    if (!m_wait.isEmpty()) {
        const bool stopped = m_c.stop;
        if (stopped) m_c.stop = false;
        if (!m_s.lost()) swap();
        else m_r.left += int(m_wait.size());
        if (stopped) m_c.stop = true;
    }
    m_r.left += int(todo.size()) - at;
    m_p.files = at;
    say(true);
    if (!halted && !m_r.stopped && m_r.halted.isEmpty()) tidy();
    m_r.ended = QDateTime::currentDateTime();

    m_r.state = after(m_what.plan, m_done, m_r.ended);
    m_r.state.serverMount = m_what.last.serverMount;
    m_r.state.pcMount = m_what.last.pcMount;
    m_r.state.serverDrives = m_what.last.serverDrives;
    m_r.state.aside = m_aside;
    for (const QString& p : m_what.last.aside)
        if (m_what.pc.files.contains(p) || m_what.server.files.contains(p)) m_r.state.aside << p;
    // What wasn't changed at all stays as it was remembered, a first sync without a single file included.
    if (halted) m_r.state = m_what.last;
    else saveState(m_j, m_r.state);
    return m_r;
}

}  // namespace

Report run(SshSession& s, const Job& j, const Compared& what, const QList<Choice>& choices, Control& c, const std::function<bool(SshSession&)>& again)
{
    return Runner(s, j, what, c, again).go(choices);
}

}  // namespace syncrun
