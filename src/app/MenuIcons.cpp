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
        add("refresh", {"Refresh", "Check for New Videos", "Refresh From Disk", "Check Now", "Check for Updates", "Update DuckDNS Now", "Try Failed Videos Again", "Look Now", "Look at Feeds Now", "Try Again Now", "Try Again"});
        add("plus", {"Add a Server", "Add Channel", "Add a VPN", "New Tab", "Open Session", "New Stack", "Add to Ready Folder", "Add Pair", "New Saved Command", "Add Feed", "New Rule", "Make a Rule Like This"});
        add("transfer", {"Compare All", "Choose Method"});
        add("check", {"Choose", "Include"});
        add("jellyfin", {"Open in Jellyfin"});
        add("close", {"Close Tab", "Close Session", "Clear Status"});
        add("phone", {"Add to Phone"});
        add("cut", {"Cut"});
        add("copy", {"Copy", "Copy Name", "Copy Names", "Copy Full Name", "Copy New Name", "Copy New Names", "Copy Domain"});
        add("paste", {"Paste"});
        add("duplicate", {"Duplicate", "Compare"});
        add("rename", {"Rename"});
        add("into", {"Go Into"});
        add("space", {"Scan"});
        add("trash", {"Move to Trash", "Move to the Trash", "Delete Permanently", "Trash", "Remove Channel", "Remove", "Remove Rule", "Clean Up", "Move to Recycle Bin"});
        add("info", {"Properties"});
        add("columns", {"Columns in the List"});
        add("link", {"Copy Path", "Copy Video Links", "Copy Link", "Copy Channel Link", "Copy Address", "Edit Address"});
        add("restore", {"Undo", "Undo Last Run", "Reset Layout", "Stop Ignoring", "Bring Back Packrat's Commands", "Allow Again", "Restore", "Put Back", "Use Automatic Match"});
        add("folder", {"Show in Files", "Show in Folder", "Choose Folder", "New Folder", "New Command Folder", "Open Library Folder", "Open Channel Folder", "Open Staging Folder", "Open Ready Folder"});
        add("backup", {"Back Up Now"});
        add("file", {"Add .torrent File"});
        add("text", {"New Text File"});
        add("upload", {"Upload Files", "Upload Folder", "Send Again", "Send Now"});
        add("download", {"Download", "Download Image", "Download IMDb Titles", "Download This One"});
        add("archive", {"Compress"});
        add("extract", {"Extract Here", "Extract to a Folder"});
        add("tab", {"Tabs"});
        add("grid", {"View", "Customize Cards"});
        add("console", {"Open Console Here"});
        add("back", {"Back", "Previous Tab"});
        add("forward", {"Forward", "Go", "Next Tab"});
        add("up", {"Folder Above", "Move Up", "Go Up"});
        add("down", {"Move Down"});
        add("home", {"Home Folder", "Home"});
        add("drive", {"System Drive"});
        add("search", {"Search", "Scan and Look", "Find in This Session", "Preview", "Choose Match", "Look Up Again"});
        add("video", {"Check Selected Channel Only", "Media Info"});
        add("network", {"Open Channel on YouTube", "Open on YouTube", "Open on IMDb", "Open Its Page", "Open in Browser", "Open the Website"});
        add("play", {"Start Download", "Start Transfer", "Resume", "Turn On Rule", "Play", "Put on Its Way"});
        add("pause", {"Pause Download", "Pause"});
        add("stop", {"Stop", "Stop Download", "Stop Transfer", "Stop Engine", "Turn Off Rule"});
        add("clock", {"After Download", "Automatic Checks of Channels"});
        add("staging", {"Open in Staging"});
        add("minus", {"Smaller Text", "Ignore", "Never This One", "Leave Out", "Take Out of Ready Folder"});
        add("list", {"All Topics"});
        add("key", {"Connect With a Key", "Sign In"});
        add("overview", {"Its Dashboard"});
        add("tasks", {"Scan All Libraries"});
        add("power", {"Sign Out"});
        // Health and Alerts
        add("info", {"Show Details"});
        add("text", {"Show Log"});
        add("play", {"Start"});
        add("console", {"Start in the Console", "Update in the Console"});
        add("space", {"What Takes Up Space"});
        add("question", {"What Helps"});
        add("overview", {"Show Dashboard"});
        add("docker", {"Show Docker"});
        add("eye", {"Show Again Above"});
        add("minus", {"Hide Until It Happens Again", "Remove from List"});
        add("trash", {"Clear History"});
        return h;
    }();
    return all.value(text.startsWith(QLatin1String("Undo ")) && text != QLatin1String("Undo Last Run") ? QStringLiteral("Undo") : text);
}

}  // namespace

QString iconNameOf(const QAction* a)
{
    QString text = a->text().remove(QLatin1Char('&'));
    if (text.endsWith(QChar(0x2026))) text.chop(1);
    return iconOf(text);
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
