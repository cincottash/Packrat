// Media Inspection: what can be done about the findings. Each shows the whole list of what will change first; what goes away goes
// to the server's Trash, never further, and Undo puts it back.
#include "LibraryCheckPage.h"

#include "AppData.h"
#include "Asks.h"
#include "ConvertJobs.h"
#include "FilesChrome.h"
#include "Jobs.h"
#include "LibraryCheckConvert.h"
#include "LibraryCheckParts.h"
#include "LibraryCheckSubtitles.h"
#include "MatchDialog.h"
#include "PathCombo.h"
#include "Player.h"
#include "ReadOnly.h"
#include "RemoteFilm.h"
#include "SshConnection.h"
#include "core/Duplicates.h"
#include "core/Format.h"

#include <QAction>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCursor>
#include <QDialog>
#include <QDir>
#include <QGuiApplication>
#include <QKeySequence>
#include <QMenu>
#include <QPoint>
#include <QPointer>
#include <QPushButton>
#include <QSet>
#include <QStringList>

#include <algorithm>
#include <functional>
#include <utility>

using namespace core::check;
using namespace librarycheck;

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }
QString nameOf(const QString& path) { return path.section(QLatin1Char('/'), -1); }
// "notes.txt is in the Trash.", "3 are in the Trash."
QString files(qint64 n) { return core::fmt::countOf(n, q("file"), q("files")); }
QString howMany(int n, const QList<core::remote::TrashItem>& items, const QString& one, const QString& many)
{
    return QStringLiteral("%1 %2").arg(n == 1 && items.size() == 1 ? nameOf(items.first().originalPath) : files(n), n == 1 ? one : many);
}

// "/srv/media/Movies/Film (1950)" below "Movies" is "Movies/Film (1950)".
QString shownFolder(const QString& path, const QList<Folder>& folders)
{
    const QString in = path.section(QLatin1Char('/'), 0, -2);
    for (const Folder& f : folders)
        if (in == f.path || in.startsWith(f.path + QLatin1Char('/'))) return f.name + in.mid(f.path.size());
    return in;
}

}  // namespace

void LibraryCheckPage::doMain()
{
    if (m_place == Cards) return checkNow();
    if (m_place == Compare) return keepOne();
    if (!m_main->isEnabled() || m_main->isHidden()) return;
    const Findings l = chosen();
    switch (Kind(m_list)) {
    case Kind::Names: return l.size() == 1 && newName(l.first()).isEmpty() ? chooseMatch(l.first()) : rename(l);
    case Kind::Facts: return lookUp(l);
    case Kind::Twice: return copiesAway(copiesOf(l));
    case Kind::LeftOver: return trash(l);
    case Kind::Episodes:
        if (l.size() == 1) searchTorrents(l.first(), m_main);
        return;
    case Kind::Subtitles: return findSubtitles(l);
    case Kind::Heavy:
        if (std::all_of(l.cbegin(), l.cend(), [](const Finding& f) { return f.what.startsWith(q("Subtitles")); })) return findSubtitles(l);
        return convert(l);
    }
}

