#include "QbtClient.h"

#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QHostInfo>
#include <QHttpMultiPart>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkCookieJar>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QUrlQuery>

QbtClient::QbtClient(QObject* parent) : TorrentEngine(parent), m_net(new QNetworkAccessManager(this))
{
    m_net->setCookieJar(new QNetworkCookieJar(m_net));   // the SID cookie of the sign-in
}

void QbtClient::setServer(const QString& url, const QString& user, const QString& password)
{
    QString u = url.trimmed();
    if (!u.contains(QLatin1String("://"))) u.prepend(QStringLiteral("http://"));
    while (u.endsWith(QLatin1Char('/'))) u.chop(1);
    m_base = QUrl(u);
    m_user = user;
    m_password = password;
    m_signedIn = false;
    // Without the old session: qBittorrent accepts any password from a client that is signed in already.
    m_net->setCookieJar(new QNetworkCookieJar(m_net));
}

static QNetworkRequest request(const QUrl& base, const QString& path)
{
    QUrl url = base;
    // "...?id=12": the part after ? is the query (in the path it was sent as %3F, and qBittorrent didn't know it).
    const qsizetype q = path.indexOf(QLatin1Char('?'));
    url.setPath(base.path() + (q < 0 ? path : path.left(q)));
    if (q >= 0) url.setQuery(path.mid(q + 1));
    QNetworkRequest r(url);
    r.setTransferTimeout(15000);
    // qBittorrent checks these against its own address (CSRF protection).
    r.setRawHeader("Referer", base.toString().toUtf8());
    r.setRawHeader("Origin", base.toString().toUtf8());
    return r;
}

QNetworkReply* QbtClient::get(const QString& path) { return m_net->get(request(m_base, path)); }

QNetworkReply* QbtClient::post(const QString& path, const QList<QPair<QString, QString>>& form)
{
    QUrlQuery q;
    for (const auto& [k, v] : form) q.addQueryItem(k, QString::fromUtf8(QUrl::toPercentEncoding(v)));
    QNetworkRequest r = request(m_base, path);
    r.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
    return m_net->post(r, q.toString(QUrl::FullyEncoded).toUtf8());
}

QString QbtClient::httpError(QNetworkReply* r)
{
    const int status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (r->error() == QNetworkReply::ConnectionRefusedError || r->error() == QNetworkReply::HostNotFoundError)
        return QStringLiteral("qBittorrent's Web UI doesn't answer at this address. In qBittorrent: Tools, Options, Web UI, "
                              "tick Web User Interface.");
    if (status < 400) return r->errorString();
    // qBittorrent gives its reason as plain text, or only the status' own name ("Conflict"); a page is someone else's.
    const QString text = QString::fromUtf8(r->readAll()).trimmed();
    const QString name = r->attribute(QNetworkRequest::HttpReasonPhraseAttribute).toString();
    if (!text.isEmpty() && text.size() <= 300 && !text.startsWith(QLatin1Char('<')) && text.compare(name, Qt::CaseInsensitive) != 0)
        return QStringLiteral("%1 (HTTP %2)").arg(text).arg(status);
    if (status == 401 || status == 403) return QStringLiteral("qBittorrent refused the request (HTTP %1).").arg(status);
    return QStringLiteral("qBittorrent answered HTTP %1.").arg(status);
}

void QbtClient::note(const QNetworkReply* r)
{
    switch (r->error()) {
    case QNetworkReply::ConnectionRefusedError:
    case QNetworkReply::HostNotFoundError:
    case QNetworkReply::TimeoutError:
    case QNetworkReply::OperationCanceledError:            // (the time limit)
    case QNetworkReply::UnknownNetworkError: m_unreachable = true; break;
    default: m_unreachable = false;
    }
}

bool QbtClient::isHere(const QString& url)
{
    const QString host = QUrl::fromUserInput(url.trimmed()).host();
    if (host.compare(QLatin1String("localhost"), Qt::CaseInsensitive) == 0 || host.compare(QHostInfo::localHostName(), Qt::CaseInsensitive) == 0) return true;
    const QHostAddress at(host);
    return !at.isNull() && (at.isLoopback() || QNetworkInterface::allAddresses().contains(at));
}

