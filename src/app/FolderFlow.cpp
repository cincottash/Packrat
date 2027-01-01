#include "FolderFlow.h"

#include "SshConnection.h"
#include "StagingPage.h"
#include "core/FileKinds.h"
#include "core/Folders.h"
#include "core/RemoteOps.h"
#include "core/Staging.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QThread>

using namespace core;

FolderFlow& FolderFlow::it()
{
    static FolderFlow f;
    return f;
}

// ---------------------------------------------------------------------------------------------------------------
// The links

QString FolderFlow::usualStaging()
{
    const QStringList qb = StagingPage::qbittorrentFolders();
    return qb.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) : qb.first();
}

QString FolderFlow::usualSource(const QString& staging)
{
    return staging.isEmpty() ? QString() : QDir(QFileInfo(QDir::cleanPath(staging)).absolutePath()).filePath(QStringLiteral("Ready for Jellyfin"));
}

const SshProfile* FolderFlow::server(const Settings& s, const QString& name)
{
    for (const SshProfile& p : s.servers)
        if (p.name == name) return &p;
    return nullptr;
}

namespace {
// The media folders of the server, while no target folder was chosen. One folder alone that is called Movies: the one above
// it, or the shows would have no place.
QList<links::Target> usualTargets(const Settings& s)
{
    const SshProfile* p = FolderFlow::server(s, s.links.server);
    if (!p && !s.servers.isEmpty()) p = &s.servers.first();
    QList<links::Target> out;
    if (!p) return out;
    const QList<MediaFolder> media = p->media();
    for (const MediaFolder& m : media) {
        if (m.holds == QLatin1String("music")) continue;
        const bool alone = media.size() == 1 && m.holds.isEmpty() && !links::holdsByName(m.path).isEmpty();
        out << links::Target{p->name, alone ? parentRemote(m.path) : m.path};
    }
    return out;
}
QString keyOf(const QString& source, const QString& item) { return QDir::cleanPath(source) + QLatin1Char('|') + item; }
}  // namespace

QString FolderFlow::holds(const Settings& s, const Target& t)
{
    if (const SshProfile* p = t.server.isEmpty() ? nullptr : server(s, t.server))
        for (const MediaFolder& m : p->media())
            if (m.path == t.path && !m.holds.isEmpty()) return m.holds;
    return links::holdsByName(t.path);
}

FolderFlow::Links FolderFlow::of(const Settings& s)
{
    return links::complete(s.links, s.links.staging.isEmpty() ? usualStaging() : QString(), &FolderFlow::usualSource,
                           s.links.usualTargets ? ::usualTargets(s) : QList<Target>(), [&s](const Target& t) { return holds(s, t); });
}

void FolderFlow::change(Settings& s, int parts, const std::function<void(Links&)>& how)
{
    const Links now = of(s);
    Links next = s.links;
    if ((parts & Staging) && next.staging.isEmpty()) next.staging = now.staging;
    if ((parts & (Sources | Targets)) && next.sources.isEmpty()) next.sources = {Source{}};
    if (parts & Sources)
        for (qsizetype i = 0; i < next.sources.size(); ++i) next.sources[i].path = now.sources.value(i).path;
    if ((parts & Targets) && next.usualTargets) {
        next.targets = now.targets;
        for (qsizetype i = 0; i < next.sources.size(); ++i) next.sources[i].targets = now.sources.value(i).targets;
        next.usualTargets = false;
    }
    how(next);
    if (next == s.links) return;
    s.links = next;
    emit edited();
    emit changed();
}