// The commands for the rows that are marked, also those behind the buttons.
void LibraryCheckPage::listMenu(const QPoint& at)
{
    const Findings l = list() ? list()->selected() : Findings();
    if (l.isEmpty()) return;
    const bool one = l.size() == 1;
    const Finding f = l.first();
    const QString locked = whyNot();
    auto* m = new PopMenu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    const auto off = [](QAction* a, const QString& why) {
        if (why.isEmpty()) return;
        a->setEnabled(false);
        a->setToolTip(why);
    };
    const QString alone = one ? QString() : q("Choose one of them alone.");
    if (m_list == kIgnored) {
        m->add(q("restore"), q("Stop Ignoring"), [this, l] { stopIgnoring(l); }, QKeySequence(Qt::Key_Delete));
        m->popup(at);
        return;
    }
    switch (Kind(m_list)) {
    case Kind::Names: {
        const bool can = std::any_of(l.cbegin(), l.cend(), [](const Finding& x) { return !newName(x).isEmpty(); });
        off(m->add(q("rename"), QStringLiteral("Rename…"), [this, l] { rename(l); }), !locked.isEmpty() ? locked : can ? QString() : q("Choose its match first."));
        off(m->add(q("search"), QStringLiteral("Choose Match…"), [this, f] { chooseMatch(f); }, QKeySequence(Qt::Key_Return)), alone);
        m->addSeparator();
        break;
    }
    case Kind::Facts:
        off(m->add(q("search"), QStringLiteral("Look Up Again…"), [this, l] { lookUp(l); }), !locked.isEmpty() ? locked : !noJellyfin().isEmpty() ? noJellyfin() : !m_jelly->isAdmin() ? q("Only an administrator of Jellyfin can do that.") : QString());
        m->addSeparator();
        break;
    case Kind::Twice: {
        const QList<LibraryChecker::Copies> these = copiesOf(l);
        const bool all = std::any_of(these.cbegin(), these.cend(), [](const LibraryChecker::Copies& c) { return c.away.size() >= c.of.versions.size(); });
        off(m->add(q("duplicate"), QStringLiteral("Compare…"), [this, f] { openCompare(f.id); }, QKeySequence(Qt::Key_Return)), these.size() > 1 ? q("Choose the copies of one title.") : QString());
        off(m->add(q("trash"), QStringLiteral("Move to Trash…"), [this, these] { copiesAway(these); }, QKeySequence(Qt::Key_Delete)), !locked.isEmpty() ? locked : all ? q("One copy of each title stays.") : f.cannot);
        m->addSeparator();
        break;
    }
    case Kind::LeftOver: {
        const bool can = std::any_of(l.cbegin(), l.cend(), [](const Finding& x) { return x.cannot.isEmpty(); });
        off(m->add(q("trash"), QStringLiteral("Move to Trash…"), [this, l] { trash(l); }, QKeySequence(Qt::Key_Delete)), !locked.isEmpty() ? locked : can ? QString() : f.cannot);
        m->addSeparator();
        break;
    }
    case Kind::Episodes:
        off(m->add(q("search"), QStringLiteral("Search Torrents…"), [this, f] { searchTorrents(f, nullptr); }), alone);
        m->addSeparator();
        break;
    case Kind::Subtitles:
        off(m->add(q("subtitles"), QStringLiteral("Find Subtitles…"), [this, l] { findSubtitles(l); }), !locked.isEmpty() ? locked : noSearch());
        m->addSeparator();
        break;
    case Kind::Heavy: {
        if (std::all_of(l.cbegin(), l.cend(), [](const Finding& x) { return x.what.startsWith(q("Subtitles")); })) {
            off(m->add(q("subtitles"), QStringLiteral("Find Subtitles…"), [this, l] { findSubtitles(l); }), !locked.isEmpty() ? locked : noSearch());
            m->addSeparator();
            break;
        }
        const bool can = std::any_of(l.cbegin(), l.cend(), [](const Finding& x) { return x.cannot.isEmpty() && !x.path.isEmpty(); });
        off(m->add(q("video"), QStringLiteral("Convert…"), [this, l] { convert(l); }), !locked.isEmpty() ? locked : can ? QString() : f.path.isEmpty() ? q("Only Jellyfin knows where it is.") : f.cannot);
        m->addSeparator();
        break;
    }
    }
    off(m->add(q("folder"), q("Show in Files"), [this, f] { emit fileWanted(m_checker->server(), f.path); }), !alone.isEmpty() ? alone : f.path.isEmpty() ? q("Only Jellyfin knows where it is.") : QString());
    off(m->add(q("jellyfin"), q("Open in Jellyfin"), [this, f] { openItem(f); }), !alone.isEmpty() ? alone : f.item.isEmpty() ? q("Jellyfin doesn't show it.") : noJellyfin());
    QStringList paths;
    for (const Finding& x : l)
        if (!x.path.isEmpty()) paths << x.path;
    off(m->add(q("link"), q("Copy Path"), [paths] { QGuiApplication::clipboard()->setText(paths.join(QLatin1Char('\n'))); }), paths.isEmpty() ? q("Only Jellyfin knows where it is.") : QString());
    m->addSeparator();
    off(m->add(q("minus"), q("Ignore"), [this, l] { ignore(l); }), m_checker->isBusy() ? locked : QString());
    m->popup(at);
}

void LibraryCheckPage::openMain(Finding f)
{
    if (m_list == kIgnored) return;
    switch (Kind(m_list)) {
    case Kind::Names: return chooseMatch(f);
    case Kind::Twice: return openCompare(f.id);
    case Kind::Facts:
    case Kind::Episodes:
        if (!f.item.isEmpty() && m_jelly && m_jelly->state() == JellyfinClient::Ready) return openItem(f);
        [[fallthrough]];
    default:
        if (!f.path.isEmpty()) emit fileWanted(m_checker->server(), f.path);
    }
}

void LibraryCheckPage::openItem(const Finding& f)
{
    core::jelly::Item i;                                  // only its id is needed: the Jellyfin page asks for the rest
    i.id = f.item;
    emit itemWanted(i);
}

// ---------------------------------------------------------------------------------------------------------------
// What came of it

void LibraryCheckPage::offerUndo(const QString& what, std::function<void()> undo)
{
    m_undoWhat = what;
    m_undo = std::move(undo);
}

void LibraryCheckPage::undo()
{
    if (!m_undo || m_checker->isBusy() || m_connecting) return;
    untell();
    const auto run = m_undo;                                             // (it forgets itself once it's done)
    run();
}

void LibraryCheckPage::told(const LibraryChecker::Outcome& o, const QString& text, const QString& what, std::function<void()> undo)
{
    noteLost(o.error);
    if (o.done > 0) m_asChecked = false;
    showTop();
    if (o.done == 0 && !o.error.isEmpty()) {
        m_wrong = m_place == Cards ? o.error : QString();
        fail(o.error);
        showBottom();
        return;
    }
    const QString words = (o.stopped ? q("Stopped. ") : QString()) + text;
    const QString tone = !o.error.isEmpty() || !o.stayed.isEmpty() ? q("warn") : q("ok");
    if (undo && o.done > 0) {
        offerUndo(what, std::move(undo));
        tell(words, tone, q("Undo"), [this] { this->undo(); });
    } else {
        tell(words, tone);
    }
}

void LibraryCheckPage::showStayed(const LibraryChecker::Outcome& o, const QString& title, const QString& about)
{
    if (o.stayed.isEmpty()) return;
    QList<Line> lines;
    for (const auto& [name, why] : o.stayed) lines << Line{name, {}, {}, why, {}, name + QLatin1Char('\n') + why};
    (new ListDialog(ListDialog::Stayed, title, q("Close"), about, lines, {}, m_s, this))->open();
}

// ---------------------------------------------------------------------------------------------------------------
// To the Trash

