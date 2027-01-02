#include "LibraryChecker.h"

#include "AppData.h"
#include "ReadOnly.h"
#include "SshConnection.h"
#include "core/Duplicates.h"
#include "core/Format.h"
#include "core/Imdb.h"
#include "core/KeptFile.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QDateTime>
#include <QIODevice>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QSet>
#include <QThread>
#include <QThreadPool>
#include <QUrl>

#include <algorithm>
#include <utility>

using namespace core::check;
namespace remote = core::remote;

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }
constexpr int kPage = 500;                    // items of Jellyfin's asked for at once
constexpr int kBatch = 25;                    // files in one command: how often it can be stopped, and how fine the progress is

QString nameOf(const QString& path) { return path.section(QLatin1Char('/'), -1); }

// The server's first line of words, as a sentence.
QString whyOf(const QByteArray& err, const QString& otherwise)
{
    const QString raw = QString::fromUtf8(err).trimmed().section(QLatin1Char('\n'), 0, 0);
    return raw.isEmpty() ? otherwise : remote::plainWhy(raw);
}

// What Jellyfin had against it.
QString whyOf(const JellyfinClient::Answer& a)
{
    if (a.status == 401) return q("The sign-in to Jellyfin has ended. Sign in again on the Jellyfin page.");
    return a.error.isEmpty() ? q("Jellyfin didn't answer.") : a.error;
}

bool isFilmLibrary(const QString& kind) { return kind != QLatin1String("boxsets") && kind != QLatin1String("playlists") && kind != QLatin1String("livetv"); }

}  // namespace

QString LibraryChecker::lost(const QString& server) { return QStringLiteral("The connection to %1 was lost.").arg(server); }

LibraryChecker::LibraryChecker(Settings& s, SshConnection* conn, QObject* parent) : QObject(parent), m_s(s), m_conn(conn) {}

static QThreadPool& writer();

LibraryChecker::~LibraryChecker()
{
    *m_stop = true;
    writer().waitForDone();                                              // what was ignored a moment ago isn't lost
}

void LibraryChecker::setJellyfin(JellyfinClient* c)
{
    m_jelly = c;
    if (!c) return;
    // Signed out, or somebody else now: what was asked for doesn't come any more.
    connect(c, &JellyfinClient::stateChanged, this, [this] {
        if (!m_jelly || m_jelly->state() == JellyfinClient::Ready) return;
        const QString why = m_jelly->state() == JellyfinClient::Away ? q("Jellyfin doesn't answer any more.") : q("Packrat isn't signed in to Jellyfin any more.");
        if (m_work == Checking && !m_mediaDone && m_new.media) failCheck(why);
        else if (m_work == Searching) {
            const auto then = std::exchange(m_matches, {});
            end();
            if (then) then({}, why);
        } else if (m_work == LookingUp) {
            for (int i = m_at; i < m_lookups.size(); ++i) m_outcome.stayed << qMakePair(m_lookups.at(i).of.name, why);
            m_outcome.error = why;
            const Then then = std::exchange(m_then, {});
            end();
            if (then) then(m_outcome);
        }
    });
}

// ---------------------------------------------------------------------------------------------------------------
// What is kept

QString LibraryChecker::file() { return appdata::folder().isEmpty() ? QString() : QDir(appdata::folder()).filePath(QStringLiteral("library_check.json")); }

// Thousands of findings are written beside the window, not by it; one after the other, so the newest is the last.
static QThreadPool& writer()
{
    static QThreadPool pool;
    pool.setMaxThreadCount(1);
    return pool;
}

void LibraryChecker::load()
{
    if (m_loaded) return;
    m_loaded = true;
    writer().waitForDone();
    const QJsonObject all = core::kept::read(file());
    for (const QJsonValue& v : all.value(q("servers")).toArray()) {
        const QJsonObject o = v.toObject();
        Kept k;
        k.report = Report::fromJson(o.value(q("last")).toObject());
        for (const QJsonValue& i : o.value(q("ignored")).toArray()) k.ignored << Ignored::fromJson(i.toObject());
        m_all.insert(o.value(q("server")).toString(), k);
    }
}

void LibraryChecker::keep()
{
    if (m_sample) return;
    m_all.insert(m_server.name, {m_report, m_ignored});
    const QString to = file();
    if (to.isEmpty()) return;
    writer().start([to, all = m_all] {
        QJsonArray servers;
        for (auto it = all.cbegin(); it != all.cend(); ++it) {
            QJsonArray ignored;
            for (const Ignored& i : it->ignored) ignored << i.toJson();
            servers << QJsonObject{{q("server"), it.key()}, {q("last"), it->report.toJson()}, {q("ignored"), ignored}};
        }
        core::kept::write(to, QJsonDocument(QJsonObject{{q("servers"), servers}}).toJson(QJsonDocument::Compact));
    });
}

void LibraryChecker::setServer(const core::SshProfile* p)
{
    if (m_sample) return;
    load();
    const bool other = !p || p->name != m_server.name;
    m_server = p ? *p : core::SshProfile();
    if (!other) return;
    if (m_work == Checking) stop();
    const Kept k = m_all.value(m_server.name);
    m_report = k.report;
    m_ignored = k.ignored;
    emit changed();
}

void LibraryChecker::show(const Report& r, const QList<Ignored>& ignored)
{
    m_sample = true;
    m_server.name = r.server;
    m_report = r;
    m_ignored = ignored;
    emit changed();
}

// ---------------------------------------------------------------------------------------------------------------
// What was found

QList<Finding> LibraryChecker::found(Kind k) const
{
    QSet<QString> not_;
    for (const Ignored& i : m_ignored) not_.insert(i.id);
    QList<Finding> l;
    for (const Finding& f : m_report.findings)
        if (f.kind == k && !not_.contains(f.id)) l << f;
    return l;
}

int LibraryChecker::count(Kind k) const
{
    const QList<Finding> l = found(k);
    if (k != Kind::Episodes) return int(l.size());
    int n = 0;
    for (const Finding& f : l) n += f.count;
    return n;
}

int LibraryChecker::attention() const
{
    int n = 0;
    for (const Kind k : kinds()) n += count(k);
    return n;
}

void LibraryChecker::ignore(const QList<Finding>& l)
{
    QSet<QString> have;
    for (const Ignored& i : std::as_const(m_ignored)) have.insert(i.id);
    for (const Finding& f : l)
        if (!have.contains(f.id)) m_ignored.prepend({f.kind, f.id, f.kind == Kind::Episodes ? QStringLiteral("%1, %2").arg(f.name, f.what) : f.name, f.folder, f.what, QDateTime::currentDateTime()});
    keep();
    emit changed();
}

void LibraryChecker::ignoreAgain(const QList<Ignored>& l)
{
    m_ignored = l + m_ignored;
    keep();
    emit changed();
}

void LibraryChecker::stopIgnoring(const QStringList& ids)
{
    const QSet<QString> these(ids.cbegin(), ids.cend());
    m_ignored.removeIf([&these](const Ignored& i) { return these.contains(i.id); });
    keep();
    emit changed();
}

void LibraryChecker::setMatch(const QString& id, const core::MediaMatch& m, const core::Release& r)
{
    for (Finding& f : m_report.findings) {
        if (f.id != id) continue;
        f.match = m;
        f.release = r;
        f.guess = newName(f).isEmpty() ? Guess::NeedsMatch : Guess::Sure;
    }
    keep();
    emit changed();
}

QList<Folder> LibraryChecker::folders() const
{
    QList<Folder> l;
    if (m_jelly && m_jelly->isAdmin())
        for (const core::jelly::Library& lib : m_jelly->libraries())
            if (isFilmLibrary(lib.kind) && !lib.folders.isEmpty()) l << Folder{lib.folders.first(), lib.kind, lib.name};
    if (!l.isEmpty()) return l;
    return ownFolders();
}

