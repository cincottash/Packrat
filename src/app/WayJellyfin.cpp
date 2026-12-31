#include "WayJellyfin.h"

#include "Net.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSet>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <memory>
#include <utility>

namespace {
QString q(const char* s) { return QString::fromUtf8(s); }
constexpr int kMostSearches = 12;                    // in one round

QStringList parts(const QString& path) { return QString(path).replace(QLatin1Char('\\'), QLatin1Char('/')).split(QLatin1Char('/'), Qt::SkipEmptyParts); }

// The words of a title that are sure to be the same in Jellyfin: "3-10 to Yuma" was "3:10 to Yuma" before it was a file's name.
QString searchWords(QString title)
{
    title.remove(QRegularExpression(QStringLiteral("\\s*\\(\\d{4}\\)$")));
    QString best;
    for (const QString& p : title.split(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}\\s]+"), QRegularExpression::UseUnicodePropertiesOption), Qt::SkipEmptyParts))
        if (p.trimmed().size() > best.size()) best = p.trimmed();
    return best.isEmpty() ? title : best;
}

int numberIn(const QString& folder)                  // "Season 01" -> 1
{
    static const QRegularExpression re(QStringLiteral("(\\d+)$"));
    const auto m = re.match(folder);
    return m.hasMatch() ? m.captured(1).toInt() : -1;
}
}  // namespace

struct WayJellyfin::Search {
    QList<Wanted> left;
    Answer a;
    std::function<void(const Answer&)> done;
    int searches = 0;
    QSet<QString> tried;                             // looked for by its title
};

WayJellyfin::WayJellyfin(Settings& s, QObject* parent) : QObject(parent), m_s(s), m_net(new QNetworkAccessManager(this)) {}

void WayJellyfin::setClient(JellyfinClient* c)
{
    m_client = c;
    if (!c) return;
    connect(c, &JellyfinClient::stateChanged, this, &WayJellyfin::changed);
    connect(c, &JellyfinClient::changed, this, [this](int part) {
        if (part != JellyfinClient::Libraries && part != JellyfinClient::Counts) return;
        if (part == JellyfinClient::Libraries) {
            const auto& l = m_client->libraries();
            const bool now = std::any_of(l.cbegin(), l.cend(), [](const core::jelly::Library& x) { return x.progress >= 0; });
            const bool ended = m_scanned && !now;
            m_scanned = now;
            if (!ended) return;
        }
        emit libraryChanged();
    });
}

void WayJellyfin::wake()
{
    if (m_client) m_client->wake();
}

bool WayJellyfin::withKey() const
{
    if (m_client && m_client->isSignedIn()) return false;
    if (!m_keyFixed && (!m_keyAt.isValid() || m_keyAt.elapsed() > 5000)) {   // (one given in Settings meanwhile counts)
        m_keyAt.start();
        m_key = secrets::load();
    }
    return !m_key.isEmpty() && !m_s.jellyfinUrl.trimmed().isEmpty();
}

QString WayJellyfin::pageOf(const QString& item) const
{
    if (item.isEmpty()) return {};
    if (!withKey()) return m_client && m_client->isSignedIn() ? m_client->pageAddress(item) : QString();
    return base() + q("/web/#/details?id=") + QString(item).remove(QLatin1Char('-'));
}

QString WayJellyfin::base() const
{
    QString s = m_s.jellyfinUrl.trimmed();
    while (s.endsWith(QLatin1Char('/'))) s.chop(1);
    if (!s.contains(QLatin1String("://"))) s.prepend(QLatin1String("http://"));
    return s;
}

QString WayJellyfin::missing(bool scan) const
{
    if (withKey()) return {};
    if (!m_client || !m_client->isSignedIn()) return q("Sign in on the Jellyfin page first, or give an API key in Settings > Jellyfin.");
    if (scan && m_client->state() == JellyfinClient::Ready && !m_client->isAdmin()) return q("Only an administrator of Jellyfin can let it look for new files. Sign in as one on the Jellyfin page.");
    return {};
}

