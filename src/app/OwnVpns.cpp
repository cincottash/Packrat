#include "OwnVpns.h"

#include "AppData.h"
#include "RunTool.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>

#include <algorithm>

using namespace core::vpn;

namespace {

constexpr int kPollMs = 4000;
int g_slowMs = 25000, g_mostMs = 75000;                  // connecting: slow after this, given up after that

QHash<QString, QString>& standIns()
{
    static QHash<QString, QString> h;
    return h;
}
QString& testHome()
{
    static QString s;
    return s;
}
QString home() { return testHome().isEmpty() ? QDir::homePath() : testHome(); }

QString found(const QString& name, const QStringList& usual)
{
    if (const QString s = standIns().value(name); !s.isEmpty()) return s == QLatin1String("-") ? QString() : s;
    for (const QString& p : usual)
        if (QFileInfo::exists(p)) return p;
    return QStandardPaths::findExecutable(name);
}

QString readAll(const QString& path, qint64 most = 512 * 1024)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    if (f.size() > most) f.seek(f.size() - most);
    return QString::fromUtf8(f.read(most));
}

QString nmcli() { return found(QStringLiteral("nmcli"), {}); }
bool byNetworkManager()
{
#ifdef Q_OS_WIN
    return !standIns().value(QStringLiteral("nmcli")).isEmpty();   // (a test)
#else
    return true;
#endif
}

// A WireGuard tunnel and an OpenVPN profile are called as their file is.
QString baseOf(const QString& file) { return QFileInfo(file).completeBaseName(); }

}  // namespace

void OwnVpns::setProgramForTests(const QString& name, const QString& path)
{
    if (path.isEmpty()) standIns().remove(name);
    else standIns().insert(name, path);
}
void OwnVpns::setHomeForTests(const QString& folder) { testHome() = folder; }
void OwnVpns::setPatienceForTests(int slowMs, int mostMs)
{
    g_slowMs = slowMs;
    g_mostMs = mostMs;
}

QString OwnVpns::kindName(const QString& kind)
{
    if (kind == QLatin1String("wireguard")) return QStringLiteral("WireGuard");
    if (kind == QLatin1String("openvpn")) return QStringLiteral("OpenVPN");
    return QStringLiteral("Windows VPN");
}

QString OwnVpns::program(const QString& kind)
{
    if (byNetworkManager()) return nmcli();
    if (kind == QLatin1String("wireguard")) return found(kind, {QStringLiteral("C:/Program Files/WireGuard/wireguard.exe")});
    if (kind == QLatin1String("openvpn")) return found(kind, {QStringLiteral("C:/Program Files/OpenVPN/bin/openvpn-gui.exe")});
    return found(QStringLiteral("rasdial"), {QStringLiteral("C:/Windows/System32/rasdial.exe")});
}

QString OwnVpns::download(const QString& kind)
{
    return kind == QLatin1String("openvpn") ? QStringLiteral("https://openvpn.net/community-downloads/") : QStringLiteral("https://www.wireguard.com/install/");
}

OwnVpns::OwnVpns(Settings& s, QObject* parent) : QObject(parent), m_s(s)
{
    m_poll.setInterval(kPollMs);
    connect(&m_poll, &QTimer::timeout, this, &OwnVpns::look);
}

const OwnVpns::Vpn* OwnVpns::find(const QString& key) const
{
    for (const Vpn& v : m_all)
        if (v.key() == key) return &v;
    return nullptr;
}

const OwnVpns::Vpn* OwnVpns::connected() const
{
    for (const Vpn& v : m_all)
        if (v.phase == Phase::On) return &v;
    return nullptr;
}

void OwnVpns::setWatched(bool on)
{
    if (m_sample) return;
    if (on) {
        look();
        m_poll.start();
    } else if (m_wishes.isEmpty()) {
        m_poll.stop();
    }
}

void OwnVpns::setSample(const QList<Vpn>& all)
{
    m_sample = true;
    m_poll.stop();
    m_all = all;
    emit changed();
}

// ---------------------------------------------------------------------------------------------------------------
// How they are

QString OwnVpns::openvpnLog(const QString& name) { return QDir(home()).filePath(QStringLiteral("OpenVPN/log/%1.log").arg(name)); }

QString OwnVpns::logFile(const Vpn& v)
{
    const QString file = v.kind == QLatin1String("openvpn") && !v.file.isEmpty() ? openvpnLog(baseOf(v.file)) : QString();
    return QFileInfo(file).isFile() ? file : QString();
}