// As this app has them: the server's media folders with what they hold, and pinned ones with a name that says it.
QList<Folder> LibraryChecker::ownFolders() const
{
    QList<Folder> l;
    const auto add = [&l](QString p, const QString& kind) {
        while (p.size() > 1 && p.endsWith(QLatin1Char('/'))) p.chop(1);
        if (p.size() > 1 && std::none_of(l.cbegin(), l.cend(), [&p](const Folder& f) { return f.path == p; })) l << Folder{p, kind, nameOf(p)};
    };
    for (const core::MediaFolder& m : m_server.media())
        if (m.holds != QLatin1String("music"))
            add(m.path, m.holds == QLatin1String("movies") ? m.holds : m.holds == QLatin1String("tv") ? q("tvshows") : guessKind(m.path));
    for (const QString& p : m_server.pinned)
        if (const QString k = guessKind(p); k == QLatin1String("movies") || k == QLatin1String("tvshows")) add(p, k);
    return l;
}

// Files that went, and all that was below a folder that went.
void LibraryChecker::gone(const QStringList& paths)
{
    const QSet<QString> all(paths.cbegin(), paths.cend());
    const auto isGone = [&all](const QString& path) {
        if (path.isEmpty()) return false;
        if (all.contains(path)) return true;
        for (qsizetype i = path.lastIndexOf(QLatin1Char('/')); i > 0; i = path.lastIndexOf(QLatin1Char('/'), i - 1))
            if (all.contains(path.left(i))) return true;
        return false;
    };
    for (Finding& f : m_report.findings) {
        if (f.kind != Kind::Twice || std::none_of(f.versions.cbegin(), f.versions.cend(), [&](const Version& v) { return std::any_of(v.paths.cbegin(), v.paths.cend(), isGone); })) continue;
        if (!without(f, isGone)) f.versions.clear();
    }
    m_report.findings.removeIf([&](const Finding& f) {
        if (f.kind == Kind::Twice) return f.versions.size() < 2;
        return f.kind != Kind::Episodes && f.kind != Kind::Facts && isGone(f.path);
    });
}

void LibraryChecker::wentAway(const QStringList& paths)
{
    if (paths.isEmpty()) return;
    gone(paths);
    keep();
    emit changed();
    tellJellyfin();
}

void LibraryChecker::cameBack(const QList<Finding>& before)
{
    if (!before.isEmpty()) take(before);
    keep();
    emit changed();
    tellJellyfin();
}

void LibraryChecker::renamed(const QList<Move>& moves)
{
    const auto now = [&moves](QString path) {              // one after the other, as they were done
        for (const Move& m : moves) {
            if (path == m.from) path = m.to;
            else if (m.isDir && path.startsWith(m.from + QLatin1Char('/'))) path = m.to + path.mid(m.from.size());
        }
        return path;
    };
    for (Finding& f : m_report.findings) {
        const QString path = now(f.path);
        if (path != f.path && !f.path.isEmpty()) {
            if (f.id.endsWith(f.path)) f.id = f.id.chopped(f.path.size()) + path;
            if (f.name == nameOf(f.path)) f.name = nameOf(path);
            const QString in = path.section(QLatin1Char('/'), 0, -2);
            const Folder* of = nullptr;
            for (const Folder& r : std::as_const(m_report.folders))
                if (r.path == f.root) of = &r;
            if (of && in.startsWith(f.root)) f.folder = of->name + in.mid(f.root.size());
            f.path = path;
        }
        for (Version& v : f.versions) {
            for (QString& p : v.paths) p = now(p);
            for (Episode& e : v.episodes) e.path = now(e.path);
            if (v.isShow()) v.folder = now(v.folder);
        }
    }
    for (FilmFiles& f : m_report.whole)
        for (File& x : f.files) x.path = now(x.path);
    for (File& x : m_report.copies) x.path = now(x.path);
}

// ---------------------------------------------------------------------------------------------------------------
// One piece of work

void LibraryChecker::begin(Work w, const QString& doing)
{
    ++m_round;
    m_stop = std::make_shared<std::atomic_bool>(false);
    m_conn->clearStop();
    m_work = w;
    say(doing);
}

void LibraryChecker::say(const QString& doing, double share)
{
    m_doing = doing;
    m_share = share;
    emit progress();
}

void LibraryChecker::end()
{
    ++m_round;
    m_work = Idle;
    m_doing.clear();
    m_share = -1;
    emit progress();
}

void LibraryChecker::stop()
{
    if (m_work == Idle) return;
    *m_stop = true;
    if (m_work == Checking) {
        m_conn->stop();
        end();
        emit checked(false, {});
    } else if (m_work == Searching) {
        const auto then = std::exchange(m_matches, {});
        end();
        if (then) then({}, {});
    } else if (m_work == Fetching) {
        say(q("Stopping…"));                               // (what is being written is written to its end)
    } else if (m_work != LookingUp) {
        m_conn->stop();                                    // it ends by itself, and says how far it came
        say(q("Stopping…"));
    }
}

// ---------------------------------------------------------------------------------------------------------------
// The check

void LibraryChecker::check(const Scope& scope)
{
    if (isBusy() || m_sample) return;
    m_scope = scope;
    m_in = {};
    m_in.languages = scope.languages;
    m_in.onlyForeign = scope.onlyForeign;
    m_new = {};
    m_new.server = m_server.name;
    m_new.where = scope.library;
    m_libraries.clear();
    m_parent.clear();
    m_mounts.clear();
    m_total = 0;
    m_filesDone = m_mediaDone = false;
    begin(Checking, q("Asking Jellyfin…"));

    const JellyfinClient::State s = m_jelly ? m_jelly->state() : JellyfinClient::SignedOut;
    m_new.media = s == JellyfinClient::Ready;
    m_new.files = m_conn->isOpen();
    if (!m_new.media) m_new.noMedia = s == JellyfinClient::Away ? q("Jellyfin doesn't answer right now.") : s == JellyfinClient::Asking ? q("Packrat is still signing in to Jellyfin.") : q("Packrat isn't signed in to Jellyfin.");
    if (!m_new.files) m_new.noFiles = m_server.name.isEmpty() ? q("No server has been added.") : QStringLiteral("Packrat isn't connected to %1.").arg(m_server.name);
    if (!m_new.media && !m_new.files) return failCheck(m_new.noFiles + QLatin1Char(' ') + m_new.noMedia);
    m_filesDone = !m_new.files;
    m_mediaDone = !m_new.media;
    if (m_new.media) askLibraries();
    else readFiles();
}

void LibraryChecker::failCheck(const QString& why)
{
    *m_stop = true;
    m_conn->stop();
    end();
    emit checked(false, why);
}

void LibraryChecker::askLibraries()
{
    const int round = m_round;
    const auto go = [this, round](const QList<core::jelly::Library>& l) {
        if (round != m_round) return;
        m_libraries = l;
        if (!m_scope.library.isEmpty())
            for (const core::jelly::Library& lib : l)
                if (lib.name == m_scope.library) m_parent = lib.id;
        if (m_new.files) readFiles();
        askItems(0, false);
    };
    if (!m_jelly->isAdmin()) {                             // only an administrator is told the folders
        m_jelly->get(q("/UserViews"), {{q("userId"), m_jelly->userId()}}, [go](const JellyfinClient::Answer& a) {
            QList<core::jelly::Library> l;
            for (const core::jelly::Item& i : core::jelly::parseItems(a.json()).items) {
                core::jelly::Library one;
                one.id = i.id;
                one.name = i.name;
                one.kind = i.collection;
                l << one;
            }
            go(l);
        });
        return;
    }
    m_jelly->get(q("/Library/VirtualFolders"), {}, [go](const JellyfinClient::Answer& a) { go(a.ok() ? core::jelly::parseLibraries(a.json()) : QList<core::jelly::Library>()); });
}

