// The Files page's work: clipboard, copy and move on the server, drag and drop, transfers to and from this PC (folders
// too), the Trash, archives, Properties, bulk rename, the details pane, Places and Undo.
#include "ServerPage.h"

#include "Asks.h"
#include "BulkRenameDialog.h"
#include "ConflictDialog.h"
#include "FileDialogs.h"
#include "FileIcons.h"
#include "FileJobs.h"
#include "FilesChrome.h"
#include "MenuHelp.h"
#include "PathBar.h"
#include "RemoteProperties.h"
#include "RemotePreview.h"
#include "SshConnection.h"
#include "Thumbs.h"
#include "core/FileKinds.h"
#include "core/Format.h"
#include "core/Naming.h"

#include <QClipboard>
#include <QApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QImage>
#include <QLinearGradient>
#include <QPainter>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QSet>
#include <QScrollBar>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTimer>
#include <QUrl>

using core::RemoteEntry;
namespace remote = core::remote;
namespace files = core::files;

using core::remote::plainWhy;

namespace {
QString baseName(const QString& path) { return path.section(QLatin1Char('/'), -1); }
QString items(qsizetype n) { return core::fmt::countOf(n, QStringLiteral("item"), QStringLiteral("items")); }

// What a folder is called in a sentence and on a tab.
QString folderName(const QString& path) { return path == QLatin1String("/") ? QStringLiteral("System Drive") : baseName(path); }

// The items of a sentence: one by its name (a long one shortened), several by their number.
QString named(const QStringList& paths)
{
    if (paths.size() != 1) return items(paths.size());
    const QString n = folderName(paths.first());
    return n.size() <= 60 ? n : n.left(38).trimmed() + QStringLiteral("…") + n.right(18).trimmed();
}

// The app's own drag: one line per item, "D\t<path>" for a folder, "F\t<path>" for a file (ServerPage.cpp, makeDrag).
void decodeItems(const QByteArray& data, QStringList* paths, QSet<QString>* dirs)
{
    for (const QString& line : QString::fromUtf8(data).split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const QString p = line.mid(2);
        if (p.isEmpty()) continue;
        *paths << p;
        if (line.startsWith(QLatin1String("D\t"))) *dirs << p;
    }
}

QStringList failedLines(const QString& out)
{
    QStringList f;
    for (const QString& l : out.split(QLatin1Char('\n')))
        if (l.startsWith(QLatin1String("FAIL\t")) || l.startsWith(QLatin1String("EXISTS\t"))) f << l.mid(l.indexOf(QLatin1Char('\t')) + 1);
    return f;
}

QString firstLine(const QString& s)
{
    for (const QString& l : s.split(QLatin1Char('\n')))
        if (!l.trimmed().isEmpty() && !l.startsWith(QLatin1String("FAIL\t"))) return l.trimmed();
    return {};
}

// What a pasted, moved or renamed item is called where it is now: chosen there once the folder is shown again.
QStringList namesIn(const QString& folder, const QStringList& paths)
{
    QStringList n;
    for (const QString& p : paths)
        if (core::parentRemote(p) == folder) n << baseName(p);
    return n;
}
}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Jobs on the server (FileJobs.h: over lines of their own, so the folders can be used meanwhile)

QList<Page::Doing> ServerPage::doing() const
{
    QList<Doing> d;
    for (const FileJobs::Job& j : m_jobs->jobs())
        if (j.running) d << Doing{QStringLiteral("Files"), j.what, j.share(), j.speed};
    return d;
}

ServerPage::Picked ServerPage::picked() const
{
    Picked p;
    p.folder = m_path;
    for (const RemoteEntry& e : selectedEntries()) p.names << e.name;
    return p;
}

// A command that would disturb a job says so instead: the job reads or changes these items, something in them or a folder
// around them. changes: the command changes the items themselves (a new name, the Trash).
bool ServerPage::heldBack(const QStringList& paths, bool changes)
{
    const FileJobs::Job* j = m_jobs->inTheWay(paths, changes);
    if (!j) return false;
    tell(QStringLiteral("%1 of a job that isn't done yet: %2. Wait for it, or stop it.").arg(paths.size() == 1 ? named(paths) + QStringLiteral(" is part") : QStringLiteral("Some of these items are part"), j->what),
         QStringLiteral("warn"));
    return true;
}

bool ServerPage::staysPut(const QStringList& paths, const QString& verb)
{
    for (const QString& p : paths) {
        const QString why = remote::staysPut(p, m_home);
        if (why.isEmpty()) continue;
        tell(QStringLiteral("%1 can't be %2 here. %3").arg(named({p}), verb, why), QStringLiteral("warn"));
        return true;
    }
    return false;
}

// Done, in Activity and in the bubble, there with something to do about it.
void ServerPage::said(const QString& text, const QString& action, std::function<void()> run)
{
    log(text);
    tell(text, QStringLiteral("ok"), action, std::move(run));
}

// After a job: what is shown is read again if the job changed it. What came is chosen, unless something else was chosen
// meanwhile.
void ServerPage::opened()
{
    m_opening = 0;
    if (!std::exchange(m_changedMeanwhile, false)) return;
    QTimer::singleShot(0, this, [this] {
        if (m_opening != 0 || !m_conn->isOpen()) return;
        if (m_view == View::Trash) openTrash();
        else if (m_view == View::Search) lookForAgain();
        else openFolder(m_path, Nav::Again);
    });
}

void ServerPage::changedOnServer(const QStringList& folders, const QStringList& now, const Picked& was)
{
    const QSet<QString> all(folders.cbegin(), folders.cend());
    if (m_opening != 0) m_changedMeanwhile = true;
    if (m_view == View::Trash) {
        openTrash();
    } else if (m_view == View::Search) {
        const bool below = std::any_of(all.cbegin(), all.cend(), [this](const QString& f) { return m_path == QLatin1String("/") || f == m_path || f.startsWith(m_path + QLatin1Char('/')); });
        if (below) lookForAgain();
    } else if (all.contains(m_path) || std::any_of(all.cbegin(), all.cend(), [this](const QString& f) { return core::parentRemote(f) == m_path; })) {
        // (Something came into a folder of this one: that folder's date is another one now.)
        const Picked is = picked();
        if (all.contains(m_path) && (is.names.isEmpty() || (is.folder == was.folder && is.names == was.names))) m_selectAfter = namesIn(m_path, now);
        openFolder(m_path, Nav::Again);
    }
    if (m_fileView == FileView::Columns)
        for (const QString& f : all)
            if (f != m_path && (m_path + QLatin1Char('/')).startsWith(f == QLatin1String("/") ? f : f + QLatin1Char('/'))) listColumn(f);
}

void ServerPage::runJob(const Job& job, std::function<void(const Result&)> done)
{
    if (!m_conn->isOpen()) return;
    FileJobs::Job j;
    j.what = job.what;
    j.icon = job.icon;
    j.reads = job.reads;
    j.changes = job.changes;
    j.quick = job.quick;
    j.place = job.place;
    const QString cmd = remote::stoppable(job.command);
    m_jobs->add<Result>(j, [cmd, before = job.before](core::SshSession& s, const FileJobs::Control& c) {
        Result r;
        qint64 total = 0;
        if (before) {
            r.why = before(s, &total);
            if (!r.why.isEmpty()) return r;
        }
        QByteArray o, e;
        QString error;
        qsizetype read = 0;
        s.exec(cmd, &o, &e, &r.code, &error, [&] {
            if (total > 0)
                if (const qint64 at = remote::lastAt(o, &read); at >= 0) c.tell(at, total);
            return c.stopped();
        });
        r.out = QString::fromUtf8(o);
        r.stopped = c.stopped() && r.code != 0;
        if (r.code != 0) {
            r.why = firstLine(QString::fromUtf8(e));
            if (r.why.isEmpty()) r.why = error;
            r.why = r.why.isEmpty() ? QStringLiteral("The server gave no reason (exit code %1).").arg(r.code) : plainWhy(r.why);
        }
        return r;
    }, [this, job, done](const Result& r) {
        if (r.stopped) {
            log(QStringLiteral("Stopped: %1.").arg(job.what));
            tell(QStringLiteral("Stopped: %1.").arg(job.what));
        } else if (r.code != 0 && r.code != job.fine) {
            const QStringList failed = failedLines(r.out);
            problem(job.wrong.arg(failed.isEmpty() ? job.items : named(failed)) + QLatin1Char(' ') + r.why);
        }
        if (done) done(r);
        emit jobDone(r.code == 0);
    });
}

// The room where a copy goes, looked at before it starts: "Not enough room on Media_10: 542 MB needed, 93.7 MB free."
static QString noRoom(const QString& mount, qint64 needed, qint64 free)
{
    core::facts::Drive d;
    d.mount = mount;
    return QStringLiteral("Not enough room on %1: %2 needed, %3 free.").arg(d.title(), core::fmt::size(needed), core::fmt::size(free));
}

// ---------------------------------------------------------------------------------------------------------------
// Copy, cut, paste, duplicate, drag and drop inside the server

void ServerPage::copySelection(bool cut)
{
    const QList<RemoteEntry> sel = selectedEntries();
    if (sel.isEmpty() || m_view == View::Trash || (cut && refused())) return;
    m_clip = Clip();
    m_clip.cut = cut;
    m_clip.server = currentProfile() ? currentProfile()->name : QString();
    for (const RemoteEntry& e : sel) {
        m_clip.paths << pathOf(e);
        if (e.isDir) m_clipDirs << pathOf(e);
    }
    m_model->setCut(cut ? QSet<QString>(m_clip.paths.cbegin(), m_clip.paths.cend()) : QSet<QString>());
    updateButtons();   // Paste works now
    if (!lockedWhy().isEmpty())
        return tell(QStringLiteral("Copied %1. It can be pasted on this server once Read Only is off; Download saves it on this PC.").arg(named(m_clip.paths)), QStringLiteral("ok"));
    tell(cut ? QStringLiteral("Cut %1. Ctrl+V in another folder moves %2 there.").arg(named(m_clip.paths), sel.size() == 1 ? QStringLiteral("it") : QStringLiteral("them"))
             : QStringLiteral("Copied %1. Paste %2 with Ctrl+V in another folder.").arg(named(m_clip.paths), sel.size() == 1 ? QStringLiteral("it") : QStringLiteral("them")),
         QStringLiteral("ok"));
}

void ServerPage::paste(const QString& intoFolder)
{
    if (refused()) return;
    if (m_clip.paths.isEmpty() || m_view == View::Trash) return;
    if (currentProfile() && m_clip.server != currentProfile()->name) {
        tell(QStringLiteral("What was cut or copied is on %1. Open that server to paste it.").arg(m_clip.server), QStringLiteral("warn"));
        return;
    }
    const QStringList paths = m_clip.paths;
    // A cut is pasted once: it is over when its move begins, not when nothing came of it.
    transferItems(paths, intoFolder.isEmpty() ? m_path : intoFolder, m_clip.cut, [this, paths, cut = m_clip.cut] {
        if (!cut || m_clip.paths != paths) return;
        m_clip = Clip();
        m_model->setCut({});
        updateButtons();
    });
}

void ServerPage::duplicateSelection()
{
    if (refused()) return;
    const QList<RemoteEntry> sel = selectedEntries();
    if (sel.isEmpty() || m_view == View::Trash) return;
    QStringList paths;
    for (const RemoteEntry& e : sel) {
        paths << pathOf(e);
        if (e.isDir) m_clipDirs << pathOf(e);
    }
    // Copies beside each one ("Movie (Copy).mkv"): a copy into its own folder.
    QHash<QString, QStringList> byFolder;
    for (const QString& p : paths) byFolder[core::parentRemote(p)] << p;
    for (auto it = byFolder.cbegin(); it != byFolder.cend(); ++it) transferItems(it.value(), it.key(), false);
}

// What is where the items go, and what they are: asked over the page's own line, it is quick.
void ServerPage::lookBefore(const QStringList& sources, const QStringList& names, const QString& destFolder, std::function<void(const Before&)> done)
{
    m_conn->run<Before>([sources, names, destFolder](core::SshSession& s) {
        Before b;
        QList<RemoteEntry> e;
        b.ok = s.list(destFolder, &e, &b.why);
        for (const RemoteEntry& x : std::as_const(e)) b.there.insert(x.name, x);
        if (!b.ok) return b;
        QByteArray out;
        int code = 0;
        QString err;
        if (std::any_of(names.cbegin(), names.cend(), [&b](const QString& n) { return b.there.contains(n); })) {
            s.look(remote::hasTrashCommand(destFolder), &out, nullptr, &code, &err);
            b.trash = !out.contains("TRASH\t0");
            out.clear();
        }
        if (sources.isEmpty()) return b;
        s.look(remote::sameDriveCommand(sources, destFolder), &out, nullptr, &code, &err);
        b.sameDrive = remote::parseRoom(QString::fromUtf8(out)).sameDrive;
        b.small = sources.size() <= 200;
        for (const QString& p : sources) {
            const bool taken = b.there.contains(baseName(p));
            if (!b.small && !taken) continue;   // (a question to the server for each one: only as many as are needed)
            RemoteEntry x;
            if (!s.stat(p, &x, &err)) x.name = baseName(p);
            b.coming.insert(p, x);
            b.bytes += x.isDir ? 0 : x.size;
            if (x.isDir) b.small = false;
        }
        b.small = b.small && b.bytes < 64 * 1024 * 1024;
        return b;
    }, [self = QPointer<ServerPage>(this), done](const Before& b) { if (self) done(b); });
}

// What a copy or an upload replaced: said at the end of its message.
static QString inTheTrash(const QList<remote::TrashItem>& gone)
{
    return gone.isEmpty() ? QString() : gone.size() == 1 && !gone.first().originalPath.endsWith(QLatin1String(" (Replaced Files)"))
               ? QStringLiteral(" The one that was there is in the Trash.") : QStringLiteral(" What was replaced is in the Trash.");
}

QList<ServerPage::Conflict> ServerPage::askConflicts(const QList<Clash>& clashes, const QString& folder, const QString& from, bool trash)
{
    if (m_testConflict == Conflict::Cancel) return {};
    if (m_testConflict != Conflict::Ask) return QList<Conflict>(clashes.size(), m_testConflict);
    ConflictDialog d(clashes, folderName(folder), from, trash, this);
    if (d.exec() != QDialog::Accepted) return {};
    QList<Conflict> out;
    for (const ConflictDialog::Answer a : d.answers())
        out << (a == ConflictDialog::Answer::Replace ? Conflict::Replace : a == ConflictDialog::Answer::KeepBoth ? Conflict::KeepBoth : Conflict::Skip);
    return out;
}

