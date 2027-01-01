// SSH and SFTP through libssh2: sign in to a server, run commands, browse and change its files, copy files both
// ways, and open an interactive terminal. Every call blocks: use a session from one worker thread only.
#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QStringList>
#include <QList>
#include <QString>
#include <atomic>
#include <functional>
#include <memory>

struct _LIBSSH2_SESSION;
struct _LIBSSH2_SFTP;
struct _LIBSSH2_CHANNEL;

namespace core {

// One way to reach a server: its own address (at home, or a public name), or its address in Tailscale's network.
struct SshRoute {
    QString host;
    bool tailscale = false;
};

// A folder on a server that holds films, shows or music. A library can lie in several of them: shows on two drives, say.
struct MediaFolder {
    QString path;
    QString holds;                      // movies, tv, music; empty: everything
    bool operator==(const MediaFolder&) const = default;
};

// A server as the user set it up (Files page). Passwords and key passphrases live in the credential store.
struct SshProfile {
    QString name;                       // shown: "Media Server"
    QString host;                       // its address at home
    QString tailscaleHost;              // the same server in Tailscale's network ("media.tail1234.ts.net", 100.x.y.z)
    QString through = QStringLiteral("auto");   // auto (the address first, then Tailscale), address, tailscale
    int port = 22;
    QString user;
    QString auth = QStringLiteral("key");   // key, password, agent
    QString keyFile;                    // private key (empty: the usual ones in ~/.ssh)
    QString mediaFolder;                // where the Jellyfin library is on the server, e.g. /srv/media: the first of media()
    QString mediaHolds;                 // what that one holds
    QList<MediaFolder> moreMedia;       // the others
    bool wslKey = false;                // Set Up Key Sign-In put a copy of the key in WSL: rsync signs in with it
    QStringList pinned;                 // folders pinned to Places
    QStringList recent;                 // folders opened lately, newest first (8 at most)
    QString trustedKey;                 // the server key's fingerprint ("SHA256:..."), known before the first connection
                                        // (Add to Phone): that key is trusted without a question, any other is refused
    QByteArray keyData;                 // the private key itself, in place of keyFile (the phone's, from Android's
                                        // key store). Only in memory: toJson() leaves it out.
    QString newKeyAt, newKey;           // only in memory too: the user trusts this key ("SHA256:...") at this address, where
                                        // another one is known. It takes that one's place, but only once the sign-in with it worked.
    bool readOnly = false;              // Read Only: nothing on this server is changed from here (setReadOnly below)

    bool isValid() const { return !routes().isEmpty() && !user.isEmpty(); }
    // The addresses to try, in order. One of them is always there when the server has any address at all.
    QList<SshRoute> routes() const;
    QList<MediaFolder> media() const;   // all of its media folders, each once
    void setMedia(const QList<MediaFolder>& folders);
    QStringList mediaPaths() const;
    QString address() const { return host.isEmpty() ? tailscaleHost : host; }   // the one shown in lists
    // Addresses typed or pasted with more in them ("sam@media:2222", "ssh -p 2222 sam@media", "ssh://media/"): the port and,
    // if there is none yet, the user go to their own fields.
    void takeApart();
    QJsonObject toJson() const;
    static SshProfile fromJson(const QJsonObject& o);
};

struct RemoteEntry {
    QString name;
    qint64 size = 0;
    QDateTime modified;
    bool isDir = false;
    bool isLink = false;
    quint32 permissions = 0;
    bool broken = false;        // a link whose target isn't there
    QString target;             // where a broken link points
    bool closed = false;        // a folder this user can't look into
};

class SshSession {
public:
    SshSession();
    ~SshSession();
    SshSession(const SshSession&) = delete;
    SshSession& operator=(const SshSession&) = delete;

    enum class HostKey { Known, Unknown, Changed };
    // Connects and signs in. The server's key is checked against knownHostsFile (OpenSSH's format): an unknown key
    // fails with *hostKey = Unknown and its fingerprint, unless acceptNewKey (then it's added); a changed key always
    // fails. secret: the password or the key's passphrase (may be empty).
    // With two addresses (home and Tailscale) the first gets a short head start and the first to answer is used. A
    // key known for one of them counts for the other: it's the same server. When another machine answers at one of
    // them (away from home, someone else's 192.168.1.20), nothing is sent to it and the other address is used.
    bool connect(const SshProfile& p, const QString& secret, const QString& knownHostsFile, bool acceptNewKey, QString* error,
                 HostKey* hostKey = nullptr, QString* fingerprint = nullptr);
    void disconnect();
    bool isConnected() const { return m_session != nullptr; }
    const SshRoute& route() const { return m_route; }            // the address in use since connect()
    bool lost() const;                                           // the network connection broke (a call failed for that)
    QString keyBefore() const { return m_keyBefore; }            // the fingerprint that was known, when connect() said Changed
    bool refused() const { return m_refused; }                   // connect() failed because of the password or key
    // From another thread: the network connection is cut, so a call that waits on it (a server that stopped
    // answering) fails at once instead of after the 30-second time limit. disconnect() still has to follow.
    void abort();

    // Runs a command (through the server's shell) and collects what it prints. cancel() is asked now and then.
    // exec() is for commands that may change something: a server that is read only gets none of them. look() is for
    // those that only read, and works there too: use it for nothing else.
    bool exec(const QString& command, QByteArray* out, QByteArray* err, int* exitCode, QString* error,
              const std::function<bool()>& cancel = {});
    bool look(const QString& command, QByteArray* out, QByteArray* err, int* exitCode, QString* error,
              const std::function<bool()>& cancel = {});

