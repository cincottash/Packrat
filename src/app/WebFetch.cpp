#include "WebFetch.h"

#include "NetAdapters.h"
#include "core/Feed.h"

#include <QHostAddress>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>

#include <algorithm>
#include <utility>

namespace {

QString hostOf(const QUrl& u) { return u.host().isEmpty() ? QStringLiteral("The server") : u.host(); }

QDateTime patience(const QByteArray& header)                 // Retry-After: seconds, or a date
{
    if (header.isEmpty()) return {};
    bool number = false;
    const int s = header.trimmed().toInt(&number);
    const QDateTime now = QDateTime::currentDateTime();
    QDateTime t = number ? now.addSecs(s) : core::feed::dateOf(QString::fromLatin1(header));
    if (!t.isValid() || t <= now) return {};
    return qMin(t, now.addDays(1));
}

}  // namespace

WebFetch::WebFetch(QObject* parent) : QObject(parent), m_net(new QNetworkAccessManager(this))
{
    m_watch.setInterval(1000);
    connect(&m_watch, &QTimer::timeout, this, &WebFetch::watch);
}

QString WebFetch::vpnProblem()
{
    const QList<netadapters::Adapter> all = netadapters::list();
    const netadapters::Adapter* vpn = netadapters::connectedVpn(all);
    if (!vpn) return QStringLiteral("The VPN isn't connected.");
    const QStringList from = netadapters::outgoingAddresses();
    if (from.isEmpty() || !std::all_of(from.cbegin(), from.cend(), [vpn](const QString& a) { return vpn->addresses.contains(a); }))
        return QStringLiteral("Web requests don't go through the VPN on this PC (split tunneling?).");
    return {};
}

bool WebFetch::isAtHome(const QUrl& u)
{
    const QString host = u.host().toLower();
    QHostAddress a(host);
    if (a.isNull()) return host == QLatin1String("localhost") || !host.contains(QLatin1Char('.')) || host.endsWith(QLatin1String(".local")) || host.endsWith(QLatin1String(".lan"))
                           || host.endsWith(QLatin1String(".localhost")) || host.endsWith(QLatin1String(".internal")) || host.endsWith(QLatin1String(".home.arpa"));
    bool v4 = false;
    if (const quint32 n = a.toIPv4Address(&v4); v4) a = QHostAddress(n);          // ("::ffff:192.168.1.1" too)
    return a.isLoopback() || a.isPrivateUse() || a.isLinkLocal() || a.isUniqueLocalUnicast() || a == QHostAddress(QHostAddress::AnyIPv4) || a == QHostAddress(QHostAddress::AnyIPv6);
}

void WebFetch::get(const Want& want, Then then)
{
    const int id = ++m_last;
    One o;
    o.want = want;
    o.then = std::move(then);
    o.at = QUrl(want.address);
    o.time = new QTimer(this);
    o.time->setSingleShot(true);
    connect(o.time, &QTimer::timeout, this, [this, id] {
        Got g;
        g.trouble = QStringLiteral("No answer");
        g.problem = QStringLiteral("%1 doesn't answer.").arg(hostOf(m_all.value(id).at));
        end(id, g);
    });
    o.time->start(kMostTime);
    m_all.insert(id, o);
    QTimer::singleShot(0, this, [this, id] { next(id); });
    if (want.onlyVpn && !m_watch.isActive()) m_watch.start();
}

void WebFetch::stop()
{
    const QHash<int, One> all = std::exchange(m_all, {});
    for (const One& o : all) {
        delete o.time;
        if (!o.reply) continue;
        o.reply->disconnect(this);
        o.reply->abort();
        o.reply->deleteLater();
    }
    m_watch.stop();
}

void WebFetch::next(int id)
{
    const auto it = m_all.find(id);
    if (it == m_all.end()) return;
    Got g;
    if (it->want.onlyVpn)
        if (const QString why = vpnProblem(); !why.isEmpty()) {
            g.waits = true;
            g.problem = why;
            g.trouble = QStringLiteral("No VPN");
            return end(id, g);
        }
    if (it->at.scheme() != QLatin1String("http") && it->at.scheme() != QLatin1String("https")) {
        g.gone = true;
        g.trouble = QStringLiteral("Not there");
        g.problem = QStringLiteral("This isn't the address of something on the web.");
        return end(id, g);
    }
    if (!it->want.atHome && isAtHome(it->at)) {
        g.gone = true;
        g.trouble = QStringLiteral("Not followed");
        g.problem = QStringLiteral("The address leads into your own network, and a feed on the web has nothing to ask for there.");
        return end(id, g);
    }
    QNetworkRequest req(it->at);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral(APP_NAME "/" APP_VERSION));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    req.setTransferTimeout(20000);
    if (!it->want.accept.isEmpty()) req.setRawHeader("Accept", it->want.accept.toUtf8());
    if (!it->want.etag.isEmpty()) req.setRawHeader("If-None-Match", it->want.etag.toUtf8());
    if (!it->want.modified.isEmpty()) req.setRawHeader("If-Modified-Since", it->want.modified.toUtf8());
    it->body.clear();
    QNetworkReply* r = m_net->get(req);
    it->reply = r;
    connect(r, &QNetworkReply::readyRead, this, [this, id, r] {
        const auto one = m_all.find(id);
        if (one == m_all.end() || one->reply != r) return;
        one->body += r->read(one->want.most + 1 - one->body.size());
        if (one->body.size() <= one->want.most) return;
        Got g;
        g.gone = true;
        g.trouble = QStringLiteral("Too large");
        g.problem = QStringLiteral("What %1 sends is larger than %2 MB, so it isn't taken.").arg(hostOf(one->at)).arg(one->want.most / (1024 * 1024));
        end(id, g);
    });
    connect(r, &QNetworkReply::finished, this, [this, id, r] {
        if (const auto one = m_all.constFind(id); one != m_all.cend() && one->reply == r) finished(id);
    });
}