void QbtClient::answers(std::function<void(bool)> done)
{
    QNetworkRequest ask = request(m_base, QStringLiteral("/api/v2/app/version"));
    ask.setTransferTimeout(4000);
    QNetworkReply* r = m_net->get(ask);
    connect(r, &QNetworkReply::finished, this, [r, done] {
        r->deleteLater();
        done(r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() > 0);   // (403: it wants a sign-in, so it's there)
    });
}

void QbtClient::finish(QNetworkReply* r, std::function<void(bool, QString, QByteArray)> done, bool retried,
                       std::function<QNetworkReply*()> again)
{
    connect(r, &QNetworkReply::finished, this, [this, r, done, retried, again] {
        r->deleteLater();
        const int status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 403 && !retried && again) {   // the session ran out: sign in again, once
            signIn([this, done, again](bool ok, const QString& error) {
                if (!ok) {
                    done(false, error, {});
                    return;
                }
                finish(again(), done, true, again);
            });
            return;
        }
        m_status = status;
        note(r);
        if (r->error() != QNetworkReply::NoError) {
            done(false, httpError(r), {});
            return;
        }
        done(true, QString(), r->readAll());
    });
}

void QbtClient::signIn(std::function<void(bool, QString)> done)
{
    QNetworkReply* r = post(QStringLiteral("/api/v2/auth/login"), {{QStringLiteral("username"), m_user}, {QStringLiteral("password"), m_password}});
    connect(r, &QNetworkReply::finished, this, [this, r, done] {
        r->deleteLater();
        const int status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = r->error() == QNetworkReply::NoError ? r->readAll().trimmed() : QByteArray();
        note(r);
        // qBittorrent up to 5.1 answers 200 with "Ok." or "Fails."; from 5.2 on it is 204 without a text, or 401.
        if (status == 401 || (status == 200 && body.startsWith("Fails"))) {
            done(false, QStringLiteral("qBittorrent refused the user name or password."));
            return;
        }
        if (status == 403) {
            done(false, QStringLiteral("qBittorrent blocked this computer for a while after too many failed sign-ins (an hour, unless "
                                       "you changed it). Starting qBittorrent again lifts the block."));
            return;
        }
        const bool redirected = status >= 300 && status < 400;
        if (r->error() != QNetworkReply::NoError && status != 404 && status != 405) {
            done(false, httpError(r));
            return;
        }
        if (redirected || r->error() != QNetworkReply::NoError || (status == 200 && !body.isEmpty() && !body.startsWith("Ok"))) {
            done(false, QStringLiteral("Another program answers at this address, not qBittorrent's Web UI. Check the port in qBittorrent: "
                                       "Tools, Options, Web UI."));
            return;
        }
        finish(get(QStringLiteral("/api/v2/app/version")), [this, done](bool ok, const QString& error, const QByteArray& v) {
            if (!ok) {
                done(false, error);
                return;
            }
            m_version = QString::fromUtf8(v).trimmed();
            m_signedIn = true;
            done(true, QString());
        }, true, {});
    });
}

void QbtClient::torrents(std::function<void(bool, QList<core::QbtTorrent>, QString)> done)
{
    auto again = [this] { return get(QStringLiteral("/api/v2/torrents/info")); };
    finish(again(), [done](bool ok, const QString& error, const QByteArray& body) {
        done(ok, ok ? core::parseQbtTorrents(body) : QList<core::QbtTorrent>(), error);
    }, false, again);
}

void QbtClient::pause(const QStringList& hashes, std::function<void(bool, QString)> done)
{
    const QString path = core::qbtMajorVersion(m_version) >= 5 ? QStringLiteral("/api/v2/torrents/stop") : QStringLiteral("/api/v2/torrents/pause");
    const QString h = hashes.join(QLatin1Char('|'));
    auto again = [this, path, h] { return post(path, {{QStringLiteral("hashes"), h}}); };
    finish(again(), [done](bool ok, const QString& e, const QByteArray&) { done(ok, e); }, false, again);
}

void QbtClient::resume(const QStringList& hashes, std::function<void(bool, QString)> done)
{
    const QString path = core::qbtMajorVersion(m_version) >= 5 ? QStringLiteral("/api/v2/torrents/start") : QStringLiteral("/api/v2/torrents/resume");
    const QString h = hashes.join(QLatin1Char('|'));
    auto again = [this, path, h] { return post(path, {{QStringLiteral("hashes"), h}}); };
    finish(again(), [done](bool ok, const QString& e, const QByteArray&) { done(ok, e); }, false, again);
}