void LibraryChecker::askItems(int start, bool missing)
{
    const int round = m_round;
    JellyfinClient::Query query{{q("userId"), m_jelly->userId()}, {q("recursive"), q("true")}, {q("includeItemTypes"), missing ? q("Episode") : q("Movie,Series,Episode")},
                                {q("fields"), q("Path,ProviderIds,Overview,MediaSources,DateCreated")}, {q("enableImageTypes"), q("Primary")}, {q("sortBy"), q("SortName")},
                                {q("startIndex"), QString::number(start)}, {q("limit"), QString::number(kPage)}};
    if (missing) query << qMakePair(q("isMissing"), q("true"));
    if (!m_parent.isEmpty()) query << qMakePair(q("parentId"), m_parent);
    m_jelly->get(q("/Items"), query, [this, round, start, missing](const JellyfinClient::Answer& a) {
        if (round != m_round) return;
        if (!a.ok() && !missing) return failCheck(whyOf(a));
        struct Read {
            QList<Media> media;
            int total = 0, count = 0;
        };
        // Read beside the window: a page of films with all their streams is a lot of text.
        QThreadPool::globalInstance()->start([self = QPointer<LibraryChecker>(this), round, start, missing, body = a.ok() ? a.body : QByteArray()] {
            Read r;
            const QJsonObject o = QJsonDocument::fromJson(body).object();
            const QJsonArray items = o.value(q("Items")).toArray();
            r.total = o.value(q("TotalRecordCount")).toInt();
            r.count = int(items.size());
            r.media.reserve(items.size());
            for (const QJsonValue& v : items) r.media << parseMedia(v.toObject());
            QMetaObject::invokeMethod(qApp, [self, round, start, missing, r] {
                if (!self || self->m_round != round) return;
                LibraryChecker& c = *self;
                if (missing) {
                    QSet<QString> have;
                    for (const Media& m : std::as_const(c.m_in.media)) have.insert(m.item.id);
                    for (const Media& m : r.media)
                        if (m.missing && !have.contains(m.item.id)) c.m_in.media << m;
                } else {
                    c.m_in.media << r.media;
                    c.m_total = r.total;
                }
                const int now = start + r.count;
                if (r.count > 0 && now < r.total) {
                    if (!missing) c.say(QStringLiteral("Asking Jellyfin: %1 of %2 titles…").arg(core::fmt::count(now), core::fmt::count(r.total)), double(now) / r.total);
                    return c.askItems(now, missing);
                }
                if (!missing) return c.askItems(0, true);      // the episodes it knows of, but has no file for
                c.m_mediaDone = true;
                c.partDone();
            }, Qt::QueuedConnection);
        });
    }, 90000);
}

void LibraryChecker::readFiles()
{
    if (!m_mediaDone) say(QStringLiteral("Reading the files of %1 and asking Jellyfin…").arg(m_server.name));
    else say(QStringLiteral("Reading the files of %1…").arg(m_server.name));
    const int round = m_round;
    QList<Folder> of;                                      // as Jellyfin has them
    for (const core::jelly::Library& l : std::as_const(m_libraries))
        if (isFilmLibrary(l.kind) && (m_scope.library.isEmpty() || l.name == m_scope.library))
            for (const QString& f : l.folders) of << Folder{f, l.kind, l.name};
    QList<Folder> own;                                     // as this app has them
    for (const Folder& f : ownFolders())
        if (m_scope.library.isEmpty() || f.name == m_scope.library) own << f;
    const QString server = m_server.name;
    m_conn->run<Found>([of, own, server, stop = m_stop](core::SshSession& s) {
        Found r;
        const auto stopped = [stop] { return stop->load(); };
        const auto read = [&](const QList<Folder>& folders) {
            QStringList l;
            for (const Folder& f : folders) l << f.path;
            QByteArray out;
            int code = 0;
            QString error;
            r.folders = folders;
            r.listing = {};
            if (!s.look(remote::stoppable(listCommand(l)), &out, nullptr, &code, &error, stopped)) {
                r.error = lost(server);
                return false;
            }
            r.listing = parseListing(out);
            if (!r.listing.whole) {
                r.error = QStringLiteral("%1 didn't give the whole list of files. The programs “find” and “printf” of a usual Linux are needed there.").arg(server);
                return false;
            }
            return true;
        };
        if (!of.isEmpty()) {
            QByteArray out;
            int code = 0;
            QString error;
            if (!s.look(core::jelly::mountsCommand(), &out, nullptr, &code, &error, stopped)) {
                r.error = lost(server);
                return r;
            }
            r.mounts = QString::fromUtf8(out);
            QList<Folder> there;
            for (Folder f : of) {
                if (const QString p = core::jelly::onServer(f.path, r.mounts); !p.isEmpty()) f.path = p;
                while (f.path.size() > 1 && f.path.endsWith(QLatin1Char('/'))) f.path.chop(1);
                there << f;
            }
            if (!read(there)) return r;
            if (r.listing.missing.size() < there.size()) {
                r.ok = true;
                return r;
            }
            r.notes << QStringLiteral("Jellyfin's folders aren't on %1, so the folders set in Packrat were looked through.").arg(server);
        }
        if (own.isEmpty()) {
            r.error = QStringLiteral("Packrat doesn't know where the films are on %1. The server's settings have a list for its media folders.").arg(server);
            return r;
        }
        r.ok = read(own);
        return r;
    }, [this, round](const Found& r) {
        if (round != m_round) return;
        if (!r.ok) return failCheck(r.error);
        m_in.listing = r.listing;
        m_in.folders = r.folders;
        m_in.folders.removeIf([&r](const Folder& f) { return r.listing.missing.contains(f.path); });
        m_mounts = r.mounts;
        m_new.notes = r.notes;
        for (const QString& p : r.listing.missing) m_new.notes << QStringLiteral("%1 isn't on %2.").arg(p, m_server.name);
        if (r.listing.gaps) m_new.notes << q("Some folders couldn't be read, so nothing is said about them.");
        m_filesDone = true;
        partDone();
    });
}

void LibraryChecker::partDone()
{
    if (!m_mediaDone) return say(m_total > 0 ? QStringLiteral("Asking Jellyfin: %1 of %2 titles…").arg(core::fmt::count(m_in.media.size()), core::fmt::count(m_total)) : q("Asking Jellyfin…"));
    if (!m_filesDone) return say(QStringLiteral("Reading the files of %1…").arg(m_server.name));
    compare();
}

void LibraryChecker::compare()
{
    say(q("Comparing…"));
    m_in.hasFiles = m_new.files;
    m_in.hasMedia = m_new.media;
    if (!m_new.files) {                                    // the folders' names, for the list
        m_in.folders.clear();
        for (const core::jelly::Library& l : std::as_const(m_libraries))
            for (const QString& f : l.folders) m_in.folders << Folder{f, l.kind, l.name};
    }
    m_in.stop = m_stop.get();
    const int round = m_round;
    const QString titles = appdata::folder().isEmpty() ? QString() : QDir(appdata::folder()).filePath(q("imdb/titles.sqlite"));
    QThreadPool::globalInstance()->start([self = QPointer<LibraryChecker>(this), round, stop = m_stop, in = m_in, r = m_new, mounts = m_mounts, titles]() mutable {
        // Jellyfin in Docker has other names for the folders: from here on they are the server's.
        const auto here = [&mounts](QString& path) {
            if (const QString p = core::jelly::onServer(path, mounts); !p.isEmpty()) path = p;
        };
        if (!mounts.isEmpty())
            for (Media& m : in.media) {
                here(m.item.path);
                for (Version& v : m.versions)
                    for (QString& p : v.paths) here(p);
            }
        std::shared_ptr<core::ImdbIndex> index;
        if (!titles.isEmpty() && QFile::exists(titles)) index = std::make_shared<core::ImdbIndex>(titles);
        if (index && index->isOpen())
            in.known = [index](const core::Release& of) {
                const QList<core::ImdbTitle> l = index->find(of.title, of.year, of.kind, 1);
                return l.isEmpty() ? core::MediaMatch{} : core::MediaMatch{of.kind, l.first().id, l.first().title, l.first().year};
            };
        r.findings = look(in);
        r.hasFilms = in.hasFiles && in.hasMedia;
        r.whole = filmFiles(in);
        r.copies = copyFiles(r.findings, in.listing);
        r.folders = in.folders;
        for (const Media& m : std::as_const(in.media)) {
            r.films += m.item.type == QLatin1String("Movie");
            r.shows += m.item.type == QLatin1String("Series");
        }
        for (const File& f : std::as_const(in.listing.files)) r.fileCount += f.type == 'f';
        r.at = QDateTime::currentDateTime();
        in.known = {};
        index.reset();                                     // (its database belongs to this thread)
        QMetaObject::invokeMethod(qApp, [self, round, r] {
            if (!self || self->m_round != round) return;
            self->m_report = r;
            self->m_in = {};
            self->m_new = {};
            self->keep();
            self->end();
            emit self->changed();
            emit self->checked(true, {});
        }, Qt::QueuedConnection);
    });
}

