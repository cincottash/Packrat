// libtorrent's headers come first: Boost.Asio has to include the Windows socket headers before anything else does.
#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/address.hpp>
#include <libtorrent/alert_types.hpp>
#include <libtorrent/create_torrent.hpp>
#include <libtorrent/hasher.hpp>
#include <libtorrent/ip_filter.hpp>
#include <libtorrent/load_torrent.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/mmap_disk_io.hpp>
#include <libtorrent/peer_info.hpp>
#include <libtorrent/read_resume_data.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/session_params.hpp>
#include <libtorrent/socket.hpp>
#include <libtorrent/torrent_handle.hpp>
#include <libtorrent/torrent_info.hpp>
#include <libtorrent/torrent_status.hpp>
#include <libtorrent/version.hpp>
#include <libtorrent/write_resume_data.hpp>

#include "HalfFiles.h"
#include "BuiltinTorrents.h"

#include "NetAdapters.h"
#include "SyncFoldersRun.h"
#include "core/Format.h"
#include "core/TorrentBin.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QSet>
#include <QTcpServer>
#include <QThread>
#include <QThreadPool>
#include <QUdpSocket>
#include <QStandardPaths>

#include <algorithm>
#include <memory>
#include <thread>

namespace lt = libtorrent;

#ifdef Q_OS_WIN
// The thread of a session that ends: libtorrent keeps it to itself. (Naming a private member is allowed in an explicit
// instantiation, and nowhere else.)
namespace {
using ThreadMember = std::shared_ptr<std::thread> lt::session_proxy::*;
template <ThreadMember M> struct ThreadOf {
    friend std::shared_ptr<std::thread> threadOf(lt::session_proxy& p) { return p.*M; }
};
std::shared_ptr<std::thread> threadOf(lt::session_proxy& p);
template struct ThreadOf<&lt::session_proxy::m_thread>;
}
#endif

struct BuiltinTorrents::Impl {
    std::unique_ptr<lt::session> ses;
    QString resumeDir, sessionFile;
    // A complete torrent counts as done only once its data is on disk: libtorrent keeps written pieces in memory
    // for a while, and Staging must never copy a file that is still partly in memory.
    QSet<QString> flushing, onDisk;
    // Complete when they were saved: finished in an earlier run. They stay so while their files are looked at again.
    QSet<QString> before;
    QHash<QString, QSet<int>> complete;   // a torrent -> its files that were complete at the last look
    // Removed with their files: these go to the Recycle Bin as soon as libtorrent has closed them.
    struct Batch {
        int left = 0;                     // torrents
        core::torrents::Binned all;
        Done done;
    };
    struct Leaving {
        QString folder;
        QStringList files;
        std::shared_ptr<Batch> batch;
    };
    QHash<QString, Leaving> leaving;
    QThreadPool binPool;                  // one after the other

    // Ends the session: waits until the trackers have been told (within stop_tracker_timeout) and everything is written.
    void end()
    {
        if (!ses) return;
#ifdef Q_OS_WIN
        // MSYS2's libtorrent is put together from parts that were compiled in two ways: one starts Asio's timer thread as a
        // Windows thread, another waits for its end as if it were a POSIX one, and so doesn't wait at all. Taking the
        // session's loop apart then frees what that thread still reads: a crash now and then, at the end. So its thread is
        // waited for here, and what the proxy holds stays, asleep: a little memory for each start of the engine.
        // (A loop of our own, which libtorrent offers, only works if Boost here is the very one it was built with.)
        auto* left = new lt::session_proxy(ses->abort());
        ses.reset();
        const std::shared_ptr<std::thread> loop = threadOf(*left);
        if (loop && loop->joinable()) loop->join();
#else
        const lt::session_proxy proxy = ses->abort();   // (waits at the end of this block)
        ses.reset();
#endif
    }
};

namespace {

QString hexOf(const lt::sha1_hash& h)
{
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(h.data()), int(h.size())).toHex());
}

QString text(const std::string& s) { return QString::fromStdString(s); }

QString nameOf(const lt::torrent_handle& h)
{
    if (!h.is_valid()) return QStringLiteral("A torrent");
    const QString n = text(h.status(lt::torrent_handle::query_name).name);
    return n.isEmpty() ? QStringLiteral("A torrent") : QStringLiteral("“%1”").arg(n);
}

// bound: only through the VPN, its addresses (listened on and connected from); waiting: the VPN is off, so the
// engine listens nowhere (and the session is paused besides).
lt::settings_pack pack(const BuiltinOptions& o, const QStringList& bound, bool waiting)
{
    lt::settings_pack p;
    p.set_int(lt::settings_pack::alert_mask, lt::alert_category::error | lt::alert_category::status | lt::alert_category::storage);
    const std::string port = std::to_string(qBound(0, o.port, 65535));
    std::string listen, out;
    if (o.loopbackOnly) {
        listen = "127.0.0.1:" + port;
    } else if (o.vpnOnly) {
        if (!waiting)
            for (const QString& ip : bound) {
                const std::string a = ip.toStdString();
                listen += (listen.empty() ? "" : ",") + (ip.contains(QLatin1Char(':')) ? "[" + a + "]" : a) + ":" + port;
                out += (out.empty() ? "" : ",") + a;
            }
    } else {
        listen = "0.0.0.0:" + port + ",[::]:" + port;
    }
    p.set_str(lt::settings_pack::listen_interfaces, listen);
    p.set_str(lt::settings_pack::outgoing_interfaces, out);
    // Through the VPN, nothing goes to the home network: no router port mapping, no local peer discovery.
    const bool homeNetwork = !o.loopbackOnly && !o.vpnOnly;
    p.set_bool(lt::settings_pack::enable_dht, !o.loopbackOnly);
    p.set_bool(lt::settings_pack::enable_lsd, homeNetwork);
    p.set_bool(lt::settings_pack::enable_upnp, homeNetwork);
    p.set_bool(lt::settings_pack::enable_natpmp, homeNetwork);
    p.set_int(lt::settings_pack::download_rate_limit, qMax(0, o.downKiB) * 1024);
    p.set_int(lt::settings_pack::upload_rate_limit, qMax(0, o.upKiB) * 1024);
    p.set_str(lt::settings_pack::user_agent, std::string(APP_NAME "/" APP_VERSION " libtorrent/") + lt::version());
    p.set_int(lt::settings_pack::stop_tracker_timeout, 2);   // closing the app waits at most this long for trackers
    return p;
}

