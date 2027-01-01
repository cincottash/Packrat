#include "SshConnection.h"

#include "AppData.h"

#include <QCoreApplication>
#include <QDir>
#include <QSet>

#include <algorithm>

namespace {
QSet<const SshConnection*>& all()                         // (made, asked and gone on the window's thread)
{
    static QSet<const SshConnection*> l;
    return l;
}
}  // namespace

bool SshConnection::isAnyOpen(const core::SshProfile& p)
{
    return std::any_of(all().cbegin(), all().cend(), [&p](const SshConnection* c) {
        const core::SshProfile& o = c->m_profile;
        return c->m_open && o.name == p.name && o.host == p.host && o.tailscaleHost == p.tailscaleHost && o.port == p.port && o.user == p.user;
    });
}

SshConnection::SshConnection(QObject* parent) : QObject(parent), m_session(std::make_shared<core::SshSession>())
{
    all().insert(this);
    m_worker = new QObject;
    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    m_thread.start();
}

SshConnection::~SshConnection()
{
    all().remove(this);
    *m_stop = true;
    // A call still waiting on the network (a server that stopped answering) fails at once, so the thread ends and
    // the app can quit (it was destroyed while still running and the app crashed, 2026-12-21).
    m_session->abort();
    auto session = m_session;
    QMetaObject::invokeMethod(m_worker, [session] { session->disconnect(); }, Qt::QueuedConnection);
    m_thread.quit();
    m_thread.wait(10000);
}

void SshConnection::open(const core::SshProfile& p, const QString& secret, const QString& knownHosts, bool acceptNewKey,
                         std::function<void(Opened)> done)
{
    m_profile = p;
    m_secret = secret;
    run<Opened>([p, secret, knownHosts, acceptNewKey](core::SshSession& s) {
        Opened o;
        o.ok = s.connect(p, secret, knownHosts, acceptNewKey, &o.error, &o.hostKey, &o.fingerprint);
        o.keyBefore = s.keyBefore();
        o.refused = s.refused();
        o.route = s.route();
        if (o.ok) {
            QString err;
            o.home = s.realPath(QStringLiteral("."), &err);
        }
        return o;
    }, [this, done](Opened o) {
        m_open = o.ok;
        m_route = o.route;
        m_fingerprint = o.ok ? o.fingerprint : QString();
        m_home = o.ok ? o.home : QString();
        if (done) done(o);
    });
}

void SshConnection::openLike(const SshConnection& other, std::function<void(Opened)> done)
{
    core::SshProfile p = other.m_profile;
    if (other.m_route.tailscale) p.host.clear();   // the address in use there, no second look for it
    else if (!other.m_route.host.isEmpty()) p.tailscaleHost.clear();
    open(p, other.m_secret, knownHostsFile(), false, std::move(done));
}

void SshConnection::close()
{
    m_open = false;
    run<bool>([](core::SshSession& s) {
        s.disconnect();
        return true;
    }, {});
}

void SshConnection::cut()
{
    m_open = false;
    m_session->abort();
}

QString knownHostsFile() { return QDir(appdata::folder()).filePath(QStringLiteral("known_hosts")); }

QString serverSecretName(const core::SshProfile& p) { return QStringLiteral("ssh/") + p.name; }
