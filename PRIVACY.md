# Packrat privacy policy

*Last updated: December 31, 2026.*

Packrat looks after your own media server from an Android phone, and brings media home to it from a Windows or Linux
computer. It is made by cincottash. This page says what happens to your information when you use it. In short: **the
phone app talks to the server you add, and to nobody else unless you use one of the features named below. Packrat has no
accounts, no ads, no analytics and no tracking, and its developer receives none of your data.**

## What the phone app keeps on your phone

- The servers you add (name, addresses, port, user name, media folder, and whether Read Only is on), the commands you save,
  and your settings.
- The app's own SSH key, and, if you enter them, your Tailscale key, your DuckDNS token and your Nginx Proxy Manager
  email and password. These are encrypted with a key that Android's Keystore holds and never gives out.
- If you sign in to Jellyfin: its address, your user name, a random number that stands for this phone, and the sign-in that
  Jellyfin gives the app, encrypted in the same way. Your Jellyfin password is **not** kept.
- What the Overview last showed of each server: drives, containers, load and what needed attention.
- This phone's own address in your Tailscale network, to mark it in the list of your machines.
- An upload that isn't finished: which server and folder it goes to, and the address, name and size of each of its files on
  the phone, never what is in them. It is kept until the upload is done, you stop it or a file can't be read any more, so
  that it can go on after Android has closed the app.
- Your server's password is **not** kept. It is used once, to add the phone's key to the server.

All of it is in the app's private storage, which other apps can't read, and it is left out of Android's backup. Removing
a server in the app deletes its entry. Uninstalling the app, or Clear Storage in Android's settings for it, deletes
everything. To end the phone's access to a server, also remove its line from `~/.ssh/authorized_keys` there.

## What the phone app sends, and to whom

- **Your server.** Everything you do in Overview, Files, Config Files, Docker, Services, Console and Network goes over an
  encrypted SSH connection from your phone straight to the server you added. There is no Packrat server in between.
- **Your Jellyfin (optional).** If you sign in, your user name and password go to the address you typed, once. After that the
  app asks your Jellyfin what is new, what is in your libraries and who is watching, and sends it what you tap (Pause, Stop,
  Scan). If the address starts with `http://`, this connection isn't encrypted by Packrat; through Tailscale it is
  encrypted by Tailscale.
- **Where your Docker images come from.** When you check for updates or download an image, your server (not your phone)
  asks Docker Hub or the registry the image is from.
