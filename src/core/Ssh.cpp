#include "Ssh.h"

#ifdef Q_OS_WIN
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include <libssh2.h>
#include <libssh2_sftp.h>

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QRegularExpression>
#include <QMutex>
#include <QJsonArray>
#include <QFileInfo>
#include <QSaveFile>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QThread>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace core {

namespace {

#ifdef Q_OS_WIN
using RawSocket = SOCKET;
#else
using RawSocket = int;
#endif

void initOnce()
{
    static std::once_flag once;
    std::call_once(once, [] {
#ifdef Q_OS_WIN
        WSADATA wsa;
        WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
        libssh2_init(0);
    });
}

void closeSocket(qintptr s)
{
    if (s < 0) return;
#ifdef Q_OS_WIN
    closesocket(SOCKET(s));
#else
    ::shutdown(int(s), SHUT_RDWR);   // close() alone doesn't wake a call that waits on it in another thread (abort())
    ::close(int(s));
#endif
}

void setBlocking(qintptr s, bool on)
{
#ifdef Q_OS_WIN
    u_long nonBlocking = on ? 0 : 1;
    ioctlsocket(SOCKET(s), FIONBIO, &nonBlocking);
#else
    const int flags = fcntl(int(s), F_GETFL, 0);
    fcntl(int(s), F_SETFL, on ? (flags & ~O_NONBLOCK) : (flags | O_NONBLOCK));
#endif
}

// Waits until the socket can be read or written (as asked), at most ms. False: an error.
bool waitFor(qintptr s, bool read, bool write, int ms)
{
#ifdef Q_OS_WIN
    timeval tv{ms / 1000, (ms % 1000) * 1000};
    fd_set rd, wr;
    FD_ZERO(&rd);
    FD_ZERO(&wr);
    if (read) FD_SET(SOCKET(s), &rd);
    if (write) FD_SET(SOCKET(s), &wr);
    return select(0, &rd, &wr, nullptr, &tv) >= 0;
#else
    // poll, not select: an Android app may well have more than 1024 files open, where select's sets end (and
    // Android stops the app).
    pollfd p{int(s), short((read ? POLLIN : 0) | (write ? POLLOUT : 0)), 0};
    return ::poll(&p, 1, ms) >= 0 || errno == EINTR;
#endif
}

// How a connection that was started is getting on. 0: still trying, 1: connected, -1: failed.
int connectState(qintptr s)
{
#ifdef Q_OS_WIN
    timeval none{0, 0};
    fd_set wr, ex;   // a failed one shows in the third set on Windows
    FD_ZERO(&wr);
    FD_ZERO(&ex);
    FD_SET(SOCKET(s), &wr);
    FD_SET(SOCKET(s), &ex);
    if (select(0, nullptr, &wr, &ex, &none) < 0) return -1;
    if (FD_ISSET(SOCKET(s), &ex)) return -1;
    if (!FD_ISSET(SOCKET(s), &wr)) return 0;
#else
    pollfd p{int(s), POLLOUT, 0};
    const int n = ::poll(&p, 1, 0);
    if (n < 0) return errno == EINTR ? 0 : -1;
    if (n == 0) return 0;
#endif
    int e = 0;
#ifdef Q_OS_WIN
    int len = sizeof e;
#else
    socklen_t len = sizeof e;
#endif
    if (::getsockopt(RawSocket(s), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&e), &len) != 0) return -1;
    return e == 0 ? 1 : -1;
}

// A name's addresses, looked up on a thread of its own: a name that doesn't resolve now (a Tailscale one while
// Tailscale is off) can take many seconds, and the other address mustn't wait for it.
struct NameLookup {
    addrinfo* found = nullptr;
    std::atomic<bool> done{false};
    ~NameLookup()
    {
        if (found) freeaddrinfo(found);
    }
};

std::shared_ptr<NameLookup> lookUp(const QString& host, int port)
{
    auto l = std::make_shared<NameLookup>();
    const QByteArray h = host.toUtf8(), p = QByteArray::number(port);
    auto ask = [h, p](int flags, addrinfo** found) {
        addrinfo hints{};
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_flags = flags;
        if (getaddrinfo(h.constData(), p.constData(), &hints, found) != 0) *found = nullptr;
        return *found != nullptr;
    };
    if (ask(AI_NUMERICHOST, &l->found)) {   // 192.168.1.20: nothing to look up
        l->done = true;
        return l;
    }
    std::thread([l, ask] {
        ask(0, &l->found);
        l->done = true;
    }).detach();
    return l;
}

// An error that means the network connection itself is gone (not that the server refused something).
bool connectionGone(int e)
{
    return e == LIBSSH2_ERROR_SOCKET_SEND || e == LIBSSH2_ERROR_SOCKET_RECV || e == LIBSSH2_ERROR_SOCKET_DISCONNECT ||
           e == LIBSSH2_ERROR_SOCKET_TIMEOUT || e == LIBSSH2_ERROR_TIMEOUT;
}

thread_local QByteArray t_password;   // for keyboard-interactive sign-in

void kbdCallback(const char*, int, const char*, int, int numPrompts, const LIBSSH2_USERAUTH_KBDINT_PROMPT*,
                 LIBSSH2_USERAUTH_KBDINT_RESPONSE* responses, void**)
{
    for (int i = 0; i < numPrompts; ++i) {
        responses[i].text = static_cast<char*>(malloc(size_t(t_password.size()) + 1));
        memcpy(responses[i].text, t_password.constData(), size_t(t_password.size()));
        responses[i].length = unsigned(t_password.size());
    }
}

QString sftpError(LIBSSH2_SFTP* sftp, LIBSSH2_SESSION* s)
{
    switch (libssh2_sftp_last_error(sftp)) {
    case LIBSSH2_FX_NO_SUCH_FILE:
    case LIBSSH2_FX_NO_SUCH_PATH: return QStringLiteral("No such file or folder.");
    case LIBSSH2_FX_PERMISSION_DENIED: return QStringLiteral("Permission denied.");
    case LIBSSH2_FX_FILE_ALREADY_EXISTS: return QStringLiteral("Something with that name is already there.");
    case LIBSSH2_FX_DIR_NOT_EMPTY: return QStringLiteral("The folder isn't empty.");
    case LIBSSH2_FX_NO_SPACE_ON_FILESYSTEM:
    case LIBSSH2_FX_QUOTA_EXCEEDED: return QStringLiteral("The server's drive is full.");
    case LIBSSH2_FX_WRITE_PROTECT: return QStringLiteral("The drive is read-only.");
    default: return SshSession::lastError(s);
    }
}

// Why a write failed. For a full drive OpenSSH says no more than "failure": how much room there is tells.
QString whyNotWritten(LIBSSH2_SFTP* sftp, LIBSSH2_SESSION* s, const QByteArray& path)
{
    if (libssh2_session_last_errno(s) != LIBSSH2_ERROR_SFTP_PROTOCOL || libssh2_sftp_last_error(sftp) != LIBSSH2_FX_FAILURE) return sftpError(sftp, s);
    LIBSSH2_SFTP_STATVFS v{};
    if (libssh2_sftp_statvfs(sftp, path.constData(), size_t(path.size()), &v) == 0 && v.f_bavail * v.f_frsize < 1024 * 1024) return QStringLiteral("The server's drive is full.");
    return QStringLiteral("The server couldn't write it.");
}

}  // namespace

QList<SshRoute> SshProfile::routes() const
{
    const SshRoute home{host.trimmed(), false}, tail{tailscaleHost.trimmed(), true};
    QList<SshRoute> r;
    if (through != QLatin1String("tailscale") && !home.host.isEmpty()) r << home;
    if (through != QLatin1String("address") && !tail.host.isEmpty()) r << tail;
    // Only the other one is filled in: better that than none.
    if (r.isEmpty() && !home.host.isEmpty()) r << home;
    if (r.isEmpty() && !tail.host.isEmpty()) r << tail;
    return r;
}

