#include "Tailnet.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <QUrlQuery>

namespace {

QString g_address = QStringLiteral("https://api.tailscale.com");
const QString kUnknownKey = QStringLiteral("Tailscale doesn't know this key. Copy it again, or make a new one.");

QByteArray json(const QJsonObject& o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }
QString part(const QString& s) { return QString::fromLatin1(QUrl::toPercentEncoding(s)); }   // of a path

}  // namespace

Tailnet::Tailnet(QObject* parent) : QObject(parent), m_net(new QNetworkAccessManager(this)) {}

void Tailnet::setAddressForTests(const QString& url) { g_address = url.isEmpty() ? QStringLiteral("https://api.tailscale.com") : url; }

void Tailnet::showSample(const QString& key, const QHash<int, QByteArray>& answers)
{
    m_sample = true;
    m_key = m_token = key;
    clear();
    emit keyChanged();
    for (auto it = answers.begin(); it != answers.end(); ++it) {
        Answer a;
        a.status = 200;
        a.body = it.value();
        take(Part(it.key()), a);
    }
}

QString Tailnet::page(const char* name) { return QStringLiteral("https://console.tailscale.com/admin/") + QLatin1String(name); }

// ---------------------------------------------------------------------------------------------------------------
// The key

QString Tailnet::keyProblem(const QString& text)
{
    const QString k = text.trimmed();
    if (k.isEmpty()) return QStringLiteral("Paste the key first.");
    if (k.startsWith(QLatin1String("tskey-auth-")))
        return QStringLiteral("That's an auth key: it only signs a machine in. Follow the steps above for the right one.");
    if (!k.startsWith(QLatin1String("tskey-")))
        return QStringLiteral("That isn't a key. For a trust credential, paste its secret, not its ID.");
    for (const QChar c : k)
        if (c.isSpace()) return QStringLiteral("There's a space in it: copy the key again, whole.");
    if (!k.startsWith(QLatin1String("tskey-api-")) && !k.startsWith(QLatin1String("tskey-client-")))
        return QStringLiteral("That's another kind of key. Follow the steps above for the right one.");
    return {};
}

void Tailnet::clear()
{
    ++m_round;
    m_loading.clear();
    m_has.clear();
    for (QString& p : m_problem) p.clear();
    m_readAt = {};
    m_fromApi.clear();
    m_users.clear();
    m_invites.clear();
    m_dns = {};
    m_services.clear();
    m_keys.clear();
    m_webhooks.clear();
    m_log.clear();
    m_options = {};
    m_rules.clear();
    m_rulesTag.clear();
    m_machines = core::ts::merged({}, m_here);
}

void Tailnet::setKey(const QString& key)
{
    const QString k = key.trimmed();
    if (k == m_key) return;
    m_key = k;
    m_token = isPersonal() ? k : QString();
    m_tokenEnds = {};
    m_keyEnds = {};
    m_scopes.clear();
    const auto waiting = std::exchange(m_waiting, {});
    clear();
    emit keyChanged();
    for (int p = 0; p < PartCount; ++p) emit changed(p);
    if (isPersonal()) readKeyEnd();
    // What was under way with the old key gets an answer too.
    for (const auto& w : waiting) w(QString());
    for (QList<Done>& l : m_after) {
        const QList<Done> after = std::exchange(l, {});
        for (const Done& done : after) done(true, QString());
    }
}

void Tailnet::tryKey(const QString& key, Done done)
{
    if (const QString why = keyProblem(key); !why.isEmpty()) return done(false, why);
    // Asked by one of its own: the key in use stays in use until this one is known to work.
    auto* probe = new Tailnet(this);
    probe->setKey(key);
    probe->call("GET", QStringLiteral("/tailnet/-/devices"), {}, [this, probe, key, done](const Answer& a) {
        const QString scopes = probe->m_scopes.join(QLatin1Char(' '));
        probe->deleteLater();
        if (a.ok()) {
            setKey(key);
            done(true, QString());
        } else if (a.status == 401) {
            done(false, kUnknownKey);
        } else if (a.status == 403) {
            done(false, scopes.isEmpty() ? QStringLiteral("Tailscale knows the key, but it may not see the machines.")
                                         : QStringLiteral("Tailscale knows the key, but it may not see the machines. When you make it, tick Read beside All."));
        } else {
            done(false, a.error);
        }
    });
}