void LibraryCheckPage::trash(Findings l)
{
    l.removeIf([](const Finding& f) { return !f.cannot.isEmpty() || f.path.isEmpty(); });
    if (l.isEmpty() || !whyNot().isEmpty()) return;
    QList<Line> lines;
    qint64 size = 0;
    int inside = 0;
    for (const Finding& f : l) {
        size += qMax(qint64(0), f.size);
        Line line{f.name, f.folder, f.what, {}, f.size < 0 ? QStringLiteral("–") : core::fmt::size(f.size), f.path};
        if (f.isDir && f.count > 0 && !f.inside.isEmpty()) {
            inside += f.count;
            line.afterUnder = QStringLiteral("with %1").arg(files(f.count));
            line.tip += QStringLiteral("\nIn it: %1").arg(f.inside.join(q(", ")));
        }
        lines << line;
    }
    const int n = int(l.size());
    const QString count = core::fmt::count(n);
    auto* d = new ListDialog(ListDialog::Trash, n == 1 ? q("Move 1 to the Trash?") : QStringLiteral("Move %1 to the Trash?").arg(count), QStringLiteral("Move %1 to Trash").arg(count),
                             QStringLiteral("This is everything that will be moved to the Trash of %1. Undo puts it back, and so does the Trash on the Files page.").arg(m_checker->server()), lines,
                             QStringLiteral("%1 to the Trash%2%3  ·  nothing is deleted for good").arg(count, size > 0 ? QStringLiteral(", %1").arg(core::fmt::size(size)) : QString(), inside > 0 ? QStringLiteral("  ·  %1 in folders").arg(files(inside)) : QString()), m_s, this);
    connect(d, &QDialog::accepted, this, [this, l] {
        whenConnected([this, l] {
            m_checker->toTrash(l, [this](const LibraryChecker::Outcome& o) {
                told(o, o.done == 0 ? q("Nothing was moved.") : howMany(o.done, o.trashed, q("is in the Trash."), q("are in the Trash.")), q("Move to Trash"), [this, o] { undoTrash(o); });
                showStayed(o, o.stayed.size() == 1 ? q("1 Stayed Where It Is") : QStringLiteral("%1 Stayed Where They Are").arg(core::fmt::count(o.stayed.size())), q("Nothing happened to these. A new check shows them as they are now."));
            });
        });
    });
    d->open();
}

void LibraryCheckPage::undoTrash(const LibraryChecker::Outcome& o)
{
    whenConnected([this, o] {
        m_checker->restore(o, [this, o](const LibraryChecker::Outcome& r) {
            if (r.done > 0) m_undo = {};
            told(r, howMany(r.done, o.trashed, q("is back where it was."), q("are back where they were.")));
            showStayed(r, q("Some Are Still in the Trash"), q("These couldn't be put back. The Trash on the Files page has them."));
        });
    });
}

void LibraryCheckPage::keepOne()
{
    const Finding* f = m_compare->film();
    if (!f || !whyNot().isEmpty() || !m_main->isEnabled()) return;
    copiesAway({{*f, others(*f, m_compare->keep())}});
}

QList<LibraryChecker::Copies> LibraryCheckPage::copiesOf(const Findings& rows) const
{
    QList<LibraryChecker::Copies> l;
    const FindingsList* these = m_lists.value(int(Kind::Twice));
    if (!these) return l;
    for (const auto& [f, away] : these->model()->copiesOf(rows)) l << LibraryChecker::Copies{f, away};
    return l;
}

void LibraryCheckPage::copiesAway(QList<LibraryChecker::Copies> l)
{
    l.removeIf([](const LibraryChecker::Copies& c) { return c.away.isEmpty() || !c.of.cannot.isEmpty(); });
    if (l.isEmpty() || !whyNot().isEmpty()) return;
    for (const LibraryChecker::Copies& c : std::as_const(l))
        if (c.away.size() >= c.of.versions.size()) return tell(QStringLiteral("One copy of each title stays. Take one copy of “%1” out of the choice.").arg(withYear(c.of)), q("warn"));
    whenConnected([this, l] {
        m_checker->lookAtCopies(l, [this, l](const QString& error, const Removal& bare, const Removal& also) {
            if (!error.isEmpty()) {
                noteLost(error);
                return fail(error);
            }
            showCopies(l, bare, also);
        });
    });
}