// ---------------------------------------------------------------------------------------------------------------
// To the Trash

QString LibraryChecker::whyNot(const QStringList& paths) const
{
    if (const QString locked = ReadOnly::why(m_server.name); !locked.isEmpty()) return locked;
    const QString now = m_converting ? m_converting(paths) : QString();
    return now.isEmpty() && m_held ? m_held(m_server.name, paths) : now;
}

void LibraryChecker::toTrash(const QList<Finding>& all, Then then)
{
    Outcome o;
    o.before = m_report.findings;
    QStringList going;
    for (const Finding& f : all) going << f.path;
    if (const QString why = whyNot(going); isBusy() || !m_conn->isOpen() || !why.isEmpty()) {
        o.error = !why.isEmpty() ? why : isBusy() ? q("Something else is still being done.") : QStringLiteral("Packrat isn't connected to %1.").arg(m_server.name);
        return then(o);
    }
    begin(Trashing, q("Looking whether they are still as they were…"));
    const int round = m_round;
    const QString server = m_server.name;
    m_conn->run<Outcome>([self = QPointer<LibraryChecker>(this), all, o, round, server, stop = m_stop](core::SshSession& s) mutable {
        const auto stopped = [stop] { return stop->load(); };
        for (qsizetype at = 0; at < all.size(); at += kBatch) {
            const QList<Finding> some = all.mid(at, kBatch);
            const auto rest = [&](const QString& why) {
                for (const Finding& f : all.mid(at)) o.stayed << qMakePair(f.name, why);
            };
            if (stopped()) {
                o.stopped = true;
                break;
            }
            QStringList paths;
            for (const Finding& f : some) paths << f.path;
            QByteArray out, err;
            int code = 0;
            QString error;
            // Each time right before they go: is it still what was found?
            if (!s.look(stillCommand(paths), &out, nullptr, &code, &error)) {
                o.error = lost(server);
                rest(o.error);
                break;
            }
            const QHash<QString, QString> stay = changedSince(some, out);
            paths.clear();
            QHash<QString, QString> names;
            for (const Finding& f : some) {
                if (stay.contains(f.path)) {
                    o.stayed << qMakePair(f.name, stay.value(f.path));
                } else {
                    paths << f.path;
                    names.insert(f.path, f.name);
                }
            }
            if (paths.isEmpty()) continue;
            out.clear();
            const bool ran = s.exec(remote::stoppable(remote::trashCommand(paths)), &out, &err, &code, &error, stopped);
            const remote::Trashed t = remote::parseTrashed(QString::fromUtf8(out));
            for (const remote::TrashItem& i : t.moved) {
                o.trashed << i;
                ++o.done;
                names.remove(i.originalPath);
            }
            if (!ran && stopped()) continue;                             // (what didn't go any more is still in the list: that says enough)
            const QString why = !ran ? lost(server) : !t.stayed.isEmpty() ? q("Its drive has no Trash, and none could be made there. Files can move it to another one's.") : whyOf(err, q("The server didn't move it."));
            for (const QString& p : std::as_const(paths))
                if (names.contains(p)) o.stayed << qMakePair(names.value(p), why);
            if (!ran) {
                o.error = lost(server);
                for (const Finding& f : all.mid(at + kBatch)) o.stayed << qMakePair(f.name, o.error);
                break;
            }
            const int done = int(qMin(at + kBatch, all.size())), of = int(all.size());
            QMetaObject::invokeMethod(qApp, [self, round, done, of] {
                if (self && self->m_round == round && !*self->m_stop) self->say(QStringLiteral("Moving to the Trash: %1 of %2…").arg(core::fmt::count(done), core::fmt::count(of)), double(done) / of);
            }, Qt::QueuedConnection);
        }
        o.stopped = o.stopped || stopped();
        return o;
    }, [this, then](const Outcome& o) {
        QStringList paths;
        for (const remote::TrashItem& i : o.trashed) paths << i.originalPath;
        gone(paths);
        if (!paths.isEmpty()) keep();
        end();
        if (!paths.isEmpty()) emit changed();
        then(o);
    });
}

void LibraryChecker::lookAtCopies(const QList<Copies>& l, std::function<void(const QString& error, const Removal& bare, const Removal& also)> then)
{
    QStringList folders, roots, going;
    for (const Copies& c : l) {
        folders += foldersOf(c.of);
        for (const int i : c.away)
            if (i >= 0 && i < c.of.versions.size()) going += c.of.versions.at(i).paths;
    }
    folders.removeDuplicates();
    for (const Folder& f : m_report.folders) roots << f.path;
    if (const QString why = whyNot(going); isBusy() || !m_conn->isOpen() || !why.isEmpty())
        return then(!why.isEmpty() ? why : isBusy() ? q("Something else is still being done.") : QStringLiteral("Packrat isn't connected to %1.").arg(m_server.name), {}, {});
    begin(LookingUp, q("Looking at the files as they are now…"));
    struct Looked {
        QString error;
        Removal bare, also;
    };
    m_conn->run<Looked>([l, folders, roots, stop = m_stop, server = m_server.name](core::SshSession& s) {
        Looked r;
        QByteArray out;
        int code = 0;
        QString error;
        const auto stopped = [stop] { return stop->load(); };
        const bool ok = s.look(remote::stoppable(listCommand(folders)), &out, nullptr, &code, &error, stopped);
        const Listing now = parseListing(out);
        if (!ok || !now.whole) {
            r.error = ok ? q("The server didn't give the whole list of files.") : lost(server);
            return r;
        }
        // A folder goes as one only when the server counts as many files in it as the list has: else its files go one by one.
        QSet<QString> open;
        for (int round = 0; round < 6 && !stopped(); ++round) {
            r.bare = r.also = {};
            for (Removal* to : {&r.bare, &r.also})
                for (const Copies& c : l) {
                    const Removal one = removalOf(c.of, c.away, to == &r.also, now.files, roots, open);
                    to->go += one.go;
                    to->stays += one.stays;
                    to->files += one.files;
                    to->videos += one.videos;
                    to->left += one.left;
                    to->texts += one.texts;
                    to->linked += one.linked;
                    to->size += one.size;
                }
            for (Removal* to : {&r.bare, &r.also})                  // what something may still be writing stays: said before
                for (Finding& f : to->go) {
                    qint64 newest = f.modified;
                    for (const File& x : f.isDir ? now.files : QList<File>())
                        if (x.type == 'f' && x.path.startsWith(f.path + QLatin1Char('/'))) newest = qMax(newest, x.modified);
                    f.busy = now.now > 0 && newest > now.now - kFresh;
                }
            QStringList ask;
            for (Removal* to : {&r.bare, &r.also})
                for (const Finding& f : std::as_const(to->go))
                    if (f.isDir && !ask.contains(f.path)) ask << f.path;
            if (ask.isEmpty()) return r;
            qint64 clock = 0;
            out.clear();
            if (!s.look(stillCommand(ask), &out, nullptr, &code, &error)) break;
            const QList<Seen> seen = seenNow(int(ask.size()), out, &clock);
            const qsizetype before = open.size();
            for (Removal* to : {&r.bare, &r.also})
                for (Finding& f : to->go) {
                    if (!f.isDir) continue;
                    const Seen& x = seen.at(ask.indexOf(f.path));
                    if (clock <= 0 || x.type != 'd' || x.closed || x.count != f.count || x.size != f.size) open.insert(f.path);
                    else f.modified = x.modified;
                }
            if (open.size() == before) return r;
        }
        r.error = lost(server);
        return r;
    }, [this, then](const Looked& r) {
        const bool stopped = *m_stop;
        end();
        then(stopped ? q("Stopped. Nothing was moved.") : r.error, r.bare, r.also);
    });
}