QString WayJellyfin::problem(bool scan) const
{
    if (const QString m = missing(scan); !m.isEmpty()) return m;
    if (withKey()) return m_keyAway ? m_keyWhy : QString();
    if (m_client->isRestarting()) return q("Jellyfin is restarting.");
    switch (m_client->state()) {
    case JellyfinClient::Ready: return {};
    case JellyfinClient::Asking: return q("Packrat is signing in to Jellyfin.");
    default: return q("Jellyfin doesn't answer.");
    }
}

void WayJellyfin::ask(const QByteArray& verb, const QString& path, const Query& query, Then then)
{
    if (!withKey()) {
        if (!m_client) return then({});
        return m_client->send(verb, path, query, {}, std::move(then), 60000);
    }
    QUrl url(base() + path);
    QUrlQuery uq;
    for (const auto& [k, v] : query) uq.addQueryItem(k, QString::fromLatin1(QUrl::toPercentEncoding(v)));
    url.setQuery(uq);
    QNetworkRequest r(url);
    r.setRawHeader("Authorization", "MediaBrowser Token=\"" + m_key.toUtf8() + '"');
    r.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    r.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);   // the key goes nowhere else
    r.setTransferTimeout(60000);
    QNetworkReply* reply = verb == "GET" ? m_net->get(r) : m_net->post(r, QByteArray());
    connect(reply, &QNetworkReply::finished, this, [this, reply, then] {
        reply->deleteLater();
        JellyfinClient::Answer a;
        a.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        a.body = reply->readAll();
        if (a.status == 401 || a.status == 403) a.error = q("Jellyfin refused the API key from Settings > Jellyfin.");
        else if (a.status == 0) a.error = q("Jellyfin doesn't answer.");
        else if (!a.ok()) a.error = QStringLiteral("Jellyfin answered with an error (HTTP %1).").arg(a.status);
        const bool away = !a.ok();
        if (away != m_keyAway || a.error != m_keyWhy) {
            m_keyAway = away && (a.status == 0 || a.status == 401 || a.status == 403);
            m_keyWhy = a.error;
            if (m_keyAway) QTimer::singleShot(60000, this, [this] {      // tried again
                m_keyAway = false;
                emit changed();
            });
            emit changed();
        }
        then(a);
    });
}

// ---------------------------------------------------------------------------------------------------------------
// Looking for new files

// Jellyfin in a container knows the folders by other names: the more of the end is the same, the surer it is this one.
int WayJellyfin::likeness(const QJsonObject& library, const Wanted& w)
{
    QStringList to = parts(w.to.section(QLatin1Char(':'), 1).isEmpty() ? w.to : w.to.section(QLatin1Char(':'), 1));
    if (!to.isEmpty()) to.removeLast();
    int score = 0;
    for (const QJsonValue& f : library.value(q("Locations")).toArray()) {
        const QStringList lib = parts(f.toString());
        for (qsizetype at = 0; at < to.size(); ++at) {
            int n = 0;
            while (n < lib.size() && n <= at && lib.at(lib.size() - 1 - n) == to.at(at - n)) ++n;
            score = std::max(score, n);
        }
    }
    return score;
}

QStringList WayJellyfin::librariesFor(const QJsonArray& folders, const QList<Wanted>& l)
{
    QStringList ids;
    for (const Wanted& w : l) {
        int best = 0;
        QStringList mine;
        for (const QJsonValue& v : folders) {
            const QJsonObject o = v.toObject();
            const QString id = o.value(q("ItemId")).toString();
            if (id.isEmpty()) continue;
            const int score = likeness(o, w);
            if (score == 0 || score < best) continue;
            if (score > best) mine.clear();
            best = score;
            mine << id;
        }
        if (mine.isEmpty()) {
            const QString kind = w.target.startsWith(QLatin1String("TV/")) ? q("tvshows") : q("movies");
            for (const QJsonValue& v : folders)
                if (const QString k = v.toObject().value(q("CollectionType")).toString(); k == kind || k.isEmpty() || k == QLatin1String("mixed")) mine << v.toObject().value(q("ItemId")).toString();
        }
        if (mine.isEmpty()) return {};
        ids += mine;
    }
    ids.removeAll(QString());
    ids.removeDuplicates();
    return ids;
}

