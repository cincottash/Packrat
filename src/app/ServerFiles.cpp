// The Files page's work: clipboard, copy and move on the server, drag and drop, transfers to and from this PC (folders
// too), the Trash, archives, Properties, bulk rename, the details pane, Places and Undo.
#include "ServerPage.h"

#include "Asks.h"
#include "BulkRenameDialog.h"
#include "FileDialogs.h"
#include "FileIcons.h"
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

#include <QApplication>
#include <QDateTime>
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
#include <QMessageBox>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QScrollBar>
#include <QStandardPaths>
#include <QUrl>

using core::RemoteEntry;
namespace remote = core::remote;
namespace files = core::files;

namespace {
QString baseName(const QString& path) { return path.section(QLatin1Char('/'), -1); }
QString items(qsizetype n) { return core::fmt::countOf(n, QStringLiteral("item"), QStringLiteral("items")); }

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

// The server's own words ("mv: cannot move ...: Permission denied") as a sentence; what isn't known stays as it is.
QString plainWhy(const QString& raw)
{
    static const QRegularExpression taken(QStringLiteral("something named (.+) is there now")), user(QStringLiteral("invalid (user|group): .([^:\u2018\u2019']+)"));
    if (const auto m = taken.match(raw); m.hasMatch()) return QStringLiteral("There is already something named %1 there.").arg(m.captured(1));
    if (const auto m = user.match(raw); m.hasMatch()) return QStringLiteral("There is no %1 %2 on this server.").arg(m.captured(1), m.captured(2));
    const std::pair<const char*, const char*> known[] = {
        {"nothing can be taken out of", "This user may not take anything out of that folder."},
        {"Permission denied", "This user has no right to do that on the server."},
        {"Operation not permitted", "Only root may do that on the server: run it with sudo in the Console."},
        {"No space left", "The drive is full."},
        {"Read-only file system", "The drive can only be read."},
        {"No such file", "It isn't there any more."},
        {"File name too long", "The name is too long."},
        {"Directory not empty", "The folder isn't empty."},
        {"cannot overwrite existing file", "There is already something with that name."},
        {"cannot create", "It couldn't be made there."},
    };
    for (const auto& [has, say] : known)
        if (raw.contains(QLatin1String(has), Qt::CaseInsensitive)) return QString::fromLatin1(say);
    return raw;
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
// Jobs on the server

QList<Page::Doing> ServerPage::doing() const
{
    if (!m_transferring) return {};
    return {{QStringLiteral("Files"), m_workText->text(), m_progress->maximum() > 0 ? m_progress->value() / 1000.0 : -1, m_workSpeed}};
}

void ServerPage::workStarted(const QString& what, const QString& icon, bool known)
{
    m_transferring = true;
    m_workTime.start();
    m_workMark = m_workMarkAt = 0;
    m_workSpeed = 0;
    m_workIcon->setPixmap(icons::pixmap(icon, icons::colorOf(files::Kind::Folder, palette()), 15, devicePixelRatioF()));
    m_workText->setText(what);
    m_progress->setRange(0, known ? 1000 : 0);   // 0 to 0: busy, how long isn't known
    m_progress->setValue(0);
    m_workFacts->clear();
    for (QWidget* w : QList<QWidget*>{m_workIcon, m_workText, m_progress, m_workFacts, m_stopBtn}) w->show();
    log(what + QStringLiteral("…"));
    m_note->clear();   // the bar says it
    updateButtons();
}

void ServerPage::workAt(qint64 done, qint64 total)
{
    if (!m_transferring || total <= 0) return;
    m_progress->setValue(int(done * 1000 / total));
    const qint64 now = m_workTime.elapsed();
    if (now - m_workMarkAt >= 700) {   // the speed of the last moments, evened out
        const double speed = (done - m_workMark) * 1000.0 / (now - m_workMarkAt);
        m_workSpeed = m_workSpeed > 0 ? m_workSpeed * 0.7 + speed * 0.3 : speed;
        m_workMark = done;
        m_workMarkAt = now;
    }
    QStringList facts{QStringLiteral("%1 %").arg(done * 100 / total)};
    if (m_workSpeed > 0) {
        facts << core::fmt::speed(m_workSpeed);
        if (now > 2500 && done < total) facts << QStringLiteral("%1 left").arg(core::fmt::timeLeft(qint64((total - done) / m_workSpeed)));
    }
    m_workFacts->setText(facts.join(QStringLiteral(", ")));
}

void ServerPage::workEnded()
{
    m_transferring = false;
    for (QWidget* w : QList<QWidget*>{m_workIcon, m_workText, m_progress, m_workFacts, m_stopBtn}) w->hide();
    m_progress->setRange(0, 1000);
    updateButtons();
    updateStatusLine();
}

std::function<void(qint64, qint64)> ServerPage::meter()
{
    QPointer<ServerPage> self(this);
    auto last = std::make_shared<QElapsedTimer>();
    return [self, last](qint64 done, qint64 total) {
        if (last->isValid() && last->elapsed() < 120 && done < total) return;
        last->start();
        QMetaObject::invokeMethod(qApp, [self, done, total] { if (self) self->workAt(done, total); }, Qt::QueuedConnection);
    };
}

void ServerPage::runJob(const Job& job, std::function<void(int, const QString&, const QString&)> done)
{
    if (!m_conn->isOpen()) {
        if (done) done(-1, QString(), QStringLiteral("Not connected."));
        return;
    }
    workStarted(job.what, job.what.startsWith(QLatin1String("Searching")) ? QStringLiteral("search") : job.what.contains(QLatin1String("Trash")) ? QStringLiteral("trash") : QStringLiteral("copy"), false);
    auto stop = m_conn->stopFlag();
    m_conn->clearStop();
    struct R {
        int code = -1;
        QString out, err, error;
    };
    const QString cmd = remote::stoppable(job.command);
    QPointer<ServerPage> self(this);
    m_conn->run<R>([cmd, stop](core::SshSession& s) {
        R r;
        QByteArray o, e;
        s.exec(cmd, &o, &e, &r.code, &r.error, [stop] { return stop->load(); });
        r.out = QString::fromUtf8(o);
        r.err = QString::fromUtf8(e);
        return r;
    }, [self, job, done](const R& r) {
        if (!self) return;
        ServerPage* p = self;
        p->workEnded();
        if (r.code != 0) {
            const bool stopped = r.error == QLatin1String("Stopped.");
            QString why = firstLine(r.err);
            if (why.isEmpty()) why = firstLine(r.error);
            why = why.isEmpty() ? QStringLiteral("The server gave no reason (exit code %1).").arg(r.code) : plainWhy(why);
            QStringList failed;
            for (const QString& f : failedLines(r.out)) failed << (f.contains(QLatin1Char('/')) ? baseName(f) : f);
            if (stopped) p->log(QStringLiteral("%1: stopped.").arg(job.what));
            else if (failed.isEmpty()) p->problem(QStringLiteral("%1 didn't work. %2").arg(job.what, why));
            else p->problem(QStringLiteral("%1 didn't work for %2%3. %4").arg(job.what, failed.mid(0, 3).join(QStringLiteral(", ")),
                                                                          failed.size() > 3 ? QStringLiteral(" and %1 more").arg(core::fmt::count(failed.size() - 3)) : QString(), why));
        }
        if (done) done(r.code, r.out, r.err);
        emit p->jobDone(r.code == 0);
    });
}

void ServerPage::listNames(const QString& folder, std::function<void(bool, const QStringList&)> done)
{
    struct L {
        bool ok = false;
        QStringList names;
    };
    m_conn->run<L>([folder](core::SshSession& s) {
        L l;
        QList<RemoteEntry> e;
        QString err;
        l.ok = s.list(folder, &e, &err);
        for (const RemoteEntry& x : e) l.names << x.name;
        return l;
    }, [done](const L& l) { done(l.ok, l.names); });
}

ServerPage::Conflict ServerPage::askConflict(int count, const QString& folder, bool canMerge)
{
    if (m_testConflict != Conflict::Ask) return m_testConflict;
    QMessageBox box(QMessageBox::Question, QStringLiteral("Already There"),
                    count == 1 ? QStringLiteral("An item of the same name is already in %1.").arg(folder)
                               : QStringLiteral("%1 of the same names are already in %2.").arg(items(count), folder),
                    QMessageBox::NoButton, this);
    box.setInformativeText(canMerge ? QStringLiteral("Replace: files are written over, folders are merged (what's in both is replaced). "
                                                     "Keep Both: the new ones get \"(2)\" in their names. Skip: those stay as they are.")
                                    : QStringLiteral("Keep Both: the new ones get \"(2)\" in their names. Skip: those stay as they are."));
    QPushButton* replace = canMerge ? box.addButton(QStringLiteral("Replace"), QMessageBox::DestructiveRole) : nullptr;
    QPushButton* both = box.addButton(QStringLiteral("Keep Both"), QMessageBox::AcceptRole);
    QPushButton* skip = box.addButton(QStringLiteral("Skip"), QMessageBox::ActionRole);
    box.addButton(QStringLiteral("Cancel"), QMessageBox::RejectRole);
    box.setDefaultButton(both);
    box.exec();
    if (replace && box.clickedButton() == replace) return Conflict::Replace;
    if (box.clickedButton() == both) return Conflict::KeepBoth;
    if (box.clickedButton() == skip) return Conflict::Skip;
    return Conflict::Cancel;
}

// ---------------------------------------------------------------------------------------------------------------
// Copy, cut, paste, duplicate, drag and drop inside the server

void ServerPage::copySelection(bool cut)
{
    const QList<RemoteEntry> sel = selectedEntries();
    if (sel.isEmpty() || m_view == View::Trash) return;
    m_clip = Clip();
    m_clip.cut = cut;
    m_clip.server = currentProfile() ? currentProfile()->name : QString();
    for (const RemoteEntry& e : sel) {
        m_clip.paths << pathOf(e);
        if (e.isDir) m_clipDirs << pathOf(e);
    }
    m_model->setCut(cut ? QSet<QString>(m_clip.paths.cbegin(), m_clip.paths.cend()) : QSet<QString>());
    updateButtons();   // Paste works now
    log(QStringLiteral("%1 %2: Paste (Ctrl+V) puts them in the folder you open.").arg(cut ? QStringLiteral("Cut") : QStringLiteral("Copied"), items(sel.size())));
}

void ServerPage::paste(const QString& intoFolder)
{
    if (m_clip.paths.isEmpty() || m_view == View::Trash) return;
    if (currentProfile() && m_clip.server != currentProfile()->name) {
        log(QStringLiteral("The items cut or copied are on %1: open that server to paste them.").arg(m_clip.server));
        return;
    }
    const bool cut = m_clip.cut;
    transferItems(m_clip.paths, intoFolder.isEmpty() ? m_path : intoFolder, cut);
    if (cut) {   // a cut is pasted once
        m_clip = Clip();
        m_model->setCut({});
        updateButtons();
    }
}

void ServerPage::duplicateSelection()
{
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

void ServerPage::transferItems(const QStringList& sources, const QString& destFolder, bool move)
{
    if (sources.isEmpty() || destFolder.isEmpty()) return;
    for (const QString& s : sources) {
        // Never a folder into itself (or into one of its own folders).
        if (destFolder == s || destFolder.startsWith(s + QLatin1Char('/'))) {
            problem(QStringLiteral("The folder %1 can't go into itself.").arg(baseName(s)));
            return;
        }
    }
    const QSet<QString> dirs = m_clipDirs;
    QPointer<ServerPage> self(this);
    listNames(destFolder, [self, sources, destFolder, move, dirs](bool ok, const QStringList& names) {
        if (!self) return;
        ServerPage* p = self;
        if (!ok) {
            p->problem(QStringLiteral("Can't open %1.").arg(destFolder));
            return;
        }
        QStringList taken = names;
        QList<QPair<QString, QString>> pairs;
        QSet<QString> replacing;   // targets that were there already (Replace): never undone, see below
        QSet<QString> given;       // the names handed out here
        int clashes = 0;
        for (const QString& s : sources)
            if (core::parentRemote(s) != destFolder && names.contains(baseName(s))) ++clashes;
        Conflict answer = Conflict::KeepBoth;
        if (clashes > 0) answer = p->askConflict(clashes, destFolder, true);
        if (answer == Conflict::Cancel) return;
        for (const QString& s : sources) {
            const QString name = baseName(s);
            const bool sameFolder = core::parentRemote(s) == destFolder;
            if (sameFolder && move) continue;   // already there
            const bool there = !sameFolder && names.contains(name);
            if (there && answer == Conflict::Skip) continue;
            // Several of the same name (from a search): only the first one gets it, the others stand beside it.
            const bool again = given.contains(name);
            QString n = name;
            if (sameFolder) n = remote::freeName(name, taken, dirs.contains(s), true);   // a copy into its own folder: "Name (Copy)"
            else if (again || (there && answer == Conflict::KeepBoth)) n = remote::freeName(name, taken, dirs.contains(s), false);
            const QString to = core::joinRemote(destFolder, n);
            if (there && n == name) replacing << to;
            taken << n;
            given << n;
            pairs << qMakePair(s, to);
        }
        if (pairs.isEmpty()) {
            p->log(QStringLiteral("Nothing to %1.").arg(move ? QStringLiteral("move") : QStringLiteral("copy")));
            return;
        }
        const QString what = QStringLiteral("%1 %2 to %3").arg(move ? QStringLiteral("Moving") : QStringLiteral("Copying"), items(pairs.size()), destFolder);
        p->runJob({what, move ? remote::movePairsCommand(pairs, replacing) : remote::copyPairsCommand(pairs, replacing)},
                  [self, pairs, move, what, replacing](int code, const QString& out, const QString&) {
                      if (!self) return;
                      ServerPage* q = self;
                      const QStringList failed = failedLines(out);
                      // Undo never takes in what was there before: a target that was replaced (a folder merged
                      // into one of the same name) isn't moved back or sent to the Trash, since it holds files that
                      // were there first.
                      QList<QPair<QString, QString>> done;
                      for (const auto& pr : pairs)
                          if (!failed.contains(pr.first) && !replacing.contains(pr.second)) done << pr;
                      if (!replacing.isEmpty())
                          q->log(QStringLiteral("Undo isn't offered for the %1 that replaced others (what was there before would go with them).")
                                     .arg(items(replacing.size())));
                      if (!done.isEmpty())
                          q->m_undo << UndoStep{move ? UndoStep::Move : UndoStep::Copy, done, {},
                                                QStringLiteral("%1 of %2").arg(move ? QStringLiteral("Move") : QStringLiteral("Copy"), items(done.size()))};
                      if (code == 0) q->log(QStringLiteral("%1: done.").arg(what));
                      QStringList now;
                      for (const auto& pr : pairs)
                          if (!failed.contains(pr.first)) now << pr.second;
                      q->m_selectAfter = namesIn(q->m_path, now);
                      q->showAgain();
                  });
    });
}

void ServerPage::dropOnFolder(const QMimeData* data, Qt::DropAction action, const QString& folder)
{
    if (!m_conn->isOpen() || m_transferring || folder.isEmpty()) return;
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

void ServerPage::uploadFiles()
{
    if (!m_conn->isOpen() || m_view != View::Folder) return;
    const QString to = m_path;   // (as it is now: the page goes on while the dialog is open)
    const QStringList files = QFileDialog::getOpenFileNames(this, QStringLiteral("Upload Files to %1").arg(to), QDir::homePath(),
                                                            QString(), nullptr, filedialogs::options());
    if (!files.isEmpty()) uploadLocal(files, to);
}

void ServerPage::uploadFolder()
{
    if (!m_conn->isOpen() || m_view != View::Folder) return;
    const QString to = m_path;
    const QString folder = QFileDialog::getExistingDirectory(this, QStringLiteral("Upload a Folder to %1").arg(to), QDir::homePath(),
                                                             filedialogs::options(QFileDialog::ShowDirsOnly));
    if (!folder.isEmpty()) uploadLocal({folder}, to);
}

void ServerPage::uploadLocal(const QStringList& localPaths, const QString& destFolder)
{
    if (localPaths.isEmpty() || !m_conn->isOpen()) return;
    QPointer<ServerPage> self(this);
    listNames(destFolder, [self, localPaths, destFolder](bool ok, const QStringList& names) {
        if (!self) return;
        ServerPage* p = self;
        if (!ok) {
            p->problem(QStringLiteral("Can't open %1.").arg(destFolder));
            return;
        }
        int clashes = 0;
        for (const QString& l : localPaths) clashes += names.contains(QFileInfo(l).fileName());
        Conflict answer = Conflict::KeepBoth;
        if (clashes > 0) answer = p->askConflict(clashes, destFolder, true);
        if (answer == Conflict::Cancel) return;
        // The plan: folders to make, files to send (each to "<target>.yta-part", then moved into place at the end, so
        // a half-sent file never has the real name).
        QStringList folders, tops;
        QList<QPair<QString, QString>> files;
        qint64 total = 0;
        QStringList taken = names;
        bool replaced = false;
        QSet<QString> given;  // the names handed out here
        QSet<QString> over;   // the files that may be replaced; for the others something may have come meanwhile
        for (const QString& l : localPaths) {
            const QFileInfo fi(l);
            QString name = fi.fileName();
            bool replacing = false;
            const bool there = names.contains(name);
            if (there && answer == Conflict::Skip) continue;
            if (given.contains(name) || (there && answer == Conflict::KeepBoth)) name = remote::freeName(name, taken, fi.isDir(), false);
            else if (there) replaced = replacing = true;
            taken << name;
            given << name;
            const QString target = core::joinRemote(destFolder, name);
            tops << target;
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
        if (tops.isEmpty()) return;
        auto stop = p->m_conn->stopFlag();
        p->m_conn->clearStop();
        p->workStarted(QStringLiteral("Uploading %1 (%2)").arg(tops.size() == 1 ? baseName(tops.first()) : items(tops.size()), core::fmt::size(total)), QStringLiteral("upload"), total > 0);
        p->m_conn->run<QStringList>([folders, files, over, total, stop, tell = p->meter()](core::SshSession& s) {
            QStringList errors;
            for (const QString& f : folders) {
                QString err;
                if (!s.makeFolder(f, &err)) errors << QStringLiteral("%1: %2").arg(f, err);
            }
            qint64 before = 0;
            QList<QPair<QString, QString>> finish;
            for (const auto& [local, to] : files) {
                if (*stop) break;
                QString err;
                const qint64 size = QFileInfo(local).size();
                const QString part = core::SshSession::uploadPart(local, to);
                const bool ok = s.upload(local, part, [&](qint64 d, qint64) {
                    tell(before + d, total);
                    return !*stop;
                }, &err);
                if (ok) finish << qMakePair(part, to);
                else errors << QStringLiteral("%1: %2").arg(QFileInfo(local).fileName(), err);
                before += size;
            }
            if (!finish.isEmpty()) {
                QByteArray out, err;
                int code = 0;
                QString e;
                s.exec(remote::movePairsCommand(finish, over), &out, &err, &code, &e);
                for (const QString& f : failedLines(QString::fromUtf8(out)))
                    errors << QStringLiteral("%1: couldn't get its real name (something with that name may have come meanwhile). It's complete.").arg(f);
            }
            if (*stop) errors << QStringLiteral("Stopped: the rest wasn't sent.");
            return errors;
        }, [self, tops, replaced](const QStringList& errors) {
            if (!self) return;
            ServerPage* q = self;
            q->workEnded();
            q->log(errors.isEmpty() ? QStringLiteral("Uploaded %1.").arg(items(tops.size()))
                                    : QStringLiteral("Uploaded, with problems:"));
            for (const QString& e : errors) q->log(QStringLiteral("  ") + e);
            if (errors.isEmpty() && !replaced) q->m_undo << UndoStep{UndoStep::Created, {}, tops, QStringLiteral("Upload of %1").arg(items(tops.size()))};
            q->m_selectAfter = namesIn(q->m_path, tops);
            q->showAgain();
            emit q->jobDone(errors.isEmpty());
        });
    });
}

void ServerPage::downloadSelected()
{
    QSet<QString> dirs;
    const QStringList paths = chosenPaths(&dirs);
    if (paths.isEmpty() || !m_conn->isOpen()) {
        log(QStringLiteral("Choose files or folders to download first."));
        return;
    }
    const QString to = QFileDialog::getExistingDirectory(this, QStringLiteral("Download To"), QDir::homePath(),
                                                         filedialogs::options(QFileDialog::ShowDirsOnly));
    if (to.isEmpty()) return;
    downloadTo(paths, dirs, to, [](const QStringList&, const QStringList&) {});
}

void ServerPage::downloadTo(const QStringList& remotes, const QSet<QString>& dirs, const QString& localFolder,
                            std::function<void(const QStringList&, const QStringList&)> done, bool quiet)
{
    if (remotes.isEmpty() || !m_conn->isOpen()) {
        done({}, {QStringLiteral("Nothing to download.")});
        return;
    }
    auto stop = m_conn->stopFlag();
    m_conn->clearStop();
    const QString what = remotes.size() == 1 ? baseName(remotes.first()) : items(remotes.size());
    workStarted(quiet ? QStringLiteral("Downloading %1 for the Drop").arg(what) : QStringLiteral("Downloading %1 to %2").arg(what, QDir::toNativeSeparators(localFolder)),
                QStringLiteral("download"), true);
    struct R {
        QStringList tops, errors;
    };
    QPointer<ServerPage> self(this);
    m_conn->run<R>([remotes, dirs, localFolder, stop, tell = meter()](core::SshSession& s) {
        R r;
        // The plan: every file below the folders (one find on the server), local names that are free.
        QList<QPair<QString, QString>> files;
        QList<qint64> sizes;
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
            if (!s.exec(QStringLiteral("cd -- %1 && find . -mindepth 1 -printf '%y\\t%s\\t%P\\0'").arg(core::shellQuote(rp)), &out, &said, &code, &err) || code != 0)
                r.errors << QStringLiteral("%1 couldn't be read whole: %2").arg(baseName(rp), !err.isEmpty() ? err : QString::fromUtf8(said).trimmed().section(QLatin1Char('\n'), -1));
            QDir().mkpath(local);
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
                    QDir().mkpath(localPath);
                    placed.insert(rel, localPath);
                } else {
                    files << qMakePair(core::joinRemote(rp, rel), localPath);
                    sizes << f.at(1).toLongLong();
                    total += f.at(1).toLongLong();
                }
            }
        }
        qint64 before = 0;
        for (int i = 0; i < files.size() && !*stop; ++i) {
            QString err;
            QDir().mkpath(QFileInfo(files.at(i).second).absolutePath());
            const bool ok = s.download(files.at(i).first, files.at(i).second, [&](qint64 d, qint64) {
                tell(before + d, total);
                return !*stop;
            }, &err);
            if (!ok) r.errors << QStringLiteral("%1: %2").arg(baseName(files.at(i).first), err);
            before += sizes.at(i);
        }
        if (*stop) r.errors << QStringLiteral("Stopped: the rest wasn't downloaded.");
        return r;
    }, [self, done, quiet, localFolder](const R& r) {
        if (!self) return;
        ServerPage* p = self;
        p->workEnded();
        if (!quiet || !r.errors.isEmpty()) {
            p->log(r.errors.isEmpty() ? QStringLiteral("Downloaded %1 to %2.").arg(items(r.tops.size()), QDir::toNativeSeparators(localFolder))
                                      : QStringLiteral("Downloaded, with problems:"));
            for (const QString& e : r.errors) p->log(QStringLiteral("  ") + e);
        }
        done(r.tops, r.errors);
        emit p->jobDone(r.errors.isEmpty());
    });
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
    trashPaths(chosenPaths());
}

void ServerPage::trashPaths(const QStringList& paths)
{
    if (paths.isEmpty() || !m_conn->isOpen()) return;
    runJob({QStringLiteral("Moving %1 to the Trash").arg(items(paths.size())), remote::trashCommand(paths)},
           [this, paths](int, const QString& out, const QString&) {
               const QStringList failed = failedLines(out);
               QStringList moved;
               for (const QString& p : paths)
                   if (!failed.contains(p)) moved << p;
               if (!moved.isEmpty()) {
                   m_undo << UndoStep{UndoStep::Trash, {}, moved, QStringLiteral("Move to the Trash of %1").arg(items(moved.size()))};
                   log(QStringLiteral("Moved %1 to the Trash (Undo, Ctrl+Z, puts them back; so does Restore in Places > Trash).").arg(items(moved.size())));
               }
               showAgain();
               countTrash();
           });
}

void ServerPage::deleteSelectedForever()
{
    const QList<RemoteEntry> sel = selectedEntries();
    if (sel.isEmpty() || !m_conn->isOpen()) return;
    // What goes, now: the page goes on while the question is open, and may show another folder at its end.
    const bool inTrash = m_view == View::Trash;
    const QList<remote::TrashItem> trashed = selectedTrash();
    const QStringList paths = chosenPaths();
    QSet<QString> dirs;
    int folders = 0;
    for (const RemoteEntry& e : sel) {
        if (!e.isDir || e.isLink) continue;
        ++folders;
        if (!inTrash) dirs << pathOf(e);
    }
    QMessageBox box(QMessageBox::Warning, QStringLiteral("Delete Permanently"),
                    sel.size() == 1 ? QStringLiteral("Delete %1%2 for good?").arg(folders ? QStringLiteral("the folder ") : QString(), baseName(sel.first().name))
                                    : QStringLiteral("Delete these %1 for good?").arg(items(sel.size())),
                    QMessageBox::NoButton, this);
    box.setInformativeText((folders == 0 ? QString() : folders == 1 ? QStringLiteral("Everything in the folder goes with it. ") : QStringLiteral("Everything in the folders goes with them. ")) +
                           QStringLiteral("This can't be undone."));
    QPushButton* yes = box.addButton(QStringLiteral("Delete Permanently"), QMessageBox::DestructiveRole);
    box.setDefaultButton(box.addButton(QStringLiteral("Cancel"), QMessageBox::RejectRole));   // Enter deletes nothing
    box.exec();
    if (box.clickedButton() != yes) return;
    if (inTrash) {
        runJob({QStringLiteral("Deleting %1 from the Trash").arg(items(trashed.size())), remote::deleteFromTrashCommand(trashed)},
               [this](int, const QString&, const QString&) { openTrash(); });
        return;
    }
    m_conn->run<QStringList>([paths, dirs](core::SshSession& s) {
        QStringList errors;
        for (const QString& p : paths) {
            QString err;
            const bool ok = dirs.contains(p) ? s.removeTree(p, &err) : s.removeFile(p, &err);
            if (!ok) errors << QStringLiteral("%1: %2").arg(baseName(p), err);
        }
        return errors;
    }, [this, paths](const QStringList& errors) {
        if (errors.size() < paths.size()) log(QStringLiteral("Deleted %1 for good.").arg(items(paths.size() - errors.size())));
        for (const QString& e : errors) problem(QStringLiteral("Couldn't delete %1").arg(e));
        showAgain();
    });
}

void ServerPage::openTrash(const QString& from)
{
    if (!m_conn->isOpen()) return;
    const int seq = ++m_listSeq;   // a folder still being read isn't shown any more
    m_conn->run<QString>([](core::SshSession& s) {
        QByteArray out;
        int code = 0;
        QString err;
        s.exec(remote::trashListCommand(), &out, nullptr, &code, &err);
        return QString::fromUtf8(out);
    }, [this, seq, from](const QString& out) {
        if (seq == m_listSeq) showTrash(remote::parseTrashList(out), from);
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
        s.exec(remote::trashCountCommand(), &out, nullptr, &code, &err);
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
    {
        const QSignalBlocker b(m_filter);
        m_filter->clear();
        m_sort->setFilterText(QString());
    }
    m_model->setKindHeader(QStringLiteral("Was In"), QStringLiteral("Deleted"));
    m_model->setFolder(QString());
    m_model->setEntries(entries, false, where);
    m_pathBar->setPlace(QStringLiteral("Trash"), QStringLiteral("trash"));
    nameTab();
    fillPlaces();
    shapeTiles();
    setEmptyText(QStringLiteral("The Trash Is Empty"), list.isEmpty());
    m_previewPath.clear();
    m_preview->showMessage(QStringLiteral("Items in the Trash: Restore puts them back where they were."));
    updateButtons();
    updateStatusLine();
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
    const QList<remote::TrashItem> t = selectedTrash();
    if (t.isEmpty()) return;
    runJob({QStringLiteral("Restoring %1").arg(items(t.size())), remote::restoreCommand(t)}, [this](int code, const QString& out, const QString&) {
        for (const QString& l : out.split(QLatin1Char('\n')))
            if (l.startsWith(QLatin1String("EXISTS\t")))
                log(QStringLiteral("Not restored: %1 is there again (rename or move that one first).").arg(l.mid(7)));
        if (code == 0) log(QStringLiteral("Restored."));
        openTrash();
    });
}

// From Places: its items are looked up first, so the question says how many go.
void ServerPage::emptyTrashFromPlaces()
{
    if (m_view == View::Trash) {
        emptyTrash();
        return;
    }
    if (!m_conn->isOpen() || m_transferring) return;
    auto once = std::make_shared<QMetaObject::Connection>();
    *once = connect(this, &ServerPage::listed, this, [this, once] {
        QObject::disconnect(*once);
        if (m_view == View::Trash) emptyTrash();
    });
    openTrash();
}

void ServerPage::emptyTrash()
{
    const QList<remote::TrashItem> all = m_trashItems;   // those the question names, no other
    if (all.isEmpty()) return;
    QMessageBox box(QMessageBox::Warning, QStringLiteral("Empty Trash"),
                    all.size() == 1 ? QStringLiteral("Delete the item in the Trash for good?") : QStringLiteral("Delete all %1 in the Trash for good?").arg(items(all.size())),
                    QMessageBox::NoButton, this);
    box.setInformativeText(QStringLiteral("This can't be undone."));
    QPushButton* yes = box.addButton(QStringLiteral("Empty Trash"), QMessageBox::DestructiveRole);
    box.setDefaultButton(box.addButton(QStringLiteral("Cancel"), QMessageBox::RejectRole));   // Enter deletes nothing
    box.exec();
    if (box.clickedButton() != yes) return;
    runJob({QStringLiteral("Emptying the Trash"), remote::deleteFromTrashCommand(all)}, [this](int, const QString&, const QString&) { openTrash(); });
}

// ---------------------------------------------------------------------------------------------------------------
// Undo

QString ServerPage::undoText() const { return m_undo.isEmpty() ? QString() : m_undo.last().text; }

void ServerPage::undo()
{
    if (m_undo.isEmpty() || !m_conn->isOpen() || m_transferring) return;
    const UndoStep step = m_undo.takeLast();
    auto refresh = [this, step](int code, const QString&, const QString&) {
        log(code == 0 ? QStringLiteral("Undone: %1.").arg(step.text) : QStringLiteral("Undo of %1 didn't fully work (see above).").arg(step.text));
        showAgain();
    };
    switch (step.kind) {
    case UndoStep::Rename:
    case UndoStep::Move: {
        QList<QPair<QString, QString>> back;
        for (auto it = step.pairs.crbegin(); it != step.pairs.crend(); ++it) back << qMakePair(it->second, it->first);
        // Never over something that's at the old place now: that one is left, and the log says so.
        runJob({QStringLiteral("Undoing %1").arg(step.text), remote::movePairsCommand(back)}, refresh);
        break;
    }
    case UndoStep::Copy: {   // the copies go to the Trash (never deleted outright)
        QStringList made;
        for (const auto& pr : step.pairs) made << pr.second;
        runJob({QStringLiteral("Undoing %1").arg(step.text), remote::trashCommand(made)}, refresh);
        break;
    }
    case UndoStep::Created:
        runJob({QStringLiteral("Undoing %1").arg(step.text), remote::trashCommand(step.paths)}, refresh);
        break;
    case UndoStep::Trash:
        // Back from the Trash: the newest Trash item of each path.
        m_conn->run<QString>([](core::SshSession& s) {
            QByteArray out;
            int code = 0;
            QString err;
            s.exec(remote::trashListCommand(), &out, nullptr, &code, &err);
            return QString::fromUtf8(out);
        }, [this, step, refresh](const QString& out) {
            QHash<QString, remote::TrashItem> newest;
            for (const remote::TrashItem& t : remote::parseTrashList(out))
                if (step.paths.contains(t.originalPath) && (!newest.contains(t.originalPath) || newest.value(t.originalPath).deleted <= t.deleted))
                    newest.insert(t.originalPath, t);
            if (newest.isEmpty()) {
                log(QStringLiteral("Undo: the items aren't in the Trash any more."));
                return;
            }
            runJob({QStringLiteral("Undoing %1").arg(step.text), remote::restoreCommand(newest.values())}, refresh);
        });
        break;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Rename, new, Properties

void ServerPage::renameSelection()
{
    const QList<RemoteEntry> sel = selectedEntries();
    if (sel.isEmpty() || !m_conn->isOpen() || m_view == View::Trash || m_transferring) return;
    QList<QPair<QString, QString>> pairs;
    if (sel.size() == 1) {
        const QString from = pathOf(sel.first());
        asks::Name ask;
        ask.title = QStringLiteral("Rename");
        ask.label = QStringLiteral("New Name");
        ask.start = baseName(from);
        ask.okText = QStringLiteral("Rename");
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
    if (pairs.isEmpty()) return;
    // A new name that's another chosen item's old one (a swap, a shift of numbers): through temporary names first.
    QSet<QString> olds;
    for (const auto& pr : pairs) olds << pr.first;
    bool chain = false;
    for (const auto& pr : pairs) chain = chain || (olds.contains(pr.second) && pr.second != pr.first);
    QList<QPair<QString, QString>> steps;
    if (chain) {
        QList<QPair<QString, QString>> second;
        for (int i = 0; i < pairs.size(); ++i) {
            const QString tmp = pairs.at(i).first + QStringLiteral(".yta-rename-%1").arg(i);
            steps << qMakePair(pairs.at(i).first, tmp);
            second << qMakePair(tmp, pairs.at(i).second);
        }
        steps += second;
    } else {
        steps = pairs;
    }
    // A name that's taken is never written over (the dialog checks this too).
    runJob({QStringLiteral("Renaming %1").arg(items(pairs.size())), remote::movePairsCommand(steps)}, [this, pairs](int code, const QString&, const QString&) {
        if (code == 0) m_undo << UndoStep{UndoStep::Rename, pairs, {}, pairs.size() == 1 ? QStringLiteral("Rename") : QStringLiteral("Rename of %1").arg(items(pairs.size()))};
        QStringList now;
        for (const auto& pr : pairs) now << (code == 0 ? pr.second : pr.first);
        m_selectAfter = namesIn(m_path, now);
        showAgain();
    });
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
    if (!name) return;
    const QString path = core::joinRemote(in, *name);
    m_conn->run<QString>([path](core::SshSession& s) {
        QString e;
        s.makeFolder(path, &e);
        return e;
    }, [this, path](const QString& e) {
        if (e.isEmpty()) log(QStringLiteral("Made %1.").arg(path));
        else problem(QStringLiteral("Couldn't make %1. %2").arg(path, plainWhy(e)));
        if (e.isEmpty()) m_undo << UndoStep{UndoStep::Created, {}, {path}, QStringLiteral("New Folder")};
        m_selectAfter = namesIn(m_path, {path});
        showAgain();
        emit jobDone(e.isEmpty());
    });
}

void ServerPage::newTextFile()
{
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
    if (!name) return;
    const QString path = core::joinRemote(in, *name);
    // set -C: never over a file that's there.
    runJob({QStringLiteral("Making %1").arg(*name), QStringLiteral("set -C; : > %1").arg(core::shellQuote(path))}, [this, path](int code, const QString&, const QString&) {
        if (code == 0) m_undo << UndoStep{UndoStep::Created, {}, {path}, QStringLiteral("New Text File")};
        m_selectAfter = namesIn(m_path, {path});
        showAgain();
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
        s.exec(remote::propsCommand(paths), &out, nullptr, &code, &err);
        return QString::fromUtf8(out);
    }, [dlg](const QString& out) {
        if (dlg) dlg->setProps(remote::parseProps(out));
    });
    // The changes are made while the window is open: what the server says against them is read where they were asked for.
    if (!inTrash)
        d.onSave([this, dlg, paths] {
            const remote::Rights rights = dlg->rights();
            const bool rec = dlg->recursive(), owner = dlg->ownerChanged();
            QStringList commands;
            if (!rights.isEmpty()) commands << remote::chmodCommand(paths, rights, rec);
            if (owner) commands << remote::chownCommand(paths, dlg->owner(), dlg->group(), rec);
            struct R {
                int code = -1;
                QByteArray err;
                QString error;
            };
            m_conn->run<R>([command = commands.join(QStringLiteral(" && "))](core::SshSession& s) {
                R r;
                s.exec(command, nullptr, &r.err, &r.code, &r.error);
                return r;
            }, [this, dlg, owner, rights, what = paths.size() == 1 ? baseName(paths.first()) : items(paths.size())](const R& r) {
                if (r.code == 0) {
                    log(owner && rights.isEmpty() ? QStringLiteral("Changed the owner of %1.").arg(what) : owner ? QStringLiteral("Changed the rights and the owner of %1.").arg(what)
                                                                                                             : QStringLiteral("Changed the rights of %1.").arg(what));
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
    const QList<RemoteEntry> sel = selectedEntries();
    if (sel.isEmpty() || !m_conn->isOpen() || m_view == View::Trash) return;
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
    const QString path = core::joinRemote(m_path, archive);
    runJob({QStringLiteral("Compressing %1 into %2").arg(items(names.size()), archive), remote::compressCommand(m_path, names, archive, kind)},
           [this, path](int code, const QString&, const QString&) {
               if (code == 0) {
                   m_undo << UndoStep{UndoStep::Created, {}, {path}, QStringLiteral("Compress")};
                   log(QStringLiteral("Made %1.").arg(path));
                   m_selectAfter = namesIn(m_path, {path});
               }
               showAgain();
           });
}

void ServerPage::extractSelection(bool intoOwnFolder)
{
    const QList<RemoteEntry> sel = selectedEntries();
    if (!m_conn->isOpen() || m_view == View::Trash) return;
    QStringList taken;
    for (const RemoteEntry& e : m_model->entries()) taken << e.name;
    QStringList parts, made;
    for (const RemoteEntry& e : sel) {
        if (e.isDir || !remote::isArchive(e.name)) continue;
        const QString archive = pathOf(e);
        QString dest = core::parentRemote(archive);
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
        log(QStringLiteral("Choose an archive (.zip, .tar.gz, .7z, .rar...) to extract."));
        return;
    }
    runJob({QStringLiteral("Extracting %1").arg(items(parts.size())), QStringLiteral("s=0; %1; exit $s").arg(parts.join(QStringLiteral("; ")))},
           [this, made](int code, const QString&, const QString&) {
               if (code == 0 && !made.isEmpty()) m_undo << UndoStep{UndoStep::Created, {}, made, QStringLiteral("Extract")};
               if (code == 0) log(QStringLiteral("Extracted (files already there were left as they were)."));
               m_selectAfter = namesIn(m_path, made);
               showAgain();
           });
}

// ---------------------------------------------------------------------------------------------------------------
// Search, hidden files, the details pane

void ServerPage::searchBelow(const QString& text)
{
    if (text.isEmpty() || !m_conn->isOpen() || m_view == View::Trash || m_transferring) return;
    const int limit = 2000;
    const QString folder = m_path;
    runJob({QStringLiteral("Searching %1 for \"%2\"").arg(folder, text), remote::searchCommand(folder, text, m_s.serverShowHidden, limit)},
           [this, text, folder, limit](int code, const QString& out, const QString&) {
               if (code != 0 && out.isEmpty()) return;
               const QList<remote::Found> found = remote::parseSearch(out);
               QList<RemoteEntry> entries;
               for (const remote::Found& f : found) {
                   RemoteEntry e;
                   e.name = f.relPath;
                   e.isDir = f.isDir;
                   e.isLink = f.isLink;
                   e.size = f.isDir ? 0 : f.size;
                   e.modified = f.modified;
                   entries << e;
               }
               ++m_listSeq;
               m_view = View::Search;
               m_searchText = text;
               m_path = folder;
               m_sort->setFilterText(QString());
               if (m_fileView == FileView::Columns) setFileView(FileView::Details, false);
               m_thumbs->look(folder, entries);
               m_model->setKindHeader(QStringLiteral("Type"));
               m_model->setFolder(folder);
               m_model->setEntries(entries, false);
               m_previewPath.clear();
               nameTab();
               shapeTiles();
               setEmptyText(QStringLiteral("Nothing Found"), entries.isEmpty());
               if (int(entries.size()) >= limit) log(QStringLiteral("Showing the first %1 found: type more of the name to narrow it.").arg(limit));
               updateButtons();
               updateStatusLine();
               emit listed();
           });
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
                bytes += e.isDir ? 0 : e.size;
                dirs += e.isDir;
            }
            m_preview->showMessage(QStringLiteral("%1 chosen\n%2%3").arg(items(sel.size()), core::fmt::size(bytes),
                                                                         dirs > 0 ? QStringLiteral(" in files (Properties counts the folders too)") : QString()));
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
    if (!again || m_preview->shownName() != baseName(e.name)) m_preview->showItem(e, baseName(e.name), chips, facts);
    m_preview->setCommands(!trash && !m_transferring);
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
        QByteArray text, media;
    };
    SshConnection* line = m_thumbs->line() ? m_thumbs->line() : m_conn;
    QPointer<ServerPage> self(this);
    auto now = m_previewNow;
    line->run<P>([path, e, kind, text, now, seq](core::SshSession& s) {
        P p;
        const auto stale = [now, seq] { return now->load() != seq; };
        if (stale()) return p;
        QByteArray out;
        int code = 0;
        QString err;
        s.exec(remote::detailsCommand(path), &out, nullptr, &code, &err, stale);
        p.about = remote::parseDetails(QString::fromUtf8(out));
        if (stale()) return p;
        if (e.isDir) p.listed = s.list(path, &p.inside, &err);
        else if (text) s.readStart(path, 64 * 1024, &p.text, &err);
        else if (kind == files::Kind::Video || kind == files::Kind::Music)
            // ffprobe when the server has it (Jellyfin's own is in its container: not reachable from here).
            s.exec(QStringLiteral("command -v ffprobe >/dev/null 2>&1 && timeout 20 ffprobe -v error -show_entries format=duration:stream=codec_type,codec_name,width,height "
                                  "-of default=nw=1 -- %1").arg(core::shellQuote(path)), &p.media, nullptr, &code, &err, stale);
        return p;
    }, [self, seq, e, path, line = QPointer<SshConnection>(line), now](const P& p) {
        if (!self || seq != self->m_previewSeq) return;   // another item was chosen meanwhile
        RemotePreview* pane = self->m_preview;
        if (!p.about.owner.isEmpty())
            pane->addFacts({qMakePair(QStringLiteral("Owner"), p.about.owner + (p.about.writable ? QStringLiteral(", can be changed") : QStringLiteral(", can't be changed by you")))});
        if (!p.text.isEmpty() && !p.text.contains('\0')) pane->setText(QString::fromUtf8(p.text));
        if (!p.media.isEmpty()) {
            const files::MediaFacts m = files::parseMedia(QString::fromUtf8(p.media));
            RemotePreview::Facts f;
            if (m.seconds > 0) f << qMakePair(QStringLiteral("Length"), core::fmt::length(m.seconds));
            if (!m.video.isEmpty()) f << qMakePair(QStringLiteral("Video"), m.video);
            if (!m.sound.isEmpty()) f << qMakePair(QStringLiteral("Sound"), m.sound);
            pane->addFacts(f, 1);
            if (!m.resolution.isEmpty()) pane->addChip(m.resolution);
        }
        if (p.listed) {
            QList<RemoteEntry> in = p.inside;
            int dirs = 0;
            for (const RemoteEntry& x : in) dirs += x.isDir;
            const int count = int(in.size());
            QStringList says;
            if (count - dirs > 0 || dirs == 0) says << core::fmt::countOf(count - dirs, QStringLiteral("file"), QStringLiteral("files"));
            if (dirs > 0) says << core::fmt::countOf(dirs, QStringLiteral("folder"), QStringLiteral("folders"));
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
        if (!e.isDir || !line || !line->isOpen()) return;
        // How much is in the folder, all the way down.
        line->run<QString>([path, now, seq](core::SshSession& s) {
            if (now->load() != seq) return QString();
            QByteArray out;
            int code = 0;
            QString err;
            s.exec(remote::stoppable(remote::folderSizeCommand(path, 15)), &out, nullptr, &code, &err, [now, seq] { return now->load() != seq; });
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
        bytes += e->isDir ? 0 : e->size;
    }
    for (const RemoteEntry& e : m_model->entries()) {
        const bool h = baseName(e.name).startsWith(QLatin1Char('.'));
        hidden += h;
        all += !h || m_s.serverShowHidden;
    }
    const QList<RemoteEntry> sel = selectedEntries();
    QStringList parts;
    if (m_view == View::Search)
        parts << QStringLiteral("%1 found for \"%2\" below %3").arg(core::fmt::count(shown), m_searchText, m_path);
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
    m_summary->setText(parts.join(QStringLiteral(", ")));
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
    m_statusLines = QStringLiteral("Connected to Media Server\nMedia drive: 1.5T free of 3.6T (59% used) on /srv/media\nJellyfin: running in Docker (Up 2 weeks)\nServer: up 2 weeks, 1 day");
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
    m_note->clear();
    m_toast->hide();
    // Something on its way, so the bar at the bottom shows how that looks.
    m_workIcon->setPixmap(icons::pixmap(QStringLiteral("upload"), icons::colorOf(files::Kind::Folder, palette()), 15, devicePixelRatioF()));
    m_workText->setText(QStringLiteral("Uploading Big Buck Bunny (2008)"));
    m_progress->setValue(640);
    m_workFacts->setText(QStringLiteral("64 %, 88 MB/s, ~40 s left"));
    for (QWidget* w : QList<QWidget*>{m_workIcon, m_workText, m_progress, m_workFacts, m_stopBtn}) w->show();
    m_stopBtn->setEnabled(true);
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
    if (p && !p->pinned.isEmpty()) {
        heading(QStringLiteral("Pinned"));
        for (const QString& f : p->pinned) place(baseName(f).isEmpty() ? f : baseName(f), f, QStringLiteral("folder"), f, open);
    }
    // Recent: in the order it had when the server was connected, new folders on top. Not what's listed above already.
    QStringList recent = p ? (open ? m_recentShown : p->recent) : QStringList();
    recent.removeIf([this, p](const QString& f) {
        return p->pinned.contains(f) || f == m_home || std::any_of(m_drives.cbegin(), m_drives.cend(), [&f](const core::facts::Drive& d) { return d.mount == f; });
    });
    if (!recent.isEmpty()) {
        heading(QStringLiteral("Recent"));
        for (const QString& f : std::as_const(recent)) place(baseName(f).isEmpty() ? f : baseName(f), f, QStringLiteral("clock"), f, open);
    }
    markPlace();
    m_places->verticalScrollBar()->setValue(scrolled);
}

void ServerPage::markPlace()
{
    const QSignalBlocker b(m_places);
    m_places->setCurrentItem(nullptr);
    m_places->clearSelection();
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
            m_places->setCurrentItem(it, QItemSelectionModel::ClearAndSelect);
            return;
        }
}

void ServerPage::openPlace(const QString& d)
{
    if (!m_conn->isOpen() || m_transferring) return;
    m_placeChosen = d;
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
    QMenu m(this);
    m.addAction(QStringLiteral("Open"), this, [this, d] { openPlace(d); });   // (never the row: the list may be filled again meanwhile)
    const QString folder = d == QLatin1String("home:") ? m_home : d;
    if (folder.startsWith(QLatin1Char('/'))) m.addAction(QStringLiteral("Open in New Tab"), this, [this, folder] { newTab(folder); });
    m.setToolTipsVisible(true);
    if (d == QLatin1String("trash:"))
        menus::setAvailable(m.addAction(QStringLiteral("Empty Trash…"), this, &ServerPage::emptyTrashFromPlaces), m_trashCount != 0, QStringLiteral("The Trash is empty."));
    if (p->pinned.contains(d)) m.addAction(QStringLiteral("Unpin"), this, [this, d] { pinFolder(d, false); });
    else if (d.startsWith(QLatin1Char('/')) && d != QLatin1String("/")) m.addAction(QStringLiteral("Pin"), this, [this, d] { pinFolder(d, true); });
    if (p->recent.contains(d) && !p->pinned.contains(d))
        m.addAction(QStringLiteral("Remove from Recent"), this, [this, d] {
            if (core::SshProfile* q = editableProfile()) q->recent.removeAll(d);
            m_recentShown.removeAll(d);
            saveSettingsSoon();
            fillPlaces();
        });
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
    if (!m_conn->isOpen() || m_drivesAsked || m_transferring) return;
    m_drivesAsked = true;
    m_conn->run<QString>([](core::SshSession& s) {
        QByteArray out;
        QString e;
        s.exec(core::facts::drivesCommand(), &out, nullptr, nullptr, &e);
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