void LibraryCheckPage::showCopies(const QList<LibraryChecker::Copies>& l, const Removal& bare, const Removal& also)
{
    if (also.go.isEmpty())
        return fail(also.linked > 0 ? q("These are the same files as those that stay, under a second name. Nothing would be freed, so nothing was moved.") : q("These files aren't there any more, or the ones that would stay aren't. Check again."));
    // The folders of a library can be on several drives and have the same name: then the whole path says which one it is.
    QSet<QString> names;
    for (const Folder& x : m_checker->report().folders) names.insert(x.name);
    const bool plain = names.size() < m_checker->report().folders.size() || std::any_of(l.cbegin(), l.cend(), [](const LibraryChecker::Copies& c) { return isShow(c.of); });
    const auto shown = [this, plain](const QString& path) { return plain ? path.section(QLatin1Char('/'), 0, -2) : shownFolder(path, m_checker->report().folders); };
    const auto lines = [shown](const Removal& r) {
        QList<Line> all;
        for (const Finding& f : r.go) {
            Line line{f.name, shown(f.path), f.what, {}, core::fmt::size(f.size), f.path};
            if (f.isDir) line.afterUnder = QStringLiteral("with %1").arg(files(f.count));
            all << line;
        }
        return all;
    };
    const auto count = [](const Removal& r) {
        int n = 0;
        for (const Finding& f : r.go) n += qMax(1, f.count);
        return n;
    };
    const auto title = [count](const Removal& r) { return r.go.isEmpty() ? q("Nothing Goes to the Trash Yet") : count(r) == 1 ? q("Move 1 File to the Trash?") : QStringLiteral("Move %1 Files to the Trash?").arg(core::fmt::count(count(r))); };
    const auto button = [count](const Removal& r) { return r.go.isEmpty() ? q("Move to Trash") : QStringLiteral("Move %1 to Trash").arg(core::fmt::count(count(r))); };
    const auto sum = [count](const Removal& r) {
        QString t = r.go.isEmpty() ? q("Nothing goes to the Trash") : QStringLiteral("%1 to the Trash, %2").arg(files(count(r)), core::fmt::size(r.size));
        if (r.left > 0) t += QStringLiteral("  ·  %1 in no other copy").arg(core::fmt::countOf(r.left, q("file stays, because it is"), q("files stay, because they are")));
        return t + q("  ·  nothing is deleted for good");
    };
    const Finding f = l.first().of;
    const bool one = l.size() == 1;
    QString stays;
    if (one) {
        QStringList kept;
        for (int i = 0; i < f.versions.size(); ++i)
            if (!l.first().away.contains(i)) kept << (isShow(f) ? f.versions.at(i).folder : f.versions.at(i).path());
        stays = kept.size() == 1 ? QStringLiteral("“%1” in %2 stays where it is.").arg(nameOf(kept.first()), shown(kept.first())) : QStringLiteral("The other %1 copies of “%2” stay where they are.").arg(kept.size()).arg(withYear(f));
    } else {
        stays = QStringLiteral("One copy or more of each of these %1 titles stays where it is.").arg(l.size());
    }
    if (bare.linked > 0) stays += QLatin1Char(' ') + QStringLiteral("So do %1 under a second name: moving them would free nothing.").arg(core::fmt::countOf(bare.linked, q("file that is the same as one that stays,"), q("files that are the same as some that stay,")));
    // What was written a moment ago stays: that is known now, so it is said now.
    const auto fresh = [](const Removal& r) { return int(std::count_if(r.go.cbegin(), r.go.cend(), [](const Finding& g) { return g.busy; })); };
    if (!bare.go.isEmpty() && fresh(bare) == bare.go.size())
        return fail(QStringLiteral("%1 changed a moment ago: something may still be writing %2. Try again in 10 minutes.").arg(bare.go.size() == 1 ? q("What would go") : q("These files"), bare.go.size() == 1 ? q("it") : q("them")));
    if (const int n = fresh(bare)) stays += QLatin1Char(' ') + (n == 1 ? q("One of these changed a moment ago and stays for now.") : QStringLiteral("%1 of these changed a moment ago and stay for now.").arg(n));
    auto* d = new ListDialog(ListDialog::Trash, title(bare), button(bare),
                             (bare.go.isEmpty() ? QStringLiteral("%1 What is in the other copy is in none that stays. Tick the box to move it to the Trash of %2 all the same.") : QStringLiteral("%1 This is everything that will be moved to the Trash of %2. Undo puts it back.")).arg(stays, m_checker->server()),
                             lines(bare), sum(bare), m_s, this);
    if (bare.texts > 0) {
        auto* w = d->say(textsText(bare.texts));
        w->setObjectName(q("lostTexts"));
        w->setProperty("tone", q("warn"));
    }
    const QString nothing = q("All of it is only in the copy that goes. The box above the buttons adds it.");
    QCheckBox* more = nullptr;
    if (bare.left > 0) {
        int copies = 0;
        for (const LibraryChecker::Copies& c : l) copies += int(c.away.size());
        more = d->addBox(copies == 1 ? q("Also Move What Is Only in This Copy") : q("Also Move What Is Only in These Copies"), false, q("These episodes are in none of the copies that stay. Once they are moved, only the Trash has them."));
        connect(more, &QCheckBox::toggled, d, [d, lines, title, button, sum, bare, also, nothing](bool on) {
            const Removal& r = on ? also : bare;
            d->setLines(lines(r), title(r), button(r), sum(r), r.go.isEmpty() ? nothing : QString());
        });
        if (bare.go.isEmpty()) d->setLines({}, title(bare), button(bare), sum(bare), nothing);
    }
    connect(d, &QDialog::accepted, this, [this, more, bare, also, one, name = withYear(f), titles = l.size()] {
        const Removal r = more && more->isChecked() ? also : bare;
        whenConnected([this, r, one, name, titles] {
            m_checker->copiesToTrash(r, [this, r, one, name, titles](const LibraryChecker::Outcome& o) {
                int moved = 0;                                          // the files, also those in a folder that went as one
                for (const core::remote::TrashItem& t : o.trashed)
                    for (const Finding& g : r.go)
                        if (g.path == t.originalPath) moved += qMax(1, g.count);
                const QString of = one ? QStringLiteral("“%1”").arg(name) : QStringLiteral("%1 titles").arg(titles);
                told(o, o.done == 0 ? q("Nothing was moved.") : QStringLiteral("%1 of %2 %3 in the Trash.").arg(files(moved), of, moved == 1 ? q("is") : q("are")), q("Move to Trash"), [this, o] { undoTrash(o); });
                showStayed(o, o.done == 0 ? q("Nothing Was Moved") : q("Some Stayed Where They Are"), q("Nothing happened to these."));
            });
        });
    });
    d->open();
}

// ---------------------------------------------------------------------------------------------------------------
// New names

void LibraryCheckPage::rename(const Findings& all)
{
    Findings l;
    for (const Finding& f : all)
        if (!newName(f).isEmpty()) l << f;
    if (l.isEmpty() || !whyNot().isEmpty()) return;
    // What there is now, so that nothing is written over and what belongs to a film comes along.
    whenConnected([this, l] {
        QStringList roots;
        for (const Finding& f : l)
            if (!roots.contains(f.root)) roots << f.root;
        m_checker->withFiles(roots, [this, l](bool ok, const QString& error, const QList<File>& files) {
            if (ok) return showRenames(l, files);
            if (error.isEmpty()) return;                          // it was stopped
            noteLost(error);
            fail(error);
        });
    });
}