void LibraryChecker::copiesToTrash(const Removal& r, Then then)
{
    Outcome none;
    none.before = m_report.findings;
    if (const QString why = whyNot(r.files); isBusy() || !m_conn->isOpen() || !why.isEmpty() || r.stays.isEmpty() || r.go.isEmpty()) {
        none.error = !why.isEmpty() ? why : isBusy() ? q("Something else is still being done.") : !m_conn->isOpen() ? QStringLiteral("Packrat isn't connected to %1.").arg(m_server.name) : q("Nothing can go.");
        return then(none);
    }
    begin(Trashing, q("Looking whether the one that is kept is there…"));
    m_conn->run<QString>([stays = r.stays, files = r.files, server = m_server.name](core::SshSession& s) {
        QSet<QString> kept;                                     // which files these are on their drive
        const QStringList all = stays + files;
        for (qsizetype at = 0; at < all.size(); at += kBatch) {
            const QStringList some = all.mid(at, kBatch);
            QByteArray out;
            int code = 0;
            QString error;
            qint64 now = 0;
            if (!s.look(stillCommand(some), &out, nullptr, &code, &error)) return lost(server);
            const QList<Seen> seen = seenNow(int(some.size()), out, &now);
            if (now <= 0) return lost(server);
            for (qsizetype i = 0; i < some.size(); ++i) {
                const Seen& x = seen.at(i);
                if (at + i < stays.size()) {
                    if (x.type != 'f' || x.size <= 0) return QStringLiteral("%1, which is to be kept, isn't there any more, so nothing was moved. Check again.").arg(nameOf(some.at(i)));
                    kept.insert(x.file);
                } else if (x.type == 'f' && (x.file.isEmpty() || kept.contains(x.file))) {
                    // Another path to the one that stays, such as a linked folder: it would go as well.
                    return QStringLiteral("%1 is the same file as one that is to be kept, so nothing was moved.").arg(nameOf(some.at(i)));
                }
            }
        }
        return QString();
    }, [this, go = r.go, none, then](const QString& wrong) mutable {
        end();
        if (wrong.isEmpty()) return toTrash(go, std::move(then));
        none.error = wrong;
        then(none);
    });
}

void LibraryChecker::restore(const Outcome& was, Then then)
{
    Outcome o;
    if (const QString why = ReadOnly::why(m_server.name); isBusy() || !m_conn->isOpen() || !why.isEmpty()) {
        o.error = !why.isEmpty() ? why : isBusy() ? q("Something else is still being done.") : QStringLiteral("Packrat isn't connected to %1.").arg(m_server.name);
        return then(o);
    }
    begin(Restoring, q("Putting them back…"));
    const QString server = m_server.name;
    m_conn->run<Outcome>([items = was.trashed, o, server](core::SshSession& s) mutable {
        QByteArray out, err;
        int code = 0;
        QString error;
        if (!s.exec(remote::restoreCommand(items), &out, &err, &code, &error)) {
            o.error = lost(server);
            return o;
        }
        QStringList failed;
        for (const QString& line : QString::fromUtf8(out).split(QLatin1Char('\n')))
            if (line.startsWith(QLatin1String("FAIL\t")) || line.startsWith(QLatin1String("EXISTS\t"))) failed << line.section(QLatin1Char('\t'), 1);
        for (const remote::TrashItem& i : std::as_const(items)) {
            if (failed.contains(i.originalPath)) o.stayed << qMakePair(nameOf(i.originalPath), whyOf(err, q("There is something with that name now.")));
            else ++o.done;
        }
        return o;
    }, [this, was, then](const Outcome& o) {
        if (o.error.isEmpty() && o.stayed.isEmpty()) take(was.before);
        keep();
        end();
        emit changed();
        then(o);
    });
}

// ---------------------------------------------------------------------------------------------------------------
// New names

void LibraryChecker::withFiles(const QStringList& roots, std::function<void(bool, const QString&, const QList<File>&)> then)
{
    if (isBusy() || !m_conn->isOpen()) return then(false, isBusy() ? q("Something else is still being done.") : QStringLiteral("Packrat isn't connected to %1.").arg(m_server.name), {});
    begin(Renaming, q("Looking at the files as they are now…"));
    struct Read {
        Listing l;
        bool ok = false;
    };
    m_conn->run<Read>([roots, stop = m_stop](core::SshSession& s) {
        Read r;
        QByteArray out;
        int code = 0;
        QString error;
        r.ok = s.look(remote::stoppable(listCommand(roots)), &out, nullptr, &code, &error, [stop] { return stop->load(); });
        r.l = parseListing(out);
        return r;
    }, [this, then](const Read& r) {
        const bool stopped = *m_stop;
        end();
        if (stopped) return then(false, {}, {});
        then(r.ok && r.l.whole, r.ok ? q("The server didn't give the whole list of files.") : lost(m_server.name), r.l.files);
    });
}