void QbtClient::remove(const QStringList& hashes, bool deleteFiles, std::function<void(bool, QString)> done)
{
    const QString h = hashes.join(QLatin1Char('|'));
    auto again = [this, h, deleteFiles] {
        return post(QStringLiteral("/api/v2/torrents/delete"),
                    {{QStringLiteral("hashes"), h}, {QStringLiteral("deleteFiles"), deleteFiles ? QStringLiteral("true") : QStringLiteral("false")}});
    };
    finish(again(), [done](bool ok, const QString& e, const QByteArray&) { done(ok, e); }, false, again);
}

// What qBittorrent said to a new torrent. Up to 5.1: 200 with "Ok." or "Fails."; from 5.2 on: 200 or 202 with the
// counts as JSON, 409 when it took none (its reason isn't given: the torrent is there already), 415 for a bad file.
void QbtClient::added(bool ok, const QString& error, const QByteArray& body, const std::function<void(bool, QString)>& done) const
{
    if (ok && body.trimmed().startsWith("Fails")) {
        done(false, QStringLiteral("qBittorrent didn't take it: not a torrent, or it has it already."));
    } else if (ok) {
        const int pending = QJsonDocument::fromJson(body).object().value(QLatin1String("pending_count")).toInt();
        done(true, pending > 0 ? QStringLiteral("qBittorrent is getting its .torrent file; it shows in the list after that.") : QString());
    } else if (m_status == 409) {
        done(false, QStringLiteral("qBittorrent didn't take it: most likely it has this torrent already."));
    } else if (m_status == 415) {
        done(false, QStringLiteral("That isn't a valid .torrent file."));
    } else {
        done(false, error);
    }
}

void QbtClient::addUrls(const QStringList& urls, const QString& savePath, std::function<void(bool, QString)> done)
{
    addLinks(urls, QString(), savePath, std::move(done));
}

void QbtClient::addSearchResult(const core::search::Result& result, const QString& savePath, std::function<void(bool, QString)> done)
{
    // Some sites' results link to a page, and only the plugin that found it knows how to get the .torrent file.
    const bool magnet = result.link.startsWith(QLatin1String("magnet:"), Qt::CaseInsensitive);
    addLinks({result.link}, magnet ? QString() : result.plugin, savePath, std::move(done));
}

void QbtClient::addLinks(const QStringList& urls, const QString& plugin, const QString& savePath, std::function<void(bool, QString)> done)
{
    auto again = [this, urls, plugin, savePath] {
        QList<QPair<QString, QString>> form{{QStringLiteral("urls"), urls.join(QLatin1Char('\n'))}};
        if (!savePath.isEmpty()) form << QPair<QString, QString>{QStringLiteral("savepath"), savePath};
        if (!plugin.isEmpty()) form << QPair<QString, QString>{QStringLiteral("downloader"), plugin};   // from 5.2 on; older ones skip it
        return post(QStringLiteral("/api/v2/torrents/add"), form);
    };
    finish(again(), [this, done](bool ok, const QString& e, const QByteArray& body) { added(ok, e, body, done); }, false, again);
}

void QbtClient::addFile(const QString& torrentFile, const QString& savePath, std::function<void(bool, QString)> done)
{
    auto again = [this, torrentFile, savePath]() -> QNetworkReply* {
        auto* multi = new QHttpMultiPart(QHttpMultiPart::FormDataType);
        QHttpPart file;
        file.setHeader(QNetworkRequest::ContentDispositionHeader,
                       QStringLiteral("form-data; name=\"torrents\"; filename=\"%1\"").arg(QFileInfo(torrentFile).fileName()));
        file.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-bittorrent"));
        QFile f(torrentFile);
        if (f.open(QIODevice::ReadOnly)) file.setBody(f.readAll());
        multi->append(file);
        if (!savePath.isEmpty()) {
            QHttpPart sp;
            sp.setHeader(QNetworkRequest::ContentDispositionHeader, QStringLiteral("form-data; name=\"savepath\""));
            sp.setBody(savePath.toUtf8());
            multi->append(sp);
        }
        QNetworkReply* r = m_net->post(request(m_base, QStringLiteral("/api/v2/torrents/add")), multi);
        multi->setParent(r);
        return r;
    };
    finish(again(), [this, done](bool ok, const QString& e, const QByteArray& body) { added(ok, e, body, done); }, false, again);
}