    // Read Only, by the server's name: set for every server when the settings are read or saved. It counts at once,
    // for the connections that are open as well. While it's on, everything here that changes something fails with
    // readOnlyText(). (What is typed into the terminal isn't looked at.)
    static void setReadOnly(const QString& server, bool on);
    static bool isReadOnly(const QString& server);
    static void renameReadOnly(const QString& from, const QString& to);   // the server's new name: open connections go by it too
    static QString readOnlyText(const QString& server);

    QString realPath(const QString& path, QString* error);   // "." -> the home folder
    // cancel: looked at between two entries; a listing given up is a failed one.
    bool list(const QString& path, QList<RemoteEntry>* entries, QString* error, const std::function<bool()>& cancel = {});
    bool stat(const QString& path, RemoteEntry* entry, QString* error);
    bool rename(const QString& from, const QString& to, QString* error);
    bool makeFolder(const QString& path, QString* error);         // and the missing folders above it
    bool removeFile(const QString& path, QString* error);
    bool removeTree(const QString& path, QString* error, qint64* gone = nullptr);   // a folder and everything in it; gone: how many items went
    // When it was last changed (seconds since 1970), and its rights (0644; -1: as they are).
    bool setTime(const QString& path, qint64 seconds, int mode, QString* error);
    // progress(done, total) returns false to stop. A remote file that's smaller is carried on with, so `remote` is
    // uploadPart()'s name: an unfinished file never has the real one, and only the very same local file is carried on
    // with. false when the source couldn't be read to its end.
    static QString uploadPart(const QString& local, const QString& remote);
    bool upload(const QString& local, const QString& remote, const std::function<bool(qint64, qint64)>& progress, QString* error);
    // Never over something that is there by the end: it then gets the next free name, told in `named`; without that it fails.
    bool download(const QString& remote, const QString& local, const std::function<bool(qint64, qint64)>& progress, QString* error, QString* named = nullptr);
    // A file from `from` on, piece by piece: to(bytes, how many) returns false to stop (it says why itself).
    bool read(const QString& remote, qint64 from, const std::function<bool(const char*, qint64)>& to, QString* error);
    // The first maxBytes of a file, into memory (the preview pane's pictures and text).
    bool readStart(const QString& remote, qint64 maxBytes, QByteArray* data, QString* error);
    // A new small file with these bytes, only the owner may read or write it (the config editor's; see ConfigFiles.h).
    // A file that's there already is never written over: it fails. *made: the file is this call's own, also if it
    // broke off half-way (only then may it be taken away again).
    bool writeNew(const QString& remote, const QByteArray& data, QString* error, bool* made = nullptr);

    // The interactive terminal: a shell on a pseudo-terminal of this size. Reads and writes don't block.
    bool openShell(int cols, int rows, QString* error);
    // Bytes read, 0: none within waitMs, -1: closed.
    int readShell(char* buffer, int size, int waitMs = 8);
    bool writeShell(const QByteArray& data);
    void resizeShell(int cols, int rows);
    bool shellClosed() const;
    int socket() const { return int(m_socket); }

    // A second known_hosts file, only read: a server whose key is in it counts as trusted (and is added to the app's
    // own file) without the first-connection question. The app sets OpenSSH's own ~/.ssh/known_hosts, so a server
    // already trusted with `ssh` on this PC isn't asked about again. Empty: none (the default).
    static void setAlsoTrusted(const QString& knownHostsFile);
    // Tests: put in front of every command exec() runs (the local test server's "export HOME=<sandbox>; ", so nothing
    // that uses ~ reaches the real home folder). Empty: none (the default).
    static void setCommandPrefix(const QString& prefix);
    static QString lastError(_LIBSSH2_SESSION* s);
    static QString defaultKeyFile();                              // ~/.ssh/id_ed25519, else id_rsa, else ""
    static QString libraryVersion();                              // "libssh2 1.11.1"
    static bool libraryWorks();                                   // it starts, and signs in with ed25519 and RSA keys

private:
    bool mayChange(QString* error) const;
    _LIBSSH2_SFTP* sftp(QString* error);
    bool waitSocket(int ms);
    void closeAll();                      // what disconnect() does, inside connect()
    // The first of these addresses that answers becomes m_socket: its place in the list, or -1 (*error says why).
    int dial(const QList<SshRoute>& routes, int port, QString* error);
    // The server's key against the known ones (and *fingerprint). acceptNewKey: an unknown one is added.
    HostKey checkHostKey(const SshProfile& p, const QString& host, const QString& knownHostsFile, bool acceptNewKey,
                         QString* fingerprint);
    bool replaceHostKey(int port, const QString& knownHostsFile);    // the known keys of this address go, the server's own comes

    _LIBSSH2_SESSION* m_session = nullptr;
    _LIBSSH2_SFTP* m_sftp = nullptr;
    _LIBSSH2_CHANNEL* m_shell = nullptr;
    qintptr m_socket = -1;
    std::atomic<qintptr> m_live{-1};      // the socket, for abort() from another thread
    std::atomic<bool> m_aborted{false};   // abort() was called: connect() stops trying
    SshRoute m_route;
    bool m_lost = false, m_refused = false;
    QString m_keyBefore;
    bool m_replaceKey = false;           // the server showed SshProfile::newKey: kept once it has let this one in
    QString m_name;                       // the server's, and whether it's read only now
    std::shared_ptr<std::atomic_bool> m_readOnly;
};

// A quoted argument for a POSIX shell: 'it'\''s'.
QString shellQuote(const QString& s);
QString joinRemote(const QString& folder, const QString& name);   // "/a" + "b" -> "/a/b"
QString parentRemote(const QString& path);                        // "/a/b" -> "/a"

}  // namespace core
