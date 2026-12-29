#include "PhoneServer.h"

#include "core/SshKeys.h"

#include <QDateTime>

PhoneServer::PhoneServer(PhoneStore& store, std::function<void(const Question&, Answer)> ask, QObject* parent)
    : QObject(parent), m_store(store), m_ask(std::move(ask))
{
    m_state = store.current().isEmpty() ? State::None : State::Off;
    m_check.setSingleShot(true);
    m_check.setInterval(5000);
    // The connection didn't answer in time: cut, so what waits on it ends, and it's opened again.
    connect(&m_check, &QTimer::timeout, this, [this] { m_conn.cut(); });
    connect(&store, &PhoneStore::currentChanged, this, [this] {
        if (m_store.current().isEmpty()) disconnectNow();
        else if (m_state == State::None) setState(State::Off);
        else emit changed();
    });
    connect(&store, &PhoneStore::serversChanged, this, [this] { if (m_state != State::None) emit changed(); });   // its name, its addresses
}

QString PhoneServer::stateName() const
{
    switch (m_state) {
    case State::None: return QStringLiteral("none");
    case State::Off: return QStringLiteral("off");
    case State::Connecting: return QStringLiteral("connecting");
    case State::On: return QStringLiteral("on");
    case State::Failed: return QStringLiteral("failed");
    }
    return {};
}

QString PhoneServer::through() const
{
    if (!isOn()) return {};
    return m_conn.route().tailscale ? QStringLiteral("Through Tailscale") : QStringLiteral("Direct, %1").arg(m_conn.route().host);
}

void PhoneServer::setState(State s, const QString& error)
{
    m_state = s;
    m_error = error;
    emit changed();
}

void PhoneServer::setBusy(int d)
{
    const bool was = busy();
    m_busy += d;
    if (busy() != was) emit busyChanged();
}

core::SshProfile PhoneServer::signInProfile() const
{
    core::SshProfile p = profile();
    core::sshkeys::KeyPair key;
    p.auth = QStringLiteral("key");
    if (m_store.phoneKey(&key, nullptr)) p.keyData = key.privatePem;
    return p;
}

void PhoneServer::connectNow()
{
    if (m_state == State::Connecting) return;
    if (m_store.current().isEmpty()) return setState(State::None);
    attempt(QString(), false, 0);
}

void PhoneServer::connectWith(const QString& name, const QString& password)
{
    m_store.setCurrent(name);
    m_status.clear();
    emit statusChanged();
    attempt(password, false, 0);
}

void PhoneServer::use(const QString& name)
{
    if (name == m_store.current() && isOn()) return;
    connectWith(name, QString());
}

void PhoneServer::reconnect()
{
    // Failed too: another way is chosen because this one didn't answer.
    if (m_state == State::On || m_state == State::Connecting || m_state == State::Failed) attempt(QString(), false, 0);
}

void PhoneServer::disconnectNow()
{
    ++m_round;
    m_check.stop();
    if (m_state == State::Connecting) m_conn.cut();
    m_conn.close();
    m_status.clear();
    m_again = false;
    setState(m_store.current().isEmpty() ? State::None : State::Off);
    emit statusChanged();
    emit disconnected();
}

void PhoneServer::attempt(const QString& password, bool accept, int tries)
{
    ++m_round;
    m_check.stop();
    if (m_conn.busy()) m_conn.cut();   // what the old connection still waits for ends now
    core::SshProfile p = profile();
    if (password.isEmpty()) {
        core::sshkeys::KeyPair key;
        QString error;
        if (!m_store.phoneKey(&key, &error)) return setState(State::Failed, error);
        p.auth = QStringLiteral("key");
        p.keyData = key.privatePem;
    } else {
        p.auth = QStringLiteral("password");
    }
    setState(State::Connecting);
    const int round = m_round;
    m_conn.open(p, password, knownHostsFile(), accept, [this, round, password, accept, tries](SshConnection::Opened o) {
        if (round == m_round) opened(o, password, accept, tries);
    });
}

void PhoneServer::opened(const SshConnection::Opened& o, const QString& password, bool accept, int tries)
{
    using HostKey = core::SshSession::HostKey;
    if (o.ok) {
        m_home = o.home;
        const bool again = std::exchange(m_again, false);
        setState(State::On);
        if (!password.isEmpty()) addKey();
        if (again) emit said(QStringLiteral("Connected again."));
        refreshStatus();
        emit connected();
        return;
    }
    if (o.hostKey == HostKey::Unknown && !accept) {
        const core::SshProfile p = profile();
        m_ask(Question{QStringLiteral("Trust This Server?"),
                       QStringLiteral("The first connection to %1 (%2). Its key is\n%3\n\nTrust it from now on? If the key ever changes, the app "
                                      "says so and doesn't connect.").arg(p.name, o.route.host, o.fingerprint),
                       {}, {}, {QStringLiteral("Trust and Connect"), QStringLiteral("Cancel")}},
              [this, password, tries, round = m_round](int button, const QString&) {
                  if (round != m_round) return;
                  if (button == 0) attempt(password, true, tries);
                  else setState(State::Off);
              });
        return;
    }
    if (o.refused && tries < 4) {
        askPassword(password.isEmpty() ? QStringLiteral("This phone's key isn't on the server yet.") : QStringLiteral("The server refused that password."),
                    tries + 1);
        return;
    }
    m_again = false;
    setState(State::Failed, o.error);
}