void LibraryCheckPage::showRenames(const Findings& l, const QList<File>& all)
{
    const Plan plan = renamePlan(l, all);
    const QList<Folder>& folders = m_checker->report().folders;
    QList<Line> lines;
    for (const Move& m : plan.shown) lines << Line{nameOf(m.from), shownFolder(m.from, folders), nameOf(m.to), shownFolder(m.to, folders), {}, m.from + QLatin1Char('\n') + m.to};
    const qsizetype n = plan.shown.size();
    for (auto it = plan.problems.cbegin(); it != plan.problems.cend(); ++it) lines << Line{nameOf(it.key()), shownFolder(it.key(), folders), {}, it.value(), {}, it.key() + QLatin1Char('\n') + it.value()};
    QStringList sum{QStringLiteral("%1 renamed").arg(files(n))};
    if (!plan.folders.isEmpty()) sum << QStringLiteral("%1 made").arg(core::fmt::countOf(plan.folders.size(), q("folder"), q("folders")));
    if (plan.foldersRenamed > 0) sum << QStringLiteral("%1 renamed").arg(core::fmt::countOf(plan.foldersRenamed, q("folder"), q("folders")));
    if (!plan.problems.isEmpty()) sum << QStringLiteral("%1 as they are").arg(files(plan.problems.size()));
    sum << q("nothing deleted");
    const QString count = core::fmt::count(n);
    auto* d = new ListDialog(ListDialog::Renames, n == 1 ? q("Rename 1 File?") : QStringLiteral("Rename %1 Files?").arg(count), n == 1 ? q("Rename 1 File") : QStringLiteral("Rename %1 Files").arg(count),
                             QStringLiteral("This is everything that will change on %1. Undo gives the files their old names back.").arg(m_checker->server()), lines, sum.join(QStringLiteral("  ·  ")), m_s, this);
    QCheckBox* scan = nullptr;
    const bool admin = m_sample || (m_jelly && m_jelly->state() == JellyfinClient::Ready && m_jelly->isAdmin());
    scan = d->addBox(q("Look Up in Jellyfin Afterwards"), admin, admin ? q("Jellyfin reads the folders again and finds the films by their new names.") : q("For this, sign in on the Jellyfin page as an administrator."));
    scan->setEnabled(admin);
    d->setReady(n > 0, q("None of them can be renamed."));
    connect(d, &QDialog::accepted, this, [this, plan, scan] {
        const bool look = scan->isChecked();
        whenConnected([this, plan, look] {
            m_checker->rename(plan, look, [this](const LibraryChecker::Outcome& o) {
                told(o, o.done == 0 ? q("Nothing was renamed.") : QStringLiteral("%1 renamed.").arg(files(o.done)), q("Rename"), [this, o] { undoRename(o); });
                showStayed(o, o.stayed.size() == 1 ? q("1 Kept Its Old Name") : QStringLiteral("%1 Kept Their Old Names").arg(core::fmt::count(o.stayed.size())), q("These weren't renamed. Nothing else happened to them."));
            });
        });
    });
    d->open();
}

void LibraryCheckPage::undoRename(const LibraryChecker::Outcome& o)
{
    whenConnected([this, o] {
        m_checker->renameBack(o, [this](const LibraryChecker::Outcome& r) {
            if (r.done > 0) m_undo = {};
            told(r, q("The files have their old names again."));
            showStayed(r, q("Some Kept Their New Names"), q("These couldn't get their old names back."));
        });
    });
}

void LibraryCheckPage::chooseMatch(Finding f)
{
    StagingRow row;
    row.file.path = f.path;
    row.file.relative = f.name;
    row.file.release = f.release;
    row.match = f.match;
    MatchDialog::Ask a;
    a.rows << row;
    a.db = appdata::folder().isEmpty() ? QString() : QDir(appdata::folder()).filePath(q("imdb/titles.sqlite"));
    a.imdbInFolders = false;
    a.onServer = true;
    a.newPath = [f](const core::MediaMatch& m) {                          // the name alone: which folder it gets, the window of Rename says
        Finding x = f;
        x.match = m;
        return newName(x).section(QLatin1Char('/'), -1);
    };
    const auto got = MatchDialog::ask(this, a);
    if (!got || got->automatic) return;
    m_checker->setMatch(f.id, got->match, got->match.numbered(f.release));
    if (FindingsList* l = list())
        for (int i = 0; i < l->model()->rows().size(); ++i)
            if (l->model()->rows().at(i).id == f.id) l->model()->tick({i}, true);
}

// ---------------------------------------------------------------------------------------------------------------
// Jellyfin

