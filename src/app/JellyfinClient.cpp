#include "JellyfinClient.h"

#include "Net.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QHostAddress>
#include <QImageReader>
#include <QJsonArray>
#include <QNetworkAccessManager>
#include <QNetworkDatagram>
#include <QNetworkReply>
#include <QSslError>
#include <QSysInfo>
#include <QThreadPool>
#include <QUdpSocket>
#include <QUrlQuery>
#include <QUuid>

#include <memory>

using namespace core::jelly;

namespace {

const QString kSecret = QStringLiteral("jellyfin-sign-in");
constexpr int kDiscovery = 7359, kPicturesAtOnce = 8, kPicturesWaiting = 160;
bool g_looks = true;
QString g_device, g_deviceInWords = QStringLiteral("This computer");

QString q(const char* s) { return QString::fromUtf8(s); }

const char* const kPaths[JellyfinClient::PartCount] = {
    "/System/Info", "/Sessions", "/Items/Counts", "/UserViews", "/Library/VirtualFolders", "/ScheduledTasks", "/System/ActivityLog/Entries", "/Users", "/Devices", "/Plugins",
    "/Packages", "/Repositories", "/Auth/Keys", "/System/Logs", "/Backup", "/System/Info/Storage", "/System/Configuration", "/System/Configuration/encoding", "/System/Configuration/network", "/System/Configuration/branding"};

QByteArray bytes(const QJsonValue& v)
{
    if (v.isObject()) return QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact);
    if (v.isArray()) return QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact);
    return {};
}

}  // namespace

JellyfinClient::JellyfinClient(Settings& s, QObject* parent) : QObject(parent), m_s(s), m_net(new QNetworkAccessManager(this))
{
    if (m_s.jellyfinDevice.isEmpty()) m_s.jellyfinDevice = QUuid::createUuid().toString(QUuid::Id128);
    m_quick.setInterval(2500);
    m_back.setInterval(15000);
    connect(&m_back, &QTimer::timeout, this, &JellyfinClient::whoAmI);
    // Whether it was the certificate that a connection failed at, or whether nobody speaks https there.
    connect(m_net, &QNetworkAccessManager::sslErrors, this, [](QNetworkReply* r, const QList<QSslError>&) { r->setProperty("certificate", true); });
    m_follow.setSingleShot(true);
    connect(&m_follow, &QTimer::timeout, this, [this] {
        static constexpr int kWaits[] = {700, 1000, 2000, 4000, 8000, 15000};
        QSet<QString> all, shown;
        for (const Library& l : std::as_const(m_libraries)) all << plainId(l.id) + l.name;
        for (const Item& v : std::as_const(m_views)) shown << plainId(v.id) + v.name;
        const bool same = m_followed > 0 && shown.contains(all) && (shown - all - m_others).isEmpty();
        if (same || m_followed >= int(std::size(kWaits)) || m_state != Ready) return;
        load(Libraries);
        load(Views);
        load(Counts);
        m_follow.start(kWaits[m_followed++]);
    });
    m_restart.setInterval(1500);
    connect(&m_restart, &QTimer::timeout, this, [this] {
        // It is noticed quickly that the server is gone, and that it is back.
        if (m_state == Ready && m_restarted.elapsed() > 25000) return setRestarting(false);
        if (m_restarted.elapsed() > 5 * 60 * 1000) return setRestarting(false);
        whoAmI();
    });
}

JellyfinClient::~JellyfinClient() { m_net->disconnect(this); }

void JellyfinClient::setLooksAround(bool on) { g_looks = on; }
bool JellyfinClient::looksAround() { return g_looks; }

// ---------------------------------------------------------------------------------------------------------------
// Asking

void JellyfinClient::setThisDevice(const QString& name, const QString& inWords)
{
    g_device = name;
    g_deviceInWords = inWords;
}

QString JellyfinClient::deviceName()
{
    // (in a header between quotes: only what is safe there)
    QString n;
    for (const QChar c : g_device.isEmpty() ? QSysInfo::machineHostName() : g_device)
        if (c.unicode() < 128 && (c.isLetterOrNumber() || c == QLatin1Char('-') || c == QLatin1Char('_') || c == QLatin1Char(' ') || c == QLatin1Char('.'))) n += c;
    return n.trimmed().isEmpty() ? q("Computer") : n.trimmed();
}

QByteArray JellyfinClient::header(bool withToken) const
{
    QString h = QStringLiteral("MediaBrowser Client=\"%1\", Device=\"%2\", DeviceId=\"%3\", Version=\"%4\"").arg(q(APP_NAME), deviceName(), m_s.jellyfinDevice, q(APP_VERSION));
    if (withToken && !m_token.isEmpty()) h += QStringLiteral(", Token=\"%1\"").arg(m_token);
    return h.toUtf8();
}

QStringList JellyfinClient::headers() const { return {q("Authorization: ") + QString::fromUtf8(header(true))}; }

QNetworkRequest JellyfinClient::request(const QString& address, const QString& path, const Query& query, bool withToken, int timeoutMs) const
{
    QUrl u(address + path);
    if (!query.isEmpty()) {
        QString text;
        for (const auto& one : query) text += (text.isEmpty() ? QString() : q("&")) + QString::fromLatin1(QUrl::toPercentEncoding(one.first)) + QLatin1Char('=') + QString::fromLatin1(QUrl::toPercentEncoding(one.second));
        u.setQuery(text, QUrl::StrictMode);
    }
    QNetworkRequest r(u);
    // A redirect to another server gets no token.
    r.setAttribute(QNetworkRequest::RedirectPolicyAttribute, withToken ? QNetworkRequest::SameOriginRedirectPolicy : QNetworkRequest::NoLessSafeRedirectPolicy);
    r.setHeader(QNetworkRequest::UserAgentHeader, q(APP_NAME "/" APP_VERSION));
    r.setRawHeader("Authorization", header(withToken));
    r.setRawHeader("Accept", "application/json");
    r.setTransferTimeout(timeoutMs);
    return r;
}

