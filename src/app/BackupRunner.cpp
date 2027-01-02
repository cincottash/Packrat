#include "BackupRunner.h"

#include "Alerts.h"
#include "AppData.h"
#include "JellyfinClient.h"
#include "Jobs.h"
#include "Net.h"
#include "ReadOnly.h"
#include "ServerDialog.h"
#include "SshConnection.h"
#include "core/Format.h"
#include "core/Jellyfin.h"
#include "core/SealedBox.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSet>
#include <QThreadPool>
#include <QUrl>
#include <QUuid>
#include <QWidget>

#include <algorithm>
#include <utility>

using namespace core::backup;
namespace fmt = core::fmt;

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }

const QString kSecret = QStringLiteral("backup");
const QString kNpmFolder = QStringLiteral("Nginx Proxy Manager/");

// Work away from the window's thread, and what came of it back on it, if whoever asked is still there.
template <typename R>
void away(QObject* who, std::function<R()> work, std::function<void(const R&)> then)
{
    QThreadPool::globalInstance()->start([self = QPointer<QObject>(who), work = std::move(work), then = std::move(then)] {
        const R r = work();
        QMetaObject::invokeMethod(qApp, [self, then, r] { if (self) then(r); }, Qt::QueuedConnection);
    });
}

// An address of another machine than this server's. Only if both are numbers: what a name stands for isn't known here.
bool isElsewhere(const QString& address, const core::SshProfile& p, const core::SshRoute& route)
{
    const QString host = QUrl(address.contains(QLatin1String("://")) ? address : QStringLiteral("http://") + address).host();
    const auto number = [](const QString& h) { return h == QLatin1String("localhost") ? QHostAddress(QHostAddress::LocalHost) : QHostAddress(h); };
    const QHostAddress there = number(host);
    if (there.isNull()) return false;
    bool numbers = false;
    for (const QString& h : {p.host, p.tailscaleHost, route.host}) {
        if (h.isEmpty()) continue;
        const QHostAddress own = number(h);
        if (own.isNull()) return false;
        numbers = true;
        if (own == there) return false;
    }
    return numbers;
}

// What Nginx Proxy Manager says about itself, without what is different at every look and without secrets.
QJsonValue calm(const QJsonValue& v)
{
    if (v.isArray()) {
        QJsonArray a;
        for (const QJsonValue& one : v.toArray()) a << calm(one);
        return a;
    }
    if (!v.isObject()) return v;
    QJsonObject o;
    const QJsonObject from = v.toObject();
    static const QSet<QString> restless{q("modified_on"), q("expires_on"), q("nginx_online"), q("nginx_err"), q("owner"), q("avatar")};
    for (auto it = from.begin(); it != from.end(); ++it)
        if (!restless.contains(it.key())) o.insert(it.key(), calm(it.value()));
    return o;
}

struct NpmList {
    const char *path, *file, *name;
};
constexpr NpmList kNpmLists[] = {{"/api/nginx/proxy-hosts", "proxy-hosts.json", "proxy hosts"},
                                 {"/api/nginx/redirection-hosts", "redirection-hosts.json", "redirections"},
                                 {"/api/nginx/dead-hosts", "404-hosts.json", "404 hosts"},
                                 {"/api/nginx/streams", "streams.json", "streams"},
                                 {"/api/nginx/access-lists?expand=items,clients", "access-lists.json", "access lists"},
                                 {"/api/nginx/certificates", "certificates.json", "certificates"}};

}  // namespace

BackupRunner::BackupRunner(Settings& s, QWidget* page) : QObject(page), m_s(s), m_page(page), m_conn(new SshConnection(this)), m_net(new QNetworkAccessManager(this))
{
    m_saveSoon.setSingleShot(true);
    m_saveSoon.setInterval(400);
    connect(&m_saveSoon, &QTimer::timeout, this, [this] { m_s.save(appdata::settingsFile()); });
    m_time.setInterval(30 * 1000);
    connect(&m_time, &QTimer::timeout, this, &BackupRunner::checkTime);
    m_time.start();
    m_password = secrets::load(kSecret);
    connect(&SignIns::all(), &SignIns::worked, this, [this](const QString& name) {
        const core::SshProfile* p = server();
        if (!p || p->name != name || !m_asksSecret || m_connecting || m_sample) return;
        m_asksSecret = false;
        m_error.clear();
        if (m_page->isVisible()) connectNow(true);
        else emit stateChanged();
    });
    connect(&ReadOnly::all(), &ReadOnly::changed, this, &BackupRunner::stateChanged);
    connect(&ReadOnly::all(), &ReadOnly::renamed, this, [this](const QString& from, const QString& to) {
        if (m_s.backupServer == from) m_s.backupServer = to;
        for (QString& line : m_s.backupExtra)
            if (line.section(QLatin1Char('\t'), 0, 0) == from) line = to + QLatin1Char('\t') + line.section(QLatin1Char('\t'), 1);
        save();
    });
    // A server isn't locked while something is written on it.
    ReadOnly::all().addWork(this, [this](const QString& name) { return m_work == Work::Restoring && m_jobServer == name ? q("Restoring files") : QString(); });
}

BackupRunner::~BackupRunner()
{
    *m_stop = true;
    m_conn->stop();
    m_conn->cut();
}

void BackupRunner::save()
{
    if (!m_sample) m_saveSoon.start();
}

void BackupRunner::setJellyfin(JellyfinClient* c)
{
    m_jelly = c;
    connect(c, &JellyfinClient::stateChanged, this, &BackupRunner::stateChanged);
}

// ---------------------------------------------------------------------------------------------------------------
// The server

const core::SshProfile* BackupRunner::server() const
{
    for (const QString& name : {m_s.backupServer, m_s.currentServer})
        for (const core::SshProfile& p : m_s.servers)
            if (!name.isEmpty() && p.name == name) return &p;
    return m_s.servers.isEmpty() ? nullptr : &m_s.servers.first();
}

void BackupRunner::chooseServer(const QString& name)
{
    if (const core::SshProfile* p = server(); (p && p->name == name) || m_work != Work::None) return;
    const bool was = m_open;
    m_conn->close();
    m_open = m_firstTime = m_asksSecret = false;
    m_error.clear();
    m_there.reset();
    m_now.reset();
    m_npm.clear();
    m_npmWhy.clear();
    m_readProblem.clear();
    m_s.backupServer = name;
    // The time counts from now for this one.
    if (!when().byHand()) m_s.backupSince = now().toString(Qt::ISODate);
    save();
    listAgain();
    emit nowChanged();
    emit stateChanged();
    if (was) connectNow(true);
}