void LibraryCheckPage::lookUp(const Findings& all)
{
    if (all.isEmpty() || !whyNot().isEmpty()) return;
    m_checker->findMatches(all, [this](const QList<LibraryChecker::Lookup>& found, const QString& error) {
        if (!error.isEmpty()) return fail(error);
        if (found.isEmpty()) return;                              // it was stopped
        QList<Line> lines;
        QList<LibraryChecker::Lookup> can;
        for (const LibraryChecker::Lookup& x : found) {
            const QString name = x.of.year > 0 ? QStringLiteral("%1 (%2)").arg(x.of.name).arg(x.of.year) : x.of.name;
            Line line{name, x.of.what, {}, x.problem.isEmpty() ? q("Nothing was found.") : x.problem, {}, x.of.path};
            if (x.again && x.problem.isEmpty()) {
                line.after = q("Fetch What Is Missing");
                line.afterUnder = q("Jellyfin knows which one it is");
                can << x;
            } else if (!x.match.name.isEmpty() && x.problem.isEmpty()) {
                line.after = x.match.year > 0 ? QStringLiteral("%1 (%2)").arg(x.match.name).arg(x.match.year) : x.match.name;
                line.afterUnder = q("Its picture, text and people");
                can << x;
            }
            lines << line;
        }
        const qsizetype n = can.size();
        auto* d = new ListDialog(ListDialog::Matches, n == 0 ? q("Nothing Found") : n == 1 ? q("Look Up 1 Title Again?") : QStringLiteral("Look Up %1 Titles Again?").arg(core::fmt::count(n)), n == 0 ? q("Look Up") : n == 1 ? q("Look Up 1 Title") : QStringLiteral("Look Up %1 Titles").arg(core::fmt::count(n)),
                                 n == 0 ? q("Jellyfin found none of them. A better name for the file helps most: Rename in the file's menu, or Choose Match.") : q("This is what Jellyfin found. It fetches the pictures and texts for these titles; the films themselves stay as they are."), lines,
                                 n == 0 ? QString() : n == found.size() ? q("only Jellyfin's pictures and texts change") : QStringLiteral("%1 of %2 can be looked up  ·  only Jellyfin's pictures and texts change").arg(core::fmt::count(n), core::fmt::count(found.size())), m_s, this);
        d->setReady(n > 0, q("Jellyfin found none of them."));
        if (n == 0) d->onlyClose();
        connect(d, &QDialog::accepted, this, [this, can] {
            m_checker->lookUp(can, [this](const LibraryChecker::Outcome& o) {
                told(o, o.done == 0 ? q("Nothing was looked up.") : o.done == 1 ? q("1 title was looked up. Jellyfin needs a moment for its picture.") : QStringLiteral("%1 titles were looked up. Jellyfin needs a moment for the pictures.").arg(core::fmt::count(o.done)));
                showStayed(o, q("Some Weren't Looked Up"), q("Jellyfin has these as they were."));
            });
        });
        d->open();
    });
}

// ---------------------------------------------------------------------------------------------------------------
// Has to be converted

void LibraryCheckPage::convert(Findings l)
{
    l.removeIf([](const Finding& f) { return !f.cannot.isEmpty() || f.path.isEmpty(); });
    if (l.isEmpty() || !whyNot().isEmpty()) return;
    whenConnected([this, l] {
        m_converts->open(m_checker->server());
        auto* d = new ConvertDialog(*m_converts, m_jelly, m_s, l, this);
        connect(d, &QDialog::finished, this, &LibraryCheckPage::saveSettingsSoon);       // (the load that was chosen)
        connect(d, &QDialog::accepted, this, [this, d] {
            const QList<ConvertJobs::Order> all = d->orders();
            m_converts->add(d->host(), all, d->load(), [this, all](int added, const QString& problem) {
                if (added == 0) return fail(problem);
                const QString name = all.first().job.title;
                if (FindingsList* list = this->list()) list->model()->tick([list] {
                    QList<int> rows;
                    for (int i = 0; i < list->model()->rows().size(); ++i) rows << i;
                    return rows;
                }(), false);
                tell(!problem.isEmpty() ? QStringLiteral("%1 of %2 are converted one after the other. The others: %3").arg(added).arg(all.size()).arg(problem)
                     : added == 1       ? QStringLiteral("%1 is being converted. It goes on when Packrat is closed.").arg(name)
                                        : QStringLiteral("%1 files are converted, one after the other. It goes on when Packrat is closed.").arg(core::fmt::count(added)),
                     problem.isEmpty() ? q("ok") : q("warn"));
            });
        });
        d->open();
    });
}

// (A copy: while the question is open, the list it came from is made anew every few seconds.)
void LibraryCheckPage::askStop(core::convert::State s)
{
    using core::convert::Step;
    if (s.step != Step::Waiting && !asks::sure(this, {.text = QStringLiteral("Stop converting %1?").arg(s.job.title), .more = q("The film stays as it is. The half new file is taken away, so another time it starts from the beginning."), .yes = q("Stop Converting"), .title = q("Convert")})) return;
    if (const core::convert::State* now = m_converts->job(s.job.id); !now || now->over()) return;      // (it ended meanwhile)
    m_converts->stop(s.job.id, [this](const QString& problem) {
        if (!problem.isEmpty()) fail(problem);
    });
}

// A film whose Media Info is open on the Files page: the same window as from the list.
void LibraryCheckPage::convertFile(const QString& name, const QString& path)
{
    if (m_sample) return;
    const int i = m_servers->findData(name);
    if (i < 0) return;
    if (!server() || server()->name != name) {
        if (const QString why = whyNot(); !why.isEmpty() && m_checker->isBusy()) return fail(why);
        m_servers->setCurrentIndex(i);
        emit m_servers->activated(i);
    }
    if (m_connecting) {                                               // it goes on by itself once the server has answered
        m_then = [this, name, path, before = std::move(m_then)](bool ok) {
            if (before) before(ok);
            if (ok) QTimer::singleShot(0, this, [this, name, path] { convertFile(name, path); });
        };
        return;
    }
    if (const QString why = whyNot(); !why.isEmpty()) return fail(why);
    if (const QString held = m_converts->whyHeld({path}); !held.isEmpty()) return tell(held);
    // One that was found by a check is known already, with its film in Jellyfin.
    for (const Finding& f : m_checker->report().findings)
        if (f.kind == Kind::Heavy && f.path == path && f.cannot.isEmpty()) return convert({f});
    Finding f;
    f.kind = Kind::Heavy;
    f.path = path;
    f.name = filmTitle(path);
    convert({f});
}

