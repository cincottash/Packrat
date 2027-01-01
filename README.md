<p align="center">
  <img src=".github/readme/banner.png" alt="A pack rat looks out over the rail of a little teal boat with a play button for a sail, loaded with crates of videos, coming home to a harbor with a lighthouse at sunset" width="100%">
</p>

<h1 align="center">Packrat</h1>

<p align="center">
  <b>Keep what you watch.</b><br>
  Bring your media home to your Jellyfin server, neatly named, and look after the server from the same window.
</p>

<p align="center">
  <a href="https://github.com/cincottash/Packrat/releases/latest/download/Packrat.exe"><img src="https://img.shields.io/badge/Download_for_Windows-3B82F6?style=for-the-badge" alt="Download for Windows" height="40"></a>
  <a href="https://github.com/cincottash/Packrat/releases/latest/download/Packrat-android.apk"><img src="https://img.shields.io/badge/Download_for_Android-0F8578?style=for-the-badge" alt="Download for Android" height="40"></a>
</p>

<p align="center">
  <a href="docs/README.md"><b>Guide</b></a> ·
  <a href="docs/getting-started.md"><b>Getting started</b></a> ·
  <a href="docs/status.md"><b>What works today</b></a> ·
  <a href="#linux-experimental"><b>Linux</b></a>
</p>

<p align="center">
  <img src=".github/readme/film.gif" alt="The link of the channel Small Boat Diaries is pasted and added. Its seven videos are listed, Start Download is pressed, and one after another they turn to Downloaded" width="100%">
</p>

## How it works

1. **Fetch.** Paste a YouTube channel's link, tick the videos and press **Start Download**. Or let a torrent finish.
2. **Name.** Videos are named as they arrive. **Staging** does the same for downloaded films and shows.
3. **Send.** **Transfer** takes everything to your server, and **Files** is there to browse and sort what arrived.

## One voyage home

<p>
  <picture>
    <source media="(max-width: 600px)" srcset=".github/readme/phone-fetch.png">
    <img src=".github/readme/row-fetch.png" alt="Bring whole channels home. Paste a channel's link and tick the videos you want. Later, one click finds the new ones." width="100%">
  </picture>
</p>

<p>
  <picture>
    <source media="(max-width: 600px)" srcset=".github/readme/phone-names.png">
    <img src=".github/readme/row-names.png" alt="Give everything a name. Downloaded films and shows get the names Jellyfin reads. The original files stay as they are." width="100%">
  </picture>
</p>

<p>
  <picture>
    <source media="(max-width: 600px)" srcset=".github/readme/phone-server.png">
    <img src=".github/readme/row-server.png" alt="Make the server feel like home. Browse, copy, rename and undo, right on your server. New files go over with rsync or SFTP." width="100%">
  </picture>
</p>

<p>
  <picture>
    <source media="(max-width: 600px)" srcset=".github/readme/phone-tidy.png">
    <img src=".github/readme/row-tidy.png" alt="Tidy the shelves. Media Inspection finds what is missing, kept twice or named wrong, and offers to put it right." width="100%">
  </picture>
</p>

<p>
  <picture>
    <source media="(max-width: 600px)" srcset=".github/readme/phone-play.png">
    <img src=".github/readme/row-play.png" alt="Roll the film. Press play and watch right here, from the server or this computer. Jellyfin remembers your place." width="100%">
  </picture>
</p>

<p>
  <picture>
    <source media="(max-width: 600px)" srcset=".github/readme/phone-watch.png">
    <img src=".github/readme/row-watch.png" alt="Keep the lamp lit. Drives, services, Docker, Jellyfin and VPN on one page. A new problem taps you on the shoulder." width="100%">
  </picture>
</p>

<p>
  <picture>
    <source media="(max-width: 600px)" srcset=".github/readme/phone-phone.png">
    <img src=".github/readme/row-phone.png" alt="Take the server with you. Files, config files, services and a console on Android. At home, or anywhere through Tailscale." width="100%">
  </picture>
</p>

**Also in the box:** torrents, with a search and automatic downloads · any VPN, and a VPN-only mode · Docker · Jellyfin
with its admin pages · an SSH console with saved commands · a scheduler for the server's own jobs · backups of its config
files · a map of what fills a drive, and what can go · folders kept in sync · 44 color themes · cards you can drag, fold and lock

## Download

- **[Packrat.exe](https://github.com/cincottash/Packrat/releases/latest/download/Packrat.exe)** for Windows 10 and 11.
  One file, nothing to install.
- **[Packrat-android.apk](https://github.com/cincottash/Packrat/releases/latest/download/Packrat-android.apk)** for
  phones with Android 9 or newer. Installing, step by step: **[The phone app](docs/phone.md)**.

> [!NOTE]
> **Work in progress.** The YouTube part is tested with real downloads. Sending to a real server, and the app on a real
> phone, are still being tried: **[what works today](docs/status.md)**.
>
> Packrat was called *yt-arch* until v0.1.1: [coming from yt-arch](docs/getting-started.md#coming-from-yt-arch).

> [!NOTE]
> Windows may warn about an unknown publisher, because the app isn't code-signed. Choose **More info → Run anyway**.

### Linux (experimental)

**[Packrat-x86_64.AppImage](https://github.com/cincottash/Packrat/releases/latest/download/Packrat-x86_64.AppImage)** is
checked automatically before each release, but hasn't been used on a real Linux desktop yet. Starting the file:
**[Packrat on Linux](docs/linux.md)**.

## Guide

**[Getting started](docs/getting-started.md)** · **[Staging and Transfer](docs/staging-and-transfer.md)** ·
**[Files](docs/server.md)** · **[Media Inspection](docs/library-check.md)** · **[Overview](docs/overview.md)** ·
**[Jellyfin](docs/jellyfin.md)** · **[Docker](docs/docker.md)** · **[Phone app](docs/phone.md)** ·
**[every page of the guide](docs/README.md)**

Found a bug or have an idea? [Open an issue](https://github.com/cincottash/Packrat/issues).

## License

Copyright © 2026 cincottash. [GNU General Public License v3.0](LICENSE). Built with [Qt](https://www.qt.io) (LGPL-3.0),
[yt-dlp](https://github.com/yt-dlp/yt-dlp) and others: [credits](docs/reference.md#credits).