void ServerPage::transferItems(const QStringList& sources, const QString& destFolder, bool move, std::function<void()> begun)
{
    if (refused()) return;
    if (sources.isEmpty() || destFolder.isEmpty() || !m_conn->isOpen()) return;
    for (const QString& s : sources) {
        // Never a folder into itself (or into one of its own folders).
        if (destFolder == s || destFolder.startsWith(s + QLatin1Char('/'))) {
            tell(QStringLiteral("The folder %1 can't go into itself.").arg(baseName(s)), QStringLiteral("warn"));
            return;
        }
    }
    if (move && std::all_of(sources.cbegin(), sources.cend(), [&destFolder](const QString& s) { return core::parentRemote(s) == destFolder; })) {
        tell(QStringLiteral("%1 already in %2. Open another folder to move %3 there.")
                 .arg(named(sources) + (sources.size() == 1 ? QStringLiteral(" is") : QStringLiteral(" are")), folderName(destFolder), sources.size() == 1 ? QStringLiteral("it") : QStringLiteral("them")));
        return;
    }
    if ((move && staysPut(sources, QStringLiteral("moved"))) || heldBack(sources, move)) return;
    const QSet<QString> dirs = m_clipDirs;
    const Picked was = picked();
    QStringList called;
    for (const QString& s : sources)
        if (core::parentRemote(s) != destFolder) called << baseName(s);
    lookBefore(sources, called, destFolder, [this, sources, destFolder, move, dirs, was, begun](const Before& b) {
        const QString verb = move ? QStringLiteral("move") : QStringLiteral("copy");
        if (!b.ok) {
            problem(QStringLiteral("Couldn't %1 %2 to %3. %4").arg(verb, named(sources), folderName(destFolder), plainWhy(b.why)));
            return;
        }
        QStringList taken = b.there.keys();
        QList<Clash> clashes;
        QStringList clashing;
        for (const QString& s : sources) {
            if (core::parentRemote(s) == destFolder || !b.there.contains(baseName(s))) continue;
            Clash c;
            c.there = b.there.value(baseName(s));
            c.coming = b.coming.value(s);
            c.keepName = remote::freeName(baseName(s), taken, dirs.contains(s), false);
            clashes << c;
            clashing << s;
        }
        QHash<QString, Conflict> answer;
        if (!clashes.isEmpty()) {
            QStringList parents;
            for (const QString& s : std::as_const(clashing)) parents << core::parentRemote(s);
            parents.removeDuplicates();
            const QList<Conflict> a = askConflicts(clashes, destFolder, parents.size() == 1 ? folderName(parents.first()) : QStringLiteral("Several Folders"), b.trash);
            if (a.size() != clashing.size() || !m_conn->isOpen()) return;   // Cancel
            for (qsizetype i = 0; i < a.size(); ++i) answer.insert(clashing.at(i), a.at(i));
        }
        QList<QPair<QString, QString>> pairs;
        QSet<QString> replacing;   // targets that were there already (Replace)
        QSet<QString> given;       // the names handed out here
        for (const QString& s : sources) {
            const QString name = baseName(s);
            const bool sameFolder = core::parentRemote(s) == destFolder;
            if (sameFolder && move) continue;   // already there
            const bool there = answer.contains(s);
            if (there && answer.value(s) == Conflict::Skip) continue;
            // Several of the same name (from a search): only the first one gets it, the others stand beside it.
            QString n = name;
            if (sameFolder || given.contains(name) || (there && answer.value(s) == Conflict::KeepBoth)) n = remote::freeName(name, taken, dirs.contains(s), sameFolder);   // beside itself: "Name (Copy)"
            const QString to = core::joinRemote(destFolder, n);
            if (there && n == name) replacing << to;
            taken << n;
            given << n;
            pairs << qMakePair(s, to);
        }
        if (pairs.isEmpty()) {
            tell(QStringLiteral("Nothing was %1: every item was skipped.").arg(move ? QStringLiteral("moved") : QStringLiteral("copied")));
            return;
        }
        QStringList from, to;
        for (const auto& pr : std::as_const(pairs)) {
            from << pr.first;
            to << pr.second;
        }
        if (heldBack(from + to, move)) return;   // (one that was started while the question was open)
        const QString place = folderName(destFolder);
        const bool newName = move && b.sameDrive;   // on the same drive a move is only a new name
        Job job;
        job.items = named(from);
        job.what = QStringLiteral("%1 %2 to %3").arg(move ? QStringLiteral("Moving") : QStringLiteral("Copying"), job.items, place);
        job.wrong = QStringLiteral("Couldn't %1 %2 to %3.").arg(verb, QStringLiteral("%1"), place);
        job.icon = move ? QStringLiteral("transfer") : QStringLiteral("copy");
        job.reads = move ? QStringList() : from;
        job.changes = move ? from + to : to;
        job.quick = newName || b.small;
        job.place = destFolder;
        const QString plain = move ? remote::movePairsCommand(pairs, replacing, !b.trash) : remote::copyPairsCommand(pairs, replacing, !b.trash);
        job.command = newName ? plain : remote::watched(plain, destFolder, to);
        if (!newName)
            job.before = [from, destFolder, replaces = !replacing.isEmpty()](core::SshSession& s, qint64* total) {
                QByteArray out;
                int code = 0;
                QString err;
                s.look(remote::roomCommand(from, destFolder), &out, nullptr, &code, &err);
                const remote::Room r = remote::parseRoom(QString::fromUtf8(out));
                *total = qMax<qint64>(0, r.bytes);
                // (What is replaced makes room, how much isn't looked up: then the drive itself says when it is full.)
                return r.enough() || replaces ? QString() : noRoom(r.mount, r.needed, r.free);
            };
        if (begun) begun();
        runJob(job, [this, pairs, move, replacing, was, place, destFolder](const Result& r) {
            const QStringList failed = failedLines(r.out);
            const QList<remote::TrashItem> gone = remote::parseTrashed(r.out).moved;   // what was replaced
            QStringList back;
            for (const remote::TrashItem& t : gone) back << t.originalPath;
            QList<QPair<QString, QString>> done, undoable;
            for (const auto& pr : pairs) {
                if (r.code != 0 && (failed.contains(pr.first) || failed.isEmpty())) continue;
                done << pr;
                // Undo never takes in what was there before: a folder that was merged into one of the same name isn't
                // moved back or sent to the Trash, since it holds files that were there first. (A file that replaced one
                // is: the old one comes back out of the Trash then.)
                if (!replacing.contains(pr.second) || back.contains(pr.second)) undoable << pr;
            }
            QStringList names, now, folders{destFolder};
            for (const auto& pr : std::as_const(done)) {
                names << pr.first;
                now << pr.second;
            }
            if (move)
                for (const auto& pr : pairs) folders << core::parentRemote(pr.first);
            if (!done.isEmpty()) {
                const QString text = QStringLiteral("%1 of %2").arg(move ? QStringLiteral("Move") : QStringLiteral("Copy"), named(names));
                UndoStep step{move ? UndoStep::Move : UndoStep::Copy, undoable, {}, text};
                step.replaced = int(done.size() - undoable.size());
                for (const remote::TrashItem& t : gone)
                    if (std::any_of(undoable.cbegin(), undoable.cend(), [&t](const auto& pr) { return pr.second == t.originalPath; })) step.trashed << t;
                m_undo << step;
                const QString first = done.size() == 1 && baseName(done.first().first) != baseName(done.first().second) ? QStringLiteral(" as %1").arg(baseName(done.first().second)) : QString();
                const QString what = QStringLiteral("%1 %2 to %3%4.").arg(move ? QStringLiteral("Moved") : QStringLiteral("Copied"), named(names), place, first) + inTheTrash(gone);
                if (r.code == 0) said(what, undoable.isEmpty() ? QString() : QStringLiteral("Undo"), [this] { undo(); });
                else log(what);
            } else if (!gone.isEmpty()) {   // (stopped in between: the new one isn't there, the old one is in the Trash)
                m_undo << UndoStep{UndoStep::Trash, {}, back, QStringLiteral("Move of %1 to the Trash").arg(named(back)), 0, gone};
                log(QStringLiteral("%1 is in the Trash.").arg(named(back)));
            }
            changedOnServer(folders, now, was);
            if (!gone.isEmpty()) countTrash();
            lookAtDrives();
        });
    });
}

void ServerPage::dropOnFolder(const QMimeData* data, Qt::DropAction action, const QString& folder)
{
    if (!m_conn->isOpen() || folder.isEmpty()) return;
    if (data->hasFormat(RemoteMime::internalFormat())) {
        QStringList paths;
        QSet<QString> dirs;
        decodeItems(data->data(RemoteMime::internalFormat()), &paths, &dirs);
        m_clipDirs.unite(dirs);
        // Dropped where they already are: nothing (a drag that didn't go anywhere).
        bool same = true;
        for (const QString& p : paths) same = same && core::parentRemote(p) == folder;
        if (same && action == Qt::MoveAction) return;
        transferItems(paths, folder, action == Qt::MoveAction);
        return;
    }
    QStringList local;
    for (const QUrl& u : data->urls())
        if (u.isLocalFile()) local << u.toLocalFile();
    if (!local.isEmpty()) uploadLocal(local, folder);
}

// ---------------------------------------------------------------------------------------------------------------
// To and from this PC

// Where the windows for files of this PC start: the folder used last, at first Downloads.
QString ServerPage::localStart(const QString& last) const
{
    if (!last.isEmpty() && QFileInfo(last).isDir()) return last;
    const QString d = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    return QFileInfo(d).isDir() ? d : QDir::homePath();
}

void ServerPage::uploadFiles()
{
    if (refused()) return;
    if (!m_conn->isOpen() || m_view != View::Folder) return;
    const QString to = m_path;   // (as it is now: the page goes on while the dialog is open)
    const QStringList files = QFileDialog::getOpenFileNames(this, QStringLiteral("Upload Files to %1").arg(to), localStart(m_s.filesUploadFrom),
                                                            QString(), nullptr, filedialogs::options());
    if (files.isEmpty()) return;
    m_s.filesUploadFrom = QFileInfo(files.first()).absolutePath();
    saveSettingsSoon();
    uploadLocal(files, to);
}

void ServerPage::uploadFolder()
{
    if (refused()) return;
    if (!m_conn->isOpen() || m_view != View::Folder) return;
    const QString to = m_path;
    const QString folder = QFileDialog::getExistingDirectory(this, QStringLiteral("Upload a Folder to %1").arg(to), localStart(m_s.filesUploadFrom),
                                                             filedialogs::options(QFileDialog::ShowDirsOnly));
    if (folder.isEmpty()) return;
    m_s.filesUploadFrom = QFileInfo(folder).absolutePath();
    saveSettingsSoon();
    uploadLocal({folder}, to);
}

void ServerPage::uploadLocal(const QStringList& localPaths, const QString& destFolder)
{
    if (refused()) return;
    if (localPaths.isEmpty() || !m_conn->isOpen()) return;
    const Picked was = picked();
    QStringList called;
    for (const QString& l : localPaths) called << QFileInfo(l).fileName();
    lookBefore({}, called, destFolder, [this, localPaths, destFolder, was](const Before& b) {
        const QString place = folderName(destFolder);
        if (!b.ok) {
            problem(QStringLiteral("Couldn't upload to %1. %2").arg(place, plainWhy(b.why)));
            return;
        }
        QStringList taken = b.there.keys();
        QList<Clash> clashes;
        QStringList clashing;
        for (const QString& l : localPaths) {
            const QFileInfo fi(l);
            if (!b.there.contains(fi.fileName())) continue;
            Clash c;
            c.there = b.there.value(fi.fileName());
            c.coming.name = fi.fileName();
            c.coming.isDir = fi.isDir();
            c.coming.size = fi.isDir() ? 0 : fi.size();
            c.coming.modified = fi.lastModified();
            c.keepName = remote::freeName(fi.fileName(), taken, fi.isDir(), false);
            clashes << c;
            clashing << l;
        }
        QHash<QString, Conflict> answer;
        if (!clashes.isEmpty()) {
            const QList<Conflict> a = askConflicts(clashes, destFolder, QStringLiteral("This Computer"), b.trash);
            if (a.size() != clashing.size() || !m_conn->isOpen()) return;
            for (qsizetype i = 0; i < a.size(); ++i) answer.insert(clashing.at(i), a.at(i));
        }
        // The plan: folders to make, files to send (each to "<target>.yta-part", then moved into place at the end, so
        // a half-sent file never has the real name).
        QStringList folders, tops;
        QList<QPair<QString, QString>> files;
        qint64 total = 0;
        QSet<QString> given;      // the names handed out here
        QSet<QString> over;       // the files that may be replaced; for the others something may have come meanwhile
        QSet<QString> replaced;   // of tops: were there already
        for (const QString& l : localPaths) {
            const QFileInfo fi(l);
            QString name = fi.fileName();
            const bool there = answer.contains(l);
            if (there && answer.value(l) == Conflict::Skip) continue;
            const bool beside = given.contains(name) || (there && answer.value(l) == Conflict::KeepBoth);
            if (beside) name = remote::freeName(name, taken, fi.isDir(), false);
            const bool replacing = there && !beside;
            taken << name;
            given << name;
            const QString target = core::joinRemote(destFolder, name);
            tops << target;
            if (replacing) replaced << target;
            if (fi.isDir()) {
                folders << target;
                QDirIterator it(l, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden, QDirIterator::Subdirectories);
                while (it.hasNext()) {
                    const QFileInfo f(it.next());
                    const QString rel = QDir(l).relativeFilePath(f.absoluteFilePath());
                    const QString to = core::joinRemote(target, QDir::fromNativeSeparators(rel));
                    if (f.isDir()) folders << to;
                    else if (f.isFile()) {
                        files << qMakePair(f.absoluteFilePath(), to);
                        if (replacing) over << to;
                        total += f.size();
                    }
                }
            } else if (fi.isFile()) {
                files << qMakePair(fi.absoluteFilePath(), target);
                if (replacing) over << target;
                total += fi.size();
            }
        }
        if (tops.isEmpty() || heldBack(tops, true)) return;
        FileJobs::Job j;
        j.what = QStringLiteral("Uploading %1 to %2").arg(named(tops), place);
        j.icon = QStringLiteral("upload");
        j.changes = tops;
        j.place = tops.size() == 1 && !folders.isEmpty() ? tops.first() : destFolder;
        j.quick = files.size() <= 20 && total < 8 * 1024 * 1024;
        struct R {
            QStringList errors;
            QString why;            // nothing was sent, for this reason
            bool stopped = false;
            QList<remote::TrashItem> gone;   // what was replaced
        };
        m_jobs->add<R>(j, [folders, files, over, total, destFolder, forGood = !b.trash](core::SshSession& s, const FileJobs::Control& c) {
            R r;
            QByteArray df;
            int none = 0;
            QString no;
            s.look(remote::freeRoomCommand(destFolder), &df, nullptr, &none, &no);
            if (const remote::Room room = remote::parseRoom(QString::fromUtf8(df)); over.isEmpty() && room.free >= 0 && total > room.free) {
                r.why = noRoom(room.mount, total, room.free);
                return r;
            }
            for (const QString& f : folders) {
                QString err;
                if (!s.makeFolder(f, &err)) r.errors << QStringLiteral("%1: %2").arg(baseName(f), plainWhy(err));
            }
            qint64 before = 0;
            QList<QPair<QString, QString>> finish;
            for (const auto& [local, to] : files) {
                if (c.stopped()) break;
                QString err;
                const qint64 size = QFileInfo(local).size();
                const QString part = core::SshSession::uploadPart(local, to);
                const bool ok = s.upload(local, part, [&](qint64 d, qint64) {
                    c.tell(before + d, total);
                    return !c.stopped();
                }, &err);
                if (ok) finish << qMakePair(part, to);
                else if (!c.stopped()) r.errors << QStringLiteral("%1: %2").arg(QFileInfo(local).fileName(), plainWhy(err));
                before += size;
            }
            if (!finish.isEmpty()) {
                QByteArray out, err;
                int code = 0;
                QString e;
                const bool ran = s.exec(remote::movePairsCommand(finish, over, forGood), &out, &err, &code, &e);
                r.gone = remote::parseTrashed(QString::fromUtf8(out)).moved;
                const QStringList failed = failedLines(QString::fromUtf8(out));
                if (!ran || (code != 0 && failed.isEmpty()))
                    r.errors << QStringLiteral("The files are there, but they may not have their real names yet: %1 Upload them once more, and what is there already isn't sent again.")
                                    .arg(plainWhy(!e.isEmpty() ? e : firstLine(QString::fromUtf8(err))));
                for (const QString& f : failed)
                    r.errors << QStringLiteral("%1 is there whole, but couldn't get its real name (something may have taken it meanwhile).").arg(baseName(f));
            }
            r.stopped = c.stopped();
            return r;
        }, [this, tops, replaced, destFolder, place, was](const R& r) {
            // (as with a copy: a file that replaced one can be undone, a folder that went into one can't)
            QStringList fresh;
            QList<remote::TrashItem> olds;
            for (const QString& t : tops) {
                const auto old = std::find_if(r.gone.cbegin(), r.gone.cend(), [&t](const remote::TrashItem& i) { return i.originalPath == t; });
                if (!replaced.contains(t) || old != r.gone.cend()) fresh << t;
                if (old != r.gone.cend()) olds << *old;
            }
            if (!r.why.isEmpty()) {
                problem(QStringLiteral("Couldn't upload %1 to %2. %3").arg(named(tops), place, r.why));
            } else if (!r.errors.isEmpty()) {
                problem(QStringLiteral("Not everything was uploaded to %1. %2%3").arg(place, r.errors.first(), r.errors.size() > 1 ? QStringLiteral(" (and %1 more, see Activity)").arg(core::fmt::count(r.errors.size() - 1)) : QString()));
                for (const QString& e : r.errors.mid(1)) log(QStringLiteral("  ") + e);
            } else if (r.stopped) {
                log(QStringLiteral("Stopped uploading %1: the rest wasn't sent.").arg(named(tops)));
                tell(QStringLiteral("Stopped uploading %1: the rest wasn't sent.").arg(named(tops)));
            } else {
                m_undo << UndoStep{UndoStep::Created, {}, fresh, QStringLiteral("Upload of %1").arg(named(tops)), int(tops.size() - fresh.size()), olds};
                said(QStringLiteral("Uploaded %1 to %2.").arg(named(tops), place) + inTheTrash(r.gone), fresh.isEmpty() ? QString() : QStringLiteral("Undo"), [this] { undo(); });
            }
            changedOnServer({destFolder}, tops, was);
            if (!r.gone.isEmpty()) countTrash();
            lookAtDrives();
            emit jobDone(r.errors.isEmpty() && r.why.isEmpty() && !r.stopped);
        });
    });
}