QString JellyfinClient::words(int status, const QByteArray& body, int error, const QString& text, const QString& address)
{
    const QString where = QUrl(address).host() + (QUrl(address).port() > 0 ? QStringLiteral(":%1").arg(QUrl(address).port()) : QString());
    if (status == 0) {
        switch (error) {
        case QNetworkReply::ConnectionRefusedError: return QStringLiteral("Nothing answers at %1.").arg(where);
        case QNetworkReply::HostNotFoundError: return QStringLiteral("There is no computer named %1.").arg(QUrl(address).host());
        case QNetworkReply::SslHandshakeFailedError: return QStringLiteral("There is no secure connection to %1. Type its address with http:// in front.").arg(where);
        case QNetworkReply::OperationCanceledError:
        case QNetworkReply::TimeoutError: return QStringLiteral("%1 didn't answer in time.").arg(where);
        case QNetworkReply::RemoteHostClosedError: return QStringLiteral("%1 ended the connection. If Jellyfin was just started, wait a moment.").arg(where);
        default: return text;
        }
    }
    if (status == 401) return q("Your sign-in has ended. Sign in again.");
    if (status == 403) return q("Your Jellyfin account isn't allowed to do that.");
    if (status == 503) return q("Jellyfin is still starting.");
    // What went wrong, where Jellyfin says so: as plain text, or in a problem's fields.
    QString said;
    const QJsonObject o = QJsonDocument::fromJson(body).object(), wrong = o.value(QLatin1String("errors")).toObject();
    for (auto it = wrong.begin(); it != wrong.end() && said.isEmpty(); ++it) said = it.value().toArray().first().toString();
    if (said.isEmpty()) said = o.value(QLatin1String("detail")).toString();
    if (said.isEmpty() && !body.trimmed().startsWith('<') && !body.trimmed().startsWith('{') && body.size() < 300) said = QString::fromUtf8(body).trimmed().remove(QLatin1Char('"'));
    if (said == QLatin1String("Error processing request.")) said.clear();
    if (status == 404) return said.isEmpty() ? q("Jellyfin doesn't have that any more.") : said;
    if (status >= 500) return said.isEmpty() ? QStringLiteral("Something went wrong inside Jellyfin (HTTP %1). Its log says more.").arg(status) : said;
    return said.isEmpty() ? QStringLiteral("Jellyfin didn't accept that (HTTP %1).").arg(status) : said;
}

JellyfinClient::Answer JellyfinClient::answerOf(QNetworkReply* r) const
{
    Answer a;
    a.status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    a.body = r->readAll();
    if (r->error() == QNetworkReply::TimeoutError || (r->error() == QNetworkReply::OperationCanceledError && a.status >= 200 && a.status < 300)) a.status = 0;   // (cut off in the middle)
    const QUrl u = r->request().url();
    if (!a.ok()) a.error = words(a.status, a.body, r->error(), r->errorString(), u.scheme() + q("://") + u.authority());
    if (a.status == 0 && r->property("certificate").toBool()) a.error = QStringLiteral("%1 doesn't trust the certificate of %2. At home, type its address with http:// in front.").arg(g_deviceInWords, u.authority());
    return a;
}

void JellyfinClient::send(const QByteArray& verb, const QString& path, const Query& query, const QByteArray& body, Then then, int timeoutMs, bool aside)
{
    if (deletesTitles(verb, path)) {                              // (the files would go with it)
        Answer a;
        a.error = q("Packrat doesn't delete films, shows or folders in Jellyfin.");
        QTimer::singleShot(0, this, [then, a] { if (then) then(a); });
        return;
    }
    sendNow(verb, path, query, body, std::move(then), timeoutMs, aside);
}

void JellyfinClient::askCollection(const QString& id, Deleted then)
{
    get(q("/Items/") + id, {{q("userId"), m_userId}}, [self = QPointer<JellyfinClient>(this), id, then](const Answer& a) {
        if (!self) return;
        if (!a.ok()) return then(false, a.status == 404 ? q("It isn't in Jellyfin any more.") : a.error, {}, {});
        self->get(q("/Items"), {{q("userId"), self->m_userId}, {q("parentId"), id}, {q("fields"), q("Path")}, {q("enableImages"), q("false")}}, [id, then, item = a.json().object()](const Answer& b) {
            if (!b.ok()) return then(false, b.error, {}, {});
            const QString why = whyNotDelete(id, item, b.json().object());
            then(why.isEmpty(), why, item, b.json().object().value(q("Items")).toArray());
        });
    });
}

void JellyfinClient::deleteCollection(const QString& id, Deleted then)
{
    askCollection(id, [self = QPointer<JellyfinClient>(this), id, then](bool may, const QString& why, const QJsonObject& item, const QJsonArray& members) {
        if (!self) return;
        if (!may) return then(false, why, item, members);
        self->sendNow("DELETE", q("/Items/") + id, {}, {}, [then, item, members](const Answer& a) { then(a.ok(), a.error, item, members); }, 60000, false);
    });
}