void BackupRunner::serversChanged()
{
    if (m_sample) return;
    const core::SshProfile* p = server();
    if (m_open && m_work == Work::None && (!p || p->name != m_conn->profile().name)) {   // removed, or renamed
        m_conn->close();
        m_open = false;
        m_there.reset();
        m_now.reset();
        emit nowChanged();
    }
    if ((m_asksSecret || m_firstTime) && !m_connecting) {
        m_asksSecret = m_firstTime = false;
        m_error.clear();
        if (m_page->isVisible()) return connectNow(true);
    }
    emit stateChanged();
    emit listChanged();
}

void BackupRunner::connectNow(bool quiet)
{
    const core::SshProfile* chosen = server();
    if (!chosen || m_connecting || m_open || m_sample) return;
    const core::SshProfile p = *chosen;
    m_connecting = true;
    m_quiet = quiet;
    m_firstTime = m_asksSecret = false;
    m_error.clear();
    emit stateChanged();
    const auto done = [this, p](bool ok, const QString& error) { connected(ok, error, p); };
    if (quiet) return connectQuietly(m_conn, p, done);
    connectServer(m_conn, p, m_page, done, [this](const core::SshProfile& changed) {
        storeServer(m_s.servers, changed);
        save();
        emit serverEdited();
    }, true);
}

void BackupRunner::connected(bool ok, const QString& error, const core::SshProfile& p)
{
    m_connecting = false;
    auto then = std::exchange(m_then, {});
    const core::SshProfile* now = server();
    if (ok && (!now || now->name != p.name)) {   // another one was chosen meanwhile
        m_conn->close();
        ok = false;
    }
    m_open = ok;
    if (ok) {
        m_conn->clearStop();
        if (!m_s.backupConnects) {
            m_s.backupConnects = true;
            save();
        }
    } else {
        m_firstTime = error == notTrusted();
        m_asksSecret = wantsSecret(p, error);
        m_error = wasCancelled(error) ? QString() : error;
    }
    emit stateChanged();
    if (then) then(ok, error);
    else if (ok) lookAgain();
}

void BackupRunner::disconnectNow()
{
    if (m_work != Work::None) return;
    m_conn->stop();
    m_conn->close();
    m_open = false;
    m_there.reset();
    m_now.reset();
    if (m_s.backupConnects) {
        m_s.backupConnects = false;
        save();
    }
    emit nowChanged();
    emit stateChanged();
}

void BackupRunner::withConnection(bool quiet, std::function<void(bool, const QString&)> then)
{
    if (m_connecting) {
        // It is being made without a question. If that needs one, and this may ask, it is asked now.
        m_then = [this, quiet, then](bool ok, const QString& error) {
            const core::SshProfile* p = server();
            if (ok || quiet || !p || !(error == notTrusted() || wantsSecret(*p, error))) return then(ok, error);
            m_then = then;
            connectNow(false);
        };
        return;
    }
    if (!m_open) {
        m_then = std::move(then);
        return connectNow(quiet);
    }
    // One that was opened hours ago may be dead by now: then a new one.
    m_conn->run<bool>([](core::SshSession& s) {
        QByteArray out;
        QString why;
        int code = 0;
        return s.look(QStringLiteral("true"), &out, nullptr, &code, &why);
    }, [this, quiet, then](bool alive) {
        if (alive) return then(true, {});
        m_conn->close();
        m_open = false;
        withConnection(quiet, then);
    });
}

QStringList BackupRunner::stacks() const
{
    return m_s.dockerStacks;   // the Docker page's, seen before: also of other servers, whose files just aren't there
}

Wanted BackupRunner::wanted(const QStringList& parts) const
{
    Wanted w;
    w.parts = parts;
    w.extra = extra();
    w.stacks = stacks();
    return w;
}

void BackupRunner::lookIfOlder(int seconds)
{
    if (m_now && !m_reading && m_now->manifest.made.secsTo(now()) > seconds) lookAgain();
}

void BackupRunner::lookAgain()
{
    if (!m_open || m_sample || m_work != Work::None) return;
    if (m_reading) {
        m_again = true;
        return;
    }
    m_reading = true;
    m_npmAsked = npmSignIn();
    m_readProblem.clear();
    emit stateChanged();
    emit nowChanged();
    Wanted w = wanted({kDocker, kNpm, kMore});
    // Whatever one of the backups has is looked for, so that it can be said that it is gone, and not just not found.
    QSet<QString> seen;
    for (const Backup& b : std::as_const(m_backups)) {
        for (const File& f : b.manifest.files)
            if (f.path.startsWith(QLatin1Char('/')) && !seen.contains(f.path)) {
                seen.insert(f.path);
                w.known << f;
            }
        for (const QString& e : b.manifest.extra)
            if (!w.extra.contains(e)) w.extra << e;
    }
    struct Read {
        Survey there;
        std::shared_ptr<Snapshot> now;
        QString why;
    };
    const QString user = m_conn->profile().user, home = m_conn->home(), name = m_conn->profile().name;
    m_conn->run<Read>([w, user, home, stop = m_conn->stopFlag()](core::SshSession& s) {
        Read r;
        const Reach reach = through(s, home, user, [stop] { return bool(*stop); });
        r.there = survey(reach, w);
        if (!r.there.ok) {
            r.why = r.there.why;
            return r;
        }
        auto now = std::make_shared<Snapshot>();
        if (!readFiles(reach, r.there, w, now.get(), &r.why)) return r;
        for (Copy& c : now->files) c.whole.clear();               // (no password stays in memory for this)
        now->keys.clear();
        r.now = now;
        return r;
    }, [this, name](const Read& r) {
        const auto finish = [this, r](const Files& npm, const QString& why) {
            m_reading = false;
            m_npm = npm;
            m_npmWhy = why;
            if (r.now) {
                Snapshot now = *r.now;
                now.manifest.server = server() ? server()->name : QString();
                now.manifest.made = this->now();
                for (const auto& [f, bytes] : npm) {
                    Copy c;
                    c.file = f;
                    c.bytes = bytes;
                    c.file.size = bytes.size();
                    c.file.sum = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
                    now.manifest.files << c.file;
                    now.files << c;
                }
                if (npm.isEmpty())
                    for (const NpmList& l : kNpmLists) now.manifest.missed << Missed{kNpmFolder + q(l.file), kNpm, q(l.file), why.isEmpty() ? q("Packrat isn't signed in to Nginx Proxy Manager.") : why};
                m_now = now;
            } else if (!r.why.isEmpty()) {
                m_readProblem = r.why;
            }
            emit stateChanged();
            emit nowChanged();
            if (std::exchange(m_again, false)) lookAgain();
        };
        const core::SshProfile* p = server();
        if (!p || p->name != name) {                              // another one was chosen meanwhile
            m_reading = false;
            if (std::exchange(m_again, false)) lookAgain();
            return;
        }
        if (r.there.ok) m_there = r.there;
        else if (!m_conn->isOpen()) m_open = false;
        if (r.there.ok && whyNoNpm().isEmpty()) askNpm(finish);
        else finish({}, whyNoNpm());
    });
}