void LibraryChecker::rename(const Plan& p, bool scan, Then then)
{
    Outcome o;
    o.before = m_report.findings;
    QStringList going;
    for (const Move& m : p.moves) going << m.from;
    if (const QString why = whyNot(going); isBusy() || !m_conn->isOpen() || !why.isEmpty()) {
        o.error = !why.isEmpty() ? why : isBusy() ? q("Something else is still being done.") : QStringLiteral("Packrat isn't connected to %1.").arg(m_server.name);
        return then(o);
    }
    begin(Renaming, q("Renaming…"));
    const int round = m_round;
    const QString server = m_server.name;
    m_conn->run<Outcome>([self = QPointer<LibraryChecker>(this), p, o, round, server, stop = m_stop](core::SshSession& s) mutable {
        const auto stopped = [stop] { return stop->load(); };
        for (qsizetype at = 0; at < p.folders.size() && !stopped(); at += kBatch) {
            const QStringList some = p.folders.mid(at, kBatch);      // (one within another comes after it)
            QString command, error;
            for (qsizetype i = 0; i < some.size(); ++i) command += QStringLiteral("mkdir -- %1 2>/dev/null && echo MADE %2; ").arg(core::shellQuote(some.at(i)), QString::number(i));
            QByteArray out, err;
            int code = 0;
            if (!s.exec(command + QStringLiteral("true"), &out, &err, &code, &error)) {
                o.error = lost(server);
                return o;
            }
            const QStringList lines = QString::fromUtf8(out).split(QLatin1Char('\n'));
            for (qsizetype i = 0; i < some.size(); ++i)
                if (lines.contains(QStringLiteral("MADE %1").arg(i))) o.made << some.at(i);   // (one that couldn't be made says so at the files that go in)
            if (const qsizetype done = at + some.size(), of = p.folders.size(); of > kBatch)
                QMetaObject::invokeMethod(qApp, [self, round, done, of] {
                    if (self && self->m_round == round && !*self->m_stop) self->say(QStringLiteral("Making folders: %1 of %2…").arg(core::fmt::count(done), core::fmt::count(of)));
                }, Qt::QueuedConnection);
        }
        for (qsizetype at = 0; at < p.moves.size(); at += kBatch) {
            const QList<Move> some = p.moves.mid(at, kBatch);
            if (stopped()) break;
            QList<QPair<QString, QString>> pairs;
            for (const Move& m : some) pairs << qMakePair(m.from, m.to);
            QByteArray out, err;
            int code = 0;
            QString error;
            const bool ran = s.exec(remote::movePairsCommand(pairs), &out, &err, &code, &error);     // (not cut in half: a batch is quick)
            const QStringList lines = QString::fromUtf8(out).split(QLatin1Char('\n'));
            for (const Move& m : some) {
                if (!ran || lines.contains(QStringLiteral("FAIL\t") + m.from) || lines.contains(QStringLiteral("EXISTS\t") + m.from)) {
                    o.stayed << qMakePair(nameOf(m.from), ran ? whyOf(err, q("The server didn't rename it.")) : lost(server));
                } else {
                    o.moved << m;
                    if (!m.isDir) ++o.done;
                }
            }
            if (!ran) {
                o.error = lost(server);
                for (const Move& m : p.moves.mid(at + kBatch)) o.stayed << qMakePair(nameOf(m.from), o.error);
                break;
            }
            const int done = int(qMin(at + kBatch, p.moves.size())), of = int(p.moves.size());
            QMetaObject::invokeMethod(qApp, [self, round, done, of] {
                if (self && self->m_round == round && !*self->m_stop) self->say(QStringLiteral("Renaming: %1 of %2…").arg(core::fmt::count(done), core::fmt::count(of)), double(done) / of);
            }, Qt::QueuedConnection);
        }
        o.stopped = stopped();
        // Folders made for files that didn't come (stopped, or the server refused): away again, or the next check lists them
        // as left over. rmdir takes only empty ones.
        if (o.error.isEmpty()) {
            QSet<QString> used;
            for (const Move& m : std::as_const(o.moved))
                for (QString in = m.to.section(QLatin1Char('/'), 0, -2); !in.isEmpty() && !used.contains(in); in = in.section(QLatin1Char('/'), 0, -2)) used.insert(in);
            QString command;
            for (qsizetype i = o.made.size() - 1; i >= 0; --i)
                if (!used.contains(o.made.at(i))) command += QLatin1Char(' ') + core::shellQuote(o.made.takeAt(i));
            QByteArray out;
            int code = 0;
            QString error;
            if (!command.isEmpty()) s.exec(QStringLiteral("rmdir --") + command + QStringLiteral(" 2>/dev/null"), &out, nullptr, &code, &error);
        }
        return o;
    }, [this, p, scan, then](const Outcome& o) {
        // What has its new name isn't one Jellyfin can't match any more.
        QSet<QString> done;
        for (const Move& m : o.moved) done.insert(m.from);
        m_report.findings.removeIf([&done](const Finding& f) { return f.kind == Kind::Names && done.contains(f.path); });
        renamed(o.moved);
        if (!o.moved.isEmpty()) keep();
        end();
        if (!o.moved.isEmpty()) emit changed();
        if (scan && !o.moved.isEmpty()) tellJellyfin();
        then(o);
    });
}

void LibraryChecker::tellJellyfin()
{
    if (m_jelly && m_jelly->state() == JellyfinClient::Ready && m_jelly->isAdmin()) m_jelly->change("POST", q("/Library/Refresh"), {}, {}, {}, {});
}

void LibraryChecker::converted(const QString& path, const QString& now, qint64 size)
{
    m_report.findings.removeIf([&path](const Finding& f) { return f.kind == Kind::Heavy && f.path == path; });
    // What the other lists know of this file is the old one's: one of them says which file of a film goes to the Trash.
    for (Finding& f : m_report.findings) {
        if (f.path == path && f.size > 0 && size > 0) f.size = size;
        for (Version& v : f.versions) {
            for (Episode& e : v.episodes)
                if (e.path == path && size > 0) {
                    v.size += size - e.size;
                    e.size = size;
                }
            if (v.isShow() || v.path() != path || v.paths.size() != 1) continue;
            m_before.insert(now, v);
            if (size > 0) {
                v.size = size;
                v.bitRate = v.ticks > 0 ? qint64(double(size) * 8 / (double(v.ticks) / 1e7)) : 0;
            }
            v.container = now.endsWith(QLatin1String(".mkv"), Qt::CaseInsensitive) ? q("mkv") : q("mp4");
            for (core::jelly::Stream& s : v.streams) {
                if (s.type == QLatin1String("Video") && !playsVideo(s)) {
                    s.codec = q("h264");
                    s.bits = 8;
                    s.range = q("SDR");
                    s.bitRate = 0;
                } else if (s.type == QLatin1String("Audio") && !playsSound(s.codec)) {
                    s.codec = q("aac");
                    s.channels = qMin(s.channels, 6);
                    s.bitRate = 0;
                }
            }
        }
        if (f.kind == Kind::Twice) f.size = couldGo(f.versions, Keep::Better);
    }
    if (now != path) renamed({Move{path, now}});
    keep();
    emit changed();
    tellJellyfin();
}

void LibraryChecker::unconverted(const Finding& f, const QString& now)
{
    if (m_before.contains(now)) {
        const Version was = m_before.take(now);
        for (Finding& x : m_report.findings) {
            if (x.path == now && x.size > 0 && was.size > 0) x.size = was.size;
            for (Version& v : x.versions) {
                if (v.path() != now) continue;
                v = was;
                v.paths = {now};                                  // (renamed() gives it its old one)
            }
            if (x.kind == Kind::Twice) x.size = couldGo(x.versions, Keep::Better);
        }
    }
    if (now != f.path) renamed({Move{now, f.path}});
    if (!f.path.isEmpty() && !f.id.isEmpty() && std::none_of(m_report.findings.cbegin(), m_report.findings.cend(), [&f](const Finding& x) { return x.id == f.id; })) m_report.findings << f;
    keep();
    emit changed();
    tellJellyfin();
}

void LibraryChecker::renameBack(const Outcome& was, Then then)
{
    Outcome o;
    QStringList going;
    for (const Move& m : was.moved) going << m.to;
    if (const QString why = whyNot(going); isBusy() || !m_conn->isOpen() || !why.isEmpty()) {
        o.error = !why.isEmpty() ? why : isBusy() ? q("Something else is still being done.") : QStringLiteral("Packrat isn't connected to %1.").arg(m_server.name);
        return then(o);
    }
    begin(RenamingBack, q("Giving the files their old names back…"));
    const QString server = m_server.name;
    m_conn->run<Outcome>([was, o, server](core::SshSession& s) mutable {
        for (qsizetype end = was.moved.size(); end > 0; end -= kBatch) {
            const qsizetype from = qMax(qsizetype(0), end - kBatch);
            QList<QPair<QString, QString>> pairs;
            for (qsizetype i = end - 1; i >= from; --i) pairs << qMakePair(was.moved.at(i).to, was.moved.at(i).from);
            QByteArray out, err;
            int code = 0;
            QString error;
            if (!s.exec(remote::movePairsCommand(pairs), &out, &err, &code, &error)) {
                o.error = lost(server);
                return o;
            }
            const QStringList lines = QString::fromUtf8(out).split(QLatin1Char('\n'));
            for (const auto& [to, back] : std::as_const(pairs)) {
                if (lines.contains(QStringLiteral("FAIL\t") + to) || lines.contains(QStringLiteral("EXISTS\t") + to)) o.stayed << qMakePair(nameOf(to), whyOf(err, q("The server didn't rename it.")));
                else ++o.done;
            }
        }
        // The folders made for the new names, if they are empty again (rmdir takes no other).
        for (qsizetype i = was.made.size() - 1; i >= 0; --i) {
            QByteArray out;
            int code = 0;
            QString error;
            if (!s.exec(QStringLiteral("rmdir -- ") + core::shellQuote(was.made.at(i)) + QStringLiteral(" 2>/dev/null"), &out, nullptr, &code, &error)) break;
        }
        return o;
    }, [this, was, then](const Outcome& o) {
        if (o.error.isEmpty() && o.stayed.isEmpty()) take(was.before);
        keep();
        end();
        emit changed();
        then(o);
    });
}

// ---------------------------------------------------------------------------------------------------------------
// Looking up again in Jellyfin