void PhoneServer::askPassword(const QString& why, int tries)
{
    const core::SshProfile p = profile();
    m_ask(Question{QStringLiteral("Password for %1").arg(p.name),
                   QStringLiteral("%1 Type the password of %2 on the server once: the app signs in with it, adds this phone's key, and forgets it.")
                       .arg(why, p.user),
                   QStringLiteral("password"), {}, {QStringLiteral("Connect"), QStringLiteral("Cancel")}},
          [this, tries, round = m_round](int button, const QString& typed) {
              if (round != m_round) return;
              if (button == 0 && !typed.isEmpty()) attempt(typed, false, tries);
              else setState(State::Off);
          });
}

void PhoneServer::addKey()
{
    core::sshkeys::KeyPair key;
    QString error;
    if (!m_store.phoneKey(&key, &error)) {
        emit said(error);
        return;
    }
    const QString command = core::sshkeys::installCommand(key.publicLine);
    run<QString>([command](core::SshSession& s) {
        QByteArray out, err;
        int code = -1;
        QString e;
        if (!s.exec(command, &out, &err, &code, &e)) return e;
        return code == 0 ? QString() : QString::fromUtf8(err).trimmed() + QStringLiteral(" (%1)").arg(code);
    }, [this](QString failed) {
        emit said(failed.isEmpty() ? QStringLiteral("This phone's key was added: no password from now on.")
                                   : QStringLiteral("This phone's key couldn't be added, so the password is asked again next time: %1").arg(failed));
    });
}

void PhoneServer::lostIt()
{
    // Once by itself; when that fails too, the reason and a Connect button show.
    m_again = true;
    attempt(QString(), false, 0);
}

void PhoneServer::appActive(bool active)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!active) {
        if (!m_away) m_away = now;
        return;
    }
    const qint64 away = m_away ? now - m_away : 0;
    m_away = 0;
    if (away < 5000) return;
    if (isOn() && !m_conn.busy()) {
        // The phone may have changed networks meanwhile, or the server dropped the connection: a quick look.
        m_check.start();
        run<bool>([](core::SshSession& s) {
            QByteArray out;
            QString e;
            return s.exec(QStringLiteral("true"), &out, nullptr, nullptr, &e);
        }, [this](bool ok) {
            m_check.stop();
            if (ok) refreshStatus();
        });
    } else if (m_state == State::Failed) {
        connectNow();
    }
}

namespace {
// df's "3.1T" as "3.1 TB".
QString inWords(QString s)
{
    if (s.isEmpty() || !s.at(s.size() - 1).isLetter()) return s;
    return s.left(s.size() - 1) + QLatin1Char(' ') + s.right(1) + QLatin1Char('B');
}
}

void PhoneServer::refreshStatus()
{
    if (!isOn()) return;
    const QString media = profile().mediaFolder;
    run<core::care::Status>([media](core::SshSession& s) {
        QByteArray out;
        QString e;
        s.exec(core::care::statusCommand(media), &out, nullptr, nullptr, &e);
        return core::care::parseStatus(QString::fromUtf8(out));
    }, [this, media](core::care::Status st) {
        if (!isOn()) return;
        QVariantMap m;
        if (st.usedPercent >= 0) {
            m[QStringLiteral("drive")] = media.isEmpty() ? QStringLiteral("Main Drive") : QStringLiteral("Media Drive");
            m[QStringLiteral("space")] = QStringLiteral("%1 free of %2").arg(inWords(st.diskFree), inWords(st.diskSize));
            m[QStringLiteral("used")] = st.usedPercent;
        }
        if (!st.up.isEmpty()) m[QStringLiteral("up")] = QString(st.up).replace(QLatin1String("up "), QString());
        if (!st.jellyfin.isEmpty()) {
            m[QStringLiteral("jellyfin")] = st.jellyfinRuns ? QStringLiteral("Running") : QStringLiteral("Stopped");
            m[QStringLiteral("jellyfinRuns")] = st.jellyfinRuns;
        }
        m_status = m;
        emit statusChanged();
    });
}
