#include "Fixes.h"

#include "core/Ssh.h"

#include <QAbstractButton>
#include <QAbstractScrollArea>
#include <QApplication>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QScrollArea>
#include <QTimer>

namespace fixes {
namespace {

struct Line {
    At at;
    const char* says;                          // what its texts have in common; the first line that fits counts
};
// Parts of whole sentences, never single words: "password" alone is in many a text that is about something else.
constexpr Line kLines[] = {
    // Servers
    {At::ServerMediaFolder, "doesn't know where the films are on|has no media folder|media folder isn't set"},
    {At::TorrentSignIn, "qBittorrent refused the user name|answers at this address, not qBittorrent"},
    {At::ServerAddress, "This server has no address yet|can't be found \\(check the address\\)|Another machine answers at .* isn't your server's"},
    {At::ServerPort, "doesn't answer on port \\d+"},
    {At::ServerSecret, "The server refused the user name or password"},
    {At::ServerKey, "No SSH key found|The SSH agent had no key|didn't accept this device's key|passphrase doesn't open the key"},
    {At::ServerReadOnly, "is read only|is set to Read Only|turn Read Only off"},
    {At::ServerSignIn, "was never connected to: sign in once|asks for its password: sign in once|^Not signed in\\.$|server's key wasn't trusted"},
    {At::AddServer, "Add a server( on the Files page)? first"},
    // The app's settings
    {At::JellyfinKey, "refused the API key|Settings, Jellyfin( Server)?\\)"},
    {At::YouTubeSignIn, "in Settings, YouTube,? Sign-In"},
    {At::DownloadTools, "Settings, (YouTube, )?Download Tools|takes ffmpeg, which isn't here|yt-dlp couldn't (be started|update)|yt-dlp isn't here"},
    {At::ChannelFolder, "in (its )?Channel Settings|The library folder can't be written to|Choose a Save To folder for"},
    {At::LibraryFolder, "in Settings, (Library|YouTube, Folder on This PC)"},
    // Jellyfin
    {At::JellyfinAddress, "Type its address with http:// in front"},
    {At::JellyfinSignIn, "on the Jellyfin page|isn't signed in to Jellyfin|sign-in to Jellyfin has ended|Your sign-in has ended\\. Sign in again"},
    // The pages
    {At::AddChannel, "Add a channel first"},
    {At::SourceFolder, "That is the staging folder itself|The source folder can't be used|The new names need a folder|Choose the folder for the new names|No source folder takes|isn't a source folder any more"},
    {At::TargetFolder, "No target folder (is linked|takes)|The target folder .*(isn't there|doesn't exist)"},
    {At::StagingFolder, "staging folder.*(isn't there|doesn't exist)|No staging folder|Choose the folder the downloads are in|Choose (one|another one) (on the tab Files|in the card Folders)"},
    {At::TorrentPort, "Port \\d+ can't be used: "},
    {At::TorrentSaveTo, "(another one|another folder) in Save To"},
    {At::TorrentConnection, "The VPN's address .* can't be used"},
    {At::TorrentFeeds, "again with Edit Address"},
    {At::SyncPair, "with Edit Pair"},
    {At::TransferMethod, "choose Built-In Copy|rsync couldn't sign in|rsync isn't installed"},
    {At::ProxySignIn, "signed in to Nginx Proxy Manager|Sign in on the Network page"},
    {At::DuckDns, "in the DuckDNS card first"},
    {At::TailscaleKey, "Connect to Tailscale with a key first|Your key may not change this|Tailscale knows the key, but it may not"},
    {At::VpnSignIn, "Sign in to (ExpressVPN|Windscribe) first"},
    {At::BackupPassword, "The backup password wasn't there|Needs a password for the backup|There is no backup password"},
    {At::BackupFolder, "folder for the backups|Choose a folder under Where and When"},
};

struct Ready {
    At at;
    QRegularExpression says;
};
const QList<Ready>& table()
{
    static const QList<Ready> l = [] {
        QList<Ready> made;
        for (const Line& x : kLines) made << Ready{x.at, QRegularExpression(QString::fromLatin1(x.says), QRegularExpression::CaseInsensitiveOption)};
        return made;
    }();
    return l;
}

struct Opener {
    QPointer<QObject> owner;
    std::function<void(const Place&)> open;
};
Opener& opener()
{
    static Opener o;
    return o;
}

// As a word of its own: "Media" isn't in "MediaBox".
bool names(const QString& text, const QString& name)
{
    if (name.trimmed().isEmpty()) return false;
    for (qsizetype i = text.indexOf(name); i >= 0; i = text.indexOf(name, i + 1)) {
        const qsizetype end = i + name.size();
        if ((i == 0 || !text.at(i - 1).isLetterOrNumber()) && (end == text.size() || !text.at(end).isLetterOrNumber())) return true;
    }
    return false;
}

}  // namespace

Place find(const QString& text, const QString& hint)
{
    const QString t = text.simplified();
    if (t.size() < 12) return {};
    for (const Ready& x : table())
        if (x.says.match(t).hasMatch()) {
            Place p{.at = x.at, .text = t, .hint = hint};
            if (x.at == At::VpnSignIn) p.item = t.contains(QLatin1String("Windscribe")) ? QStringLiteral("windscribe") : QStringLiteral("express");
            return p;
        }
    return {};
}

QString words(At at)
{
    switch (at) {
    case At::Nowhere: return {};
    case At::ServerAddress: return QStringLiteral("Check Address…");
    case At::ServerPort: return QStringLiteral("Check Port…");
    case At::ServerUser: return QStringLiteral("Set User…");
    case At::ServerSecret: return QStringLiteral("Check Password…");
    case At::ServerKey: return QStringLiteral("Choose Key File…");
    case At::ServerMediaFolder: return QStringLiteral("Add Media Folder…");
    case At::ServerReadOnly: return QStringLiteral("Open Server Settings…");
    case At::AddServer: return QStringLiteral("Add a Server…");
    case At::ServerSignIn: return QStringLiteral("Sign In…");
    case At::LibraryFolder: return QStringLiteral("Choose Folder on This PC…");
    case At::YouTubeSignIn: return QStringLiteral("Choose Browser…");
    case At::DownloadTools: return QStringLiteral("Open Download Tools…");
    case At::JellyfinKey: return QStringLiteral("Set API Key…");
    case At::JellyfinSignIn: return QStringLiteral("Sign In to Jellyfin");
    case At::JellyfinAddress: return QStringLiteral("Check Address");
    case At::AddChannel: return QStringLiteral("Add a Channel");
    case At::ChannelFolder: return QStringLiteral("Open Channel Settings");
    case At::StagingFolder: return QStringLiteral("Choose Staging Folder");
    case At::SourceFolder: return QStringLiteral("Choose Source Folder");
    case At::TargetFolder: return QStringLiteral("Choose Target Folder");
    case At::TorrentSignIn: return QStringLiteral("Check Sign-In");
    case At::TorrentPort: return QStringLiteral("Choose Another Port");
    case At::TorrentSaveTo: return QStringLiteral("Open Save To");
    case At::TorrentConnection: return QStringLiteral("Open Connection");
    case At::TorrentFeeds: return QStringLiteral("Open Feeds");
    case At::TransferMethod: return QStringLiteral("Choose Method");
    case At::SyncPair: return QStringLiteral("Edit Pair…");
    case At::ProxySignIn: return QStringLiteral("Sign In to Proxy Manager");
    case At::DuckDns: return QStringLiteral("Open DuckDNS");
    case At::TailscaleKey: return QStringLiteral("Connect With a Key…");
    case At::VpnSignIn: return QStringLiteral("Open VPN");
    case At::BackupFolder: return QStringLiteral("Choose Backup Folder");
    case At::BackupPassword: return QStringLiteral("Set Backup Password…");
    }
    return {};
}

QString nameOf(At at)
{
    static const char* const all[] = {"Nowhere", "ServerAddress", "ServerPort", "ServerUser", "ServerSecret", "ServerKey", "ServerMediaFolder", "ServerReadOnly", "AddServer", "ServerSignIn",
                                      "LibraryFolder", "YouTubeSignIn", "DownloadTools", "JellyfinKey", "JellyfinSignIn", "JellyfinAddress", "AddChannel", "ChannelFolder", "StagingFolder",
                                      "SourceFolder", "TargetFolder", "TorrentSignIn", "TorrentPort", "TorrentSaveTo", "TorrentConnection", "TorrentFeeds", "TransferMethod", "SyncPair", "ProxySignIn", "DuckDns",
                                      "TailscaleKey", "VpnSignIn", "BackupFolder", "BackupPassword"};
    static_assert(std::size(all) == size_t(At::Last) + 1);
    return QString::fromLatin1(all[int(at)]);
}

bool isServers(At at) { return at >= At::ServerAddress && at <= At::ServerReadOnly; }

QString serverOf(const Place& p, const QList<core::SshProfile>& servers, const QString& current)
{
    const auto there = [&servers](const QString& name) {
        for (const core::SshProfile& s : servers)
            if (!name.isEmpty() && s.name == name) return true;
        return false;
    };
    if (there(p.server)) return p.server;
    QString best;                              // the longest name: "Media Server 2" is no "Media Server"
    for (const core::SshProfile& s : servers)
        if (names(p.text, s.name) && s.name.size() > best.size()) best = s.name;
    if (!best.isEmpty()) return best;
    // By its address, if only one server has it. The page's own goes before others with the same.
    for (const QString& own : {p.hint, current})
        for (const core::SshProfile& s : servers)
            if (s.name == own && (names(p.text, s.host) || names(p.text, s.tailscaleHost))) return s.name;
    for (const core::SshProfile& s : servers)
        if (names(p.text, s.host) || names(p.text, s.tailscaleHost)) return s.name;
    if (there(p.hint)) return p.hint;
    return there(current) ? current : servers.isEmpty() ? QString() : servers.first().name;
}

void setOpener(QObject* owner, std::function<void(const Place&)> f) { opener() = {owner, std::move(f)}; }

void go(const Place& p, QWidget* from)
{
    if (!p) return;
    const QPointer<QWidget> at(from);
    QTimer::singleShot(0, qApp, [p, at] {
        for (QWidget* w = at; w; w = w->parentWidget())
            if (auto* h = dynamic_cast<Holder*>(w); h && h->leadTo(p)) return;
        const Opener o = opener();
        if (o.owner && o.open) o.open(p);
    });
}

void focus(QWidget* field)
{
    if (!field) return;
    for (QWidget* w = field->parentWidget(); w; w = w->parentWidget())
        if (auto* a = qobject_cast<QScrollArea*>(w); a && a->widget() && a->widget()->isAncestorOf(field)) a->ensureWidgetVisible(field, 40, 60);
    field->setFocus(Qt::TabFocusReason);       // with the ring around it
    if (auto* e = qobject_cast<QLineEdit*>(field)) e->selectAll();
}

// ---------------------------------------------------------------------------------------------------------------

Labels::Labels(QObject* parent) : QObject(parent) { qApp->installEventFilter(this); }

void Labels::mark(QLabel* l, const Place& p)
{
    l->setProperty("placeAt", p ? QVariant(int(p.at)) : QVariant());
    l->setProperty("placeItem", p.item);
    l->setProperty("placeServer", p.server);
}

Place Labels::of(const QLabel* l)
{
    if (l->text().trimmed().isEmpty() || l->text().size() > 400 || l->buddy() || l->property("noPlace").toBool()) return {};
    bool inside = false;                       // a label in a button, and the bubble's: those are clicked themselves
    for (const QWidget* w = l->parentWidget(); w && !inside; w = w->parentWidget())
        inside = qobject_cast<const QAbstractButton*>(w) || w->property("noPlace").toBool();
    if (inside) return {};
    const int sure = l->property("placeAt").toInt();
    const Place p = sure > 0 && sure <= int(At::Last) ? Place{.at = At(sure), .server = l->property("placeServer").toString(), .item = l->property("placeItem").toString(), .text = l->text()} : find(l->text());
    // Behind a window that waits for an answer, a page can't be reached: only a window's own place, or another window.
    if (p && QApplication::activeModalWidget()) {
        if (!isServers(p.at) && p.at != At::AddServer && (p.at < At::LibraryFolder || p.at > At::JellyfinKey)) return {};
    }
    return p;
}

void Labels::enter(QLabel* l)
{
    leave();
    const Place p = of(l);
    if (!p) return;
    m_over = l;
    m_hadCursor = l->testAttribute(Qt::WA_SetCursor);
    l->setCursor(Qt::PointingHandCursor);
    QFont f = l->font();
    f.setUnderline(true);
    l->setFont(f);
    m_ownTip = l->toolTip().isEmpty();
    if (m_ownTip) l->setToolTip(words(p.at));
}

void Labels::leave()
{
    QLabel* l = m_over;
    m_over = nullptr;
    if (!l) return;
    if (!m_hadCursor) l->unsetCursor();
    QFont f = l->font();
    f.setUnderline(false);
    l->setFont(f);
    if (m_ownTip) l->setToolTip({});
}

bool Labels::eventFilter(QObject* o, QEvent* e)
{
    switch (e->type()) {
    case QEvent::Enter:
        if (auto* l = qobject_cast<QLabel*>(o)) enter(l);
        break;
    case QEvent::Leave:
        if (o == m_over) leave();
        break;
    case QEvent::MouseButtonPress:
        if (o == m_over) m_pressed = static_cast<QMouseEvent*>(e)->globalPosition().toPoint();
        break;
    case QEvent::MouseButtonRelease: {
        auto* m = static_cast<QMouseEvent*>(e);
        auto* l = qobject_cast<QLabel*>(o);
        if (!l || l != m_over || m->button() != Qt::LeftButton || !l->rect().contains(m->position().toPoint())) break;
        // (an error can be copied: words that are being marked aren't a click)
        if (l->hasSelectedText() || (m->globalPosition().toPoint() - m_pressed).manhattanLength() > QApplication::startDragDistance()) break;
        const Place p = of(l);
        leave();
        if (p) go(p, l);
        break;
    }
    default: break;
    }
    return false;
}

}  // namespace fixes