void JellyfinClient::sendNow(const QByteArray& verb, const QString& path, const Query& query, const QByteArray& body, Then then, int timeoutMs, bool aside)
{
    if (m_sample) {
        Answer a;
        a.body = verb == "GET" ? m_sample(path, query) : QByteArray();
        a.status = verb != "GET" ? 204 : a.body.isEmpty() ? 404 : 200;
        if (!a.ok()) a.error = q("This is a sample.");
        QTimer::singleShot(0, this, [then, a] { then(a); });
        return;
    }
    if (m_state == SignedOut) {
        Answer a;
        a.error = q("Sign in first.");
        QTimer::singleShot(0, this, [then, a] { then(a); });
        return;
    }
    QNetworkRequest req = request(m_address, path, query, true, timeoutMs);
    if (!body.isEmpty() || verb == "POST") req.setHeader(QNetworkRequest::ContentTypeHeader, q("application/json"));
    QNetworkReply* r = verb == "GET" ? m_net->get(req) : m_net->sendCustomRequest(req, verb, body);
    connect(r, &QNetworkReply::finished, this, [this, r, then, verb, path, aside, round = m_round] {
        r->deleteLater();
        Answer a = answerOf(r);
        if (round != m_round) {                                    // signed in anew meanwhile
            if (verb == "GET") return;
            a = {};
            a.error = q("You signed out meanwhile.");
            return then(a);
        }
        if (a.status == 401) {
            // Jellyfin also says this of something that is turned off (Quick Connect): the sign-in has ended only when it
            // doesn't know who is asking any more.
            const bool me = path == QLatin1String("/Users/Me");
            then(a);
            if (round != m_round) return;
            if (me) ended(a.error);
            else get(q("/Users/Me"), {}, [](const Answer&) {});
            return;
        }
        if (a.status != 0 && a.status != 503) {
            if (m_state == Away && m_info.isJellyfin()) setState(Ready);
        } else if (!aside && (m_state == Ready || m_state == Asking)) {
            setState(Away, a.error);
        }
        then(a);
    });
}

void JellyfinClient::get(const QString& path, const Query& query, Then then, int timeoutMs) { send("GET", path, query, {}, std::move(then), timeoutMs); }

void JellyfinClient::change(const QByteArray& verb, const QString& path, const Query& query, const QJsonValue& body, const QList<Part>& again, Done done)
{
    send(verb, path, query, bytes(body), [this, again, done](const Answer& a) {
        if (done) done(a.ok(), a.error);
        if (a.ok())
            for (const Part p : again) load(p);
    }, 60000);
}

void JellyfinClient::changeSettings(Part p, std::function<void(QJsonObject&)> edit, Done done)
{
    // The newest ones first: what was changed in the browser meanwhile stays.
    get(q(kPaths[p]), {}, [this, p, edit, done](const Answer& a) {
        QJsonObject o = a.json().object();
        if (!a.ok() || o.isEmpty()) {
            if (done) done(false, a.ok() ? q("Jellyfin's settings couldn't be read.") : a.error);
            return;
        }
        // Kept for ever is told by leaving it out, and leaving it out on the way back would mean 30 days again.
        if (p == Config && !o.contains(q("ActivityLogRetentionDays"))) o[q("ActivityLogRetentionDays")] = QJsonValue();
        edit(o);
        const QString path = p == Branding && atLeast(10, 11) ? q("/System/Configuration/Branding") : q(kPaths[p]);
        send("POST", path, {}, bytes(o), [this, p, done](const Answer& b) {
            // (it looks whether the folders in them are there, and says only that something isn't)
            if (done) done(b.ok(), b.status == 404 && (p == Config || p == Encoding) ? q("This folder doesn't exist on the server.") : b.error);
            if (b.ok()) load(p);
        }, 60000);
    });
}

void JellyfinClient::checkFolder(const QString& path, Done done)
{
    send("POST", q("/Environment/ValidatePath"), {}, bytes(QJsonObject{{q("Path"), path}, {q("IsFile"), false}, {q("ValidateWritable"), false}}),
         [done](const Answer& a) { done(a.ok(), a.status == 404 ? q("This folder doesn't exist on the server.") : a.error); });
}

// A library that was added, renamed or removed is in the users' menus a moment later, on a busy server after some seconds:
// both lists are asked for until they say the same.
void JellyfinClient::followLibraries()
{
    QSet<QString> mine;
    for (const Library& l : std::as_const(m_libraries)) mine << plainId(l.id) + l.name;
    m_others.clear();
    for (const Item& v : std::as_const(m_views))
        if (!mine.contains(plainId(v.id) + v.name)) m_others << plainId(v.id) + v.name;
    m_followed = 0;
    m_follow.start(500);
    load(Libraries);
}

// ---------------------------------------------------------------------------------------------------------------
// Signing in

void JellyfinClient::setState(State s, const QString& problem)
{
    if (s == m_state && problem == m_problem) return;
    if (m_state == Away && s == Ready) m_restarting = false;       // it is back
    if (s == SignedOut) m_restarting = false;
    if (!m_restarting) m_restart.stop();
    m_state = s;
    m_problem = problem;
    if (s == Away) m_back.start();
    else m_back.stop();
    emit stateChanged();
}

void JellyfinClient::setRestarting(bool on)
{
    if (on == m_restarting) return;
    m_restarting = on;
    m_restarted.start();
    if (on) m_restart.start();
    else m_restart.stop();
    emit stateChanged();
}

QString JellyfinClient::wrongPassword() { return q("The user name or the password is wrong."); }

void JellyfinClient::wake()
{
    if (m_awake) return;
    m_awake = true;
    if (m_sample || m_state != SignedOut || m_s.jellyfinServer.isEmpty()) return;
    const QJsonObject kept = QJsonDocument::fromJson(secrets::load(kSecret).toUtf8()).object();
    const QString token = kept.value(QLatin1String("token")).toString();
    // The token belongs to one address: with another one in the settings file it isn't used.
    if (token.isEmpty() || kept.value(QLatin1String("server")).toString() != m_s.jellyfinServer) return;
    ++m_round;
    m_token = token;
    m_address = m_s.jellyfinServer;
    m_user = kept.value(QLatin1String("name")).toString();
    m_userId = kept.value(QLatin1String("user")).toString();
    m_admin = kept.value(QLatin1String("admin")).toBool();
    setState(Asking);
    whoAmI();
}