namespace {
QString jobOf(const core::convert::State& s) { return q("convert/") + s.job.id; }
Jobs::Job asJob(const LibraryCheckPage* page, const core::convert::State& s, const QString& server)
{
    Jobs::Job j;
    j.id = jobOf(s);
    j.page = page->key();
    j.icon = q("video");
    j.title = QStringLiteral("Convert %1").arg(s.job.title);
    j.server = server;
    j.place = s.step == core::convert::Step::Done && !s.job.next.isEmpty() ? s.job.next : s.job.path;
    return j;
}
}  // namespace

void LibraryCheckPage::tellConverts()
{
    using core::convert::State;
    using core::convert::Step;
    if (m_sample) return;
    QList<Jobs::Job> all;
    for (const State& s : m_converts->jobs()) {
        if (s.over()) continue;
        Jobs::Job j = asJob(this, s, m_converts->server());
        const QString id = s.job.id;
        const auto said = [this](const QString& problem) { if (!problem.isEmpty()) fail(problem); };
        j.state = s.step == Step::Waiting ? Jobs::State::Waiting : s.paused ? Jobs::State::Paused : Jobs::State::Running;
        j.share = s.share();
        j.left = s.left();
        j.detail = m_converts->isLost() ? QStringLiteral("No word from %1 at the moment, it goes on there").arg(m_converts->server())
                   : s.step == Step::Waiting ? q("Waiting for the one before it") : s.step == Step::Converting ? QStringLiteral("On %1").arg(m_converts->server()) : stepText(s);
        if (s.step == Step::Converting && !m_converts->isLost()) {
            j.pause = [this, id, said] { m_converts->pause(id, true, said); };
            j.resume = [this, id, said] { m_converts->pause(id, false, said); };
        }
        if (s.step != Step::Exchanging && !m_converts->isLost()) {
            j.stop = [this, id] {
                if (const State* now = m_converts->job(id)) askStop(*now);
            };
            j.stopTip = q("Stop. The film stays as it is.");
        }
        j.show = [this] { emit Jobs::it()->wanted(key(), QString(), QString()); };
        all << j;
    }
    Jobs::it()->all(this, q("convert/"), all);
}

void LibraryCheckPage::convertsEnded(const QList<core::convert::State>& all, bool away)
{
    using core::convert::State;
    using core::convert::Step;
    for (const State& s : m_sample ? QList<State>() : all) {
        if (s.step == Step::Stopped) {
            Jobs::it()->drop(jobOf(s));
            continue;
        }
        Jobs::it()->set(this, asJob(this, s, m_converts->server()));          // (one that ended while Packrat wasn't there is told, too)
        if (s.step == Step::Done) Jobs::it()->done(jobOf(s), q("The old file is in the Trash"), QStringLiteral("%1 was converted").arg(s.job.title));
        else Jobs::it()->failed(jobOf(s), failText(s), QStringLiteral("%1 wasn't converted").arg(s.job.title));
    }
    QList<State> done;
    QStringList stopped;
    for (const State& s : all) {
        if (s.step == Step::Done) done << s;
        if (s.step == Step::Stopped) stopped << s.job.id;
    }
    for (const State& s : std::as_const(done)) m_checker->converted(s.job.path, s.job.next, s.newSize);
    if (!stopped.isEmpty()) {
        m_converts->forget(stopped);
        if (done.isEmpty() && !away) tell(q("Stopped. The film is as it was."));
    }
    if (done.isEmpty()) return;                                           // (what failed stands in the strip until it is closed)
    m_asChecked = false;
    const QString when = away ? q(" in the meantime") : QString();
    const QString text = done.size() == 1 ? QStringLiteral("%1 was converted%2. The old file is in the Trash.").arg(done.first().job.title, when) : QStringLiteral("%1 files were converted%2. The old ones are in the Trash.").arg(core::fmt::count(done.size()), when);
    // It comes by itself, at any time: what the menu's Undo is kept for stays there.
    if (!m_undo) offerUndo(q("Convert"), [this, done] { undoConvert(done); });
    tell(text, q("ok"), q("Undo"), [this, done] {
        untell();
        undoConvert(done);
    });
}

void LibraryCheckPage::undoConvert(const QList<core::convert::State>& l)
{
    if (m_checker->isBusy()) return fail(q("Something is still being done. Undo it afterwards: the old file is in the Trash."));
    whenConnected([this, l] {
        m_converts->open(m_checker->server());
        m_converts->undo(l, [this, l](const QList<core::convert::State>& back, const QString& problem) {
            if (m_undoWhat == q("Convert")) m_undo = {};
            for (const core::convert::State& s : back) m_checker->unconverted(Finding::fromJson(s.job.finding), s.job.next);
            if (!problem.isEmpty()) return fail(problem);
            tell(back.size() == 1 ? QStringLiteral("%1 is as it was. The new file is in the Trash.").arg(back.first().job.title) : QStringLiteral("%1 files are as they were. The new ones are in the Trash.").arg(core::fmt::count(back.size())), q("ok"));
        });
    });
}

// ---------------------------------------------------------------------------------------------------------------
// Missing episodes