QString OwnVpns::whyNot(const Vpn& v) const
{
    if (v.kind == QLatin1String("openvpn")) {
        const QString why = openvpnProblem(readAll(openvpnLog(baseOf(v.file)), 64 * 1024));
        return why.isEmpty() ? QStringLiteral("It didn't connect. Its server may be off, or it can't be reached from here.") : QStringLiteral("It didn't connect. ") + why;
    }
    return QStringLiteral("It didn't connect. %1's own window may say why.").arg(v.kind == QLatin1String("wireguard") ? QStringLiteral("WireGuard") : QStringLiteral("Windows"));
}

// Its log's last word is that it ended.
static bool openvpnEnded(const QString& log)
{
    const qsizetype gone = qMax(log.lastIndexOf(QLatin1String("process exiting")), log.lastIndexOf(QLatin1String("Exiting due to fatal error")));
    return gone > log.lastIndexOf(QLatin1String("Initialization Sequence Completed")) && gone > log.lastIndexOf(QLatin1String("process restarting"));
}

Phase OwnVpns::openvpnPhase(const QString& name, bool adapterIsUp) const
{
    // Its program writes a new log for each connection: the last thing in it tells.
    const QString file = openvpnLog(name), log = readAll(file, 64 * 1024);
    if (log.isEmpty()) return Phase::Off;
    const qsizetype up = log.lastIndexOf(QLatin1String("Initialization Sequence Completed")), again = log.lastIndexOf(QLatin1String("process restarting"));
    if (openvpnEnded(log)) return Phase::Off;
    // The PC went off while it was connected, or connecting: the log ends there, and nothing of it is true any more.
    if (up > again) return adapterIsUp ? Phase::On : Phase::Off;
    return QFileInfo(file).lastModified().secsTo(QDateTime::currentDateTime()) < 120 ? Phase::Connecting : Phase::Off;
}

// What an OpenVPN file names and isn't beside it; empty: all there. (A whole path works from anywhere.)
static QString missingBeside(const QString& file, const QStringList& needs)
{
    const QDir dir = QFileInfo(file).dir();
    for (const QString& one : needs) {
        const bool own = QDir::isRelativePath(one);
        if (own && QDir::cleanPath(one).startsWith(QLatin1String(".."))) return one;
        if (!QFileInfo(own ? dir.filePath(one) : one).isFile()) return one;
    }
    return {};
}

// OpenVPN looks for its files in a folder of its own. This one is put there with the ones it names, in a folder called as it
// is (OpenVPN's own import does the same). What is there already is never changed.
QString OwnVpns::giveToOpenvpn(const QString& file) const
{
    const QString base = baseOf(file), name = base + QStringLiteral(".ovpn");
    const QDir config(QDir(home()).filePath(QStringLiteral("OpenVPN/config"))), from = QFileInfo(file).dir();
    const QString whole = config.canonicalPath();
    if (!whole.isEmpty() && QFileInfo(file).canonicalFilePath().startsWith(whole + QLatin1Char('/')) && file.endsWith(QLatin1String(".ovpn"), Qt::CaseInsensitive)) return {};
    const QDir to(QFileInfo::exists(config.filePath(name)) ? config.path() : config.filePath(base));
    QList<QPair<QString, QString>> copies{{file, to.filePath(name)}};
    for (const QString& one : readConfig(file, readAll(file)).files)
        if (QDir::isRelativePath(one)) copies << qMakePair(from.filePath(one), to.filePath(one));
    for (const auto& [mine, there] : std::as_const(copies))
        if (QFileInfo::exists(there) && readAll(there) != readAll(mine))
            return QStringLiteral("OpenVPN's folder has another file named %1. Rename yours and add it again, or delete the other one.").arg(QFileInfo(there).fileName());
    for (const auto& [mine, there] : std::as_const(copies))
        if (!QFileInfo::exists(there) && (!QDir().mkpath(QFileInfo(there).path()) || !QFile::copy(mine, there)))
            return QStringLiteral("%1 couldn't be copied to OpenVPN's folder: %2").arg(QFileInfo(mine).fileName(), QDir::toNativeSeparators(to.path()));
    return {};
}