void LibraryChecker::findMatches(const QList<Finding>& l, std::function<void(const QList<Lookup>&, const QString&)> then)
{
    if (isBusy() || !m_jelly || m_jelly->state() != JellyfinClient::Ready) return then({}, isBusy() ? q("Something else is still being done.") : q("Packrat isn't signed in to Jellyfin."));
    m_lookups.clear();
    for (const Finding& f : l) {
        Lookup x;
        x.of = f;
        m_lookups << x;
    }
    m_at = 0;
    m_matches = std::move(then);
    begin(Searching, q("Asking Jellyfin…"));
    searchNext();
}

void LibraryChecker::searchNext()
{
    if (m_at >= m_lookups.size()) {
        const auto then = std::exchange(m_matches, {});
        const QList<Lookup> l = m_lookups;
        end();
        if (then) then(l, {});
        return;
    }
    say(QStringLiteral("Searching %1 of %2: %3").arg(m_at + 1).arg(m_lookups.size()).arg(m_lookups.at(m_at).of.name), double(m_at) / double(m_lookups.size()));
    const int round = m_round;
    const Finding f = m_lookups.at(m_at).of;
    m_jelly->get(q("/Items/") + f.item, {{q("userId"), m_jelly->userId()}}, [this, round, f](const JellyfinClient::Answer& a) {
        if (round != m_round) return;
        Lookup& x = m_lookups[m_at];
        const core::jelly::Item i = core::jelly::parseItem(a.json().object());
        if (!a.ok() || i.id.isEmpty()) {
            x.problem = a.status == 404 ? q("Jellyfin doesn't have it any more.") : whyOf(a);
            ++m_at;
            return searchNext();
        }
        if (!i.ids.isEmpty()) {                            // it is known which one it is: only what is missing is fetched
            x.again = true;
            ++m_at;
            return searchNext();
        }
        // By what its name says: "the.stranger.1946" is The Stranger from 1946.
        const core::Release r = core::parseRelease(i.name + (i.year > 0 ? QStringLiteral(" (%1)").arg(i.year) : QString()));
        QJsonObject info{{q("Name"), r.title.isEmpty() ? i.name : r.title}};
        const int year = i.year > 0 ? i.year : r.year;
        if (year > 0) info[q("Year")] = year;
        const QString title = core::normalizeTitle(info.value(q("Name")).toString());
        m_jelly->send("POST", q("/Items/RemoteSearch/") + (f.itemType == QLatin1String("Series") ? q("Series") : q("Movie")), {},
                      QJsonDocument(QJsonObject{{q("SearchInfo"), info}, {q("ItemId"), f.item}, {q("IncludeDisabledProviders"), true}}).toJson(QJsonDocument::Compact), [this, round, title, year](const JellyfinClient::Answer& b) {
            if (round != m_round) return;
            Lookup& y = m_lookups[m_at];
            const QList<core::jelly::Match> all = core::jelly::parseMatches(b.json());
            int same = 0;
            for (const core::jelly::Match& m : all) {
                if (core::normalizeTitle(m.name) != title || (year > 0 && qAbs(m.year - year) > 1)) continue;
                if (++same == 1) y.match = m;
            }
            if (!b.ok()) y.problem = whyOf(b);
            else if (all.isEmpty()) y.problem = q("Nothing was found.");
            else if (same == 0 || (year == 0 && same > 1)) {
                y.match = {};
                y.problem = q("Nothing has just this name and year. Choose it on the Jellyfin page.");
            }
            ++m_at;
            searchNext();
        }, 60000);
    });
}

void LibraryChecker::lookUp(const QList<Lookup>& l, Then then)
{
    m_outcome = {};
    m_outcome.before = m_report.findings;
    if (isBusy() || !m_jelly || m_jelly->state() != JellyfinClient::Ready || !m_jelly->isAdmin()) {
        m_outcome.error = isBusy() ? q("Something else is still being done.") : q("Packrat isn't signed in to Jellyfin as an administrator.");
        return then(m_outcome);
    }
    m_lookups = l;
    m_at = 0;
    m_then = std::move(then);
    begin(LookingUp, q("Looking up…"));
    lookUpNext();
}

void LibraryChecker::lookUpNext()
{
    if (m_at >= m_lookups.size() || *m_stop) {
        m_outcome.stopped = m_at < m_lookups.size();
        const Then then = std::exchange(m_then, {});
        if (m_outcome.done > 0) keep();
        end();
        if (m_outcome.done > 0) emit changed();
        if (then) then(m_outcome);
        return;
    }
    const Lookup x = m_lookups.at(m_at);
    say(QStringLiteral("Looking up %1 of %2: %3").arg(m_at + 1).arg(m_lookups.size()).arg(x.of.name), double(m_at) / double(m_lookups.size()));
    const int round = m_round;
    const auto done = [this, round, x](const JellyfinClient::Answer& a) {
        if (round != m_round) return;
        if (a.ok()) {
            ++m_outcome.done;
            m_report.findings.removeIf([&x](const Finding& f) { return f.id == x.of.id; });      // the next check says whether it helped
        } else {
            m_outcome.stayed << qMakePair(x.of.name, whyOf(a));
        }
        ++m_at;
        lookUpNext();
    };
    if (x.again)
        m_jelly->send("POST", QStringLiteral("/Items/%1/Refresh").arg(x.of.item), {{q("metadataRefreshMode"), q("FullRefresh")}, {q("imageRefreshMode"), q("FullRefresh")}, {q("replaceAllMetadata"), q("false")}, {q("replaceAllImages"), q("false")}}, {}, done, 60000);
    else
        m_jelly->send("POST", q("/Items/RemoteSearch/Apply/") + x.of.item, {{q("replaceAllImages"), q("true")}}, QJsonDocument(x.match.all).toJson(QJsonDocument::Compact), done, 120000);
}

// ---------------------------------------------------------------------------------------------------------------
// Missing subtitles

void LibraryChecker::readSubtitles(const core::subtitles::Hit& h, std::function<void(const QByteArray&, const QString&)> then)
{
    if (!m_jelly || (m_jelly->state() != JellyfinClient::Ready && m_jelly->state() != JellyfinClient::Away)) return then({}, q("Sign in on the Jellyfin page first."));
    m_jelly->get(q("/Providers/Subtitles/Subtitles/") + QString::fromLatin1(QUrl::toPercentEncoding(h.id)), {}, [h, then](const JellyfinClient::Answer& a) {
        const QString by = h.by.isEmpty() ? q("the site they are from") : h.by;
        if (a.ok()) {
            const bool good = core::subtitles::isSubtitles(a.body, core::subtitles::formatOf(h));
            return then(good ? a.body : QByteArray(), good ? QString() : QStringLiteral("What came from %1 isn't a file with subtitles.").arg(by));
        }
        if (a.status == 403) return then({}, q("This user of Jellyfin isn't allowed to fetch subtitles. An administrator can allow it."));
        if (a.status >= 500) return then({}, QStringLiteral("Jellyfin couldn't get them from %1. Often the downloads of the day are used up, or the plugin has no account yet.").arg(by));
        then({}, whyOf(a));
    }, 60000);
}

void LibraryChecker::fetchSubtitles(const QList<Subtitles>& l, Then then)
{
    Outcome o;
    QStringList beside;
    for (const Subtitles& s : l) beside << s.film;
    if (const QString why = whyNot(beside); isBusy() || !m_conn->isOpen() || !why.isEmpty()) {
        o.error = !why.isEmpty() ? why : isBusy() ? q("Something else is still being done.") : QStringLiteral("Packrat isn't connected to %1.").arg(m_server.name);
        return then(o);
    }
    begin(Fetching, q("Getting the subtitles…"));
    m_fetches = l;
    m_outcome = o;
    m_then = std::move(then);
    m_at = m_failedInRow = 0;
    fetchNext();
}