void SshProfile::takeApart()
{
    static const QRegularExpression command(QStringLiteral("^ssh\\s+")), scheme(QStringLiteral("^ssh://"), QRegularExpression::CaseInsensitiveOption),
        option(QStringLiteral("(?:^|\\s)-p\\s*(\\d{1,5})(?=\\s|$)")), whole(QStringLiteral("^(?:([^\\s@:/]+)@)?(\\[[0-9a-fA-F:.]+\\]|[^\\s@:/\\[\\]]+)(?::(\\d{1,5}))?/?$"));
    for (QString* at : {&host, &tailscaleHost}) {
        QString s = at->trimmed();
        int typed = 0;
        if (command.match(s).hasMatch()) {
            s.remove(command);
            if (const auto m = option.match(s); m.hasMatch()) {
                typed = m.captured(1).toInt();
                s.remove(m.capturedStart(), m.capturedLength());
                s = s.trimmed();
            }
        }
        s.remove(scheme);
        const auto m = whole.match(s);
        if (!m.hasMatch()) continue;                          // (something else, an IPv6 address among them: as it was typed)
        if (!m.captured(1).isEmpty() && !user.isEmpty() && m.captured(1) != user) continue;      // two names: which one is asked in the form
        if (!m.captured(3).isEmpty()) typed = m.captured(3).toInt();
        *at = m.captured(2);
        if (at->startsWith(QLatin1Char('['))) *at = at->mid(1, at->size() - 2);
        if (typed > 0 && typed <= 65535) port = typed;
        if (user.isEmpty()) user = m.captured(1);
    }
}

namespace {
QString tidyFolder(QString path)
{
    path = path.trimmed();
    while (path.size() > 1 && path.endsWith(QLatin1Char('/'))) path.chop(1);
    return path;
}
QString knownHolds(const QString& h) { return h == QLatin1String("movies") || h == QLatin1String("tv") || h == QLatin1String("music") ? h : QString(); }
}  // namespace

QList<MediaFolder> SshProfile::media() const
{
    QList<MediaFolder> all;
    const auto add = [&all](const QString& path, const QString& holds) {
        const QString tidy = tidyFolder(path);
        if (!tidy.isEmpty() && std::none_of(all.cbegin(), all.cend(), [&](const MediaFolder& m) { return m.path == tidy; })) all << MediaFolder{tidy, knownHolds(holds)};
    };
    add(mediaFolder, mediaHolds);
    for (const MediaFolder& m : moreMedia) add(m.path, m.holds);
    return all;
}

void SshProfile::setMedia(const QList<MediaFolder>& folders)
{
    SshProfile p;                                             // (each once, without empty ones)
    p.moreMedia = folders;
    moreMedia = p.media();
    const MediaFolder first = moreMedia.isEmpty() ? MediaFolder() : moreMedia.takeFirst();
    mediaFolder = first.path;
    mediaHolds = first.holds;
}

QStringList SshProfile::mediaPaths() const
{
    QStringList l;
    for (const MediaFolder& m : media()) l << m.path;
    return l;
}

QJsonObject SshProfile::toJson() const
{
    QJsonArray more;
    for (const MediaFolder& m : moreMedia) more << QJsonObject{{QStringLiteral("path"), m.path}, {QStringLiteral("holds"), m.holds}};
    return QJsonObject{{QStringLiteral("media_holds"), mediaHolds}, {QStringLiteral("more_media"), more},
                       {QStringLiteral("tailscale_host"), tailscaleHost}, {QStringLiteral("through"), through},
                       {QStringLiteral("trusted_key"), trustedKey},
                       {QStringLiteral("name"), name},   {QStringLiteral("host"), host},       {QStringLiteral("port"), port},
                       {QStringLiteral("user"), user},   {QStringLiteral("auth"), auth},       {QStringLiteral("key_file"), keyFile},
                       {QStringLiteral("media_folder"), mediaFolder}, {QStringLiteral("wsl_key"), wslKey},
                       {QStringLiteral("read_only"), readOnly},
                       {QStringLiteral("pinned"), QJsonArray::fromStringList(pinned)}, {QStringLiteral("recent"), QJsonArray::fromStringList(recent)}};
}

SshProfile SshProfile::fromJson(const QJsonObject& o)
{
    SshProfile p;
    p.name = o.value(QLatin1String("name")).toString();
    p.host = o.value(QLatin1String("host")).toString();
    p.tailscaleHost = o.value(QLatin1String("tailscale_host")).toString();
    p.through = o.value(QLatin1String("through")).toString();
    if (p.through != QLatin1String("address") && p.through != QLatin1String("tailscale")) p.through = QStringLiteral("auto");
    p.trustedKey = o.value(QLatin1String("trusted_key")).toString();
    p.port = qBound(1, o.value(QLatin1String("port")).toInt(22), 65535);
    p.user = o.value(QLatin1String("user")).toString();
    p.auth = o.value(QLatin1String("auth")).toString(QStringLiteral("key"));
    if (p.auth != QLatin1String("password") && p.auth != QLatin1String("agent")) p.auth = QStringLiteral("key");
    p.keyFile = o.value(QLatin1String("key_file")).toString();
    p.mediaFolder = o.value(QLatin1String("media_folder")).toString();
    p.mediaHolds = knownHolds(o.value(QLatin1String("media_holds")).toString());
    for (const QJsonValue& v : o.value(QLatin1String("more_media")).toArray())
        p.moreMedia << MediaFolder{v.toObject().value(QLatin1String("path")).toString(), knownHolds(v.toObject().value(QLatin1String("holds")).toString())};
    p.wslKey = o.value(QLatin1String("wsl_key")).toBool();
    p.readOnly = o.value(QLatin1String("read_only")).toBool();
    for (const QJsonValue& v : o.value(QLatin1String("pinned")).toArray()) p.pinned << v.toString();
    for (const QJsonValue& v : o.value(QLatin1String("recent")).toArray()) p.recent << v.toString();
    return p;
}

namespace {
QString& alsoTrustedFile()
{
    static QString f;
    return f;
}
}  // namespace

void SshSession::setAlsoTrusted(const QString& knownHostsFile) { alsoTrustedFile() = knownHostsFile; }

namespace {
QString& commandPrefix()
{
    static QString p;
    return p;
}
}  // namespace

void SshSession::setCommandPrefix(const QString& prefix) { commandPrefix() = prefix; }

namespace {
// The server offers several keys (Ed25519, ECDSA, RSA) and libssh2 picks one by its own order. A key known for this
// address in a known_hosts file is asked for first, as OpenSSH does: otherwise the server's ECDSA key was checked
// against the Ed25519 one OpenSSH had trusted, and a known server counted as new (2026-12-21). hosts: the server's
// addresses (home and Tailscale), whose keys count for each other.
void preferKnownHostKeys(LIBSSH2_SESSION* s, const QStringList& files, const QStringList& hosts, int port)
{
    QList<QByteArray> wanted;
    for (const QString& h : hosts) wanted << (port == 22 ? h : QStringLiteral("[%1]:%2").arg(h).arg(port)).toUtf8();
    QStringList known;
    for (const QString& file : files) {
        if (file.isEmpty() || !QFileInfo::exists(file)) continue;
        LIBSSH2_KNOWNHOSTS* kh = libssh2_knownhost_init(s);
        if (!kh) continue;
        const QByteArray f = QFile::encodeName(file);
        if (libssh2_knownhost_readfile(kh, f.constData(), LIBSSH2_KNOWNHOST_FILE_OPENSSH) >= 0) {
            libssh2_knownhost* entry = nullptr;
            libssh2_knownhost* prev = nullptr;
            while (libssh2_knownhost_get(kh, &entry, prev) == 0) {
                prev = entry;
                if (!entry->name) continue;   // a hashed name: can't be read back
                if (!wanted.contains(QByteArray(entry->name))) continue;
                QStringList names;
                switch (entry->typemask & LIBSSH2_KNOWNHOST_KEY_MASK) {
                case LIBSSH2_KNOWNHOST_KEY_ED25519: names << QStringLiteral("ssh-ed25519"); break;
                case LIBSSH2_KNOWNHOST_KEY_ECDSA_256: names << QStringLiteral("ecdsa-sha2-nistp256"); break;
                case LIBSSH2_KNOWNHOST_KEY_ECDSA_384: names << QStringLiteral("ecdsa-sha2-nistp384"); break;
                case LIBSSH2_KNOWNHOST_KEY_ECDSA_521: names << QStringLiteral("ecdsa-sha2-nistp521"); break;
                case LIBSSH2_KNOWNHOST_KEY_SSHRSA:
                    names << QStringLiteral("rsa-sha2-512") << QStringLiteral("rsa-sha2-256") << QStringLiteral("ssh-rsa");
                    break;
                default: break;
                }
                for (const QString& n : names)
                    if (!known.contains(n)) known << n;
            }
        }
        libssh2_knownhost_free(kh);
    }
    if (known.isEmpty()) return;
    const char** algs = nullptr;
    const int n = libssh2_session_supported_algs(s, LIBSSH2_METHOD_HOSTKEY, &algs);
    if (n <= 0 || !algs) return;
    QStringList supported;
    for (int i = 0; i < n; ++i) supported << QString::fromLatin1(algs[i]);
    libssh2_free(s, algs);
    QStringList order;
    for (const QString& k : std::as_const(known))
        if (supported.contains(k)) order << k;
    for (const QString& k : std::as_const(supported))
        if (!order.contains(k)) order << k;
    if (!order.isEmpty()) libssh2_session_method_pref(s, LIBSSH2_METHOD_HOSTKEY, order.join(QLatin1Char(',')).toLatin1().constData());
}
}  // namespace

