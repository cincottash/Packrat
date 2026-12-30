#include "PhoneNetwork.h"

#include "AndroidSystem.h"
#include "core/Format.h"
#include "core/ServerCare.h"
#include "core/Services.h"

#include <QElapsedTimer>
#include <QHostInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QPointer>
#include <QTcpSocket>
#include <QUrlQuery>

PhoneNetwork::PhoneNetwork(PhoneStore& store, PhoneServer& server, QObject* parent) : QObject(parent), m_store(store), m_server(server)
{
    m_about = store.current();
    m_watch.setInterval(700);
    connect(&m_watch, &QTimer::timeout, this, &PhoneNetwork::lookHere);
    connect(&server, &PhoneServer::changed, this, &PhoneNetwork::routesChanged);
    connect(&server, &PhoneServer::connected, this, &PhoneNetwork::lookAtServer);
    const auto again = [this] {
        ++m_round;
        m_routes.clear();
        if (m_about != m_store.current()) {   // another server, not a change to this one
            m_about = m_store.current();
            m_serverText.clear();
            m_serverCommand.clear();
            m_serverName.clear();
            m_serverIp.clear();
        }
        emit routesChanged();
        emit tailscaleChanged();
    };
    connect(&store, &PhoneStore::currentChanged, this, again);
    connect(&store, &PhoneStore::serversChanged, this, again);   // its addresses
}

// ---------------------------------------------------------------------------------------------------------------
// The ways to the server

void PhoneNetwork::setWay(const QString& w)
{
    core::SshProfile p = m_server.profile();
    if (p.name.isEmpty() || p.through == w) return;
    if (w == QLatin1String("tailscale") && p.tailscaleHost.isEmpty()) {
        emit said(QStringLiteral("This server has no Tailscale address yet: add it under Servers, Edit."));
        emit routesChanged();
        return;
    }
    if (w == QLatin1String("address") && p.host.isEmpty()) {
        emit said(QStringLiteral("This server has no address at home yet: add it under Servers, Edit."));
        emit routesChanged();
        return;
    }
    p.through = w;
    m_store.putServer(p, p.name);
    emit routesChanged();
    m_server.reconnect();
    measure();
}

QVariantList PhoneNetwork::routes() const
{
    QVariantList l;
    const core::SshProfile p = m_server.profile();
    auto add = [&](const QString& host, bool tailscale) {
        if (host.isEmpty()) return;
        const bool inUse = m_server.isOn() && m_server.throughTailscale() == tailscale;
        int ms = -3;     // -3: not asked yet, -2: asked, -1: no answer
        for (const Route& r : m_routes)
            if (r.host == host && r.tailscale == tailscale) ms = r.ms;
        const QString time = ms >= 0 ? QStringLiteral("%1 ms").arg(ms) : QString();
        const QString state = inUse ? (time.isEmpty() ? QStringLiteral("In use") : QStringLiteral("In use, ") + time)
                              : ms == -1 ? QStringLiteral("No answer")
                              : ms == -2 ? QStringLiteral("Checking…")
                              : ms >= 0 ? QStringLiteral("Answers, ") + time : QStringLiteral("Not checked");
        l << QVariantMap{{QStringLiteral("title"), tailscale ? QStringLiteral("Tailscale") : QStringLiteral("Home")}, {QStringLiteral("host"), host},
                         {QStringLiteral("state"), state}, {QStringLiteral("failed"), !inUse && ms == -1}, {QStringLiteral("tailscale"), tailscale}, {QStringLiteral("inUse"), inUse}};
    };
    add(p.host, false);
    add(p.tailscaleHost, true);
    return l;
}

