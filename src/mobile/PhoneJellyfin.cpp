#include "PhoneJellyfin.h"

#include "app/JellyfinSample.h"
#include "app/Net.h"
#include "core/Format.h"
#include "core/Health.h"

#include <QHash>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QUrl>

#include <algorithm>
#include <utility>

using namespace core::jelly;
using Client = JellyfinClient;

namespace {

const QString kKept = QStringLiteral("jellyfin");                    // in phone.json: each server's own part, by its name
constexpr int kPage = 60, kNewest = 100;

// The sign-in of the client that is there now: for `secrets`, below.
PhoneStore* g_store = nullptr;
QString g_of, g_at;                                                  // the saved server, and where its Jellyfin is asked now

QString q(const char* s) { return QString::fromUtf8(s); }
QString secretName() { return kKept + QLatin1Char('/') + g_of; }

Client::Query usual()
{
    return {{q("fields"), q("PrimaryImageAspectRatio,Genres,DateCreated")}, {q("imageTypeLimit"), q("1")}, {q("enableImageTypes"), q("Primary,Backdrop,Thumb")}};
}

QString pictureText(const Picture& p) { return p.isNull() ? QString() : QString::fromLatin1((p.item + QLatin1Char('|') + p.kind + QLatin1Char('|') + p.tag).toUtf8().toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals)); }

QString iconOf(const Item& i)
{
    if (i.type == QLatin1String("Series") || i.type == QLatin1String("Season") || i.type == QLatin1String("Episode")) return q("tv");
    if (i.type == QLatin1String("MusicAlbum") || i.type == QLatin1String("Audio") || i.type == QLatin1String("MusicArtist")) return q("audio");
    if (i.type == QLatin1String("BoxSet") || i.type == QLatin1String("Playlist")) return q("grid");
    if (i.type == QLatin1String("Book") || i.type == QLatin1String("AudioBook")) return q("guide");
    if (i.type == QLatin1String("Photo") || i.type == QLatin1String("PhotoAlbum")) return q("image");
    return i.folder ? q("folder") : q("video");
}

// The PC app's names of icons that the phone has under another one.
QString phoneIcon(const QString& pc) { return pc == QLatin1String("music") ? q("audio") : pc == QLatin1String("picture") ? q("image") : pc; }

bool isSquare(const Item& i) { return i.posterShape > 0.9 || i.type == QLatin1String("MusicAlbum") || i.type == QLatin1String("Audio"); }

QString dayOf(const QDateTime& t)
{
    const QString w = core::health::whenText(t, QDateTime::currentDateTime());
    return w.startsWith(QLatin1String("Today")) || w.startsWith(QLatin1String("Yesterday")) ? w.section(QLatin1Char(','), 0, 0) : w;
}

// What a library's titles are.
QString typeOf(const QString& kind)
{
    static const QHash<QString, QString> h{{q("movies"), q("Movie")}, {q("tvshows"), q("Series")}, {q("music"), q("MusicAlbum")}, {q("musicvideos"), q("MusicVideo")},
                                           {q("books"), q("Book,AudioBook")}, {q("boxsets"), q("BoxSet")}, {q("playlists"), q("Playlist")}};
    return h.value(kind);
}