SshSession::SshSession() { initOnce(); }

SshSession::~SshSession() { disconnect(); }

QString SshSession::lastError(LIBSSH2_SESSION* s)
{
    if (!s) return QStringLiteral("Not connected.");
    char* msg = nullptr;
    int len = 0;
    libssh2_session_last_error(s, &msg, &len, 0);
    return msg && len > 0 ? QString::fromUtf8(msg, len) : QStringLiteral("Unknown error.");
}

QString SshSession::defaultKeyFile()
{
    const QDir ssh(QDir::home().filePath(QStringLiteral(".ssh")));
    for (const char* name : {"id_ed25519", "id_ecdsa", "id_rsa"})
        if (QFileInfo::exists(ssh.filePath(QString::fromLatin1(name)))) return ssh.filePath(QString::fromLatin1(name));
    return {};
}

QString SshSession::libraryVersion() { return QStringLiteral("libssh2 ") + QString::fromLatin1(libssh2_version(0)); }

bool SshSession::libraryWorks()
{
    initOnce();
    _LIBSSH2_SESSION* s = libssh2_session_init();
    if (!s) return false;
    const char** algs = nullptr;
    const int n = libssh2_session_supported_algs(s, LIBSSH2_METHOD_HOSTKEY, &algs);
    bool ed25519 = false, rsa = false;
    for (int i = 0; i < n; ++i) {
        ed25519 = ed25519 || qstrcmp(algs[i], "ssh-ed25519") == 0;
        rsa = rsa || qstrcmp(algs[i], "rsa-sha2-512") == 0;   // plain "ssh-rsa" is refused by today's servers
    }
    if (algs) libssh2_free(s, algs);
    libssh2_session_free(s);
    return ed25519 && rsa;
}

void SshSession::disconnect()
{
    closeAll();
    m_aborted = false;
}

void SshSession::closeAll()
{
    if (m_shell) {
        libssh2_session_set_blocking(m_session, 1);
        libssh2_channel_close(m_shell);
        libssh2_channel_free(m_shell);
        m_shell = nullptr;
    }
    if (m_sftp) {
        libssh2_sftp_shutdown(m_sftp);
        m_sftp = nullptr;
    }
    if (m_session) {
        libssh2_session_disconnect(m_session, "Bye");
        libssh2_session_free(m_session);
        m_session = nullptr;
    }
    // Whoever takes the socket out of m_live closes it: here, or abort() from another thread before (never twice).
    // (A connected socket is always in m_live until then.)
    if (m_live.exchange(-1) >= 0) closeSocket(m_socket);
    m_socket = -1;
    m_lost = false;
}

void SshSession::abort()
{
    // Closed, not only shut down: on Windows a shutdown() didn't wake a libssh2 call already waiting (it kept
    // trying until its 30-second limit). disconnect() then doesn't close it a second time.
    m_aborted = true;   // also for connect(), which may still be trying the addresses
    const qintptr s = m_live.exchange(-1);
    if (s >= 0) closeSocket(s);
}

int SshSession::dial(const QList<SshRoute>& routes, int port, QString* error)
{
    // Each address is tried without waiting for the one before it to give up (that takes 20 seconds or more when
    // nothing is there): the next one starts after a short head start, or at once when the one before has failed.
    constexpr int kHeadStart = 400, kGiveUp = 15000;
    struct Try {
        std::shared_ptr<NameLookup> lookup;
        bool looking = false;        // the name's addresses aren't known yet
        addrinfo* next = nullptr;    // the name's next address, when this one fails
        qintptr socket = -1;
        bool started = false, over = false;
        QString why;
    };
    std::vector<Try> tries(size_t(routes.size()));
    auto step = [](Try& t) {         // starts connecting to the next address of this name
        while (t.next) {
            const addrinfo* a = t.next;
            t.next = t.next->ai_next;
            const RawSocket raw = ::socket(a->ai_family, a->ai_socktype, a->ai_protocol);
#ifdef Q_OS_WIN
            if (raw == INVALID_SOCKET) continue;
#else
            if (raw < 0) continue;
#endif
            const qintptr s = qintptr(raw);
            setBlocking(s, false);
            if (::connect(raw, a->ai_addr, socklen_t(a->ai_addrlen)) == 0) {
                t.socket = s;
                return;
            }
#ifdef Q_OS_WIN
            const bool trying = WSAGetLastError() == WSAEWOULDBLOCK;
#else
            const bool trying = errno == EINPROGRESS;
#endif
            if (trying) {
                t.socket = s;
                return;
            }
            closeSocket(s);
        }
        t.over = true;
    };
    int winner = -1;
    QElapsedTimer clock;
    clock.start();
    qint64 lastStart = -kHeadStart;
    while (winner < 0 && !m_aborted && clock.elapsed() < kGiveUp) {
        bool running = false, waiting = false;
        for (size_t i = 0; i < tries.size() && winner < 0; ++i) {
            Try& t = tries[i];
            if (!t.started) {
                if (running && clock.elapsed() - lastStart < kHeadStart) {
                    waiting = true;
                    break;
                }
                t.started = t.looking = true;
                t.lookup = lookUp(routes.at(int(i)).host, port);
                lastStart = clock.elapsed();
            }
            if (t.over) continue;
            if (t.looking) {
                if (!t.lookup->done) {
                    running = true;
                    continue;
                }
                t.looking = false;
                const QString host = routes.at(int(i)).host;
                if (!t.lookup->found) {
                    t.over = true;
                    t.why = QStringLiteral("%1 can't be found (check the address).").arg(host);
                    continue;
                }
                t.why = QStringLiteral("%1 doesn't answer on port %2.").arg(host).arg(port);
                t.next = t.lookup->found;
                step(t);
                if (t.over) continue;
                lastStart = clock.elapsed();   // the head start counts from here, not from the name's lookup
            }
            const int state = connectState(t.socket);
            if (state > 0) {
                winner = int(i);
                break;
            }
            if (state < 0) {
                closeSocket(t.socket);
                t.socket = -1;
                step(t);
                if (t.over) continue;
            }
            running = true;
        }
        if (winner >= 0 || (!running && !waiting)) break;
        QThread::msleep(5);
    }
    QStringList why;
    for (size_t i = 0; i < tries.size(); ++i) {
        Try& t = tries[i];
        if (int(i) != winner && t.socket >= 0) closeSocket(t.socket);
        if (t.looking) t.why = QStringLiteral("%1 can't be found (check the address).").arg(routes.at(int(i)).host);
        if (!t.why.isEmpty()) why << t.why;
    }
    if (winner < 0) {
        if (error) *error = m_aborted ? QStringLiteral("Stopped.") : why.join(QLatin1Char(' '));
        return -1;
    }
    m_socket = tries[size_t(winner)].socket;
    setBlocking(m_socket, true);   // libssh2 switches it as it needs
    m_live = m_socket;
    // Keys typed into the console go out at once (as OpenSSH does for an interactive session), not held back by
    // Nagle's algorithm until the last little packet was acknowledged.
    int on = 1;
    ::setsockopt(RawSocket(m_socket), IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof on);
#ifdef Q_OS_LINUX   // Android too
    // A phone changes networks: a connection whose other end is gone ends after 20 seconds, not after 15 minutes, both
    // when something was sent and never acknowledged and when only an answer is waited for.
    const int idle = 10, every = 5, times = 2, unacknowledged = 20000;
    ::setsockopt(int(m_socket), SOL_SOCKET, SO_KEEPALIVE, &on, sizeof on);
    ::setsockopt(int(m_socket), IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof idle);
    ::setsockopt(int(m_socket), IPPROTO_TCP, TCP_KEEPINTVL, &every, sizeof every);
    ::setsockopt(int(m_socket), IPPROTO_TCP, TCP_KEEPCNT, &times, sizeof times);
    ::setsockopt(int(m_socket), IPPROTO_TCP, TCP_USER_TIMEOUT, &unacknowledged, sizeof unacknowledged);
#endif
    return winner;
}