// Whether the sign-in still counts, and what this account may do now. Also how it's noticed that the server is back.
void JellyfinClient::whoAmI()
{
    get(q("/Users/Me"), {}, [this](const Answer& a) {
        if (a.status == 0 || a.status == 401 || a.status == 503) return;
        if (a.ok()) {
            const User me = parseUser(a.json().object());
            if (!me.name.isEmpty()) m_user = me.name;
            m_admin = me.admin;
        }
        if (m_state != Ready) setState(Ready);
        load(Info);
    });
}

void JellyfinClient::findServer(const QString& typed, std::function<void(const Server&, const QString&)> then)
{
    const QStringList all = addresses(typed);
    if (all.isEmpty()) return then({}, typed.trimmed().isEmpty() ? q("Type the server's address first.") : q("That isn't an address. It looks like 192.168.1.20 or jellyfin.example.com."));
    // All of them at once; the first in the list that is a Jellyfin counts, once those before it have failed.
    struct Search {
        QList<Server> found;
        QStringList errors;
        QList<bool> came;
        bool done = false;
    };
    auto s = std::make_shared<Search>();
    s->found.resize(all.size());
    s->errors.resize(all.size());
    s->came.fill(false, all.size());
    for (int i = 0; i < all.size(); ++i) {
        QNetworkReply* r = m_net->get(request(all.at(i), q("/System/Info/Public"), {}, false, 8000));
        connect(r, &QNetworkReply::finished, this, [this, r, i, s, then, all] {
            r->deleteLater();
            if (s->done) return;
            const Answer a = answerOf(r);
            const core::jelly::Info info = parseInfo(a.json().object());
            s->came[i] = true;
            if (a.ok() && info.isJellyfin()) {
                // Where it was sent on to ("http://..." answers with "https://..."): from now on there at once.
                QUrl u = r->url();
                u.setQuery(QString());
                u.setPath(u.path().chopped(qMin<qsizetype>(u.path().size(), 19)));      // "/System/Info/Public"
                s->found[i] = {u.toString(), info.name, info.version, info.id, info.wizardDone};
            } else {
                s->errors[i] = a.ok() || a.status == 404 ? QStringLiteral("Something answers at %1, but it isn't Jellyfin.").arg(QUrl(all.at(i)).authority()) : a.error;
            }
            for (int k = 0; k < all.size(); ++k) {
                if (!s->came.at(k)) return;                        // a likelier one may still answer
                if (s->found.at(k).address.isEmpty()) continue;
                s->done = true;
                return then(s->found.at(k), {});
            }
            s->done = true;
            // Of the reasons the one that says most: something that answered, then the likeliest address's.
            QString why = s->errors.first();
            for (const QString& e : std::as_const(s->errors))
                if (e.startsWith(QLatin1String("Something answers")) || e == QLatin1String("Jellyfin is still starting.")) {
                    why = e;
                    break;
                }
            then({}, why);
        });
    }
}

void JellyfinClient::takeSession(const Server& server, const QJsonObject& result, bool stay)
{
    const QJsonObject user = result.value(QLatin1String("User")).toObject();
    forget();
    ++m_round;
    m_awake = true;
    m_address = server.address;
    m_token = result.value(QLatin1String("AccessToken")).toString();
    m_user = user.value(QLatin1String("Name")).toString();
    m_userId = user.value(QLatin1String("Id")).toString();
    m_admin = user.value(QLatin1String("Policy")).toObject().value(QLatin1String("IsAdministrator")).toBool();
    m_info.name = server.name;
    m_info.version = server.version;
    m_info.id = server.id;
    m_s.jellyfinServer = m_address;
    m_s.jellyfinUser = m_user;
    m_s.jellyfinStay = stay;
    if (stay)
        secrets::save(kSecret, QString::fromUtf8(QJsonDocument(QJsonObject{{q("server"), m_address}, {q("name"), m_user}, {q("user"), m_userId}, {q("admin"), m_admin}, {q("token"), m_token}}).toJson(QJsonDocument::Compact)));
    else
        secrets::remove(kSecret);
    m_state = SignedOut;                                           // (so that it is told in any case)
    setState(Ready);
    load(Info);
}

void JellyfinClient::signIn(const QString& typed, const QString& name, const QString& password, bool stay, Done done)
{
    stopQuickConnect();
    if (name.trimmed().isEmpty()) return done(false, q("Type your Jellyfin user name first."));
    findServer(typed, [this, name, password, stay, done](const Server& server, const QString& error) {
        if (!error.isEmpty()) return done(false, error);
        if (!server.ready) return done(false, q("This Jellyfin is new: its first steps come in the browser. Open its address there, then sign in here."));
        QNetworkRequest req = request(server.address, q("/Users/AuthenticateByName"), {}, false, 20000);
        req.setHeader(QNetworkRequest::ContentTypeHeader, q("application/json"));
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);   // the password goes nowhere else
        QNetworkReply* r = m_net->post(req, bytes(QJsonObject{{q("Username"), name.trimmed()}, {q("Pw"), password}}));
        connect(r, &QNetworkReply::finished, this, [this, r, server, stay, done] {
            r->deleteLater();
            const Answer a = answerOf(r);
            if (a.status == 401) return done(false, wrongPassword());
            if (a.status == 403) return done(false, q("This account may not sign in: it is turned off or locked, or it may only be used at home."));
            if (!a.ok()) return done(false, a.error);
            const QJsonObject o = a.json().object();
            if (o.value(QLatin1String("AccessToken")).toString().isEmpty()) return done(false, q("Jellyfin's answer couldn't be read."));
            takeSession(server, o, stay);
            done(true, {});
        });
    });
}

void JellyfinClient::stopQuickConnect()
{
    ++m_quickRound;
    m_quick.stop();
    m_quick.disconnect();
}