bool Tailnet::mayChange() const
{
    if (isPersonal()) return true;
    for (const QString& s : m_scopes)
        if (!s.endsWith(QLatin1String(":read"))) return true;
    return false;
}

bool Tailnet::may(const char* scope) const
{
    if (!hasKey()) return false;
    if (isPersonal()) return true;                          // its owner's rights: Tailscale says no if they aren't enough
    const QString want = QLatin1String(scope);
    for (const QString& s : m_scopes)
        if (s == want || s == QLatin1String("all") || want.startsWith(s + QLatin1Char(':'))) return true;
    return false;
}

QString Tailnet::whyNot(const char* scope) const
{
    if (!hasKey()) return QStringLiteral("Connect to Tailscale with a key first.");
    if (may(scope)) return {};
    if (!mayChange()) return QStringLiteral("Your key may only look. Change it for an access token to change things here.");
    return QStringLiteral("Your key may not change this.");
}

void Tailnet::readKeyEnd()
{
    // tskey-api-<its id>-<the secret part>
    const QString id = m_key.section(QLatin1Char('-'), 2, 2);
    if (id.isEmpty()) return;
    call("GET", QStringLiteral("/tailnet/-/keys/") + part(id), {}, [this](const Answer& a) {
        if (!a.ok()) return;
        m_keyEnds = core::ts::parseKey(QJsonDocument::fromJson(a.body).object()).expires;
        emit keyChanged();
    });
}

// A trust credential isn't used itself: it makes a token for an hour.
void Tailnet::withToken(std::function<void(const QString&)> then)
{
    if (!hasKey()) return then(QStringLiteral("Connect to Tailscale with a key first."));
    if (!m_token.isEmpty() && (!m_tokenEnds.isValid() || m_tokenEnds > QDateTime::currentDateTimeUtc())) return then(QString());
    m_waiting << then;
    if (m_waiting.size() > 1) return;
    QNetworkRequest req(QUrl(g_address + QStringLiteral("/api/v2/oauth/token")));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
    req.setTransferTimeout(20000);
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("client_id"), m_key.section(QLatin1Char('-'), 2, 2));
    q.addQueryItem(QStringLiteral("client_secret"), m_key);   // (letters, digits and "-" only)
    QNetworkReply* r = m_net->post(req, q.query(QUrl::FullyEncoded).toUtf8());
    connect(r, &QNetworkReply::finished, this, [this, r, round = m_round] {
        r->deleteLater();
        if (round != m_round) return;
        const int status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = r->readAll();
        const QJsonObject o = QJsonDocument::fromJson(body).object();
        QString error;
        m_token = o.value(QLatin1String("access_token")).toString();
        if (m_token.isEmpty()) {
            error = status == 400 || status == 401 || status == 403 ? kUnknownKey : words(status, body, r->errorString());
        } else {
            m_tokenEnds = QDateTime::currentDateTimeUtc().addSecs(qMax(60, o.value(QLatin1String("expires_in")).toInt(3600) - 60));
            const QStringList scopes = o.value(QLatin1String("scope")).toString().split(QLatin1Char(' '), Qt::SkipEmptyParts);
            if (scopes != m_scopes) {
                m_scopes = scopes;
                emit keyChanged();
            }
        }
        const auto waiting = std::exchange(m_waiting, {});
        for (const auto& w : waiting) w(error);
    });
}

// ---------------------------------------------------------------------------------------------------------------
// Asking