namespace {
// A key as a known_hosts file has it (in base64), by its fingerprint.
QString fingerprintOf(const char* key)
{
    const QByteArray hash = QCryptographicHash::hash(QByteArray::fromBase64(key), QCryptographicHash::Sha256);
    return QStringLiteral("SHA256:") + QString::fromLatin1(hash.toBase64(QByteArray::OmitTrailingEquals));
}
// Notes the key the server showed for an address.
void noteHostKey(LIBSSH2_KNOWNHOSTS* in, const QString& host, int port, const char* key, size_t length, int type)
{
    int bit = LIBSSH2_KNOWNHOST_KEY_SSHRSA;
    switch (type) {
    case LIBSSH2_HOSTKEY_TYPE_DSS: bit = LIBSSH2_KNOWNHOST_KEY_SSHDSS; break;
    case LIBSSH2_HOSTKEY_TYPE_ECDSA_256: bit = LIBSSH2_KNOWNHOST_KEY_ECDSA_256; break;
    case LIBSSH2_HOSTKEY_TYPE_ECDSA_384: bit = LIBSSH2_KNOWNHOST_KEY_ECDSA_384; break;
    case LIBSSH2_HOSTKEY_TYPE_ECDSA_521: bit = LIBSSH2_KNOWNHOST_KEY_ECDSA_521; break;
    case LIBSSH2_HOSTKEY_TYPE_ED25519: bit = LIBSSH2_KNOWNHOST_KEY_ED25519; break;
    default: break;
    }
    const QByteArray name = (port == 22 ? host : QStringLiteral("[%1]:%2").arg(host).arg(port)).toUtf8();
    libssh2_knownhost_addc(in, name.constData(), nullptr, key, length, nullptr, 0, LIBSSH2_KNOWNHOST_TYPE_PLAIN | LIBSSH2_KNOWNHOST_KEYENC_RAW | bit, nullptr);
}
}  // namespace

// Only this address: the same server's other one keeps what it has (checkHostKey takes either). The file is written whole or
// not at all, so whatever happens the old key is there until the new one is.
bool SshSession::replaceHostKey(int port, const QString& knownHostsFile)
{
    size_t length = 0;
    int type = 0;
    const char* key = libssh2_session_hostkey(m_session, &length, &type);
    LIBSSH2_KNOWNHOSTS* kh = key ? libssh2_knownhost_init(m_session) : nullptr;
    if (!kh) return false;
    const auto end = qScopeGuard([kh] { libssh2_knownhost_free(kh); });
    // A file that can't be read whole isn't written: the other servers' keys would go.
    if (QFileInfo::exists(knownHostsFile) && libssh2_knownhost_readfile(kh, QFile::encodeName(knownHostsFile).constData(), LIBSSH2_KNOWNHOST_FILE_OPENSSH) < 0) return false;
    const QByteArray plain = m_route.host.toUtf8(), withPort = QStringLiteral("[%1]:%2").arg(m_route.host).arg(port).toUtf8();
    QList<libssh2_knownhost*> old;
    libssh2_knownhost* one = nullptr;
    for (libssh2_knownhost* last = nullptr; libssh2_knownhost_get(kh, &one, last) == 0; last = one)
        if (one->name && (withPort == one->name || (port == 22 && plain == one->name))) old << one;
    for (libssh2_knownhost* o : std::as_const(old))
        if (libssh2_knownhost_del(kh, o) != 0) return false;
    noteHostKey(kh, m_route.host, port, key, length, type);
    QByteArray all;
    for (libssh2_knownhost* last = nullptr; libssh2_knownhost_get(kh, &one, last) == 0; last = one) {
        QByteArray line(16384, Qt::Uninitialized);
        size_t n = 0;
        if (libssh2_knownhost_writeline(kh, one, line.data(), size_t(line.size()), &n, LIBSSH2_KNOWNHOST_FILE_OPENSSH) != 0) return false;
        all += line.left(qsizetype(n));
    }
    QSaveFile f(knownHostsFile);
    return f.open(QIODevice::WriteOnly) && f.write(all) == all.size() && f.commit();
}

SshSession::HostKey SshSession::checkHostKey(const SshProfile& p, const QString& host, const QString& knownHostsFile, bool acceptNewKey,
                                             QString* fingerprint)
{
    size_t keyLen = 0;
    int keyType = 0;
    const char* key = libssh2_session_hostkey(m_session, &keyLen, &keyType);
    const char* hash = libssh2_hostkey_hash(m_session, LIBSSH2_HOSTKEY_HASH_SHA256);
    const QString fp = hash ? QStringLiteral("SHA256:") + QString::fromLatin1(QByteArray(hash, 32).toBase64(QByteArray::OmitTrailingEquals)) : QString();
    if (fingerprint) *fingerprint = fp;
    // What a known_hosts file says about this key for an address of the server.
    auto lookUp = [&](LIBSSH2_KNOWNHOSTS* in, const QString& name, libssh2_knownhost** known = nullptr) {
        return libssh2_knownhost_checkp(in, name.toUtf8().constData(), p.port, key, keyLen,
                                        LIBSSH2_KNOWNHOST_TYPE_PLAIN | LIBSSH2_KNOWNHOST_KEYENC_RAW, known);
    };
    // Another key than the known one. Changed, unless it is the very one the user has said yes to, here.
    auto changed = [&](const QString& before) {
        m_keyBefore = before;
        m_replaceKey = !fp.isEmpty() && fp == p.newKey && host == p.newKeyAt;
        return m_replaceKey ? HostKey::Known : HostKey::Changed;
    };
    // The server's other address: its key counts here too, whichever way the server is reached.
    QStringList others;
    for (const QString& h : {p.host.trimmed(), p.tailscaleHost.trimmed()})
        if (!h.isEmpty() && h != host) others << h;
    LIBSSH2_KNOWNHOSTS* kh = libssh2_knownhost_init(m_session);
    const QByteArray khFile = QFile::encodeName(knownHostsFile);
    if (QFileInfo::exists(knownHostsFile)) libssh2_knownhost_readfile(kh, khFile.constData(), LIBSSH2_KNOWNHOST_FILE_OPENSSH);
    int check = lookUp(kh, host);
    if (check != LIBSSH2_KNOWNHOST_CHECK_MATCH)
        for (const QString& h : std::as_const(others)) {
            const int c = lookUp(kh, h);
            if (c == LIBSSH2_KNOWNHOST_CHECK_MATCH) {
                // The same server. Its key is noted for this address too, unless an older one is noted there.
                if (check == LIBSSH2_KNOWNHOST_CHECK_MISMATCH) check = c;
                else acceptNewKey = true;
                break;
            }
            if (c == LIBSSH2_KNOWNHOST_CHECK_MISMATCH) check = c;   // the server is known, and this isn't it
        }
    if (check == LIBSSH2_KNOWNHOST_CHECK_MISMATCH) {
        QString before;
        for (const QString& h : QStringList{host} + others) {
            libssh2_knownhost* known = nullptr;
            if (before.isEmpty() && lookUp(kh, h, &known) == LIBSSH2_KNOWNHOST_CHECK_MISMATCH && known && known->key) before = fingerprintOf(known->key);
        }
        libssh2_knownhost_free(kh);
        return changed(before);
    }
    if (check != LIBSSH2_KNOWNHOST_CHECK_MATCH) {
        // The fingerprint came with the server's settings (Add to Phone): this key, and no other.
        if (!p.trustedKey.isEmpty() && !acceptNewKey) {
            if (fp != p.trustedKey) {
                libssh2_knownhost_free(kh);
                return changed(p.trustedKey);
            }
            acceptNewKey = true;
        }
        // Already trusted with OpenSSH on this PC (the same key for this address): no question, it's taken over.
        if (!acceptNewKey && !alsoTrustedFile().isEmpty() && QFileInfo::exists(alsoTrustedFile())) {
            LIBSSH2_KNOWNHOSTS* other = libssh2_knownhost_init(m_session);
            const QByteArray otherFile = QFile::encodeName(alsoTrustedFile());
            if (other && libssh2_knownhost_readfile(other, otherFile.constData(), LIBSSH2_KNOWNHOST_FILE_OPENSSH) >= 0)
                for (const QString& h : QStringList{host} + others)
                    if (lookUp(other, h) == LIBSSH2_KNOWNHOST_CHECK_MATCH) acceptNewKey = true;
            if (other) libssh2_knownhost_free(other);
        }
        if (!acceptNewKey) {
            libssh2_knownhost_free(kh);
            return HostKey::Unknown;
        }
        noteHostKey(kh, host, p.port, key, keyLen, keyType);
        QDir().mkpath(QFileInfo(knownHostsFile).absolutePath());
        libssh2_knownhost_writefile(kh, khFile.constData(), LIBSSH2_KNOWNHOST_FILE_OPENSSH);
    }
    libssh2_knownhost_free(kh);
    return HostKey::Known;
}

