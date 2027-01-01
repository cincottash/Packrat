# Getting started

[← Guide](README.md)

Packrat is one window for a home **Jellyfin** library: download YouTube channels, name your other downloads the way
Jellyfin reads them, send them to the server, and look after the server and its network, from the PC or from an Android
phone. It's free and open source (GPL-3.0).

![The YouTube page: three channels on the left, the chosen channel's videos on the right with their type, upload dates, lengths, sizes and states, and the channel's own options below the list of channels](../.github/screenshot.png)

## First start

- **Windows:** run [`Packrat.exe`](https://github.com/cincottash/Packrat/releases/latest/download/Packrat.exe): one file,
  nothing to install. It isn't signed, so SmartScreen may ask the first time: **More info ▸ Run anyway**.
- **Linux:** see [Packrat on Linux](linux.md).
- **Android:** see [The phone app](phone.md).

At the first start the app asks where to keep its data (settings, the list of channels, the download tools); the
suggested folder is fine. Packrat then fetches the tools it needs into that folder: **yt-dlp** (kept up to date
automatically), **ffmpeg** and **Deno**. An ffmpeg already on your PC is used instead of a second copy.

## Coming from yt-arch

Packrat was called yt-arch until v0.1.1. At its first start it copies yt-arch's settings, channels and download tools to a
folder of its own, and passwords saved in Windows are found as before. The old folder stays as it was; once Packrat
runs the way you want, you can delete it. A folder you had named yourself stays in use as it is.

On the phone, Packrat is a new app: add your server to it again ([The phone app](phone.md)), then uninstall yt-arch.

## The first download

1. Paste a channel's link (`https://www.youtube.com/@name`, or any page of the channel) into **Add Channel** and
   press **Add**. Its videos, Shorts and live streams are listed.
2. In **Channel Settings**, choose where it goes with **Save To**: a folder on this PC.
3. Tick the videos you want.
4. Press **Start Download**.

Everything else about channels: **[YouTube](youtube.md)**.

## Your server

**Settings ▸ Servers ▸ Add…** adds the machine with your films and shows. Its **Media Folders** list can have several: for
example `Movies` and `TV` on one drive, and another `TV` on a second one. **Look for Folders** suggests the ones it finds.
More: **[Files and your server](server.md#media-folders)**.

## The pages

| Page | What it's for |
|---|---|
| **[YouTube](youtube.md)** | Whole channels: choose what each includes, its quality, format, subtitles and naming |
| **[Torrents](torrents.md)** | The torrents in qBittorrent, or downloaded by the app's own engine, and a search |
| **[Staging](staging-and-transfer.md#staging)** | Jellyfin-named copies of downloaded films and shows |
| **[Transfer](staging-and-transfer.md#transfer)** | Sending them to the server, and folders whose new files are sent automatically |
| **[Files](server.md)** and **[Console](server.md#console)** | A full file manager on your server, and terminal tabs |
| **[Media Inspection](library-check.md)** | What needs attention among your films and shows: names, posters, gaps, doubles, left-over files |
| **[Storage Analyzer](space.md)** | The biggest folders and files on your server, by type and as a map, and moving them to the Trash |
| **[Overview](overview.md)** | How your server is doing: drives, load, copies, who is watching, on cards you choose |
| **[Docker](docker.md)** | The server's containers and stacks: how they are, updates, logs, compose files |
| **[Network](network.md)** | Tailscale, DuckDNS and Nginx Proxy Manager in one place |
| **[VPN](vpn.md)** | ExpressVPN, the free Windscribe, or your own: connect, choose a location, protect |
| **[Tailscale](tailscale.md)** | Your private network: its machines, names, users, rules and settings |
| **[Jellyfin](jellyfin.md)** | Your films and shows, playing them, and the whole admin panel |
| **Guide** | How to set things up and what to do when something doesn't work, inside the app: F1 opens the article for the page you're on |
