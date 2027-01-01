#include "PhoneServer.h"

#include "core/Format.h"
#include "core/SshKeys.h"

#include <QDateTime>
#include <QJsonObject>
#include <algorithm>

namespace {
constexpr int kPauses[] = {5000, 15000, 60000};   // before the second, the third and the last try to connect again
constexpr int kKeepPauses[] = {2000, 5000, 10000, 20000, 30000};   // while a transfer waits: the last one again and again
constexpr int kGoneMs = 2500;
const QString kNoNetwork = QStringLiteral("This phone has no network.");
}

PhoneServer::PhoneServer(PhoneStore& store, std::function<void(const Question&, Answer)> ask, QObject* parent)
    : QObject(parent), m_store(store), m_ask(std::move(ask))
{
    m_state = store.current().isEmpty() ? State::None : State::Off;
    m_status = lastStatus();
    m_check.setSingleShot(true);
    m_check.setInterval(5000);
    // The connection didn't answer in time: cut, so what waits on it ends, and it's opened again.
    connect(&m_check, &QTimer::timeout, this, [this] { m_conn.cut(); });
    m_retry.setSingleShot(true);
    connect(&m_retry, &QTimer::timeout, this, [this] { attempt(QString(), false, 0); });
    m_gone.setSingleShot(true);
    m_gone.setInterval(kGoneMs);
    connect(&m_gone, &QTimer::timeout, this, [this] {
        if (m_state != State::On && m_state != State::Connecting) return;
        ++m_round;
        m_check.stop();
        m_conn.cut();
        m_again = m_noAnswer = true;
        setState(State::Failed, kNoNetwork);
    });
    connect(&store, &PhoneStore::currentChanged, this, [this] {
        m_trust = {};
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
    if (s != State::Connecting && s != State::Failed) m_trust = {};   // (a password may be asked in between, or Read Only turned off)
    m_state = s;
    m_error = error;
    if (s == State::Failed) m_failed = true;
    emit changed();
}

void PhoneServer::setBusy(int d)
{
    const bool was = busy();
    m_busy += d;
    if (busy() != was) emit busyChanged();
}

QString PhoneServer::readOnly() const
{
    const core::SshProfile p = profile();
    return p.readOnly ? core::SshSession::readOnlyText(p.name) : QString();
}

bool PhoneServer::mayChange()
{
    const QString why = readOnly();
    if (!why.isEmpty()) emit said(why);
    return why.isEmpty();
}

core::SshProfile PhoneServer::signInProfile() const
{
    core::SshProfile p = profile();
    core::sshkeys::KeyPair key;
    p.auth = QStringLiteral("key");
    if (m_store.phoneKey(&key, nullptr)) p.keyData = key.privatePem;
    return p;
}

QString PhoneServer::error() const
{
    if (m_state == State::Failed && m_retry.isActive()) return m_error + QStringLiteral(" It's tried again automatically.");
    return m_error;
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
    takeStatus(lastStatus(), true);
    attempt(password, false, 0);
}

QVariantMap PhoneServer::newKey() const
{
    if (m_state != State::Failed || !m_keyIsNew || m_newKey.server != m_store.current()) return {};
    return {{QStringLiteral("address"), m_newKey.address}, {QStringLiteral("before"), m_newKey.before}, {QStringLiteral("now"), m_newKey.now},
            {QStringLiteral("tailscale"), m_newKey.tailscale}};
}

void PhoneServer::trustNewKey()
{
    if (newKey().isEmpty()) return;
    m_ask(Question{QStringLiteral("Trust the New Key?"),
                   QStringLiteral("From now on, %1 is trusted at %2 with the key\n%3\n\nIf somebody is in between, they can read everything this phone sends there, "
                                  "passwords too.").arg(m_newKey.server, m_newKey.address, m_newKey.now),
                   {}, {}, {QStringLiteral("Trust and Connect"), QStringLiteral("Cancel")}, true},
          [this, key = m_newKey, round = m_round](int button, const QString&) {
              if (button != 0 || round != m_round || key.server != m_store.current()) return;
              m_trust = key;
              attempt(QString(), false, 0);
          });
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
    m_retry.stop();
    if (m_state == State::Connecting) m_conn.cut();
    m_conn.close();
    m_again = m_noAnswer = false;
    setState(m_store.current().isEmpty() ? State::None : State::Off);
    takeStatus(lastStatus(), true);
    emit disconnected();
}

void PhoneServer::attempt(const QString& password, bool accept, int tries)
{
    ++m_round;
    m_check.stop();
    m_retry.stop();
    m_keyIsNew = false;
    if (m_conn.busy()) m_conn.cut();   // what the old connection still waits for ends now
    if (m_offline) {                   // nothing to try: it goes on when the phone has a network
        m_noAnswer = true;
        return setState(State::Failed, kNoNetwork);
    }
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
    if (m_trust.server == p.name) {
        p.newKeyAt = m_trust.address;
        p.newKey = m_trust.now;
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
        m_noAnswer = false;
        m_tried = 0;
        if (!m_trust.server.isEmpty() && o.route.host == m_trust.address) emit said(QStringLiteral("The new key of %1 is trusted from now on.").arg(m_trust.server));
        m_newKey = {};
        setState(State::On);
        if (!password.isEmpty() && readOnly().isEmpty()) addKey();
        if (std::exchange(m_failed, false) && again) emit said(QStringLiteral("Connected again."));   // (not when nobody saw it break)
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
    if (o.hostKey == HostKey::Changed) {        // nothing was sent to it, and it isn't tried again by itself
        const NewKey now{m_store.current(), o.route.host, o.keyBefore, o.fingerprint, o.route.tailscale};
        const bool shown = now.same(m_newKey);
        m_newKey = now;
        m_trust = {};
        m_keyIsNew = true;
        m_again = m_noAnswer = false;
        setState(State::Failed, QStringLiteral("%1 shows another key than before. Not connected.").arg(now.server));
        if (!shown) emit keyChanged();
        return;
    }
    if (o.refused && !readOnly().isEmpty()) {   // the password would only be for adding the key
        m_again = false;
        return setState(State::Failed, QStringLiteral("%1 doesn't know this phone's key, and Read Only allows no new one on the server. Turn Read Only off in the "
                                                      "server's settings first.").arg(m_store.current()));
    }
    if (o.refused && tries < 4) {
        askPassword(password.isEmpty() ? QString() : QStringLiteral("The server refused that password."), tries + 1);
        return;
    }
    m_noAnswer = !o.refused && o.hostKey == HostKey::Known;
    if (m_noAnswer && m_keep) m_again = true;
    if (m_again && m_noAnswer && (m_keep || m_tried < int(std::size(kPauses)))) {
        m_retry.start(m_keep ? kKeepPauses[qMin(m_tried, int(std::size(kKeepPauses)) - 1)] : kPauses[m_tried]);
        ++m_tried;
    } else {
        m_again = false;
    }
    setState(State::Failed, o.error);
}

void PhoneServer::askPassword(const QString& trouble, int tries)
{
    const core::SshProfile p = profile();
    m_ask(Question{QStringLiteral("Password for %1").arg(p.name),
                   QStringLiteral("This phone's key isn't on the server yet. Type the password of %1 on the server once: the app signs in with it, adds the key, and "
                                  "forgets it.").arg(p.user),
                   QStringLiteral("password"), {}, {QStringLiteral("Connect"), QStringLiteral("Cancel")}, false, {}, trouble},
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
    // At once by itself, and when that fails three times more; meanwhile the reason and a Connect button show.
    fromTheStart();
}

void PhoneServer::fromTheStart()
{
    m_again = true;
    m_tried = 0;
    attempt(QString(), false, 0);
}

void PhoneServer::keepTrying(bool on)
{
    if (on == m_keep) return;
    m_keep = on;
    if (!on || m_state != State::Failed || !m_noAnswer) return;
    // Given up already, or the next try is a minute away.
    m_again = true;
    m_tried = 0;
    if (!m_offline && (!m_retry.isActive() || m_retry.remainingTime() > kKeepPauses[0])) m_retry.start(kKeepPauses[0]);
    emit changed();
}

void PhoneServer::networkIs(bool there)
{
    if (there != m_offline) return;
    m_offline = !there;
    if (!there) {
        m_retry.stop();
        if (m_state == State::Failed && m_noAnswer) m_error = kNoNetwork;   // the reason now
        m_gone.start();
        emit changed();
        return;
    }
    m_gone.stop();
    if (m_state == State::Failed && m_noAnswer) return fromTheStart();
    emit changed();
    look();
}

void PhoneServer::networkChanged()
{
    if (m_offline) return;
    if (m_state == State::Failed && m_noAnswer) fromTheStart();
    else look();
}

void PhoneServer::look()
{
    if (!isOn() || m_check.isActive()) return;
    m_check.start();
    run<bool>([](core::SshSession& s) {
        QByteArray out;
        QString e;
        return s.look(QStringLiteral("true"), &out, nullptr, nullptr, &e);
    }, [this, round = m_round](bool ok) {
        if (round != m_round) return;   // found broken: it's being opened again
        m_check.stop();
        if (ok) refreshStatus();
    });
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
    if (m_state == State::Failed) {
        if (m_noAnswer) fromTheStart();
        else if (away >= 5000) connectNow();
    } else if (away >= 5000 && !m_conn.busy()) {
        // The phone may have changed networks meanwhile, or the server dropped the connection: a quick look.
        look();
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

QVariantMap PhoneServer::lastStatus() const
{
    const QJsonObject last = m_store.object(QStringLiteral("last_status"));
    if (m_store.current().isEmpty() || last.value(QLatin1String("server")).toString() != m_store.current()) return {};
    return last.value(QLatin1String("status")).toObject().toVariantMap();
}

void PhoneServer::takeStatus(const QVariantMap& status, bool old)
{
    const auto places = [this] {
        QStringList l;
        for (const QVariant& d : drives()) l << d.toMap().value(QStringLiteral("path")).toString() << d.toMap().value(QStringLiteral("name")).toString();
        return l;
    };
    const QStringList before = places();
    m_status = status;
    m_statusOld = old;
    if (!old) m_store.set(QStringLiteral("last_status"), QJsonObject{{QStringLiteral("server"), m_store.current()}, {QStringLiteral("status"), QJsonObject::fromVariantMap(status)}});
    emit statusChanged();
    if (places() != before) emit drivesChanged();
}

void PhoneServer::refreshStatus()
{
    if (!isOn()) return;
    struct Answer {
        core::care::Status status;
        QList<core::facts::Drive> drives;
    };
    const QString media = profile().mediaFolder;
    run<Answer>([media](core::SshSession& s) {
        QByteArray out;
        QString e;
        s.look(core::facts::drivesCommand() + QStringLiteral("; echo '@@status'; ") + core::care::statusCommand(media), &out, nullptr, nullptr, &e);
        const QString all = QString::fromUtf8(out);
        return Answer{core::care::parseStatus(all), core::facts::parseDrives(all)};
    }, [this, media](Answer a) {
        if (!isOn()) return;
        const core::care::Status& st = a.status;
        QVariantMap m;
        QVariantList drives;
        const auto add = [&drives](const QString& name, const QString& path, const QString& space, int used, bool full) {
            drives << QVariantMap{{QStringLiteral("name"), name}, {QStringLiteral("path"), path}, {QStringLiteral("space"), space},
                                  {QStringLiteral("used"), used}, {QStringLiteral("full"), full}};
        };
        for (const core::facts::Drive& d : std::as_const(a.drives)) {
            // Two of one name: their whole paths tell them apart.
            const auto same = std::count_if(a.drives.cbegin(), a.drives.cend(), [&d](const core::facts::Drive& o) { return o.title() == d.title(); });
            add(same > 1 ? d.mount : d.title(), d.mount, QStringLiteral("%1 free of %2").arg(core::fmt::size(d.free), core::fmt::size(d.total)), qRound(d.used() * 100),
                d.nearlyFull());
        }
        // A server that lists none (inside a container, say): the one with the media folder.
        if (drives.isEmpty() && st.usedPercent >= 0)
            add(media.isEmpty() ? QStringLiteral("System Drive") : QStringLiteral("Media Drive"), media.isEmpty() ? QStringLiteral("/") : media,
                QStringLiteral("%1 free of %2").arg(inWords(st.diskFree), inWords(st.diskSize)), st.usedPercent, st.usedPercent > 93);
        if (!drives.isEmpty()) m[QStringLiteral("drives")] = drives;
        if (!st.up.isEmpty()) m[QStringLiteral("up")] = QString(st.up).replace(QLatin1String("up "), QString());
        if (!st.jellyfin.isEmpty()) {
            m[QStringLiteral("jellyfin")] = st.jellyfinRuns ? QStringLiteral("Running") : QStringLiteral("Stopped");
            m[QStringLiteral("jellyfinRuns")] = st.jellyfinRuns;
        }
        takeStatus(m, false);
    });
}