void JellyfinClient::quickConnect(const QString& typed, bool stay, std::function<void(const QString&)> code, Done done)
{
    stopQuickConnect();
    const int round = m_quickRound;
    findServer(typed, [this, stay, code, done, round](const Server& server, const QString& error) {
        if (round != m_quickRound) return;
        if (!error.isEmpty()) return done(false, error);
        QNetworkRequest req = request(server.address, q("/QuickConnect/Initiate"), {}, false, 20000);
        req.setHeader(QNetworkRequest::ContentTypeHeader, q("application/json"));
        QNetworkReply* r = m_net->post(req, QByteArray());
        connect(r, &QNetworkReply::finished, this, [this, r, server, stay, code, done, round] {
            r->deleteLater();
            if (round != m_quickRound) return;
            const Answer a = answerOf(r);
            if (a.status == 401) return done(false, q("Quick Connect is turned off on this server. Sign in with your password."));
            const QString secret = a.json().object().value(QLatin1String("Secret")).toString();
            if (!a.ok() || secret.isEmpty()) return done(false, a.ok() ? q("Jellyfin's answer couldn't be read.") : a.error);
            code(a.json().object().value(QLatin1String("Code")).toString());
            connect(&m_quick, &QTimer::timeout, this, [this, server, stay, done, round, secret] {
                QNetworkReply* w = m_net->get(request(server.address, q("/QuickConnect/Connect"), {{q("secret"), secret}}, false, 8000));
                connect(w, &QNetworkReply::finished, this, [this, w, server, stay, done, round, secret] {
                    w->deleteLater();
                    if (round != m_quickRound) return;
                    const Answer now = answerOf(w);
                    if (now.status == 404) {
                        stopQuickConnect();
                        return done(false, q("The code has run out. Ask for a new one."));
                    }
                    if (!now.json().object().value(QLatin1String("Authenticated")).toBool()) return;
                    stopQuickConnect();
                    QNetworkRequest in = request(server.address, q("/Users/AuthenticateWithQuickConnect"), {}, false, 20000);
                    in.setHeader(QNetworkRequest::ContentTypeHeader, q("application/json"));
                    in.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
                    QNetworkReply* last = m_net->post(in, bytes(QJsonObject{{q("Secret"), secret}}));
                    connect(last, &QNetworkReply::finished, this, [this, last, server, stay, done] {
                        last->deleteLater();
                        const Answer b = answerOf(last);
                        if (!b.ok()) return done(false, b.error);
                        takeSession(server, b.json().object(), stay);
                        done(true, {});
                    });
                });
            });
            m_quick.start();
        });
    });
}

void JellyfinClient::forget()
{
    m_token.clear();
    m_userId.clear();
    m_admin = false;
    m_info = {};
    m_has.clear();
    m_loading.clear();
    m_wanted.clear();
    m_problems.clear();
    m_sessions.clear();
    m_counts = {};
    m_libraryCounts.clear();
    m_views.clear();
    m_libraries.clear();
    m_tasks.clear();
    m_activity.clear();
    m_activityTotal = 0;
    m_users.clear();
    m_devices.clear();
    m_plugins.clear();
    m_packages.clear();
    m_repositories.clear();
    m_keys.clear();
    m_logs.clear();
    m_backups.clear();
    m_storage.clear();
    m_config.clear();
    m_pictures.clear();
    m_missing.clear();
    m_queue.clear();
    m_coming.clear();
}

void JellyfinClient::ended(const QString& why)
{
    ++m_round;
    forget();
    secrets::remove(kSecret);
    setState(SignedOut, why);
}

void JellyfinClient::signOut()
{
    stopQuickConnect();
    if (m_state != SignedOut && !m_sample) {
        QNetworkReply* r = m_net->post([this] {
            QNetworkRequest req = request(m_address, q("/Sessions/Logout"), {}, true, 8000);
            req.setHeader(QNetworkRequest::ContentTypeHeader, q("application/json"));
            return req;
        }(), QByteArray());
        connect(r, &QNetworkReply::finished, r, &QObject::deleteLater);
    }
    ended({});
}

void JellyfinClient::look(bool broadcast)
{
    if (!g_looks || m_sample) return;
    // Where one is likely: the address of the library refresh, this computer, and the servers of the Files page.
    QStringList likely{m_s.jellyfinServer, m_s.jellyfinUrl, q("http://localhost:8096")};
    for (const core::SshProfile& p : m_s.servers)
        if (!p.host.isEmpty()) likely << QStringLiteral("http://%1:8096").arg(p.host.contains(QLatin1Char(':')) ? QStringLiteral("[%1]").arg(p.host) : p.host);
    for (const QString& a : std::as_const(likely)) askServer(a, false);
    if (!broadcast) return;
    if (!m_udp) {
        m_udp = new QUdpSocket(this);
        connect(m_udp, &QUdpSocket::readyRead, this, [this] {
            while (m_udp->hasPendingDatagrams()) {
                const QNetworkDatagram d = m_udp->receiveDatagram(4096);
                const QUrl said(QJsonDocument::fromJson(d.data()).object().value(QLatin1String("Address")).toString());
                if (said.host().isEmpty()) continue;
                // In a container it only knows an address of its own there: the one the answer came from is right.
                bool v4 = false;
                const QHostAddress from(d.senderAddress().toIPv4Address(&v4));
                if (v4) askServer(QStringLiteral("http://%1:%2").arg(from.toString()).arg(said.port(8096)), false);
                askServer(said.toString(QUrl::RemovePath | QUrl::RemoveQuery), false);
            }
        });
    }
    ++m_looking;
    emit found();
    m_udp->writeDatagram("who is JellyfinServer?", QHostAddress::Broadcast, kDiscovery);
    QTimer::singleShot(3000, this, [this] {
        --m_looking;
        emit found();
    });
}