// ---------------------------------------------------------------------------------------------------------------
// What goes in

void BackupRunner::setOn(const QString& part, bool on)
{
    if (isOn(part) == on || m_sample) return;
    if (on) m_s.backupParts << part;
    else m_s.backupParts.removeAll(part);
    save();
    emit stateChanged();
}

QStringList BackupRunner::extra() const
{
    QStringList l;
    const core::SshProfile* p = server();
    for (const QString& line : m_s.backupExtra)
        if (p && line.section(QLatin1Char('\t'), 0, 0) == p->name) l << line.section(QLatin1Char('\t'), 1);
    return l;
}

void BackupRunner::setExtra(const QStringList& paths)
{
    const core::SshProfile* p = server();
    if (!p || m_sample || paths == extra()) return;
    m_s.backupExtra.removeIf([p](const QString& line) { return line.section(QLatin1Char('\t'), 0, 0) == p->name; });
    for (const QString& path : paths) m_s.backupExtra << p->name + QLatin1Char('\t') + path;
    if (!paths.isEmpty() && !isOn(kMore)) m_s.backupParts << QString(kMore);
    save();
    lookAgain();
    emit stateChanged();
}

BackupRunner::Part BackupRunner::part(const QString& key) const
{
    if (m_sample) return m_sample->parts.value(key);
    Part p;
    const auto files = [](qsizetype n) { return fmt::countOf(n, q("file"), q("files")); };
    QStringList closed, away;
    QList<const Spot*> spots;
    if (m_there && key == kMore)
        for (const QString& f : extra())
            if (m_there->gone.contains(f)) away << f;
    if (m_there)
        for (const Spot* s : m_there->of(key)) {
            if (s->way == Spot::Not) closed << s->path;
            else spots << s;
        }
    // Said in its line, and in the tip what could be done about it.
    const auto say = [&p, &closed, &away](const QString& under) {
        p.under = under;
        p.look = !closed.isEmpty() || !away.isEmpty();
        if (!away.isEmpty()) {
            p.under += q(", %1 not there any more").arg(fmt::count(away.size()));
            p.tip += q("\nAdded once, and not there any more: %1. Add Files… takes them out.").arg(away.join(q(", ")));
        }
        if (closed.isEmpty()) return p;
        p.under += q(", %1 can't be read").arg(fmt::count(closed.size()));
        p.tip += q("\nOnly root may read these, so they aren't in the backup: %1. They go in too once the user Packrat signs in as may use sudo without a password.").arg(closed.join(q(", ")));
        return p;
    };
    if (key == kDocker) {
        p.tip = q("The compose files of all stacks, the .env beside each and the files they name under env_file. Passwords in them are left out: only their names stay.");
        if (!m_there) {
            p.under = q("The passwords in them are left out");
            return p;
        }
        const qsizetype n = spots.size();
        if (n) return say(q("%1, the passwords in them are left out").arg(files(n)));
        if (!closed.isEmpty()) p.whyOff = q("Only root may read the compose files on this server.");
        else p.whyOff = m_there->docker.problem.isEmpty() ? q("There are no compose files on this server.") : m_there->docker.problem;
    } else if (key == kNpm) {
        p.tip = q("Its hosts, redirections, streams and access lists as it lists them itself, if Packrat is signed in to it on the Network page, and its files for Nginx. The keys of the certificates are left out.");
        p.under = q("The keys of its certificates are left out");
        if (!m_there) return p;
        qsizetype hosts = 0;
        for (const auto& [f, bytes] : m_npm)
            if (f.path.endsWith(QLatin1String("/proxy-hosts.json"))) hosts = QJsonDocument::fromJson(bytes).array().size();
        if (m_npm.isEmpty())
            for (const Spot* s : std::as_const(spots)) hosts += s->path.contains(QLatin1String("/proxy_host/"));
        if (hosts) p.under = hosts == 1 ? q("1 host, the key of its certificate is left out") : q("%1 hosts, the keys of their certificates are left out").arg(fmt::count(hosts));
        if (!m_there->hasNpm) p.whyOff = q("There is no Nginx Proxy Manager on this server.");
        else if (m_npm.isEmpty() && spots.isEmpty()) p.whyOff = !m_npmWhy.isEmpty() ? m_npmWhy : whyNoNpm().isEmpty() ? q("It has no hosts yet.") : whyNoNpm();
    } else if (key == kJellyfin) {
        p.tip = q("The one thing that writes on the server: Jellyfin makes a backup of its own there, in its backup folder, where it stays. It has Jellyfin's settings, its users and what everybody has watched, so also their scrambled "
                  "passwords and its API keys. One that is less than 6 hours old is taken as it is.");
        p.under = q("Its own backup, made by Jellyfin on the server and copied here");
        p.whyOff = whyNoJellyfin();
    } else if (key == kMore) {
        p.tip = q("fstab, smb.conf, sshd_config, this user's crontab and the systemd units somebody made on this server, as far as they are there, and the files you add.");
        if (!m_there) {
            p.under = q("fstab, smb.conf, crontab, sshd_config and what you add");
            return p;
        }
        QStringList names;
        // What was added first: it is what is looked for here.
        const QStringList own = extra();
        for (const Spot* s : std::as_const(spots))
            if (own.contains(s->path)) names << s->name;
        for (const Spot* s : std::as_const(spots))
            if (!own.contains(s->path)) names << s->name;
        if (names.isEmpty()) {
            p.whyOff = closed.isEmpty() ? q("None of the usual ones is on this server. Add Files… takes any other.") : q("Only root may read the usual ones on this server. Add Files… takes any other.");
            return p;
        }
        p.tip += q("\nHere: %1.").arg(names.join(q(", ")));
        return say(names.size() <= 3 ? names.join(q(", ")) : q("%1, %2 and %3 more").arg(names.at(0), names.at(1), fmt::count(names.size() - 2)));
    } else if (key == kPackrat) {
        p.under = q("Channels, servers, layouts, rules");
        p.tip = q("Packrat's settings and lists on this PC. The passwords it keeps are never in it: they stay in %1.").arg(secrets::where());
    } else if (key == kLocked) {
        p.under = q("Locked with the backup password");
        p.tip = q("The files whose passwords are left out above, whole, and the keys of Nginx Proxy Manager's certificates, locked with the backup password (AES-256). Without the password nobody can open this part, Packrat neither.");
        if (m_password.isEmpty()) p.whyOff = q("Needs a password for the backup.");
    }
    return p;
}