void OwnVpns::look()
{
    if (m_sample) return;
    QList<Vpn> now;
    for (const QString& one : std::as_const(m_s.ownVpns)) {
        const QStringList f = one.split(QLatin1Char('\t'));
        if (f.size() < 3) continue;
        Vpn v;
        v.kind = f.at(0);
        v.name = f.at(1);
        v.file = f.at(2);
        if (!QFileInfo::exists(v.file)) {
            v.problem = QStringLiteral("Its file isn't there any more: %1").arg(QDir::toNativeSeparators(v.file));
        } else {
            const Config c = readConfig(v.file, readAll(v.file));
            v.server = c.server;
            v.address = c.address;
            v.problem = c.problem;
            if (const QString one = missingBeside(v.file, c.files); v.problem.isEmpty() && !one.isEmpty())
                v.problem = QStringLiteral("It needs the file %1, and that isn't in its folder.").arg(QDir::toNativeSeparators(one));
        }
        now << v;
    }
    if (byNetworkManager()) {
        // NetworkManager has its own list, the ones added here included.
        const QString tool = nmcli();
        if (tool.isEmpty()) {
            put(now);
            return;
        }
        runTool(this, tool, {QStringLiteral("-t"), QStringLiteral("-f"), QStringLiteral("NAME,UUID,TYPE,ACTIVE"), QStringLiteral("connection"), QStringLiteral("show")}, 15000,
                [this](int code, const QString& out, const QString& err) {
                    QList<Vpn> all;
                    if (code != 0) emit message(QStringLiteral("NetworkManager didn't list its VPNs: %1").arg((err + out).simplified().left(200)), false, true);
                    for (const SystemVpn& one : networkManager(out)) {
                        Vpn v;
                        v.kind = one.kind;
                        v.name = one.name;
                        v.id = one.id;
                        v.system = true;
                        v.phase = one.on ? Phase::On : Phase::Off;
                        all << v;
                    }
                    put(all);
                });
        return;
    }
    const QList<netadapters::Adapter> adapters = netadapters::list();
    const auto adapter = [&adapters](const QString& name) -> const netadapters::Adapter* {
        for (const netadapters::Adapter& a : adapters)
            if (a.up && a.name.compare(name, Qt::CaseInsensitive) == 0) return &a;
        return nullptr;
    };
    for (Vpn& v : now) {
        const netadapters::Adapter* a = nullptr;
        if (v.kind == QLatin1String("wireguard")) {
            a = adapter(baseOf(v.file));
            v.phase = a ? Phase::On : Phase::Off;
        } else {
            // Its adapter has one of three drivers.
            static const QRegularExpression its(QStringLiteral("OpenVPN|TAP-Windows|Wintun"), QRegularExpression::CaseInsensitiveOption);
            for (const netadapters::Adapter& one : adapters)
                if (one.up && its.match(one.description).hasMatch() && !one.description.contains(QLatin1String("ExpressVPN"), Qt::CaseInsensitive)) a = &one;
            v.phase = program(v.kind).isEmpty() ? Phase::Off : openvpnPhase(baseOf(v.file), a);
            if (v.phase != Phase::On) a = nullptr;
        }
        if (!a) continue;
        if (!a->addresses.isEmpty()) v.address = a->addresses.first();
        v.received = a->received;
        v.sent = a->sent;
    }
    // Windows' own: in the user's list and in the one for everybody.
    QStringList books{QDir(home()).filePath(QStringLiteral("AppData/Roaming/Microsoft/Network/Connections/Pbk/rasphone.pbk"))};
    if (testHome().isEmpty()) books << QStringLiteral("C:/ProgramData/Microsoft/Network/Connections/Pbk/rasphone.pbk");
    for (const QString& book : std::as_const(books)) {
        for (const SystemVpn& one : phonebook(readAll(book, 4 * 1024 * 1024))) {
            Vpn v;
            v.kind = QStringLiteral("windows");
            v.name = one.name;
            v.server = one.server;
            v.system = true;
            if (const netadapters::Adapter* a = adapter(one.name)) {
                v.phase = Phase::On;
                v.address = a->addresses.value(0);
                v.received = a->received;
                v.sent = a->sent;
            }
            now << v;
        }
    }
    put(now);
}

void OwnVpns::fail(const QString& key, const QString& name, const QString& why)
{
    m_problems.insert(key, why);
    emit message(QStringLiteral("%1: %2").arg(name, why), false, true);
}