bool moving(int bytesPerSecond) { return bytesPerSecond >= 1024; }

// What qBittorrent's Web UI would call the state, so the page shows both engines the same way.
QString stateOf(const lt::torrent_status& st)
{
    const bool paused = bool(st.flags & lt::torrent_flags::paused);
    const bool managed = bool(st.flags & lt::torrent_flags::auto_managed);
    const bool done = st.is_seeding || st.is_finished;
    if (st.errc) return QStringLiteral("error");
    if (paused && !managed) return done ? QStringLiteral("stoppedUP") : QStringLiteral("stoppedDL");
    if (paused) return done ? QStringLiteral("queuedUP") : QStringLiteral("queuedDL");
    switch (st.state) {
    case lt::torrent_status::checking_files:
    case lt::torrent_status::checking_resume_data: return QStringLiteral("checkingDL");
    case lt::torrent_status::downloading_metadata: return QStringLiteral("metaDL");
    case lt::torrent_status::downloading: return moving(st.download_payload_rate) ? QStringLiteral("downloading") : QStringLiteral("stalledDL");
    case lt::torrent_status::finished:
    case lt::torrent_status::seeding: return moving(st.upload_payload_rate) ? QStringLiteral("uploading") : QStringLiteral("stalledUP");
    default: return QStringLiteral("downloading");
    }
}

core::QbtTorrent toTorrent(const lt::torrent_status& st)
{
    core::QbtTorrent t;
    t.hash = hexOf(st.info_hashes.get_best());
    t.name = st.name.empty() ? t.hash : text(st.name);
    t.state = stateOf(st);
    t.savePath = QDir::cleanPath(QDir::fromNativeSeparators(text(st.save_path)));
    t.contentPath = t.savePath + QLatin1Char('/') + t.name;
    t.size = st.total_wanted;
    t.downloaded = st.total_wanted_done;
    // Not st.progress: while files are checked, that's the check's progress, and a torrent would look done too soon.
    t.progress = st.is_seeding ? 1.0 : st.total_wanted > 0 ? double(st.total_wanted_done) / double(st.total_wanted) : 0.0;
    // The rates fade out slowly after the last byte: less than 1 KB/s is nothing, and a time left of weeks says nothing.
    t.dlSpeed = moving(st.download_payload_rate) && !st.is_seeding ? st.download_payload_rate : 0;
    t.upSpeed = moving(st.upload_payload_rate) ? st.upload_payload_rate : 0;
    t.eta = t.dlSpeed > 0 ? (st.total_wanted - st.total_wanted_done) / t.dlSpeed : -1;
    if (t.eta > 7 * 24 * 3600) t.eta = -1;
    t.ratio = st.all_time_download > 0 ? double(st.all_time_upload) / double(st.all_time_download) : 0.0;
    t.seeds = st.num_seeds;
    t.peers = qMax(0, st.num_peers - st.num_seeds);
    t.added = QDateTime::fromSecsSinceEpoch(qint64(st.added_time));
    return t;
}

std::vector<lt::torrent_handle> find(lt::session& s, const QStringList& hashes)
{
    std::vector<lt::torrent_handle> out;
    for (const lt::torrent_handle& h : s.get_torrents())
        if (h.is_valid() && hashes.contains(hexOf(h.info_hashes().get_best()))) out.push_back(h);
    return out;
}

void writeResume(const QString& dir, const lt::add_torrent_params& p)
{
    const std::vector<char> buf = lt::write_resume_data_buf(p);
    QSaveFile f(dir + QLatin1Char('/') + hexOf(p.info_hashes.get_best()) + QStringLiteral(".resume"));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(buf.data(), qsizetype(buf.size()));
        f.commit();
    }
}

// libtorrent takes a file that has the name of one of the torrent's for a half one of it, and writes its pieces into it. One of
// the user's own would be gone. Whether it is the torrent's shows in its pieces: if none of those looked at is right, it isn't.
// Empty: nothing is in the way.
QString inTheWay(const lt::torrent_info& ti, const QString& folder)
{
    const lt::file_storage& files = ti.files();
    const std::int64_t length = ti.piece_length();
    for (const lt::file_index_t i : files.file_range()) {
        if (files.pad_file_at(i) || files.file_size(i) == 0) continue;
        const QString path = QDir::cleanPath(QDir::fromNativeSeparators(text(files.file_path(i, QDir::toNativeSeparators(folder).toStdString()))));
        const QFileInfo there(path);
        if (!there.isFile() || there.size() == 0 || HalfFiles::all().of(path)) continue;       // (its own half one, from before)
        if (there.size() > files.file_size(i)) return path;
        const std::int64_t begin = files.file_offset(i), first = (begin + length - 1) / length, last = (begin + there.size()) / length;   // the pieces that lie in it
        QFile f(path);
        int looked = 0;
        bool own = false;
        if (ti.info_hashes().has_v1() && last > first && f.open(QIODevice::ReadOnly)) {
            const std::int64_t step = qMax<std::int64_t>(1, (last - first) / 64);
            for (std::int64_t p = first; p < last && looked < 12 && !own; p += step) {
                if (!f.seek(p * length - begin)) break;
                const QByteArray piece = f.read(length);
                if (piece.size() != length) break;
                if (piece.count('\0') == piece.size()) continue;                                   // (a hole: not loaded yet)
                ++looked;
                const lt::sha1_hash is = ti.hash_for_piece(lt::piece_index_t(int(p)));
                own = QCryptographicHash::hash(piece, QCryptographicHash::Sha1) == QByteArrayView(is.data(), is.size());
            }
        }
        if (!own && (looked > 0 || there.size() != files.file_size(i))) return path;
    }
    return {};
}
QString inTheWayText(const QString& path)
{
    return QStringLiteral("There is another file named %1 in %2 already, and the download would write over it. Rename that file, or choose another folder in Save To.")
        .arg(QFileInfo(path).fileName(), QDir::toNativeSeparators(QFileInfo(path).path()));
}

