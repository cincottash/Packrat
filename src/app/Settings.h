// Everything the app remembers between runs, saved as JSON in the app data folder. (The channels and their videos
// are kept apart, in channels.json.)
#pragma once

#include "SyncPair.h"
#include "core/Commands.h"
#include "core/Library.h"
#include "core/Repeat.h"
#include "core/Ssh.h"

#include <QList>

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QStringList>

#include <map>

struct Settings {
    // View options (View > Reset View Options)
    QString theme = QStringLiteral("dark");
    QStringList foldedCards;
    QStringList leftCards;               // YouTube page: card order, top to bottom (empty: as built)
    QStringList rightCards;
    QStringList stagingLeftCards;        // Staging page
    QStringList stagingRightCards;
    bool lockCards = false;              // View > Lock Cards (and the box in the header): no card can be dragged
    bool snapCards = true;               // View > Snap Cards to Each Other: sized or moved, a card jumps to the edges of others
    QStringList lockedCards;             // cards locked one by one (their padlock), as page/TITLE
    QStringList guideTicks;              // steps of the guide ticked off by hand, as article/step
    bool sidebarHidden = false;          // the sidebar folded away (the header's panel button, View > Show Sidebar)
    // Dragged widths, as key=px: a page's side column at the left (the page's key) or at the right (key/right, with
    // the page's main card at the left), and "sidebar".
    QStringList panelWidths;
    QString page = QStringLiteral("youtube");   // the page shown
    bool detailedLog = false;
    bool alwaysOnTop = false;
    bool showThumbnails = true;          // the hovered video's picture beside the list
    int windowOpacity = 100;             // %
    QString dataUnit = QStringLiteral("auto");    // auto, KB, MB, GB, TB
    QString speedUnit = QStringLiteral("auto");   // auto, KB/s, MB/s, Mbit/s
    int speedAverageSeconds = 10;                 // 5, 10, 30, 60: the download speed shown is averaged over this long
    QString uploadedRange = QStringLiteral("any");   // any, week, month, year
    QByteArray geometry;
    // Which way of laying the pages out the saved places and widths are from. A file from an older one has every card,
    // column and list put back to its usual place and width once (load(); layoutTidied: something was changed).
    static constexpr int kLayoutVersion = 2;
    int layoutVersion = kLayoutVersion;
    bool layoutTidied = false;           // (not saved)
    QByteArray tableState;
    QString selectedChannel;
    // Lists: the pages' tables (widths, order and sort; tableState and the pages' own below are the rest), the
    // lists whose wide column keeps the width it was dragged to (youtube, staging, torrents, server, transfer,
    // network_devices, network_hosts, tailscale_..., docker_...; the others fill the list's spare width), and the Show drop-downs.
    QByteArray transferTableState;
    QByteArray networkDevicesTableState;
    QByteArray networkHostsTableState;
    QByteArray tailscaleMachinesTableState, tailscaleServicesTableState, tailscaleUsersTableState, tailscaleLogTableState, tailscaleKeysTableState;
    QByteArray dockerContainersTableState, dockerStacksTableState, dockerImagesTableState, dockerVolumesTableState, dockerNetworksTableState;
    QStringList tablesKeepWidths;
    QString stagingShow = QStringLiteral("all");     // all, needs, ready, done, clash, sent, out
    QString torrentsShow = QStringLiteral("all");    // all, downloading, done, paused
    int consoleTextSize = 10;                        // the terminal's text, in points: 7 to 28

    // Library (Settings window)
    bool writeNfo = true;                // Jellyfin info files (.nfo) beside each video
    bool saveArt = true;                 // thumbnails, channel poster and background
    bool embedChapters = true;
    bool embedSubtitles = false;         // inside the video file instead of beside it

    // New channels start with these (Settings window)
    core::ChannelOptions defaults;
    QString startWith = QStringLiteral("all");   // all, newest10, newest50, none: what's chosen when a channel is added

    // Downloads (Settings window)
    int parallel = 2;
    int limitMBps = 0;                   // 0: no limit
    int pauseSeconds = 3;                // between two videos of the same channel
    int retries = 3;
    bool autoCheck = false;              // check every channel while the app is open
    int autoCheckHours = 6;
    QString afterDownload = QStringLiteral("nothing");   // nothing, quit, sleep, shutdown