void OwnVpns::put(QList<Vpn> now)
{
    for (Vpn& v : now) {
        const QString key = v.key();
        const Vpn* was = find(key);
        if (const auto w = m_wishes.find(key); w != m_wishes.end()) {
            const bool there = w->on ? v.phase == Phase::On : v.phase == Phase::Off;
            // OpenVPN ends by itself when it can't: nothing more to wait for.
            bool ended = false;
            if (w->on && v.phase == Phase::Off && v.kind == QLatin1String("openvpn")) {
                const QFileInfo log(openvpnLog(baseOf(v.file)));
                ended = log.exists() && log.lastModified() >= w->from.addSecs(-1) && openvpnEnded(readAll(log.filePath(), 64 * 1024));
            }
            const bool on = w->on;
            if (there || ended || w->from.msecsTo(QDateTime::currentDateTime()) > g_mostMs) {
                m_wishes.erase(w);
                if (there) {
                    emit message(on ? QStringLiteral("%1 is connected.").arg(v.name) : QStringLiteral("%1 is disconnected.").arg(v.name), false);
                } else {
                    // Given up: OpenVPN would go on trying behind it.
                    if (on && !ended && v.kind == QLatin1String("openvpn") && !byNetworkManager()) QProcess::startDetached(program(v.kind), {QStringLiteral("--command"), QStringLiteral("disconnect"), baseOf(v.file) + QStringLiteral(".ovpn")});
                    if (on) v.phase = Phase::Off;
                    fail(key, v.name, on ? whyNot(v) : QStringLiteral("It's still connected. Its own program may say why."));
                }
            } else {
                v.phase = on ? Phase::Connecting : Phase::Disconnecting;
            }
        }
        if (v.phase == Phase::Connecting) {
            QElapsedTimer& since = m_trying[key];
            if (!since.isValid()) since.start();
            v.slow = since.elapsed() >= g_slowMs;
        } else {
            m_trying.remove(key);
        }
        if (v.phase == Phase::On) {
            m_problems.remove(key);
            // Since when is known only for one that was seen coming up.
            if (was && was->phase != Phase::On && !m_since.contains(key)) m_since.insert(key, QDateTime::currentDateTime());
            v.since = m_since.value(key);
        } else {
            m_since.remove(key);
        }
        if (v.problem.isEmpty()) v.problem = m_problems.value(key);
    }
    std::stable_sort(now.begin(), now.end(), [](const Vpn& a, const Vpn& b) { return a.name.localeAwareCompare(b.name) < 0; });
    if (now == m_all) return;
    m_all = now;
    emit changed();
}

// ---------------------------------------------------------------------------------------------------------------
// The list

void OwnVpns::keep() { m_s.save(appdata::settingsFile()); }

QString OwnVpns::fileProblem(const QString& file, QString* kind) const
{
    const QFileInfo info(file);
    if (!info.isFile()) return QStringLiteral("There is no file %1.").arg(QDir::toNativeSeparators(file));
    if (info.size() > 1024 * 1024) return QStringLiteral("%1 is too large for a VPN's file.").arg(info.fileName());
    const Config c = readConfig(file, readAll(file));
    if (!c.problem.isEmpty()) return c.problem;
    if (kind) *kind = c.kind;
    if (byNetworkManager()) return {};
    // WireGuard names the connection after the file, and takes only some signs in it.
    static const QRegularExpression takes(QStringLiteral("^[a-zA-Z0-9_=+.-]{1,32}$"));
    if (c.kind == QLatin1String("wireguard") && !takes.match(info.completeBaseName()).hasMatch())
        return QStringLiteral("WireGuard takes only letters, digits and _ = + . - in a file's name, 32 at most, and no spaces. Rename %1 first.").arg(info.fileName());
    for (const QString& one : std::as_const(m_s.ownVpns))
        if (const QStringList f = one.split(QLatin1Char('\t')); f.value(2).compare(info.absoluteFilePath(), Qt::CaseInsensitive) == 0)
            return QStringLiteral("%1 is in the list already, as %2.").arg(info.fileName(), f.value(1));
    return {};
}