- **Tailscale (optional).** Without a key, the list of your machines comes from your server. If you enter a key from
  Tailscale's website, the app asks api.tailscale.com over HTTPS for your network's machines, users, names, rules, log and
  settings while you look at them, and sends it the changes you make. What it answers is shown and not kept. Tailscale
  handles this under [its own privacy policy](https://tailscale.com/privacy-policy).
- **DuckDNS (optional).** When you tap Update, your DuckDNS name, your token and your home's internet address go to
  duckdns.org over HTTPS. To learn that address, your server (not your phone) asks api.ipify.org. DuckDNS and ipify
  handle the request under their own terms.
- **Nginx Proxy Manager (optional).** Your email and password for it go to the address you typed, which is normally in
  your own home network. If that address starts with `http://`, this connection isn't encrypted by Packrat; through
  Tailscale it is encrypted by Tailscale.
- **Scanning the code from the PC (optional).** The scanner is a part of Google Play services. The picture stays on your
  phone and Packrat gets only the code's text. Google collects diagnostic data about the scanner's use (information
  about the device and the app, identifiers of the installation, performance figures) as it describes for
  [ML Kit](https://developers.google.com/ml-kit/android-data-disclosure), under
  [Google's privacy policy](https://policies.google.com/privacy). Typing the server in manually avoids it.
- **Links and other apps.** Tailscale's buttons open the Tailscale app, its page in the store or Tailscale's website, and
  Privacy Policy opens this page in your browser. Those have their own policies.

Packrat doesn't sell or share your information with anyone.

## The phone app's permissions

- **Internet and network state:** to reach your server.
- **Fingerprint or PIN:** only for the app's lock, when you turn it on. Android does the check; Packrat gets a yes or a
  no, never your fingerprint or PIN.
- **Files:** you choose what to upload with Android's own file picker; Packrat sees only that, and may read it only until
  the upload is done. What you download goes into the
  phone's Download folder, under Packrat, or where you choose.
- **Running in the background and notifications (optional):** only when you turn on Stay Connected in the Background. The app then keeps
  its connection to your server while another app is in front, and Android shows a notification with the server's name
  and the progress of a transfer. Nothing of it goes on after you tap Disconnect.
- It doesn't ask for the camera, your location or contacts.

## The apps for Windows and Linux

They work the same way: settings, lists and logs stay in the app's folder on your computer. Passwords and tokens are kept
in Windows Credential Manager, or on Linux in a file that only your user can read. Some features keep something more:

- **Go to Anything** remembers the last 30 things you opened with it (pages, commands, folders, films), on your computer
  only. It looks films up in your own Jellyfin.
- **Saved Commands** are kept on your computer. A command that you put on a schedule is also written to your server, under
  your own user: its lines in the server's timetable (crontab), the command, and what its last ten runs said. The
  [reference](docs/reference.md#on-your-server) says where.
- **Task Scheduler** shows the jobs in your user's timetable (crontab) on the server and what the system runs automatically. It
  reads them; nothing is scheduled until you add a job. A job you add or change is written to your server, under your own
  user: its line in the crontab, its commands, what its last ten runs said, and the last five versions of the crontab.
- **Jobs** keeps the last 200 finished downloads, uploads, scans and other jobs on your computer: their names, when they
  ended and how, with the server or folder.
- **On the Way to Jellyfin** keeps a list of the files in your staging folder on your computer: their names, sizes, how far
  each one is, where on your server it went and its number in Jellyfin. Files go to your own server only.
- **Automatic Downloads** keeps your feeds and rules, what was in the feeds and what came of it on your computer. The
  address of a feed that holds a key is kept like a password.
- **Server Config Backup** writes the compose files, settings and lists you chose from your server into a folder of your choice
  on your computer. Passwords in them are left out, or locked with a password of yours. A backup of Jellyfin, if you ask
  for one, is made by Jellyfin itself and holds its users with their scrambled passwords.
- **Health and Alerts** asks the servers you let it watch every 2 minutes how they are, and once a day what their drives say
  about themselves. It only reads. The last 500 alerts, the names of servers, containers and services, and the drives'
  values with their serial numbers are kept on your computer. While it is on, Packrat also asks your Jellyfin whether it
  answers. Nothing of it goes anywhere else.
- **Media Info** reads what is inside a film on your server or your computer. It isn't kept and goes nowhere else.
- **Media Inspection** converts a film on your server only. The film's name and how far it is are kept there for a week, under
  your own user.
- **Storage Cleanup** asks your own Jellyfin what is being watched right now. That isn't kept. Of the files it moved to your
  server's Trash, your computer keeps the place, the size, the day and the reason, until they are put back or deleted for
  good.
- **Find Subtitles** asks your own Jellyfin, and Jellyfin asks the site of the subtitle plugin you installed there. The
  texts you look at are on your computer only while the window is open.

The apps contact these services when you use the feature:

- **YouTube**, for the channels and videos you fetch (through yt-dlp), and **SponsorBlock**, if you have sponsor segments
  marked or cut.
- **GitHub**, to download yt-dlp, FFmpeg and Deno, and **IMDb**, to download its public list of titles for naming.
- The **feeds** you add to Automatic Downloads, and the sites their entries point to.
- The **torrent search sites** you search, and other people in a torrent, who can see your internet address (or your
  VPN's).
- **Tailscale** (api.tailscale.com), if you enter a key from its website: your network's machines, users, names, rules,
  log and settings, and the changes you make.
- The sites that hold a title's pictures (image.tmdb.org, artworks.thetvdb.com, assets.fanart.tv, m.media-amazon.com and
  others), when you open **Pictures and Details** in Jellyfin: your Jellyfin finds them, and Packrat loads the small
  pictures you choose from.
- **Docker Hub** and other registries, asked by your server, when you check its Docker images for updates or download one.
- **Your own** server, Jellyfin, qBittorrent, DuckDNS and Nginx Proxy Manager, with what you entered for them; and
  api.ipify.org, to learn your internet address.

Each of them sees your internet address, as with any visit to a website. None of this goes to Packrat's developer.

## Children

Packrat is a tool for people who run a server. It isn't directed at children, and its developer collects no personal
information from anyone.

## Changes and contact

If this policy changes, the new version is on this page with a new date. Since the developer holds none of your data,
there is nothing to ask to have deleted. Questions or concerns: open an issue at
[github.com/cincottash/Packrat/issues](https://github.com/cincottash/Packrat/issues).