void WayJellyfin::scan(const QList<Wanted>& l, std::function<void(bool, const QString&)> done)
{
    ask("GET", q("/Library/VirtualFolders"), {}, [this, l, done](const JellyfinClient::Answer& a) {
        if (!a.ok()) return done(false, a.error);
        const QStringList ids = librariesFor(a.json().array(), l);
        if (ids.isEmpty()) {
            ask("POST", q("/Library/Refresh"), {}, [done](const JellyfinClient::Answer& b) { done(b.ok(), b.error); });
            return;
        }
        auto left = std::make_shared<int>(int(ids.size()));
        auto bad = std::make_shared<QString>();
        for (const QString& id : ids)
            ask("POST", QStringLiteral("/Items/%1/Refresh").arg(id),
                {{q("Recursive"), q("true")}, {q("metadataRefreshMode"), q("Default")}, {q("imageRefreshMode"), q("Default")}, {q("replaceAllMetadata"), q("false")}, {q("replaceAllImages"), q("false")}},
                [left, bad, done](const JellyfinClient::Answer& b) {
                    if (!b.ok() && bad->isEmpty()) *bad = b.error;
                    if (--*left == 0) done(bad->isEmpty(), *bad);
                });
    });
}

// ---------------------------------------------------------------------------------------------------------------
// Is it there?

// The folder and the file are enough for a film; an episode's show, season and file.
bool WayJellyfin::isFile(const QString& path, const QString& target)
{
    const QStringList a = parts(path), b = parts(target);
    const qsizetype n = std::min<qsizetype>(b.size() - 1, target.startsWith(QLatin1String("TV/")) ? 3 : 2);
    return n > 0 && a.size() >= n && a.mid(a.size() - n) == b.mid(b.size() - n);
}

namespace {
// Takes out of `left` what is among these items.
void takeFrom(const QJsonArray& items, QList<WayJellyfin::Wanted>& left, QHash<QString, WayJellyfin::Found>& found)
{
    for (const QJsonValue& v : items) {
        const QJsonObject o = v.toObject();
        const QString path = o.value(q("Path")).toString();
        if (path.isEmpty()) continue;
        for (qsizetype k = 0; k < left.size(); ++k) {
            if (!WayJellyfin::isFile(path, left.at(k).target)) continue;
            const bool poster = !o.value(q("ImageTags")).toObject().value(q("Primary")).toString().isEmpty() || !o.value(q("SeriesPrimaryImageTag")).toString().isEmpty();
            found.insert(left.at(k).key, {o.value(q("Id")).toString(), poster, !o.value(q("Overview")).toString().trimmed().isEmpty()});
            left.removeAt(k);
            break;
        }
    }
}
const char* const kFields = "Path,Overview";
}  // namespace

void WayJellyfin::find(const QList<Wanted>& l, std::function<void(const Answer&)> done)
{
    auto s = std::make_shared<Search>();
    s->left = l;
    s->done = std::move(done);
    s->a.answered = true;
    Query recent{{q("recursive"), q("true")}, {q("includeItemTypes"), q("Movie,Episode")}, {q("sortBy"), q("DateCreated")}, {q("sortOrder"), q("Descending")}, {q("limit"), q("200")}, {q("fields"), q(kFields)}};
    if (!withKey() && m_client) recent << qMakePair(q("userId"), m_client->userId());
    ask("GET", q("/Items"), recent, [this, s](const JellyfinClient::Answer& a) {
        if (!a.ok()) {
            s->a.answered = false;
            s->a.why = a.error;
            return s->done(s->a);
        }
        takeFrom(a.json().object().value(q("Items")).toArray(), s->left, s->a.found);
        next(s);
    });
}

