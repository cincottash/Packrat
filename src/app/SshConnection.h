// A server connection that works on its own thread, so the window never waits on the network: run() hands a piece of
// work to the connection's thread and calls done() back on the window's thread with its result. Work runs one after
// the other, in the order given.
#pragma once

#include "core/Ssh.h"

#include <QCoreApplication>
#include <QObject>
#include <QPointer>
#include <QThread>
#include <atomic>
#include <functional>
#include <memory>

class SshConnection : public QObject {
    Q_OBJECT
public:
    explicit SshConnection(QObject* parent = nullptr);
    ~SshConnection() override;

    template <typename R>
    void run(std::function<R(core::SshSession&)> work, std::function<void(R)> done)
    {
        ++m_pending;
        QPointer<SshConnection> self(this);
        auto session = m_session;
        QMetaObject::invokeMethod(m_worker, [self, session, work, done] {
            R result = work(*session);
            QMetaObject::invokeMethod(qApp, [self, done, result] {
                if (!self) return;
                --self->m_pending;
                if (done) done(result);
                emit self->idle();
            }, Qt::QueuedConnection);
        }, Qt::QueuedConnection);
    }

    struct Opened {
        bool ok = false;
        QString error;
        core::SshSession::HostKey hostKey = core::SshSession::HostKey::Known;
        QString fingerprint;
        QString keyBefore;          // hostKey is Changed: the fingerprint that was known
        QString home;
        bool refused = false;       // the server didn't accept the password or key
        core::SshRoute route;       // the address in use
    };
    void open(const core::SshProfile& p, const QString& secret, const QString& knownHosts, bool acceptNewKey,
              std::function<void(Opened)> done);
    // The same server once more, signed in the same way (its key is known by then): a second line beside the first one,
    // for work that mustn't hold the first up.
    void openLike(const SshConnection& other, std::function<void(Opened)> done);
    void close();
    // Cuts the network connection now, from the window's thread: work that waits on a server that no longer answers
    // fails at once, and what follows it too, until open() is called again.
    void cut();
    bool isOpen() const { return m_open; }
    static bool isAnyOpen(const core::SshProfile& p);      // another page is connected there right now
    bool busy() const { return m_pending > 0; }
    const core::SshProfile& profile() const { return m_profile; }
    void setProfile(const core::SshProfile& p) { m_profile = p; }   // another name or media folder: the same connection
    QString secret() const { return m_secret; }                 // for a connection like this one (RemoteFilm)
    const core::SshRoute& route() const { return m_route; }     // the address in use, or used last
    QString fingerprint() const { return m_fingerprint; }       // of the server's key, once connected
    QString home() const { return m_home; }                     // the user's folder there, once connected
    // A flag long work (uploads, downloads) checks to stop early.
    std::shared_ptr<std::atomic_bool> stopFlag() const { return m_stop; }
    void stop() { *m_stop = true; }
    void clearStop() { *m_stop = false; }

signals:
    void idle();

private:
    QThread m_thread;
    QObject* m_worker = nullptr;
    std::shared_ptr<core::SshSession> m_session;
    std::shared_ptr<std::atomic_bool> m_stop = std::make_shared<std::atomic_bool>(false);
    core::SshProfile m_profile;
    core::SshRoute m_route;
    QString m_fingerprint, m_home;
    QString m_secret;               // of the last open(), in memory only: for openLike()
    bool m_open = false;
    int m_pending = 0;
};

// The known server keys (OpenSSH's known_hosts format) in the app data folder.
QString knownHostsFile();
// The credential store's name for a server's password or key passphrase.
QString serverSecretName(const core::SshProfile& p);