void ServerPage::downloadSelected()
{
    QSet<QString> dirs;
    const QStringList paths = chosenPaths(&dirs);
    if (paths.isEmpty() || !m_conn->isOpen()) {
        tell(QStringLiteral("Choose files or folders to download first."), QStringLiteral("warn"));
        return;
    }
    qint64 bytes = 0;
    for (const RemoteEntry& e : selectedEntries()) bytes += e.isDir ? 0 : e.size;
    const QString to = QFileDialog::getExistingDirectory(this, QStringLiteral("Download %1 To").arg(paths.size() == 1 ? named(paths) : QStringLiteral("%1 Items").arg(core::fmt::count(paths.size()))), localStart(m_s.filesDownloadTo),
                                                         filedialogs::options(QFileDialog::ShowDirsOnly));
    if (to.isEmpty()) return;
    m_s.filesDownloadTo = to;
    saveSettingsSoon();
    downloadTo(paths, dirs, to, {}, false, dirs.isEmpty() && paths.size() <= 20 && bytes < 8 * 1024 * 1024);
}

void ServerPage::downloadTo(const QStringList& remotes, const QSet<QString>& dirs, const QString& localFolder,
                            std::function<void(const QStringList&, const QStringList&)> done, bool quiet, bool quick)
{
    if (remotes.isEmpty() || !m_conn->isOpen()) {
        if (done) done({}, {QStringLiteral("Nothing to download.")});
        return;
    }
    if (heldBack(remotes, false)) {
        if (done) done({}, {QStringLiteral("Another job is at work on it.")});
        return;
    }
    const QString place = QFileInfo(localFolder).fileName().isEmpty() ? QDir::toNativeSeparators(localFolder) : QFileInfo(localFolder).fileName();
    FileJobs::Job j;
    j.what = quiet ? QStringLiteral("Downloading %1 for the Drop").arg(named(remotes)) : QStringLiteral("Downloading %1 to %2").arg(named(remotes), place);
    j.icon = QStringLiteral("download");
    j.reads = remotes;
    j.place = localFolder;
    j.onPc = true;
    j.quick = quick || quiet;   // (Explorer waits for a drop)
    struct R {
        QStringList tops, errors;
        QString why;
        bool stopped = false;
    };
    m_jobs->add<R>(j, [remotes, dirs, localFolder](core::SshSession& s, const FileJobs::Control& c) {
        R r;
        // The plan: every file below the folders (one find on the server), local names that are free.
        QList<QPair<QString, QString>> files;
        QList<qint64> sizes;
        QStringList folders;
        qint64 total = 0;
        QDir().mkpath(localFolder);
        // Each its own name here: never one that's there, nor one that another item gets (from different folders, or
        // two names Windows takes for the same: Notes.txt and notes.txt).
        QSet<QString> given;
        const auto placeFor = [&given](const QString& folder, const QString& serverName, bool isDir) {
            const QString name = core::naming::localName(serverName);
            QString at = QDir(folder).filePath(name);
            QStringList tried;
            while (given.contains(at.toLower()) || QFileInfo::exists(at)) {
                tried << remote::freeName(name, tried, isDir, false);
                at = QDir(folder).filePath(tried.last());
            }
            given << at.toLower();
            return at;
        };
        for (const QString& rp : remotes) {
            const QString local = placeFor(localFolder, baseName(rp), dirs.contains(rp));
            r.tops << local;
            if (!dirs.contains(rp)) {
                RemoteEntry info;
                QString err;
                const qint64 size = s.stat(rp, &info, &err) ? info.size : 0;
                files << qMakePair(rp, local);
                sizes << size;
                total += size;
                continue;
            }
            QByteArray out, said;
            int code = 0;
            QString err;
            if (!s.look(QStringLiteral("cd -- %1 && find . -mindepth 1 -printf '%y\\t%s\\t%P\\0'").arg(core::shellQuote(rp)), &out, &said, &code, &err, [&c] { return c.stopped(); }) || code != 0) {
                if (c.stopped()) break;
                r.errors << QStringLiteral("%1 couldn't be read whole: %2").arg(baseName(rp), plainWhy(!err.isEmpty() ? err : QString::fromUtf8(said).trimmed().section(QLatin1Char('\n'), -1)));
            }
            folders << local;
            QHash<QString, QString> placed{{QString(), local}};   // the server's folder: the one here (find names a folder before what's in it)
            for (const QByteArray& line : out.split('\0')) {
                const QStringList f = QString::fromUtf8(line).split(QLatin1Char('\t'));
                if (f.size() < 3) continue;
                const QString rel = f.mid(2).join(QLatin1Char('\t'));
                const qsizetype slash = rel.lastIndexOf(QLatin1Char('/'));
                const bool isDir = f.at(0) == QLatin1String("d");
                const QString in = placed.value(rel.left(qMax<qsizetype>(0, slash)));
                if (in.isEmpty() || (!isDir && f.at(0) != QLatin1String("f"))) continue;
                const QString localPath = placeFor(in, rel.mid(slash + 1), isDir);
                if (isDir) {
                    folders << localPath;
                    placed.insert(rel, localPath);
                } else {
                    files << qMakePair(core::joinRemote(rp, rel), localPath);
                    sizes << f.at(1).toLongLong();
                    total += f.at(1).toLongLong();
                }
            }
        }
        if (const QStorageInfo disk(localFolder); disk.isValid() && disk.bytesAvailable() >= 0 && total > disk.bytesAvailable() && !c.stopped()) {
            r.why = QStringLiteral("Not enough room on %1: %2 needed, %3 free.").arg(QDir::toNativeSeparators(disk.rootPath()), core::fmt::size(total), core::fmt::size(disk.bytesAvailable()));
            return r;
        }
        for (const QString& f : std::as_const(folders)) QDir().mkpath(f);
        qint64 before = 0;
        for (int i = 0; i < files.size() && !c.stopped(); ++i) {
            QString err;
            QDir().mkpath(QFileInfo(files.at(i).second).absolutePath());
            QString named;                                     // (another one, when something came to have its name meanwhile)
            const bool ok = s.download(files.at(i).first, files.at(i).second, [&](qint64 d, qint64) {
                c.tell(before + d, total);
                return !c.stopped();
            }, &err, &named);
            if (const qsizetype top = r.tops.indexOf(files.at(i).second); ok && top >= 0) r.tops[top] = named;
            if (!ok && !c.stopped()) r.errors << QStringLiteral("%1: %2").arg(baseName(files.at(i).first), plainWhy(err));
            before += sizes.at(i);
        }
        r.stopped = c.stopped();
        return r;
    }, [this, done, quiet, localFolder, place, remotes](const R& r) {
        const auto show = [localFolder] { QDesktopServices::openUrl(QUrl::fromLocalFile(localFolder)); };
        if (!r.why.isEmpty()) {
            problem(QStringLiteral("Couldn't download %1. %2").arg(named(remotes), r.why));
        } else if (!r.errors.isEmpty()) {
            problem(QStringLiteral("Not everything was downloaded to %1. %2%3").arg(place, r.errors.first(), r.errors.size() > 1 ? QStringLiteral(" (and %1 more, see Activity)").arg(core::fmt::count(r.errors.size() - 1)) : QString()));
            for (const QString& e : r.errors.mid(1)) log(QStringLiteral("  ") + e);
        } else if (r.stopped) {
            log(QStringLiteral("Stopped downloading %1: the rest wasn't fetched.").arg(named(remotes)));
            tell(QStringLiteral("Stopped downloading %1: the rest wasn't fetched.").arg(named(remotes)));
        } else if (!quiet) {
            const QString as = r.tops.size() == 1 && QFileInfo(r.tops.first()).fileName() != baseName(remotes.first()) ? QStringLiteral(" as %1").arg(QFileInfo(r.tops.first()).fileName()) : QString();
            log(QStringLiteral("Downloaded %1 to %2%3.").arg(named(remotes), QDir::toNativeSeparators(localFolder), as));
            tell(QStringLiteral("Downloaded %1 to %2%3.").arg(named(remotes), place, as), QStringLiteral("ok"), QStringLiteral("Show in Folder"), show);
        }
        const QStringList errors = !r.why.isEmpty() ? QStringList{r.why} : r.stopped ? r.errors + QStringList{QStringLiteral("Stopped.")} : r.errors;
        if (done) done(r.tops, errors);
        emit jobDone(errors.isEmpty());
    }, [done] { if (done) done({}, {QStringLiteral("Stopped.")}); });
}