void LibraryChecker::fetchNext()
{
    // Twice in a row it didn't work: the downloads of the day are used up, most likely. The other ones aren't tried.
    if (m_failedInRow >= 2)
        for (; m_at < m_fetches.size(); ++m_at) m_outcome.stayed << qMakePair(core::subtitles::fileName(nameOf(m_fetches.at(m_at).film), m_fetches.at(m_at).language, m_fetches.at(m_at).hit), q("It wasn't tried any more, after two that didn't work."));
    m_outcome.stopped = *m_stop && m_at < m_fetches.size();
    if (*m_stop || m_at >= m_fetches.size() || !m_outcome.error.isEmpty()) {
        const Then then = std::exchange(m_then, {});
        const Outcome o = std::exchange(m_outcome, {});
        m_fetches.clear();
        if (o.done > 0) keep();
        end();
        if (o.done > 0) {
            tellItems(o.items);
            emit changed();
        }
        if (then) then(o);
        return;
    }
    const Subtitles s = m_fetches.at(m_at);
    say(m_fetches.size() == 1 ? q("Getting the subtitles…") : QStringLiteral("Getting subtitles %1 of %2: %3").arg(m_at + 1).arg(m_fetches.size()).arg(nameOf(s.film)), m_fetches.size() == 1 ? -1 : double(m_at) / double(m_fetches.size()));
    if (!s.text.isEmpty()) return writeBeside(s, s.text);
    readSubtitles(s.hit, [this, s, round = m_round, self = QPointer<LibraryChecker>(this)](const QByteArray& text, const QString& problem) {
        if (!self || round != m_round) return;
        if (!problem.isEmpty()) {
            m_outcome.stayed << qMakePair(core::subtitles::fileName(nameOf(s.film), s.language, s.hit), problem);
            ++m_failedInRow;
            ++m_at;
            return fetchNext();
        }
        writeBeside(s, text);
    });
}

void LibraryChecker::writeBeside(const Subtitles& s, const QByteArray& text)
{
    struct Wrote {
        QString path, problem;
        bool lost = false;
    };
    const QString server = m_server.name;
    m_conn->run<Wrote>([s, text, server](core::SshSession& ssh) {
        const auto no = [&](const QString& why) { return ssh.lost() ? Wrote{{}, lost(server), true} : Wrote{{}, why}; };
        const QString folder = s.film.section(QLatin1Char('/'), 0, -2) + QLatin1Char('/'), name = nameOf(s.film);
        core::RemoteEntry film;
        QString error;
        if (!ssh.stat(s.film, &film, &error)) return no(q("The film isn't where it was at the check."));
        if (film.isDir) return no(q("The film is a whole disc in a folder: there is no place beside it."));
        for (int n = 1; n <= 20; ++n) {
            const QString path = folder + core::subtitles::fileName(name, s.language, s.hit, n);
            core::RemoteEntry there;
            if (ssh.stat(path, &there, &error)) continue;                 // never over a file that is there
            if (ssh.lost()) return no({});
            const qint64 now = QDateTime::currentSecsSinceEpoch();
            bool made = false;
            if (ssh.writeNew(path, text, &error, &made)) {
                // Whoever may read the film may read them too: Jellyfin is another user there.
                QString none;
                ssh.setTime(path, now, int((film.permissions & 0666) | 0600), &none);
                return Wrote{path, {}};
            }
            const QString why = error;
            if (ssh.lost()) return no({});
            QString none;
            // Begun and not finished (a full drive): that half file is this one's own, and nothing else is ever taken away.
            if (made) ssh.removeFile(path, &none);
            else if (ssh.stat(path, &there, &none)) continue;             // somebody else made one with that name just now
            return no(QStringLiteral("They couldn't be saved beside the film: %1").arg(why));
        }
        return no(q("There are many subtitles beside it already."));
    }, [this, s, size = text.size(), round = m_round](const Wrote& w) {
        if (round != m_round) return;
        if (!w.problem.isEmpty()) {
            m_outcome.stayed << qMakePair(core::subtitles::fileName(nameOf(s.film), s.language, s.hit), w.problem);
            if (w.lost) m_outcome.error = w.problem;
        } else {
            m_failedInRow = 0;
            gotSubtitles(s, w.path, size);
        }
        ++m_at;
        fetchNext();
    });
}

void LibraryChecker::gotSubtitles(const Subtitles& s, const QString& path, qint64 size)
{
    ++m_outcome.done;
    m_outcome.written << qMakePair(path, size);
    if (!s.item.isEmpty() && !m_outcome.items.contains(s.of.item)) m_outcome.items << s.of.item;
    for (qsizetype i = m_report.findings.size() - 1; i >= 0; --i) {
        const Finding f = m_report.findings.at(i);
        // Text beside a film whose own subtitles are pictures: nothing has to be converted for them any more.
        const bool pictures = f.kind == Kind::Heavy && f.path == s.film && f.what.startsWith(q("Subtitles"));
        if (!pictures && (f.kind != Kind::Subtitles || f.item != s.of.item || !languagesOf(f).contains(s.language))) continue;
        if (std::none_of(m_outcome.before.cbegin(), m_outcome.before.cend(), [&f](const Finding& x) { return x.id == f.id; })) m_outcome.before << f;
        const Finding left = without(f, s.language);
        if (pictures || left.what.isEmpty()) m_report.findings.removeAt(i);
        else m_report.findings[i] = left;
    }
}

void LibraryChecker::dropSubtitles(const Outcome& was, Then then)
{
    Outcome o;
    if (const QString why = ReadOnly::why(m_server.name); isBusy() || !m_conn->isOpen() || !why.isEmpty()) {
        o.error = !why.isEmpty() ? why : isBusy() ? q("Something else is still being done.") : QStringLiteral("Packrat isn't connected to %1.").arg(m_server.name);
        return then(o);
    }
    begin(Restoring, q("Moving them to the Trash…"));
    const QString server = m_server.name;
    m_conn->run<Outcome>([written = was.written, o, server](core::SshSession& s) mutable {
        QStringList paths, going;
        for (const auto& [path, size] : written) paths << path;
        QByteArray out, err;
        int code = 0;
        QString error;
        qint64 now = 0;
        if (!s.look(stillCommand(paths), &out, nullptr, &code, &error)) {
            o.error = lost(server);
            return o;
        }
        const QList<Seen> seen = seenNow(int(paths.size()), out, &now);
        for (qsizetype i = 0; i < paths.size(); ++i) {
            if (seen.at(i).type == 'f' && seen.at(i).size == written.at(i).second) going << paths.at(i);
            else o.stayed << qMakePair(nameOf(paths.at(i)), seen.at(i).type == '-' ? q("It isn't there any more.") : q("It was changed since, so it stays."));
        }
        if (going.isEmpty()) return o;
        out.clear();
        if (!s.exec(remote::trashCommand(going), &out, &err, &code, &error)) {
            o.error = lost(server);
            return o;
        }
        for (const remote::TrashItem& i : remote::parseTrashed(QString::fromUtf8(out)).moved) {
            going.removeAll(i.originalPath);
            o.trashed << i;
            ++o.done;
        }
        for (const QString& p : std::as_const(going)) o.stayed << qMakePair(nameOf(p), whyOf(err, q("The server didn't move it.")));
        return o;
    }, [this, was, then](const Outcome& o) {
        if (o.error.isEmpty() && o.stayed.isEmpty())
            for (const Finding& f : was.before) {
                m_report.findings.removeIf([&f](const Finding& x) { return x.id == f.id; });
                m_report.findings << f;
            }
        keep();
        end();
        if (o.done > 0) tellItems(was.items);
        emit changed();
        then(o);
    });
}

void LibraryChecker::tellItems(const QStringList& items)
{
    if (!m_jelly || m_jelly->state() != JellyfinClient::Ready || !m_jelly->isAdmin()) return;
    if (items.size() > 20) return tellJellyfin();
    for (const QString& id : items)
        m_jelly->send("POST", QStringLiteral("/Items/%1/Refresh").arg(id), {{q("metadataRefreshMode"), q("Default")}, {q("imageRefreshMode"), q("Default")}, {q("replaceAllMetadata"), q("false")}, {q("replaceAllImages"), q("false")}}, {}, [](const JellyfinClient::Answer&) {}, 60000);
}