// One is missing: its search is filled in at once. Several: which one, or the whole season.
void LibraryCheckPage::searchTorrents(const Finding& f, QWidget* from)
{
    const QList<int> gone = numbersIn(f.missing);
    if (gone.size() == 1) return emit torrentsWanted(searchWords(f, gone.first()));
    auto* m = new PopMenu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    constexpr qsizetype kMost = 12;
    for (const int e : gone.first(qMin(gone.size(), kMost)))
        m->add(q("search"), QStringLiteral("Episode %1").arg(e), [this, words = searchWords(f, e)] { emit torrentsWanted(words); });
    if (gone.size() > kMost) m->addAction(QStringLiteral("and %1 more").arg(gone.size() - kMost))->setEnabled(false);
    m->addSeparator();
    m->add(q("search"), QStringLiteral("All of %1").arg(f.what), [this, words = searchWords(f, 0)] { emit torrentsWanted(words); });
    if (!from) return m->popup(QCursor::pos());
    const bool up = from->mapTo(window(), QPoint(0, 0)).y() > window()->height() / 2;       // (the bar at the bottom)
    m->popup(from->mapToGlobal(QPoint(0, up ? -m->sizeHint().height() - 2 : from->height() + 2)));
}

// ---------------------------------------------------------------------------------------------------------------
// Missing subtitles

QString LibraryCheckPage::noJellyfin() const
{
    if (m_jelly && m_jelly->state() == JellyfinClient::Ready) return {};
    return m_jelly && m_jelly->state() == JellyfinClient::Away ? q("Jellyfin doesn't answer right now.") : q("Sign in on the Jellyfin page first.");
}
QString LibraryCheckPage::noSearch() const { return m_sample ? QString() : noJellyfin(); }

void LibraryCheckPage::setPlayer(Player* p) { m_player = p; }

void LibraryCheckPage::findSubtitles(Findings l)
{
    l.removeIf([](const Finding& f) { return f.item.isEmpty(); });
    if (l.isEmpty() || !whyNot().isEmpty() || !noSearch().isEmpty()) return;
    whenConnected([this, l] {
        auto* d = new SubtitlesDialog(*m_checker, m_s, l, this);
        if (m_player) d->setPlayer(m_player, RemoteFilm::Login{m_conn->profile(), m_conn->secret(), knownHostsFile()});
        connect(d, &QDialog::finished, this, &LibraryCheckPage::saveSettingsSoon);       // (the widths of its columns)
        connect(d, &SubtitlesDialog::pluginsWanted, this, &LibraryCheckPage::pluginsWanted);
        connect(d, &QDialog::accepted, this, [this, d] {
            const QList<LibraryChecker::Subtitles> all = d->chosen();
            whenConnected([this, all] {
                m_checker->fetchSubtitles(all, [this](const LibraryChecker::Outcome& o) {
                    const QString text = o.done == 0 ? q("Nothing was saved.") : o.done == 1 ? QStringLiteral("“%1” is beside the film.").arg(nameOf(o.written.first().first)) : QStringLiteral("%1 files with subtitles are beside their films.").arg(core::fmt::count(o.done));
                    told(o, text, q("Find Subtitles"), [this, o] { undoSubtitles(o); });
                    showStayed(o, o.stayed.size() == 1 ? q("These Subtitles Weren't Saved") : q("Some Subtitles Weren't Saved"), q("Nothing else happened to these films."));
                });
            });
        });
        d->open();
    });
}

void LibraryCheckPage::undoSubtitles(const LibraryChecker::Outcome& o)
{
    whenConnected([this, o] {
        m_checker->dropSubtitles(o, [this](const LibraryChecker::Outcome& r) {
            if (r.done > 0) m_undo = {};
            told(r, r.done == 0 ? q("Nothing was moved.") : howMany(r.done, r.trashed, q("is in the Trash."), q("are in the Trash.")));
            showStayed(r, q("Some Stayed Where They Are"), q("Nothing happened to these."));
        });
    });
}

// ---------------------------------------------------------------------------------------------------------------
// Ignored

void LibraryCheckPage::ignore(const Findings& rows)
{
    if (rows.isEmpty() || m_checker->isBusy()) return;
    Findings l = rows;
    if (m_place == List && m_list == int(Kind::Twice)) {                 // the titles of these copies
        l.clear();
        for (const LibraryChecker::Copies& c : copiesOf(rows)) l << c.of;
        if (l.isEmpty()) return;
    }
    QStringList ids;
    for (const Finding& f : l) ids << f.id;
    const bool film = m_place == Compare;
    m_checker->ignore(l);
    offerUndo(q("Ignore"), [this, ids] {
        m_undo = {};
        m_checker->stopIgnoring(ids);
    });
    tell(film ? QStringLiteral("%1 %2 of %3 are kept.").arg(l.first().versions.size() > 2 ? q("All") : q("Both"), isShow(l.first()) ? q("copies") : q("files"), l.first().name) : l.size() == 1 ? QStringLiteral("%1 is ignored.").arg(l.first().name) : QStringLiteral("%1 entries are ignored.").arg(core::fmt::count(l.size())), q("ok"), q("Undo"), [this] { undo(); });
}

void LibraryCheckPage::stopIgnoring(const Findings& l)
{
    if (l.isEmpty()) return;
    QStringList ids;
    for (const Finding& f : l) ids << f.id;
    const QSet<QString> these(ids.cbegin(), ids.cend());
    QList<Ignored> were;
    for (const Ignored& i : m_checker->ignored())
        if (these.contains(i.id)) were << i;
    m_checker->stopIgnoring(ids);
    offerUndo(q("Stop Ignoring"), [this, were] {
        m_undo = {};
        m_checker->ignoreAgain(were);
    });
    tell(were.size() == 1 ? QStringLiteral("%1 isn't ignored any more.").arg(were.first().name) : QStringLiteral("%1 entries aren't ignored any more.").arg(core::fmt::count(were.size())), q("ok"), q("Undo"), [this] { undo(); });
}