void QbtClient::filesGo(std::function<void(FilesGo)> done)
{
    if (const int v = core::qbtMajorVersion(m_version); v > 0 && v < 5) return done(FilesGo::ForGood);   // no such option yet
    auto again = [this] { return get(QStringLiteral("/api/v2/app/preferences")); };
    finish(again(), [done](bool ok, const QString&, const QByteArray& body) {
        const QString how = ok ? QJsonDocument::fromJson(body).object().value(QStringLiteral("torrent_content_remove_option")).toString() : QString();
        done(how == QLatin1String("MoveToTrash") ? FilesGo::Bin : how == QLatin1String("Delete") ? FilesGo::ForGood : FilesGo::Unknown);
    }, false, again);
}

void QbtClient::defaultSavePath(std::function<void(QString)> done)
{
    auto again = [this] { return get(QStringLiteral("/api/v2/app/defaultSavePath")); };
    finish(again(), [done](bool ok, const QString&, const QByteArray& body) { done(ok ? QString::fromUtf8(body).trimmed() : QString()); }, false, again);
}

void QbtClient::freeSpace(std::function<void(qint64)> done)
{
    auto again = [this] { return get(QStringLiteral("/api/v2/sync/maindata")); };
    finish(again(), [done](bool ok, const QString&, const QByteArray& body) {
        const QJsonValue free = QJsonDocument::fromJson(ok ? body : QByteArray()).object().value(QLatin1String("server_state")).toObject().value(QLatin1String("free_space_on_disk"));
        done(free.isDouble() && free.toDouble() > 0 ? free.toInteger() : -1);
    }, false, again);
}

void QbtClient::searchPlugins(std::function<void(bool, QList<core::search::Plugin>, QString)> done)
{
    auto again = [this] { return get(QStringLiteral("/api/v2/search/plugins")); };
    finish(again(), [done](bool ok, const QString& error, const QByteArray& body) {
        done(ok, ok ? core::search::parseQbtPlugins(body) : QList<core::search::Plugin>(), error);
    }, false, again);
}

void QbtClient::searchStart(const QString& pattern, const QString& category, const QString& plugins, std::function<void(bool, int, QString)> done)
{
    const QList<QPair<QString, QString>> form = {{QStringLiteral("pattern"), pattern}, {QStringLiteral("category"), category},
                                                 {QStringLiteral("plugins"), plugins}};
    auto again = [this, form] { return post(QStringLiteral("/api/v2/search/start"), form); };
    finish(again(), [this, done](bool ok, const QString& error, const QByteArray& body) {
        if (!ok) {
            // 409 with a reason: too many searches at once, or no Python for them.
            done(false, -1, m_status == 409 && error.startsWith(QLatin1String("qBittorrent answered"))
                                ? QStringLiteral("qBittorrent is running too many searches: stop one first.") : error);
            return;
        }
        const int id = QJsonDocument::fromJson(body).object().value(QLatin1String("id")).toInt(-1);
        done(id >= 0, id, id >= 0 ? QString() : QStringLiteral("qBittorrent didn't start the search (is Python installed for its search?)."));
    }, false, again);
}

void QbtClient::searchResults(int id, int offset, std::function<void(bool, QList<core::search::Result>, bool, int, QString)> done)
{
    auto again = [this, id, offset] {
        return get(QStringLiteral("/api/v2/search/results?id=%1&limit=500&offset=%2").arg(id).arg(offset));
    };
    finish(again(), [done](bool ok, const QString& error, const QByteArray& body) {
        bool running = false;
        int total = 0;
        const QList<core::search::Result> r = ok ? core::search::parseQbtResults(body, &running, &total) : QList<core::search::Result>();
        done(ok, r, running, total, error);
    }, false, again);
}

void QbtClient::searchStop(int id)
{
    finish(post(QStringLiteral("/api/v2/search/stop"), {{QStringLiteral("id"), QString::number(id)}}), [](bool, const QString&, const QByteArray&) {}, true, {});
}