// Whether a server is read only: one mark for each name, shared by all connections to it.
namespace {
using Lock = std::shared_ptr<std::atomic_bool>;
QMutex s_locksMutex;
QHash<QString, Lock>& locks()
{
    static QHash<QString, Lock> all;
    return all;
}
// first: what it is for a server nobody has said it for yet. (Later the settings count: a connection made with a copy of
// them from before would lock the server again.)
Lock lockOf(const QString& server, bool first = false)
{
    const QMutexLocker hold(&s_locksMutex);
    Lock& one = locks()[server];
    if (!one) one = std::make_shared<std::atomic_bool>(first);
    return one;
}
}  // namespace

bool SshSession::connect(const SshProfile& p, const QString& secret, const QString& knownHostsFile, bool acceptNewKey, QString* error,
                         HostKey* hostKey, QString* fingerprint)
{
    disconnect();
    m_refused = m_replaceKey = false;
    m_keyBefore.clear();
    m_name = p.name;
    m_readOnly = lockOf(p.name, p.readOnly);
    auto fail = [&](const QString& e) {
        if (error) *error = e;
        disconnect();
        return false;
    };
    auto refuse = [&](const QString& e) {
        m_refused = !lost();
        return fail(e);
    };
    QList<SshRoute> left = p.routes();
    if (left.isEmpty()) return fail(QStringLiteral("This server has no address yet."));
    const bool several = left.size() > 1;
    QStringList hosts;
    for (const QString& h : {p.host.trimmed(), p.tailscaleHost.trimmed()})
        if (!h.isEmpty()) hosts << h;
    if (hostKey) *hostKey = HostKey::Known;
    QString wrongHost, wrongKey, noSsh;   // what was wrong with an address that answered, when there's another to try
    for (;;) {
        // 1) The network connection.
        QString why;
        const int which = dial(left, p.port, &why);
        if (which < 0) {
            if (!wrongHost.isEmpty()) {
                if (hostKey) *hostKey = HostKey::Changed;
                if (fingerprint) *fingerprint = wrongKey;
                return fail(QStringLiteral("Another machine answers at %1: its key (%2) isn't your server's, so nothing was sent to it. %3")
                                .arg(wrongHost, wrongKey, why));
            }
            return fail(noSsh.isEmpty() ? why : noSsh + QLatin1Char(' ') + why);
        }
        m_route = left.takeAt(which);

        // 2) SSH, and the server's key.
        m_session = libssh2_session_init();
        if (!m_session) return fail(QStringLiteral("SSH couldn't start."));
        libssh2_session_set_blocking(m_session, 1);
        libssh2_session_set_timeout(m_session, 30000);
        preferKnownHostKeys(m_session, {knownHostsFile, alsoTrustedFile()}, hosts, p.port);
        if (libssh2_session_handshake(m_session, libssh2_socket_t(m_socket)) != 0) {
            noSsh = QStringLiteral("SSH didn't start: %1").arg(lastError(m_session));
            if (left.isEmpty() || m_aborted) return fail(noSsh);
            closeAll();
            continue;
        }
        QString fp;
        const HostKey state = checkHostKey(p, m_route.host, knownHostsFile, acceptNewKey, &fp);
        if (fingerprint) *fingerprint = fp;
        if (state == HostKey::Known) break;
        if (state == HostKey::Changed && !left.isEmpty()) {
            wrongHost = m_route.host;
            wrongKey = fp;
            closeAll();
            continue;
        }
        if (hostKey) *hostKey = state;
        if (state == HostKey::Unknown) return fail(QStringLiteral("First connection to %1: its key %2 isn't known yet.").arg(m_route.host, fp));
        return fail(QStringLiteral("The server's key has changed since the last connection%1 (%2). That can mean the server was "
                                   "reinstalled, or that someone is in between. Not connected.")
                        .arg(several ? QStringLiteral(" at ") + m_route.host : QString(), fp));
    }

    // Let in: only now a new key takes the old one's place (SshProfile::newKey).
    const auto letIn = [&] {
        return !m_replaceKey || replaceHostKey(p.port, knownHostsFile) || fail(QStringLiteral("The server's new key couldn't be saved on this device, so the old one stays. Not connected."));
    };

    // 3) Signing in.
    const QByteArray user = p.user.toUtf8();
    const char* methods = libssh2_userauth_list(m_session, user.constData(), unsigned(user.size()));
    if (!methods && libssh2_userauth_authenticated(m_session)) return letIn();
    const QString offered = methods ? QString::fromLatin1(methods) : QString();
    bool ok = false;
    if (p.auth == QLatin1String("agent")) {
        LIBSSH2_AGENT* agent = libssh2_agent_init(m_session);
        if (agent && libssh2_agent_connect(agent) == 0 && libssh2_agent_list_identities(agent) == 0) {
            libssh2_agent_publickey* id = nullptr;
            libssh2_agent_publickey* prev = nullptr;
            while (libssh2_agent_get_identity(agent, &id, prev) == 0) {
                if (libssh2_agent_userauth(agent, user.constData(), id) == 0) {
                    ok = true;
                    break;
                }
                prev = id;
            }
            libssh2_agent_disconnect(agent);
        }
        if (agent) libssh2_agent_free(agent);
        if (!ok) return fail(QStringLiteral("The SSH agent had no key the server accepts (is Pageant or the OpenSSH agent running?)."));
    } else if (p.auth == QLatin1String("password")) {
        const QByteArray pw = secret.toUtf8();
        ok = libssh2_userauth_password_ex(m_session, user.constData(), unsigned(user.size()), pw.constData(), unsigned(pw.size()), nullptr) == 0;
        if (!ok && offered.contains(QLatin1String("keyboard-interactive"))) {
            t_password = pw;
            ok = libssh2_userauth_keyboard_interactive_ex(m_session, user.constData(), unsigned(user.size()), kbdCallback) == 0;
            t_password.clear();
        }
        if (!ok) return refuse(QStringLiteral("The server refused the user name or password."));
    } else if (!p.keyData.isEmpty()) {
        ok = libssh2_userauth_publickey_frommemory(m_session, user.constData(), size_t(user.size()), nullptr, 0, p.keyData.constData(),
                                                   size_t(p.keyData.size()), nullptr) == 0;
        if (!ok) return refuse(QStringLiteral("The server didn't accept this device's key: %1").arg(lastError(m_session)));
    } else {
        const QString keyFile = p.keyFile.isEmpty() ? defaultKeyFile() : p.keyFile;
        if (keyFile.isEmpty() || !QFileInfo::exists(keyFile))
            return fail(QStringLiteral("No SSH key found. Choose the key file in the server's settings."));
        const QByteArray kf = QFile::encodeName(QDir::toNativeSeparators(keyFile));
        const QByteArray pass = secret.toUtf8();
        ok = libssh2_userauth_publickey_fromfile_ex(m_session, user.constData(), unsigned(user.size()), nullptr, kf.constData(),
                                                    pass.isEmpty() ? nullptr : pass.constData()) == 0;
        // A saved secret that isn't this key's (a password typed into Key Passphrase): the key may have none.
        if (!ok && !pass.isEmpty())
            ok = libssh2_userauth_publickey_fromfile_ex(m_session, user.constData(), unsigned(user.size()), nullptr, kf.constData(), nullptr) == 0;
        if (!ok) return refuse(QStringLiteral("The server didn't accept the key %1: %2").arg(QDir::toNativeSeparators(keyFile), lastError(m_session)));
    }
    return letIn();
}