void WebFetch::finished(int id)
{
    One& o = m_all[id];
    QNetworkReply* r = o.reply;
    o.reply = nullptr;
    r->deleteLater();
    const int status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QString host = hostOf(o.at);
    Got g;
    g.from = o.at;
    const auto say = [&](const QString& trouble, const QString& problem, bool gone = false) {
        g.trouble = trouble;
        g.problem = core::feed::hide(problem);
        g.gone = gone;
        end(id, g);
    };
    if (const QUrl to = r->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl(); status >= 300 && status < 400 && status != 304 && !to.isEmpty()) {
        const QUrl target = o.at.resolved(to);
        if (target.scheme() == QLatin1String("magnet")) {
            g.ok = true;
            g.magnet = target.toString(QUrl::FullyEncoded);
            return end(id, g);
        }
        if (++o.hops > kRedirects) return say(QStringLiteral("No answer"), QStringLiteral("%1 sends from one address to the next and never answers.").arg(host));
        if (o.at.scheme() == QLatin1String("https") && target.scheme() != QLatin1String("https"))
            return say(QStringLiteral("Not safe"), QStringLiteral("%1 leads from a safe connection to an open one, and that isn't followed.").arg(host), true);
        // An address with a name and a password in it: they are that server's, and stay there.
        o.at = target;
        o.want.etag.clear();
        o.want.modified.clear();
        return next(id);
    }
    if (status == 304) {
        g.ok = g.unchanged = true;
        return end(id, g);
    }
    if (status == 429 || status == 503) {
        g.notBefore = patience(r->rawHeader("Retry-After"));
        return say(QStringLiteral("Asked to wait"), QStringLiteral("%1 asks for some patience: it is busy, or was asked too often.").arg(host));
    }
    if (status == 401 || status == 403 || status == 407)
        return say(QStringLiteral("Refused"), QStringLiteral("%1 refuses: the key in the address may not be valid any more, or it needs signing in.").arg(host), true);
    if (status == 404 || status == 410) return say(QStringLiteral("Not there"), QStringLiteral("There is nothing at this address on %1 any more.").arg(host), true);
    if (status >= 500) return say(QStringLiteral("No answer"), QStringLiteral("%1 has trouble of its own (error %2).").arg(host).arg(status));
    if (status >= 400) return say(QStringLiteral("Refused"), QStringLiteral("%1 doesn't give it (error %2).").arg(host).arg(status), true);
    switch (r->error()) {
    case QNetworkReply::NoError: break;
    case QNetworkReply::HostNotFoundError: return say(QStringLiteral("Not found"), QStringLiteral("%1 wasn't found. Look at the address, and whether this PC is on the internet.").arg(host));
    case QNetworkReply::ConnectionRefusedError:
    case QNetworkReply::RemoteHostClosedError:
    case QNetworkReply::OperationCanceledError:   // (it took too long)
    case QNetworkReply::TimeoutError: return say(QStringLiteral("No answer"), QStringLiteral("%1 doesn't answer.").arg(host));
    case QNetworkReply::SslHandshakeFailedError: return say(QStringLiteral("Not safe"), QStringLiteral("The connection to %1 isn't safe: its certificate isn't valid.").arg(host));
    default: return say(QStringLiteral("No answer"), QStringLiteral("%1 didn't answer as it should: %2").arg(host, r->errorString()));
    }
    o.body += r->read(o.want.most + 1 - o.body.size());
    if (o.body.size() > o.want.most) return say(QStringLiteral("Too large"), QStringLiteral("What %1 sends is larger than %2 MB, so it isn't taken.").arg(host).arg(o.want.most / (1024 * 1024)), true);
    g.ok = true;
    g.body = o.body;
    g.etag = QString::fromLatin1(r->rawHeader("ETag"));
    g.modified = QString::fromLatin1(r->rawHeader("Last-Modified"));
    end(id, g);
}

void WebFetch::end(int id, const Got& got)
{
    const auto it = m_all.find(id);
    if (it == m_all.end()) return;
    const One o = *it;
    m_all.erase(it);
    o.time->deleteLater();
    if (o.reply) {
        o.reply->disconnect(this);
        o.reply->abort();
        o.reply->deleteLater();
    }
    if (std::none_of(m_all.cbegin(), m_all.cend(), [](const One& x) { return x.want.onlyVpn; })) m_watch.stop();
    if (o.then) o.then(got);
}

void WebFetch::watch()
{
    const QString why = vpnProblem();
    if (why.isEmpty()) return;
    Got g;
    g.waits = true;
    g.problem = why;
    g.trouble = QStringLiteral("No VPN");
    QList<int> cut;
    for (auto it = m_all.cbegin(); it != m_all.cend(); ++it)
        if (it->want.onlyVpn) cut << it.key();
    for (const int id : std::as_const(cut)) end(id, g);
}