QString addParams(lt::session& s, lt::add_torrent_params atp, const QString& folder)
{
    const lt::sha1_hash best = atp.ti ? atp.ti->info_hashes().get_best() : atp.info_hashes.get_best();
    if (s.find_torrent(best).is_valid()) return TorrentEngine::hasItAlready();
    if (!QDir().mkpath(folder)) return QStringLiteral("The folder %1 can't be created. Choose another one in Save To.").arg(QDir::toNativeSeparators(folder));
    if (atp.ti) {
        if (const QString path = inTheWay(*atp.ti, folder); !path.isEmpty()) return inTheWayText(path);
    }
    atp.save_path = QDir::toNativeSeparators(folder).toStdString();
    lt::error_code ec;
    s.add_torrent(std::move(atp), ec);
    return ec ? QStringLiteral("The built-in engine didn't take it: %1").arg(text(ec.message())) : QString();
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------

BuiltinTorrents::BuiltinTorrents(QObject* parent) : TorrentEngine(parent), d(std::make_unique<Impl>())
{
    d->binPool.setMaxThreadCount(1);
    m_saveTimer.setInterval(5 * 60 * 1000);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] { saveAll(false); });
    m_netTimer.setInterval(3000);
    connect(&m_netTimer, &QTimer::timeout, this, &BuiltinTorrents::checkNetwork);
    m_listenTimer.setInterval(2000);
    m_listenTimer.setSingleShot(true);
    connect(&m_listenTimer, &QTimer::timeout, this, &BuiltinTorrents::listenAgain);
}

// The VPN has just connected and its address couldn't be used yet: libtorrent doesn't try again by itself.
void BuiltinTorrents::listenAgain()
{
    if (!d->ses || m_waiting) return;
    if (listenPort() > 0) {
        m_listenTries = 0;
        return;
    }
    if (++m_listenTries == kListenTries - 2) moveToFreePort();   // perhaps it is the port that is refused
    else d->ses->reopen_network_sockets();
}

// The chosen port is refused (Windows keeps some ports for WSL and Hyper-V, and those blocks can change after a
// restart): the engine moves to a free one instead of staying unreachable.
void BuiltinTorrents::moveToFreePort()
{
    const int was = m_opt.port;
    const int port = freePort(m_opt.loopbackOnly);
    if (port <= 0) return;
    m_opt.port = port;
    applyAll();
    emit message(was > 0 ? QStringLiteral("Port %1 can't be used on this PC (Windows keeps some ports for WSL and Hyper-V): now on port %2.").arg(was).arg(port)
                         : QStringLiteral("Now on port %1.").arg(port));
    emit portChanged(port);
}

void BuiltinTorrents::applyAll()
{
    if (d->ses) d->ses->apply_settings(pack(m_opt, m_bound, m_waiting));
}

// libtorrent closes its sockets for a new port, and the connections that ran over them. By itself it asks the same peers again
// only after a minute, or never where a tracker tells its peers only every half an hour: downloads stood still "for good".
void BuiltinTorrents::movePort()
{
    if (!d->ses) return;
    std::vector<std::pair<lt::torrent_handle, std::vector<lt::tcp::endpoint>>> were;
    for (const lt::torrent_handle& h : d->ses->get_torrents()) {
        if (!h.is_valid() || bool(h.flags() & lt::torrent_flags::paused)) continue;
        std::vector<lt::peer_info> peers;
        h.get_peer_info(peers);
        std::vector<lt::tcp::endpoint> at;
        for (const lt::peer_info& p : peers)
            if (p.flags & lt::peer_info::local_connection) at.push_back(p.remote_endpoint());   // those this PC called: their port is theirs
        were.emplace_back(h, std::move(at));
    }
    // Every connection ends properly first. Left open, they hung on the port that was gone, and nothing came in any more.
    if (!m_waiting) d->ses->pause();
    applyAll();
    callAgainSoon();
    m_refused = 0;
    const auto again = [this, were] {
        if (!d->ses || m_waiting) return;   // (waiting for the VPN: paused until it is there)
        d->ses->resume();
        for (const auto& [h, at] : were) {
            if (!h.is_valid()) continue;
            for (const lt::tcp::endpoint& ep : at) h.connect_peer(ep);
            h.force_reannounce(0, -1, lt::torrent_handle::ignore_min_interval);
            if (!m_opt.loopbackOnly) h.force_dht_announce();
        }
    };
    QTimer::singleShot(1500, this, again);
    QTimer::singleShot(6000, this, again);
    QTimer::singleShot(2500, this, [this] {
        if (d->ses && !m_waiting && m_bound.isEmpty() && listenPort() <= 0) moveToFreePort();   // the port is in use
        emit networkChanged();   // the port it listens on now
    });
}