QString Tailnet::words(int status, const QByteArray& body, const QString& network)
{
    QString said = core::ts::message(body);
    if (!said.isEmpty()) said[0] = said.at(0).toUpper();     // as a sentence: "name already in use" stood there bare
    if (!said.isEmpty() && !said.contains(QLatin1Char('\n')) && said.at(said.size() - 1).isLetterOrNumber()) said += QLatin1Char('.');
    const QString more = said.isEmpty() ? QString() : QStringLiteral(" It said: %1").arg(said.left(600));
    if (status == 0) return QStringLiteral("Tailscale's website didn't answer (%1).").arg(network);
    if (status == 401) return QStringLiteral("Tailscale doesn't take the key any more: it ran out, or was removed there. Make a new one.");
    if (status == 403) return QStringLiteral("Your key isn't allowed to do that.") + more;
    if (status == 402) return QStringLiteral("Your Tailscale plan doesn't include that.") + more;
    if (status == 412) return QStringLiteral("It was changed somewhere else in the meantime.");
    if (status == 429) return QStringLiteral("Tailscale wants a short break: too many requests. Try again in a minute.");
    if (!said.isEmpty()) return said.left(1500);
    return QStringLiteral("Tailscale answered with an error (HTTP %1).").arg(status);
}

namespace {
Tailnet::Answer otherKey()
{
    Tailnet::Answer a;
    a.error = QStringLiteral("The key was changed in the meantime. Look whether this was still done.");
    return a;
}
}

void Tailnet::call(const QByteArray& verb, const QString& path, const QByteArray& body, Then then, const Headers& headers)
{
    if (m_sample) return;
    const int round = m_round;
    withToken([this, verb, path, body, then, headers, round](const QString& error) {
        if (round != m_round) {
            if (verb != "GET") then(otherKey());
            return;
        }
        if (!error.isEmpty()) {
            Answer a;
            a.error = error;
            return then(a);
        }
        send(verb, path, body, then, headers, false);
    });
}

void Tailnet::send(const QByteArray& verb, const QString& path, const QByteArray& body, Then then, const Headers& headers, bool again)
{
    QNetworkRequest req(QUrl(g_address + QStringLiteral("/api/v2") + path));
    req.setRawHeader("Authorization", "Bearer " + m_token.toUtf8());
    req.setRawHeader("Accept", "application/json");
    if (!body.isEmpty()) req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    for (const auto& h : headers) req.setRawHeader(h.first, h.second);
    req.setTransferTimeout(30000);
    QNetworkReply* r = m_net->sendCustomRequest(req, verb, body);
    connect(r, &QNetworkReply::finished, this, [this, r, verb, path, body, then, headers, again, round = m_round] {
        r->deleteLater();
        if (round != m_round) {                  // another key is in use by now
            if (verb != "GET") then(otherKey());
            return;
        }
        Answer a;
        a.status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        a.body = r->readAll();
        a.etag = r->rawHeader("ETag");
        // The hour's token ended early (the computer slept, the clock was set): one new one.
        if (a.status == 401 && !isPersonal() && !again) {
            m_token.clear();
            withToken([this, verb, path, body, then, headers, round](const QString& error) {
                if (round != m_round) {
                    if (verb != "GET") then(otherKey());
                    return;
                }
                if (error.isEmpty()) return send(verb, path, body, then, headers, true);
                Answer no;
                no.error = error;
                then(no);
            });
            return;
        }
        if (!a.ok()) a.error = words(a.status, a.body, r->errorString());
        then(a);
    });
}

void Tailnet::change(const QByteArray& verb, const QString& path, const QByteArray& body, Part p, Done done)
{
    call(verb, path, body, [this, p, done](const Answer& a) {
        if (!a.ok()) return done(false, a.error);
        m_after[p] << done;
        if (!load(p)) m_after[p].takeLast()(true, QString());
    });
}

// ---------------------------------------------------------------------------------------------------------------
// The parts

void Tailnet::setHere(const core::TailscaleStatus& s)
{
    m_here = s;
    m_machines = core::ts::merged(m_fromApi, m_here);
    emit changed(Machines);
}

core::ts::Machine Tailnet::machine(const QString& nameOrId) const
{
    for (const core::ts::Machine& m : m_machines)
        if ((!m.id.isEmpty() && m.id == nameOrId) || m.ip == nameOrId || m.name == nameOrId) return m;
    return {};
}

