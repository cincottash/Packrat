// Where on its page something is put right (Fixes.h): one leadTo() for each page, all of them here, and the server each of
// them works with. The window has shown the page already, unless it's a window of its own that opens over whatever is there.
#include "AutoTab.h"
#include "BackupPage.h"
#include "BackupRunner.h"
#include "DockerPage.h"
#include "Fixes.h"
#include "FlowView.h"
#include "FolderFlow.h"
#include "JellyfinPage.h"
#include "LibraryCheckPage.h"
#include "NetworkPage.h"
#include "OverviewPage.h"
#include "PathField.h"
#include "RoomPage.h"
#include "LibraryChecker.h"
#include "SchedulerPage.h"
#include "Scheduler.h"
#include "ServerPage.h"
#include "SpacePage.h"
#include "StagingPage.h"
#include "SyncFolders.h"
#include "TailscalePage.h"
#include "TorrentsPage.h"
#include "TransferPage.h"
#include "VpnPage.h"
#include "YouTubePage.h"

#include <QComboBox>
#include <QLineEdit>

using fixes::At;

static QString nameOrNone(const core::SshProfile* p) { return p ? p->name : QString(); }

QString BackupPage::serverInUse() const { return nameOrNone(m_runner->server()); }
QString DockerPage::serverInUse() const { return nameOrNone(server()); }
QString LibraryCheckPage::serverInUse() const { return nameOrNone(server()); }
QString OverviewPage::serverInUse() const { return nameOrNone(server()); }
QString RoomPage::serverInUse() const { return nameOrNone(m_checks->server()); }
QString SchedulerPage::serverInUse() const { return m_jobs->name(); }
QString SpacePage::serverInUse() const { return nameOrNone(server()); }
QString TransferPage::serverInUse() const
{
    for (const core::links::Target& t : m_links.targets)
        if (const core::SshProfile* p = FolderFlow::server(m_s, t.server)) return nameOrNone(p);
    return nameOrNone(nullptr);
}

bool ServerPage::leadTo(const fixes::Place& p)
{
    if (fixes::isServers(p.at)) {
        // Another page's server isn't this one's: the window has found out which (MainWindow::goTo). From this page itself: its own.
        editServerAt(fixes::serverOf(p, m_s.servers, m_s.currentServer), p.at);
        return true;
    }
    if (p.at == At::AddServer) {
        addServer();
        return true;
    }
    if (p.at != At::ServerSignIn || !isVisible()) return false;
    goTo(fixes::serverOf(p, m_s.servers, m_s.currentServer), {});
    return true;
}

bool JellyfinPage::leadTo(const fixes::Place& p)
{
    if ((p.at != At::JellyfinSignIn && p.at != At::JellyfinAddress) || !isVisible()) return false;
    // Signed in already, but not as an administrator: the menu of the account is where that is changed, and the page shows it.
    if (m_c->state() == JellyfinClient::SignedOut) m_signIn->askName(p.at == At::JellyfinAddress);
    return true;
}

void JellySignIn::askName(bool address)
{
    fixes::focus(address || m_server->text().trimmed().isEmpty() ? m_server : m_name->text().trimmed().isEmpty() ? m_name : m_password);
}

bool YouTubePage::leadTo(const fixes::Place& p)
{
    if ((p.at != At::AddChannel && p.at != At::ChannelFolder) || !isVisible()) return false;
    if (p.at == At::AddChannel || !current()) reveal(m_urlEdit);
    else reveal(m_csFolder);
    return true;
}

bool StagingPage::leadTo(const fixes::Place& p)
{
    if ((p.at != At::StagingFolder && p.at != At::SourceFolder) || !isVisible()) return false;
    showTab(FilesTab);
    reveal(m_flow->placeFor(p.at == At::SourceFolder ? FlowBox::Source : FlowBox::Staging));
    return true;
}

bool TorrentsPage::leadTo(const fixes::Place& p)
{
    if (p.at < At::TorrentSignIn || p.at > At::TorrentFeeds || !isVisible()) return false;
    if (p.at == At::TorrentFeeds) {
        showTab(AutomaticTab);
        return true;
    }
    showTab(ListTab);
    QWidget* field = p.at == At::TorrentSaveTo ? static_cast<QWidget*>(m_saveTo) : p.at == At::TorrentPort ? static_cast<QWidget*>(m_port)
                     : p.at == At::TorrentConnection                               ? static_cast<QWidget*>(m_connection)
                     : p.text.contains(QLatin1String("address"))                   ? m_url
                     : m_user->text().trimmed().isEmpty()                          ? m_user
                                                                                   : m_password;
    reveal(field->isHidden() ? m_engineCombo : field);               // (the other engine is chosen now)
    return true;
}

bool TransferPage::leadTo(const fixes::Place& p)
{
    using At = fixes::At;                                            // (the page has an At of its own)
    if ((p.at != At::TransferMethod && p.at != At::TargetFolder && p.at != At::SyncPair) || !isVisible()) return false;
    if (p.at == At::TargetFolder) {
        showTab(SendFiles);
        reveal(m_flow->placeFor(FlowBox::Target));
        return true;
    }
    if (p.at == At::TransferMethod) {
        showTab(SendFiles);
        reveal(m_method);
        return true;
    }
    showTab(SyncTab);
    for (const SyncPair& x : std::as_const(m_s.syncPairs))
        if (p.item.isEmpty() ? m_sync->problem(x) == p.text : x.id == p.item) {
            m_sync->editPair(x.id);
            break;
        }
    return true;
}

bool NetworkPage::leadTo(const fixes::Place& p)
{
    if ((p.at != At::ProxySignIn && p.at != At::DuckDns) || !isVisible()) return false;
    if (p.at == At::DuckDns) reveal(m_duckDomains->text().trimmed().isEmpty() ? m_duckDomains : m_duckToken);
    else reveal(m_npmUrl->text().trimmed().isEmpty() ? m_npmUrl : m_npmEmail->text().trimmed().isEmpty() ? m_npmEmail : m_npmPassword);
    return true;
}

bool TailscalePage::leadTo(const fixes::Place& p)
{
    if (p.at != At::TailscaleKey || !isVisible()) return false;
    connectWithKey();
    return true;
}

bool VpnPage::leadTo(const fixes::Place& p)
{
    if (p.at != At::VpnSignIn || !isVisible()) return false;
    if (!p.item.isEmpty()) choose(p.item);
    return true;
}

bool BackupPage::leadTo(const fixes::Place& p)
{
    if ((p.at != At::BackupFolder && p.at != At::BackupPassword) || !isVisible()) return false;
    if (p.at == At::BackupFolder) reveal(m_folder);
    else setPassword();
    return true;
}