// For half a minute, peers that were just left are called again at once instead of after a minute (libtorrent's patience): after
// a new port, and after Resume, where a torrent with few peers said "Stalled" for that long.
void BuiltinTorrents::callAgainSoon()
{
    if (!d->ses) return;
    const auto wait = [this](int seconds) {
        if (!d->ses) return;
        lt::settings_pack p;
        p.set_int(lt::settings_pack::min_reconnect_time, seconds);
        d->ses->apply_settings(p);
    };
    wait(1);
    const int turn = ++m_callTurn;
    QTimer::singleShot(30000, this, [this, wait, turn] {
        if (turn == m_callTurn) wait(lt::default_settings().get_int(lt::settings_pack::min_reconnect_time));
    });
}

void BuiltinTorrents::checkNetwork()
{
    if (!d->ses) return;
    if (!m_opt.vpnOnly || m_opt.loopbackOnly) {
        const bool changed = m_waiting || !m_bound.isEmpty();
        if (m_waiting) d->ses->resume();
        m_waiting = false;
        m_bound.clear();
        m_vpnName.clear();
        if (changed) {
            applyAll();
            emit message(QStringLiteral("The built-in engine uses any connection again."));
            emit networkChanged();
        }
        return;
    }
    const QList<netadapters::Adapter> all = netadapters::list();
    const netadapters::Adapter* vpn = netadapters::connectedVpn(all);
    if (!vpn) {
        if (m_waiting) return;
        m_waiting = true;
        m_bound.clear();
        m_vpnName.clear();
        d->ses->pause();   // first: nothing more is sent
        applyAll();
        emit message(QStringLiteral("The VPN isn't connected: the built-in engine waits, and sends nothing until it is."));
        emit networkChanged();
        return;
    }
    if (!m_waiting && vpn->addresses == m_bound) return;
    const bool wasWaiting = m_waiting;
    m_bound = vpn->addresses;
    m_vpnName = vpn->name == vpn->description ? vpn->name : QStringLiteral("%1, %2").arg(vpn->name, vpn->description);
    m_waiting = false;
    m_listenTries = 0;
    applyAll();
    if (wasWaiting) d->ses->resume();
    emit message(QStringLiteral("Only through the VPN: %1 (%2).").arg(m_vpnName, m_bound.join(QStringLiteral(", "))));
    emit networkChanged();
}

QString BuiltinTorrents::statusLine() const
{
    if (!d->ses) return QStringLiteral("Stopped.");
    if (m_opt.vpnOnly && !m_opt.loopbackOnly) {
        if (m_waiting) return QStringLiteral("Waiting for the VPN: nothing is sent until it connects.");
        return QStringLiteral("Running, on port %1, only through the VPN (%2).").arg(listenPort()).arg(m_vpnName);
    }
    const int port = listenPort();
    return port > 0 ? QStringLiteral("Running, on port %1.").arg(port) : QStringLiteral("Running.");
}

BuiltinTorrents::~BuiltinTorrents()
{
    stop();
    d->binPool.waitForDone();
}

int BuiltinTorrents::freePort(bool loopback)
{
    const QHostAddress where = loopback ? QHostAddress(QHostAddress::LocalHost) : QHostAddress(QHostAddress::AnyIPv4);
    for (int attempt = 0; attempt < 80; ++attempt) {
        const int port = int(QRandomGenerator::global()->bounded(20000, 49152));
        QTcpServer tcp;
        if (!tcp.listen(where, quint16(port))) continue;
        QUdpSocket udp;
        if (!udp.bind(where, quint16(port))) continue;
        return port;
    }
    return 0;
}

QString BuiltinTorrents::libraryVersion()
{
    return QStringLiteral("%1.%2.%3").arg(LIBTORRENT_VERSION_MAJOR).arg(LIBTORRENT_VERSION_MINOR).arg(LIBTORRENT_VERSION_TINY);
}
bool BuiltinTorrents::running() const { return d->ses != nullptr; }
int BuiltinTorrents::listenPort() const { return d->ses ? int(d->ses->listen_port()) : 0; }

void BuiltinTorrents::setOptions(const BuiltinOptions& o)
{
    const bool vpnBefore = m_opt.vpnOnly;
    const bool moved = o.port != m_opt.port;
    m_opt = o;
    if (!d->ses) return;
    if (o.vpnOnly && !vpnBefore && !o.loopbackOnly) {
        // Turned on while running: everything stops first, then the check binds to the VPN and resumes, if it's on.
        m_waiting = true;
        m_bound.clear();
        m_vpnName.clear();
        d->ses->pause();
        applyAll();
        checkNetwork();
        if (m_waiting) {
            emit message(QStringLiteral("The VPN isn't connected: the built-in engine waits, and sends nothing until it is."));
            emit networkChanged();
        }
        return;
    }
    if (moved) movePort();
    else applyAll();
    checkNetwork();
}

QString BuiltinTorrents::saveFolder(const QString& chosen) const
{
    if (!chosen.isEmpty()) return chosen;
    if (!m_opt.defaultSave.isEmpty()) return m_opt.defaultSave;
    return QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
}