QString OwnVpns::add(const QString& file, QString* key)
{
    const QFileInfo info(file);
    QString kind;
    if (const QString why = fileProblem(file, &kind); !why.isEmpty()) return why;
    if (byNetworkManager()) {
        const QString tool = nmcli();
        if (tool.isEmpty()) return QStringLiteral("NetworkManager's nmcli wasn't found: it does the connecting on Linux.");
        runTool(this, tool, {QStringLiteral("connection"), QStringLiteral("import"), QStringLiteral("type"), kind, QStringLiteral("file"), info.absoluteFilePath()}, 20000,
                [this, name = info.fileName()](int code, const QString& out, const QString& err) {
                    emit message(code == 0 ? QStringLiteral("%1 is added.").arg(name) : QStringLiteral("NetworkManager didn't take %1: %2").arg(name, (err + out).simplified().left(200)), false, code != 0);
                    look();
                });
        return {};
    }
    QStringList names;
    for (const QString& one : std::as_const(m_s.ownVpns)) names << one.section(QLatin1Char('\t'), 1, 1).toLower();
    QString name = info.completeBaseName();
    for (int n = 2; names.contains(name.toLower()); ++n) name = QStringLiteral("%1 %2").arg(info.completeBaseName()).arg(n);
    m_s.ownVpns << QStringList{kind, name, info.absoluteFilePath()}.join(QLatin1Char('\t'));
    keep();
    if (key) *key = kind + QLatin1Char('/') + name;
    emit message(QStringLiteral("%1 is in the list.").arg(name), false);
    look();
    return {};
}

QString OwnVpns::nameProblem(const QString& key, const QString& given) const
{
    const QString name = given.simplified();
    if (name.isEmpty()) return QStringLiteral("Type a name first.");
    for (const Vpn& one : m_all)
        if (one.key() != key && one.name.compare(name, Qt::CaseInsensitive) == 0) return QStringLiteral("“%1” is already in the list.").arg(one.name);
    return {};
}

QString OwnVpns::rename(const QString& key, const QString& given)
{
    const QString name = given.simplified();
    if (const QString why = nameProblem(key, name); !why.isEmpty()) return why;
    const Vpn* v = find(key);
    if (!v || v->system) return QStringLiteral("It can't be renamed here.");
    for (QString& one : m_s.ownVpns) {
        QStringList f = one.split(QLatin1Char('\t'));
        if (f.size() < 3 || f.at(0) != v->kind || f.at(1) != v->name) continue;
        f[1] = name;
        one = f.join(QLatin1Char('\t'));
    }
    if (m_since.contains(key)) m_since.insert(v->kind + QLatin1Char('/') + name, m_since.take(key));
    keep();
    look();
    return {};
}

QString OwnVpns::remove(const QString& key)
{
    const Vpn* v = find(key);
    if (!v || v->system) return {};
    const QString kind = v->kind, name = v->name;
    QString line;
    m_s.ownVpns.removeIf([&](const QString& one) {
        const bool it = one.section(QLatin1Char('\t'), 0, 0) == kind && one.section(QLatin1Char('\t'), 1, 1) == name;
        if (it) line = one;
        return it;
    });
    m_problems.remove(key);
    keep();
    emit message(QStringLiteral("%1 is out of the list. Its file is still there.").arg(name), false);
    look();
    return line;
}

void OwnVpns::putBack(const QString& removed)
{
    if (removed.isEmpty() || m_s.ownVpns.contains(removed)) return;
    m_s.ownVpns << removed;
    keep();
    emit message(QStringLiteral("%1 is back in the list.").arg(removed.section(QLatin1Char('\t'), 1, 1)), false);
    look();
}

// ---------------------------------------------------------------------------------------------------------------
// Connecting

void OwnVpns::say(const QString& key, Phase phase, const QString& problem)
{
    for (Vpn& v : m_all) {
        if (v.key() != key) continue;
        v.phase = phase;
        v.problem = problem;
        v.slow = false;
        if (!problem.isEmpty()) emit message(QStringLiteral("%1: %2").arg(v.name, problem), false, true);
    }
    if (phase == Phase::Connecting) m_trying[key].start();
    else m_trying.remove(key);
    if (problem.isEmpty()) m_problems.remove(key);
    else m_problems.insert(key, problem);
    emit changed();
}

void OwnVpns::expect(const QString& key, bool on)
{
    m_wishes.insert(key, {on, QDateTime::currentDateTime()});
    if (!m_poll.isActive()) m_poll.start();
    QTimer::singleShot(1500, this, &OwnVpns::look);
}