void JellyfinClient::askServer(const QString& typed, bool)
{
    QString address = typed;
    while (address.endsWith(QLatin1Char('/'))) address.chop(1);
    if (address.isEmpty() || QUrl(address).host().isEmpty() || m_asked.contains(address)) return;
    m_asked << address;
    ++m_looking;
    emit found();
    QNetworkReply* r = m_net->get(request(address, q("/System/Info/Public"), {}, false, 5000));
    connect(r, &QNetworkReply::finished, this, [this, r, address] {
        r->deleteLater();
        --m_looking;
        const Answer a = answerOf(r);
        const core::jelly::Info info = parseInfo(a.json().object());
        if (a.ok() && info.isJellyfin()) {
            bool known = false;                                    // the same server by another address
            for (const Server& s : std::as_const(m_found)) known = known || (!info.id.isEmpty() && s.id == info.id);
            if (!known) m_found << Server{address, info.name, info.version, info.id, info.wizardDone};
        } else {
            m_asked.remove(address);                               // it may be started later
        }
        emit found();
    });
}

void JellyfinClient::answers(const QString& address, std::function<void(bool)> then)
{
    QString at = address;
    while (at.endsWith(QLatin1Char('/'))) at.chop(1);
    QNetworkReply* r = m_net->get(request(at, q("/System/Info/Public"), {}, false, 10000));
    connect(r, &QNetworkReply::finished, this, [this, r, then] {
        r->deleteLater();
        const Answer a = answerOf(r);
        then(a.ok() && parseInfo(a.json().object()).isJellyfin());
    });
}

// ---------------------------------------------------------------------------------------------------------------
// The parts

void JellyfinClient::load(Part p)
{
    m_wanted << p;
    if (m_state == SignedOut || m_loading.contains(p)) return;
    m_loading << p;
    Query query;
    QString path = q(kPaths[p]);
    if (p == Info && !m_admin) path = q("/System/Info/Public");
    if (p == Sessions) query = {{q("activeWithinSeconds"), q("960")}};
    if (p == Views || p == Counts) query = {{q("userId"), m_userId}};
    if (p == Tasks) query = {{q("isHidden"), q("false")}};
    if (p == Activity) query = {{q("startIndex"), q("0")}, {q("limit"), QString::number(m_activityCount)}};
    // (The catalog: the server fetches it from its repositories first.)
    get(path, query, [this, p](const Answer& a) {
        m_loading.remove(p);
        take(p, a);
        emit changed(p);
    }, p == Packages ? 90000 : 20000);
}

void JellyfinClient::loadAgain()
{
    const QSet<int> all = m_wanted;
    for (const int p : all) load(Part(p));
}

void JellyfinClient::setActivityCount(int n)
{
    m_activityCount = n;
    load(Activity);
}

// What is wrong is said once, at the top of the page.
QString JellyfinClient::later() { return q("This comes as soon as Jellyfin answers."); }

void JellyfinClient::take(Part p, const Answer& a)
{
    if (!a.ok()) {
        // What was there stays; the page says what is wrong. An older server simply doesn't have these two.
        const bool old = a.status == 404 && (p == Backups || p == Storage);
        m_problems[p] = old ? q("This needs Jellyfin 10.11 or newer.") : a.status == 0 ? later() : a.error;
        return;
    }
    m_problems.remove(p);
    m_has << p;
    const QJsonDocument d = a.json();
    switch (p) {
    case Info: m_info = parseInfo(d.object()); break;
    case Sessions: m_sessions = parseSessions(d); break;
    case Counts:
        m_counts = parseCounts(d.object());
        countLibraries(true);
        break;
    case Views: m_views = parseItems(d).items; break;
    case Libraries:
        m_libraries = parseLibraries(d);
        countLibraries(false);
        break;
    case Tasks: m_tasks = parseTasks(d); break;
    case Activity:
        m_activity = parseEvents(d);
        m_activityTotal = qMax(int(m_activity.size()), d.object().value(QLatin1String("TotalRecordCount")).toInt());
        break;
    case Users: {
        m_users = parseUsers(d);
        for (const User& u : std::as_const(m_users))
            if (plainId(u.id) == plainId(m_userId)) m_admin = u.admin;
        break;
    }
    case Devices: m_devices = parseDevices(d); break;
    case Plugins: m_plugins = parsePlugins(d); break;
    case Packages: m_packages = parsePackages(d); break;
    case Repositories: m_repositories = parseRepositories(d); break;
    case Keys: m_keys = parseKeys(d); break;
    case Logs: m_logs = parseLogs(d); break;
    case Backups: m_backups = parseBackups(d); break;
    case Storage: m_storage = parseStorage(d); break;
    case Config:
    case Encoding:
    case Networking:
    case Branding: m_config[p] = d.object(); break;
    case PartCount: break;
    }
}

// The server counts all libraries of a kind together: where there are two, each is asked how much is in it.
void JellyfinClient::countLibraries(bool again)
{
    static const QHash<QString, QList<QPair<QString, int core::jelly::Counts::*>>> kinds = {
        {q("movies"), {{q("Movie"), &core::jelly::Counts::movies}}}, {q("tvshows"), {{q("Series"), &core::jelly::Counts::shows}, {q("Episode"), &core::jelly::Counts::episodes}}},
        {q("music"), {{q("MusicAlbum"), &core::jelly::Counts::albums}, {q("Audio"), &core::jelly::Counts::songs}}}, {q("books"), {{q("Book"), &core::jelly::Counts::books}}},
        {q("musicvideos"), {{q("MusicVideo"), &core::jelly::Counts::musicVideos}}}};
    QHash<QString, int> same;
    for (const Library& l : std::as_const(m_libraries)) ++same[l.kind];
    for (const Library& l : std::as_const(m_libraries)) {
        if (same.value(l.kind) < 2 || (!again && m_libraryCounts.contains(l.id))) continue;
        if (!m_libraryCounts.contains(l.id)) m_libraryCounts.insert(l.id, {});
        for (const auto& [type, number] : kinds.value(l.kind))
            get(q("/Items"), {{q("userId"), m_userId}, {q("parentId"), l.id}, {q("recursive"), q("true")}, {q("includeItemTypes"), type}, {q("limit"), q("0")}}, [this, id = l.id, number](const Answer& a) {
                if (!a.ok()) return;
                m_libraryCounts[id].*number = a.json().object().value(QLatin1String("TotalRecordCount")).toInt();
                emit changed(Counts);
            });
    }
}