void BuiltinTorrents::start(Done done)
{
    if (d->ses) {
        done(true, QString());
        return;
    }
    if (m_opt.stateFolder.isEmpty()) {
        done(false, QStringLiteral("The built-in engine has no folder for its state."));
        return;
    }
    d->resumeDir = m_opt.stateFolder + QStringLiteral("/resume");
    d->sessionFile = m_opt.stateFolder + QStringLiteral("/session.dat");
    QDir().mkpath(d->resumeDir);
    // Only through the VPN: the binding is known before the session exists, so not a single packet goes out another way.
    m_waiting = false;
    m_bound.clear();
    m_vpnName.clear();
    m_external.clear();
    if (m_opt.vpnOnly && !m_opt.loopbackOnly) {
        const QList<netadapters::Adapter> all = netadapters::list();
        if (const netadapters::Adapter* vpn = netadapters::connectedVpn(all)) {
            m_bound = vpn->addresses;
            m_vpnName = vpn->name == vpn->description ? vpn->name : QStringLiteral("%1, %2").arg(vpn->name, vpn->description);
        } else {
            m_waiting = true;
        }
    }
    try {
        lt::session_params params;
        QFile sf(d->sessionFile);
        if (sf.open(QIODevice::ReadOnly)) {
            const QByteArray b = sf.readAll();
            params = lt::read_session_params(lt::span<char const>(b.constData(), b.size()), lt::session::save_dht_state);
        }
        params.settings = pack(m_opt, m_bound, m_waiting);
#if LIBTORRENT_VERSION_NUM >= 20100
        // What libtorrent 2.1 takes by itself (pread, "experimental") lets a finished torrent wait for the flush of
        // others for more than a minute ("Writing to Disk"). This is the way of 2.0: written at once.
        params.disk_io_constructor = lt::mmap_disk_io_constructor;
#endif
        d->ses = std::make_unique<lt::session>(std::move(params));
        // The limits hold for every peer: by itself, libtorrent leaves those in the home network out of them.
        const std::uint32_t limited = 1u << static_cast<std::uint32_t>(lt::session::global_peer_class_id);
        lt::address_v6::bytes_type last;
        last.fill(0xff);
        lt::ip_filter all;
        all.add_rule(lt::address_v4::any(), lt::address_v4::broadcast(), limited);
        all.add_rule(lt::address_v6::any(), lt::address_v6(last), limited);
        d->ses->set_peer_class_filter(all);
        if (m_waiting) d->ses->pause();
    } catch (const std::exception& e) {
        d->end();
        done(false, QStringLiteral("The built-in engine didn't start: %1").arg(text(e.what())));
        return;
    }
    // libtorrent calls this from its own thread when alerts wait: they're read on the GUI thread.
    d->ses->set_alert_notify([this] { QMetaObject::invokeMethod(this, &BuiltinTorrents::drain, Qt::QueuedConnection); });

    int picked = 0;
    const QFileInfoList files = QDir(d->resumeDir).entryInfoList({QStringLiteral("*.resume")}, QDir::Files, QDir::Name);
    for (const QFileInfo& fi : files) {
        QFile f(fi.filePath());
        if (!f.open(QIODevice::ReadOnly)) continue;
        const QByteArray b = f.readAll();
        lt::error_code ec;
        lt::add_torrent_params atp = lt::read_resume_data(lt::span<char const>(b.constData(), b.size()), ec);
        if (ec) {
            emit trouble(QStringLiteral("A saved torrent couldn't be read (%1): %2").arg(fi.fileName(), text(ec.message())));
            continue;
        }
        if (atp.completed_time > 0) {
            const lt::sha1_hash best = atp.ti ? atp.ti->info_hashes().get_best() : atp.info_hashes.get_best();
            d->before.insert(hexOf(best));
            d->onDisk.insert(hexOf(best));
        }
        d->ses->async_add_torrent(std::move(atp));
        ++picked;
    }
    m_saveTimer.start();
    m_netTimer.start();
    m_listenTries = 0;
    QTimer::singleShot(2500, this, [this] {
        if (d->ses && !m_waiting && m_bound.isEmpty() && listenPort() <= 0) moveToFreePort();   // on the VPN: listenAgain
    });
    done(true, QString());
    if (picked > 0)
        emit message(QStringLiteral("Picked up %1 from the last run.").arg(core::fmt::countOf(picked, QStringLiteral("torrent"), QStringLiteral("torrents"))));
    if (m_opt.vpnOnly && !m_opt.loopbackOnly)
        emit message(m_waiting ? QStringLiteral("The VPN isn't connected: the built-in engine waits, and sends nothing until it is.")
                               : QStringLiteral("Only through the VPN: %1 (%2).").arg(m_vpnName, m_bound.join(QStringLiteral(", "))));
}

void BuiltinTorrents::stop()
{
    if (!d->ses) return;
    m_saveTimer.stop();
    m_netTimer.stop();
    m_listenTimer.stop();
    d->ses->set_alert_notify([] {});
    saveAll(true);
    try {
        const std::vector<char> buf = lt::write_session_params_buf(d->ses->session_state(lt::session::save_dht_state), lt::session::save_dht_state);
        QSaveFile f(d->sessionFile);
        if (f.open(QIODevice::WriteOnly)) {
            f.write(buf.data(), qsizetype(buf.size()));
            f.commit();
        }
    } catch (const std::exception&) {
    }
    d->end();
    const QStringList leaving = d->leaving.keys();
    for (const QString& hash : leaving) binFiles(hash);
    d->flushing.clear();
    d->onDisk.clear();
    d->before.clear();
    m_waiting = false;
    m_bound.clear();
    m_vpnName.clear();
    m_external.clear();
}

void BuiltinTorrents::saveAll(bool wait)
{
    if (!d->ses) return;
    if (wait) d->ses->pause();   // nothing changes while the state is written
    int asked = 0;
    for (const lt::torrent_handle& h : d->ses->get_torrents()) {
        if (!h.is_valid() || (!wait && !h.need_save_resume_data())) continue;
        h.save_resume_data(lt::torrent_handle::save_info_dict);
        ++asked;
    }
    if (!wait) return;   // the answers arrive as alerts (drain)
    QElapsedTimer t;
    t.start();
    while (asked > 0 && t.elapsed() < 8000) {
        if (!d->ses->wait_for_alert(std::chrono::milliseconds(200))) continue;
        std::vector<lt::alert*> alerts;
        d->ses->pop_alerts(&alerts);
        for (lt::alert* a : alerts) {
            if (const auto* rd = lt::alert_cast<lt::save_resume_data_alert>(a)) {
                writeResume(d->resumeDir, rd->params);
                --asked;
            } else if (lt::alert_cast<lt::save_resume_data_failed_alert>(a)) {
                --asked;
            }
        }
    }
}