QStringList BackupRunner::partsNow() const
{
    QStringList l;
    for (const QString& key : allParts())
        if (isOn(key) && part(key).whyOff.isEmpty()) l << key;
    return l;
}

QString BackupRunner::amount() const
{
    if (m_sample) return m_sample->amount;
    if (!m_there) return {};
    qint64 bytes = 0, files = 0;
    const QStringList parts = partsNow();
    for (const Spot& s : m_there->spots) {
        if (s.part == kLocked || !parts.contains(s.part) || s.way == Spot::Not) continue;
        ++files;
        bytes += s.there;
    }
    if (parts.contains(kNpm))
        for (const auto& [f, b] : m_npm) {
            ++files;
            bytes += b.size();
        }
    if (parts.contains(kPackrat))
        for (const auto& [f, b] : ownFiles()) {
            ++files;
            bytes += b.size();
        }
    if (parts.contains(kJellyfin)) {                              // about as big as the last one
        ++files;
        for (const Backup& b : m_backups) {
            const auto it = std::find_if(b.manifest.files.cbegin(), b.manifest.files.cend(), [](const File& f) { return f.part == kJellyfin; });
            if (it == b.manifest.files.cend()) continue;
            bytes += it->size;
            break;
        }
    }
    return files ? q("%1, %2").arg(fmt::countOf(files, q("file"), q("files")), fmt::size(bytes)) : QString();
}

void BackupRunner::setPassword(const QString& password, bool keep)
{
    m_password = password;
    if (keep && !password.isEmpty()) secrets::save(kSecret, password);
    else secrets::remove(kSecret);
    if (password.isEmpty()) m_s.backupParts.removeAll(QString(kLocked));
    else if (!isOn(kLocked)) m_s.backupParts << QString(kLocked);
    save();
    emit stateChanged();
}

BackupRunner::Files BackupRunner::ownFiles() const
{
    Files l;
    if (m_sample || appdata::folder().isEmpty()) return l;
    const QDir dir(appdata::folder());
    // By name: on Linux, files with passwords lie in the same folder.
    QStringList names{q("settings.json"), q("channels.json"), q("staging.json"), q("transfer.json"), q("library_check.json"), q("known_hosts")};
    for (const QString& f : QDir(dir.filePath(q("sync"))).entryList({q("*.json")}, QDir::Files)) names << q("sync/") + f;
    for (const QString& name : std::as_const(names)) {
        QFile in(dir.filePath(name));
        if (in.size() > kMostOfOne || !in.open(QIODevice::ReadOnly)) continue;
        File f;
        f.path = q("Packrat/") + name;
        f.part = kPackrat;
        f.name = name;
        f.changed = QFileInfo(in).lastModified();
        l << qMakePair(f, in.readAll());
    }
    return l;
}

QString BackupRunner::whyNoNpm() const
{
    const core::SshProfile* p = server();
    if (!p) return q("There is no server yet.");
    if (m_s.npmUrl.trimmed().isEmpty() || m_s.npmEmail.isEmpty() || secrets::load(q("npm")).isEmpty()) return q("Sign in on the Network page first.");
    if (isElsewhere(m_s.npmUrl.trimmed(), *p, m_conn->route())) return q("The Nginx Proxy Manager on the Network page is on another server.");
    return {};
}

QByteArray BackupRunner::npmSignIn() const
{
    return whyNoNpm().isEmpty() ? QCryptographicHash::hash((m_s.npmUrl.trimmed() + QLatin1Char('\n') + m_s.npmEmail + QLatin1Char('\n') + secrets::load(q("npm"))).toUtf8(), QCryptographicHash::Sha256) : QByteArray();
}

void BackupRunner::seen()
{
    if (m_sample) return;
    // Signed in to Nginx Proxy Manager on its page in the meantime? Then its hosts are asked for now.
    if (m_there && m_there->hasNpm && !m_reading && m_work == Work::None && npmSignIn() != m_npmAsked) lookAgain();
    emit stateChanged();
}

void BackupRunner::askNpm(std::function<void(const Files&, const QString&)> then)
{
    m_npmAsked = npmSignIn();
    QString base = m_s.npmUrl.trimmed();
    if (!base.contains(QLatin1String("://"))) base.prepend(q("http://"));
    while (base.endsWith(QLatin1Char('/'))) base.chop(1);
    QNetworkRequest req(QUrl(base + q("/api/tokens")));
    req.setHeader(QNetworkRequest::ContentTypeHeader, q("application/json"));
    req.setTransferTimeout(15000);
    const QByteArray body = QJsonDocument(QJsonObject{{q("identity"), m_s.npmEmail}, {q("secret"), secrets::load(q("npm"))}}).toJson(QJsonDocument::Compact);
    QNetworkReply* r = m_net->post(req, body);
    connect(r, &QNetworkReply::finished, this, [this, r, base, then] {
        r->deleteLater();
        const QByteArray token = QJsonDocument::fromJson(r->readAll()).object().value(q("token")).toString().toUtf8();
        if (token.isEmpty()) return then({}, r->error() == QNetworkReply::NoError || r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() >= 400
                                                ? q("Nginx Proxy Manager didn't accept the sign-in of the Network page.") : q("Nginx Proxy Manager doesn't answer."));
        struct State {
            Files files;
            QString why;
        };
        auto state = std::make_shared<State>();
        auto next = std::make_shared<std::function<void(size_t)>>();
        *next = [this, base, token, then, state, next](size_t i) {
            if (i >= std::size(kNpmLists)) {
                then(state->files, state->why);
                QTimer::singleShot(0, this, [next] { *next = {}; });   // (it holds itself)
                return;
            }
            QNetworkRequest ask(QUrl(base + q(kNpmLists[i].path)));
            ask.setRawHeader("Authorization", "Bearer " + token);
            ask.setTransferTimeout(15000);
            QNetworkReply* got = m_net->get(ask);
            connect(got, &QNetworkReply::finished, this, [got, i, state, next] {
                got->deleteLater();
                const QJsonDocument d = QJsonDocument::fromJson(got->readAll());
                if (got->error() == QNetworkReply::NoError && d.isArray()) {
                    File f;
                    f.path = kNpmFolder + q(kNpmLists[i].file);
                    f.name = q(kNpmLists[i].file);
                    f.part = kNpm;
                    state->files << qMakePair(f, core::secrettext::leaveOutOfJson(QJsonDocument(calm(d.array()).toArray()).toJson()));
                } else if (state->why.isEmpty()) {
                    state->why = q("Nginx Proxy Manager didn't list its %1.").arg(q(kNpmLists[i].name));
                }
                if (*next) (*next)(i + 1);
            });
        };
        (*next)(0);
    });
}