void FolderFlow::serverRenamed(Settings& s, const QString& from, const QString& to)
{
    if (from == to || from.isEmpty()) return;
    Links l = s.links;
    if (l.server == from) l.server = to;
    for (Target& t : l.targets)
        if (t.server == from) t.server = to;
    for (Source& one : l.sources)
        for (Target& t : one.targets)
            if (t.server == from) t.server = to;
    for (auto it = s.chosenTargets.begin(); it != s.chosenTargets.end(); ++it) {
        Target t = links::targetFrom(it.value().toObject());
        if (t.server != from) continue;
        t.server = to;
        it.value() = links::toJson(t);
    }
    QJsonObject rooms;
    for (auto it = s.targetRooms.begin(); it != s.targetRooms.end(); ++it)
        rooms.insert(it.key().startsWith(from + QLatin1Char(':')) ? to + it.key().mid(from.size()) : it.key(), it.value());
    s.targetRooms = rooms;
    if (l == s.links) return;
    s.links = l;
    emit edited();
    emit changed();
}

// ---------------------------------------------------------------------------------------------------------------
// Targets

QList<FolderFlow::Target> FolderFlow::targetsFor(const Settings& s, const Source& from, const QString& name)
{
    QList<Target> out;
    for (const Target& t : from.targets)
        if (links::goesTo(from, name, holds(s, t))) out << t;
    return out;
}

QString FolderFlow::placeOf(const Settings& s, const Source& from, const Target& t, const QString& name) { return t.placeOf(links::nameAt(from, name, holds(s, t))); }

QString FolderFlow::shown(const Target& t) { return t.server.isEmpty() ? QDir::toNativeSeparators(t.path) : t.path; }
QString FolderFlow::longName(const Target& t) { return t.server.isEmpty() ? shown(t) : QStringLiteral("%1 on %2").arg(t.path, t.server); }

QString FolderFlow::problem(const Settings& s, const Target& t)
{
    if (t.path.trimmed().isEmpty()) return QStringLiteral("No folder is chosen.");
    if (t.server.isEmpty()) return folderProblem(t.path);
    if (!server(s, t.server)) return s.servers.isEmpty() ? QStringLiteral("Add a server first.") : QStringLiteral("There is no server %1 any more.").arg(t.server);
    if (!t.path.startsWith(QLatin1Char('/'))) return QStringLiteral("A folder on the server starts with a /, such as /srv/media.");
    return {};
}

// ---------------------------------------------------------------------------------------------------------------
// Which of several

std::optional<FolderFlow::Target> FolderFlow::chosen(const Settings& s, const QString& source, const QString& item)
{
    const QJsonValue v = s.chosenTargets.value(keyOf(source, item));
    return v.isObject() ? std::optional(links::targetFrom(v.toObject())) : std::nullopt;
}

void FolderFlow::choose(Settings& s, const QString& source, const QString& item, const Target& t)
{
    if (chosen(s, source, item) == t) return;
    s.chosenTargets.insert(keyOf(source, item), links::toJson(t));
    emit edited();
    emit chosenChanged();
}

void FolderFlow::forget(Settings& s, const QString& source, const QString& item)
{
    const QString key = keyOf(source, item);
    if (!s.chosenTargets.contains(key)) return;
    s.chosenTargets.remove(key);
    emit edited();
    emit chosenChanged();
}

std::optional<FolderFlow::Target> FolderFlow::goesTo(const Settings& s, const Source& from, const QString& name)
{
    const QList<Target> all = targetsFor(s, from, name);
    if (all.size() == 1) return all.first();
    const auto t = chosen(s, from.path, links::itemOf(links::fullName(from, name)));
    return t && all.contains(*t) ? t : std::nullopt;           // (one that was unlinked meanwhile is asked about again)
}

// ---------------------------------------------------------------------------------------------------------------
// Room

FolderFlow::Room FolderFlow::room(const Settings& s, const Target& t) const
{
    if (t.server.isEmpty()) return m_roomsHere.value(t.path);
    const QJsonObject o = s.targetRooms.value(t.placeOf({})).toObject();
    Room r;
    if (o.isEmpty()) return r;
    r.free = qint64(o.value(QLatin1String("free")).toDouble(-1));
    r.drive = o.value(QLatin1String("drive")).toString();
    r.when = QDateTime::fromString(o.value(QLatin1String("when")).toString(), Qt::ISODate);
    return r;
}