QString JellyfinClient::countOf(const Library& l) const
{
    int same = 0;
    for (const Library& x : m_libraries) same += x.kind == l.kind ? 1 : 0;
    if (same < 2) return has(Counts) ? libraryCount(l, m_counts, 1) : QString();
    return m_libraryCounts.contains(l.id) ? libraryCount(l, m_libraryCounts.value(l.id), 1) : QString();
}

// ---------------------------------------------------------------------------------------------------------------
// Commands

void JellyfinClient::command(const QString& session, const QString& what, Done done)
{
    change("POST", QStringLiteral("/Sessions/%1/Playing/%2").arg(session, what), {}, {}, {}, [this, done](bool ok, const QString& text) {
        if (done) done(ok, text);
        // The device tells the server a moment later.
        QTimer::singleShot(m_sample ? 0 : 900, this, [this] { load(Sessions); });
    });
}

void JellyfinClient::say(const QString& session, const QString& text, Done done)
{
    change("POST", QStringLiteral("/Sessions/%1/Message").arg(session), {}, QJsonObject{{q("Header"), m_user}, {q("Text"), text}, {q("TimeoutMs"), 8000}}, {}, std::move(done));
}

void JellyfinClient::playOn(const QString& session, const QString& item, qint64 at, Done done)
{
    Query query{{q("playCommand"), q("PlayNow")}, {q("itemIds"), item}};
    if (at > 0) query << qMakePair(q("startPositionTicks"), QString::number(at));
    change("POST", QStringLiteral("/Sessions/%1/Playing").arg(session), query, {}, {}, [this, done](bool ok, const QString& text) {
        if (done) done(ok, text);
        QTimer::singleShot(m_sample ? 0 : 2500, this, [this] { load(Sessions); });
    });
}

void JellyfinClient::setPlayed(const QString& item, bool on, Done done) { change(on ? "POST" : "DELETE", q("/UserPlayedItems/") + item, {{q("userId"), m_userId}}, {}, {}, std::move(done)); }
void JellyfinClient::setFavorite(const QString& item, bool on, Done done) { change(on ? "POST" : "DELETE", q("/UserFavoriteItems/") + item, {{q("userId"), m_userId}}, {}, {}, std::move(done)); }
void JellyfinClient::restart(Done done)
{
    change("POST", q("/System/Restart"), {}, {}, {}, [this, done](bool ok, const QString& why) {
        if (done) done(ok, why);
        if (ok && !m_sample) setRestarting(true);
    });
}
void JellyfinClient::shutDown(Done done) { change("POST", q("/System/Shutdown"), {}, {}, {}, std::move(done)); }

QString JellyfinClient::pageAddress(const QString& item) const
{
    if (item.isEmpty()) return m_address + q("/web/");
    return m_address + QStringLiteral("/web/#/details?id=%1%2").arg(plainId(item), m_info.id.isEmpty() ? QString() : q("&serverId=") + m_info.id);
}

QString JellyfinClient::streamLike(const QString& url, const Item& i) const
{
    const bool sound = i.type == QLatin1String("Audio") || i.type == QLatin1String("AudioBook");
    const qsizetype token = url.indexOf(QLatin1String("&ApiKey="));
    return QStringLiteral("%1/%2/%3/stream?static=true%4").arg(m_address, sound ? q("Audio") : q("Videos"), plainId(i.id), token < 0 ? QString() : url.mid(token));
}

void JellyfinClient::streamAddress(const Item& i, std::function<void(const QString&)> then)
{
    const QString url = streamLike({}, i);
    if (m_sample) return then(url);
    // A player on this computer is given the address on its command line, where other programs can read it: with the
    // sign-in's token in it only if the server wants one.
    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::UserAgentHeader, q(APP_NAME "/" APP_VERSION));
    req.setRawHeader("Range", "bytes=0-0");
    req.setTransferTimeout(8000);
    QNetworkReply* r = m_net->get(req);
    connect(r, &QNetworkReply::metaDataChanged, r, [r] {
        if (r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200) r->abort();     // the whole file is coming: not that
    });
    connect(r, &QNetworkReply::finished, this, [this, r, url, then] {
        r->deleteLater();
        const int status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        then(status == 200 || status == 206 ? url : url + q("&ApiKey=") + m_token);
    });
}

// ---------------------------------------------------------------------------------------------------------------
// Pictures

// Jellyfin sends the best kind of those it is offered. Until 2026-12-30 WebP was always among them, and the finished program
// has no part that opens it: the posters stayed empty.
QByteArray JellyfinClient::pictureKinds()
{
    static const QByteArray kinds = (QImageReader::supportedImageFormats().contains("webp") ? "image/webp," : "") + QByteArray("image/jpeg,image/png");
    return kinds;
}

