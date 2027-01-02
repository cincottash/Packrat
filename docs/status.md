# Status

[← Guide](README.md)

**Work in progress.** The YouTube part works and has been tested with real downloads;
the rest is built and tested on test data, but not yet against a real Jellyfin server.

| Part | State | What has been tried |
|---|---|---|
| **YouTube** | ✅ Works | Real downloads of real channels: listing, quality, MKV, subtitles, thumbnails, `.nfo` files, both namings, titles with characters Windows doesn't allow. |
| **Staging** | ✅ Works | Release names from a real download folder are recognized; IMDb's whole title list (about 590,000 titles) downloads and is ready in under 20 seconds, and gives movies and episodes their IMDb IDs. |
| **On the Way to Jellyfin** | 🟡 Built, being tried | The four steps from download to Jellyfin tested with small files against a test server and a real Jellyfin on this PC, with breaks in the connection and a restart at any point; not yet with a real server. |
| **Transfer** | 🟡 Built, partly tried | rsync through WSL was run for real into a local folder; SFTP against a public test server. Not yet sent to a real Jellyfin server. |
| **Files and Console** | 🟡 Works, being tried | Key sign-in set up on a real home server; its folders, search, Properties and Trash read there. Changing files (copy, move, Trash, archives, uploads) tested on a test server on this PC, not yet on the real one. Saved commands and their schedules tried with a real cron in a test system on this PC, not yet on the real server. |
| **Media Info** | 🟡 Built, being tried | Films of many kinds (4K HDR10 and HLG, TrueHD, AC-3, DTS, AVI, WebM, broken files) read with the ffprobe in a real Jellyfin container on a test server; a folder of 5,000 films stays quick. Dolby Vision only from ffprobe's answers so far; not yet on the real server. |
| **Sync Folders** | 🟡 Built, being tried | Both directions, every rule, breaks in the connection and full drives tested against a test server on this PC; not yet with a real server. |
| **Go to Anything** | 🟡 Built, being tried | One box (Ctrl+K) for pages, commands, films, folders and settings; tested with made-up data and stand-ins for the servers. |
| **Jobs and notifications** | 🟡 Built, being tried | Every page's jobs tested against stand-ins and a test server on this PC. The real notifications and the icon beside the clock haven't been tried yet. |
| **Media Inspection** | 🟡 Built, being tried | Every kind of finding and every remedy tested against a test server and a stand-in for Jellyfin on this PC; nothing has been changed on a real server yet. Convert ran with the ffmpeg of a real Jellyfin 10.11 in Docker, on short made-up films: a broken connection, a full drive, closing Packrat, stopping and undoing too. Find Subtitles hasn't been tried with a real subtitle site yet. |
| **Storage Analyzer** | 🟡 Built, being tried | Scans, the map, the lists, Move to Trash and Undo tested on test servers on this PC, and with a made-up list of 2 million files; not yet on the real server. |
| **Storage Cleanup** | 🟡 Built, being tried | Moving to the Trash, putting back and emptying tested with a real shell in a test folder, with thousands of made-up lists, lost connections and files that change in between, and manually with a made-up server and its Jellyfin, where every file was compared before and after; not yet with the real server. |
| **Task Scheduler** | 🟡 Built, being tried | Every change of a crontab tested byte for byte, adding, trying, switching, running and deleting jobs against a test server on this PC; not yet on the real server. |
| **Server Config Backup** | 🟡 Built, being tried | Backups, comparing and putting files back tested against test servers on this PC, with broken connections, full drives and files that change in between; not yet with the real server. |
| **Torrents: qBittorrent** | ✅ Works | Tried with a real qBittorrent 5.3.1: signing in, adding files and links, downloading, pause and resume, searching, removing. Needs its Web UI switched on. |
| **Torrent search** | ✅ Works | qBittorrent's search plugins, run here with Python: a real search found results in under a second. Through a real qBittorrent's own search too, with a test plugin. |
| **Automatic Downloads** | 🟡 Built, being tried | Feeds (broken and hostile ones too), rules, limits, the VPN rule, crashes in the middle and the channels' times tested against a made-up web server and engine on this PC; not yet with a real feed. |
| **Torrents: built-in engine** | ✅ Works | A real torrent from the internet (an open film, 123 MB) downloaded in 43 seconds; two engines on one PC, a restart, pause and resume. VPN only: a real download through ExpressVPN, which stopped when the VPN was cut and sent nothing beside it. |
| **Phone app** | 🟡 Built, not yet on a real phone | Every screen tried on Android's emulator against a test server on this PC: sign-in and key, files and pictures, editing and saving config files, services, console; upright and sideways, several resolutions and text sizes. |
| **Phone app: Overview, Jellyfin** | 🟡 Built, being tried | The Overview and Jellyfin 10.11 against a test server on this PC; not yet on a real phone. |
| **Tailscale: reaching the server** | ✅ Works | A real home server reached over Tailscale. Two addresses for a server: the home address first, then Tailscale, and a different machine answering at the home address is noticed. |
| **Tailscale: the page** | 🟡 Built, being tried | Machines, services, DNS, users, access rules, change log and settings, on the PC and the phone. Every change tested against a stand-in for Tailscale's service, not yet with a real network's key. |
| **Docker** | 🟡 Built, being tried | Containers, stacks, images, volumes, networks, compose files, updates and Clean Up, on the PC and the phone. Every command tested with a real Docker 29 on a test system on this PC, not yet on the real server. |
| **Overview** | 🟡 Built, being tried | Every number read from a real Ubuntu server: drives, load, memory, network, hardware, updates. The cards tried off-screen in every way; not yet used for long. |
| **Health and Alerts** | 🟡 Built, being tried | The watching, every rule and every button tested against a test server on this PC, and what drives say about themselves with sample answers. Not yet with real drives. |
| **VPN: ExpressVPN** | 🟡 Built, being tried | Connecting and disconnecting tried for real; the new page's other parts (locations, blocking, split tunnel, speed test, sign-in) against a stand-in for its tool. |
| **VPN: Windscribe, WireGuard, OpenVPN, Windows** | 🟠 Untested | Built from their documentation and source code, and tested against stand-ins; not yet with the real programs. |
| **Network** | 🟠 Started | DuckDNS and Nginx Proxy Manager are untested. |
| **Jellyfin: the page** | 🟡 Built, being tried | Signing in, looking through the media, playing, and every page of the admin panel, tested against a stand-in for Jellyfin 10.11 on this PC; nothing has been changed on a real server yet. |
| **Jellyfin: Pictures and Details** | 🟡 Built, being tried | Texts, own pictures, backdrops, taking pictures away, making and deleting collections, and Undo tested against a real Jellyfin 10.11 in a test container on this PC; the search for pictures only against a stand-in. Not yet tried with a real server. |
| **Jellyfin: Watch Statistics** | 🟡 Built, being tried | The hours, the list and the counts compared with what a stand-in for Jellyfin 10.11 on this PC wrote down after films were played there; not yet with a real server's long history. |
| **Jellyfin library refresh** | 🟠 Untested | Asks Jellyfin to scan after downloads (needs an API key); not yet tried with a real server. |
| **Linux** | 🟡 Built, being tried | The AppImage used on Ubuntu 24.04 with GNOME, Xfce and sway in a virtual system: every page, menus, settings, cards, the tray icon; started on Ubuntu 26.04. Not yet on a PC of its own, nor connected to a server from there. |

## Still to do

- **Real-world tests:** changing files on the real server and sending to it (transfer, library refresh), DuckDNS and
  Nginx Proxy Manager.
- **Linux:** use on a PC of its own, with a server.
- **Phone app:** more use on a real phone.