bool Tailnet::load(Part p)
{
    if (!hasKey() || m_sample || p == PartCount) return false;
    if (p == Invites && !isPersonal()) return false;         // Tailscale lets only people see invites
    m_loading.insert(p);
    emit changed(p);
    QString path;
    Headers h;
    switch (p) {
    case Machines: path = QStringLiteral("/tailnet/-/devices?fields=all"); break;
    case Services: path = QStringLiteral("/tailnet/-/services"); break;
    case Dns: path = QStringLiteral("/tailnet/-/dns/configuration"); break;
    case Users: path = QStringLiteral("/tailnet/-/users"); break;
    case Rules:
        path = QStringLiteral("/tailnet/-/acl");
        h << qMakePair(QByteArray("Accept"), QByteArray("application/hujson"));   // with its comments
        break;
    case Log: {
        const QDateTime now = QDateTime::currentDateTimeUtc();
        path = QStringLiteral("/tailnet/-/logging/configuration?start=%1&end=%2").arg(now.addDays(-m_logDays).toString(Qt::ISODate), now.toString(Qt::ISODate));
        break;
    }
    case Options: path = QStringLiteral("/tailnet/-/settings"); break;
    case Keys: path = QStringLiteral("/tailnet/-/keys?all=true"); break;
    case Webhooks: path = QStringLiteral("/tailnet/-/webhooks"); break;
    case Invites: path = QStringLiteral("/tailnet/-/user-invites"); break;
    case PartCount: break;
    }
    call("GET", path, {}, [this, p, n = ++m_asked[p]](const Answer& a) {
        if (n == m_asked[p]) take(p, a);                     // an older answer may be from before a change
    }, h);
    return true;
}

void Tailnet::loadAgain()
{
    QSet<int> parts = m_has;
    for (int p = 0; p < PartCount; ++p)
        if (!m_problem[p].isEmpty()) parts.insert(p);
    for (int p : std::as_const(parts)) load(Part(p));
}

void Tailnet::take(Part p, const Answer& a)
{
    m_loading.remove(p);
    m_problem[p] = a.error;
    if (a.ok()) {
        m_has.insert(p);
        m_readAt = QDateTime::currentDateTime();
        switch (p) {
        case Machines:
            m_fromApi = core::ts::parseMachines(a.body);
            m_machines = core::ts::merged(m_fromApi, m_here);
            break;
        case Services: m_services = core::ts::parseServices(a.body); break;
        case Dns:
            if (!core::ts::parseDns(a.body, &m_dns)) m_problem[p] = QStringLiteral("Tailscale's answer couldn't be read.");
            break;
        case Users: m_users = core::ts::parseUsers(a.body); break;
        case Rules:
            m_rules = QString::fromUtf8(a.body);
            m_rulesTag = a.etag;
            break;
        case Log: m_log = core::ts::parseLog(a.body); break;
        case Options: m_options = QJsonDocument::fromJson(a.body).object(); break;
        case Keys: m_keys = core::ts::parseKeys(a.body); break;
        case Webhooks: m_webhooks = core::ts::parseWebhooks(a.body); break;
        case Invites: m_invites = core::ts::parseInvites(a.body); break;
        case PartCount: break;
        }
    }
    emit changed(p);
    const QList<Done> after = std::exchange(m_after[p], {});
    for (const Done& done : after) done(true, QString());
}

void Tailnet::setLogDays(int days)
{
    m_logDays = qBound(1, days, 90);
    load(Log);
}

// ---------------------------------------------------------------------------------------------------------------
// Machines

void Tailnet::renameMachine(const QString& id, const QString& name, Done done)
{
    change("POST", QStringLiteral("/device/%1/name").arg(part(id)), json({{QStringLiteral("name"), name}}), Machines, done);
}

void Tailnet::setKeyNeverExpires(const QString& id, bool never, Done done)
{
    change("POST", QStringLiteral("/device/%1/key").arg(part(id)), json({{QStringLiteral("keyExpiryDisabled"), never}}), Machines, done);
}