void FolderFlow::setRoom(Settings& s, const Target& t, const Room& r)
{
    if (r.free < 0) return;
    if (t.server.isEmpty()) {
        m_roomsHere.insert(t.path, r);
        emit roomsChanged();
        return;
    }
    const Room was = room(s, t);
    s.targetRooms.insert(t.placeOf({}), QJsonObject{{QStringLiteral("free"), double(r.free)}, {QStringLiteral("drive"), r.drive},
                                                    {QStringLiteral("when"), QDateTime::currentDateTime().toString(Qt::ISODate)}});
    emit edited();
    if (was.free != r.free || was.drive != r.drive) emit roomsChanged();
}

FolderFlow::Room FolderFlow::askRoom(SshSession& s, const QString& folder)
{
    Room r;
    r.free = remote::freeSpace(s, folder, &r.drive);
    return r;
}

void FolderFlow::askRooms(Settings& s, SshConnection* conn, const QString& server)
{
    QList<Target> which;
    for (const Target& t : of(s).targets)
        if (t.server == server) which << t;
    if (which.isEmpty() || !conn || !conn->isOpen()) return;
    conn->run<QList<Room>>([which](SshSession& ssh) {
        QList<Room> rooms;
        for (const Target& t : which) rooms << (ssh.lost() ? Room() : askRoom(ssh, t.path));
        return rooms;
    }, [this, &s, which](const QList<Room>& rooms) {
        for (qsizetype i = 0; i < which.size() && i < rooms.size(); ++i) setRoom(s, which.at(i), rooms.at(i));
    });
}

// ---------------------------------------------------------------------------------------------------------------
// What is in them

void FolderFlow::look(const Settings& s)
{
    const Links l = of(s);
    const int mine = ++m_looks;
    struct Seen { QHash<QString, Fact> facts; QHash<QString, Room> rooms; };
    QThread* t = QThread::create([this, l, mine] {
        Seen seen;
        const auto there = [](const QString& folder, bool own) {
            Fact f;
            f.known = true;
            f.problem = folderProblem(folder);
            if (f.problem.isEmpty() && own && !QFileInfo(folder).isDir()) f.problem = QStringLiteral("This folder isn't there now.");
            return f;
        };
        for (const QString& folder : l.staging) {
            Fact f = there(folder, true);
            if (f.problem.isEmpty())
                for (const StagedName& n : listStaging(folder))
                    f.videos += l.sourceOf(n.path) < 0 || l.stagingOf(n.path) < 0 || l.sources.at(l.sourceOf(n.path)).path.size() < folder.size();
            seen.facts.insert(folder, f);
        }
        for (const Source& one : l.sources) {
            Fact f = there(one.path, false);                   // (it is made with the first files)
            if (f.problem.isEmpty() && QFileInfo(one.path).isDir()) {
                const QDir base(one.path);
                QDirIterator it(one.path, QDir::Files, QDirIterator::Subdirectories);
                while (it.hasNext()) {
                    const QString file = it.next();
                    if (files::kindOf(file, false) != files::Kind::Video) continue;
                    const QString kind = links::kindOf(links::fullName(one, base.relativeFilePath(file)));
                    ++f.videos;
                    f.films += kind == QLatin1String("movies");
                    f.episodes += kind == QLatin1String("tv");
                }
            }
            seen.facts.insert(one.path, f);
        }
        for (const Target& one : l.targets) {
            if (!one.server.isEmpty()) continue;
            seen.facts.insert(one.path, there(one.path, true));
            seen.rooms.insert(one.path, Room{freeSpace(one.path), QStorageInfo(one.path).rootPath(), {}});
        }
        QMetaObject::invokeMethod(qApp, [this, seen, mine] {
            if (mine != m_looks) return;
            m_facts = seen.facts;
            m_roomsHere = seen.rooms;
            emit looked();
        }, Qt::QueuedConnection);
    });
    connect(t, &QThread::finished, t, &QObject::deleteLater);
    t->start();
}