QString BackupRunner::whyNoJellyfin() const
{
    const core::SshProfile* p = server();
    if (!p) return q("There is no server yet.");
    if (m_there && !m_there->hasJellyfin) return q("There is no Jellyfin on this server.");
    if (!m_jelly || !m_jelly->isSignedIn()) return q("Sign in as an administrator on the Jellyfin page.");
    if (isElsewhere(m_jelly->address(), *p, m_conn->route())) return q("The Jellyfin you are signed in to is on another server.");
    if (!m_jelly->isAdmin()) return q("Only an administrator of Jellyfin can have it made. Sign in as one on the Jellyfin page.");
    if (!m_jelly->info().version.isEmpty() && !m_jelly->atLeast(10, 11)) return q("This needs Jellyfin 10.11 or newer.");
    if (const QString locked = ReadOnly::why(p->name); !locked.isEmpty()) return locked;
    return {};
}

void BackupRunner::askJellyfin(std::function<void(const QString&, const QString&)> then)
{
    m_jelly->get(q("/Backup"), {}, [this, self = QPointer<BackupRunner>(this), then](const JellyfinClient::Answer& a) {
        if (!self) return;
        if (!a.ok()) return then({}, a.status == 404 ? q("This needs Jellyfin 10.11 or newer.") : q("Jellyfin doesn't answer. %1").arg(a.error));
        const QList<core::jelly::Backup> there = core::jelly::parseBackups(a.json());
        if (!there.isEmpty() && there.first().made.isValid() && there.first().made.secsTo(QDateTime::currentDateTime()) < 6 * 3600 && there.first().holds.contains(q("Settings and Users")))
            return then(there.first().path, {});
        if (*m_stop) return then({}, q("Stopped."));
        if (const QString no = whyNoJellyfin(); !no.isEmpty()) return then({}, no);
        report(q("Jellyfin is making its backup"), -1);
        // On the server: this is the one thing a backup has written there, and only because its box is ticked.
        const QJsonObject what{{q("Database"), true}, {q("Metadata"), false}, {q("Subtitles"), false}, {q("Trickplay"), false}};
        m_jelly->send("POST", q("/Backup/Create"), {}, QJsonDocument(what).toJson(QJsonDocument::Compact), [self, then](const JellyfinClient::Answer& made) {
            if (!self) return;
            const QString path = made.json().object().value(q("Path")).toString();
            if (made.ok() && !path.isEmpty()) return then(path, {});
            then({}, made.status >= 500 ? q("Jellyfin couldn't make its backup. Often that is the room: it wants 5 GB free where it keeps its own files.") : q("Jellyfin couldn't make its backup. %1").arg(made.error));
        }, 30 * 60 * 1000);
    });
}

// ---------------------------------------------------------------------------------------------------------------
// When

void BackupRunner::setFolder(const QString& folder)
{
    const QString f = folder.trimmed().isEmpty() ? QString() : QDir::cleanPath(QDir::fromNativeSeparators(folder.trimmed()));
    if (f == m_s.backupFolder || m_sample) return;
    m_s.backupFolder = f;
    m_olderStay.clear();
    m_tryAgain = {};
    save();
    listAgain();
    emit stateChanged();
}

void BackupRunner::setWhen(const When& w)
{
    if (w == when() || m_sample) return;
    m_s.backupWhen = keyOf(w);
    if (w.isCustom()) m_s.backupRepeat = w.often;
    m_s.backupSince = now().toString(Qt::ISODate);
    m_tryAgain = {};
    save();
    emit stateChanged();
}

void BackupRunner::changed()
{
    save();
    emit stateChanged();
}

void BackupRunner::checkTime()
{
    if (m_sample || m_work != Work::None || when().byHand() || !server() || m_s.backupFolder.isEmpty()) return;
    const QDateTime t = now();
    if (m_tryAgain.isValid() && t < m_tryAgain && m_tryAgain < t.addSecs(2 * 3600)) return;
    if (!isDue(when(), QDateTime::fromString(m_s.backupSince, Qt::ISODate), QDateTime::fromString(m_s.backupRan, Qt::ISODate), t)) return;
    backUp(q("itself"));
}

// ---------------------------------------------------------------------------------------------------------------
// A backup

QString BackupRunner::whyNoBackup() const
{
    if (!server() && !m_sample) return q("Add a server on the Files page first.");
    if (m_work == Work::BackingUp) return q("A backup is being made.");
    if (m_work == Work::Restoring) return q("Files are being restored.");
    if (m_sample) return {};
    if (m_s.backupFolder.isEmpty()) return q("Choose a folder for the backups first.");
    if (m_there ? partsNow().isEmpty() : m_s.backupParts.isEmpty()) return q("Tick what goes in first.");
    return {};
}

QString BackupRunner::whyNoFolder() const
{
    return m_sample || m_s.backupFolder.isEmpty() || QFileInfo(m_s.backupFolder).isDir() ? QString() : q("The folder for the backups isn't there now.");
}

void BackupRunner::setWork(Work w)
{
    m_work = w;
    if (w == Work::None) {
        m_doing.clear();
        m_share = -1;
        m_stopping = false;
    }
    emit stateChanged();
}

