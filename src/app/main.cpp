#include "Alerts.h"
#include "AppData.h"
#include "BackupPage.h"
#include "BuiltinTorrents.h"
#include "ConsolePage.h"
#include "FolderFlow.h"
#include "GuidePage.h"
#include "Jobs.h"
#include "JobsSample.h"
#include "JobsView.h"
#include "MainWindow.h"
#include "Net.h"
#include "NetworkPage.h"
#include "OneCopy.h"
#include "Dashboard.h"
#include "HealthView.h"
#include "OverviewPage.h"
#include "TorrentsPage.h"
#include "SchedulerPage.h"
#include "ServerPage.h"
#include "SpacePage.h"
#include "StoragePage.h"
#include "TransferPage.h"
#include "RoomPage.h"
#include "RoomParts.h"
#include "RoomRunner.h"
#include "Settings.h"
#include "SettingsDialog.h"
#include "StagingPage.h"
#include "SyncFolders.h"
#include "SyncFoldersCompare.h"
#include "DockerPage.h"
#include "TailscalePage.h"
#include "Themes.h"
#include "Tools.h"
#include "Tray.h"
#include "JellyfinPage.h"
#include "JellyfinPlaces.h"
#include "LibraryCheckPage.h"
#include "VpnPage.h"
#include "VpnView.h"
#include "WayRunner.h"
#include "WayView.h"
#include "YouTubePage.h"
#include "core/KeptFile.h"
#include "core/SampleEngine.h"
#include "core/Ssh.h"
#include "core/YtDlpEngine.h"

#ifdef Q_OS_WIN
#include <windows.h>
#endif

#include <QDateTime>
#include <QProcess>
#include <QMessageBox>
#include <QApplication>
#include <QCommandLineParser>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QIcon>
#include <QImageReader>
#include <QSqlDatabase>
#include <QSslSocket>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <cstdio>

