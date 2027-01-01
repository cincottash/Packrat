#include "FilesChrome.h"
#include "MenuHelp.h"

#include <QHash>

namespace menus {

namespace {

// By the command's words, without "&" and "…". One name for one thing: the same command has the same icon on every page.
QString iconOf(const QString& text)
{
    static const QHash<QString, QString> all = [] {
        QHash<QString, QString> h;
        const auto add = [&h](const char* icon, std::initializer_list<const char*> commands) {
            for (const char* c : commands) h.insert(QString::fromUtf8(c), QLatin1String(icon));
        };
        add("plug", {"Connect", "Start Engine"});
        add("unlink", {"Disconnect"});
        add("refresh", {"Download Again", "Restart", "Update", "Start It Again in the Console", "Look Again", "Refresh", "Check for New Videos", "Refresh From Disk", "Check Now", "Check for Updates", "Update DuckDNS Now", "Try Failed Videos Again", "Look Now", "Look at Feeds Now", "Try Again Now", "Try Again"});
        add("plus", {"Add a Program", "Add Files", "New Password", "Another", "Add a Server", "Add Channel", "Add a VPN", "New Tab", "Open Session", "New Stack", "Add to Source Folder", "Add Pair", "New Saved Command", "Add Feed", "New Rule", "Make a Rule Like This"});
        add("transfer", {"Compare All", "Choose Method"});
        add("check", {"Choose", "Include", "Check It", "Approve", "Mark as Watched", "Mark as Played"});
        add("jellyfin", {"Open in Jellyfin"});
        add("close", {"Close", "Remove Shortcut", "Cancel the Invite", "Cancel Connecting", "Close the Film", "Close Tab", "Close Session", "Clear Status"});
        add("phone", {"Add to Phone"});
        add("cut", {"Cut"});
        add("copy", {"Copy the Key", "Copy Addresses", "Copy Domains", "Copy Email", "Copy Folder", "Copy", "Copy Name", "Copy Names", "Copy Full Name", "Copy New Name", "Copy New Names", "Copy Domain"});
        add("paste", {"Paste"});
        add("duplicate", {"Duplicate", "Compare"});
        add("rename", {"Rename", "Edit Address", "Change Address", "Edit Pair", "Change", "Set Shortcut", "Change Shortcut", "Role", "Type a Path"});
        add("into", {"Go Into", "Open"});
        add("space", {"Scan"});
        add("trash", {"Move to Trash", "Move to the Trash", "Delete Permanently", "Trash", "Remove Channel", "Remove", "Remove Rule", "Clean Up", "Move to Recycle Bin", "Remove Card", "Remove All", "Remove Pair", "Remove From the List", "Remove From This List", "Remove From Tailscale", "Revoke", "Forget Backup Password", "Forget the Key"});
        add("info", {"Properties"});
        add("columns", {"Columns in the List"});
        add("link", {"Copy Path", "Copy Video Links", "Copy Link", "Copy Channel Link", "Copy Address", "Copy Magnet Link", "Copy Magnet Links"});
        add("restore", {"Undo", "Undo Last Run", "Reset Layout", "Stop Ignoring", "Bring Back Packrat's Commands", "Allow Again", "Restore", "Put Back", "Use Automatic Match"});
        add("folder", {"Show in Files", "Show in Folder", "Choose Folder", "New Folder", "New Command Folder", "Open Library Folder", "Open Channel Folder", "Open Staging Folder", "Open Source Folder", "Show in Explorer", "Target Folder", "Choose Target Folder"});
        add("link", {"Link To"});
        add("unlink", {"Unlink"});
        add("staging", {"Fed By"});
        add("video", {"Takes"});
        add("backup", {"Back Up Now"});
        add("room", {"Free Up", "Storage Cleanup"});
        add("trash", {"Empty What Can Go for Good"});
        add("check", {"New Media Inspection"});
        add("file", {"Add .torrent File"});
        add("text", {"New Text File"});
        add("upload", {"Send Files", "Upload Files", "Upload Folder", "Send Again", "Send Now"});
        add("download", {"Download the Newest", "Take Down", "Download", "Download Image", "Download IMDb Titles", "Download This One"});
        add("archive", {"Compress", "To a .zip File", "To a .tar.gz File"});
        add("extract", {"Extract Here", "Extract to a Folder"});
        add("tab", {"Tabs"});
        add("grid", {"View", "Customize Cards", "Customize", "Snap Cards to Each Other"});
        add("console", {"Open Console Here", "Console Inside", "Open Folder in Console", "Open in Console", "Show Why in the Console"});
        add("back", {"Back", "Previous Tab"});
        add("forward", {"Forward", "Go", "Next Tab"});
        add("up", {"Folder Above", "Move Up", "Go Up"});
        add("down", {"Move Down"});
        add("home", {"Home Folder", "Home"});
        add("drive", {"System Drive"});
        add("search", {"Larger Text", "Search", "Scan and Look", "Find in This Session", "Preview", "Choose Match", "Fix Match", "Look Up Again"});
        add("video", {"Check Selected Channel Only", "Media Info"});
        add("picture", {"Pictures and Details"});
        add("network", {"Open Web Page", "Its Settings in the Browser", "Look at the Keys on the Website", "Test the Connection", "Review Routes", "Use an Exit Node", "Open Channel on YouTube", "Open on YouTube", "Open on IMDb", "Open Its Page", "Open in Browser", "Open the Website"});
        add("play", {"Play From the Start", "Play the Next Episode", "Turn On", "Start Download", "Start Transfer", "Resume", "Turn On Rule", "Play", "Put on Its Way"});
        add("pause", {"Pause Download", "Pause", "Suspend"});
        add("stop", {"Stop", "Stop Download", "Stop Transfer", "Stop Engine", "Turn Off Rule", "Turn Off"});
        add("clock", {"After Download", "Automatic Checks of Channels"});
        add("staging", {"Open in Staging"});
        add("minus", {"Smaller Text", "Ignore", "Never This One", "Leave Out", "Take Out of Source Folder", "Remove from Packrat"});
        add("list", {"All Topics"});
        add("key", {"Connect With a Key", "Sign In", "Set Backup Password", "Use Another Key", "Sign-In Never Ends"});
        add("lock", {"Lock Card", "Lock Panel", "Lock Cards"});
        add("unlock", {"Unlock Card", "Unlock Panel", "Unlock Cards"});
        add("fold", {"Hide Contents"});
        add("down", {"Show Contents"});
        add("back", {"Move to the Left Side"});
        add("forward", {"Move to the Right Side"});
        add("columns", {"Reset Panel Width", "Reset Column Widths", "Fit Columns to Contents"});
        add("pin", {"Select Without Connecting"});
        add("text", {"Log", "Open Log", "Last Report"});
        add("info", {"All Details"});
        add("power", {"Autostart", "End Its Sign-In"});
        add("person", {"Share"});
        add("staging", {"Tags"});
        add("server", {"Use for Server"});
        add("tv", {"Play On"});
        add("star", {"Add to Favorites", "Remove From Favorites"});
        add("restore", {"Usual Text Size", "Mark as Unwatched", "Mark as Not Played"});
        add("settings", {"Change the Default", "Open Windows' VPN Settings"});
        add("folder", {"Show File in Folder"});
        add("overview", {"Its Dashboard"});
        add("tasks", {"Scan All Libraries"});
        add("power", {"Sign Out"});
        // Health and Alerts
        add("info", {"Show Details"});
        add("text", {"Show Log"});
        add("play", {"Start"});
        add("console", {"Start in the Console", "Update in the Console"});
        add("space", {"Storage Analyzer"});
        add("question", {"What Helps"});
        add("overview", {"Show Dashboard"});
        add("docker", {"Show Docker"});
        add("eye", {"Show Again Above", "What It Shows"});
        add("minus", {"Hide Until It Happens Again", "Remove from List"});
        add("trash", {"Clear History"});
        return h;
    }();
    const auto it = all.constFind(text);
    if (it != all.cend()) return *it;
    if (text.startsWith(QLatin1String("Undo "))) return all.value(QStringLiteral("Undo"));
    if (text.startsWith(QLatin1String("Open "))) return QStringLiteral("into");      // a card's page
    return {};
}

}  // namespace

QString iconNameOf(const QAction* a)
{
    QString text = a->text().remove(QLatin1Char('&'));
    if (text.endsWith(QChar(0x2026))) text.chop(1);
    return iconOf(text);
}

void fillIcons(QMenu* m)
{
    for (QAction* a : m->actions()) {
        if (a->isSeparator() || a->isCheckable() || !a->icon().isNull()) continue;
        QString text = a->text().remove(QLatin1Char('&')).section(QLatin1Char('\t'), 0, 0);
        if (text.endsWith(QChar(0x2026))) text.chop(1);
        if (const QString icon = iconOf(text); !icon.isEmpty()) a->setIcon(PopMenu::picture(icon, text == QLatin1String("Delete Permanently")));
    }
}

void giveIcons(QMenu* m)
{
    QObject::connect(m, &QMenu::aboutToShow, m, [m] {
        for (QAction* a : m->actions()) {
            QString text = a->text().remove(QLatin1Char('&'));
            if (text.endsWith(QChar(0x2026))) text.chop(1);
            const QString icon = iconOf(text);
            if (!icon.isEmpty()) a->setIcon(PopMenu::picture(icon, text == QLatin1String("Delete Permanently")));
        }
    });
    for (QAction* a : m->actions())
        if (a->menu()) giveIcons(a->menu());
}

}  // namespace menus