    // Jellyfin server (Settings window; the API key lives in the system's credential store)
    bool jellyfinRefresh = false;
    QString jellyfinUrl = QStringLiteral("http://localhost:8096");

    // Staging (its own page)
    QString stagingFolder;               // empty: qBittorrent's download folder
    QString readyFolder;                 // empty: "Ready for Jellyfin" beside the staging folder
    bool imdbInFolders = true;           // "[imdbid-tt...]" in folder names
    bool stagingSubtitles = true;        // subtitles go along
    QByteArray stagingTableState;

    // Servers (Files page; passwords and passphrases in the credential store)
    QList<core::SshProfile> servers;
    QString currentServer;               // by name
    QString serverPath;                  // the folder last open on the Files page
    QByteArray serverTableState;
    bool serverShowHidden = false;       // files and folders whose name starts with "." (Ctrl+H)
    bool serverPreview = true;           // the details pane (Alt+P) ...
    bool filesQuietDetails = false;      // ... and in the quiet look
    bool filesCommandRow = true;         // tabs and a row of commands; off: the quiet look
    QString filesView;                   // the view chosen last: details, list, small ... gallery; empty: none yet
    QString filesIconView = QStringLiteral("large");       // the size the Icons button goes to
    QString filesListView = QStringLiteral("details");     // and the List button: details, list
    QStringList filesFolderViews;        // "path<tab>view": the views chosen in single folders, the latest first
    QStringList filesTabs;               // the folders open in tabs, of the server below
    int filesTab = 0;
    QString filesTabsServer;
    QStringList filesServerTabs;         // "server<tab>number of the tab shown<tab>folder<tab>folder...": of every server
    QStringList filesColumnsOff;         // the list's columns that are turned off: "modified", "type", "picture"...
    bool filesParentRow = false;         // a ".." row for the folder above in the lists
    QString filesDownloadTo, filesUploadFrom;   // the folders of this PC used last; empty: Downloads
    bool filesActivity = false;          // the page's log (View > Activity)
    QByteArray filesSplit;               // Places | the rest
    QByteArray filesInnerSplit;          // the folder | its details

    // Transfer (its own page)
    QString transferFrom;                // empty: the Ready folder
    QString transferTarget = QStringLiteral("server");   // server, folder
    QString transferServer;              // by name
    QString transferTo;                  // the folder on the server; empty: its media folder
    QString transferFolder;              // the folder on this computer or a mounted share, when that's the target
    QString transferMethod = QStringLiteral("rsync");    // rsync (through WSL), sftp
    bool transferRemoveAfter = false;    // take the sent files out of the Ready folder
    QStringList transferLeftCards, transferRightCards;
    int transferTab = 0;                 // Send Files, Sync Folders
    int stagingTab = 0;                  // Files, On the Way to Jellyfin
    QString wayShow = QStringLiteral("today");   // its list: today, look, way, arrived, out, before
    QString wayBeforeHidden;             // the staging folder whose "14 files were here already" was put away
    QByteArray wayTableState;
    int torrentsTab = 0;                 // Torrents, Automatic Downloads
    QString autoRule;                    // Automatic Downloads: the chosen rule's id
    QString autoShow = QStringLiteral("near");   // ... which entries are shown: near, fits, all, came
    QList<SyncPair> syncPairs;           // the pairs of Sync Folders (their cards' order is in boardCards)

    core::commands::Store savedCommands = core::commands::Store::fromJson({});   // beside the Console: at first the ones it comes with

    std::map<QString, QStringList> boardCards;   // the cards of tabs (CardBoard): "docker_containers/left"...

    // Overview (its own page)
    QString overviewServer;              // by name; empty: the Files page's
    QString overviewTab = QStringLiteral("dashboard");   // dashboard, health

    // Health and Alerts (Alerts.h)
    bool healthOn = true;                // the servers are watched while the app runs
    QStringList healthRules;             // the rules that were changed: "full=on,90,notify" (core/Health.h)
    QStringList healthServers;           // chosen by hand: "+name" watched, "-name" not; the others by themselves
    bool overviewConnects = true;        // it connects by itself when it's opened (until it was disconnected by hand)