namespace {

// What works on files of a server now, for Storage Cleanup: torrents, and what the pages are sending or fetching. Paths of
// qBittorrent are its own (it may run in a container), so its names count too.
RoomRunner::Seen usesOf(TorrentsPage* torrents, const Settings& s, const QList<Page*>& pages)
{
    RoomRunner::Seen seen;
    const auto last = [](const QString& path) { return path.section(QLatin1Char('/'), -1, -1, QString::SectionSkipEmpty).section(QLatin1Char('\\'), -1); };
    if (torrents->isConnected()) {
        const TorrentModel* m = torrents->model();
        for (int i = 0; i < m->rowCount(); ++i) {
            const core::QbtTorrent* t = m->at(i);
            if (t->isDone() && t->isPaused()) continue;
            const QString why = t->isDone() ? QStringLiteral("Still being seeded in Torrents.") : QStringLiteral("Still being downloaded in Torrents.");
            for (const QString& name : {t->name, last(t->contentPath)})
                if (!name.isEmpty()) seen.uses << core::room::Use{t->contentPath, name, why};
        }
    } else if (s.torrentEngine == QLatin1String("qbittorrent") && s.qbtUrl != Settings().qbtUrl) {   // (one on this PC has nothing there)
        seen.blind << QStringLiteral("Packrat isn't connected to qBittorrent, so it can't see whether one of these is still being seeded.");
    }
    for (const Page* p : pages)
        for (const Page::Doing& d : p->doing())
            if (const QString name = last(d.name); !name.isEmpty()) seen.uses << core::room::Use{{}, name, QStringLiteral("%1 works on it right now.").arg(p->title())};
    return seen;
}

// What the app can see by itself of the guide's steps (its `done` names). Empty: not done, or not known.
// Tailscale and the kept key are looked at only while the guide is open, not at each start of the app.
QString guideState(const QString& name, bool open, const Settings& s, ServerPage* server, TorrentsPage* torrents, TailscalePage* tailscale, DockerPage* docker)
{
    const core::SshProfile* p = nullptr;
    for (const core::SshProfile& x : s.servers)
        if (!p || x.name == s.currentServer) p = &x;
    if (name == QLatin1String("server-saved")) return p ? QStringLiteral("**%1** is saved.").arg(p->name) : QString();
    if (name == QLatin1String("server-key")) return p && p->auth == QLatin1String("key") && server->isConnected() ? QStringLiteral("**%1** opens without a password.").arg(p->name) : QString();
    if (name == QLatin1String("connected")) return p && server->isConnected() ? QStringLiteral("You're connected to **%1**.").arg(p->name) : QString();
    if (name == QLatin1String("media-folder")) return !p || p->media().isEmpty() ? QString() : p->media().size() == 1 ? QStringLiteral("It's `%1`.").arg(p->mediaFolder) : QStringLiteral("They are `%1`.").arg(p->mediaPaths().join(QStringLiteral("`, `")));
    if (name == QLatin1String("qbittorrent")) return torrents->isConnected() && torrents->engineKey() == name ? QStringLiteral("Packrat is connected to qBittorrent.") : QString();
    if (name == QLatin1String("vpn-only")) return s.torrentVpnOnly ? QStringLiteral("The built-in engine uses only the VPN.") : QString();
    if (name == QLatin1String("docker")) return docker->isConnected() ? QStringLiteral("Packrat is connected to Docker.") : QString();
    if (!open) return {};
    if (name == QLatin1String("tailscale-key")) return tailscale->keepsKey() ? QStringLiteral("Packrat has a key.") : QString();
    // Tailscale's own steps
    tailscale->lookForGuide();
    if (name == QLatin1String("server-address") && p && !p->tailscaleHost.isEmpty()) return QStringLiteral("**%1** is also reached at %2.").arg(p->name, p->tailscaleHost);
    const core::TailscaleStatus& here = tailscale->net().here();
    if (!here.ok || here.state != QLatin1String("Running")) return {};
    // The server among the machines: the one at its address. Without one, the only other Linux machine is taken for it
    // (it says its name), but nothing is said about its key then.
    const QList<core::ts::Machine> machines = tailscale->net().machines();
    QString serverIp;
    bool sure = false;
    int linuxes = 0;
    for (const core::ts::Machine& m : machines) {
        if (p && (m.isAt(p->tailscaleHost) || m.isAt(p->host))) {
            serverIp = m.ip;
            sure = true;
            break;
        }
        if (p && !m.self && m.os == QLatin1String("linux")) serverIp = ++linuxes == 1 ? m.ip : QString();
    }
    for (const core::ts::Machine& m : machines) {
        const bool isServer = !serverIp.isEmpty() && m.ip == serverIp;
        if (name == QLatin1String("here") && m.self) return QStringLiteral("This computer is **%1**, %2.").arg(m.name, m.ip);
        if (name == QLatin1String("server-in") && isServer) return QStringLiteral("The server is **%1**, %2.").arg(m.name, m.ip);
        if (name == QLatin1String("phone-in") && (m.os == QLatin1String("android") || m.os == QLatin1String("iOS"))) return QStringLiteral("The phone is **%1**, %2.").arg(m.name, m.ip);
        if (name == QLatin1String("never-expires") && isServer && sure && m.keyKnown && m.keyNeverExpires) return QStringLiteral("**%1** stays signed in for good.").arg(m.name);
    }
    return {};
}

// The pages that work with servers, made and connected to each other: the Files page's servers feed Transfer and
// Console, and its Open Console Here opens a Console tab.
QList<Page*> serverPages(Settings& s, MainWindow** window, YouTubePage* youtube, StagingPage* staging, Tools* tools = nullptr)
{
    auto* torrents = new TorrentsPage(s);
    auto* network = new NetworkPage(s);
    QObject::connect(torrents, &TorrentsPage::openInStaging, staging, [staging, window](const QString& folder, const QString& what) {
        staging->showFolder(folder, what);
        if (*window) (*window)->showPage(QStringLiteral("staging"));
    });
    auto* server = new ServerPage(s);
    auto* transfer = new TransferPage(s);
    transfer->setTools(tools);
    staging->setTools(tools);
    auto* console = new ConsolePage(s);
    QObject::connect(server, &ServerPage::serversChanged, transfer, &TransferPage::serversChanged);
    QObject::connect(server, &ServerPage::serversChanged, console, &ConsolePage::serversChanged);
    QObject::connect(server, &ServerPage::serversChanged, network, &NetworkPage::serversChanged);
    QObject::connect(network, &NetworkPage::serverEdited, server, &ServerPage::serversEdited);
    QObject::connect(server, &ServerPage::openConsole, console, [console, window](const core::SshProfile& p, const QString& folder) {
        console->openSession(p, folder);
        if (*window) (*window)->showPage(QStringLiteral("console"));
    });
    auto* tailscale = new TailscalePage(s);
    QObject::connect(server, &ServerPage::serversChanged, tailscale, &TailscalePage::serversChanged);
    QObject::connect(network, &NetworkPage::serverEdited, tailscale, &TailscalePage::serversChanged);
    QObject::connect(tailscale, &TailscalePage::serverEdited, server, &ServerPage::serversEdited);
    QObject::connect(tailscale, &TailscalePage::serverEdited, network, &NetworkPage::serversChanged);
    QObject::connect(tailscale, &TailscalePage::openConsole, console, [console, window](const core::SshProfile& p, const QString& folder) {
        console->openSession(p, folder);
        if (*window) (*window)->showPage(QStringLiteral("console"));
    });
    auto* docker = new DockerPage(s);
    QObject::connect(server, &ServerPage::serversChanged, docker, &DockerPage::serversChanged);
    QObject::connect(network, &NetworkPage::serverEdited, docker, &DockerPage::serversChanged);
    QObject::connect(tailscale, &TailscalePage::serverEdited, docker, &DockerPage::serversChanged);
    QObject::connect(docker, &DockerPage::serverEdited, server, &ServerPage::serversEdited);
    QObject::connect(docker, &DockerPage::openConsole, console, [console, window](const core::SshProfile& p, const QString& folder) {
        console->openSession(p, folder);
        if (*window) (*window)->showPage(QStringLiteral("console"));
    });
    QObject::connect(docker, &DockerPage::openInside, console, [console, window](const core::SshProfile& p, const QString& container, const QString& command) {
        console->openCommand(p, container, command);
        if (*window) (*window)->showPage(QStringLiteral("console"));
    });
    auto* vpn = new VpnPage(s);
    auto* overview = new OverviewPage(s);
    QObject::connect(server, &ServerPage::serversChanged, overview, &OverviewPage::serversChanged);
    QObject::connect(network, &NetworkPage::serverEdited, overview, &OverviewPage::serversChanged);
    QObject::connect(tailscale, &TailscalePage::serverEdited, overview, &OverviewPage::serversChanged);
    QObject::connect(docker, &DockerPage::serverEdited, overview, &OverviewPage::serversChanged);
    QObject::connect(overview, &OverviewPage::serverEdited, server, &ServerPage::serversEdited);
    // Adding or changing a server from any page: the Files page has the dialog; the page that asked stays open.
    QObject::connect(overview, &OverviewPage::serversWanted, server, &ServerPage::addServer);
    QObject::connect(docker, &DockerPage::serversWanted, server, &ServerPage::addServer);
    QObject::connect(console, &ConsolePage::serversWanted, server, &ServerPage::addServer);
    QObject::connect(transfer, &TransferPage::serversWanted, server, &ServerPage::addServer);
    QObject::connect(staging, &StagingPage::serversWanted, server, &ServerPage::addServer);
    QObject::connect(staging, &StagingPage::readyChanged, transfer, &TransferPage::look);
    QObject::connect(staging, &StagingPage::pageWanted, staging, [window, transfer](const QString& key) {
        if (key.startsWith(QLatin1String("transfer"))) transfer->showTab(TransferPage::SendFiles);   // (where the method and Start are)
        if (*window) (*window)->showPage(key.section(QLatin1Char('/'), 0, 0));
    });
    QObject::connect(overview, &OverviewPage::serverEditWanted, server, &ServerPage::editServer);
    QObject::connect(docker, &DockerPage::serverEditWanted, server, &ServerPage::editServer);
    // A server that is open on one page opens by itself on the others, too.
    const auto inUse = [&s](const QString& name) {
        return std::any_of(s.servers.cbegin(), s.servers.cend(), [&name](const core::SshProfile& p) { return p.name == name && SshConnection::isAnyOpen(p); });
    };
    docker->setInUse(inUse);
    QObject::connect(overview, &OverviewPage::pageWanted, overview, [window](const QString& key) {
        if (*window) (*window)->showPage(key);
    });
    overview->setTailscale([tailscale] {
        OverviewPage::Side side;
        const core::TailscaleStatus& now = tailscale->net().here();
        side.known = now.ok;
        side.on = now.state == QLatin1String("Running");
        side.state = side.on ? QStringLiteral("On") : now.state == QLatin1String("NeedsLogin") ? QStringLiteral("Not Signed In") : QStringLiteral("Off");
        const auto online = std::count_if(now.peers.cbegin(), now.peers.cend(), [](const core::TailscaleDevice& d) { return d.online; });
        if (side.on) side.detail = QStringLiteral("%1 of %2 connected").arg(online + 1).arg(now.peers.size() + 1);   // (this PC is one)
        return side;
    });
    overview->setVpn([vpn] {
        const VpnPage::Now now = vpn->now();
        return OverviewPage::Side{now.known, now.on, now.busy, now.state, now.place.isEmpty() ? now.name : QStringLiteral("%1, %2").arg(now.name, now.place)};
    });
    QObject::connect(overview, &OverviewPage::vpnWanted, vpn, &VpnPage::power);
    auto* jellyfin = new JellyfinPage(s);
    QObject::connect(jellyfin, &JellyfinPage::fileWanted, server, [server, window](const QString& path) {
        if (*window) (*window)->showPage(QStringLiteral("server"));
        server->showJellyfinPath(path);
    });
    overview->setJellyfin([jellyfin] {
        using namespace core::jelly;
        const JellyfinClient& c = jellyfin->client();
        OverviewPage::Jellyfin j;
        j.known = c.state() == JellyfinClient::Ready;
        j.hint = c.isSignedIn() ? c.problem() : QStringLiteral("Sign in on the Jellyfin page to see who is watching.");
        j.version = c.info().version;
        if (c.has(JellyfinClient::Counts)) j.libraries = countsText(c.counts());
        for (const Session& one : c.sessions())
            if (one.on) j.watching << OverviewPage::Watcher{fullName(one.item), QStringList{one.user, one.device}.join(one.user.isEmpty() || one.device.isEmpty() ? QString() : QStringLiteral(" on ")), QStringLiteral("%1 of %2\n%3").arg(clock(one.at), clock(one.item.ticks), how(one)), one.item.ticks > 0 ? double(one.at) / double(one.item.ticks) : -1, one.paused};
        return j;
    });
    QObject::connect(overview, &OverviewPage::watchingWanted, jellyfin, &JellyfinPage::lookForOverview);
    staging->way()->setPages(transfer, torrents, &jellyfin->client());
    server->setLibraries([jellyfin] {
        QList<core::mediafolders::Library> l;
        if (jellyfin->client().isAdmin())
            for (const core::jelly::Library& x : jellyfin->client().libraries())
                if (const QString k = x.kind; k.isEmpty() || k == QLatin1String("movies") || k == QLatin1String("tvshows") || k == QLatin1String("music")) l << core::mediafolders::Library{x.name, k, x.folders};
        return l;
    });
    Alerts::it()->setJellyfin([jellyfin](const QString& address, std::function<void(bool)> then) { jellyfin->client().answers(address, std::move(then)); });
    auto* checks = new LibraryCheckPage(s);
    checks->setJellyfin(&jellyfin->client());
    checks->setInUse(inUse);
    checks->checker()->setHeld([server](const QString& name, const QStringList& paths) { return server->whyHeld(name, paths); });
    QObject::connect(server, &ServerPage::serversChanged, checks, &LibraryCheckPage::serversChanged);
    QObject::connect(network, &NetworkPage::serverEdited, checks, &LibraryCheckPage::serversChanged);
    QObject::connect(tailscale, &TailscalePage::serverEdited, checks, &LibraryCheckPage::serversChanged);
    QObject::connect(docker, &DockerPage::serverEdited, checks, &LibraryCheckPage::serversChanged);
    QObject::connect(checks, &LibraryCheckPage::serverEdited, server, &ServerPage::serversEdited);
    QObject::connect(checks, &LibraryCheckPage::serverEdited, overview, &OverviewPage::serversChanged);
    QObject::connect(checks, &LibraryCheckPage::serversWanted, server, &ServerPage::addServer);
    QObject::connect(checks, &LibraryCheckPage::serverEditWanted, server, &ServerPage::editServer);
    QObject::connect(checks, &LibraryCheckPage::pageWanted, checks, [window](const QString& key) {
        if (*window) (*window)->showPage(key);
    });
    QObject::connect(checks, &LibraryCheckPage::fileWanted, server, [server, window](const QString& name, const QString& path) {
        if (*window) (*window)->showPage(QStringLiteral("server"));
        server->showFileOf(name, path);
    });
    QObject::connect(server, &ServerPage::convertWanted, checks, [checks, window](const QString& name, const QString& path) {
        if (*window) (*window)->showPage(checks->key());
        checks->convertFile(name, path);
    });
    QObject::connect(checks, &LibraryCheckPage::torrentsWanted, torrents, [torrents, window](const QString& words) {
        if (*window) (*window)->showPage(QStringLiteral("torrents"));
        torrents->fillSearch(words);
    });
    QObject::connect(checks, &LibraryCheckPage::pluginsWanted, jellyfin, [jellyfin, window] {
        if (*window) (*window)->showPage(QStringLiteral("jellyfin"));
        jellyfin->go(QStringLiteral("plugins"));
    });
    QObject::connect(checks, &LibraryCheckPage::itemWanted, jellyfin, [jellyfin, window](const core::jelly::Item& item) {
        if (*window) (*window)->showPage(QStringLiteral("jellyfin"));
        jellyfin->open(item);
    });
    QObject::connect(checks, &LibraryCheckPage::playWanted, jellyfin, [jellyfin, window](const core::jelly::Item& item) {
        if (*window) (*window)->showPage(QStringLiteral("jellyfin"));
        jellyfin->actions().play(item, {}, true);
    });
    youtube->setJellyfinScan([jellyfin = QPointer<JellyfinPage>(jellyfin)](YouTubePage::Said said) { return jellyfin && jellyfin->scanAfter(std::move(said)); });
    // Asked only for a card that is there.
    QObject::connect(overview, &OverviewPage::lookWanted, overview, [overview, vpn, tailscale] {
        const DashGrid* cards = overview->board()->grid();
        if (cards->isShown(QStringLiteral("vpn"))) vpn->look();
        if (cards->isShown(QStringLiteral("tailscale")) || cards->isShown(QStringLiteral("connections"))) tailscale->lookForGuide();
    });
    auto* space = new SpacePage(s);
    QObject::connect(server, &ServerPage::serversChanged, space, &SpacePage::serversChanged);
    QObject::connect(network, &NetworkPage::serverEdited, space, &SpacePage::serversChanged);
    QObject::connect(tailscale, &TailscalePage::serverEdited, space, &SpacePage::serversChanged);
    QObject::connect(docker, &DockerPage::serverEdited, space, &SpacePage::serversChanged);
    QObject::connect(overview, &OverviewPage::serverEdited, space, &SpacePage::serversChanged);
    QObject::connect(overview, &OverviewPage::spaceWanted, space, [space, window](const QString& name, const QString& folder, const QString& title) {
        space->showDrive(name, folder, title);
        if (*window) (*window)->showPage(QStringLiteral("space"));
    });
    QObject::connect(space, &SpacePage::serverEdited, server, &ServerPage::serversEdited);
    QObject::connect(space, &SpacePage::serversWanted, server, &ServerPage::addServer);
    QObject::connect(space, &SpacePage::serverEditWanted, server, &ServerPage::editServer);
    space->setInUse(inUse);
    space->setHeld([server](const QString& name, const QStringList& paths) { return server->whyHeld(name, paths); });
    QObject::connect(space, &SpacePage::filesWanted, server, [server, window](const QString& name, const QString& path) {
        if (*window) (*window)->showPage(QStringLiteral("server"));
        server->showPath(name, path);
    });
    auto* backup = new BackupPage(s);
    QObject::connect(server, &ServerPage::serversChanged, backup, &BackupPage::serversChanged);
    QObject::connect(network, &NetworkPage::serverEdited, backup, &BackupPage::serversChanged);
    QObject::connect(tailscale, &TailscalePage::serverEdited, backup, &BackupPage::serversChanged);
    QObject::connect(docker, &DockerPage::serverEdited, backup, &BackupPage::serversChanged);
    QObject::connect(overview, &OverviewPage::serverEdited, backup, &BackupPage::serversChanged);
    QObject::connect(backup, &BackupPage::serverEdited, server, &ServerPage::serversEdited);
    QObject::connect(backup, &BackupPage::serversWanted, server, &ServerPage::addServer);
    QObject::connect(backup, &BackupPage::serverEditWanted, server, &ServerPage::editServer);
    backup->setInUse(inUse);
    backup->setJellyfin(&jellyfin->client());
    // Storage Cleanup, a tab of Storage Analyzer: on the Media Inspection page's server, with what was found there
    auto* room = new RoomPage(s, checks);
    room->runner()->setJellyfin(&jellyfin->client());
    room->runner()->setUses([torrents, &s, pages = QList<Page*>{server, transfer, staging, torrents, youtube}](const QString&) { return usesOf(torrents, s, pages); });
    QObject::connect(room, &RoomPage::serversWanted, server, &ServerPage::addServer);
    QObject::connect(room, &RoomPage::serverEditWanted, server, &ServerPage::editServer);
    QObject::connect(room, &RoomPage::pageWanted, room, [window](const QString& key) {
        if (*window) (*window)->showPage(key);
    });
    QObject::connect(room, &RoomPage::fileWanted, server, [server, window](const QString& name, const QString& path) {
        if (*window) (*window)->showPage(QStringLiteral("server"));
        server->showFileOf(name, path);
    });
    auto* storage = new StoragePage(s, space, room);
    auto* scheduler = new SchedulerPage(s, *console->host());        // one connection serves both
    QObject::connect(server, &ServerPage::serversChanged, scheduler, &SchedulerPage::serversChanged);
    QObject::connect(network, &NetworkPage::serverEdited, scheduler, &SchedulerPage::serversChanged);
    QObject::connect(tailscale, &TailscalePage::serverEdited, scheduler, &SchedulerPage::serversChanged);
    QObject::connect(docker, &DockerPage::serverEdited, scheduler, &SchedulerPage::serversChanged);
    QObject::connect(overview, &OverviewPage::serverEdited, scheduler, &SchedulerPage::serversChanged);
    QObject::connect(scheduler, &SchedulerPage::serversWanted, server, &ServerPage::addServer);
    QObject::connect(scheduler, &SchedulerPage::serverEditWanted, server, &ServerPage::editServer);
    QObject::connect(scheduler, &SchedulerPage::pageWanted, scheduler, [window](const QString& key) {
        if (*window) (*window)->showPage(key);
    });
    auto* guide = new GuidePage(s);
    guide->setState([&s, guide, server, torrents, tailscale, docker](const QString& name) { return guideState(name, guide->isVisible(), s, server, torrents, tailscale, docker); });
    QObject::connect(guide, &GuidePage::pageWanted, guide, [window](const QString& key) {
        if (*window) (*window)->showPage(key);
    });
    const auto typed = [&s, console, window](const QString& name, const QString& command) {
        const core::SshProfile* p = nullptr;
        for (const core::SshProfile& x : s.servers)
            if (!p || x.name == name) p = &x;
        if (*window) (*window)->showPage(QStringLiteral("console"));     // without a server, the page says to add one
        if (p) console->openTyped(*p, command);
    };
    QObject::connect(guide, &GuidePage::consoleWanted, console, [&s, typed](const QString& command) { typed(s.currentServer, command); });
    QObject::connect(overview, &OverviewPage::consoleWanted, console, [&s, typed](const QString& command) {
        typed(s.overviewServer.isEmpty() ? s.currentServer : s.overviewServer, command);
    });
    QObject::connect(overview, &OverviewPage::consoleOnWanted, console, typed);
    QObject::connect(Alerts::it(), &Alerts::shown, overview, [overview, window] {       // a notification was clicked
        overview->showTab(OverviewPage::HealthTab);
        if (*window) (*window)->showPage(QStringLiteral("overview"));
    });
    const auto showGuide = [guide, window](const QString& topic) {
        guide->showArticle(topic);
        if (*window) (*window)->showPage(QStringLiteral("guide"));
    };
    QObject::connect(server, &ServerPage::guideWanted, guide, showGuide);
    QObject::connect(overview, &OverviewPage::guideWanted, guide, showGuide);
    QObject::connect(docker, &DockerPage::guideWanted, guide, showGuide);
    QObject::connect(checks, &LibraryCheckPage::guideWanted, guide, showGuide);
    QObject::connect(space, &SpacePage::guideWanted, guide, showGuide);
    QObject::connect(backup, &BackupPage::guideWanted, guide, showGuide);
    QObject::connect(room, &RoomPage::guideWanted, guide, showGuide);
    QObject::connect(console, &ConsolePage::guideWanted, guide, showGuide);
    QObject::connect(scheduler, &SchedulerPage::guideWanted, guide, showGuide);
    overview->setPages({youtube, torrents, server, transfer, staging, docker, checks});
    // A job in the list: its page, a folder on a server (the Files page) or one of this PC.
    QObject::connect(Jobs::it(), &Jobs::wanted, server, [server, window](const QString& page, const QString& name, const QString& place) {
        if (!*window) return;
        if (name.isEmpty() && !place.isEmpty() && QFileInfo::exists(place)) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(place));
            return;
        }
        (*window)->showPage(name.isEmpty() ? page : QStringLiteral("server"));
        if (!name.isEmpty()) server->showPath(name, place);
    });
    return {torrents, transfer, server, checks, storage, scheduler, backup, overview, console, network, vpn, tailscale, docker, jellyfin, guide};
}