void PhoneNetwork::measure()
{
    const core::SshProfile p = m_server.profile();
    const int round = ++m_round;
    m_routes.clear();
    if (!p.host.isEmpty()) m_routes << Route{p.host, false};
    if (!p.tailscaleHost.isEmpty()) m_routes << Route{p.tailscaleHost, true};
    emit routesChanged();
    for (int i = 0; i < m_routes.size(); ++i) {
        // Only the time a connection takes: nothing is sent.
        auto* s = new QTcpSocket(this);
        auto clock = std::make_shared<QElapsedTimer>();
        clock->start();
        auto over = [this, s, i, round](int ms) {
            if (s->property("over").toBool()) return;
            s->setProperty("over", true);
            s->abort();
            s->deleteLater();
            if (round != m_round || i >= m_routes.size()) return;
            m_routes[i].ms = ms;
            emit routesChanged();
        };
        connect(s, &QTcpSocket::connected, this, [over, clock] { over(int(clock->elapsed())); });
        connect(s, &QTcpSocket::errorOccurred, this, [over] { over(-1); });
        QTimer::singleShot(6000, s, [over] { over(-1); });
        s->connectToHost(m_routes.at(i).host, quint16(p.port));
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Tailscale

QString PhoneNetwork::phoneTailscaleAddress(bool* otherVpn)
{
    // Tailscale gives each device an address in 100.64.0.0/10 on its tunnel. Mobile networks use the same range for
    // their customers, so only a tunnel's address counts.
#ifndef Q_OS_ANDROID
    if (qEnvironmentVariableIsSet("YTA_PHONE_ADDRESS")) {                                // the preview on a PC, which may have Tailscale itself
        if (otherVpn) *otherVpn = false;
        const QString set = qEnvironmentVariable("YTA_PHONE_ADDRESS");
        return set == QLatin1String("none") ? QString() : set;
    }
#endif
    const auto range = QHostAddress::parseSubnet(QStringLiteral("100.64.0.0/10"));
    QString found;
    bool other = false;
    for (const QNetworkInterface& n : QNetworkInterface::allInterfaces()) {
        const bool tunnel = n.name().startsWith(QLatin1String("tun")) || n.humanReadableName().startsWith(QLatin1String("Tailscale"));
        if (!tunnel || !n.flags().testFlag(QNetworkInterface::IsUp)) continue;
        bool here = false;
        for (const QNetworkAddressEntry& a : n.addressEntries())
            if (a.ip().protocol() == QAbstractSocket::IPv4Protocol && a.ip().isInSubnet(range)) {
                found = a.ip().toString();
                here = true;
            }
        if (!here && !n.addressEntries().isEmpty()) other = true;
    }
    if (otherVpn) *otherVpn = other;
    return found;
}

QString PhoneNetwork::tailscaleText() const
{
    if (!m_installed) return QStringLiteral("The Tailscale app isn't on this phone yet. It makes the server reachable from anywhere, without opening it to the internet.");
    if (m_wanted == 1) return QStringLiteral("Turning on…");
    if (m_wanted == 0) return QStringLiteral("Turning off…");
    if (tailscaleOn()) return QStringLiteral("On. This phone is %1").arg(m_address);
    if (m_otherVpn) return QStringLiteral("Off. Another VPN is on: Android runs one at a time, so turning Tailscale on ends that one.");
    return QStringLiteral("Off");
}

void PhoneNetwork::lookHere()
{
    const bool installed = android_system::tailscaleInstalled();
    bool other = false;
    const QString address = phoneTailscaleAddress(&other);
    const bool changed = installed != m_installed || address != m_address || other != m_otherVpn;
    m_installed = installed;
    m_address = address;
    m_otherVpn = other;
    bool settled = false;
    if (m_wanted >= 0) {
        if (tailscaleOn() == (m_wanted == 1)) {
            settled = true;
        } else if (++m_waits > 20) {   // 14 seconds: its app has something to ask (signing in, being allowed as a VPN)
            settled = true;
            if (m_wanted == 1) emit said(QStringLiteral("Tailscale didn't turn on. Open its app once: it may want you to sign in, or to allow its VPN."));
        }
        if (settled) {
            m_wanted = -1;
            m_watch.stop();
            measure();
            // Now there's a way that wasn't there before, or the one in use has gone.
            if (tailscaleOn() && m_server.state() == PhoneServer::State::Failed) m_server.connectNow();
            else if (!tailscaleOn() && m_server.throughTailscale()) m_server.reconnect();
        }
    }
    if (changed || settled) emit tailscaleChanged();
}

void PhoneNetwork::look()
{
    lookHere();
    lookAtServer();
}

void PhoneNetwork::turnTailscale(bool on)
{
    if (!m_installed) return openTailscale();
    m_wanted = on ? 1 : 0;
    m_waits = 0;
    android_system::tailscaleTurn(on);
    m_watch.start();
    emit tailscaleChanged();
}

void PhoneNetwork::openTailscale() { android_system::openTailscale(); }

void PhoneNetwork::lookAtServer()
{
    if (!m_server.isOn()) return;
    m_server.run<QByteArray>([](core::SshSession& s) {
        QByteArray out;
        QString e;
        s.exec(core::care::tailscaleCommand(), &out, nullptr, nullptr, &e);
        return out;
    }, [this](QByteArray out) {
        m_serverName.clear();
        m_serverIp.clear();
        const QByteArray t = out.trimmed();
        if (t.isEmpty()) return;
        m_serverCommand.clear();
        core::TailscaleStatus seen;
        if (t == "NONE") {
            m_serverText = QStringLiteral("Tailscale isn't on the server yet. This installs it there and signs it in:");
            m_serverCommand = QStringLiteral("curl -fsSL https://tailscale.com/install.sh | sh && sudo tailscale up");
        } else {
            const core::TailscaleStatus s = seen = core::parseTailscaleStatus(t.mid(qMax(qsizetype(0), t.indexOf('{'))));
            if (s.ok && s.state == QLatin1String("Running")) {
                m_serverName = s.self.dnsName;
                m_serverIp = s.self.ip;
                m_serverText = QStringLiteral("On the server it's on: %1").arg(m_serverName.isEmpty() ? m_serverIp : m_serverName);
            } else if (s.ok) {
                m_serverText = s.state == QLatin1String("NeedsLogin") ? QStringLiteral("On the server it isn't signed in yet. This signs it in:")
                                                                       : QStringLiteral("On the server it's off. This turns it on:");
                m_serverCommand = QStringLiteral("sudo tailscale up");
            } else {
                m_serverText = QStringLiteral("The server didn't say: %1").arg(QString::fromUtf8(t.left(200)));
            }
        }
        emit tailscaleChanged();
        if (seen.ok) emit serverStatus(seen);
    });
}

QString PhoneNetwork::offer() const
{
    const QString mine = m_server.profile().tailscaleHost;
    const QString theirs = m_serverIp.isEmpty() ? m_serverName : m_serverIp;
    if (theirs.isEmpty() || mine == m_serverIp || mine == m_serverName) return {};
    return theirs;
}

void PhoneNetwork::useOffer()
{
    const QString o = offer();
    core::SshProfile p = m_server.profile();
    if (o.isEmpty() || p.name.isEmpty()) return;
    p.tailscaleHost = o;
    m_store.putServer(p, p.name);
    emit tailscaleChanged();
    emit said(QStringLiteral("Kept: away from home, the app goes through Tailscale (%1).").arg(o));
    measure();
}

// ---------------------------------------------------------------------------------------------------------------
// DuckDNS

void PhoneNetwork::setDuck(const QString& text, int state, bool busy)
{
    m_duckText = text;
    m_duckState = state;
    m_duckBusy = busy;
    emit duckChanged();
}

void PhoneNetwork::setDuckDomain(const QString& d)
{
    QString s = d.trimmed().toLower();
    if (s.endsWith(QLatin1String(".duckdns.org"))) s.chop(12);
    m_store.set(QStringLiteral("duck_domain"), s);
    emit duckChanged();
}

// The internet address of the network the server is in: asked from the server, since the phone may be anywhere.
void PhoneNetwork::duckPublicAddress(std::function<void(const QString&)> then)
{
    if (!m_server.isOn()) return then(QString());
    m_server.run<QByteArray>([](core::SshSession& s) {
        QByteArray out;
        QString e;
        s.exec(core::care::publicAddressCommand(), &out, nullptr, nullptr, &e);
        return out;
    }, [then](QByteArray out) {
        const QHostAddress a(QString::fromLatin1(out.trimmed()));
        then(a.isNull() ? QString() : a.toString());
    });
}

void PhoneNetwork::duckCheck()
{
    const QString domain = duckDomain().section(QLatin1Char(','), 0, 0).trimmed();
    if (domain.isEmpty()) return setDuck(QStringLiteral("Not set up"), 0, false);
    const QString host = domain.contains(QLatin1Char('.')) ? domain : domain + QStringLiteral(".duckdns.org");
    setDuck(QStringLiteral("Checking…"), 0, true);
    QPointer<PhoneNetwork> self(this);
    duckPublicAddress([self, host](const QString& home) {
        if (!self) return;
        QHostInfo::lookupHost(host, self, [self, host, home](const QHostInfo& info) {
            if (!self) return;
            QString points;
            for (const QHostAddress& a : info.addresses())
                if (points.isEmpty() && a.protocol() == QAbstractSocket::IPv4Protocol) points = a.toString();
            if (points.isEmpty()) self->setDuck(QStringLiteral("%1 doesn't point anywhere.").arg(host), -1, false);
            else if (home.isEmpty()) self->setDuck(QStringLiteral("%1 points at %2. The server couldn't say what its network's address is.").arg(host, points), 0, false);
            else if (points == home) self->setDuck(QStringLiteral("Points at home (%1)").arg(points), 1, false);
            else self->setDuck(QStringLiteral("%1 points at %2, but home is at %3 now.").arg(host, points, home), -1, false);
        });
    });
}

void PhoneNetwork::duckUpdate(const QString& newToken)
{
    if (!newToken.trimmed().isEmpty() && !m_store.setSecret(QStringLiteral("duckdns-token"), newToken.trimmed()))
        emit said(QStringLiteral("Android couldn't lock the token away, so it isn't kept."));
    const QString token = newToken.trimmed().isEmpty() ? m_store.secret(QStringLiteral("duckdns-token")) : newToken.trimmed();
    if (duckDomain().isEmpty() || token.isEmpty()) return setDuck(QStringLiteral("Type the domain and the token first."), 0, false);
    setDuck(QStringLiteral("Updating…"), 0, true);
    QPointer<PhoneNetwork> self(this);
    duckPublicAddress([self, token](const QString& home) {
        if (!self) return;
        // Only with the server's word for it: without an address DuckDNS would take the phone's own.
        if (home.isEmpty()) return self->setDuck(QStringLiteral("Not updated: the server couldn't say what its network's address is."), -1, false);
        QUrl url(QStringLiteral("https://www.duckdns.org/update"));
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("domains"), self->duckDomain());
        q.addQueryItem(QStringLiteral("token"), token);
        q.addQueryItem(QStringLiteral("ip"), home);
        url.setQuery(q);
        QNetworkRequest req(url);
        req.setTransferTimeout(15000);
        QNetworkReply* r = self->m_net.get(req);
        connect(r, &QNetworkReply::finished, self, [self, r, home] {
            r->deleteLater();
            if (!self) return;
            const QByteArray body = r->readAll().trimmed();
            // (The error text isn't shown as it comes: it has the address asked for in it, token and all.)
            if (r->error() != QNetworkReply::NoError) self->setDuck(QStringLiteral("DuckDNS didn't answer."), -1, false);
            else if (body.startsWith("OK")) self->setDuck(QStringLiteral("Updated: points at home (%1)").arg(home), 1, false);
            else self->setDuck(QStringLiteral("DuckDNS said no: check the domain and the token."), -1, false);
        });
    });
}

// ---------------------------------------------------------------------------------------------------------------
// Nginx Proxy Manager

void PhoneNetwork::setNpm(const QString& text, bool busy)
{
    m_npmText = text;
    m_npmBusy = busy;
    emit npmChanged();
}

void PhoneNetwork::npmLoad(const QString& url, const QString& email, const QString& newPassword)
{
    QString base = url.trimmed();
    if (!base.isEmpty() && !base.contains(QLatin1String("://"))) base.prepend(QStringLiteral("http://"));
    while (base.endsWith(QLatin1Char('/'))) base.chop(1);
    m_store.set(QStringLiteral("npm_url"), base);
    m_store.set(QStringLiteral("npm_email"), email.trimmed());
    if (!newPassword.isEmpty() && !m_store.setSecret(QStringLiteral("npm-password"), newPassword))
        emit said(QStringLiteral("Android couldn't lock the password away, so it isn't kept."));
    const QString password = newPassword.isEmpty() ? m_store.secret(QStringLiteral("npm-password")) : newPassword;
    if (base.isEmpty() || email.trimmed().isEmpty() || password.isEmpty()) return setNpm(QStringLiteral("Type the address, the email and the password."), false);
    // Away from home, the same machine answers at its Tailscale address.
    QUrl at(base);
    const core::SshProfile p = m_server.profile();
    if (m_server.throughTailscale() && at.host() == p.host) at.setHost(m_server.address());
    base = at.toString(QUrl::RemovePath | QUrl::StripTrailingSlash);
    setNpm(QStringLiteral("Asking…"), true);
    QNetworkRequest req(QUrl(base + QStringLiteral("/api/tokens")));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setTransferTimeout(15000);
    const QByteArray body = QJsonDocument(QJsonObject{{QStringLiteral("identity"), email.trimmed()}, {QStringLiteral("secret"), password}}).toJson();
    QNetworkReply* r = m_net.post(req, body);
    connect(r, &QNetworkReply::finished, this, [this, r, base] {
        r->deleteLater();
        const QString token = QJsonDocument::fromJson(r->readAll()).object().value(QLatin1String("token")).toString();
        if (token.isEmpty()) {
            const int status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            return setNpm(status == 400 || status == 401 || status == 403 ? QStringLiteral("It refused the email or the password.")
                          : status > 0 ? QStringLiteral("Something else answers at that address.")
                                       : QStringLiteral("No answer at %1").arg(QUrl(base).authority()), false);
        }
        QNetworkRequest q(QUrl(base + QStringLiteral("/api/nginx/proxy-hosts?expand=certificate")));
        q.setRawHeader("Authorization", "Bearer " + token.toUtf8());
        q.setTransferTimeout(15000);
        QNetworkReply* hosts = m_net.get(q);
        connect(hosts, &QNetworkReply::finished, this, [this, hosts] {
            hosts->deleteLater();
            const QList<core::ProxyHost> list = core::parseNpmProxyHosts(hosts->readAll());
            m_npmHosts.clear();
            for (const core::ProxyHost& h : list) {
                QString cert = h.ssl ? QStringLiteral("HTTPS") : QStringLiteral("no certificate");
                bool bad = false;
                if (h.certificateExpires.isValid()) {
                    const qint64 days = QDateTime::currentDateTime().daysTo(h.certificateExpires);
                    bad = days < 14;
                    cert = days < 0 ? QStringLiteral("certificate expired")
                                    : QStringLiteral("certificate until %1").arg(core::fmt::when(h.certificateExpires));
                }
                m_npmHosts << QVariantMap{{QStringLiteral("name"), h.domains.join(QStringLiteral(", "))},
                                          {QStringLiteral("info"), QStringLiteral("To %1, %2%3").arg(h.forwardTo, cert, h.enabled ? QString() : QStringLiteral(", turned off"))},
                                          {QStringLiteral("bad"), bad || !h.enabled}};
            }
            setNpm(core::fmt::countOf(list.size(), QStringLiteral("proxy host"), QStringLiteral("proxy hosts")), false);
        });
    });
}