// The rest by their titles, one after the other; then, for those that aren't there: does it look for them just now?
void WayJellyfin::next(std::shared_ptr<Search> s)
{
    const auto failed = [s](const JellyfinClient::Answer& a) {
        if (a.ok()) return false;
        s->a.answered = false;
        s->a.why = a.error;
        s->done(s->a);
        return true;
    };
    QList<Wanted> open;
    for (const Wanted& w : std::as_const(s->left))
        if (!s->tried.contains(w.key)) open << w;
    if (open.isEmpty() || s->searches >= kMostSearches) {
        for (const Wanted& w : std::as_const(open)) s->a.notAsked << w.key;
        if (s->left.isEmpty() || (m_client && !withKey() && !m_client->isAdmin())) return s->done(s->a);
        ask("GET", q("/Library/VirtualFolders"), {}, [s](const JellyfinClient::Answer& a) {
            for (const QJsonValue& v : a.json().array()) {
                const QJsonObject o = v.toObject();
                s->a.scanning = s->a.scanning || o.value(q("RefreshStatus")).toString() == QLatin1String("Active") || o.contains(q("RefreshProgress"));
            }
            const QJsonArray all = a.json().array();
            for (const Wanted& w : std::as_const(s->left))
                if (a.ok() && !w.to.isEmpty() && std::none_of(all.cbegin(), all.cend(), [&w](const QJsonValue& v) { return likeness(v.toObject(), w) > 0; })) s->a.nowhere << w.key;
            s->done(s->a);
        });
        return;
    }
    const Wanted w = open.first();
    const QString top = w.target.section(QLatin1Char('/'), 1, 1);
    const bool show = w.target.startsWith(QLatin1String("TV/"));
    ++s->searches;
    static const QRegularExpression id(QStringLiteral("\\s*\\[[^\\]]*\\]"));
    const QString words = searchWords(QString(top).remove(id).trimmed());
    Query query{{q("recursive"), q("true")}, {q("includeItemTypes"), show ? q("Series") : q("Movie")}, {q("searchTerm"), words}, {q("limit"), q("50")}, {q("fields"), q(kFields)}};
    if (!withKey() && m_client) query << qMakePair(q("userId"), m_client->userId());
    // Whatever comes of it, these have been asked for.
    const auto over = [s](const QList<Wanted>& these) {
        for (const Wanted& x : these) s->tried.insert(x.key);
    };
    if (!show) {
        ask("GET", q("/Items"), query, [this, s, w, failed, over](const JellyfinClient::Answer& a) {
            if (failed(a)) return;
            takeFrom(a.json().object().value(q("Items")).toArray(), s->left, s->a.found);
            over({w});
            next(s);
        });
        return;
    }
    // All episodes of this season at once.
    const QString season = w.target.section(QLatin1Char('/'), 2, 2);
    QList<Wanted> these;
    for (const Wanted& x : std::as_const(open))
        if (x.target.section(QLatin1Char('/'), 1, 2) == w.target.section(QLatin1Char('/'), 1, 2)) these << x;
    ask("GET", q("/Items"), query, [this, s, these, top, season, failed, over](const JellyfinClient::Answer& a) {
        if (failed(a)) return;
        QString series;
        for (const QJsonValue& v : a.json().object().value(q("Items")).toArray())
            if (const QStringList p = parts(v.toObject().value(q("Path")).toString()); !p.isEmpty() && p.last() == top) series = v.toObject().value(q("Id")).toString();
        if (series.isEmpty()) {
            over(these);
            return next(s);
        }
        Query eps{{q("fields"), q(kFields)}};
        if (const int n = numberIn(season); n >= 0) eps << qMakePair(q("season"), QString::number(n));
        if (!withKey() && m_client) eps << qMakePair(q("userId"), m_client->userId());
        ask("GET", QStringLiteral("/Shows/%1/Episodes").arg(series), eps, [this, s, these, failed, over](const JellyfinClient::Answer& b) {
            if (failed(b)) return;
            takeFrom(b.json().object().value(q("Items")).toArray(), s->left, s->a.found);
            over(these);
            next(s);
        });
    });
}