// The made-up channels are saved to the library folder of the settings, or to the system's Videos folder.
core::ChannelOptions sampleDefaults(const Settings& s)
{
    core::ChannelOptions d = s.defaults;
    if (d.folder.isEmpty())
        d.folder = QDir(QStandardPaths::writableLocation(QStandardPaths::MoviesLocation)).filePath(QStringLiteral("YouTube"));
    return d;
}

QList<core::Channel> sampleChannels(const Settings& s)
{
    QList<core::Channel> l = core::sampleChannels(sampleDefaults(s));
    core::sampleTimes(l, QDateTime::currentDateTime());
    return l;
}

// A made-up download folder for pictures: release-style names, tiny files.
void makeSampleStaging(const QString& root)
{
    const QStringList files = {
        QStringLiteral("Night.of.the.Living.Dead.1968.1080p.BluRay.x264-GRP/Night.of.the.Living.Dead.1968.1080p.BluRay.x264-GRP.mkv"),
        QStringLiteral("Night.of.the.Living.Dead.1968.1080p.BluRay.x264-GRP/Subs/English.srt"),
        QStringLiteral("Night.of.the.Living.Dead.1968.1080p.BluRay.x264-GRP/Sample/sample.mkv"),
        QStringLiteral("The General (1926) [1080p] [BluRay] [YTS.MX]/The.General.1926.1080p.BluRay.x264-[YTS.MX].mp4"),
        QStringLiteral("www.Torrenting.com - Nosferatu 1922 720p WEBRip x264-GRP.mkv"),
        QStringLiteral("Bonanza (1959) Season 1 S01 (1080p WEB-DL x265 10bit)/Bonanza (1959) - S01E01 - A Rose for Lotta (1080p).mkv"),
        QStringLiteral("Bonanza (1959) Season 1 S01 (1080p WEB-DL x265 10bit)/Bonanza (1959) - S01E02 - Death on Sun Mountain (1080p).mkv"),
        QStringLiteral("Bonanza (1959) Season 1 S01 (1080p WEB-DL x265 10bit)/Bonanza (1959) - S01E03 - The Newcomers (1080p).mkv"),
        QStringLiteral("home_movie_final_v2.mp4")};
    for (const QString& f : files) {
        const QString p = QDir(root).filePath(f);
        QDir().mkpath(QFileInfo(p).absolutePath());
        QFile out(p);
        if (out.open(QIODevice::WriteOnly)) out.write(QByteArray(1024, 'x'));
    }
}