bool SshSession::waitSocket(int ms)
{
    const int dir = libssh2_session_block_directions(m_session);
    return waitFor(m_socket, dir & LIBSSH2_SESSION_BLOCK_INBOUND, dir & LIBSSH2_SESSION_BLOCK_OUTBOUND, ms);
}

void SshSession::setReadOnly(const QString& server, bool on) { *lockOf(server) = on; }

bool SshSession::isReadOnly(const QString& server)
{
    const QMutexLocker hold(&s_locksMutex);
    const Lock one = locks().value(server);
    return one && *one;
}

void SshSession::renameReadOnly(const QString& from, const QString& to)
{
    const QMutexLocker hold(&s_locksMutex);
    if (from != to && locks().contains(from)) locks().insert(to, locks().take(from));
}

QString SshSession::readOnlyText(const QString& server)
{
    return QStringLiteral("%1 is read only here. You can turn that off in its settings.").arg(server.isEmpty() ? QStringLiteral("This server") : QStringLiteral("“%1”").arg(server));
}

bool SshSession::mayChange(QString* error) const
{
    if (!m_readOnly || !*m_readOnly) return true;
    if (error) *error = readOnlyText(m_name);
    return false;
}

bool SshSession::exec(const QString& command, QByteArray* out, QByteArray* err, int* exitCode, QString* error,
                      const std::function<bool()>& cancel)
{
    return mayChange(error) && look(command, out, err, exitCode, error, cancel);
}

bool SshSession::look(const QString& command, QByteArray* out, QByteArray* err, int* exitCode, QString* error,
                      const std::function<bool()>& cancel)
{
    if (!m_session) {
        if (error) *error = QStringLiteral("Not connected.");
        return false;
    }
    LIBSSH2_CHANNEL* ch = libssh2_channel_open_session(m_session);
    if (!ch) {
        if (error) *error = lastError(m_session);
        return false;
    }
    // libssh2 sends no command longer than about 34 KB (a move of a hundred files): a long one goes through the
    // command's input, whose end stays open for stoppable() to wait on.
    QByteArray cmd = (commandPrefix() + command).toUtf8(), script;
    if (cmd.size() > 30000) {
        script = std::exchange(cmd, QByteArray());
        cmd = QStringLiteral("exec sh -c 'eval \"$(head -c %1)\"'").arg(script.size()).toLatin1();
    }
    bool sent = libssh2_channel_exec(ch, cmd.constData()) == 0;
    for (qsizetype at = 0; sent && at < script.size();) {
        const ssize_t n = libssh2_channel_write(ch, script.constData() + at, size_t(script.size() - at));
        if (n < 0) sent = false;
        else at += n;
    }
    if (!sent) {
        if (error) *error = lastError(m_session);
        libssh2_channel_free(ch);
        return false;
    }
    // Both streams at once (non-blocking), so a command that writes a lot to one never waits on the other.
    libssh2_session_set_blocking(m_session, 0);
    char buf[16384];
    bool stopped = false, broken = false;
    for (;;) {
        bool any = false;
        ssize_t n = 0;
        // About 1 MB in one go: cancel() is asked in between, and can take away what came, also while a lot comes.
        for (int part = 0; part < 64 && (n = libssh2_channel_read(ch, buf, sizeof buf)) > 0; ++part) {
            if (out) out->append(buf, qsizetype(n));
            any = true;
        }
        broken = n < 0 && connectionGone(int(n));
        while (!broken && (n = libssh2_channel_read_stderr(ch, buf, sizeof buf)) > 0) {
            if (err) err->append(buf, qsizetype(n));
            any = true;
        }
        if (libssh2_channel_eof(ch)) {
            broken = false;
            break;
        }
        if (broken || m_aborted) {   // without this it would wait for the end of a command that can't answer any more
            broken = true;
            break;
        }
        if (cancel && cancel()) {
            stopped = true;
            break;
        }
        if (!any) waitSocket(100);
    }
    libssh2_session_set_blocking(m_session, 1);
    if (!broken) libssh2_channel_close(ch);
    if (exitCode) *exitCode = stopped || broken ? -1 : libssh2_channel_get_exit_status(ch);
    libssh2_channel_free(ch);
    if (broken) m_lost = true;
    if (error && stopped) *error = QStringLiteral("Stopped.");
    if (error && broken) *error = QStringLiteral("The connection was lost.");
    return !stopped && !broken;
}

bool SshSession::lost() const
{
    return m_lost || m_aborted || (m_session && connectionGone(libssh2_session_last_errno(m_session)));
}

LIBSSH2_SFTP* SshSession::sftp(QString* error)
{
    if (!m_session) {
        if (error) *error = QStringLiteral("Not connected.");
        return nullptr;
    }
    if (!m_sftp) m_sftp = libssh2_sftp_init(m_session);
    if (!m_sftp && error)
        *error = libssh2_session_last_errno(m_session) ? QStringLiteral("The server doesn't offer SFTP: %1").arg(lastError(m_session))
                                                       : QStringLiteral("The server doesn't offer SFTP, the part of SSH that files go through.");
    return m_sftp;
}

QString SshSession::realPath(const QString& path, QString* error)
{
    LIBSSH2_SFTP* s = sftp(error);
    if (!s) return {};
    char buf[4096];
    const QByteArray p = path.toUtf8();
    const int n = libssh2_sftp_realpath(s, p.constData(), buf, sizeof buf);
    if (n <= 0) {
        if (error) *error = sftpError(s, m_session);
        return {};
    }
    return QString::fromUtf8(buf, n);
}

static RemoteEntry entryFrom(const QString& name, const LIBSSH2_SFTP_ATTRIBUTES& a)
{
    RemoteEntry e;
    e.name = name;
    e.size = (a.flags & LIBSSH2_SFTP_ATTR_SIZE) ? qint64(a.filesize) : 0;
    if (a.flags & LIBSSH2_SFTP_ATTR_ACMODTIME) e.modified = QDateTime::fromSecsSinceEpoch(qint64(a.mtime));
    if (a.flags & LIBSSH2_SFTP_ATTR_PERMISSIONS) {
        e.permissions = quint32(a.permissions);
        e.isDir = LIBSSH2_SFTP_S_ISDIR(a.permissions);
        e.isLink = LIBSSH2_SFTP_S_ISLNK(a.permissions);
    }
    return e;
}

bool SshSession::list(const QString& path, QList<RemoteEntry>* entries, QString* error, const std::function<bool()>& cancel)
{
    LIBSSH2_SFTP* s = sftp(error);
    if (!s) return false;
    const QByteArray p = path.toUtf8();
    LIBSSH2_SFTP_HANDLE* h = libssh2_sftp_opendir(s, p.constData());
    if (!h) {
        if (error) *error = sftpError(s, m_session);
        return false;
    }
    char name[1024], longEntry[1024];
    LIBSSH2_SFTP_ATTRIBUTES a;
    int n, looked = 0;
    while ((n = libssh2_sftp_readdir_ex(h, name, sizeof name, longEntry, sizeof longEntry, &a)) > 0) {
        if (cancel && cancel()) {
            libssh2_sftp_closedir(h);
            if (error) *error = QStringLiteral("Stopped.");
            return false;
        }
        const QString nm = QString::fromUtf8(name, n);
        if (nm == QLatin1String(".") || nm == QLatin1String("..")) continue;
        RemoteEntry e = entryFrom(nm, a);
        const QByteArray full = joinRemote(path, nm).toUtf8();
        quint32 rights = e.permissions;
        if (e.isLink) {   // where a link points decides whether it opens like a folder
            LIBSSH2_SFTP_ATTRIBUTES t;
            if (libssh2_sftp_stat(s, full.constData(), &t) == 0) {
                e.isDir = LIBSSH2_SFTP_S_ISDIR(t.permissions);
                rights = quint32(t.permissions);
                if (!e.isDir) e.size = qint64(t.filesize);
            } else if (libssh2_sftp_last_error(s) == LIBSSH2_FX_NO_SUCH_FILE) {
                e.broken = true;
                const int len = libssh2_sftp_readlink(s, full.constData(), longEntry, sizeof longEntry - 1);
                if (len > 0) e.target = QString::fromUtf8(longEntry, len);
            }
        }
        // Can this user look into it? Asked only of folders that aren't open to everyone, and not of hundreds.
        if (e.isDir && (rights & 0555) != 0555 && looked++ < 40) {
            if (LIBSSH2_SFTP_HANDLE* inside = libssh2_sftp_opendir(s, full.constData())) libssh2_sftp_closedir(inside);
            else e.closed = libssh2_sftp_last_error(s) == LIBSSH2_FX_PERMISSION_DENIED;
        }
        entries->append(e);
    }
    const QString why = n < 0 ? sftpError(s, m_session) : QString();
    libssh2_sftp_closedir(h);
    if (n < 0) {   // the listing broke off: a part of a folder is never taken for all of it
        if (error) *error = why;
        return false;
    }
    return true;
}

