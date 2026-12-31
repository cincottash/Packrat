#include "WaySender.h"

#include "SentFiles.h"
#include "ServerDialog.h"
#include "SshConnection.h"
#include "core/Folders.h"
#include "core/Format.h"
#include "core/RemoteOps.h"
#include "core/Rsync.h"
#include "core/Ssh.h"
#include "core/Staging.h"

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QPointer>
#include <QProcess>
#include <QThread>

#include <algorithm>
#include <utility>

using core::way::Trouble;

namespace {
constexpr int kKeepOpen = 60 * 1000;

QString fileName(const QString& rel) { return rel.section(QLatin1Char('/'), -1); }

// A connection that failed: is it a matter for a person (a password, a key), or is the server only away?
bool wantsPerson(const core::SshProfile& p, const QString& error)
{
    if (error == notTrusted() || wantsSecret(p, error)) return true;
    for (const char* w : {"refused the user name", "didn't accept", "No SSH key", "no key the server accepts", "key has changed", "isn't your server's"})
        if (error.contains(QLatin1String(w))) return true;
    return false;
}
}  // namespace

WaySender::WaySender(QObject* parent) : QObject(parent), m_conn(new SshConnection(this))
{
    m_idle.setSingleShot(true);
    m_idle.setInterval(kKeepOpen);
    connect(&m_idle, &QTimer::timeout, this, [this] {
        if (!m_busy) m_conn->close();
    });
}

WaySender::~WaySender()
{
    if (m_stop) *m_stop = true;
    if (m_proc) {
        m_proc->disconnect(this);
        m_proc->kill();
        m_proc->waitForFinished(2000);
    }
}

QString WaySender::name() const { return m_goal.name; }

void WaySender::start(const TransferPage::Goal& goal, const Work& work)
{
    if (m_busy) return;
    m_busy = true;
    m_again = false;
    const bool other = m_goal.server.name != goal.server.name || m_goal.server.host != goal.server.host || m_goal.server.user != goal.server.user ||
                       m_goal.server.port != goal.server.port;
    m_goal = goal;
    m_work = work;
    m_files.clear();
    m_total = 0;
    m_stop = std::make_shared<std::atomic_bool>(false);
    m_idle.stop();
    if (other) m_conn->close();
    if (goal.folder || m_conn->isOpen()) look(false);
    else connectFirst();
}

void WaySender::stop()
{
    if (!m_busy || !m_stop || *m_stop) return;
    *m_stop = true;
    if (m_proc) m_proc->kill();
}

void WaySender::trouble(Trouble t, const QString& why)
{
    End e;
    e.trouble = t;
    e.why = why;
    if (*m_stop) {
        e.trouble = Trouble::None;
        e.stopped = true;
        e.why.clear();
    }
    end(e);
}

void WaySender::end(const End& e)
{
    if (!m_busy) return;
    m_busy = false;
    if (e.trouble == Trouble::Away || e.trouble == Trouble::Cut || e.trouble == Trouble::SignIn) m_conn->close();
    else m_idle.start();
    emit ended(m_work.key, e);
}

void WaySender::connectFirst(bool after)
{
    QPointer<WaySender> self(this);
    auto stop = m_stop;
    connectQuietly(m_conn, m_goal.server, [self, stop, after](bool ok, const QString& error) {
        if (!self || self->m_stop != stop) return;
        if (*stop) return self->trouble(Trouble::None, {});
        if (ok) return self->look(after);
        const core::SshProfile& p = self->m_goal.server;
        if (error == notTrusted()) return self->trouble(Trouble::SignIn, QStringLiteral("%1 was never connected to: sign in once.").arg(p.name));
        if (wantsSecret(p, error)) return self->trouble(Trouble::SignIn, QStringLiteral("%1 asks for its password: sign in once.").arg(p.name));
        if (wantsPerson(p, error)) return self->trouble(Trouble::SignIn, error);
        self->trouble(Trouble::Away, QStringLiteral("%1 didn't answer.").arg(p.name));
    });
}

// ---------------------------------------------------------------------------------------------------------------
// What is there

WaySender::Seen WaySender::lookHere(const QString& root, const Work& w)
{
    Seen s;
    s.root = QFileInfo(root).isDir();
    s.free = core::freeSpace(root);
    for (const QString& rel : w.files) {
        One o;
        o.rel = rel;
        const QFileInfo here(QDir(w.ready).filePath(rel)), there(QDir(root).filePath(rel));
        if (here.isFile()) {
            o.here = here.size();
            o.modified = here.lastModified().toMSecsSinceEpoch();
        }
        o.folder = there.isDir();
        if (there.isFile()) o.there = there.size();
        o.same = o.here >= 0 && o.there >= 0 && core::sameFile(here.filePath(), there.filePath());
        s.files << o;
    }
    return s;
}