void BuiltinTorrents::drain()
{
    if (!d->ses) return;
    std::vector<lt::alert*> alerts;
    d->ses->pop_alerts(&alerts);
    for (lt::alert* a : alerts) {
        if (const auto* rd = lt::alert_cast<lt::save_resume_data_alert>(a)) {
            if (rd->handle.is_valid()) writeResume(d->resumeDir, rd->params);
        } else if (const auto* at = lt::alert_cast<lt::add_torrent_alert>(a)) {
            if (at->error) emit trouble(QStringLiteral("A torrent couldn't be added: %1").arg(text(at->error.message())));
            else at->handle.save_resume_data(lt::torrent_handle::save_info_dict);
        } else if (const auto* m = lt::alert_cast<lt::metadata_received_alert>(a)) {
            // A magnet link's details arrived: only now its files are known.
            const std::shared_ptr<const lt::torrent_info> info = m->handle.torrent_file();
            if (const QString path = info ? inTheWay(*info, QDir::fromNativeSeparators(text(m->handle.status(lt::torrent_handle::query_save_path).save_path))) : QString(); !path.isEmpty()) {
                m->handle.unset_flags(lt::torrent_flags::auto_managed);
                m->handle.pause();
                emit trouble(QStringLiteral("%1 is paused. There is another file named %2 in its folder, and the download would write over it. Rename that file, then resume the torrent.")
                                 .arg(text(info->name()), QFileInfo(path).fileName()));
            }
            m->handle.save_resume_data(lt::torrent_handle::save_info_dict);
        } else if (const auto* f = lt::alert_cast<lt::torrent_finished_alert>(a)) {
            f->handle.save_resume_data(lt::torrent_handle::save_info_dict);
        } else if (const auto* ea = lt::alert_cast<lt::external_ip_alert>(a)) {
            const QString ip = text(ea->external_address.to_string());
            if (ip != m_external) {
                m_external = ip;
                emit message(QStringLiteral("Peers see this PC as %1.").arg(ip));
                emit networkChanged();
            }
        } else if (const auto* cf = lt::alert_cast<lt::cache_flushed_alert>(a)) {
            if (cf->handle.is_valid()) {
                const QString hash = hexOf(cf->handle.info_hashes().get_best());
                if (d->flushing.remove(hash)) d->onDisk.insert(hash);
            }
        } else if (const auto* rm = lt::alert_cast<lt::torrent_removed_alert>(a)) {
            const QString hash = hexOf(rm->info_hashes.get_best());
            d->flushing.remove(hash);
            d->onDisk.remove(hash);
            d->before.remove(hash);
            binFiles(hash);
            QFile::remove(d->resumeDir + QLatin1Char('/') + hash + QStringLiteral(".resume"));
        } else if (const auto* left = lt::alert_cast<lt::torrent_delete_failed_alert>(a)) {
            // Files of somebody else in its folder stay, and so does the folder: that's right, not a trouble.
            if (left->error == boost::system::errc::directory_not_empty) emit message(QStringLiteral("The removed torrent's folder stays: it has other files in it."));
            else emit trouble(QStringLiteral("Not all files of a removed torrent could be deleted: %1").arg(text(left->error.message())));
        } else if (lt::alert_cast<lt::listen_failed_alert>(a) && !m_bound.isEmpty() && m_listenTries < kListenTries) {
            if (!m_listenTimer.isActive()) m_listenTimer.start();
        } else if (const auto* lf = lt::alert_cast<lt::listen_failed_alert>(a)) {
            if (int(lf->port) == m_refused) continue;   // said already: one alert comes for each kind of address
            m_refused = int(lf->port);
            if (m_bound.isEmpty()) emit trouble(QStringLiteral("Port %1 can't be used: %2.").arg(m_refused).arg(text(lf->error.message())));
            else emit trouble(QStringLiteral("The VPN's address %1 can't be used, so nothing is sent or received: %2.").arg(text(lf->address.to_string()), text(lf->error.message())));
        } else if (lt::alert_cast<lt::listen_succeeded_alert>(a)) {
            emit networkChanged();   // the port in the page's line
        } else if (const auto* te = lt::alert_cast<lt::torrent_error_alert>(a)) {
            emit trouble(QStringLiteral("%1 stopped: %2").arg(nameOf(te->handle), text(te->error.message())));
        } else if (const auto* fe = lt::alert_cast<lt::file_error_alert>(a)) {
            emit trouble(QStringLiteral("%1: %2 couldn't be written or read: %3").arg(nameOf(fe->handle), QDir::toNativeSeparators(text(fe->filename())), text(fe->error.message())));
        }
    }
}

// The files of a torrent that can't be used yet. A file counts as complete only when it was so at the look before too: its
// last piece is on its way to the disk for a moment.
static QStringList unfinishedFiles(const lt::torrent_status& st, const core::QbtTorrent& t, QSet<int>& complete)
{
    const std::shared_ptr<const lt::torrent_info> info = st.handle.torrent_file();
    if (!info) return {};                                      // (a magnet link's details aren't here yet: no files either)
    const bool checking = t.state.startsWith(QLatin1String("checking"));
    std::vector<std::int64_t> have;
    if (!checking) st.handle.file_progress(have, lt::torrent_handle::piece_granularity);
    const lt::file_storage& files = info->files();
    QStringList out;
    QSet<int> now;
    for (const lt::file_index_t i : files.file_range()) {
        if (files.pad_file_at(i)) continue;
        const int n = static_cast<int>(i);
        const bool whole = n < int(have.size()) && have[std::size_t(n)] >= files.file_size(i);
        if (whole && (t.state != QLatin1String("finishing") || complete.contains(n))) now.insert(n);
        if (!whole || !complete.contains(n)) out << QDir::cleanPath(QDir::fromNativeSeparators(text(files.file_path(i, st.save_path))));
    }
    complete = now;
    return out;
}