bool SshSession::stat(const QString& path, RemoteEntry* entry, QString* error)
{
    LIBSSH2_SFTP* s = sftp(error);
    if (!s) return false;
    LIBSSH2_SFTP_ATTRIBUTES a;
    const QByteArray p = path.toUtf8();
    if (libssh2_sftp_stat(s, p.constData(), &a) != 0) {
        if (error) *error = sftpError(s, m_session);
        return false;
    }
    if (entry) *entry = entryFrom(path.section(QLatin1Char('/'), -1), a);
    return true;
}

bool SshSession::rename(const QString& from, const QString& to, QString* error)
{
    if (!mayChange(error)) return false;
    LIBSSH2_SFTP* s = sftp(error);
    if (!s) return false;
    RemoteEntry existing;
    if (stat(to, &existing, nullptr)) {   // never over something that's there
        if (error) *error = QStringLiteral("Something named %1 is already there.").arg(to.section(QLatin1Char('/'), -1));
        return false;
    }
    const QByteArray f = from.toUtf8(), t = to.toUtf8();
    if (libssh2_sftp_rename_ex(s, f.constData(), unsigned(f.size()), t.constData(), unsigned(t.size()),
                               LIBSSH2_SFTP_RENAME_ATOMIC | LIBSSH2_SFTP_RENAME_NATIVE) != 0) {
        if (error) *error = sftpError(s, m_session);
        return false;
    }
    return true;
}

bool SshSession::setTime(const QString& path, qint64 seconds, int mode, QString* error)
{
    if (!mayChange(error)) return false;
    LIBSSH2_SFTP* s = sftp(error);
    if (!s) return false;
    LIBSSH2_SFTP_ATTRIBUTES a{};
    a.flags = LIBSSH2_SFTP_ATTR_ACMODTIME;
    a.atime = a.mtime = static_cast<unsigned long>(qBound<qint64>(0, seconds, 0xffffffffLL));   // (all that SFTP 3 can say)
    if (mode >= 0) {
        a.flags |= LIBSSH2_SFTP_ATTR_PERMISSIONS;
        a.permissions = static_cast<unsigned long>(mode & 07777);
    }
    const QByteArray p = path.toUtf8();
    if (libssh2_sftp_stat_ex(s, p.constData(), unsigned(p.size()), LIBSSH2_SFTP_SETSTAT, &a) != 0) {
        if (error) *error = sftpError(s, m_session);
        return false;
    }
    return true;
}

bool SshSession::makeFolder(const QString& path, QString* error)
{
    if (!mayChange(error)) return false;
    LIBSSH2_SFTP* s = sftp(error);
    if (!s) return false;
    const QStringList parts = path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    QString cur = path.startsWith(QLatin1Char('/')) ? QString() : QStringLiteral(".");
    for (const QString& part : parts) {
        cur += QLatin1Char('/') + part;
        if (stat(cur, nullptr, nullptr)) continue;
        const QByteArray c = cur.toUtf8();
        if (libssh2_sftp_mkdir(s, c.constData(), 0755) != 0) {
            if (error) *error = QStringLiteral("%1: %2").arg(cur, sftpError(s, m_session));
            return false;
        }
    }
    return true;
}

bool SshSession::removeFile(const QString& path, QString* error)
{
    if (!mayChange(error)) return false;
    LIBSSH2_SFTP* s = sftp(error);
    if (!s) return false;
    const QByteArray p = path.toUtf8();
    if (libssh2_sftp_unlink(s, p.constData()) != 0) {
        if (error) *error = sftpError(s, m_session);
        return false;
    }
    return true;
}

bool SshSession::removeTree(const QString& path, QString* error, qint64* gone)
{
    if (!mayChange(error)) return false;
    LIBSSH2_SFTP* s = sftp(error);
    if (!s) return false;
    QList<RemoteEntry> entries;
    if (!list(path, &entries, error)) return false;
    for (const RemoteEntry& e : std::as_const(entries)) {
        const QString child = joinRemote(path, e.name);
        if (e.isDir && !e.isLink) {
            if (!removeTree(child, error, gone)) return false;
        } else if (!removeFile(child, error)) {
            return false;
        } else if (gone) {
            ++*gone;
        }
    }
    const QByteArray p = path.toUtf8();
    if (libssh2_sftp_rmdir(s, p.constData()) != 0) {
        if (error) *error = sftpError(s, m_session);
        return false;
    }
    if (gone) ++*gone;
    return true;
}

// What an unfinished transfer is called: with a mark made of the source's place, size and date, so only the very same
// file is carried on with later, never another one of that name.
static QString unfinishedName(const QString& target, const QString& source, qint64 size, const QDateTime& date, const QString& ending)
{
    const QByteArray mark = QCryptographicHash::hash(QStringLiteral("%1\n%2\n%3").arg(source).arg(size).arg(date.toSecsSinceEpoch()).toUtf8(),
                                                     QCryptographicHash::Sha256).toHex().left(8);
    const qsizetype slash = target.lastIndexOf(QLatin1Char('/'));
    QString name = target.mid(slash + 1);
    const QString end = QLatin1Char('.') + QString::fromLatin1(mark) + ending;
    while (name.size() > 1 && name.toUtf8().size() + end.size() > 250) name.chop(name.at(name.size() - 1).isLowSurrogate() ? 2 : 1);   // a name has 255 bytes at most
    return target.left(slash + 1) + name + end;
}

QString SshSession::uploadPart(const QString& local, const QString& remote)
{
    const QFileInfo f(local);
    return unfinishedName(remote, f.absoluteFilePath(), f.size(), f.lastModified(), QStringLiteral(".yta-part"));
}

bool SshSession::upload(const QString& local, const QString& remote, const std::function<bool(qint64, qint64)>& progress, QString* error)
{
    if (!mayChange(error)) return false;
    LIBSSH2_SFTP* s = sftp(error);
    if (!s) return false;
    QFile in(local);
    if (!in.open(QIODevice::ReadOnly)) {
        if (error) *error = in.errorString();
        return false;
    }
    const qint64 total = in.size();
    RemoteEntry there;
    qint64 offset = 0;
    if (stat(remote, &there, nullptr) && !there.isDir && there.size < total) offset = there.size;   // carry on
    else if (stat(remote, &there, nullptr) && there.size == total) {
        if (progress) progress(total, total);
        return true;                                                                  // already there
    }
    if (offset > 0 && !in.seek(offset)) offset = 0;   // a source that can only be read from its start (a phone's cloud file)
    const QByteArray r = remote.toUtf8();
    const unsigned long flags = LIBSSH2_FXF_WRITE | LIBSSH2_FXF_CREAT | (offset > 0 ? 0 : LIBSSH2_FXF_TRUNC);
    LIBSSH2_SFTP_HANDLE* h = libssh2_sftp_open(s, r.constData(), flags, 0644);
    if (!h) {
        if (error) *error = sftpError(s, m_session);
        return false;
    }
    if (offset > 0) libssh2_sftp_seek64(h, libssh2_uint64_t(offset));
    qint64 done = offset;
    QByteArray buf;
    bool ok = true;
    while (ok && !(buf = in.read(256 * 1024)).isEmpty()) {
        const char* p = buf.constData();
        qsizetype left = buf.size();
        while (left > 0) {
            const ssize_t n = libssh2_sftp_write(h, p, size_t(left));
            if (n < 0) {
                if (error) *error = whyNotWritten(s, m_session, r);
                ok = false;
                break;
            }
            p += n;
            left -= n;
        }
        done += buf.size();
        if (ok && progress && !progress(done, total)) {
            if (error) *error = QStringLiteral("Stopped.");
            ok = false;
        }
    }
    // A source that stopped early (a stick pulled out, a cloud file that broke off) isn't a whole file.
    if (ok && (in.error() != QFileDevice::NoError || done < total)) {
        if (error) *error = in.error() != QFileDevice::NoError ? in.errorString() : QStringLiteral("It couldn't be read to its end.");
        ok = false;
    }
    if (libssh2_sftp_close(h) != 0 && ok) {
        if (error) *error = sftpError(s, m_session);
        ok = false;
    }
    return ok;
}