void WaySender::look(bool after)
{
    QPointer<WaySender> self(this);
    auto stop = m_stop;
    const auto then = [self, stop, after](const Seen& s) {
        if (!self || self->m_stop != stop) return;
        if (after) self->checked(s);
        else self->looked(s);
    };
    if (m_goal.folder) {                             // (a folder of the network can take seconds)
        QThread* t = QThread::create([then, root = m_goal.root, work = m_work] {
            const Seen s = lookHere(root, work);
            QMetaObject::invokeMethod(qApp, [then, s] { then(s); }, Qt::QueuedConnection);
        });
        connect(t, &QThread::finished, t, &QObject::deleteLater);
        t->start();
        return;
    }
    m_conn->run<Seen>([root = m_goal.root, work = m_work](core::SshSession& ssh) {
        Seen s;
        s.root = ssh.stat(root, nullptr, nullptr);
        for (const QString& rel : work.files) {
            One o;
            o.rel = rel;
            const QString local = QDir(work.ready).filePath(rel), remote = core::joinRemote(root, rel);
            const QFileInfo here(local);
            if (here.isFile()) {
                o.here = here.size();
                o.modified = here.lastModified().toMSecsSinceEpoch();
            }
            core::RemoteEntry e;
            if (ssh.stat(remote, &e, nullptr)) {
                o.folder = e.isDir;
                if (!e.isDir) o.there = e.size;
            }
            core::RemoteEntry half;
            if (o.there < 0 && o.here >= 0 && ssh.stat(core::SshSession::uploadPart(local, remote), &half, nullptr)) o.part = half.size;
            s.files << o;
        }
        s.free = core::remote::freeSpace(ssh, root);
        s.lost = ssh.lost() || !ssh.isConnected();
        return s;
    }, then);
}

void WaySender::looked(const Seen& s)
{
    if (*m_stop) return trouble(Trouble::None, {});
    if (s.lost) {                                    // the one kept from the last file was closed by the other side
        m_conn->close();
        if (m_again) return trouble(Trouble::Cut, QStringLiteral("The connection to %1 was cut.").arg(name()));
        m_again = true;
        return connectFirst();
    }
    if (!s.root)
        return trouble(m_goal.folder ? Trouble::Away : Trouble::NotSent, m_goal.folder ? QStringLiteral("The folder %1 isn't there now.").arg(name())
                                                                                       : QStringLiteral("%1 has no folder %2 now.").arg(name(), m_goal.root));
    if (s.files.isEmpty()) return trouble(Trouble::TakenOut, QStringLiteral("It isn't in the ready folder any more."));
    m_files = s.files;
    qint64 needs = 0, parts = 0;
    m_total = 0;
    bool any = false;
    for (qsizetype i = 0; i < m_files.size(); ++i) {
        One& o = m_files[i];
        const bool video = i == 0;
        if (o.folder) return trouble(Trouble::Different, QStringLiteral("%1 has a folder of the name %2.").arg(name(), fileName(o.rel)));
        if (o.here < 0) {
            if (video && o.there < 0) return trouble(Trouble::TakenOut, QStringLiteral("It isn't in the ready folder any more."));
            continue;                                // it is there, and was taken out here; or a subtitle that is gone
        }
        if (o.there >= 0 && o.there != o.here)
            return trouble(Trouble::Different, video ? QStringLiteral("%1 has another file of this name, %2 instead of %3.").arg(name(), core::fmt::size(o.there), core::fmt::size(o.here))
                                                     : QStringLiteral("%1 has other subtitles of the name %2.").arg(name(), fileName(o.rel)));
        o.sends = o.there < 0;
        any |= o.sends;
        if (!o.sends) continue;
        needs += o.here;
        parts += std::min(o.part, o.here);
    }
    m_total = needs;
    if (!any) {
        End e;
        e.ok = e.already = true;
        e.to = m_goal.placeOf(m_files.first().rel);
        QList<SentFiles::One> l;
        for (const One& o : std::as_const(m_files))
            if (o.there >= 0) l << SentFiles::One{m_goal.placeOf(o.rel), o.rel, o.there, QDateTime::currentDateTime()};
        SentFiles::all().add(l);
        return end(e);                               // (what was there already stays in the Ready folder too: only its size is known)
    }
    if (s.free >= 0 && needs - parts > s.free)
        return trouble(Trouble::Room, QStringLiteral("%1 has %2 left, this file needs %3.").arg(name(), core::fmt::size(s.free), core::fmt::size(needs - parts)));
    m_again = false;
    emit progress(m_work.key, 0, m_total, 0, -1);
    if (m_goal.rsync) sendRsync();
    else sendSftp();
}