// --screenshot FILE.png: the window (or a dialog) painted off-screen with throwaway settings, saved, and the app quits.
// Never a dialog on the screen in this mode, even on bad input: problems go to stderr and the exit code.
int screenshot(QApplication& app, const QCommandLineParser& cli)
{
    const QString out = cli.value(QStringLiteral("screenshot"));
    QTemporaryDir tmp;
    if (qEnvironmentVariableIsSet("YTA_KEEP_TEMP")) tmp.setAutoRemove(false);   // the test scripts: nothing deleted
    if (!tmp.isValid() || appdata::resolve(tmp.path(), nullptr).isEmpty()) {
        fprintf(stderr, "Can't make a temporary app data folder\n");
        return 2;
    }
    secrets::hideAll();
    Settings s;
    if (cli.isSet(QStringLiteral("theme"))) {
        s.theme = cli.value(QStringLiteral("theme"));
        if (!themes::find(s.theme)) {
            fprintf(stderr, "Unknown theme: %s\n", qPrintable(s.theme));
            return 2;
        }
    }
    if (cli.isSet(QStringLiteral("fold"))) s.foldedCards = cli.value(QStringLiteral("fold")).split(QLatin1Char(','));
    s.defaults.folder = QStringLiteral("D:/Media/YouTube");   // a tidy example path for pictures
    // The sample Downloads and source folders: in the temporary folder, or under --sample-root (a tidy path for pictures).
    const QString sampleRoot = cli.isSet(QStringLiteral("sample-root")) ? cli.value(QStringLiteral("sample-root")) : tmp.path();
    const QString staging = QDir(sampleRoot).filePath(QStringLiteral("Downloads"));
    makeSampleStaging(staging);
    s.links.staging = {staging};
    // Films and shows in folders of their own, and shows on two drives: what the card Folders is for.
    const QString media = QStringLiteral("Media Server");
    const core::links::Target films{media, QStringLiteral("/srv/media/Movies")}, shows{media, QStringLiteral("/srv/media/TV")},
        moreShows{media, QStringLiteral("/srv/archive/TV")};
    s.links.usualTargets = false;
    s.links.targets = {films, shows, moreShows};
    s.links.sources = {{QDir(sampleRoot).filePath(QStringLiteral("Ready for Jellyfin/Movies")), QStringLiteral("movies"), {films}},
                       {QDir(sampleRoot).filePath(QStringLiteral("Ready for Jellyfin/TV")), QStringLiteral("tv"), {shows, moreShows}}};
    s.page = cli.isSet(QStringLiteral("page")) ? cli.value(QStringLiteral("page")) : QStringLiteral("youtube");
    if (cli.isSet(QStringLiteral("torrent-engine"))) s.torrentEngine = cli.value(QStringLiteral("torrent-engine"));   // shown only, never started
    // Cards and panels: locked ones, Lock Cards, each column's cards (of the page shown), dragged widths.
    if (cli.isSet(QStringLiteral("lock"))) s.lockedCards = cli.value(QStringLiteral("lock")).split(QLatin1Char(','));
    s.lockCards = cli.isSet(QStringLiteral("lock-all"));
    s.sidebarHidden = cli.isSet(QStringLiteral("sidebar-hidden"));
    for (const bool left : {true, false}) {
        const QString opt = left ? QStringLiteral("left-cards") : QStringLiteral("right-cards");
        if (QStringList* order = s.cardOrder(s.page, left); order && cli.isSet(opt)) *order = cli.value(opt).split(QLatin1Char(','));
    }
    if (cli.isSet(QStringLiteral("left-width"))) s.setPanelWidth(s.page, cli.value(QStringLiteral("left-width")).toInt());
    if (cli.isSet(QStringLiteral("sidebar-width"))) s.setPanelWidth(QStringLiteral("sidebar"), cli.value(QStringLiteral("sidebar-width")).toInt());
    if (cli.isSet(QStringLiteral("files-view"))) s.filesView = cli.value(QStringLiteral("files-view"));
    s.filesCommandRow = !cli.isSet(QStringLiteral("files-quiet"));
    core::SampleEngine engine;
    engine.bytesPerSecond = 60.0 * 1024 * 1024;
    auto* youtube = new YouTubePage(s, &engine, nullptr);
    auto* stagingPage = new StagingPage(s);
    stagingPage->setImdbFolderForTests(QDir(tmp.path()).filePath(QStringLiteral("no-imdb")));
    core::SshProfile example;   // a server to show in pictures (never connected)
    example.name = QStringLiteral("Media Server");
    example.host = QStringLiteral("media.local");
    example.user = QStringLiteral("jellyfin");
    example.mediaFolder = QStringLiteral("/srv/media");
    s.servers << example;
    s.currentServer = example.name;
    const QDateTime seen = QDateTime::currentDateTime();
    for (const core::links::Target& t : {films, shows}) FolderFlow::it().setRoom(s, t, {442'000'000'000, QStringLiteral("/srv/media"), seen});
    FolderFlow::it().setRoom(s, moreShows, {1'810'000'000'000, QStringLiteral("/srv/archive"), seen});
    if (cli.isSet(QStringLiteral("alerts"))) Alerts::it()->showSample(QDateTime::currentDateTime());
    MainWindow* wp = nullptr;
    const QList<Page*> more = serverPages(s, &wp, youtube, stagingPage);
    MainWindow w(s, youtube, stagingPage, more);
    wp = &w;
    w.setAttribute(Qt::WA_DontShowOnScreen);
    youtube->setChannels(sampleChannels(s));
    if (cli.isSet(QStringLiteral("channel"))) youtube->selectChannel(cli.value(QStringLiteral("channel")).toInt());
    int width = 1500, height = 880;
    if (cli.isSet(QStringLiteral("size"))) {
        const QStringList wh = cli.value(QStringLiteral("size")).split(QLatin1Char('x'));
        if (wh.size() == 2) {
            width = wh.at(0).toInt();
            height = wh.at(1).toInt();
        }
    }
    w.resize(width, height);
    if (cli.isSet(QStringLiteral("way"))) {
        stagingPage->showTab(StagingPage::WayTab);
        stagingPage->wayView()->showSample(cli.value(QStringLiteral("way")) == QLatin1String("start"));
    }
    // The Tailscale and the Docker page never show the real network or server in a picture, and ask nobody for one.
    for (Page* p : more) {
        if (auto* tp = qobject_cast<TailscalePage*>(p)) tp->showSampleForScreenshot(cli.value(QStringLiteral("tailscale-tab")).toInt());
        if (auto* xp = qobject_cast<TransferPage*>(p); xp && cli.isSet(QStringLiteral("sync"))) {
            xp->showTab(TransferPage::SyncTab);
            xp->sync()->showSample(cli.value(QStringLiteral("sync")) == QLatin1String("compare") ? 1 : 0);
        }
        if (auto* dp = qobject_cast<DockerPage*>(p)) dp->showSampleForScreenshot(cli.value(QStringLiteral("docker-tab")).toInt());
        if (auto* op = qobject_cast<OverviewPage*>(p)) {
            op->showSampleForScreenshot();
            if (cli.isSet(QStringLiteral("alerts"))) op->showTab(OverviewPage::HealthTab);
        }
        if (auto* cp = qobject_cast<ConsolePage*>(p); cp && s.page == cp->key()) cp->showSampleForScreenshot();
        if (auto* sp = qobject_cast<StoragePage*>(p)) {
            const int tab = cli.value(QStringLiteral("space-tab")).toInt();
            sp->room()->showSampleForScreenshot(tab == StoragePage::Cleanup ? cli.value(QStringLiteral("room")) : QStringLiteral("nothing"));
            sp->space()->showSampleForScreenshot(qMin(tab, 1));
            sp->showTab(tab);
        }
        if (auto* bp = qobject_cast<BackupPage*>(p)) bp->showSampleForScreenshot();
        if (auto* sp = qobject_cast<SchedulerPage*>(p)) sp->showSampleForScreenshot();
        if (auto* vp = qobject_cast<VpnPage*>(p)) vp->showSampleForScreenshot(cli.value(QStringLiteral("vpn")), cli.value(QStringLiteral("vpn-tab")), cli.value(QStringLiteral("vpn-state")));
        if (auto* jp = qobject_cast<JellyfinPage*>(p)) jp->showSampleForScreenshot(cli.value(QStringLiteral("jellyfin")));
        if (auto* tp = qobject_cast<TorrentsPage*>(p); tp && cli.isSet(QStringLiteral("automatic"))) {
            tp->showAutomaticSample();
            tp->showTab(TorrentsPage::AutomaticTab);
        }
        if (auto* lp = qobject_cast<LibraryCheckPage*>(p)) lp->showSampleForScreenshot(cli.value(QStringLiteral("check")));
        if (auto* gp = qobject_cast<GuidePage*>(p); gp && cli.isSet(QStringLiteral("guide-article"))) gp->showArticle(cli.value(QStringLiteral("guide-article")));
    }
    w.show();
    if (cli.isSet(QStringLiteral("jobs"))) {
        sampleJobs(&w);
        w.jobsView()->open(false);
    }
    if (cli.isSet(QStringLiteral("download"))) youtube->startDownload();
    int rc = 1;
    int delay = cli.isSet(QStringLiteral("download")) ? 3500 : 900;
    QTimer::singleShot(delay, &w, [&] {
        if (cli.isSet(QStringLiteral("hover"))) youtube->hoverRowForShots(cli.value(QStringLiteral("hover")).toInt());
        for (Page* p : more) {
            if (auto* sp = qobject_cast<ServerPage*>(p); sp && cli.isSet(QStringLiteral("server-sample"))) sp->showSampleForScreenshot();
            if (auto* tp = qobject_cast<TorrentsPage*>(p); tp && cli.isSet(QStringLiteral("search-sample"))) tp->showSearchSampleForScreenshot();
            if (auto* op = qobject_cast<OverviewPage*>(p); op && cli.isSet(QStringLiteral("customize"))) op->board()->setCustomizing(true);
            if (auto* vp = qobject_cast<VpnPage*>(p); vp && cli.isSet(QStringLiteral("customize")) && s.page == vp->key() && vp->chosen() != QLatin1String("own")) vp->view(vp->chosen())->board()->setCustomizing(true);
            if (auto* jp = qobject_cast<JellyfinPage*>(p); jp && cli.isSet(QStringLiteral("customize")) && s.page == jp->key() && jp->shown()) jp->shown()->board()->setCustomizing(true);
        }
        QWidget* target = &w;
        SettingsDialog* dlg = nullptr;
        if (cli.isSet(QStringLiteral("settings-page"))) {
            dlg = new SettingsDialog(s, true, {}, nullptr, nullptr, &w, w.shortcuts());
            dlg->setAttribute(Qt::WA_DontShowOnScreen);
            dlg->showPage(SettingsDialog::Page(cli.value(QStringLiteral("settings-page")).toInt()));
            dlg->show();
            target = dlg;
        }
        for (SyncCompare* d : w.findChildren<SyncCompare*>()) target = d;
        for (roomparts::ExactList* d : w.findChildren<roomparts::ExactList*>()) target = d;
        QTimer::singleShot(250, &w, [&, target, dlg] {
            rc = target->grab().save(out) ? 0 : 1;
            if (rc != 0) fprintf(stderr, "Can't save %s\n", qPrintable(out));
            delete dlg;
            app.quit();
        });
    });
    app.exec();
    return rc;
}

// --self-check: the parts that a build could be missing without anyone noticing at the start. Used by the automatic
// builds on the finished program.
int selfCheck()
{
    bool all = true;
    QByteArray text;
    auto line = [&](const char* what, bool ok, const QString& detail) {
        all = all && ok;
        text += QByteArray(ok ? "ok       " : "MISSING  ") + what + (detail.isEmpty() ? QByteArray() : ": " + detail.toUtf8()) + '\n';
    };
    line("SQLite (the IMDb title list)", QSqlDatabase::isDriverAvailable(QStringLiteral("QSQLITE")), QString());
    line("HTTPS", QSslSocket::supportsSsl(), QStringLiteral("%1, %2").arg(QSslSocket::activeBackend(), QSslSocket::sslLibraryVersionString()));
    const QList<QByteArray> formats = QImageReader::supportedImageFormats();
    line("JPEG pictures", formats.contains("jpeg"), QString());
    line("WebP pictures", true, formats.contains("webp") ? QString() : QStringLiteral("not in this build, so one's own are shown after Save"));   // (Qt for Linux may have none)
    line("SVG pictures", formats.contains("svg") && !QIcon(QStringLiteral(":/icon.svg")).pixmap(32, 32).isNull(), QString());
    {
        QTemporaryDir tmp;
        BuiltinOptions o;
        o.stateFolder = tmp.path();
        o.defaultSave = tmp.path();
        o.loopbackOnly = true;   // nothing leaves this computer
        BuiltinTorrents engine;
        engine.setOptions(o);
        bool ok = false;
        QString error;
        engine.start([&](bool started, const QString& e) { ok = started; error = e; });
        line("Built-in torrent engine", ok, ok ? QStringLiteral("libtorrent ") + BuiltinTorrents::libraryVersion() : error);
        engine.stop();
    }
    line("SSH", core::SshSession::libraryWorks(), core::SshSession::libraryVersion());
    QFile out;
    if (out.open(stdout, QIODevice::WriteOnly)) out.write(text);
    return all ? 0 : 1;
}

#ifdef Q_OS_LINUX
// The AppImage has Qt's X11 plugin (and the invisible one), not Wayland's: many Wayland desktops tell every Qt program
// to use Wayland, and Qt would then give up at the start. On Wayland the app runs through XWayland instead.
bool chooseDisplayPlugin()
{
    const QByteArray asked = qgetenv("QT_QPA_PLATFORM").toLower();
    if (!asked.isEmpty() && !asked.startsWith("wayland")) return true;   // "offscreen", "xcb", ...: the caller's choice
    if (!qEnvironmentVariableIsEmpty("DISPLAY")) {
        qputenv("QT_QPA_PLATFORM", "xcb");
        return true;
    }
    fprintf(stderr, "%s needs an X11 display, and none was found (DISPLAY isn't set).\n"
                    "On a Wayland session it runs through XWayland: turn XWayland on in the desktop's settings,\n"
                    "or choose an \"X11\" or \"Xorg\" session at the login screen.\n", APP_NAME);
    return false;
}

// The AppImage brings Ubuntu's OpenSSL, which looks for the certificate authorities where Ubuntu keeps them. On other
// systems (Fedora, openSUSE, Arch) they're elsewhere, and the torrent engine would refuse every HTTPS tracker.
void findCertificates()
{
    if (!qEnvironmentVariableIsEmpty("SSL_CERT_FILE") || !qEnvironmentVariableIsEmpty("SSL_CERT_DIR")) return;
    if (QFile::exists(QStringLiteral("/usr/lib/ssl/certs/ca-certificates.crt"))) return;
    for (const char* file : {"/etc/ssl/certs/ca-certificates.crt", "/etc/pki/tls/certs/ca-bundle.crt",
                             "/etc/ssl/ca-bundle.pem", "/etc/ssl/cert.pem"})
        if (QFile::exists(QString::fromLatin1(file))) {
            qputenv("SSL_CERT_FILE", file);
            return;
        }
}
#endif

}  // namespace

int main(int argc, char* argv[])
{
#ifdef Q_OS_LINUX
    const bool platformAsked = qEnvironmentVariableIsSet("QT_QPA_PLATFORM");
    const QByteArray platform = qgetenv("QT_QPA_PLATFORM");
    if (!chooseDisplayPlugin()) return 1;   // before QApplication: a plain message instead of a crash
    findCertificates();
#endif
    QApplication app(argc, argv);
#ifdef Q_OS_LINUX
    // That was for this program alone: what it starts (the browser, the file manager) chooses for itself.
    if (platformAsked) qputenv("QT_QPA_PLATFORM", platform);
    else qunsetenv("QT_QPA_PLATFORM");
    QGuiApplication::setDesktopFileName(QStringLiteral(APP_NAME));   // the desktop's menu entry, for its icon in the dock
#endif
    QApplication::setApplicationName(QStringLiteral(APP_NAME));
    QApplication::setOrganizationName(QStringLiteral(APP_ORG));
    QApplication::setApplicationVersion(QStringLiteral(APP_VERSION));
    themes::installStyle();
#ifdef Q_OS_WIN
    QApplication::setFont(QFont(QStringLiteral("Segoe UI"), 10));
#else
    QFont font = QApplication::font();   // the desktop's own
    font.setPointSize(10);
    QApplication::setFont(font);
#endif

    QCommandLineParser cli;
    cli.setApplicationDescription(QStringLiteral("Downloads media, names it for Jellyfin, sends it to the server and looks after that server."));
    cli.addHelpOption();
    cli.addVersionOption();
    cli.addOption({QStringLiteral("data-folder"), QStringLiteral("Use this app data folder for this run only."), QStringLiteral("folder")});
    cli.addOption({QStringLiteral("screenshot"), QStringLiteral("Paint the window off-screen into a PNG file and quit."), QStringLiteral("file")});
    cli.addOption({QStringLiteral("theme"), QStringLiteral("With --screenshot: the theme's key."), QStringLiteral("key")});
    cli.addOption({QStringLiteral("size"), QStringLiteral("With --screenshot: the window's size, such as 1500x880."), QStringLiteral("WxH")});
    cli.addOption({QStringLiteral("page"), QStringLiteral("With --screenshot: the page shown (youtube, staging)."), QStringLiteral("key")});
    cli.addOption({QStringLiteral("torrent-engine"), QStringLiteral("With --screenshot: the Torrents page's engine (qbittorrent, builtin)."), QStringLiteral("key")});
    cli.addOption({QStringLiteral("sample-root"), QStringLiteral("With --screenshot: where the sample Downloads and source folders are made."), QStringLiteral("folder")});
    cli.addOption({QStringLiteral("channel"), QStringLiteral("With --screenshot: the channel to show (0 is the first)."), QStringLiteral("n")});
    cli.addOption({QStringLiteral("hover"), QStringLiteral("With --screenshot: show the thumbnail of this row."), QStringLiteral("row")});
    cli.addOption({QStringLiteral("fold"), QStringLiteral("With --screenshot: cards to fold, as page/TITLE."), QStringLiteral("titles")});
    cli.addOption({QStringLiteral("lock"), QStringLiteral("With --screenshot: cards locked one by one, as page/TITLE."), QStringLiteral("titles")});
    cli.addOption({QStringLiteral("lock-all"), QStringLiteral("With --screenshot: Lock Cards on.")});
    cli.addOption({QStringLiteral("sidebar-hidden"), QStringLiteral("With --screenshot: the sidebar folded away.")});
    cli.addOption({QStringLiteral("left-cards"), QStringLiteral("With --screenshot: the left column's cards of the page shown, top to bottom."), QStringLiteral("titles")});
    cli.addOption({QStringLiteral("right-cards"), QStringLiteral("With --screenshot: the right column's cards of the page shown, top to bottom."), QStringLiteral("titles")});
    cli.addOption({QStringLiteral("left-width"), QStringLiteral("With --screenshot: the left column's width (px) on the page shown."), QStringLiteral("px")});
    cli.addOption({QStringLiteral("sidebar-width"), QStringLiteral("With --screenshot: the sidebar's width (px)."), QStringLiteral("px")});
    cli.addOption({QStringLiteral("download"), QStringLiteral("With --screenshot: a download running.")});
    cli.addOption({QStringLiteral("files-view"), QStringLiteral("With --server-sample: details, list, small, medium, large, extralarge, columns or gallery."), QStringLiteral("view")});
    cli.addOption({QStringLiteral("files-quiet"), QStringLiteral("With --server-sample: the look without tabs and commands.")});
    cli.addOption({QStringLiteral("server-sample"), QStringLiteral("With --screenshot: the Files page with made-up folders.")});
    cli.addOption({QStringLiteral("automatic"), QStringLiteral("With --screenshot --page torrents: its second tab, with made-up feeds and rules.")});
    cli.addOption({QStringLiteral("search-sample"), QStringLiteral("With --screenshot: the Torrents page's search with made-up results.")});
    cli.addOption({QStringLiteral("alerts"), QStringLiteral("With --screenshot --page overview, or --sample: Health and Alerts with a made-up server.")});
    cli.addOption({QStringLiteral("customize"), QStringLiteral("With --screenshot: the Overview, the VPN or the Jellyfin page while its cards are customized.")});
    cli.addOption({QStringLiteral("vpn"), QStringLiteral("With --screenshot --page vpn: express, windscribe or own."), QStringLiteral("key"), QStringLiteral("express")});
    cli.addOption({QStringLiteral("vpn-tab"), QStringLiteral("With --screenshot --page vpn: vpn, locations, speed, protection, account or settings."), QStringLiteral("id"), QStringLiteral("vpn")});
    cli.addOption({QStringLiteral("vpn-state"), QStringLiteral("With --screenshot --page vpn: on, off, signin or missing."), QStringLiteral("state"), QStringLiteral("on")});
    cli.addOption({QStringLiteral("jellyfin"), QStringLiteral("With --screenshot --page jellyfin: home, library/movies, search/keaton, item/The General, users ... or sign-in."), QStringLiteral("place"), QStringLiteral("home")});
    cli.addOption({QStringLiteral("room"), QStringLiteral("With --screenshot --page space --space-tab 2: nothing, chosen, list or empty."), QStringLiteral("place")});
    cli.addOption({QStringLiteral("check"), QStringLiteral("With --screenshot --page librarycheck: names, facts, episodes, twice, leftover, subtitles, heavy, ignored, compare, rename, trash, convert, convertall, converting, findsubtitles or findall."), QStringLiteral("place")});
    cli.addOption({QStringLiteral("way"), QStringLiteral("With --screenshot --page staging: On the Way to Jellyfin with made-up files, or as it is the first time (files, start)."), QStringLiteral("what")});
    cli.addOption({QStringLiteral("sync"), QStringLiteral("With --screenshot --page transfer: Sync Folders with made-up pairs, or its Compare window (pairs, compare)."), QStringLiteral("what")});
    cli.addOption({QStringLiteral("docker-tab"), QStringLiteral("With --screenshot: the Docker page's tab (0: Containers ... 4: Networks)."), QStringLiteral("number")});
    cli.addOption({QStringLiteral("space-tab"), QStringLiteral("With --screenshot: Storage Analyzer's tab (0: Tree View, 1: File View, 2: Storage Cleanup)."), QStringLiteral("number")});
    cli.addOption({QStringLiteral("tailscale-tab"), QStringLiteral("With --screenshot: the Tailscale page's tab (0: Machines ... 6: Settings)."), QStringLiteral("number")});
    cli.addOption({QStringLiteral("guide-article"), QStringLiteral("With --screenshot --page guide: the article shown (server, anywhere ...)."), QStringLiteral("id")});
    cli.addOption({QStringLiteral("settings-page"), QStringLiteral("With --screenshot: the Settings window at this page."), QStringLiteral("n")});
    cli.addOption({QStringLiteral("jobs"), QStringLiteral("With --screenshot or --sample: made-up jobs in the list of jobs.")});
    cli.addOption({QStringLiteral("sample"), QStringLiteral("Open made-up sample channels whose downloads are only simulated (nothing is saved).")});
    cli.addOption({QStringLiteral("update-all"), QStringLiteral("Check every channel and download what's chosen, with no window, then quit "
                                                                "(for Windows' Task Scheduler or cron). The log goes to update-all.log in the app data folder.")});
    cli.addOption({QStringLiteral("self-check"), QStringLiteral("Check that every part of the program is there (SQLite, HTTPS, pictures, torrents, SSH), print the result, and quit.")});
    cli.process(app);

    if (cli.isSet(QStringLiteral("self-check"))) return selfCheck();
    if (cli.isSet(QStringLiteral("screenshot"))) return screenshot(app, cli);

    const bool unattended = cli.isSet(QStringLiteral("update-all"));
    // The first start since the app was renamed: the settings of its old name are copied. Not in a trial run, and not
    // with a data folder of its own.
    appdata::TakenOver takenOver;
    if (!cli.isSet(QStringLiteral("data-folder")) && !cli.isSet(QStringLiteral("sample"))) takenOver = appdata::takeOverOldName();
    if (unattended) {
#ifdef Q_OS_WIN
        // A Windows program with a window prints nothing; started from a console, it prints there.
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            freopen("CONOUT$", "w", stdout);
            freopen("CONOUT$", "w", stderr);
        }
#endif
        // Never the first-run window here: an unattended run needs the folder chosen before.
        const QString remembered = cli.isSet(QStringLiteral("data-folder")) ? cli.value(QStringLiteral("data-folder")) : appdata::rememberedChoice();
        if (remembered.isEmpty() || remembered == QLatin1String("<none>")) {
            fprintf(stderr, "No app data folder chosen yet: start " APP_NAME " once normally first.\n");
            return 2;
        }
        if (appdata::resolve(remembered, nullptr).isEmpty()) {
            fprintf(stderr, "Can't use the app data folder %s\n", qPrintable(remembered));
            return 2;
        }
    } else {
        themes::apply(themes::forChoice(Settings().theme));   // the first start asks for the folder before the window is there
        if (appdata::resolve(cli.value(QStringLiteral("data-folder")), nullptr).isEmpty()) return 0;   // cancelled
    }
    // Beside the clock it can't be seen that it runs already: started again, that one comes back.
    OneCopy one(appdata::isTemporary() ? QString() : appdata::folder());
    const auto noteUpdate = [](const QString& text) {              // (as the page's own lines in this file)
        QFile f(QDir(appdata::folder()).filePath(QStringLiteral("update-all.log")));
        if (f.open(QIODevice::Append | QIODevice::Text)) f.write((QDateTime::currentDateTime().toString(Qt::ISODate) + QStringLiteral("  ") + text + QLatin1Char('\n')).toUtf8());
        fprintf(stdout, "%s\n", text.toLocal8Bit().constData());
    };
    if (!cli.isSet(QStringLiteral("sample")) && one.another(unattended ? OneCopy::As::Update : OneCopy::As::Window)) {
        if (unattended) noteUpdate(QStringLiteral(APP_NAME " is open already, so its window does the update."));
        return 0;
    }
    Settings settings;
    settings.load(appdata::settingsFile());
    // A server already trusted with OpenSSH on this PC (`ssh user@host`) isn't asked about again; the file is only read.
    core::SshSession::setAlsoTrusted(QDir::home().filePath(QStringLiteral(".ssh/known_hosts")));

    Tools tools(QDir(appdata::folder()).filePath(QStringLiteral("tools")));
    core::YtDlpEngine realEngine;
    core::SampleEngine sampleEngine;
    const bool sample = cli.isSet(QStringLiteral("sample"));
    core::Engine* engine = sample ? static_cast<core::Engine*>(&sampleEngine) : &realEngine;
    realEngine.setTools(tools.paths());
    realEngine.setWorkFolder(QDir(appdata::folder()).filePath(QStringLiteral("work")));

    if (unattended) {
        const QList<core::Channel> channels = core::loadChannels(QDir(appdata::folder()).filePath(QStringLiteral("channels.json")), settings.defaults);
        // With nobody there, nothing is done with half of what the user has set.
        if (const QStringList wrong = core::kept::takeUntold(); !wrong.isEmpty()) {
            for (const QString& line : wrong) noteUpdate(line);
            return 2;
        }
        YouTubePage page(settings, engine, &tools);
        page.setChannels(channels);
        QObject::connect(&one, &OneCopy::windowWanted, &page, &YouTubePage::handOver);
        QObject::connect(&page, &YouTubePage::unattendedDone, &app, [&app](int code) { app.exit(code); });
        QTimer::singleShot(0, &page, [&page] { page.runUnattended(); });
        return app.exec();
    }

    if (!sample) {
        Tray::use(Tray::real());               // everything else has a stand-in that shows nothing
        Jobs::it()->setFile(QDir(appdata::folder()).filePath(QStringLiteral("jobs.json")));
    }
    // The watching of the servers (Alerts.h). Its options are the settings', so it comes before the pages.
    if (sample && cli.isSet(QStringLiteral("alerts"))) {
        Alerts::it()->showSample(QDateTime::currentDateTime());
    } else {
        Alerts::it()->setSaver([&settings] { settings.save(appdata::settingsFile()); });
        Alerts::it()->setSettings(&settings);
        if (!sample || cli.isSet(QStringLiteral("data-folder"))) Alerts::it()->setFile(QDir(appdata::folder()).filePath(QStringLiteral("alerts.json")));
        QObject::connect(Jobs::it(), &Jobs::optionsChanged, Alerts::it(), &Alerts::optionsChanged);
    }
    auto* youtube = new YouTubePage(settings, engine, sample ? nullptr : &tools);
    auto* staging = new StagingPage(settings);
    MainWindow* wp = nullptr;
    const QList<Page*> more = serverPages(settings, &wp, youtube, staging, sample ? nullptr : &tools);
    MainWindow w(settings, youtube, staging, more);
    wp = &w;
    QObject::connect(&one, &OneCopy::startedAgain, &w, &MainWindow::comeBack);
    QObject::connect(&one, &OneCopy::updateWanted, youtube, &YouTubePage::updateAll);
    if (sample) youtube->setChannels(sampleChannels(settings));
    else youtube->setChannels(core::loadChannels(QDir(appdata::folder()).filePath(QStringLiteral("channels.json")), settings.defaults));
    w.show();
    if (sample && cli.isSet(QStringLiteral("jobs"))) sampleJobs(&w);
    if (const QString line = appdata::describe(takenOver); !line.isEmpty()) w.log(line);
    if (settings.layoutTidied)
        w.log(QStringLiteral("The cards and the columns are back in their usual places, this once, so that everything fits the "
                             "window. Arrange them as you like: they stay that way from now on."));
    // The chosen torrent engine connects by itself (the built-in one picks up its torrents where they stopped).
    for (Page* p : more) {
        auto* t = qobject_cast<TorrentsPage*>(p);
        if (!t) continue;
        if (sample) {
            t->showAutomaticSample();
            continue;
        }
        QTimer::singleShot(0, t, &TorrentsPage::startIfChosen);
        const auto jp = std::find_if(more.cbegin(), more.cend(), [](Page* x) { return qobject_cast<JellyfinPage*>(x); });
        t->startAutomatic(appdata::folder().isEmpty() ? QString() : QDir(appdata::folder()).filePath(QStringLiteral("auto_downloads.json")), jp == more.cend() ? nullptr : &static_cast<JellyfinPage*>(*jp)->client());
    }
    core::kept::setTeller([&w](const QString& text) { w.trouble(text); });      // (what couldn't be read at the start, too)
    if (one.tookOver()) QTimer::singleShot(0, youtube, &YouTubePage::updateAll);      // where the unattended one stopped
    Alerts::it()->start();
    const int code = app.exec();
    core::kept::setTeller({});
    Alerts::it()->stop();
    Tray::use({});                             // the icon goes while there still is an application
    if (appdata::changing()) {
        if (const QString wrong = appdata::takeNext(); !wrong.isEmpty()) QMessageBox::warning(nullptr, QStringLiteral("App Data Folder"), wrong);
        const QString image = qEnvironmentVariable("APPIMAGE");      // (on Linux the program itself lies in a folder that goes with it)
        QProcess::startDetached(image.isEmpty() ? QCoreApplication::applicationFilePath() : image, appdata::startArguments());
    }
    return code;
}