void Tailnet::endSignIn(const QString& id, Done done) { change("POST", QStringLiteral("/device/%1/expire").arg(part(id)), "{}", Machines, done); }

void Tailnet::setRoutes(const QString& id, const QStringList& routes, Done done)
{
    change("POST", QStringLiteral("/device/%1/routes").arg(part(id)), json({{QStringLiteral("routes"), QJsonArray::fromStringList(routes)}}), Machines, done);
}

void Tailnet::setAuthorized(const QString& id, bool on, Done done)
{
    change("POST", QStringLiteral("/device/%1/authorized").arg(part(id)), json({{QStringLiteral("authorized"), on}}), Machines, done);
}

void Tailnet::setTags(const QString& id, const QStringList& tags, Done done)
{
    change("POST", QStringLiteral("/device/%1/tags").arg(part(id)), json({{QStringLiteral("tags"), QJsonArray::fromStringList(tags)}}), Machines, done);
}

void Tailnet::setAddress(const QString& id, const QString& ipv4, Done done)
{
    change("POST", QStringLiteral("/device/%1/ip").arg(part(id)), json({{QStringLiteral("ipv4"), ipv4}}), Machines, done);
}

void Tailnet::removeMachine(const QString& id, Done done)
{
    if (id.isEmpty()) return done(false, QStringLiteral("No machine chosen."));   // never a request without one
    change("DELETE", QStringLiteral("/device/%1").arg(part(id)), {}, Machines, done);
}

void Tailnet::shareMachine(const QString& id, bool exitNodeToo, Done done)
{
    const QByteArray body = QJsonDocument(QJsonArray{QJsonObject{{QStringLiteral("multiUse"), false}, {QStringLiteral("allowExitNode"), exitNodeToo}}}).toJson(QJsonDocument::Compact);
    call("POST", QStringLiteral("/device/%1/device-invites").arg(part(id)), body, [done](const Answer& a) {
        const QString link = a.ok() ? core::ts::parseInvites(a.body).value(0).url : QString();
        done(a.ok() && !link.isEmpty(), a.ok() ? (link.isEmpty() ? QStringLiteral("Tailscale's answer couldn't be read.") : link) : a.error);
    });
}

// ---------------------------------------------------------------------------------------------------------------
// The rest

void Tailnet::setDns(const core::ts::Dns& dns, Done done) { change("POST", QStringLiteral("/tailnet/-/dns/configuration"), dns.toJson(), Dns, done); }

void Tailnet::setRole(const QString& user, const QString& role, Done done)
{
    change("POST", QStringLiteral("/users/%1/role").arg(part(user)), json({{QStringLiteral("role"), role}}), Users, done);
}

void Tailnet::userAction(const QString& user, const char* action, Done done)
{
    if (user.isEmpty()) return done(false, QStringLiteral("No user chosen."));
    change("POST", QStringLiteral("/users/%1/%2").arg(part(user), QLatin1String(action)), "{}", Users, done);
}

void Tailnet::inviteUser(const QString& email, const QString& role, Done done)
{
    QJsonObject o{{QStringLiteral("role"), role}};
    if (!email.isEmpty()) o[QStringLiteral("email")] = email;
    call("POST", QStringLiteral("/tailnet/-/user-invites"), QJsonDocument(QJsonArray{o}).toJson(QJsonDocument::Compact), [this, done](const Answer& a) {
        if (a.ok()) load(Invites);
        done(a.ok(), a.ok() ? core::ts::parseInvites(a.body).value(0).url : a.error);
    });
}

void Tailnet::cancelInvite(const QString& id, Done done) { change("DELETE", QStringLiteral("/user-invites/%1").arg(part(id)), {}, Invites, done); }

void Tailnet::saveService(const QString& oldName, const core::ts::Service& s, Done done)
{
    change("PUT", QStringLiteral("/tailnet/-/services/%1").arg(part(oldName.isEmpty() ? s.name : oldName)), s.toJson(), Services, done);
}