    // Jellyfin (its own page; the sign-in itself is in the system's credential store)
    QString jellyfinServer;              // the address signed in to
    QString jellyfinUser;                // by name
    bool jellyfinStay = true;            // Stay Signed In
    QString jellyfinDevice;              // what this app is to the server: made once
    QString jellyfinPlace;               // the place shown: "home", "dashboard", "library/<id>"...
    int jellyfinPoster = 150;            // a poster's width in a library (Ctrl + the wheel)
    std::map<QString, QStringList> jellyfinSort;   // of each library: what it's sorted by, "down", and its Show box;
                                                   // of Watch Statistics ("statistics"): its drop-downs
    QString jellyfinPlayer;              // where Play played until version 0.1.6: "vlc", "browser"

    // Playing films and music (Settings > Playing)
    QString playVideosIn;                // empty: here; "vlc", "browser"
    int playerVolume = 100;              // percent
    bool playerMuted = false;
    int playerTextSize = 100;            // of the subtitles, percent
    QString playerSubtitles;             // of files: empty as the file has it, "no", or a language ("eng")
    QString playerCorner;                // the small player: its distance to the right and to the bottom, its width "16,60,320"

    std::map<QString, QByteArray> listStates;      // lists by their name: "jellyfin_users" (widths, order and sort)

    // Docker (its own page)
    QString dockerServer;                // by name; empty: the Files page's
    bool dockerConnects = false;         // the page connects by itself when it's opened (after the first time)
    // Stacks seen on each server, so that one taken down stays in the list: "server<tab>name<tab>folder<tab>files"
    QStringList dockerStacks;

    // Media Inspection
    QString checkServer;                 // by name; empty: the Files page's
    bool checkConnects = false;          // the page connects by itself when it's opened (after the first time)
    QString checkLookIn;                 // only this library, by its name; empty: all of them
    QStringList checkLanguages{QStringLiteral("English")};   // of the subtitles; none: not looked for
    bool checkForeignOnly = false;       // ... only where the sound is in another language
    QString checkWhen = QStringLiteral("hand");              // hand, day, week, custom
    core::Repeat checkRepeat;            // ... and that custom one; kept while another choice is in use
    int checkKeep = 0;                   // which of a film's two files is chosen first (core::check::Keep)
    int checkLoad = 1;                   // how hard the server may work to convert a film (core::convert::Load)

    // Storage Analyzer (its own page)
    QString spaceServer;                 // by name; empty: the Files page's
    QStringList spacePlaces;             // what is scanned on each server: "server<tab>folder, or * for all drives<tab>its name"
    bool spaceConnects = false;          // the page connects by itself when it's opened (after the first time); it never scans by itself
    int spaceTab = 0;                    // Tree View, File View, Storage Cleanup
    QString roomDrive;                   // Storage Cleanup's: "server<tab>where it is mounted"; empty: the fullest one
    QString backupServer;                // Server Config Backup: by name; empty: the Files page's
    bool backupConnects = false;         // the page connects by itself when it's opened (after the first time)
    QString backupFolder;                // on this PC; empty: none chosen yet
    QString backupWhen = QStringLiteral("hand");      // "hand", "0@04:00": every day, "7@04:00": every Sunday
    QString backupSince, backupRan;      // when that was chosen, and when the last one was made by itself (ISO)
    int backupKeep = 8;                  // of those made by itself; 0: all
    QString backupTell = QStringLiteral("failed");    // "failed", "always", "never"
    QStringList backupParts{QStringLiteral("docker"), QStringLiteral("npm"), QStringLiteral("more"), QStringLiteral("packrat")};   // Jellyfin writes on the server for it: only when ticked
    QStringList backupExtra;             // files that were added: "server<tab>path"
    QString schedulerServer;             // Task Scheduler: by name; empty: the Files page's
    QString schedulerShow = QStringLiteral("mine");   // "mine", "packrat", "failed", "all"
    QStringList schedulerKnown;          // servers it was connected to once: it looks there by itself
    struct Watched {                     // what is kept here about a server's job; the job itself is on the server
        QString tell = QStringLiteral("fail");       // "fail", "always", "never"
        qint64 told = 0, seen = 0;       // the run that was told last, and the one that was looked at (seconds since 1970)
        bool asked = false;              // a line that isn't Packrat's: it was asked once before it was changed
        bool operator==(const Watched&) const = default;
    };
    QHash<QString, Watched> schedulerJobs;            // by "server<tab>id"

