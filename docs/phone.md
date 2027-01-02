# The phone app

[← Guide](README.md)

![Four screens of the phone app: Home with the server's state and ten large buttons, the Files screen with a film folder and its posters, a docker-compose.yml open in the editor, and the Docker containers with their state and load](../.github/readme/phone.png)

The Android app (Android 9 or newer) opens the same servers: their files, config files, services, console and network, at
home and, through [Tailscale](network.md#away-from-home-tailscale), anywhere else.

## Installing it

1. On the phone, download **[Packrat-android.apk](https://github.com/cincottash/Packrat/releases/latest/download/Packrat-android.apk)**
   and open it. Android asks once whether to allow apps from that source; on a Samsung phone, **Auto Blocker** (in the
   phone's Settings, under Security and privacy) has to be off while you install it.
2. On the PC, choose **Add to Phone…** on the Files page; in the phone app, **Add a Server** and **Scan the Code From
   the PC**. Or type the server in manually. The code brings all of the server's media folders along; in the form, each has
   its path and what it holds, and **Add a Media Folder** adds one more.
3. The phone makes a key of its own, asks for the server's password once to add it there, and doesn't keep the
   password. The key stays locked on the phone by Android.

If the server shows another key than before, the app sends it nothing and shows both fingerprints. That is normal after the
server was set up anew: **Trust the New Key…** asks once more, and the new key takes the old one's place at that address as
soon as the sign-in with it has worked.

A newer version installs over the one you have; its servers and settings stay.

## What it does

- **Overview:** what needs attention on the server (a full or failing drive, a container that stopped, a service that failed),
  with the buttons that help, how busy it is and how full its drives are. The rules are those of the PC's
  [Health and Alerts](health.md), as they are at first. The phone asks only while the screen is open: nothing looks at your server while the app is closed.
- **Jellyfin:** who is watching, with Pause and Stop; what is new; the libraries as posters, with search; each title's facts;
  and **Scan the Libraries**. You sign in with your Jellyfin user name and password, or a Quick Connect code. The movies
  themselves play in Jellyfin: **Open in Jellyfin** goes there. The phone goes to Jellyfin's address directly, so away from
  home it needs [Tailscale](network.md#away-from-home-tailscale) or an address on the internet.
- **Files:** a list, or pictures with the posters of your films: spread two fingers to make them larger, pinch to go back.
  Hold one item to choose several; the bar at the bottom downloads them (whole folders too, into the phone's Download
  folder), copies, moves or renames them. Upload from the phone, new folders and files, search, Properties. Every drive of
  the server is in the row at the top. A tap on a picture shows it on the whole screen: two fingers or a double tap go closer,
  a swipe goes to the next one of the folder. Deleting is off until you allow it in Settings, and then goes to the server's Trash.
- **Config Files:** finds `docker-compose.yml`, `.env` and similar files, and edits them with a row of the keys the
  phone's keyboard hides. **Save** keeps the version before it (**Undo the Last Save**) and offers to apply the change.
- **[Docker](docker.md):** containers, stacks, images, volumes and networks: start, stop, update, logs, a console inside,
  and the compose files.
- **Services:** Docker containers and system services in one list: Restart, Stop, Start and their logs.
- **Console:** a terminal with Esc, Tab, Ctrl and arrow keys, and saved commands.
- **Network:** which way the server is reached, Tailscale on the phone and on the server, DuckDNS and Nginx Proxy Manager.
- **[Tailscale](tailscale.md):** your machines and who is connected; with a key from Tailscale's website, also what the
  website can do: rename or remove a machine, DNS, users, access rules, keys.
- **Guide:** the book at the top of the first screen. How things are set up, and what to do when something doesn't work, step by
  step and without the internet. Steps that are done already have their tick.
- **Settings:** themes, text size, and a lock with fingerprint or PIN.
- **Read Only:** a switch in each server's settings (**Edit** in the list of servers, or a tap on the padlock). The phone
  can then look at that server and copy from it, but not change or delete anything on it: what changes something is grey and
  says why, and an upload that isn't finished waits. The switch is this phone's own; the PC has another one. What you type into the
  Console isn't covered.
- **Scrolling screenshots:** the phone's own (**Capture more**, or Samsung's **Scroll capture**) take in a whole list, log
  or file, not just what's on the screen.

## In the background

Android cuts an app's connections a few seconds after you leave it. **Stay Connected in the Background** (asked once, and
in Settings) keeps console sessions, uploads and downloads going. Android shows a notification as long as it does, with
the progress of a transfer; **Disconnect** in it ends the connection.

When the network goes away, the app says so and connects again automatically as soon as there is one; a console then begins a
new session. An upload or a download waits: its bar keeps the part that is done and says that it waits for the connection,
**Stop** ends it, and it goes on automatically from what is really there. Files that were done aren't sent again. An upload also
goes on after Android has closed the app: open Packrat again, and it continues once that server is connected. One that you
stopped goes on where it was when you send the same file again. A full drive, a missing permission or a file that was changed
or is gone ends it at once, with the reason.

What it keeps and what it sends: **[Privacy policy](../PRIVACY.md)**.
