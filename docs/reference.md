# Reference

[← Guide](README.md)

[Command line](#command-line) · [The app data folder](#the-app-data-folder) · [Passwords and keys](#passwords-and-keys) ·
[Credits](#credits) · [Theme credits](#theme-credits)

## Command line

| Option | What it does |
|---|---|
| `--update-all` | Check every channel and download what's chosen, with no window, then quit (for Windows Task Scheduler). The log goes to `update-all.log` in the app data folder. When a window is open with the same folder, that window does it. It ends with 0, or with 2 when one of its own files couldn't be read. |
| `--data-folder <folder>` | Use this app data folder for this run only. |
| `--sample` | Open made-up sample channels whose downloads are only simulated (nothing is saved). |
| `--self-check` | Check that every part of the program is there (SQLite, HTTPS, pictures, the torrent engine, SSH), print the result, and quit. |
| `--screenshot <file.png>` | Paint the window off-screen into a picture and quit (for this guide's pictures), with `--page`, `--theme`, `--size`, `--hover`, `--download`, `--settings-page` and more (`--help` lists them). |

## The app data folder

Chosen at the first start; **File ▸ Change App Data Folder** moves it: Packrat closes, copies everything there and opens
again. The old folder stays as it was. When the new one has settings of Packrat already, you choose: use those, or take
yours along. What was there then goes into a folder named `before-` with the date and time.

A file in it that can't be opened at the moment is never written over. A damaged one is kept as `<name>.broken-<date>`, and
Packrat says so.

| What | Where |
|---|---|
| Settings, with the servers and their media folders, the saved commands, and what was opened last with Go to Anything (at most 30) | `settings.json` |
| Channels and their videos | `channels.json` |
| Finished and failed [jobs](jobs.md#what-is-kept) (at most 200) | `jobs.json` |
| [On the Way to Jellyfin](on-the-way.md#what-is-kept): the files, how far each is, and the switches of the four steps | `way.json` |
| [Health and Alerts](health.md#what-is-kept): the history (at most 500 lines), the open alerts, what the drives said last | `alerts.json` |
| The last Media Inspection, and what is ignored | `library_check.json` |
| [Storage Cleanup](storage-cleanup.md): what it moved to a server's Trash (path, size, day), until that is put back or deleted | `room.json` |
| [Automatic Downloads](automatic-downloads.md): the feeds and their entries, the rules, what came | `auto_downloads.json` |
| yt-dlp, ffmpeg, Deno | `tools\` |
| The built-in torrent engine's torrents | `torrents\` |
| The IMDb title list | `imdb\` |
| The last scans of Storage Analyzer (names and sizes of the files, at most 12) | `space\` |
| Sync Folders: how both sides of each pair looked after its last sync (names, sizes and dates), to tell a new file from a deleted one | `sync\` |

[Server Config Backup](backup.md) writes into the folder you choose for it, and nowhere else: one folder per backup, with its files and
a `manifest.json`.

## On your server

For a command put [on a schedule](server.md#commands-on-a-schedule) and for every job added in [Task Scheduler](scheduler.md), under your own user:

| What | Where |
|---|---|
| Two lines for each command or job: a comment that starts with `# Packrat`, and the line itself | your crontab |
| The command, and the small script that runs it | `~/.local/share/packrat/commands`, `~/.local/share/packrat/run` |
| The last ten runs of each command: when, how it ended, the last 16 kB it said | `~/.local/share/packrat/results` |
| The last five crontabs as they were before a change | `~/.local/share/packrat/crontab-before` |

Without any command on a schedule and any job the folder can be deleted. The jobs themselves are only on the server: on this PC Packrat
keeps in `settings.json` when to tell you about each, and which of its runs you have seen.

While and after [Convert…](library-check.md#converting-a-film) in Media Inspection is used,
`~/.cache/packrat/convert` (`$XDG_CACHE_HOME` if it's set) has what is being converted, how far it is and how it ended. What
is done is taken out after a week, the next time Packrat connects.

## Passwords and keys

Passwords, keys and tokens (servers, qBittorrent, Jellyfin, DuckDNS, Nginx Proxy Manager, torrent feeds whose address
has a key in it, the backup password) are kept in Windows Credential Manager under `Packrat/…`, never in a file. On Linux they're files in
the app data folder that only your user can read. The phone app keeps its key and saved passwords encrypted by Android's
Keystore, and none of it goes into Android's backups.

## Credits

Built with [Qt](https://www.qt.io) (LGPL-3.0), [libtorrent](https://libtorrent.org), [libssh2](https://libssh2.org),
[libvterm](https://www.leonerd.org.uk/code/libvterm/) (MIT, with [repairs](../third_party/libvterm/CHANGES.md)) and
[OpenSSL](https://www.openssl.org). Films are played by [mpv](https://mpv.io) with [FFmpeg](https://ffmpeg.org) (GPL), which
the app fetches from [its own release](https://github.com/cincottash/Packrat/releases/tag/player-1), unchanged, with where its
source is. The phone app's editor and console use the font
[JetBrains Mono](https://www.jetbrains.com/lp/mono/) (SIL Open Font License). Downloads from YouTube are made by
[yt-dlp](https://github.com/yt-dlp/yt-dlp) with [ffmpeg](https://ffmpeg.org) and [Deno](https://deno.com), which the app
fetches from their own releases. Sponsor segments come from [SponsorBlock](https://sponsor.ajay.app).

The VPN page's flags come from [flagcdn.com](https://flagcdn.com) and its map from
[Natural Earth](https://www.naturalearthdata.com), both in the public domain.

Information courtesy of IMDb ([imdb.com](https://www.imdb.com)). Used with permission. The app uses IMDb's
non-commercial datasets, downloaded to your own PC.

## Theme credits

The Dark Themes and Light Themes use colors from these open-source editor color schemes, adjusted for
readability as app themes: Nord, Dracula, Solarized, Gruvbox, One Dark / One Light, Tokyo Night, Catppuccin
(Mocha, Macchiato, Frappé, Latte), Rosé Pine (main, Moon, Dawn), Everforest, Kanagawa (Wave, Lotus), Ayu (Dark,
Mirage, Light), Palenight, Night Owl, Cobalt2, Synthwave '84, Tomorrow (Night and Day), Monokai and Zenburn.
Thanks to their authors.