QPixmap JellyfinClient::picture(const Picture& p, QSize px)
{
    if (p.isNull() || px.isEmpty() || m_state == SignedOut) return {};
    const QString key = QStringLiteral("%1/%2/%3/%4x%5").arg(p.item, p.kind, p.tag).arg(px.width()).arg(px.height());
    if (const QPixmap* have = m_pictures.object(key)) return *have;
    if (m_missing.contains(key) || m_coming.contains(key)) return {};
    if (m_sample) {
        const QImage img = m_samplePictures ? m_samplePictures(p) : QImage();
        if (img.isNull()) return {};
        const QSize whole = img.size().scaled(px, Qt::KeepAspectRatioByExpanding);
        const QImage cut = img.scaled(whole, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).copy((whole.width() - px.width()) / 2, (whole.height() - px.height()) / 2, px.width(), px.height());
        auto* pm = new QPixmap(QPixmap::fromImage(cut));
        m_pictures.insert(key, pm, qMax(1, px.width() * px.height() / 256));
        return *pm;
    }
    m_queue.removeIf([&key](const auto& one) { return one.first == key; });
    m_queue.prepend({key, {p, px}});
    if (m_queue.size() > kPicturesWaiting) m_queue.resize(kPicturesWaiting);     // scrolled past long ago
    QTimer::singleShot(0, this, &JellyfinClient::nextPictures);
    return {};
}

void JellyfinClient::pictureFile(const Picture& p, std::function<void(const Answer&, const QByteArray&)> then)
{
    Answer a;
    if (m_sample || m_state == SignedOut) {
        if (const QImage img = m_sample && m_samplePictures ? m_samplePictures(p) : QImage(); !img.isNull()) {
            QBuffer b(&a.body);
            img.save(&b, "PNG");
            a.status = 200;
        } else {
            a.error = q("Sign in first.");
        }
        QTimer::singleShot(0, this, [then, a] { then(a, "image/png"); });
        return;
    }
    // Every kind of picture is taken: one that is asked for in a kind the file isn't would come changed into another one.
    QNetworkRequest req = request(m_address, QStringLiteral("/Items/%1/Images/%2").arg(p.item, p.kind), {{q("quality"), q("100")}, {q("tag"), p.tag}}, true, 60000);
    req.setRawHeader("Accept", "image/webp,image/jpeg,image/png,image/gif,image/svg+xml,*/*");
    QNetworkReply* r = m_net->get(req);
    connect(r, &QNetworkReply::finished, this, [this, r, then, round = m_round] {
        r->deleteLater();
        if (round != m_round) return;
        Answer b = answerOf(r);
        if (b.ok() && b.body.isEmpty()) b = Answer{0, {}, q("Jellyfin sent an empty picture.")};
        then(b, r->header(QNetworkRequest::ContentTypeHeader).toString().section(QLatin1Char(';'), 0, 0).trimmed().toLatin1());
    });
}

void JellyfinClient::sendPicture(const QString& item, const QString& kind, const QByteArray& type, const QByteArray& data, Done done)
{
    if (m_sample) return QTimer::singleShot(0, this, [done] { done(true, {}); });
    if (m_state == SignedOut) return QTimer::singleShot(0, this, [done] { done(false, q("Sign in first.")); });
    QNetworkRequest req = request(m_address, QStringLiteral("/Items/%1/Images/%2").arg(item, kind), {}, true, 120000);
    req.setHeader(QNetworkRequest::ContentTypeHeader, type);
    QNetworkReply* r = m_net->post(req, data.toBase64());          // (as text: that is how Jellyfin wants it)
    connect(r, &QNetworkReply::finished, this, [this, r, done, round = m_round] {
        r->deleteLater();
        const Answer a = answerOf(r);
        if (round != m_round) return done(false, q("You signed out meanwhile."));
        done(a.ok(), a.error);
    });
}

void JellyfinClient::nextPictures()
{
    while (m_coming.size() < kPicturesAtOnce && !m_queue.isEmpty()) {
        const auto [key, asked] = m_queue.takeFirst();
        m_coming << key;
        const QSize px = asked.px;
        QNetworkRequest req = request(m_address, QStringLiteral("/Items/%1/Images/%2").arg(asked.picture.item, asked.picture.kind),
                                      {{q("fillWidth"), QString::number(px.width())}, {q("fillHeight"), QString::number(px.height())}, {q("quality"), q("90")}, {q("tag"), asked.picture.tag}}, true, 20000);
        req.setRawHeader("Accept", pictureKinds());
        QNetworkReply* r = m_net->get(req);
        connect(r, &QNetworkReply::finished, this, [this, r, key, px, round = m_round] {
            r->deleteLater();
            if (round != m_round) return;
            const QByteArray data = r->error() == QNetworkReply::NoError ? r->readAll() : QByteArray();
            if (data.isEmpty()) {
                m_coming.remove(key);
                if (r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 0) m_missing << key;     // (not when the server is away)
                return nextPictures();
            }
            // Unpacked on another thread: a page of posters is a few megabytes of pictures.
            QPointer<JellyfinClient> self(this);
            QThreadPool::globalInstance()->start([self, data, key, px, round] {
                const QImage img = QImage::fromData(data);
                QMetaObject::invokeMethod(qApp, [self, img, key, px, round] {
                    if (!self || round != self->m_round) return;
                    self->m_coming.remove(key);
                    if (img.isNull()) self->m_missing << key;
                    else self->m_pictures.insert(key, new QPixmap(QPixmap::fromImage(img)), qMax(1, img.width() * img.height() / 256));
                    self->nextPictures();
                    emit self->pictureReady();
                }, Qt::QueuedConnection);
            });
        });
    }
}

// ---------------------------------------------------------------------------------------------------------------

void JellyfinClient::showFoundSample(const QList<Server>& l)
{
    m_awake = true;
    m_found = l;
    emit found();
}

void JellyfinClient::showSample(const Server& server, const QString& user, std::function<QByteArray(const QString&, const Query&)> answers, std::function<QImage(const Picture&)> pictures)
{
    m_awake = true;
    m_sample = std::move(answers);
    m_samplePictures = std::move(pictures);
    m_address = server.address;
    m_info.name = server.name;
    m_info.version = server.version;
    m_info.id = server.id;
    m_user = user;
    m_userId = q("sam");
    m_admin = true;
    setState(Ready);
    load(Info);
}