QStringList ServerPage::downloadForDrag(const QStringList& paths, const QSet<QString>& folders)
{
    // Windows waits for the drop while the files come down (into a folder of their own, which Explorer then moves
    // them out of). The window still repaints meanwhile; clicks and keys wait.
    const QString dir = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                            .filePath(QStringLiteral(APP_NAME "-drag/%1").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz"))));
    QStringList result;
    bool finished = false;
    QEventLoop loop;
    downloadTo(paths, folders, dir, [&](const QStringList& tops, const QStringList& errors) {
        if (errors.isEmpty()) result = tops;
        finished = true;
        loop.quit();
    }, true);
    if (!finished) loop.exec(QEventLoop::ExcludeUserInputEvents);
    return result;
}

// ---------------------------------------------------------------------------------------------------------------
// The Trash

void ServerPage::trashSelection()
{
    if (refused()) return;
    trashPaths(chosenPaths());
}

void ServerPage::trashPaths(const QStringList& paths)
{
    if (refused()) return;
    if (paths.isEmpty() || !m_conn->isOpen() || staysPut(paths, QStringLiteral("moved to the Trash")) || heldBack(paths, true)) return;
    const Picked was = picked();
    Job job;
    job.items = named(paths);
    job.what = QStringLiteral("Moving %1 to the Trash").arg(job.items);
    job.wrong = QStringLiteral("Couldn't move %1 to the Trash.");
    job.icon = QStringLiteral("trash");
    toTrash(job, paths, [this, paths, was](const Result& r, const QList<remote::TrashItem>& in) {
        QStringList moved, folders;
        for (const remote::TrashItem& t : in) moved << t.originalPath;
        for (const QString& p : paths) folders << core::parentRemote(p);
        if (!moved.isEmpty()) {
            m_undo << UndoStep{UndoStep::Trash, {}, moved, QStringLiteral("Move of %1 to the Trash").arg(named(moved)), 0, in};
            const QString text = QStringLiteral("Moved %1 to the Trash.").arg(named(moved));
            if (r.code == 0 || r.code == remote::NoTrash) said(text, QStringLiteral("Undo"), [this] { undo(); });
            else log(text);
        }
        changedOnServer(folders, {}, was);
        countTrash();
        lookAtDrives();
    });
}

void ServerPage::toTrash(Job job, const QStringList& paths, std::function<void(const Result&, const QList<remote::TrashItem>&)> done)
{
    job.changes = paths;
    job.quick = true;
    job.fine = remote::NoTrash;
    job.command = remote::trashCommand(paths);
    runJob(job, [this, job, done](const Result& r) {
        const remote::Trashed t = remote::parseTrashed(r.out);
        done(r, t.moved);
        if (!t.stayed.isEmpty() && !r.stopped) askTrashCopy(job, t.stayed, t.why, done);
    });
}

// A drive without a Trash: nothing is copied to the home folder's drive without a word, and nothing that doesn't fit there.
void ServerPage::askTrashCopy(const Job& job, const QStringList& stayed, const QString& why, std::function<void(const Result&, const QList<remote::TrashItem>&)> done)
{
    if (!m_conn->isOpen() || m_home.isEmpty()) return;
    const QString what = named(stayed), home = m_home;
    QString drive = QStringLiteral("Its drive");
    qsizetype longest = -1;
    for (const core::facts::Drive& d : m_drives) {
        const QString top = d.mount == QLatin1String("/") ? d.mount : d.mount + QLatin1Char('/');
        if (stayed.first().startsWith(top) && top.size() > longest) {
            longest = top.size();
            drive = d.title();
        }
    }
    const QString none = QStringLiteral("%1 has no Trash, and none could be made there%2.")
                             .arg(drive, why.contains(QLatin1String("No space")) ? QStringLiteral(": it is full")
                                         : why.contains(QLatin1String("denied")) ? QStringLiteral(": this user may not make folders at its top") : QString());
    struct Size {
        remote::Room room;
        bool stopped = false;
    };
    FileJobs::Job j;
    j.what = QStringLiteral("Adding up %1").arg(what);
    j.icon = QStringLiteral("trash");
    j.reads = stayed;
    j.quick = true;
    m_jobs->add<Size>(j, [stayed, home](core::SshSession& s, const FileJobs::Control& c) {
        QByteArray out;
        int code = 0;
        QString err;
        s.look(remote::stoppable(remote::roomCommand(stayed, home, true)), &out, nullptr, &code, &err, [&c] { return c.stopped(); });
        return Size{remote::parseRoom(QString::fromUtf8(out)), c.stopped()};
    }, [this, job, stayed, what, home, none, drive, done](const Size& s) {
        // (A moment later: this job is over then, and the bar doesn't show it behind the question.)
        QTimer::singleShot(0, this, [this, job, stayed, what, home, none, drive, done, s] {
            if (s.stopped || !m_conn->isOpen()) return;
            const remote::Room& r = s.room;
            const QString wrong = job.wrong.arg(what) + QLatin1Char(' ') + none, forGood = QStringLiteral(" Shift+Delete deletes it for good.");
            core::facts::Drive to;
            to.mount = r.mount;
            if (r.needed < 0 || r.free < 0) {
                problem(wrong + QStringLiteral(" How much would have to be copied to another drive couldn't be found out.") + forGood);
                return;
            }
            if (r.needed >= r.free) {
                problem(wrong + QStringLiteral(" It doesn't fit in the Trash on %1 either: %2 needed, %3 free.").arg(to.title(), core::fmt::size(r.needed), core::fmt::size(r.free)) + forGood);
                return;
            }
            if (heldBack(stayed, true)) return;
            const bool yes = m_testConflict != Conflict::Ask ? m_testConflict == Conflict::Replace
                                                             : asks::sure(this, {QStringLiteral("Copy %1 to the Trash on %2?").arg(what, to.title()),
                                                                                 none + QStringLiteral(" %1 would be copied to %2, which has %3 free (%4 after that). It is taken off %5 once all of it is there.")
                                                                                            .arg(core::fmt::size(r.needed), to.title(), core::fmt::size(r.free), core::fmt::size(r.free - r.needed), drive == QLatin1String("Its drive") ? QStringLiteral("its drive") : drive),
                                                                                 QStringLiteral("Copy to the Trash"), false, QStringLiteral("Move to Trash")});
            if (!yes || !m_conn->isOpen() || heldBack(stayed, true)) {
                if (!yes) tell(QStringLiteral("%1 stayed where %2.").arg(what, stayed.size() == 1 ? QStringLiteral("it is") : QStringLiteral("they are")));
                return;
            }
            Job copy = job;
            copy.items = what;
            copy.what = QStringLiteral("Copying %1 to the Trash").arg(what);
            copy.changes = stayed;
            copy.quick = false;
            copy.fine = 0;
            copy.command = remote::watched(remote::trashCommand(stayed, true), home + QStringLiteral("/.local/share/Trash/files"), {});
            copy.before = [stayed, home](core::SshSession& session, qint64* total) {   // (it may have waited for other jobs)
                QByteArray out;
                int code = 0;
                QString err;
                session.look(remote::roomCommand(stayed, home), &out, nullptr, &code, &err);
                const remote::Room now = remote::parseRoom(QString::fromUtf8(out));
                *total = qMax<qint64>(0, now.bytes);
                return now.enough() ? QString() : noRoom(now.mount, now.needed, now.free);
            };
            runJob(copy, [done](const Result& result) { done(result, remote::parseTrashed(result.out).moved); });
        });
    });
}

void ServerPage::deleteSelectedForever()
{
    if (refused()) return;
    const QList<RemoteEntry> sel = selectedEntries();
    if (sel.isEmpty() || !m_conn->isOpen()) return;
    // What goes, now: the page goes on while the question is open, and may show another folder at its end.
    const bool inTrash = m_view == View::Trash;
    const QList<remote::TrashItem> trashed = selectedTrash();
    const QStringList paths = chosenPaths();
    if ((!inTrash && staysPut(paths, QStringLiteral("deleted"))) || heldBack(inTrash ? trashFiles(trashed) : paths, true)) return;
    QSet<QString> dirs;
    int folders = 0;
    for (const RemoteEntry& e : sel) {
        if (!e.isDir || e.isLink) continue;
        ++folders;
        if (!inTrash) dirs << pathOf(e);
    }
    const Picked was = picked();
    if (!asks::sure(this, {sel.size() == 1 ? QStringLiteral("Delete %1%2 for good?").arg(folders ? QStringLiteral("the folder ") : QString(), baseName(sel.first().name))
                                           : QStringLiteral("Delete these %1 for good?").arg(items(sel.size())),
                           (folders == 0 ? QString() : folders == 1 ? QStringLiteral("Everything in the folder goes with it. ") : QStringLiteral("Everything in the folders goes with them. ")) +
                               QStringLiteral("This can't be undone."),
                           QStringLiteral("Delete Permanently"), true, QStringLiteral("Delete Permanently")}))
        return;
    if (inTrash) {
        deleteFromTrash(trashed);
        return;
    }
    if (!m_conn->isOpen() || heldBack(paths, true)) return;
    FileJobs::Job j;
    j.what = QStringLiteral("Deleting %1").arg(named(paths));
    j.icon = QStringLiteral("trash");
    j.changes = paths;
    j.quick = true;
    struct R {
        QStringList gone, errors;
        QString why;
        qint64 part = 0;                                      // of a folder that could only be deleted in part: how many items went
    };
    m_jobs->add<R>(j, [paths, dirs](core::SshSession& s, const FileJobs::Control& c) {
        R r;
        for (const QString& p : paths) {
            if (c.stopped()) break;
            QString err;
            bool ok = true;
            qint64 went = 0;
            if (dirs.contains(p)) {
                // Never into another drive that is mounted in the folder. Not known: nothing is deleted.
                QByteArray out;
                int code = -1;
                const bool looked = s.look(remote::mountedInCommand(p), &out, nullptr, &code, nullptr) && code == 0;
                const QStringList drives = remote::parseMountedIn(QString::fromUtf8(out));
                if (!looked) err = QStringLiteral("The app couldn't look whether another drive is mounted in it.");
                else if (!drives.isEmpty()) err = QStringLiteral("The drive %1 is mounted in it.").arg(drives.first());
                ok = looked && drives.isEmpty();
                // Nor half of it: what this user may not empty is found before anything goes.
                if (ok && s.look(remote::mayNotEmptyCommand(p), &out, nullptr, &code, nullptr) && code == 0) {
                    if (const QString no = remote::parseMayNotEmpty(QString::fromUtf8(out)); !no.isEmpty()) {
                        err = QStringLiteral("Nothing of it was deleted: this user may not take anything out of %1.").arg(no);
                        ok = false;
                    }
                }
            }
            if (ok) ok = dirs.contains(p) ? s.removeTree(p, &err, &went) : s.removeFile(p, &err);
            if (ok) {
                r.gone << p;
                continue;
            }
            r.errors << p;
            r.part += went;
            if (r.why.isEmpty()) r.why = plainWhy(err);
        }
        return r;
    }, [this, paths, was](const R& r) {
        if (!r.gone.isEmpty()) {
            const QString text = QStringLiteral("Deleted %1 for good.").arg(named(r.gone));
            if (r.errors.isEmpty()) said(text);
            else log(text);
        }
        if (r.part > 0) problem(QStringLiteral("Only a part of %1 was deleted: %2 gone for good, the rest is still there. %3")
                                    .arg(named(r.errors), core::fmt::countOf(r.part, QStringLiteral("item is"), QStringLiteral("items are")), r.why));
        else if (!r.errors.isEmpty()) problem(QStringLiteral("Couldn't delete %1. %2").arg(named(r.errors), r.why));
        QStringList folders;
        for (const QString& p : paths) folders << core::parentRemote(p);
        changedOnServer(folders, {}, was);
        lookAtDrives();
        emit jobDone(r.errors.isEmpty());
    });
}

// Where the items of the Trash are on the server: what a job that works on them holds.
QStringList ServerPage::trashFiles(const QList<remote::TrashItem>& list)
{
    QStringList p;
    for (const remote::TrashItem& t : list) p << t.trashDir + QStringLiteral("/files/") + t.name;
    return p;
}

void ServerPage::deleteFromTrash(const QList<remote::TrashItem>& list)
{
    if (refused()) return;
    if (list.isEmpty() || !m_conn->isOpen() || heldBack(trashFiles(list), true)) return;
    QStringList names;
    for (const remote::TrashItem& t : list) names << t.originalPath;
    Job job;
    job.items = named(names);
    job.what = QStringLiteral("Deleting %1 from the Trash").arg(job.items);
    job.wrong = QStringLiteral("Couldn't delete %1 from the Trash.");
    job.icon = QStringLiteral("trash");
    job.changes = trashFiles(list);
    job.quick = true;
    job.command = remote::deleteFromTrashCommand(list);
    runJob(job, [this, names](const Result& r) {
        if (r.code == 0) said(QStringLiteral("Deleted %1 for good.").arg(named(names)));
        if (m_view == View::Trash) openTrash();
        countTrash();
        lookAtDrives();
    });
}

void ServerPage::openTrash(const QString& from, core::FolderHistory::Step step)
{
    if (!m_conn->isOpen()) return;
    const int seq = ++m_listSeq;   // a folder still being read isn't shown any more
    m_opening = seq;
    if (m_columnStop) *m_columnStop = true;
    m_conn->run<QString>([](core::SshSession& s) {
        QByteArray out;
        int code = 0;
        QString err;
        s.look(remote::trashListCommand(), &out, nullptr, &code, &err);
        return QString::fromUtf8(out);
    }, [this, seq, from, step](const QString& out) {
        if (seq != m_listSeq) return;
        if (m_view != View::Trash && from.isEmpty()) m_history.arrived(m_path, kTrashPlace, step);
        showTrash(remote::parseTrashList(out), from);
    });
}

// How many items are in the Trash, for Places: over the second connection, since it looks at every one of them.
void ServerPage::countTrash()
{
    SshConnection* c = m_thumbs->line() ? m_thumbs->line() : m_conn;
    if (!c->isOpen()) return;
    c->run<QString>([](core::SshSession& s) {
        QByteArray out;
        int code = 0;
        QString err;
        s.look(remote::trashCountCommand(), &out, nullptr, &code, &err);
        return QString::fromUtf8(out);
    }, [self = QPointer<ServerPage>(this)](const QString& out) {
        if (!self || !self->m_conn->isOpen()) return;
        bool ok = false;
        const int n = out.trimmed().toInt(&ok);
        if (!ok || n == self->m_trashCount) return;
        self->m_trashCount = n;
        self->fillPlaces();
    });
}

void ServerPage::showTrash(const QList<remote::TrashItem>& list, const QString& from)
{
    if (!m_conn->isOpen()) return;
    ++m_listSeq;
    opened();
    // Looked at again (after Restore, F5): what is chosen stays, the search box too.
    const bool again = m_view == View::Trash;
    QStringList chosen;
    if (again)
        for (const remote::TrashItem& t : selectedTrash()) chosen << baseName(t.originalPath);
    m_view = View::Trash;
    if (!from.isEmpty()) m_path = from;
    m_trashItems = list;
    m_trashCount = int(list.size());
    if (m_fileView == FileView::Columns) setFileView(FileView::Details, false);   // (the Trash has no folders above it)
    QList<RemoteEntry> entries;
    QStringList where;
    for (const remote::TrashItem& t : list) {
        RemoteEntry e;
        e.name = baseName(t.originalPath);
        e.isDir = t.isDir;
        e.size = t.bytes;
        e.modified = t.deleted;
        entries << e;
        where << core::parentRemote(t.originalPath);
    }
    if (!again) {
        setSearchText(QString());
        m_sort->setFilterText(QString());
    }
    m_model->setKindHeader(QStringLiteral("Was In"), QStringLiteral("Deleted"));
    m_model->setFolder(QString());
    m_model->setEntries(entries, false, where);
    m_pathBar->setPlace(QStringLiteral("Trash"), QStringLiteral("trash"));
    nameTab();
    fillPlaces();
    shapeTiles();
    nothingHere();
    m_previewPath.clear();
    m_preview->showMessage(QStringLiteral("Restore puts items back where they were."));
    if (!chosen.isEmpty()) selectNames(chosen, false);
    updateButtons();
    updateStatusLine();
    takeKeys();
    emit listed();
}

QList<remote::TrashItem> ServerPage::selectedTrash() const
{
    QList<remote::TrashItem> out;
    if (m_view != View::Trash) return out;
    for (const QModelIndex& i : m_table->selectionModel()->selectedRows()) {
        const int e = m_model->entryIndex(m_sort->mapToSource(i).row());
        if (e >= 0 && e < m_trashItems.size()) out << m_trashItems.at(e);
    }
    return out;
}

void ServerPage::restoreSelection()
{
    if (refused()) return;
    restore(selectedTrash(), false);
}

// beside: under another name where something has theirs now.
void ServerPage::restore(const QList<remote::TrashItem>& t, bool beside)
{
    if (refused()) return;
    if (t.isEmpty() || !m_conn->isOpen()) return;
    QStringList back, folders;
    for (const remote::TrashItem& x : t) {
        back << x.originalPath;
        folders << core::parentRemote(x.originalPath);
    }
    folders.removeDuplicates();
    if (heldBack(trashFiles(t) + back, true)) return;
    Job job;
    job.items = named(back);
    job.what = QStringLiteral("Restoring %1").arg(job.items);
    job.wrong = QStringLiteral("Couldn't restore %1.");
    job.icon = QStringLiteral("restore");
    job.changes = trashFiles(t) + back;
    job.quick = true;
    job.command = beside ? remote::restoreBesideCommand(t) : remote::restoreCommand(t);
    runJob(job, [this, t, back, folders](const Result& r) {
        const QStringList failed = failedLines(r.out);
        QHash<QString, QString> as;                            // where it was -> its new name
        QList<remote::TrashItem> taken;                        // something has their name there
        for (const QString& l : r.out.split(QLatin1Char('\n'))) {
            if (l.startsWith(QLatin1String("AS\t"))) as.insert(l.section(QLatin1Char('\t'), 1, 1), l.section(QLatin1Char('\t'), 2));
            if (!l.startsWith(QLatin1String("EXISTS\t"))) continue;
            for (const remote::TrashItem& x : t)
                if (x.originalPath == l.mid(7)) taken << x;
        }
        QStringList now;
        for (const QString& p : back)
            if (!failed.contains(p) && (r.code == 0 || !failed.isEmpty())) now << p;
        for (qsizetype i = m_undo.size() - 1; i >= 0; --i) {   // (their "Move to the Trash" is undone with this)
            UndoStep& s = m_undo[i];
            if (s.kind != UndoStep::Trash) continue;
            s.trashed.removeIf([&](const remote::TrashItem& x) { return std::any_of(t.cbegin(), t.cend(), [&](const remote::TrashItem& y) { return now.contains(y.originalPath) && x.name == y.name && x.trashDir == y.trashDir; }); });
            s.paths.clear();
            for (const remote::TrashItem& x : std::as_const(s.trashed)) s.paths << x.originalPath;
            s.text = QStringLiteral("Move of %1 to the Trash").arg(named(s.paths));
            if (s.trashed.isEmpty()) m_undo.removeAt(i);
        }
        for (QString& p : now) p = as.value(p, p);
        if (!taken.isEmpty())
            tell(taken.size() == 1 ? QStringLiteral("%1 stays in the Trash: something has its name there now. Keep Both puts it beside that one, with “from the Trash” in its name.").arg(named({taken.first().originalPath}))
                                   : QStringLiteral("%1 items stay in the Trash: something has their names there now. Keep Both puts them beside those, with “from the Trash” in their names.").arg(core::fmt::count(taken.size())),
                 QStringLiteral("err"), QStringLiteral("Keep Both"), [this, taken] { restore(taken, true); });
        if (!now.isEmpty()) m_undo << UndoStep{UndoStep::Restored, {}, now, QStringLiteral("Restoring %1").arg(named(now))};
        if (!now.isEmpty() && r.code == 0)
            said(QStringLiteral("Restored %1 to %2.").arg(named(now), folders.size() == 1 ? folderName(folders.first()) : QStringLiteral("where they were")), QStringLiteral("Show"), [this, now] {
                m_selectAfter = namesIn(core::parentRemote(now.first()), now);
                openFolder(core::parentRemote(now.first()));
            });
        if (m_view == View::Trash) m_wantKeys = true;             // (its button is grey now: the list has the keys, Ctrl+Z among them)
        changedOnServer(folders, now, picked());
        countTrash();
        lookAtDrives();
    });
}

// From Places: its items are looked up first, so the question says how many go.
void ServerPage::emptyTrashFromPlaces()
{
    if (refused()) return;
    if (m_view == View::Trash) {
        emptyTrash();
        return;
    }
    if (!m_conn->isOpen()) return;
    auto once = std::make_shared<QMetaObject::Connection>();
    *once = connect(this, &ServerPage::listed, this, [this, once] {
        QObject::disconnect(*once);
        if (m_view == View::Trash) emptyTrash();
    });
    openTrash();
}

void ServerPage::emptyTrash()
{
    if (refused()) return;
    const QList<remote::TrashItem> all = m_trashItems;   // those the question names, no other
    if (all.isEmpty()) return;
    if (!asks::sure(this, {all.size() == 1 ? QStringLiteral("Delete %1, the item in the Trash, for good?").arg(baseName(all.first().originalPath)) : QStringLiteral("Delete all %1 in the Trash for good?").arg(items(all.size())),
                           QStringLiteral("This can't be undone."), QStringLiteral("Empty Trash"), true, QStringLiteral("Empty Trash")}))
        return;
    deleteFromTrash(all);
}

// ---------------------------------------------------------------------------------------------------------------
// Undo

QString ServerPage::undoText() const { return m_undo.isEmpty() ? QString() : m_undo.last().text; }

// New names, in an order that works: one that is another item's old name (a swap, a shift of numbers) goes through a
// temporary name first.
static QList<QPair<QString, QString>> renameSteps(const QList<QPair<QString, QString>>& pairs)
{
    QSet<QString> olds;
    for (const auto& pr : pairs) olds << pr.first;
    if (std::none_of(pairs.cbegin(), pairs.cend(), [&olds](const auto& pr) { return olds.contains(pr.second) && pr.second != pr.first; })) return pairs;
    QList<QPair<QString, QString>> steps, second;
    for (int i = 0; i < pairs.size(); ++i) {
        const QString tmp = pairs.at(i).first + QStringLiteral(".yta-rename-%1").arg(i);
        steps << qMakePair(pairs.at(i).first, tmp);
        second << qMakePair(tmp, pairs.at(i).second);
    }
    return steps + second;
}
// All of them in one command. With temporary names it is all or nothing: when one of them can't get its new name (it was
// taken in between), every one gets its old one back, and none is left with a temporary name.
static QString renameCommand(const QList<QPair<QString, QString>>& pairs)
{
    const QList<QPair<QString, QString>> steps = renameSteps(pairs);
    if (steps.size() == pairs.size()) return remote::movePairsCommand(steps);
    const qsizetype n = pairs.size();
    QString off, back;
    for (qsizetype i = 0; i < n; ++i) {
        const QString tmp = core::shellQuote(steps.at(i).second);
        off += QStringLiteral("k_there %1 || mv -n -T -- %2 %1; ").arg(tmp, core::shellQuote(pairs.at(i).second));
        back += QStringLiteral("k_there %1 || ! k_there %2 || mv -n -T -- %2 %1; ").arg(core::shellQuote(pairs.at(i).first), tmp);
    }
    return QStringLiteral("k_there() { [ -e \"$1\" ] || [ -L \"$1\" ]; }; ( %1 ); k_r=$?; "
                          "[ $k_r != 0 ] || { ( %2 ); k_r=$?; [ $k_r = 0 ] || { %3}; }; "
                          "[ $k_r = 0 ] || { %4}; exit $k_r")
        .arg(remote::movePairsCommand(steps.mid(0, n)), remote::movePairsCommand(steps.mid(n)), off, back);
}

void ServerPage::undo()
{
    if (refused()) return;
    if (m_undo.isEmpty()) {
        tell(QStringLiteral("There is nothing to undo."));
        return;
    }
    if (!m_conn->isOpen()) return;
    const UndoStep step = m_undo.last();
    const bool tooMany = step.kind == UndoStep::Rights && step.command.isEmpty();
    if (tooMany || (step.replaced > 0 && step.pairs.isEmpty() && step.paths.isEmpty())) {   // said, never another step without a word
        m_undo.removeLast();
        tell((tooMany ? QStringLiteral("%1 can't be undone: too many items were changed.%2") : QStringLiteral("%1 went into what was there already, so it can't be undone.%2"))
                 .arg(step.text, m_undo.isEmpty() ? QString() : QStringLiteral(" Undo again takes back the step before it: %1.").arg(m_undo.last().text)),
             QStringLiteral("warn"));
        return;
    }
    QStringList held = step.paths;
    for (const auto& pr : step.pairs) held << pr.first << pr.second;
    if (heldBack(held + trashFiles(step.trashed), true)) return;
    m_undo.removeLast();
    const Picked was = picked();
    Job job;
    job.items = step.text;
    job.what = QStringLiteral("Undoing %1").arg(step.text);
    job.wrong = QStringLiteral("Couldn't undo all of it: %1.");
    job.icon = QStringLiteral("restore");
    job.changes = held;
    job.quick = true;
    QStringList folders, now;
    for (const QString& p : std::as_const(held)) folders << core::parentRemote(p);
    folders.removeDuplicates();
    const auto after = [this, step, folders, was](const QStringList& back) {
        return [this, step, folders, was, back](const Result& r) {
            if (r.code == 0) said(QStringLiteral("Undone: %1.%2").arg(step.text, step.replaced > 0 ? QStringLiteral(" What replaced others stays.") : QString()));
            changedOnServer(folders, back, was);
            countTrash();
            lookAtDrives();
        };
    };
    // What was replaced comes back once the new one is out of its place.
    const auto thenOld = [this, job, step, after](const Result& r) {
        if (step.trashed.isEmpty() || r.code != 0) return after({})(r);
        Job old = job;
        old.changes += trashFiles(step.trashed);
        old.command = remote::restoreCommand(step.trashed);
        QStringList back;
        for (const remote::TrashItem& t : step.trashed) back << t.originalPath;
        runJob(old, after(back));
    };
    switch (step.kind) {
    case UndoStep::Rename:
    case UndoStep::Move: {
        QList<QPair<QString, QString>> back;
        for (auto it = step.pairs.crbegin(); it != step.pairs.crend(); ++it) {
            back << qMakePair(it->second, it->first);
            now << it->first;
        }
        // Never over something that's at the old place now: that one is left, and the message says so.
        job.command = step.kind == UndoStep::Rename ? renameCommand(back) : remote::movePairsCommand(back);
        for (const remote::TrashItem& t : step.trashed) now << t.originalPath;
        if (!step.trashed.isEmpty()) {
            job.changes += trashFiles(step.trashed);
            job.command = QStringLiteral("( %1 ); k_1=$?; ( %2 ); k_2=$?; [ $k_1 = 0 ] || exit $k_1; exit $k_2").arg(job.command, remote::restoreCommand(step.trashed));
        }
        runJob(job, after(now));
        break;
    }
    case UndoStep::Copy: {   // the copies go to the Trash (never deleted outright)
        QStringList made;
        for (const auto& pr : step.pairs) made << pr.second;
        toTrash(job, made, [thenOld](const Result& r, const QList<remote::TrashItem>&) { thenOld(r); });
        break;
    }
    case UndoStep::Created:
    case UndoStep::Restored:
        toTrash(job, step.paths, [thenOld](const Result& r, const QList<remote::TrashItem>&) { thenOld(r); });
        break;
    case UndoStep::Rights:
        job.command = step.command;
        runJob(job, after(step.paths));
        break;
    case UndoStep::Trash:
        job.changes += trashFiles(step.trashed);
        job.command = remote::restoreCommand(step.trashed);
        runJob(job, after(step.paths));
        break;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Rename, new, Properties

void ServerPage::renameSelection()
{
    if (refused()) return;
    const QList<RemoteEntry> sel = selectedEntries();
    if (sel.isEmpty() || !m_conn->isOpen() || m_view == View::Trash || staysPut(chosenPaths(), QStringLiteral("renamed")) || heldBack(chosenPaths(), true)) return;
    const Picked was = picked();
    QList<QPair<QString, QString>> pairs;
    if (sel.size() == 1) {
        const QString from = pathOf(sel.first());
        if (renameInList(from)) return;                        // else a window asks for it: Gallery has no names to type over
        asks::Name ask;
        ask.title = QStringLiteral("Rename");
        ask.label = QStringLiteral("New Name");
        ask.start = baseName(from);
        ask.okText = QStringLiteral("Rename");
        ask.about = QStringLiteral("In %1").arg(core::parentRemote(from));
        ask.keepEnding = !sel.first().isDir;
        ask.changed = true;
        ask.problem = takenHere(core::parentRemote(from));
        const auto name = asks::name(this, ask);
        if (!name) return;
        pairs << qMakePair(from, core::joinRemote(core::parentRemote(from), *name));
    } else {
        QStringList names, others;
        const QStringList froms = chosenPaths();
        for (const RemoteEntry& e : sel) names << baseName(e.name);
        for (const RemoteEntry& e : m_model->entries())
            if (!names.contains(baseName(e.name))) others << baseName(e.name);
        BulkRenameDialog d(names, others, this);
        if (d.exec() != QDialog::Accepted) return;
        QList<QPair<QString, QString>> r = d.renames();
        for (const QString& from : froms)   // (a search can hold several of the same name: each takes its own new one)
            for (qsizetype i = 0; i < r.size(); ++i)
                if (baseName(from) == r.at(i).first) {
                    pairs << qMakePair(from, core::joinRemote(core::parentRemote(from), r.takeAt(i).second));
                    break;
                }
    }
    renameTo(pairs, was);
}

// done: the server has done it, or not. false: nothing was begun (a job works on them; it was said).
bool ServerPage::renameTo(const QList<QPair<QString, QString>>& pairs, const Picked& was, std::function<void(bool ok)> done)
{
    if (pairs.isEmpty() || !m_conn->isOpen()) return false;
    QStringList held, froms;
    for (const auto& pr : pairs) {
        froms << pr.first;
        held << pr.first << pr.second;
    }
    if (heldBack(held, true)) return false;
    Job job;
    job.items = named(froms);
    job.what = QStringLiteral("Renaming %1").arg(job.items);
    job.wrong = QStringLiteral("Couldn't rename %1.");
    job.icon = QStringLiteral("rename");
    job.changes = held;
    job.quick = true;
    job.command = renameCommand(pairs);   // (a name that's taken is never written over; the dialog checks this too)
    runJob(job, [this, pairs, was, done](const Result& r) {
        if (done) done(r.code == 0);
        if (r.code == 0) {
            const QString text = pairs.size() == 1 ? QStringLiteral("Renamed %1 to %2.").arg(baseName(pairs.first().first), baseName(pairs.first().second))
                                                   : QStringLiteral("Renamed %1.").arg(items(pairs.size()));
            m_undo << UndoStep{UndoStep::Rename, pairs, {}, pairs.size() == 1 ? QStringLiteral("Rename of %1").arg(baseName(pairs.first().first)) : QStringLiteral("Rename of %1").arg(items(pairs.size()))};
            said(text, QStringLiteral("Undo"), [this] { undo(); });
        }
        QStringList now, folders;
        for (const auto& pr : pairs) {
            now << (r.code == 0 ? pr.second : pr.first);
            folders << core::parentRemote(pr.first);
        }
        changedOnServer(folders, now, was);
    });
    return true;
}

// What's wrong with a new name in that folder: something has it already. (What isn't listed now is found by the server.)
std::function<QString(const QString&)> ServerPage::takenHere(const QString& folder) const
{
    QHash<QString, bool> names;
    if (m_view == View::Folder && folder == m_path)
        for (const RemoteEntry& e : m_model->entries()) names.insert(e.name, e.isDir);
    return [names](const QString& name) {
        const auto it = names.constFind(name);
        return it == names.cend() ? QString() : QStringLiteral("There is already a %1 with that name here.").arg(*it ? QStringLiteral("folder") : QStringLiteral("file"));
    };
}

void ServerPage::newFolder()
{
    if (refused()) return;
    if (!m_conn->isOpen() || m_view != View::Folder) return;
    QStringList names;
    for (const RemoteEntry& e : m_model->entries()) names << e.name;
    const QString in = m_path;   // (as it is now: the page goes on while the dialog is open)
    asks::Name ask;
    ask.title = QStringLiteral("New Folder");
    ask.label = QStringLiteral("Name");
    ask.start = names.contains(QStringLiteral("New Folder")) ? remote::freeName(QStringLiteral("New Folder"), names, true, false) : QStringLiteral("New Folder");
    ask.okText = QStringLiteral("Create");
    ask.about = QStringLiteral("In %1").arg(in);
    ask.problem = takenHere(in);
    const auto name = asks::name(this, ask);
    if (!name || !m_conn->isOpen()) return;
    const QString path = core::joinRemote(in, *name);
    m_conn->run<QString>([path](core::SshSession& s) {
        QString e;
        s.makeFolder(path, &e);
        return e;
    }, [this, path, in](const QString& e) {
        if (e.isEmpty()) {
            m_undo << UndoStep{UndoStep::Created, {}, {path}, QStringLiteral("New Folder %1").arg(baseName(path))};
            said(QStringLiteral("Made the folder %1.").arg(baseName(path)), QStringLiteral("Undo"), [this] { undo(); });
        } else {
            problem(QStringLiteral("Couldn't make the folder %1. %2").arg(baseName(path), plainWhy(e)));
        }
        changedOnServer({in}, {path}, picked());
        emit jobDone(e.isEmpty());
    });
}

void ServerPage::newTextFile()
{
    if (refused()) return;
    if (!m_conn->isOpen() || m_view != View::Folder) return;
    QStringList names;
    for (const RemoteEntry& e : m_model->entries()) names << e.name;
    const QString base = QStringLiteral("New Text File.txt");
    const QString in = m_path;
    asks::Name ask;
    ask.title = QStringLiteral("New Text File");
    ask.label = QStringLiteral("Name");
    ask.start = names.contains(base) ? remote::freeName(base, names, false, false) : base;
    ask.okText = QStringLiteral("Create");
    ask.about = QStringLiteral("In %1").arg(in);
    ask.keepEnding = true;
    ask.problem = takenHere(in);
    const auto name = asks::name(this, ask);
    if (!name || !m_conn->isOpen()) return;
    const QString path = core::joinRemote(in, *name);
    Job job;
    job.items = *name;
    job.what = QStringLiteral("Making %1").arg(*name);
    job.wrong = QStringLiteral("Couldn't make %1.");
    job.icon = QStringLiteral("text");
    job.changes = {path};
    job.quick = true;
    job.command = QStringLiteral("set -C; : > %1").arg(core::shellQuote(path));   // set -C: never over a file that's there
    runJob(job, [this, path, in](const Result& r) {
        if (r.code == 0) {
            m_undo << UndoStep{UndoStep::Created, {}, {path}, QStringLiteral("New Text File %1").arg(baseName(path))};
            said(QStringLiteral("Made %1.").arg(baseName(path)), QStringLiteral("Undo"), [this] { undo(); });
        }
        changedOnServer({in}, {path}, picked());
    });
}

void ServerPage::showProperties()
{
    if (!m_conn->isOpen()) return;
    QList<RemoteEntry> sel = selectedEntries();
    QStringList paths;
    QString location = m_path;
    const bool inTrash = m_view == View::Trash;
    if (inTrash) {
        for (const remote::TrashItem& t : selectedTrash()) paths << t.trashDir + QStringLiteral("/files/") + t.name;
        location = QStringLiteral("Trash");
    } else if (sel.isEmpty()) {   // the folder shown itself
        RemoteEntry me;
        me.name = m_path == QLatin1String("/") ? QStringLiteral("/") : baseName(m_path);
        me.isDir = true;
        sel << me;
        paths << m_path;
        location = core::parentRemote(m_path);
    } else {
        for (const RemoteEntry& e : sel) paths << pathOf(e);
        if (m_view == View::Search && sel.size() == 1) location = core::parentRemote(paths.first());
    }
    if (paths.isEmpty()) return;
    RemoteProperties d(sel, location, this);
    QPointer<RemoteProperties> dlg(&d);
    m_conn->run<QString>([paths](core::SshSession& s) {
        QByteArray out;
        int code = 0;
        QString err;
        s.look(remote::propsCommand(paths), &out, nullptr, &code, &err);
        return QString::fromUtf8(out);
    }, [dlg](const QString& out) {
        if (dlg) dlg->setProps(remote::parseProps(out));
    });
    // The changes are made while the window is open: what the server says against them is read where they were asked for.
    d.setReadOnly(lockedWhy());
    if (!inTrash)
        d.onSave([this, dlg, paths] {
            const remote::Rights rights = dlg->rights();
            const bool rec = dlg->recursive(), owner = dlg->ownerChanged();
            QStringList commands;
            // The owner first: a name the server doesn't know, or one that may not be given, and nothing at all is changed.
            if (owner) commands << remote::chownCommand(paths, dlg->owner(), dlg->group(), rec);
            if (!rights.isEmpty()) commands << remote::chmodCommand(paths, rights, rec);
            struct R {
                int code = -1;
                QByteArray err;
                QString error, back;
            };
            m_conn->run<R>([command = commands.join(QStringLiteral(" && ")), paths, rec](core::SshSession& s) {
                R r;
                QByteArray now;
                int code = 0;
                QString no;
                s.look(remote::rightsNowCommand(paths, rec), &now, nullptr, &code, &no);
                s.exec(command, nullptr, &r.err, &r.code, &r.error);
                if (r.code == 0) r.back = remote::rightsBackCommand(now);
                return r;
            }, [this, dlg, owner, rights, paths, what = paths.size() == 1 ? baseName(paths.first()) : items(paths.size())](const R& r) {
                if (r.code == 0) {
                    const QString of = owner && rights.isEmpty() ? QStringLiteral("the owner") : owner ? QStringLiteral("the permissions and the owner") : QStringLiteral("the permissions");
                    m_undo << UndoStep{UndoStep::Rights, {}, paths, QStringLiteral("Change of %1 of %2").arg(of, what), 0, {}, r.back};
                    said(QStringLiteral("Changed %1 of %2.").arg(of, what), r.back.isEmpty() ? QString() : QStringLiteral("Undo"), [this] { undo(); });
                    if (dlg) dlg->saved();
                } else {
                    QString why = firstLine(QString::fromUtf8(r.err));
                    if (why.isEmpty()) why = r.error;
                    if (owner && why.contains(QLatin1String("not permitted")))
                        why = QStringLiteral("Only the administrator can give a file to someone else: sudo chown in the Console does it.");
                    if (dlg) dlg->notSaved(why.isEmpty() ? QStringLiteral("The server gave no reason (exit code %1).").arg(r.code) : plainWhy(why));
                }
                showAgain();
            });
        });
    d.exec();
}

// ---------------------------------------------------------------------------------------------------------------
// Archives

void ServerPage::compressSelection(remote::ArchiveKind kind)
{
    if (refused()) return;
    const QList<RemoteEntry> sel = selectedEntries();
    if (sel.isEmpty() || !m_conn->isOpen() || m_view == View::Trash || heldBack(chosenPaths(), false)) return;
    QStringList names, taken;
    for (const RemoteEntry& e : sel) names << e.name;   // relative to the folder shown (search results too)
    for (const RemoteEntry& e : m_model->entries()) taken << e.name;
    const QString ext = kind == remote::ArchiveKind::Zip ? QStringLiteral(".zip") : QStringLiteral(".tar.gz");
    QString base = sel.size() == 1 ? baseName(sel.first().name) : (m_path == QLatin1String("/") ? QStringLiteral("Archive") : baseName(m_path));
    if (sel.size() == 1 && !sel.first().isDir) {
        const QString b = base.left(base.lastIndexOf(QLatin1Char('.')) > 0 ? base.lastIndexOf(QLatin1Char('.')) : base.size());
        base = b;
    }
    QString archive = base + ext;
    if (taken.contains(archive)) archive = remote::freeName(archive, taken, false, false);
    const QString in = m_path, path = core::joinRemote(in, archive);
    const Picked was = picked();
    Job job;
    job.items = named(chosenPaths());
    job.what = QStringLiteral("Compressing %1 to %2").arg(job.items, archive);
    job.wrong = QStringLiteral("Couldn't compress %1.");
    job.icon = QStringLiteral("archive");
    job.reads = chosenPaths();
    job.changes = {path};
    job.place = in;
    job.command = remote::compressCommand(in, names, archive, kind);
    runJob(job, [this, path, in, was, archive, of = job.items](const Result& r) {
        if (r.code == 0) {
            m_undo << UndoStep{UndoStep::Created, {}, {path}, QStringLiteral("Compressing %1").arg(of)};
            said(QStringLiteral("Compressed %1 to %2.").arg(of, archive), QStringLiteral("Undo"), [this] { undo(); });
        }
        changedOnServer({in}, {path}, was);
        lookAtDrives();
    });
}

void ServerPage::extractSelection(bool intoOwnFolder)
{
    if (refused()) return;
    const QList<RemoteEntry> sel = selectedEntries();
    if (!m_conn->isOpen() || m_view == View::Trash) return;
    QStringList taken;
    for (const RemoteEntry& e : m_model->entries()) taken << e.name;
    QStringList parts, made, archives, folders;
    for (const RemoteEntry& e : sel) {
        if (e.isDir || !remote::isArchive(e.name)) continue;
        const QString archive = pathOf(e);
        archives << archive;
        QString dest = core::parentRemote(archive);
        folders << dest;
        if (intoOwnFolder) {
            QString name = remote::archiveBaseName(baseName(archive));
            if (taken.contains(name)) name = remote::freeName(name, taken, true, false);
            taken << name;
            dest = core::joinRemote(dest, name);
            made << dest;
        }
        parts << QStringLiteral("( %1 ) || s=1").arg(remote::extractCommand(archive, dest));
    }
    if (parts.isEmpty()) {
        tell(QStringLiteral("Choose an archive (.zip, .tar.gz, .7z, .rar) to extract."), QStringLiteral("warn"));
        return;
    }
    if (heldBack(archives, false)) return;
    folders.removeDuplicates();
    const Picked was = picked();
    Job job;
    job.items = named(archives);
    job.what = QStringLiteral("Extracting %1").arg(job.items);
    job.wrong = QStringLiteral("Couldn't extract %1.");
    job.icon = QStringLiteral("archive");
    job.reads = archives;
    job.changes = made;
    job.place = made.value(0);
    job.command = QStringLiteral("s=0; %1; exit $s").arg(parts.join(QStringLiteral("; ")));
    runJob(job, [this, made, folders, was, of = job.items](const Result& r) {
        if (r.code == 0 && !made.isEmpty()) {
            m_undo << UndoStep{UndoStep::Created, {}, made, QStringLiteral("Extracting %1").arg(of)};
            said(QStringLiteral("Extracted %1 to %2.").arg(of, made.size() == 1 ? QStringLiteral("the folder %1").arg(baseName(made.first())) : core::fmt::countOf(made.size(), QStringLiteral("folder"), QStringLiteral("folders"))),
                 QStringLiteral("Undo"), [this] { undo(); });
        } else if (r.code == 0) {
            said(QStringLiteral("Extracted %1. Files that were there already stayed as they were.").arg(of));
        }
        changedOnServer(folders, made, was);
        lookAtDrives();
    });
}

// ---------------------------------------------------------------------------------------------------------------
// Search, hidden files, the details pane

constexpr int kMostFound = 2000;

// It runs over a line of its own: another folder can be opened meanwhile, which ends it.
void ServerPage::searchBelow(const QString& text, const QString& in, bool again)
{
    if (text.trimmed().isEmpty() || !m_conn->isOpen() || m_view == View::Trash) return;
    stopSearch();
    const QString folder = in.isEmpty() ? m_path : in;
    struct R {
        int code = -1;
        QString out, why;
        bool stopped = false;
    };
    FileJobs::Job j;
    j.what = QStringLiteral("Searching %1 for “%2”").arg(folderName(folder), text);
    j.icon = QStringLiteral("search");
    j.quick = true;
    if (!again) {
        m_sort->setFilterText(QString());   // (until the answer is there, the folder is shown whole)
        updateStatusLine();
    }
    m_searchJob = m_jobs->add<R>(j, [cmd = remote::stoppable(remote::searchCommand(folder, text, m_s.serverShowHidden, kMostFound))](core::SshSession& s, const FileJobs::Control& c) {
        R r;
        QByteArray o, e;
        s.look(cmd, &o, &e, &r.code, &r.why, [&c] { return c.stopped(); });
        r.out = QString::fromUtf8(o);
        r.stopped = c.stopped();
        return r;
    }, [this, text, folder, again](const R& r) {
        m_searchJob = 0;
        if (r.stopped) return emit jobDone(false);
        if (r.code != 0 && r.out.isEmpty()) {
            problem(QStringLiteral("Couldn't search %1. %2").arg(folderName(folder), plainWhy(r.why)));
            return emit jobDone(false);
        }
        QList<RemoteEntry> entries;
        for (const remote::Found& f : remote::parseSearch(r.out)) {
            RemoteEntry e;
            e.name = f.relPath;
            e.isDir = f.isDir;
            e.isLink = f.isLink;
            e.size = f.isDir ? 0 : f.size;
            e.modified = f.modified;
            entries << e;
        }
        FoundItems now{folder, text, entries, {}, 0};
        if (again) {
            for (const RemoteEntry& e : selectedEntries()) now.chosen << e.name;
            now.scrolled = currentView()->verticalScrollBar()->value();
        }
        showFound(now, again);
        emit jobDone(true);
    });
}

void ServerPage::stopSearch()
{
    if (m_searchJob) m_jobs->stop(std::exchange(m_searchJob, 0));
}

void ServerPage::lookForAgain() { searchBelow(m_searchText, m_path, true); }

void ServerPage::showFound(const FoundItems& f, bool again)
{
    ++m_listSeq;
    m_opening = 0;
    m_view = View::Search;
    m_searchText = f.text;
    m_path = f.folder;
    m_found = f;
    m_foundBehind.clear();
    QStringList where;
    for (const RemoteEntry& e : f.entries) {
        const qsizetype slash = e.name.lastIndexOf(QLatin1Char('/'));
        where << (slash < 0 ? folderName(f.folder) : e.name.left(slash));
    }
    m_sort->setFilterText(QString());
    if (m_fileView == FileView::Columns) setFileView(FileView::Details, false);
    m_thumbs->look(f.folder, f.entries);
    m_model->setKindHeader(QStringLiteral("In"));
    m_model->setFolder(f.folder);
    m_model->setMarks(remote::searchPatterns(f.text));
    m_model->setEntries(f.entries, false, where);
    if (!again) {
        m_pathBar->setPath(f.folder);
        if (m_filter->text().trimmed() != f.text) setSearchText(f.text);
    }
    m_previewPath.clear();
    nameTab();
    shapeTiles();
    nothingHere();
    if (!f.chosen.isEmpty()) selectNames(f.chosen, false);
    else if (m_sort->rowCount() > 0) m_table->selectionModel()->setCurrentIndex(m_sort->index(0, RemoteModel::Name), QItemSelectionModel::NoUpdate);
    if (selectedEntries().isEmpty()) m_preview->showMessage(QStringLiteral("Choose a file to see it here."));
    if (f.scrolled > 0) QTimer::singleShot(0, this, [this, at = f.scrolled, seq = m_listSeq] { if (seq == m_listSeq) currentView()->verticalScrollBar()->setValue(at); });
    if (int(f.entries.size()) >= kMostFound && !again) tell(QStringLiteral("These are the first %1. Type more of the name to find fewer.").arg(core::fmt::count(kMostFound)));
    updateButtons();
    updateStatusLine();
    if (!again) takeKeys();
    emit listed();
}

void ServerPage::setShowHidden(bool on)
{
    m_s.serverShowHidden = on;
    m_sort->setShowHidden(on);
    m_columns->setShowHidden(on);
    if (m_hiddenAct && m_hiddenAct->isChecked() != on) {
        const QSignalBlocker b(m_hiddenAct);
        m_hiddenAct->setChecked(on);
    }
    saveSettingsSoon();
    updateStatusLine();
}

void ServerPage::setPreviewShown(bool on)
{
    (m_s.filesCommandRow ? m_s.serverPreview : m_s.filesQuietDetails) = on;   // each look has its own
    fitPanes();
    saveSettingsSoon();
    m_previewPath.clear();
    if (on) schedulePreview();
}

void ServerPage::schedulePreview()
{
    if (previewShown() && !m_sample) m_previewTimer.start();
}

// The item chosen, in the pane: at once what the listing says, then what a look at the server adds (its owner, what's
// inside, a video's length, a text's start), and last a folder's size, which can take a while. That work runs over the
// second connection, and stops when another item is chosen.
void ServerPage::loadPreview()
{
    const int seq = ++m_previewSeq;
    *m_previewNow = seq;
    if (!m_conn->isOpen()) return;
    const QList<RemoteEntry> sel = selectedEntries();
    const bool trash = m_view == View::Trash;
    if (sel.size() != 1) {
        m_previewPath.clear();
        if (sel.isEmpty()) {
            m_preview->showMessage(trash ? QStringLiteral("Items in the Trash: Restore puts them back where they were.") : QStringLiteral("Choose a file to see it here."));
        } else {
            qint64 bytes = 0;
            int dirs = 0;
            for (const RemoteEntry& e : sel) {
                bytes += e.isDir || e.broken ? 0 : e.size;
                dirs += e.isDir;
            }
            const int single = int(sel.size()) - dirs;
            QStringList what;
            if (dirs > 0) what << core::fmt::countOf(dirs, QStringLiteral("folder"), QStringLiteral("folders"));
            if (single > 0) what << QStringLiteral("%1 (%2)").arg(core::fmt::countOf(single, QStringLiteral("file"), QStringLiteral("files")), core::fmt::size(bytes));
            m_preview->showMessage(dirs > 0 ? QStringLiteral("Properties (Alt+Enter) counts what is in the folders.") : QString(),
                                   QStringLiteral("%1 Chosen").arg(core::fmt::countOf(sel.size(), QStringLiteral("Item"), QStringLiteral("Items"))), what.join(QStringLiteral(", ")));
            if (!trash) m_preview->offerDownload();
        }
        emit previewReady();
        return;
    }
    const RemoteEntry e = sel.first();
    const files::Kind kind = files::kindOf(e);
    const QString path = trash ? QString() : pathOf(e);
    const bool again = !path.isEmpty() && path == m_previewPath;
    m_previewPath = path;
    RemotePreview::Facts facts;
    QStringList chips{files::kindWord(e)};
    if (!e.isDir || trash) {
        chips << core::fmt::size(e.size);
        facts << qMakePair(QStringLiteral("Size"), core::fmt::size(e.size));
    }
    if (e.modified.isValid()) facts << qMakePair(trash ? QStringLiteral("Deleted") : QStringLiteral("Modified"), core::fmt::moment(e.modified));
    if (trash) {
        const QList<remote::TrashItem> t = selectedTrash();
        if (!t.isEmpty()) facts << qMakePair(QStringLiteral("Was In"), core::parentRemote(t.first().originalPath));
    } else {
        facts << qMakePair(QStringLiteral("Where"), core::parentRemote(path));
    }
    const bool played = !trash && !e.isDir && !e.broken && (kind == files::Kind::Video || kind == files::Kind::Music);
    if (!again || m_preview->shownName() != baseName(e.name)) {
        m_preview->showItem(e, baseName(e.name), chips, facts);
        if (played) m_preview->showPlayed(core::media::shortName(baseName(e.name)), playedLine(e, 0), m_thumbs->has(path));
    }
    m_preview->setCommands(!trash);
    m_media->ask(played ? mediaFile(e) : MediaProbe::File());
    if (played) showInside();
    if (path.isEmpty()) {
        emit previewReady();
        return;
    }
    if (const QPixmap pm = m_thumbs->picture(path, Thumbs::kLargest); !pm.isNull()) m_preview->setImage(pm);
    const bool text = !e.isDir && (files::isText(e.name) || (e.size > 0 && e.size <= 4096 && QFileInfo(e.name).suffix().isEmpty()));
    struct P {
        remote::Details about;
        QList<RemoteEntry> inside;
        bool listed = false;
        QByteArray text;
    };
    SshConnection* line = m_thumbs->line() ? m_thumbs->line() : m_conn;
    QPointer<ServerPage> self(this);
    auto now = m_previewNow;
    line->run<P>([path, e, text, now, seq](core::SshSession& s) {
        P p;
        const auto stale = [now, seq] { return now->load() != seq; };
        if (stale()) return p;
        QByteArray out;
        int code = 0;
        QString err;
        s.look(remote::detailsCommand(path), &out, nullptr, &code, &err, stale);
        p.about = remote::parseDetails(QString::fromUtf8(out));
        if (stale()) return p;
        if (e.isDir) p.listed = s.list(path, &p.inside, &err);
        else if (text) s.readStart(path, 64 * 1024, &p.text, &err);
        return p;
    }, [self, seq, e, path, line = QPointer<SshConnection>(line), now](const P& p) {
        if (!self || seq != self->m_previewSeq) return;   // another item was chosen meanwhile
        RemotePreview* pane = self->m_preview;
        if (!p.about.owner.isEmpty())
            pane->addFacts({qMakePair(QStringLiteral("Owner"), p.about.owner + (!self->lockedWhy().isEmpty() ? QString() : p.about.writable ? QStringLiteral(", can be changed") : QStringLiteral(", can't be changed by you")))});
        if (!p.text.isEmpty() && !p.text.contains('\0')) pane->setText(QString::fromUtf8(p.text));
        if (p.listed) {
            // Hidden items are counted as such, as in the list's own line at the bottom.
            QList<RemoteEntry> in = p.inside;
            const qsizetype hidden = self->m_s.serverShowHidden ? 0 : in.removeIf([](const RemoteEntry& x) { return x.name.startsWith(QLatin1Char('.')); });
            int dirs = 0;
            for (const RemoteEntry& x : in) dirs += x.isDir;
            const int count = int(in.size());
            QStringList says;
            if (count - dirs > 0 || dirs == 0) says << core::fmt::countOf(count - dirs, QStringLiteral("file"), QStringLiteral("files"));
            if (dirs > 0) says << core::fmt::countOf(dirs, QStringLiteral("folder"), QStringLiteral("folders"));
            if (hidden > 0) says << QStringLiteral("%1 hidden").arg(core::fmt::count(hidden));
            pane->addFacts({qMakePair(QStringLiteral("Inside"), says.join(QStringLiteral(", ")))}, 0);
            // The folders, then the largest files: the film before its texts.
            std::sort(in.begin(), in.end(), [](const RemoteEntry& a, const RemoteEntry& b) {
                if (a.isDir != b.isDir) return a.isDir;
                if (!a.isDir && a.size != b.size) return a.size > b.size;
                return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
            });
            constexpr int kShown = 8;
            pane->setInside(in.mid(0, kShown), qMax(0, count - kShown));
        }
        emit self->previewReady();
        if (!e.isDir || e.isLink || !line || !line->isOpen()) return;      // (a link is no folder of its own: 0 B)
        // How much is in the folder, all the way down.
        line->run<QString>([path, now, seq](core::SshSession& s) {
            if (now->load() != seq) return QString();
            QByteArray out;
            int code = 0;
            QString err;
            s.look(remote::stoppable(remote::folderSizeCommand(path, 15)), &out, nullptr, &code, &err, [now, seq] { return now->load() != seq; });
            return QString::fromUtf8(out);
        }, [self, seq](const QString& out) {
            qint64 bytes = 0;
            if (!self || seq != self->m_previewSeq || !remote::parseFolderSize(out, &bytes)) return;
            self->m_preview->addFacts({qMakePair(QStringLiteral("Size"), core::fmt::size(bytes))}, 1);
            self->m_preview->addChip(core::fmt::size(bytes));
            emit self->previewReady();
        });
    });
}

// "11 items, 1 chosen, 1.4 GB".
void ServerPage::updateStatusLine()
{
    if (!m_conn->isOpen() && !m_sample) return;
    int shown = 0, hidden = 0, all = 0;
    qint64 bytes = 0;
    for (int r = 0; r < m_sort->rowCount(); ++r) {
        const RemoteEntry* e = m_model->at(m_sort->mapToSource(m_sort->index(r, 0)).row());
        if (!e) continue;
        ++shown;
        bytes += e->isDir || e->broken ? 0 : e->size;   // (a broken link's own few letters aren't shown as its size either)
    }
    for (const RemoteEntry& e : m_model->entries()) {
        const bool h = baseName(e.name).startsWith(QLatin1Char('.'));
        hidden += h;
        all += !h || m_s.serverShowHidden;
    }
    const QList<RemoteEntry> sel = selectedEntries();
    QStringList parts;
    if (m_view == View::Search)
        parts << QStringLiteral("%1 found for “%2” below %3").arg(core::fmt::count(shown), m_searchText, m_path);
    else if (m_view == View::Trash) parts << QStringLiteral("Trash: %1").arg(items(shown));
    else if (shown < all) parts << QStringLiteral("%1 of %2").arg(core::fmt::count(shown), items(all));   // the search box holds some back
    else parts << items(shown);
    if (!sel.isEmpty()) {
        bytes = 0;
        int dirs = 0;
        for (const RemoteEntry& e : sel) {
            bytes += e.isDir ? 0 : e.size;
            dirs += e.isDir;
        }
        parts << QStringLiteral("%1 chosen").arg(core::fmt::count(sel.size()));
        if (bytes > 0) parts << core::fmt::size(bytes) + (dirs > 0 ? QStringLiteral(" in files") : QString());
    } else {
        if (bytes > 0) parts << core::fmt::size(bytes);
        if (hidden > 0 && !m_s.serverShowHidden && m_view != View::Trash) parts << QStringLiteral("%1 hidden (Ctrl+H)").arg(core::fmt::count(hidden));
    }
    // What is typed finds names of this folder only.
    const bool here = m_view == View::Folder && !m_filter->text().trimmed().isEmpty() && sel.isEmpty();
    m_summary->setText(parts.join(QStringLiteral(", ")) + (here ? QStringLiteral(". Enter looks in the folders below, too.") : QString()));
}

// ---------------------------------------------------------------------------------------------------------------
// README pictures

// A stand-in for a film's poster: its name on a colored card.
static QImage samplePoster(const QString& title, const QString& year, QColor color)
{
    QImage img(600, 852, QImage::Format_RGB32);
    QPainter p(&img);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    QLinearGradient g(0, 0, 130, 852);
    g.setColorAt(0, color.lighter(112));
    g.setColorAt(0.5, color);
    g.setColorAt(1, color.darker(330));
    p.fillRect(img.rect(), g);
    p.setPen(QColor(0xf4, 0xef, 0xe4));
    QFont f(QStringLiteral("Georgia"));
    f.setPixelSize(76);
    f.setBold(true);
    p.setFont(f);
    const QRect text = img.rect().adjusted(42, 0, -30, -106);
    p.drawText(text, Qt::AlignLeft | Qt::AlignBottom | Qt::TextWordWrap, title);
    f.setPixelSize(50);
    f.setBold(false);
    p.setFont(f);
    p.drawText(img.rect().adjusted(42, 0, -30, -36), Qt::AlignLeft | Qt::AlignBottom, year);
    return img;
}

void ServerPage::showSampleForScreenshot()
{
    m_path = QStringLiteral("/srv/media/Movies");
    m_home = QStringLiteral("/home/jellyfin");
    m_trashCount = 3;
    if (core::SshProfile* p = editableProfile()) {
        p->pinned = {m_path, QStringLiteral("/srv/media/TV"), QStringLiteral("/srv/Downloads")};
        p->recent.clear();
        m_recentShown.clear();
    }
    m_sample = true;
    const QDateTime now = QDateTime::currentDateTime();
    QList<RemoteEntry> e;
    auto add = [&](const QString& name, bool dir, qint64 size, int daysAgo) {
        RemoteEntry x;
        x.name = name;
        x.isDir = dir;
        x.size = size;
        x.modified = QDateTime(now.date().addDays(-daysAgo), QTime(2, 1).addSecs(daysAgo * 1931));
        e << x;
    };
    const struct { const char* name; const char* year; int days; QRgb color; } films[] = {
        {"Charade", "1963", 0, 0x7a2f3d}, {"Metropolis", "1927", 1, 0x8a6a2e}, {"Night of the Living Dead", "1968", 8, 0x4b5563},
        {"Nosferatu", "1922", 10, 0x2f5558}, {"Sintel", "2010", 10, 0x9a4a24}, {"Tears of Steel", "2012", 15, 0x2c5a8c},
        {"The General", "1926", 23, 0x6b5b45}, {"His Girl Friday", "1940", 42, 0x5e3878}, {"Big Buck Bunny", "2008", 47, 0x4b7a38}};
    for (const auto& f : films) {
        const QString title = QString::fromLatin1(f.name), year = QString::fromLatin1(f.year);
        const QString name = QStringLiteral("%1 (%2)").arg(title, year);
        add(name, true, 0, f.days);
        m_thumbs->give(core::joinRemote(m_path, name), samplePoster(title, year, QColor(f.color)));
    }
    add(QStringLiteral("Trailer Reel.mkv"), false, 1503238553, 1);
    add(QStringLiteral("folder.jpg"), false, 241337, 1);
    add(QStringLiteral("Collection.nfo"), false, 1843, 1);
    m_model->setFolder(m_path);
    m_model->setEntries(e, true);
    giveSampleMedia();
    m_pathBar->setPath(m_path);
    m_freeBytes = 1530LL * 1024 * 1024 * 1024;
    m_diskTotal = 3726LL * 1024 * 1024 * 1024;
    const auto drive = [](const char* mount, double total, double free) {
        core::facts::Drive d;
        d.mount = QString::fromLatin1(mount);
        d.total = qint64(total * 1024 * 1024 * 1024);
        d.free = qint64(free * 1024 * 1024 * 1024);
        return d;
    };
    m_drives = {drive("/", 218, 127), drive("/srv/backup", 9 * 1024, 2.6 * 1024), drive("/srv/media", 3726, 1530)};
    m_statusLines = QStringLiteral("Connected to Media Server\nMedia drive: 1.5 TB free of 3.6 TB (59% used) on /srv/media\nJellyfin: running in Docker (Up 2 weeks)\nServer: up 2 weeks, 1 day");
    m_tabChanging = true;
    m_tabs << Tab{QStringLiteral("/srv/media/TV"), {}, false};
    m_tabBar->add(QStringLiteral("TV"), QStringLiteral("/srv/media/TV"));
    m_tabBar->setCurrent(0);
    m_tabChanging = false;
    nameTab();
    setFileView(usualView(), false);
    if (m_fileView == FileView::Columns) {
        const auto folder = [&](const QString& path, const QStringList& names) {
            QList<RemoteEntry> l;
            for (const QString& n : names) {
                RemoteEntry x;
                x.name = n;
                x.isDir = true;
                l << x;
            }
            m_columns->setListing(path, l);
        };
        folder(QStringLiteral("/"), {QStringLiteral("etc"), QStringLiteral("home"), QStringLiteral("srv"), QStringLiteral("var")});
        folder(QStringLiteral("/srv"), {QStringLiteral("backup"), QStringLiteral("Downloads"), QStringLiteral("media")});
        folder(QStringLiteral("/srv/media"), {QStringLiteral("Movies"), QStringLiteral("Music"), QStringLiteral("TV"), QStringLiteral("YouTube")});
    }
    shapeTiles();
    m_emptyText->hide();
    fillPlaces();
    updateButtons();
    // One film chosen (two in the quiet look, for its bar), with its details.
    const QString film = QStringLiteral("Night of the Living Dead (1968)");
    selectNames(m_s.filesCommandRow ? QStringList{film} : QStringList{film, QStringLiteral("Sintel (2010)")}, false);
    m_previewTimer.stop();
    const auto item = [](const QString& name, qint64 size) {
        RemoteEntry x;
        x.name = name;
        x.size = size;
        return x;
    };
    RemoteEntry chosen;
    chosen.name = film;
    chosen.isDir = true;
    m_previewPath = core::joinRemote(m_path, film);
    m_preview->showItem(chosen, film, {QStringLiteral("Folder"), QStringLiteral("7.8 GB")},
                        {{QStringLiteral("Inside"), QStringLiteral("4 files, 1 folder")}, {QStringLiteral("Size"), QStringLiteral("7.8 GB")},
                         {QStringLiteral("Modified"), core::fmt::moment(e.at(2).modified)}, {QStringLiteral("Where"), m_path},
                         {QStringLiteral("Owner"), QStringLiteral("jellyfin, can be changed")}});
    m_preview->setCommands(true);
    m_preview->setImage(m_thumbs->picture(m_previewPath, Thumbs::kLargest));
    m_preview->setInside({item(QStringLiteral("Night of the Living Dead.mkv"), 8375186227), item(QStringLiteral("poster.jpg"), 419840), item(QStringLiteral("movie.nfo"), 3072)}, 0);
    updateStatusLine();
    lookAtChosen();
    log(QStringLiteral("Connected to Media Server."));
    untell();
    // Something on its way, so the bar at the bottom shows how that looks.
    FileJobs::Job job;
    job.what = QStringLiteral("Uploading Big Buck Bunny (2008)");
    job.icon = QStringLiteral("upload");
    job.running = true;
    job.total = 9900000000;
    job.done = 6336000000;
    job.speed = 88000000;
    m_strip->showSample(job);
    emit statusChanged();
}

// ---------------------------------------------------------------------------------------------------------------
// Places

void ServerPage::fillPlaces()
{
    const QSignalBlocker b(m_places);
    const int scrolled = m_places->verticalScrollBar()->value();
    m_places->forgetTarget();
    m_places->clear();
    const core::SshProfile* p = currentProfile();
    const bool open = m_conn->isOpen() || m_sample;
    auto heading = [this](const QString& text) {
        auto* it = new QListWidgetItem(text);
        it->setFlags(Qt::NoItemFlags);
        it->setData(PlacesList::HeadingRole, true);
        m_places->addItem(it);
    };
    auto place = [this](const QString& text, const QString& data, const QString& icon, const QString& tip, bool on = true, const QString& count = {}) {
        auto* it = new QListWidgetItem(text);
        it->setData(PlacesList::PlaceRole, data);
        it->setData(PlacesList::IconRole, icon);
        it->setData(PlacesList::CountRole, count);
        it->setToolTip(tip);
        if (!on) it->setFlags(Qt::NoItemFlags);
        m_places->addItem(it);
    };
    const QString notYet = !p ? QStringLiteral("Add a server first.") : !open ? QStringLiteral("Connect to the server first.") : QString();
    heading(QStringLiteral("Places"));
    place(QStringLiteral("Home"), QStringLiteral("home:"), QStringLiteral("home"), !notYet.isEmpty() ? notYet : m_home, open && !m_home.isEmpty());
    place(QStringLiteral("Trash"), QStringLiteral("trash:"), QStringLiteral("trash"),
          !notYet.isEmpty() ? notYet : QStringLiteral("What was moved to the Trash: Restore puts it back."), open,
          open && m_trashCount > 0 ? core::fmt::count(m_trashCount) : QString());
    if (open && !m_drives.isEmpty()) {   // the ones the server has now
        heading(QStringLiteral("Drives"));
        for (const core::facts::Drive& d : std::as_const(m_drives)) {
            place(d.title(), d.mount, QStringLiteral("drive"),
                  QStringLiteral("%1\n%2 free of %3").arg(d.mount, core::fmt::size(d.free), core::fmt::size(d.total)), true, core::fmt::size(d.free) + QStringLiteral(" free"));
            m_places->item(m_places->count() - 1)->setData(PlacesList::UsedRole, d.used());
        }
    }
    QStringList media = p ? p->mediaPaths() : QStringList();
    const QStringList allMedia = media;
    media.removeIf([this, p](const QString& f) {
        return p->pinned.contains(f) || std::any_of(m_drives.cbegin(), m_drives.cend(), [&f](const core::facts::Drive& d) { return d.mount == f; });
    });
    if (!media.isEmpty()) {
        heading(QStringLiteral("Media Folders"));
        for (const core::MediaFolder& m : p->media())
            if (media.contains(m.path))
                place(core::mediafolders::title(m.path, allMedia), m.path, QStringLiteral("video"),
                      !notYet.isEmpty() ? notYet : QStringLiteral("%1\nHolds: %2").arg(m.path, core::mediafolders::holdsText(m.holds)), open);
    }
    if (p && !p->pinned.isEmpty()) {
        heading(QStringLiteral("Pinned"));
        for (const QString& f : p->pinned) place(baseName(f).isEmpty() ? f : baseName(f), f, QStringLiteral("folder"), f, open);
    }
    // Recent: in the order it had when the server was connected, new folders on top. Not what's listed above already.
    QStringList recent = p ? (open ? m_recentShown : p->recent) : QStringList();
    recent.removeIf([this, p, &allMedia](const QString& f) {
        return p->pinned.contains(f) || allMedia.contains(f) || f == m_home || std::any_of(m_drives.cbegin(), m_drives.cend(), [&f](const core::facts::Drive& d) { return d.mount == f; });
    });
    if (!recent.isEmpty()) {
        heading(QStringLiteral("Recent"));
        for (const QString& f : std::as_const(recent)) place(baseName(f).isEmpty() ? f : baseName(f), f, QStringLiteral("clock"), f, open);
    }
    // Two places of the same name are told apart by the folder each is in.
    QHash<QString, int> times;
    for (int i = 0; i < m_places->count(); ++i) ++times[m_places->item(i)->text()];
    for (int i = 0; i < m_places->count(); ++i) {
        QListWidgetItem* it = m_places->item(i);
        const QString d = it->data(PlacesList::PlaceRole).toString();
        if (times.value(it->text()) > 1 && d.startsWith(QLatin1Char('/')) && !it->data(PlacesList::UsedRole).isValid()) it->setData(PlacesList::AboveRole, folderName(core::parentRemote(d)));
    }
    markPlace();
    m_places->verticalScrollBar()->setValue(scrolled);
}

void ServerPage::markPlace()
{
    const QSignalBlocker b(m_places);
    const bool keys = m_places->hasFocus();   // (then the arrow keys go on from where they are)
    if (!keys) m_places->setCurrentItem(nullptr);
    m_places->clearSelection();
    markHere(nullptr);
    if (!m_conn->isOpen() && !m_sample) return;
    const core::SshProfile* p = currentProfile();
    // The one that was clicked, while its folder is the one shown (a folder can be listed twice: a pinned drive).
    // Otherwise pinned before the general ones: that's the one the user made.
    QStringList want;
    if (m_view == View::Trash) want << QStringLiteral("trash:");
    else {
        if (m_placeChosen == QLatin1String("home:") ? m_path == m_home : m_placeChosen == m_path) want << m_placeChosen;
        else m_placeChosen.clear();
        if (p && p->pinned.contains(m_path)) want << m_path;
        if (m_path == m_home) want << QStringLiteral("home:");
        want << m_path;
    }
    for (const QString& w : std::as_const(want))
        for (int i = 0; i < m_places->count(); ++i) {
            QListWidgetItem* it = m_places->item(i);
            if (it->data(PlacesList::PlaceRole).toString() != w || !(it->flags() & Qt::ItemIsSelectable)) continue;
            if (!keys) m_places->setCurrentItem(it, QItemSelectionModel::ClearAndSelect);
            markHere(it);
            return;
        }
}

void ServerPage::markHere(QListWidgetItem* here)
{
    for (int i = 0; i < m_places->count(); ++i) {
        QListWidgetItem* it = m_places->item(i);
        if (it->data(PlacesList::HereRole).toBool() != (it == here)) it->setData(PlacesList::HereRole, it == here);
    }
}

void ServerPage::openPlace(const QString& d)
{
    if (!m_conn->isOpen() || blocked()) return;
    m_placeChosen = d;
    m_wantKeys = true;
    for (int i = 0; i < m_places->count(); ++i)   // seen at once (and put right if it can't be opened)
        if (m_places->item(i)->data(PlacesList::PlaceRole).toString() == d) {
            markHere(m_places->item(i));
            break;
        }
    if (d == QLatin1String("home:")) openFolder(m_home);
    else if (d == QLatin1String("trash:")) openTrash();
    else if (d.startsWith(QLatin1Char('/'))) openFolder(d);
}

void ServerPage::placesMenu(const QPoint& pos)
{
    QListWidgetItem* it = m_places->itemAt(pos);
    if (!it) return;
    const QString d = it->data(PlacesList::PlaceRole).toString();
    core::SshProfile* p = editableProfile();
    if (!p || d.isEmpty() || !(it->flags() & Qt::ItemIsEnabled)) return;
    const bool drive = it->data(PlacesList::UsedRole).isValid();
    PopMenu m(this);
    m.add(QStringLiteral("folder"), QStringLiteral("Open"), [this, d] { openPlace(d); });   // (never the row: the list may be filled again meanwhile)
    const QString folder = d == QLatin1String("home:") ? m_home : d;
    if (folder.startsWith(QLatin1Char('/'))) m.add(QStringLiteral("tab"), QStringLiteral("Open in New Tab"), [this, folder] { newTab(folder, true); });
    if (d == QLatin1String("trash:"))
        menus::setAvailable(m.add(QStringLiteral("trash"), QStringLiteral("Empty Trash…"), [this] { emptyTrashFromPlaces(); }, {}, true), m_trashCount != 0 && lockedWhy().isEmpty(),
                            lockedWhy().isEmpty() ? QStringLiteral("The Trash is empty.") : lockedWhy());
    if (p->pinned.contains(d)) m.add(QStringLiteral("pin"), QStringLiteral("Unpin from Places"), [this, d] { pinFolder(d, false); });
    else if (d.startsWith(QLatin1Char('/')) && d != QLatin1String("/")) m.add(QStringLiteral("pin"), QStringLiteral("Pin to Places"), [this, d] { pinFolder(d, true); });
    if (!drive && p->recent.contains(d) && !p->pinned.contains(d))
        m.add(QStringLiteral("close"), QStringLiteral("Remove from Recent"), [this, d] {
            if (core::SshProfile* q = editableProfile()) q->recent.removeAll(d);
            m_recentShown.removeAll(d);
            saveSettingsSoon();
            fillPlaces();
        });
    if (folder.startsWith(QLatin1Char('/'))) {
        m.addSeparator();
        m.add(QStringLiteral("link"), QStringLiteral("Copy Path"), [this, folder] {
            QApplication::clipboard()->setText(folder);
            tell(QStringLiteral("Copied the path."), QStringLiteral("ok"));
        });
        m.add(QStringLiteral("console"), QStringLiteral("Open Console Here"), [this, folder] {
            if (const core::SshProfile* q = currentProfile()) emit openConsole(*q, folder);
        });
    }
    m.exec(m_places->viewport()->mapToGlobal(pos));
}

void ServerPage::pinFolder(const QString& path, bool pin)
{
    core::SshProfile* p = editableProfile();
    if (!p || path.isEmpty()) return;
    p->pinned.removeAll(path);
    if (pin) p->pinned << path;
    saveSettingsSoon();
    fillPlaces();
}

void ServerPage::rememberRecent(const QString& path)
{
    core::SshProfile* p = editableProfile();
    if (!p || path.isEmpty() || path == m_home || path == QLatin1String("/")) return;
    if (std::any_of(m_drives.cbegin(), m_drives.cend(), [&path](const core::facts::Drive& d) { return d.mount == path; })) return;   // it stands under Drives
    // Saved: the latest first. Shown: a folder that's listed stays where it is (the user, 2026-12-29: "I wish it
    // wouldn't change its position in recent when I click on one of the ones that's already in recent"); a new one goes
    // on top, and the one not opened for the longest time goes.
    const bool listed = m_recentShown.contains(path);
    if (listed && !p->recent.isEmpty() && p->recent.first() == path) return;
    p->recent.removeAll(path);
    p->recent.prepend(path);
    while (p->recent.size() > 8) m_recentShown.removeAll(p->recent.takeLast());
    if (!listed) m_recentShown.prepend(path);
    saveSettingsSoon();
    if (!listed) fillPlaces();
}

void ServerPage::lookAtDrives()
{
    if (!m_conn->isOpen() || m_drivesAsked || blocked()) return;
    m_drivesAsked = true;
    m_conn->run<QString>([](core::SshSession& s) {
        QByteArray out;
        QString e;
        s.look(core::facts::drivesCommand(), &out, nullptr, nullptr, &e);
        return QString::fromUtf8(out);
    }, [this, server = m_conn->profile().name](const QString& out) {
        if (!m_conn->isOpen() || m_conn->profile().name != server) return;
        m_drivesAsked = false;
        const QList<core::facts::Drive> now = core::facts::parseDrives(out);
        if (now.isEmpty()) return;   // no answer: what was there stays
        const auto same = [](const core::facts::Drive& a, const core::facts::Drive& b) { return a.mount == b.mount && a.total == b.total && a.free == b.free; };
        if (std::equal(now.cbegin(), now.cend(), m_drives.cbegin(), m_drives.cend(), same)) return;
        m_drives = now;
        fillPlaces();
    });
}