void BackupRunner::report(const QString& detail, double share)
{
    if (m_work == Work::None) return;
    m_doing = detail;
    m_share = share;
    const bool restoring = m_work == Work::Restoring;
    Jobs::Job j;
    j.id = m_job;
    j.page = q("backup");
    j.icon = q("backup");
    j.title = (restoring ? q("Restore on %1") : q("Server Config Backup of %1")).arg(m_jobServer);
    j.detail = detail;
    j.share = share;
    j.telling = m_s.backupTell;
    j.stop = [this] { stop(); };
    j.stopTip = restoring ? q("Stop. What is written already stays so.") : q("Stop. The backups made before stay as they are.");
    if (!restoring) j.again = [this] { backUp(m_how); };
    Jobs::it()->set(this, j);
    emit stateChanged();
}

std::function<void(const QString&, double)> BackupRunner::teller()
{
    auto last = std::make_shared<QElapsedTimer>();
    auto text = std::make_shared<QString>();
    return [self = QPointer<BackupRunner>(this), last, text, stop = m_stop](const QString& what, double share) {
        const bool other = text->section(QLatin1Char(' '), 0, 0) != what.section(QLatin1Char(' '), 0, 0);
        if (last->isValid() && last->elapsed() < 150 && !other) return;
        last->start();
        *text = what;
        QMetaObject::invokeMethod(qApp, [self, what, share, stop] { if (self && self->m_stop == stop) self->report(what, share); }, Qt::QueuedConnection);
    };
}

void BackupRunner::backUp(const QString& how)
{
    if (m_sample || !whyNoBackup().isEmpty()) return;
    m_stop = std::make_shared<std::atomic_bool>(false);
    m_how = how;
    m_jobServer = server()->name;
    m_job = q("backup/") + m_jobServer;
    setWork(Work::BackingUp);
    report(m_open ? q("Looking for the files") : q("Connecting"), -1);
    run(how);
}

void BackupRunner::run(const QString& how)
{
    withConnection(how == QLatin1String("itself"), [this, how](bool ok, const QString& error) {
        if (*m_stop) return failed(how, q("Stopped."), false);
        if (!ok) return failed(how, wasCancelled(error) && how != QLatin1String("itself") ? QString() : error, true);
        report(q("Looking for the files"), -1);
        // All parts are looked for: which of them are possible is known after that.
        QStringList looked = m_s.backupParts;
        const Wanted w = wanted(looked);
        const QString user = m_conn->profile().user, home = m_conn->home();
        const auto stop = m_stop;
        m_conn->run<Survey>([w, user, home, stop](core::SshSession& s) { return survey(through(s, home, user, [stop] { return bool(*stop); }), w); }, [this, how, w, user, home, stop](const Survey& there) {
            if (*stop) return failed(how, q("Stopped."), false);
            if (!there.ok) return failed(how, there.why, true);
            m_there = there;
            auto j = std::make_shared<core::backup::Job>();
            j->folder = m_s.backupFolder;
            j->about.server = m_jobServer;
            j->about.made = now();
            j->about.how = how;
            j->survey = there;
            j->wanted = w;
            const auto make = [this, how, j, user, home, stop] {
                if (*stop) return failed(how, q("Stopped."), false);
                // One that was ticked and can't be had now is said in the backup, not left out in silence. (Not signed in to
                // Nginx Proxy Manager: its files are taken.)
                QStringList parts;
                // (Its drive isn't mounted: a backup without what the one before had takes no older one's place.)
                const auto hadBefore = [this](const QString& key) {
                    return std::any_of(m_backups.cbegin(), m_backups.cend(), [&](const Backup& b) {
                        return b.good && b.manifest.server == m_jobServer && std::any_of(b.manifest.files.cbegin(), b.manifest.files.cend(), [&key](const core::backup::File& f) { return f.part == key; });
                    });
                };
                for (const QString& key : allParts()) {
                    if (!isOn(key)) continue;
                    const QString no = part(key).whyOff;
                    if (no.isEmpty() || key == kLocked) parts << key;
                    else if ((key == kDocker && (!m_there->docker.problem.isEmpty() || hadBefore(key))) || (key == kJellyfin && m_there->hasJellyfin)) j->missed << Missed{{}, key, partName(key), no};
                }
                j->wanted.parts = parts;
                j->password = m_password;
                if (parts.contains(kPackrat)) {
                    if (!appdata::settingsFile().isEmpty()) m_s.save(appdata::settingsFile());
                    j->more << ownFiles();
                }
                const auto tell = teller();
                m_conn->run<Made>([j, user, home, stop, tell](core::SshSession& s) { return core::backup::make(through(s, home, user, [stop] { return bool(*stop); }), *j, tell); },
                                  [this, how](const Made& m) { ended(how, m); });
            };
            const auto jelly = [this, j, make] {
                if (!isOn(kJellyfin) || !part(kJellyfin).whyOff.isEmpty()) return make();
                report(q("Asking Jellyfin"), -1);
                askJellyfin([j, make](const QString& path, const QString& why) {
                    j->jellyfin = path;
                    if (path.isEmpty()) j->missed << Missed{{}, kJellyfin, partName(kJellyfin), why};
                    make();
                });
            };
            if (!isOn(kNpm) || !there.hasNpm || !whyNoNpm().isEmpty()) return jelly();
            report(q("Asking Nginx Proxy Manager"), -1);
            askNpm([this, j, jelly](const Files& files, const QString& why) {
                m_npm = files;
                m_npmWhy = why;
                j->more << files;
                if (!why.isEmpty()) j->missed << Missed{kNpmFolder + q("hosts"), kNpm, q("The hosts of Nginx Proxy Manager"), why};
                jelly();
            });
        });
    });
}

void BackupRunner::failed(const QString& how, const QString& why, bool noServer)
{
    const bool stopped = *m_stop;
    const QString server = m_jobServer, job = m_job;
    if (noServer && !m_conn->isOpen()) m_open = false;
    setWork(Work::None);
    if (stopped || why.isEmpty()) {
        Jobs::it()->drop(job);
        // One that was stopped by hand isn't started again by itself before its next time.
        if (stopped && how == QLatin1String("itself")) {
            m_s.backupRan = now().toString(Qt::ISODate);
            save();
        }
        if (stopped) emit told(q("Stopped. No backup was made."), {}, {});
        return;
    }
    m_problem = why;
    if (how == QLatin1String("itself")) m_tryAgain = now().addSecs(3600);
    Jobs::it()->failed(job, why, q("%1 wasn't backed up").arg(server));
    emit told(q("No backup was made. %1").arg(why), q("err"), {});
    emit stateChanged();
}

