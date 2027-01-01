# Torrents

[← Guide](README.md)

![The Torrents page with the built-in engine chosen, and the Search card listing results from several torrent sites with their size, seeds and leechers](../.github/readme/torrents.png)

## The engine

Choose the **Engine**:

- **qBittorrent Web UI:** in qBittorrent, open **Tools ▸ Options ▸ Web UI**, tick **Web User Interface**, set a user
  name and password. In Packrat, type the address (`http://localhost:8080` on the same PC), the user name and the
  password, and press **Connect**. Works with qBittorrent 4 and 5. When qBittorrent isn't running on this PC, the list
  says so: **Start qBittorrent** starts it in the background and connects.
- **Built-In Engine:** press **Start Engine**. Torrents download while the app runs and carry on where they stopped
  when it starts again. **Connection: Only Through the VPN** keeps them on the VPN's connection, links to `.torrent`
  files included; while the VPN is off nothing is sent.

**In the background** means minimized (Windows): with qBittorrent's own option **Minimize qBittorrent to notification
area** only its icon beside the clock is left, otherwise it has a button in the taskbar too. Its window comes up as ever
when you click one of them, or start qBittorrent yourself. On Linux its window opens, because qBittorrent can't be told
otherwise from outside.

When qBittorrent doesn't connect, the list's place and the line under the button say why:

| Message | What to do |
|---|---|
| **… refused the user name or password** | Type them again as set in qBittorrent's **Web UI** options. |
| **qBittorrent Isn't Started** | Click **Start qBittorrent**. |
| **qBittorrent's Web UI Doesn't Answer** | qBittorrent runs. Tick **Web User Interface** there, and compare the port. |
| **Couldn't Connect to qBittorrent** | It's on another computer: start it there, and switch its Web UI on. |
| **… blocked this computer for a while** | Too many wrong passwords. Start qBittorrent again, then connect. |
| **Another program answers at this address** | Give qBittorrent's Web UI another port, and use it in the address. |

Two things are never touched: a file of yours that has the name of one in the torrent (the built-in engine refuses the
torrent and says which file is in the way), and files that another torrent in the list uses too, when you remove one of the
two with its files.

**Remove… ▸ Delete Its Files Too** moves the files to the Recycle Bin with the built-in engine. A torrent's folder goes as one,
so one **Restore** brings it back; other files in that folder stay. A file that can't go there, because a player has it
open or the drive has no Recycle Bin, stays too, and the message names it. With qBittorrent its own option decides:
**Tools ▸ Options ▸ Advanced ▸ Torrent content removing mode**. The question says beforehand which of the two it is.

**Open in Staging** takes a finished torrent's folder to the [Staging](staging-and-transfer.md#staging) page.

## Search

**Search** looks through torrent sites with qBittorrent's search plugins (add or update them in qBittorrent's
Search tab). With qBittorrent connected its own search runs; otherwise the same plugins run here with Python. Pick a
category and all plugins or one; double-click a result to download it with the engine in use.

## Automatic Downloads

The page's second tab reads torrent feeds and downloads what fits your rules: see
[Automatic Downloads](automatic-downloads.md).