bool SshSession::readStart(const QString& remote, qint64 maxBytes, QByteArray* data, QString* error)
{
    LIBSSH2_SFTP* s = sftp(error);
    if (!s) return false;
    const QByteArray r = remote.toUtf8();
    LIBSSH2_SFTP_HANDLE* h = libssh2_sftp_open(s, r.constData(), LIBSSH2_FXF_READ, 0);
    if (!h) {
        if (error) *error = sftpError(s, m_session);
        return false;
    }
    data->clear();
    char buf[64 * 1024];
    while (data->size() < maxBytes) {
        const ssize_t n = libssh2_sftp_read(h, buf, size_t(qMin<qint64>(sizeof buf, maxBytes - data->size())));
        if (n < 0) {   // broke off: a part is never taken for all of it
            if (error) *error = sftpError(s, m_session);
            libssh2_sftp_close(h);
            return false;
        }
        if (n == 0) break;
        data->append(buf, qsizetype(n));
    }
    libssh2_sftp_close(h);
    return true;
}

bool SshSession::writeNew(const QString& remote, const QByteArray& data, QString* error, bool* made)
{
    if (made) *made = false;
    if (!mayChange(error)) return false;
    LIBSSH2_SFTP* s = sftp(error);
    if (!s) return false;
    const QByteArray r = remote.toUtf8();
    LIBSSH2_SFTP_HANDLE* h = libssh2_sftp_open(s, r.constData(), LIBSSH2_FXF_WRITE | LIBSSH2_FXF_CREAT | LIBSSH2_FXF_EXCL, 0600);
    if (!h) {
        if (error) *error = sftpError(s, m_session);
        return false;
    }
    if (made) *made = true;
    const char* p = data.constData();
    qsizetype left = data.size();
    bool ok = true;
    while (left > 0) {
        const ssize_t n = libssh2_sftp_write(h, p, size_t(left));
        if (n < 0) {
            if (error) *error = sftpError(s, m_session);
            ok = false;
            break;
        }
        p += n;
        left -= n;
    }
    if (libssh2_sftp_close(h) != 0 && ok) {
        if (error) *error = sftpError(s, m_session);
        ok = false;
    }
    return ok;
}

bool SshSession::read(const QString& remote, qint64 from, const std::function<bool(const char*, qint64)>& to, QString* error)
{
    LIBSSH2_SFTP* s = sftp(error);
    if (!s) return false;
    const QByteArray r = remote.toUtf8();
    LIBSSH2_SFTP_HANDLE* h = libssh2_sftp_open(s, r.constData(), LIBSSH2_FXF_READ, 0);
    if (!h) {
        if (error) *error = sftpError(s, m_session);
        return false;
    }
    if (from > 0) libssh2_sftp_seek64(h, libssh2_uint64_t(from));
    char buf[256 * 1024];
    ssize_t n;
    bool ok = true;
    while (ok && (n = libssh2_sftp_read(h, buf, sizeof buf)) > 0) ok = to(buf, n);
    if (ok && n < 0) {
        if (error) *error = sftpError(s, m_session);
        ok = false;
    }
    libssh2_sftp_close(h);
    return ok;
}

bool SshSession::download(const QString& remote, const QString& local, const std::function<bool(qint64, qint64)>& progress, QString* error, QString* named)
{
    RemoteEntry info;
    if (!stat(remote, &info, error)) return false;
    QFile out(unfinishedName(QDir::fromNativeSeparators(local), remote, info.size, info.modified, QStringLiteral(".part")));
    const qint64 have = out.exists() && out.size() < info.size ? out.size() : 0;
    if (!out.open(have > 0 ? (QIODevice::WriteOnly | QIODevice::Append) : (QIODevice::WriteOnly | QIODevice::Truncate))) {
        if (error) *error = out.errorString();
        return false;
    }
    qint64 done = have;
    const bool ok = read(remote, have, [&](const char* bytes, qint64 n) {
        if (out.write(bytes, n) != n) {
            if (error) *error = out.errorString();
            return false;
        }
        done += n;
        if (progress && !progress(done, info.size)) {
            if (error) *error = QStringLiteral("Stopped.");
            return false;
        }
        return true;
    }, error);
    const bool written = out.flush();
    const QString why = out.errorString();
    if (info.modified.isValid()) out.setFileTime(info.modified, QFileDevice::FileModificationTime);   // (its date comes with it, as with any copy)
    out.close();
    if (!ok) return false;
    if (!written || done < info.size) {   // never the real name for a part of it
        if (error) *error = written ? QStringLiteral("Only %1 of %2 bytes came.").arg(done).arg(info.size) : why;
        return false;
    }
    // (It was free when the download began. What has come there since is somebody's own.)
    QString at = local;
    const QFileInfo f(local);
    for (int n = 2; QFileInfo::exists(at) || QFileInfo(at).isSymLink(); ++n) {
        if (!named || n > 9999) {
            if (error) *error = QStringLiteral("Something named %1 is there now.").arg(f.fileName());
            return false;
        }
        at = f.dir().filePath(f.completeBaseName() + QStringLiteral(" (%1)").arg(n) + (f.suffix().isEmpty() ? QString() : QLatin1Char('.') + f.suffix()));
    }
    if (!out.rename(at)) {
        if (error) *error = out.errorString();
        return false;
    }
    if (named) *named = at;
    return true;
}

bool SshSession::openShell(int cols, int rows, QString* error)
{
    if (!m_session) {
        if (error) *error = QStringLiteral("Not connected.");
        return false;
    }
    m_shell = libssh2_channel_open_session(m_session);
    if (!m_shell) {
        if (error) *error = lastError(m_session);
        return false;
    }
    const char term[] = "xterm-256color";
    if (libssh2_channel_request_pty_ex(m_shell, term, sizeof term - 1, nullptr, 0, cols, rows, 0, 0) != 0 ||
        libssh2_channel_shell(m_shell) != 0) {
        if (error) *error = lastError(m_session);
        libssh2_channel_free(m_shell);
        m_shell = nullptr;
        return false;
    }
    libssh2_session_set_blocking(m_session, 0);   // this session is the terminal's alone from now on
    return true;
}

int SshSession::readShell(char* buffer, int size, int waitMs)
{
    if (!m_shell) return -1;
    ssize_t n = libssh2_channel_read(m_shell, buffer, size_t(size));
    if (n > 0) return int(n);
    ssize_t e = libssh2_channel_read_stderr(m_shell, buffer, size_t(size));
    if (e > 0) return int(e);
    if (libssh2_channel_eof(m_shell)) return -1;
    if (n == LIBSSH2_ERROR_EAGAIN || n == 0) {
        // Short: the console's thread also sends the keys typed meanwhile, so a key waits at most this long.
        waitSocket(waitMs);
        return 0;
    }
    return -1;
}

bool SshSession::writeShell(const QByteArray& data)
{
    if (!m_shell) return false;
    const char* p = data.constData();
    qsizetype left = data.size();
    while (left > 0) {
        const ssize_t n = libssh2_channel_write(m_shell, p, size_t(left));
        if (n == LIBSSH2_ERROR_EAGAIN) {
            waitSocket(50);
            continue;
        }
        if (n < 0) return false;
        p += n;
        left -= n;
    }
    return true;
}

void SshSession::resizeShell(int cols, int rows)
{
    if (!m_shell) return;
    while (libssh2_channel_request_pty_size_ex(m_shell, cols, rows, 0, 0) == LIBSSH2_ERROR_EAGAIN) waitSocket(50);
}

bool SshSession::shellClosed() const { return !m_shell || libssh2_channel_eof(m_shell); }

QString shellQuote(const QString& s)
{
    QString q = s;
    q.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    return QLatin1Char('\'') + q + QLatin1Char('\'');
}

QString joinRemote(const QString& folder, const QString& name)
{
    if (folder.isEmpty()) return name;
    return folder.endsWith(QLatin1Char('/')) ? folder + name : folder + QLatin1Char('/') + name;
}

QString parentRemote(const QString& path)
{
    QString p = path;
    while (p.size() > 1 && p.endsWith(QLatin1Char('/'))) p.chop(1);
    const int at = int(p.lastIndexOf(QLatin1Char('/')));
    if (at <= 0) return QStringLiteral("/");
    return p.left(at);
}

}  // namespace core