void Tailnet::removeService(const QString& name, Done done)
{
    if (name.isEmpty()) return done(false, QStringLiteral("No service chosen."));
    change("DELETE", QStringLiteral("/tailnet/-/services/%1").arg(part(name)), {}, Services, done);
}

void Tailnet::checkRules(const QString& text, Done done)
{
    call("POST", QStringLiteral("/tailnet/-/acl/validate"), text.toUtf8(), [done](const Answer& a) {
        // It answers 200 also when something is wrong, and says what.
        const QString said = core::ts::message(a.body);
        done(a.ok() && said.isEmpty(), a.ok() ? said : a.error);
    }, {{"Content-Type", "application/hujson"}});
}

void Tailnet::saveRules(const QString& text, const QByteArray& tag, Done done)
{
    Headers h{{"Content-Type", "application/hujson"}, {"Accept", "application/hujson"}};
    if (!tag.isEmpty()) h << qMakePair(QByteArray("If-Match"), tag);   // not over somebody else's change
    call("POST", QStringLiteral("/tailnet/-/acl"), text.toUtf8(), [this, done](const Answer& a) {
        if (a.ok()) {
            ++m_asked[Rules];
            take(Rules, a);
        }
        done(a.ok(), a.status == 412 ? QStringLiteral("The rules were changed somewhere else since they were loaded here. Load them again, then make your change.") : a.error);
    }, h);
}

void Tailnet::setOption(const QString& name, const QJsonValue& value, Done done)
{
    change("PATCH", QStringLiteral("/tailnet/-/settings"), json({{name, value}}), Options, done);
}

void Tailnet::makeAuthKey(const QString& description, int days, bool reusable, bool ephemeral, bool preapproved, const QStringList& tags, Done done)
{
    QJsonObject create{{QStringLiteral("reusable"), reusable}, {QStringLiteral("ephemeral"), ephemeral}, {QStringLiteral("preauthorized"), preapproved}};
    if (!tags.isEmpty()) create[QStringLiteral("tags")] = QJsonArray::fromStringList(tags);
    QJsonObject o{{QStringLiteral("keyType"), QStringLiteral("auth")}, {QStringLiteral("expirySeconds"), qBound(1, days, 90) * 86400},
                  {QStringLiteral("capabilities"), QJsonObject{{QStringLiteral("devices"), QJsonObject{{QStringLiteral("create"), create}}}}}};
    if (!description.isEmpty()) o[QStringLiteral("description")] = description.left(50);
    call("POST", QStringLiteral("/tailnet/-/keys"), json(o), [this, done](const Answer& a) {
        if (a.ok()) load(Keys);
        done(a.ok(), a.ok() ? core::ts::parseKey(QJsonDocument::fromJson(a.body).object()).secret : a.error);
    });
}

void Tailnet::removeKey(const QString& id, Done done)
{
    if (id.isEmpty()) return done(false, QStringLiteral("No key chosen."));
    change("DELETE", QStringLiteral("/tailnet/-/keys/%1").arg(part(id)), {}, Keys, done);
}

void Tailnet::addWebhook(const QString& url, const QString& provider, const QStringList& events, Done done)
{
    call("POST", QStringLiteral("/tailnet/-/webhooks"),
         json({{QStringLiteral("endpointUrl"), url}, {QStringLiteral("providerType"), provider}, {QStringLiteral("subscriptions"), QJsonArray::fromStringList(events)}}),
         [this, done](const Answer& a) {
             if (a.ok()) load(Webhooks);
             done(a.ok(), a.ok() ? QJsonDocument::fromJson(a.body).object().value(QLatin1String("secret")).toString() : a.error);
         });
}

void Tailnet::testWebhook(const QString& id, Done done)
{
    call("POST", QStringLiteral("/webhooks/%1/test").arg(part(id)), "{}", [done](const Answer& a) { done(a.ok(), a.error); });
}

void Tailnet::removeWebhook(const QString& id, Done done)
{
    if (id.isEmpty()) return done(false, QStringLiteral("No webhook chosen."));
    change("DELETE", QStringLiteral("/webhooks/%1").arg(part(id)), {}, Webhooks, done);
}
