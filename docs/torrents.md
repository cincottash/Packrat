# Torrents

[← Guide](README.md)

![The Torrents page with the built-in engine chosen, and the Search card listing results from several torrent sites with their size, seeds and leechers](../.github/readme/torrents.png)

## The engine

Choose the **Engine**:

- **qBittorrent Web UI:** in qBittorrent, turn on **Tools ▸ Options ▸ Web UI**, set a user name and password, then
  press **Connect**.
- **Built-In Engine:** press **Start Engine**. Torrents download while the app runs and carry on where they stopped
  when it starts again. **Connection: Only Through the VPN** keeps them on the VPN's connection, links to `.torrent`
  files included; while the VPN is off nothing is sent.

**Open in Staging** takes a finished torrent's folder to the [Staging](staging-and-transfer.md#staging) page.

## Search

**Search** looks through torrent sites with qBittorrent's search plugins (add or update them in qBittorrent's
Search tab). With qBittorrent connected its own search runs; otherwise the same plugins run here with Python. Pick a
category and all plugins or one; double-click a result to download it with the engine in use.
