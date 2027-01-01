title: Connect qBittorrent
intro: See and control the torrents in qBittorrent without leaving Packrat.
minutes: 2
for: pc

## Before You Begin
- qBittorrent 4 or 5, on this computer or another one.

## Steps
### Switch its Web UI on
In qBittorrent, open **Tools**, **Options**, **Web UI** and tick **Web User Interface (Remote control)**. Set a user name and a password, and click **OK**.
### Try it in your browser
Open the address and sign in. If that works, the address and the password are right.
web: http://localhost:8080 | Open localhost:8080
### Connect
In Packrat, open **Torrents** and choose **qBittorrent Web UI** as the engine. Type the same address, user name and password, and click **Connect**. When qBittorrent isn't running, the page has a button that starts it in the background.
open: torrents
done: qbittorrent

## If It Doesn't Work
### It says something under the button
Every message is explained in [qBittorrent Won't Connect](#qbittorrent-wont).

## Next Steps
- torrent-search
- vpn-only
- staging