void BuiltinTorrents::torrents(std::function<void(bool, QList<core::QbtTorrent>, QString)> done)
{
    if (!d->ses) {
        done(false, {}, QStringLiteral("The built-in engine isn't running."));
        return;
    }
    QList<core::QbtTorrent> out;
    // The name and the folder are only filled in when asked for.
    const auto flags = lt::torrent_handle::query_name | lt::torrent_handle::query_save_path;
    for (const lt::torrent_status& st : d->ses->get_torrent_status([](const lt::torrent_status&) { return true; }, flags)) {
        core::QbtTorrent t = toTorrent(st);
        if (d->before.contains(t.hash)) {
            if (st.state == lt::torrent_status::checking_files || st.state == lt::torrent_status::checking_resume_data) {
                t.progress = 1.0;
                if (t.state == QLatin1String("checkingDL")) t.state = QStringLiteral("checkingUP");
            } else if (!t.isDone()) {   // its files aren't all there any more
                d->before.remove(t.hash);
                d->onDisk.remove(t.hash);
            }
        }
        if (t.isDone() && !d->onDisk.contains(t.hash)) {
            // Complete in memory: written to disk first (cache_flushed_alert in drain), done after that.
            if (!d->flushing.contains(t.hash)) {
                d->flushing.insert(t.hash);
                st.handle.flush_cache();
            }
            t.progress = qMin(t.progress, 0.999);
            t.state = QStringLiteral("finishing");
            t.eta = -1;
        }
        t.knowsFiles = true;
        if (t.isDone()) d->complete.remove(t.hash);
        else t.unfinished = unfinishedFiles(st, t, d->complete[t.hash]);
        out << t;
    }
    done(true, out, QString());
}

void BuiltinTorrents::pause(const QStringList& hashes, Done done)
{
    if (!d->ses) return done(false, QStringLiteral("The built-in engine isn't running."));
    for (const lt::torrent_handle& h : find(*d->ses, hashes)) {
        h.unset_flags(lt::torrent_flags::auto_managed);   // or the queue would start it again
        h.pause();
    }
    done(true, QString());
}

void BuiltinTorrents::resume(const QStringList& hashes, Done done)
{
    if (!d->ses) return done(false, QStringLiteral("The built-in engine isn't running."));
    callAgainSoon();
    for (const lt::torrent_handle& h : find(*d->ses, hashes)) {
        h.set_flags(lt::torrent_flags::auto_managed);
        h.resume();
    }
    done(true, QString());
}

void BuiltinTorrents::remove(const QStringList& hashes, bool deleteFiles, Done done)
{
    if (!d->ses) return done(false, QStringLiteral("The built-in engine isn't running."));
    const auto batch = std::make_shared<Impl::Batch>();
    batch->done = done;
    for (const lt::torrent_handle& h : find(*d->ses, hashes)) {
        const QString hash = hexOf(h.info_hashes().get_best());
        d->complete.remove(hash);
        if (const std::shared_ptr<const lt::torrent_info> info = deleteFiles ? h.torrent_file() : nullptr) {
            Impl::Leaving l{QDir::fromNativeSeparators(text(h.status(lt::torrent_handle::query_save_path).save_path)), {}, batch};
            const lt::file_storage& files = info->files();
            for (const lt::file_index_t i : files.file_range())
                if (!files.pad_file_at(i)) l.files << QDir::fromNativeSeparators(text(files.file_path(i)));
            ++batch->left;
            d->leaving.insert(hash, l);
            QTimer::singleShot(5000, this, [this, hash] { binFiles(hash); });   // (should libtorrent never say that it's gone)
        }
        // libtorrent itself would delete the files for good: it only takes its own file of cut-off pieces away.
        d->ses->remove_torrent(h, deleteFiles ? lt::session::delete_partfile : lt::remove_flags_t{});
        QFile::remove(d->resumeDir + QLatin1Char('/') + hash + QStringLiteral(".resume"));
    }
    if (!batch->left) done(true, QString());
}

void BuiltinTorrents::binFiles(const QString& hash)
{
    const auto it = d->leaving.constFind(hash);
    if (it == d->leaving.constEnd()) return;
    const Impl::Leaving l = it.value();
    d->leaving.erase(it);
    d->binPool.start([this, l] {                             // (the destructor waits for it)
        core::torrents::Binned b = core::torrents::toBin(l.folder, l.files);
        // A file can stay open for a moment: a virus scanner, a player that is just closing.
        for (int again = 0; again < 5 && !b.stayed.isEmpty(); ++again) {
            QThread::msleep(500);
            const int went = b.went;
            b = core::torrents::toBin(l.folder, l.files);
            b.went += went;
        }
        QMetaObject::invokeMethod(this, [batch = l.batch, b] {
            batch->all.went += b.went;
            batch->all.stayed << b.stayed;
            if (--batch->left == 0) batch->done(true, core::torrents::stayedText(batch->all, syncrun::pcTrash()));
        }, Qt::QueuedConnection);
    });
}