// ---------------------------------------------------------------------------------------------------------------
// Sending

void WaySender::sendRsync()
{
    core::rsync::Options o;
    if (m_goal.folder) o.destination = m_goal.root;
    else o = TransferPage::toServer(m_goal.server, m_conn->route().host, m_goal.root);
    o.source = m_work.ready;
    o.keepThere = true;
    for (const One& f : std::as_const(m_files))
        if (f.sends) o.only << f.rel;
    m_buf.clear();
    m_errors.clear();
    m_proc = new QProcess(this);
    connect(m_proc, &QProcess::readyReadStandardOutput, this, [this] {
        if (!m_proc) return;
        m_buf += m_proc->readAllStandardOutput();
        for (;;) {                                   // (progress lines end in \r)
            qsizetype cut = -1;
            for (qsizetype i = 0; i < m_buf.size() && cut < 0; ++i)
                if (m_buf.at(i) == '\r' || m_buf.at(i) == '\n') cut = i;
            if (cut < 0) return;
            const QString line = QString::fromUtf8(m_buf.left(cut));
            m_buf.remove(0, cut + 1);
            core::rsync::Progress p;
            if (core::rsync::parseProgress(line, &p))
                emit progress(m_work.key, std::min(p.bytes, m_total), m_total, core::rsync::speedOf(p.speed), core::rsync::secondsOf(p.timeLeft));
        }
    });
    connect(m_proc, &QProcess::readyReadStandardError, this, [this] {
        if (!m_proc) return;
        for (const QString& l : QString::fromUtf8(m_proc->readAllStandardError()).split(QLatin1Char('\n'), Qt::SkipEmptyParts))
            if (!l.trimmed().startsWith(QLatin1String("wsl:")) && m_errors.size() < 100) m_errors << l.trimmed();
    });
    connect(m_proc, &QProcess::finished, this, [this](int code, QProcess::ExitStatus how) {
        m_proc->deleteLater();
        m_proc = nullptr;
        if (*m_stop) return trouble(Trouble::None, {});
        if (code == 0 && how == QProcess::NormalExit) return sentWith(true, Trouble::None, {});
        const QString last = core::rsync::tellingLine(m_errors), why = core::rsync::explain(code, last);
        if (why.contains(QLatin1String("is full"))) return sentWith(false, Trouble::Room, QStringLiteral("The drive of %1 is full.").arg(name()));
        if (why.contains(QLatin1String("couldn't sign in"))) return sentWith(false, Trouble::NotSent, QStringLiteral("rsync couldn't sign in to %1: choose Built-In Copy on the Transfer page.").arg(name()));
        // 10, 12, 30, 35 and 255: the line to the other side broke.
        if (code == 255 || code == 10 || code == 12 || code == 30 || code == 35) return sentWith(false, Trouble::Cut, QStringLiteral("The connection to %1 was cut.").arg(name()));
        sentWith(false, Trouble::NotSent, why);
    });
    connect(m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart) return;
        m_proc->deleteLater();
        m_proc = nullptr;
        sentWith(false, Trouble::NotSent, core::rsync::explain(-1, {}));
    });
    m_proc->start(core::rsync::program(), core::rsync::programArgs(o));
    m_proc->write(core::rsync::onlyList(o));
    m_proc->closeWriteChannel();
}