void OwnVpns::connectTo(const QString& key)
{
    const Vpn* found = find(key);
    if (!found) return;
    const Vpn v = *found;
    if (m_sample) {
        say(key, Phase::On);
        return;
    }
    const QString tool = v.id.isEmpty() ? program(v.kind) : nmcli();
    if (tool.isEmpty()) {
        emit programMissing(v.kind);
        return;
    }
    if (!v.file.isEmpty() && !QFileInfo::exists(v.file)) {
        look();
        return;
    }
    say(key, Phase::Connecting);
    const QString who = !v.id.isEmpty() ? QStringLiteral("NetworkManager") : v.kind == QLatin1String("wireguard") ? QStringLiteral("WireGuard") : QStringLiteral("Windows");
    const auto done = [this, key, who](int code, const QString& out, const QString& err) {
        if (code == 0) {
            expect(key, true);
            return;
        }
        const QString text = (out + QLatin1Char(' ') + err).simplified();
        say(key, Phase::Off, text.isEmpty() ? QStringLiteral("It didn't connect.") : QStringLiteral("It didn't connect. %1 says: %2").arg(who, text.left(240)));
    };
    if (!v.id.isEmpty()) {
        runTool(this, tool, {QStringLiteral("connection"), QStringLiteral("up"), QStringLiteral("uuid"), v.id}, 90000, done);
    } else if (v.kind == QLatin1String("wireguard")) {
        // A Windows service for this one connection: only an administrator may make one, so Windows asks.
        const QStringList args{QStringLiteral("/installtunnelservice"), QDir::toNativeSeparators(v.file)};
        if (!standIns().value(QStringLiteral("wireguard")).isEmpty()) runTool(this, tool, args, 30000, done);
        else if (runElevated(tool, args)) expect(key, true);
        else say(key, Phase::Off, QStringLiteral("Windows' permission is needed to connect."));
    } else if (v.kind == QLatin1String("openvpn")) {
        if (const QString why = giveToOpenvpn(v.file); !why.isEmpty()) {
            say(key, Phase::Off, why);
            return;
        }
        // The first one that is started stays as OpenVPN's icon beside the clock and connects; a second one only tells it.
        if (QProcess::startDetached(tool, {QStringLiteral("--command"), QStringLiteral("connect"), baseOf(v.file) + QStringLiteral(".ovpn")})) expect(key, true);
        else say(key, Phase::Off, QStringLiteral("OpenVPN couldn't be started."));
    } else {
        runTool(this, tool, {v.name}, 90000, [this, key, done, name = v.name](int code, const QString& out, const QString& err) {
            // 691, 703: it wants the name and password: Windows' own window asks for them.
            if ((code == 691 || code == 703) && standIns().isEmpty()) {
                QProcess::startDetached(QStringLiteral("C:/Windows/System32/rasphone.exe"), {QStringLiteral("-d"), name});
                expect(key, true);
                return;
            }
            done(code, out, err);
        });
    }
}

void OwnVpns::disconnectFrom(const QString& key)
{
    const Vpn* found = find(key);
    if (!found) return;
    const Vpn v = *found;
    if (m_sample) {
        say(key, Phase::Off);
        return;
    }
    const QString tool = v.id.isEmpty() ? program(v.kind) : nmcli();
    if (tool.isEmpty()) return;
    m_wishes.remove(key);
    say(key, Phase::Disconnecting);
    const auto done = [this, key](int code, const QString& out, const QString& err) {
        if (code == 0) expect(key, false);
        else say(key, Phase::On, QStringLiteral("It's still connected. ") + (out + QLatin1Char(' ') + err).simplified().left(240));
    };
    if (!v.id.isEmpty()) {
        runTool(this, tool, {QStringLiteral("connection"), QStringLiteral("down"), QStringLiteral("uuid"), v.id}, 30000, done);
    } else if (v.kind == QLatin1String("wireguard")) {
        const QStringList args{QStringLiteral("/uninstalltunnelservice"), baseOf(v.file)};
        if (!standIns().value(QStringLiteral("wireguard")).isEmpty()) runTool(this, tool, args, 30000, done);
        else if (runElevated(tool, args)) expect(key, false);
        else say(key, Phase::On, QStringLiteral("Windows' permission is needed to disconnect."));
    } else if (v.kind == QLatin1String("openvpn")) {
        if (QProcess::startDetached(tool, {QStringLiteral("--command"), QStringLiteral("disconnect"), baseOf(v.file) + QStringLiteral(".ovpn")})) expect(key, false);
        else say(key, Phase::On, QStringLiteral("OpenVPN couldn't be started."));
    } else {
        runTool(this, tool, {v.name, QStringLiteral("/disconnect")}, 30000, done);
    }
}