void BackupRunner::ended(const QString& how, const Made& m)
{
    if (!m.ok) return failed(how, m.why, true);
    const QString server = m_jobServer, job = m_job;
    m_problem.clear();
    m_tryAgain = {};
    if (how == QLatin1String("itself")) {
        m_s.backupRan = now().toString(Qt::ISODate);
        save();
    }
    setWork(Work::None);
    const QString amount = q("%1, %2").arg(fmt::countOf(m.manifest.files.size(), q("file"), q("files")), fmt::size(m.manifest.size()));
    QStringList missed;
    for (const Missed& x : m.manifest.missed) missed << q("%1: %2").arg(x.path.isEmpty() ? x.name : x.path, x.why);
    Jobs::it()->done(job, missed.isEmpty() ? amount : q("%1, %2 not in it").arg(amount, fmt::count(missed.size())), q("%1 is backed up").arg(server));

    Alerts::it()->setLastBackup(server, m.manifest.made);
    if (missed.isEmpty()) emit told(q("Backed up: %1.").arg(amount), q("ok"), {});
    else emit told(missed.size() == 1 ? q("Backed up: %1. Not in it: %2.").arg(amount, m.manifest.missed.first().name) : q("Backed up: %1. %2 aren't in it.").arg(amount, fmt::count(missed.size())), q("warn"), missed.join(QLatin1Char('\n')));
    tidy(server);
    lookAgain();
}

void BackupRunner::stop()
{
    if (m_work == Work::None || m_stopping) return;
    m_stopping = true;
    *m_stop = true;
    emit stateChanged();
    if (m_work == Work::Restoring) return;                        // (never cut off while it may be writing)
    if (m_connecting) return m_conn->cut();
    // A server that doesn't answer any more isn't waited for.
    QTimer::singleShot(4000, this, [this, mine = m_stop] {
        if (m_work != Work::BackingUp || mine != m_stop) return;
        m_open = false;
        m_conn->cut();
    });
}

// ---------------------------------------------------------------------------------------------------------------
// Those that are there

const Backup* BackupRunner::backup(const QString& id) const
{
    const auto it = std::find_if(m_backups.cbegin(), m_backups.cend(), [&](const Backup& b) { return b.id() == id; });
    return it == m_backups.cend() ? nullptr : &*it;
}

void BackupRunner::listAgain()
{
    if (m_sample) return;
    const int number = ++m_listing;
    away<QList<Backup>>(this, [folder = m_s.backupFolder] { return list(folder); }, [this, number](const QList<Backup>& all) {
        if (number != m_listing || m_sample) return;
        // Those of this server, and of ones that aren't in the list any more (it may have had another name).
        const core::SshProfile* p = server();
        m_backups.clear();
        for (const Backup& b : all) {
            const bool others = std::any_of(m_s.servers.cbegin(), m_s.servers.cend(), [&](const core::SshProfile& x) { return x.name == b.manifest.server && (!p || x.name != p->name); });
            if (!others) m_backups << b;
        }
        // (None at all says nothing: the folder may be on a drive that isn't there now.)
        QHash<QString, QDateTime> newest;
        for (const Backup& b : all)
            if (QDateTime& t = newest[b.manifest.server]; !t.isValid() || b.manifest.made > t) t = b.manifest.made;
        for (auto it = newest.cbegin(); it != newest.cend(); ++it) Alerts::it()->setLastBackup(it.key(), it.value());
        const bool first = !std::exchange(m_listed, true);
        emit listChanged();
        emit stateChanged();
        if (first && m_open && !m_reading) lookAgain();
    });
}

void BackupRunner::tidy(const QString& server)
{
    struct Tidied {
        int gone = 0;
        QString stays;
    };
    away<Tidied>(this, [folder = m_s.backupFolder, server, keep = m_s.backupKeep] {
        Tidied t;
        qint64 before = 0;
        QStringList old = halfOnes(folder);                       // (none is being written now)
        for (const Backup& b : tooOld(list(folder), server, keep)) old << b.folder;
        for (const QString& f : std::as_const(old)) {
            const qint64 size = sizeOnDisk(f);
            QString why;
            if (putAway(f, before, &why)) {
                ++t.gone;
                before += size;
            } else {
                t.stays = why;
            }
        }
        return t;
    }, [this](const Tidied& t) {
        m_olderStay = t.stays;
        listAgain();
    });
}

void BackupRunner::checkFiles(const QString& id, std::function<void(const Check&)> then)
{
    const Backup* b = backup(id);
    if (!b) return;
    if (m_sample) {
        Check c;
        c.fine = int(b->manifest.files.size());
        return then(c);
    }
    away<Check>(this, [b = *b] { return check(b); }, std::move(then));
}

void BackupRunner::removeOnes(const QStringList& ids, std::function<void(int, const QStringList&)> then)
{
    QStringList folders;
    for (const QString& id : ids)
        if (const Backup* b = backup(id)) folders << b->folder;
    if (m_sample || folders.isEmpty()) return;
    struct Gone {
        int gone = 0;
        QStringList stayed;
    };
    away<Gone>(this, [folders] {
        Gone g;
        qint64 before = 0;
        for (const QString& f : folders) {
            const qint64 size = sizeOnDisk(f);
            QString why;
            if (putAway(f, before, &why)) {
                ++g.gone;
                before += size;
            } else {
                g.stayed << why;
            }
        }
        return g;
    }, [this, then](const Gone& g) {
        listAgain();
        then(g.gone, g.stayed);
    });
}

void BackupRunner::compareFile(const Backup& b, const Pair& p, std::function<void(const Shown&)> then)
{
    QByteArray now;
    bool there = false;
    if (m_now)
        if (const Copy* c = m_now->at(p.now.path); c && !p.now.path.isEmpty()) {
            now = c->bytes;
            there = true;
        }
    const bool has = !p.then.path.isEmpty();
    away<Shown>(this, [b, p, now, there, has, given = m_sample ? m_sample->texts.value(p.then.path) : QByteArray(), made = bool(m_sample)] {
        Shown s;
        QString why;
        const QByteArray then = !has ? QByteArray() : made ? given : read(b, p.then, &why);
        if (has && then.isEmpty() && !why.isEmpty()) {
            s.say = why;
            return s;
        }
        const auto a = core::backup::textOf(then), c = core::backup::textOf(now);
        if (!a || !c) {
            s.say = q("It isn't text, so its lines can't be shown.");
            return s;
        }
        s.onlyThen = !there;
        s.onlyNow = !has;
        s.lines = differences(a->text, there ? c->text : QString(), 3);
        return s;
    }, std::move(then));
}