    // Torrents: qBittorrent's Web UI (its password in the credential store) or the built-in engine (libtorrent)
    QString torrentEngine = QStringLiteral("qbittorrent");   // qbittorrent, builtin
    QString qbtUrl = QStringLiteral("http://localhost:8080");
    QString qbtUser = QStringLiteral("admin");
    int torrentPort = 0;                 // the built-in engine's port; 0: one is picked at its first start and kept
    int torrentDownKiB = 0;              // its speed limits in KiB/s; 0: none
    int torrentUpKiB = 0;
    bool torrentVpnOnly = false;         // the built-in engine only through the VPN (nothing sent while it's off)
    QString torrentSaveTo;               // the Save To folder last chosen; empty: the engine's default folder
    QByteArray torrentsTableState;
    QByteArray torrentSearchTableState;  // the Search card's results
    QStringList torrentsLeftCards, torrentsRightCards;

    // Network (secrets in the credential store)
    QString duckDomains;                 // "myhome" or "a,b" (the part before .duckdns.org)
    QString npmUrl;                      // Nginx Proxy Manager, e.g. http://192.168.1.20:81
    QString npmEmail;
    QStringList networkLeftCards, networkRightCards;

    // VPN (its own page)
    QString vpn;                         // the one shown: express, windscribe, own; empty: ExpressVPN
    std::map<QString, QStringList> vpnRecent;   // of each: the locations used last (their ids), the latest first
    std::map<QString, QStringList> vpnTime;     // of each: how long it was on, "2026-12-29=3600" (seconds of that day)
    bool vpnBackground = false;          // ExpressVPN was allowed to connect without its app (its tool doesn't tell it)
    QStringList vpnSpeedTests;           // the latest first: "2026-12-29T10:12<tab>place<tab>down<tab>up<tab>latency"
    QStringList ownVpns;                 // the user's own files: "kind<tab>name<tab>file"
    QByteArray ownVpnsTableState;

    // Notifications (Settings window), and the icon beside the clock
    QString tellFailed = QStringLiteral("always");       // a job that failed: always, never
    QString tellDone = QStringLiteral("5");              // one that is done: always, never, or after so many minutes of work
    QString tellLook = QStringLiteral("always");         // files that need a look: always, never
    QString quietHours = QStringLiteral("22-7");         // nothing is told in these; empty: no such hours
    bool keepRunning = false;            // closing the window leaves the app beside the clock
    bool trayTold = false;               // it was said once where the window went

    // YouTube sign-in and tools (Settings window)
    QString cookiesBrowser = QStringLiteral("none");   // none, firefox, chrome, edge, brave, vivaldi, opera
    bool autoUpdateTools = true;

    // A panel's dragged width (panelWidths), or `usual` when it was never dragged; px <= 0 forgets it.
    int panelWidth(const QString& key, int usual) const;
    void setPanelWidth(const QString& key, int px);
    // The saved order of a page's or a tab's left or right column of cards (stays where it is: Cards keeps the pointer).
    QStringList* cardOrder(const QString& page, bool left);
    // Keyboard shortcuts changed from their defaults (Settings window, or a right-click on a menu command):
    // "id=Ctrl+Shift+X" (Qt's portable text), "id=" for none.
    QStringList shortcuts;
    QStringList goRecent;                // Go to Anything: what was used last, the latest first (GoEntry::id, 30 at most)

    bool load(const QString& path);
    bool save(const QString& path) const;
    void resetView();
    bool resetLayout();                  // the part of it that is places and widths; true: something was changed
    void resetOptions();                // everything the Settings window holds (the library folder stays)
    void restoreOptions(const Settings& from);   // the Settings window's own fields back from a copy (its Cancel)
};