QVariantMap row(const Item& i, const QString& info)
{
    return {{q("id"), i.id}, {q("name"), i.name}, {q("info"), info}, {q("picture"), pictureText(i.poster)}, {q("icon"), iconOf(i)}, {q("square"), isSquare(i)}};
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// What app/Net.h declares and the client uses for its sign-in: here Android's key store keeps it (PhoneStore.h), one for
// each saved server.

namespace secrets {

bool save(const QString& name, const QString& value) { return name == QLatin1String("jellyfin-sign-in") && g_store && !g_of.isEmpty() && g_store->setSecret(secretName(), value); }

QString load(const QString& name)
{
    if (name != QLatin1String("jellyfin-sign-in") || !g_store || g_of.isEmpty()) return {};
    QJsonObject o = QJsonDocument::fromJson(g_store->secret(secretName()).toUtf8()).object();
    if (o.isEmpty()) return {};
    o[q("server")] = g_at;                                           // the same Jellyfin, asked at the address its server has now
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

void remove(const QString& name)
{
    if (name == QLatin1String("jellyfin-sign-in") && g_store && !g_of.isEmpty()) g_store->setSecret(secretName(), {});
}

}  // namespace secrets

// ---------------------------------------------------------------------------------------------------------------
// The titles of a list

QHash<int, QByteArray> JellyfinTitles::roleNames() const
{
    return {{IdRole, "itemId"}, {NameRole, "name"}, {InfoRole, "info"}, {PictureRole, "picture"}, {IconRole, "iconName"}, {SquareRole, "square"}};
}

QVariant JellyfinTitles::data(const QModelIndex& index, int role) const
{
    if (index.row() < 0 || index.row() >= m_items.size()) return {};
    const Item& i = m_items.at(index.row());
    switch (role) {
    case IdRole: return i.id;
    case Qt::DisplayRole:
    case NameRole: return i.type == QLatin1String("Episode") ? heading(i) : i.name;
    case InfoRole: return under(i).isEmpty() ? kindName(i) : under(i);
    case PictureRole: return pictureText(i.poster);
    case IconRole: return iconOf(i);
    case SquareRole: return isSquare(i);
    }
    return {};
}

void JellyfinTitles::fetchMore(const QModelIndex& parent)
{
    if (canFetchMore(parent)) emit moreWanted();
}

void JellyfinTitles::set(const QList<Item>& items, int total)
{
    beginResetModel();
    m_items = items;
    m_total = total;
    endResetModel();
}

void JellyfinTitles::add(const QList<Item>& items, int total)
{
    m_total = items.isEmpty() ? int(m_items.size()) : total;         // it says there are more, but gives none
    if (items.isEmpty()) return;
    beginInsertRows({}, int(m_items.size()), int(m_items.size() + items.size()) - 1);
    m_items += items;
    endInsertRows();
}

// ---------------------------------------------------------------------------------------------------------------

PhoneJellyfin::PhoneJellyfin(PhoneStore& store, PhoneServer& server, std::function<void(const Question&, Answer)> ask, QObject* parent)
    : QObject(parent), m_store(store), m_server(server), m_ask(std::move(ask)), m_titles(this)
{
    g_store = &store;
    Client::setThisDevice(q("Android Phone"), q("This phone"));
    m_typing.setSingleShot(true);
    m_typing.setInterval(300);
    connect(&m_typing, &QTimer::timeout, this, [this] { askList(false); });
    m_arrived.setSingleShot(true);                                   // several pictures at once: the screen is drawn once
    m_arrived.setInterval(70);
    connect(&m_arrived, &QTimer::timeout, this, [this] {
        ++m_pictures;
        emit picturesChanged();
    });
    connect(&m_titles, &JellyfinTitles::moreWanted, this, [this] { askList(true); });
    connect(&store, &PhoneStore::currentChanged, this, [this] {      // another server
        drop();
        m_wanted = false;
        m_foundServer = {};
        emit changed();
    });
    connect(&store, &PhoneStore::serversChanged, this, [this] {      // the same one under another name
        if (m_c && !m_store.current().isEmpty()) g_of = m_of = m_store.current();
    });
    connect(&server, &PhoneServer::connected, this, [this] {
        // At home or through Tailscale: from here on it is asked there.
        if (m_c && m_c->isSignedIn() && !m_sample && m_c->address() != addressNow()) drop();
        if (m_wanted) look();
    });
    connect(&server, &PhoneServer::changed, this, &PhoneJellyfin::changed);
}

PhoneJellyfin::~PhoneJellyfin()
{
    m_c.reset();
    if (g_store == &m_store) g_store = nullptr;
}

void PhoneJellyfin::drop()
{
    if (m_sample) return;
    m_c.reset();
    m_busy = m_searching = m_checking = false;
    m_wrong.clear();
    m_code.clear();
    m_elsewhere.clear();
    nothingLeft();
}

void PhoneJellyfin::nothingLeft()
{
    m_typing.stop();
    m_came = m_latestCame = m_scanning = false;
    m_scanText.clear();
    m_watching.clear();
    m_times.clear();
    m_latest.clear();
    m_libraries.clear();
    m_details.clear();
    m_titles.set({}, 0);
    m_list = List{.round = m_list.round + 1};
    emit changed();
    emit watchingChanged();
    emit timesChanged();
    emit latestChanged();
    emit librariesChanged();
    emit scanChanged();
    emit listChanged();
    emit detailsChanged();
}

QJsonObject PhoneJellyfin::kept() const { return m_store.object(kKept).value(m_store.current()).toObject(); }

void PhoneJellyfin::keep(const QJsonObject& o)
{
    QJsonObject all = m_store.object(kKept);
    if (all.value(m_store.current()).toObject() == o) return;
    if (o.isEmpty()) all.remove(m_store.current());
    else all.insert(m_store.current(), o);
    m_store.set(kKept, all);
}

bool PhoneJellyfin::isOwn(const QString& address) const
{
    const QUrl u(address);
    const core::SshProfile p = m_server.profile();
    if (u.scheme() != QLatin1String("http")) return false;           // a certificate is for the name it was typed with
    return !u.host().isEmpty() && (u.host().compare(p.host, Qt::CaseInsensitive) == 0 || u.host().compare(p.tailscaleHost, Qt::CaseInsensitive) == 0);
}

QString PhoneJellyfin::addressNow() const
{
    const QJsonObject o = kept();
    const QString a = o.value(QLatin1String("address")).toString();
    if (a.isEmpty() || !o.value(QLatin1String("own")).toBool()) return a;
    QUrl u(a);
    if (m_server.isOn()) u.setHost(m_server.address());
    return u.toString();
}

void PhoneJellyfin::make()
{
    if (m_c || m_sample) return;
    m_of = m_store.current();
    if (m_of.isEmpty() || !m_server.isOn()) return;
    const QJsonObject o = kept();
    m_s.jellyfinServer = addressNow();
    m_s.jellyfinUser = o.value(QLatin1String("user")).toString();
    m_s.jellyfinStay = true;
    m_s.jellyfinDevice = m_store.text(QStringLiteral("jellyfin_device"));
    g_store = &m_store;
    g_of = m_of;
    g_at = m_s.jellyfinServer;
    m_c = std::make_unique<Client>(m_s);
    if (m_s.jellyfinDevice != m_store.text(QStringLiteral("jellyfin_device"))) m_store.set(QStringLiteral("jellyfin_device"), m_s.jellyfinDevice);
    connect(m_c.get(), &Client::stateChanged, this, [this] {
        if (m_c->state() == Client::Ready && !m_came) askAll();
        if (m_c->state() == Client::SignedOut) {                     // here, or by the server: nothing of it stays on the screen
            nothingLeft();
            searchFor();
        }
        emit changed();
    });
    connect(m_c.get(), &Client::changed, this, &PhoneJellyfin::took);
    connect(m_c.get(), &Client::pictureReady, this, [this] {
        if (!m_arrived.isActive()) m_arrived.start();
    });
    // Somewhere else than on the server, and not over https: whoever has that address in the network the phone is in now
    // would get the sign-in. It is asked without it first, whether it is the same Jellyfin as before.
    const QString id = o.value(QLatin1String("id")).toString();
    if (!o.value(QLatin1String("own")).toBool() && m_s.jellyfinServer.startsWith(QLatin1String("http://")) && !id.isEmpty() && !secrets::load(q("jellyfin-sign-in")).isEmpty()) lookThere(id);
    else m_c->wake();
}

void PhoneJellyfin::lookThere(const QString& id)
{
    if (m_checking) return;
    m_checking = true;
    emit changed();
    m_c->findServer(m_s.jellyfinServer, [this, id](const Client::Server& s, const QString& why) {
        m_checking = false;
        m_elsewhere = s.address.isEmpty() ? why : plainId(s.id) != plainId(id) ? QStringLiteral("Another Jellyfin answers at %1. Your sign-in wasn't sent there.").arg(QUrl(s.address).authority()) : QString();
        if (m_elsewhere.isEmpty()) m_c->wake();
        emit changed();
    });
}

// ---------------------------------------------------------------------------------------------------------------
// In short

QString PhoneJellyfin::stateName() const
{
    if (m_checking) return q("asking");
    if (!m_elsewhere.isEmpty()) return q("away");
    if (!m_c || m_c->state() == Client::SignedOut) return q("out");
    return m_c->state() == Client::Asking ? q("asking") : m_c->state() == Client::Away ? q("away") : q("ready");
}

QString PhoneJellyfin::problem() const { return !m_elsewhere.isEmpty() ? m_elsewhere : m_c ? m_c->problem() : QString(); }

QString PhoneJellyfin::summary() const
{
    if (!m_c || m_c->state() == Client::SignedOut) return m_store.current();
    if (m_c->state() == Client::Away) return q("It doesn't answer");
    QStringList l;
    if (const QString v = m_c->info().version; !v.isEmpty()) l << QStringLiteral("Version %1").arg(v.section(QLatin1Char('.'), 0, 1));
    if (const auto n = m_watching.size(); n > 0) l << (n == 1 ? q("1 is watching") : QStringLiteral("%1 are watching").arg(n));
    return l.isEmpty() ? m_store.current() : l.join(q(", "));
}

QString PhoneJellyfin::address() const
{
    const QString a = m_foundServer.address.isEmpty() ? addressNow() : m_foundServer.address;
    if (!a.isEmpty() || !m_server.isOn()) return a;
    return QStringLiteral("http://%1:8096").arg(m_server.address().contains(QLatin1Char(':')) ? QStringLiteral("[%1]").arg(m_server.address()) : m_server.address());
}

QString PhoneJellyfin::found() const { return m_foundServer.address.isEmpty() ? QString() : QStringLiteral("%1, version %2").arg(m_foundServer.name, m_foundServer.version); }

QString PhoneJellyfin::whyNoScan() const
{
    if (const QString locked = m_server.readOnly(); !locked.isEmpty()) return locked;
    if (!m_c || m_c->state() != Client::Ready) return q("Jellyfin doesn't answer.");
    if (!m_c->isAdmin()) return q("Only an administrator of Jellyfin can start it.");
    return m_scanning ? q("It is under way.") : QString();
}

// ---------------------------------------------------------------------------------------------------------------
// Asking

void PhoneJellyfin::look()
{
    m_wanted = true;
    if (m_sample) return;
    make();
    if (!m_c || m_checking || !m_elsewhere.isEmpty()) return;
    if (m_c->state() == Client::SignedOut) return searchFor();
    if (m_c->state() == Client::Ready) askAll();
}

void PhoneJellyfin::refresh()
{
    if (m_sample) return;
    if (stateName() == QLatin1String("away")) drop();                // asked anew, as at the start
    look();
}

void PhoneJellyfin::rest()
{
    // One that doesn't answer is asked again and again: not while nobody looks.
    if (m_c && !m_sample && m_c->state() == Client::Away) drop();
}

// The first answers: until then the screen says that it asks, and nothing moves around on it afterwards.
void PhoneJellyfin::hasCome()
{
    if (m_came || !m_latestCame || m_c->isLoading(Client::Views) || m_c->isLoading(Client::Sessions)) return;
    m_came = true;
    emit changed();
}

void PhoneJellyfin::tick()
{
    if (m_sample) return;
    if (!m_c) return look();
    if (!m_elsewhere.isEmpty() && ++m_ticks % 3 == 0) return lookThere(kept().value(QLatin1String("id")).toString());
    if (m_c->state() != Client::Ready) return;
    m_c->load(Client::Sessions);
    if (m_c->isAdmin() && (m_scanning || ++m_ticks % 12 == 0)) m_c->load(Client::Tasks);
}

void PhoneJellyfin::askAll()
{
    for (const Client::Part p : {Client::Sessions, Client::Views, Client::Counts}) m_c->load(p);
    if (m_c->isAdmin())
        for (const Client::Part p : {Client::Libraries, Client::Tasks}) m_c->load(p);
    askLatest();
}

void PhoneJellyfin::took(int part)
{
    if (part == Client::Sessions) fillWatching();
    if (part == Client::Views || part == Client::Counts || part == Client::Libraries) fillLibraries();
    if (part == Client::Tasks) fillScan();
    if (part == Client::Info) emit changed();
    hasCome();
}

void PhoneJellyfin::askLatest()
{
    Client::Query query{{q("userId"), m_c->userId()}, {q("limit"), q("12")}};
    if (m_sample) query << qMakePair(q("parentId"), q("movies"));
    m_c->get(q("/Items/Latest"), query + usual(), [this](const Client::Answer& a) {
        QVariantList l;
        for (const Item& i : parseItems(a.json()).items) l << row(i, i.type == QLatin1String("Series") ? q("New episodes") : dayOf(i.added));
        const bool first = !std::exchange(m_latestCame, true);
        if ((a.ok() && l != m_latest) || first) {
            m_latest = l;
            emit latestChanged();
        }
        hasCome();
    });
}

void PhoneJellyfin::fillWatching()
{
    QVariantList l;
    QVariantMap times;
    for (const Session& s : m_c->sessions()) {
        if (!s.on) continue;
        const QString what = s.item.type == QLatin1String("Episode") && !under(s.item).isEmpty() ? heading(s.item) + q(", ") + under(s.item) : heading(s.item);
        l << QVariantMap{{q("id"), s.id}, {q("title"), what}, {q("who"), s.device.isEmpty() ? s.user : s.user + q(", ") + s.device}, {q("picture"), pictureText(s.item.wide)},
                         {q("icon"), iconOf(s.item)}, {q("paused"), s.paused}, {q("control"), s.control}};
        times.insert(s.id, QVariantMap{{q("text"), s.item.ticks > 0 ? QStringLiteral("%1 of %2").arg(clock(s.at), clock(s.item.ticks)) : clock(s.at)},
                                       {q("share"), s.item.ticks > 0 ? 100.0 * double(s.at) / double(s.item.ticks) : 0.0}});
    }
    if (times != m_times) {
        m_times = times;
        emit timesChanged();
    }
    if (l == m_watching) return;
    m_watching = l;
    emit watchingChanged();
    emit changed();
}

void PhoneJellyfin::fillLibraries()
{
    QHash<QString, int> same;
    for (const Item& v : m_c->views()) ++same[v.collection];
    QVariantList l;
    for (const Item& v : m_c->views()) {
        QString count;
        if (same.value(v.collection) == 1 && m_c->has(Client::Counts)) count = libraryCount(Library{v.id, v.name, v.collection, {}, -1, {}}, m_c->counts(), 1);
        else
            for (const Library& x : m_c->libraries())                // two of a kind: each is counted for itself
                if (plainId(x.id) == plainId(v.id)) count = m_c->countOf(x);
        l << QVariantMap{{q("id"), v.id}, {q("name"), v.name}, {q("count"), count.section(q(", "), 0, 0)}, {q("icon"), phoneIcon(libraryIcon(v.collection))}};
    }
    if (l == m_libraries) return;
    m_libraries = l;
    emit librariesChanged();
}

void PhoneJellyfin::fillScan()
{
    const bool was = m_scanning;
    QString text;
    m_scanning = false;
    for (const Task& t : m_c->tasks()) {
        if (t.key != QLatin1String("RefreshLibrary")) continue;
        m_scanning = t.running;
        if (t.running) text = t.progress > 0 ? QStringLiteral("Scanning, %1").arg(core::fmt::percent(t.progress * 100)) : q("Scanning…");
        else if (t.to.isValid()) {
            text = core::health::atText(t.to, QDateTime::currentDateTime());
            if (text.startsWith(QLatin1String("Today")) || text.startsWith(QLatin1String("Yesterday"))) text[0] = text.at(0).toLower();
            text = (t.ended == QLatin1String("Failed") ? q("The last scan failed ") : q("Last scan ")) + text;
        }
    }
    if (was && !m_scanning) {                                        // what it found
        for (const Client::Part p : {Client::Views, Client::Counts, Client::Libraries}) m_c->load(p);
        askLatest();
    }
    if (was != m_scanning) emit changed();
    if (text == m_scanText && was == m_scanning) return;
    m_scanText = text;
    emit scanChanged();
}

// ---------------------------------------------------------------------------------------------------------------
// Signing in

int PhoneJellyfin::portOf(const QString& containers)
{
    // "jellyfin/jellyfin|jellyfin|0.0.0.0:8097->8096/tcp, [::]:8097->8096/tcp": from outside it is 8097.
    static const QRegularExpression to(q("(?:^|[\\s,|])(?:[0-9.]+|\\[?[0-9a-f:]*\\]?):(\\d+)->8096/tcp"));
    for (const QString& line : containers.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        if (!line.contains(QLatin1String("jellyfin"), Qt::CaseInsensitive)) continue;
        if (const auto m = to.match(line); m.hasMatch() && !m.captured(0).contains(QLatin1String("127.0.0.1"))) return m.captured(1).toInt();
    }
    return 0;
}

// Where it is most likely: on the server itself, at the port Docker says or at Jellyfin's own.
void PhoneJellyfin::searchFor()
{
    if (m_searching || !m_foundServer.address.isEmpty() || !m_c || !m_server.isOn()) return;
    m_searching = true;
    emit changed();
    if (const QString before = addressNow(); !before.isEmpty())      // where it was the last time
        return m_c->findServer(before, [this](const Client::Server& s, const QString&) {
            m_searching = false;
            m_foundServer = s;
            emit changed();
        });
    m_server.run<QByteArray>([](core::SshSession& s) {
        QByteArray out;
        QString e;
        s.look(q("command -v docker >/dev/null 2>&1 && docker ps --format '{{.Image}}|{{.Names}}|{{.Ports}}' 2>/dev/null | grep -i jellyfin | head -n 5; true"), &out, nullptr, nullptr, &e);
        return out;
    }, [this, of = m_store.current()](QByteArray out) {
        if (of != m_store.current() || !m_c || !m_searching) return;
        const int port = portOf(QString::fromUtf8(out));
        QUrl u;
        u.setScheme(q("http"));
        u.setHost(m_server.address());
        u.setPort(port > 0 ? port : 8096);
        m_c->findServer(u.toString(), [this](const Client::Server& s, const QString&) {
            m_searching = false;
            m_foundServer = s;
            emit changed();
        });
    });
}

void PhoneJellyfin::ended(bool ok, const QString& why)
{
    m_busy = false;
    m_code.clear();
    m_wrong = ok ? QString() : why;
    if (ok) {
        keep({{q("address"), m_c->address()}, {q("own"), isOwn(m_c->address())}, {q("user"), m_c->user()}, {q("id"), m_c->info().id}});
        g_at = m_c->address();
        askAll();
        emit signedIn();
    }
    emit changed();
}

void PhoneJellyfin::signIn(const QString& address, const QString& name, const QString& password)
{
    if (!m_c || m_busy) return;
    m_busy = true;
    m_wrong.clear();
    emit changed();
    m_c->signIn(address, name, password, true, [this](bool ok, const QString& why) { ended(ok, why); });
}

void PhoneJellyfin::quickConnect(const QString& address)
{
    if (!m_c || m_busy) return;
    m_busy = true;
    m_wrong.clear();
    emit changed();
    m_c->quickConnect(address, true, [this](const QString& code) {
        m_code = code;
        emit changed();
    }, [this](bool ok, const QString& why) { ended(ok, why); });
}

void PhoneJellyfin::stopQuickConnect()
{
    if (m_c) m_c->stopQuickConnect();
    m_busy = false;
    m_code.clear();
    emit changed();
}

void PhoneJellyfin::signOut()
{
    if (!m_c || !m_c->isSignedIn()) return;
    m_ask(Question{q("Sign Out of Jellyfin?"), QStringLiteral("This phone forgets the sign-in of %1. Your server and your files stay as they are.").arg(m_c->user()), {}, {}, {q("Sign Out"), q("Cancel")}},
          [this](int button, const QString&) {
              if (button != 0 || !m_c) return;
              m_c->signOut();
              keep({});
              emit said(q("Signed out of Jellyfin."));
          });
}

// ---------------------------------------------------------------------------------------------------------------
// Doing something

void PhoneJellyfin::pause(const QString& session)
{
    if (!m_c || (!m_sample && !m_server.mayChange())) return;
    for (const Session& s : m_c->sessions())
        if (s.id == session)
            return m_c->command(session, s.paused ? q("Unpause") : q("Pause"), [this](bool ok, const QString& why) {
                if (!ok) emit said(why);
            });
}

void PhoneJellyfin::stop(const QString& session)
{
    if (!m_c || (!m_sample && !m_server.mayChange())) return;
    for (const Session& s : m_c->sessions()) {
        if (s.id != session) continue;
        m_ask(Question{QStringLiteral("Stop “%1”?").arg(heading(s.item)), QStringLiteral("It ends for %1%2. Jellyfin remembers where it was.").arg(s.user, s.device.isEmpty() ? QString() : q(" on ") + s.device), {}, {},
                       {q("Stop"), q("Cancel")}, true},
              [this, session](int button, const QString&) {
                  if (button != 0 || !m_c) return;
                  m_c->command(session, q("Stop"), [this](bool ok, const QString& why) {
                      if (!ok) emit said(why);
                  });
              });
        return;
    }
}

void PhoneJellyfin::startScan()
{
    if (const QString why = whyNoScan(); !why.isEmpty()) return emit said(why);
    m_c->change("POST", q("/Library/Refresh"), {}, {}, {Client::Tasks}, [this](bool ok, const QString& why) { emit said(ok ? q("Jellyfin is looking for new and changed files.") : why); });
}

QString PhoneJellyfin::web(const QString& id) const { return m_c ? m_c->pageAddress(id) : QString(); }

// ---------------------------------------------------------------------------------------------------------------
// Titles

QString PhoneJellyfin::listInfo() const
{
    if (m_list.kind == Kind::New) return q("What came last");
    if (m_list.kind == Kind::All && m_list.search.isEmpty()) return q("In all libraries");
    if (m_list.total < 0) return {};
    return m_list.search.isEmpty() ? core::fmt::countOf(m_list.total, q("title"), q("titles")) : QStringLiteral("%1 found").arg(core::fmt::count(m_list.total));
}

QString PhoneJellyfin::listNote() const
{
    if (!m_list.problem.isEmpty()) return m_list.problem;
    if (m_list.kind == Kind::All && m_list.search.isEmpty()) return q("Type a name: a movie, a show, an episode or an album.");
    if (m_list.loading || m_list.total != 0) return {};
    return m_list.search.isEmpty() ? q("Nothing is in it yet.") : q("Nothing has that name.");
}

void PhoneJellyfin::openLibrary(const QString& id)
{
    if (!m_c) return;
    for (const Item& v : m_c->views()) {
        if (v.id != id) continue;
        m_list = List{.kind = Kind::Library, .id = id, .title = v.name, .type = typeOf(v.collection), .round = m_list.round};
        m_titles.set({}, 0);
        return askList(false);
    }
}

void PhoneJellyfin::openNew()
{
    m_list = List{.kind = Kind::New, .title = q("New"), .round = m_list.round};
    m_titles.set({}, 0);
    askList(false);
}

void PhoneJellyfin::openSearch()
{
    m_list = List{.kind = Kind::All, .title = q("Search"), .round = m_list.round + 1};
    m_titles.set({}, 0);
    emit listChanged();
}

void PhoneJellyfin::setSearch(const QString& text)
{
    const QString t = text.trimmed();
    if (t == m_list.search) return;
    m_list.search = t;
    m_typing.start();
    emit listChanged();
}

void PhoneJellyfin::askList(bool more)
{
    if (!m_c || m_list.kind == Kind::None || (more && m_list.loading)) return;
    const int round = ++m_list.round;
    m_list.problem.clear();
    if (m_list.kind == Kind::All && m_list.search.isEmpty()) {
        m_list.loading = false;
        m_list.total = -1;
        m_titles.set({}, 0);
        return emit listChanged();
    }
    m_list.loading = true;
    emit listChanged();
    Client::Query query{{q("userId"), m_c->userId()}};
    QString path = q("/Items");
    if (m_list.kind == Kind::New) {
        path = q("/Items/Latest");
        query << qMakePair(q("limit"), QString::number(kNewest));
        if (m_sample) query << qMakePair(q("parentId"), q("movies"));
    } else {
        query << qMakePair(q("startIndex"), QString::number(more ? m_titles.rowCount() : 0)) << qMakePair(q("limit"), QString::number(kPage));
        if (m_list.kind == Kind::Library) query << qMakePair(q("parentId"), m_list.id);
        const QString type = m_list.kind == Kind::All ? q("Movie,Series,Episode,MusicAlbum,BoxSet,Book") : m_list.type;
        if (!type.isEmpty()) query << qMakePair(q("includeItemTypes"), type);
        if (!type.isEmpty() || !m_list.search.isEmpty()) query << qMakePair(q("recursive"), q("true"));
        if (!m_list.search.isEmpty()) query << qMakePair(q("searchTerm"), m_list.search);
        if (m_list.kind == Kind::Library) query << qMakePair(q("sortBy"), type.isEmpty() ? q("IsFolder,SortName") : q("SortName"));
    }
    m_c->get(path, query + usual(), [this, round, more](const Client::Answer& a) {
        if (round != m_list.round) return;
        m_list.loading = false;
        if (a.ok()) {
            const Items l = parseItems(a.json());
            m_list.total = m_list.kind == Kind::New ? int(l.items.size()) : l.total;
            if (more) m_titles.add(l.items, m_list.total);
            else m_titles.set(l.items, m_list.total);
        } else {
            m_list.problem = a.error;
        }
        emit listChanged();
    });
}

void PhoneJellyfin::setDetails(const QString& id, const QVariantMap& m)
{
    m_details.insert(id, m);
    emit detailsChanged();
}

QVariantMap PhoneJellyfin::detailsOf(const Item& i) const
{
    QVariantList rows;
    const auto fact = [&rows](const char* name, const QString& value) {
        if (!value.isEmpty()) rows << QVariantMap{{q("name"), q(name)}, {q("value"), value}};
    };
    fact("Directed By", i.directors.join(q(", ")));
    fact("With", i.cast.mid(0, 4).join(q(", ")));
    if (i.plays()) {
        fact("Picture", videoText(i));
        fact("Sound", soundText(i));
        if (!videoText(i).isEmpty()) fact("Subtitles", subtitleText(i));
        if (i.size > 0) fact("Size", core::fmt::size(i.size));
    }
    if (i.added.isValid()) fact("Added", dayOf(i.added));
    if (i.type == QLatin1String("Series") && i.unplayed > 0) fact("Not Watched Yet", core::fmt::countOf(i.unplayed, q("episode"), q("episodes")));
    if (i.played) fact("Watched", i.lastPlayed.isValid() ? dayOf(i.lastPlayed) : q("Yes"));
    else if (!left(i).isEmpty()) fact("Watched", left(i));
    const bool episode = i.type == QLatin1String("Episode");
    QString info = under(i);
    if (episode && !i.name.isEmpty() && info != i.name) info += q(": ") + i.name;
    if (i.type == QLatin1String("Season") && !i.series.isEmpty()) info = info.isEmpty() ? i.series : i.series + q(", ") + info;
    return {{q("came"), true}, {q("title"), heading(i)}, {q("info"), info.isEmpty() ? kindName(i) : info}, {q("kind"), kindName(i)}, {q("facts"), facts(i).replace(q(" · "), q("\u00a0· "))}, {q("about"), i.overview},
            {q("picture"), pictureText(i.poster)}, {q("icon"), iconOf(i)}, {q("square"), isSquare(i)}, {q("rows"), rows}, {q("inside"), QVariantList()}, {q("insideName"), QString()}};
}

void PhoneJellyfin::openTitle(const QString& id)
{
    if (!m_c || id.isEmpty()) return;
    m_c->get(q("/Items/") + id, {{q("userId"), m_c->userId()}}, [this, id](const Client::Answer& a) {
        if (!a.ok()) {
            if (!m_details.value(id).toMap().value(q("came")).toBool()) setDetails(id, {{q("problem"), a.error}});
            return;
        }
        const Item i = parseItem(a.json().object());
        QVariantMap m = detailsOf(i);
        const QVariantMap was = m_details.value(id).toMap();         // opened before: what is in it stays until it has been read again
        for (const QString& k : {q("inside"), q("insideName")})
            if (was.contains(k)) m[k] = was.value(k);
        if (m != was) setDetails(id, m);
        askInside(i);
    });
}

// What a show, a season, an album or a collection holds.
void PhoneJellyfin::askInside(const Item& i)
{
    const Client::Query user{{q("userId"), m_c->userId()}};
    QString path = q("/Items"), name;
    Client::Query query;
    if (i.type == QLatin1String("Series")) {
        path = QStringLiteral("/Shows/%1/Seasons").arg(i.id);
        name = q("Seasons");
    } else if (i.type == QLatin1String("Season")) {
        path = QStringLiteral("/Shows/%1/Episodes").arg(i.seriesId);
        query = {{q("seasonId"), i.id}};
        name = q("Episodes");
    } else if (i.type == QLatin1String("Playlist")) {
        path = QStringLiteral("/Playlists/%1/Items").arg(i.id);
        name = q("Titles");
    } else if (i.type == QLatin1String("MusicAlbum")) {
        query = {{q("parentId"), i.id}, {q("recursive"), q("true")}, {q("includeItemTypes"), q("Audio")}, {q("sortBy"), q("ParentIndexNumber,IndexNumber,SortName")}};
        name = q("Songs");
    } else if (i.folder) {
        query = {{q("parentId"), i.id}, {q("sortBy"), i.type == QLatin1String("BoxSet") ? q("PremiereDate,SortName") : q("IsFolder,SortName")}, {q("limit"), q("300")}};
        name = q("Titles");
    } else {
        return;
    }
    m_c->get(path, user + query + usual(), [this, id = i.id, name](const Client::Answer& a) {
        QVariantMap m = m_details.value(id).toMap();
        if (!a.ok() || m.isEmpty()) return;
        QVariantList l;
        for (const Item& x : parseItems(a.json()).items) {
            QVariantMap one = row(x, under(x));
            if (x.type == QLatin1String("Episode") || x.type == QLatin1String("Audio")) {
                const QString length = x.ticks > 0 ? (x.type == QLatin1String("Audio") ? clock(x.ticks) : core::jelly::length(x.ticks)) : QString();
                const int number = x.episode;
                one[q("name")] = number >= 0 ? QStringLiteral("%1. %2").arg(number).arg(x.name) : x.name;
                one[q("info")] = length;
                one[q("picture")] = x.type == QLatin1String("Episode") ? pictureText(x.wide) : QString();
                one[q("wide")] = x.type == QLatin1String("Episode");
            }
            one[q("played")] = x.played;
            l << one;
        }
        if (m.value(q("inside")).toList() == l && m.value(q("insideName")).toString() == name) return;
        m[q("inside")] = l;
        m[q("insideName")] = l.isEmpty() ? QString() : name;
        setDetails(id, m);
    });
}

// ---------------------------------------------------------------------------------------------------------------
// For pictures

void PhoneJellyfin::showSample()
{
    if (m_sample) return;
    drop();
    m_sample = true;
    m_c = std::make_unique<Client>(m_s);
    connect(m_c.get(), &Client::stateChanged, this, &PhoneJellyfin::changed);
    connect(m_c.get(), &Client::changed, this, &PhoneJellyfin::took);
    jellyfinsample::show(*m_c);
    askAll();
    emit changed();
}