void WaySender::sendSftp()
{
    QPointer<WaySender> self(this);
    auto stop = m_stop;
    const auto files = m_files;
    m_conn->run<Did>([self, stop, files, root = m_goal.root, ready = m_work.ready, key = m_work.key, total = m_total](core::SshSession& s) {
        Did d;
        qint64 before = 0, moved = 0;
        QElapsedTimer clock, shown;
        clock.start();
        for (const One& f : files) {
            if (!f.sends) continue;
            const QString local = QDir(ready).filePath(f.rel), remote = core::joinRemote(root, f.rel), part = core::SshSession::uploadPart(local, remote);
            if (!s.makeFolder(core::parentRemote(remote), &d.why)) {
                d.lost = s.lost();
                return d;
            }
            qint64 start = -1, own = 0;              // (a part that was there already isn't speed)
            const bool ok = s.upload(local, part, [&](qint64 n, qint64) {
                if (start < 0) start = std::max<qint64>(0, n - 256 * 1024);
                own = n - start;
                if (!shown.isValid() || shown.elapsed() > 200) {
                    shown.start();
                    const qint64 done = before + n, sofar = moved + own;
                    const double speed = double(sofar) / std::max(0.001, double(clock.elapsed()) / 1000.0);
                    QMetaObject::invokeMethod(qApp, [self, stop, key, done, total, speed] {
                        if (self && self->m_stop == stop && self->m_busy) emit self->progress(key, done, total, speed, speed > 0 ? qint64(double(total - done) / speed) : -1);
                    }, Qt::QueuedConnection);
                }
                return !*stop;
            }, &d.why);
            moved += own;
            // Its real name once it is whole. rename() never writes over a file that came there meanwhile.
            if (!ok || !s.rename(part, remote, &d.why)) {
                d.lost = s.lost();
                return d;
            }
            before += f.here;
        }
        d.ok = true;
        return d;
    }, [self, stop](const Did& d) {
        if (!self || self->m_stop != stop) return;
        if (*stop) return self->trouble(Trouble::None, {});
        if (d.ok) return self->sentWith(true, Trouble::None, {});
        if (d.lost) return self->sentWith(false, Trouble::Cut, QStringLiteral("The connection to %1 was cut.").arg(self->name()));
        if (core::SshSession::isReadOnly(self->m_goal.server.name)) return self->sentWith(false, Trouble::ReadOnly, core::SshSession::readOnlyText(self->m_goal.server.name));
        if (d.why.endsWith(QLatin1String("Permission denied."))) return self->sentWith(false, Trouble::NotSent, QStringLiteral("Your user may not write to %1 on %2.").arg(self->m_goal.root, self->name()));
        self->sentWith(false, Trouble::NotSent, d.why.isEmpty() ? QStringLiteral("It couldn't be sent.") : d.why);
    });
}

void WaySender::sentWith(bool ok, Trouble t, const QString& why)
{
    if (!ok) return trouble(t, why);
    look(true);                                      // is all of it there?
}

void WaySender::checked(const Seen& s)
{
    if (s.lost) {                                    // (it had nothing to do while rsync was sending)
        m_conn->close();
        if (m_again) return trouble(Trouble::Cut, QStringLiteral("The connection to %1 was cut.").arg(name()));
        m_again = true;
        return connectFirst(true);
    }
    QList<SentFiles::One> l;
    for (qsizetype i = 0; i < m_files.size() && i < s.files.size(); ++i) {
        const One &was = m_files.at(i), &now = s.files.at(i);
        if (was.here < 0 && now.there < 0) continue;
        if (was.sends && now.there != was.here)
            return trouble(Trouble::NotSent, now.there < 0 ? QStringLiteral("It didn't arrive on %1.").arg(name())
                                                           : QStringLiteral("Only %1 of %2 arrived on %3.").arg(core::fmt::size(now.there), core::fmt::size(was.here), name()));
        l << SentFiles::One{m_goal.placeOf(was.rel), was.rel, now.there, QDateTime::currentDateTime()};
    }
    SentFiles::all().add(l);
    if (m_goal.takeOut) takeOut(s);
    End e;
    e.ok = true;
    e.to = m_goal.placeOf(m_files.first().rel);
    e.bytes = m_total;
    end(e);
}

// Take Sent Files Out of the Folder: only what was sent just now and is seen there with its full size, and only if the one
// here is still the same. (The guards for a folder that is the server's own are in Transfer's goal(): nothing is sent then.)
void WaySender::takeOut(const Seen& s)
{
    QStringList emptied;
    for (qsizetype i = 0; i < m_files.size() && i < s.files.size(); ++i) {
        const One &was = m_files.at(i), &now = s.files.at(i);
        if (!was.sends || now.there != was.here || now.here != was.here || now.modified != was.modified || now.same) continue;
        const QString local = QDir(m_work.ready).filePath(was.rel);
        if (!QFile::remove(local)) continue;
        const QString folder = QFileInfo(local).path();
        if (!emptied.contains(folder)) emptied << folder;
    }
    for (const QString& f : std::as_const(emptied)) core::removeEmptyFolders(f, QDir::cleanPath(m_work.ready));
}