// ---------------------------------------------------------------------------------------------------------------
// Restoring

void BackupRunner::plan(const QString& id, std::function<void(std::shared_ptr<Plan>, const QString&)> then)
{
    const Backup* b = backup(id);
    if (!b) return then({}, q("This backup isn't there any more."));
    if (m_sample) {
        auto p = std::make_shared<Plan>();
        p->from = *b;
        p->now = m_sample->now;
        p->rows = rows(b->manifest, p->now);
        return then(p, {});
    }
    withConnection(false, [this, then, from = *b](bool ok, const QString& error) {
        if (!ok) return then({}, wasCancelled(error) ? QString() : error);
        Wanted w = wanted({kDocker, kMore});
        for (const File& f : from.manifest.files)
            if (f.canGoBack()) w.known << f;
        for (const QString& e : from.manifest.extra)
            if (!w.extra.contains(e)) w.extra << e;
        struct Read {
            std::shared_ptr<Plan> plan;
            QString why;
        };
        m_conn->run<Read>([w, from, at = now(), user = m_conn->profile().user, home = m_conn->home()](core::SshSession& s) {
            Read r;
            const Reach reach = through(s, home, user);
            const Survey there = survey(reach, w);
            auto p = std::make_shared<Plan>();
            p->from = from;
            r.why = there.why;
            if (!there.ok || !readFiles(reach, there, w, &p->now, &r.why)) {
                if (r.why.isEmpty()) r.why = q("The server didn't answer.");
                return r;
            }
            p->now.manifest.made = at;
            p->rows = rows(from.manifest, p->now);
            for (Row& row : p->rows) {
                if (!row.possible) continue;
                QString why;
                const QByteArray bytes = read(from, row.pair.then, &why);
                if (!why.isEmpty()) {
                    row.possible = false;
                    row.whyNot = why;
                }
                p->texts.insert(row.pair.then.path, bytes);
            }
            for (const File& f : from.manifest.files)
                if (f.part == kLocked) p->locked = read(from, f);
            for (Copy& c : p->now.files) c.whole.clear();
            r.plan = p;
            r.why.clear();
            return r;
        }, [this, then](const Read& r) {
            if (!r.plan && !m_conn->isOpen()) m_open = false;
            then(r.plan, r.why);
        });
    });
}

void BackupRunner::restore(const std::shared_ptr<Plan>& plan, const Choice& c, std::function<void(const Restored&)> then)
{
    const auto no = [&](const QString& why) {
        Restored r;
        r.problems << why;
        then(r);
    };
    const core::SshProfile* p = server();
    if (!p || m_sample) return;
    if (m_work != Work::None) return no(whyNoBackup());
    if (const QString locked = ReadOnly::why(p->name); !locked.isEmpty()) return no(locked);
    if (!m_open || m_conn->profile().name != p->name) return no(q("The connection to the server broke. Nothing was changed."));
    auto w = std::make_shared<Restore>();
    for (const Row& row : plan->rows) {
        const QString path = row.pair.then.path;
        if (!row.possible || !c.paths.contains(path)) continue;
        QString why;
        const auto bytes = contents(row, plan->texts.value(path), c.typed.value(path), c.whole.value(path), &why);
        if (!bytes) return no(q("Nothing was changed. %1").arg(why));
        w->files << putOf(row, *bytes);
        w->before.wanted.known << row.pair.then;
    }
    if (w->files.isEmpty()) return;
    // The backup of how it is now has everything of the server that this page can put back, so also what is replaced.
    w->before.folder = m_s.backupFolder;
    w->before.about.server = p->name;
    w->before.about.made = now();
    w->before.about.how = q("before");
    w->before.wanted.parts = QStringList{kDocker, kMore};
    if (!m_password.isEmpty()) w->before.wanted.parts << QString(kLocked);
    w->before.wanted.extra = extra();
    for (const QString& e : plan->from.manifest.extra)
        if (!w->before.wanted.extra.contains(e)) w->before.wanted.extra << e;
    w->before.wanted.stacks = stacks();
    w->before.password = m_password;
    w->stacks = stacksOf(c.paths, plan->from.manifest, plan->now.docker);
    w->start = c.start;
    w->now = now();
    w->id = QUuid::createUuid().toString(QUuid::Id128).left(12);

    m_stop = std::make_shared<std::atomic_bool>(false);
    m_jobServer = p->name;
    m_job = q("backup-restore/") + p->name;
    setWork(Work::Restoring);
    report(q("Backing up how it is now"), -1);
    const auto tell = teller();
    m_conn->run<Restored>([w, stop = m_stop, tell, user = m_conn->profile().user, home = m_conn->home()](core::SshSession& s) {
        const Reach reach = through(s, home, user, [stop] { return bool(*stop); });
        w->before.survey = survey(reach, w->before.wanted);
        return core::backup::restore(reach, *w, tell);
    }, [this, then, name = p->name, all = w->files.size()](const Restored& r) {
        const QString job = m_job;
        const bool stopped = *m_stop && r.written.isEmpty();
        if (r.lost || !m_conn->isOpen()) {
            m_conn->close();
            m_open = false;
        }
        setWork(Work::None);
        if (stopped) Jobs::it()->drop(job);
        else if (r.problems.isEmpty()) Jobs::it()->done(job, fmt::countOf(r.written.size(), q("file"), q("files")), q("%1 has its files back").arg(name));
        else Jobs::it()->failed(job, r.problems.first(), q("Not everything was restored on %1").arg(name));
        then(r);
        listAgain();
        if (m_open) lookAgain();
        else connectNow(true);
    });
}

void BackupRunner::showSample(const Sample& s)
{
    m_sample = s;
    m_time.stop();
    m_open = true;
    m_listed = true;
    m_there = s.there;
    m_now = s.now;
    m_backups = s.backups;
    if (s.time.isValid()) m_clock = [t = s.time] { return t; };
    emit stateChanged();
    emit listChanged();
    emit nowChanged();
}