void BuiltinTorrents::addUrls(const QStringList& urls, const QString& savePath, Done done)
{
    if (!d->ses) return done(false, QStringLiteral("The built-in engine isn't running."));
    if (urls.isEmpty()) return done(true, QString());
    const QString url = urls.first().trimmed();
    const QStringList rest = urls.mid(1);
    auto next = [this, rest, savePath, done](const QString& error) {
        if (!error.isEmpty()) done(false, error);
        else addUrls(rest, savePath, done);
    };
    if (url.startsWith(QLatin1String("magnet:"), Qt::CaseInsensitive)) {
        lt::error_code ec;
        lt::add_torrent_params atp = lt::parse_magnet_uri(url.toStdString(), ec);
        if (ec) return next(QStringLiteral("This magnet link is broken: a part of it is missing. Copy it again from its page."));
        return next(addParams(*d->ses, std::move(atp), saveFolder(savePath)));
    }
    // A link to a .torrent file: fetch it, then add it like a file. Only through the VPN: the fetch is an ordinary web
    // request that Windows sends its own way, so it's made only while that way is the VPN.
    if (m_opt.vpnOnly && !m_opt.loopbackOnly) {
        checkNetwork();
        if (m_waiting)
            return next(QStringLiteral("The VPN isn't connected, so the .torrent file isn't fetched. Connect the VPN and add the link again "
                                       "(a magnet link can be added now: it waits for the VPN)."));
        const QStringList from = netadapters::outgoingAddresses();
        if (from.isEmpty() || !std::all_of(from.begin(), from.end(), [this](const QString& a) { return m_bound.contains(a); }))
            return next(QStringLiteral("Web requests don't go through the VPN on this PC (split tunneling?), so the .torrent file isn't "
                                       "fetched. Use the magnet link, or download the .torrent file yourself and add it."));
    }
    if (!m_net) m_net = new QNetworkAccessManager(this);
    QNetworkRequest req{QUrl(url)};
    req.setTransferTimeout(30000);
    QNetworkReply* r = m_net->get(req);
    connect(r, &QNetworkReply::finished, this, [this, r, savePath, next] {
        r->deleteLater();
        switch (r->error()) {
        case QNetworkReply::NoError: break;
        case QNetworkReply::HostNotFoundError: return next(QStringLiteral("%1 wasn't found: check the link.").arg(r->url().host()));
        case QNetworkReply::ConnectionRefusedError:
        case QNetworkReply::OperationCanceledError:   // (it took too long)
        case QNetworkReply::TimeoutError: return next(QStringLiteral("%1 doesn't answer now.").arg(r->url().host()));
        case QNetworkReply::ContentNotFoundError:
        case QNetworkReply::ContentGoneError: return next(QStringLiteral("There is no .torrent file behind this link any more."));
        default: return next(QStringLiteral("The .torrent file didn't download: %1").arg(r->errorString()));
        }
        if (!d->ses) return next(QStringLiteral("The built-in engine isn't running."));
        next(addBytes(r->readAll(), savePath, QStringLiteral("There is no .torrent file behind this link.")));
    });
}

void BuiltinTorrents::addFile(const QString& torrentFile, const QString& savePath, Done done)
{
    if (!d->ses) return done(false, QStringLiteral("The built-in engine isn't running."));
    QFile f(torrentFile);
    if (!f.open(QIODevice::ReadOnly)) return done(false, QStringLiteral("%1 couldn't be read.").arg(QDir::toNativeSeparators(torrentFile)));
    const QString error = addBytes(f.readAll(), savePath, QStringLiteral("%1 isn't a .torrent file, or it's damaged.").arg(QFileInfo(torrentFile).fileName()));
    done(error.isEmpty(), error);
}

QString BuiltinTorrents::addBytes(const QByteArray& data, const QString& savePath, const QString& notOne)
{
    lt::error_code ec;
    lt::add_torrent_params atp = lt::load_torrent_buffer(lt::span<char const>(data.constData(), data.size()), ec, lt::load_torrent_limits{});
    if (ec) return notOne;
    return addParams(*d->ses, std::move(atp), saveFolder(savePath));
}

void BuiltinTorrents::defaultSavePath(std::function<void(QString)> done) { done(saveFolder(QString())); }

bool BuiltinTorrents::makeTorrent(const QString& file, const QString& torrentOut, QString* error)
{
    try {
        const QFileInfo fi(file);
        lt::create_torrent t(lt::list_files(QDir::toNativeSeparators(fi.absoluteFilePath()).toStdString()), 16 * 1024, lt::create_torrent::v1_only);
        // Not with lt::set_piece_hashes: it makes a loop of its own and takes it apart (see Impl::end).
        QFile in(fi.absoluteFilePath());
        if (!in.open(QIODevice::ReadOnly)) {
            if (error) *error = QStringLiteral("%1 couldn't be read.").arg(file);
            return false;
        }
        for (const lt::piece_index_t i : t.piece_range()) {
            const QByteArray piece = in.read(t.piece_size(i));
            if (piece.size() != t.piece_size(i)) {
                if (error) *error = QStringLiteral("%1 couldn't be read.").arg(file);
                return false;
            }
            t.set_hash(i, lt::hasher(lt::span<char const>(piece.constData(), piece.size())).final());
        }
        const std::vector<char> buf = t.generate_buf();
        QFile out(torrentOut);
        if (!out.open(QIODevice::WriteOnly) || out.write(buf.data(), qsizetype(buf.size())) != qsizetype(buf.size())) {
            if (error) *error = QStringLiteral("%1 couldn't be written.").arg(torrentOut);
            return false;
        }
        return true;
    } catch (const std::exception& e) {
        if (error) *error = text(e.what());
        return false;
    }
}

void BuiltinTorrents::connectPeer(const QString& hash, const QString& host, int port)
{
    if (!d->ses) return;
    for (const lt::torrent_handle& h : find(*d->ses, {hash}))
        h.connect_peer(lt::tcp::endpoint(lt::make_address(host.toStdString()), static_cast<unsigned short>(port)));
}
