# The phone app

[← Guide](README.md)

![Four screens of the phone app: Home with the server's state and eight large buttons, a docker-compose.yml open in the editor, the Docker containers with their state and load, and the Network screen with the home address and Tailscale](../.github/readme/phone.png)

The Android app (Android 9 or newer) opens the same servers: their files, config files, services, console and network, at
home and, through [Tailscale](network.md#away-from-home-tailscale), anywhere else.

## Installing it

1. On the phone, download **[Packrat-android.apk](https://github.com/cincottash/Packrat/releases/latest/download/Packrat-android.apk)**
   and open it. Android asks once whether to allow apps from that source; on a Samsung phone, **Auto Blocker** (in the
   phone's Settings, under Security and privacy) has to be off while you install it.
2. On the PC, choose **Add to Phone…** on the Server page; in the phone app, **Add a Server** and **Scan the Code From
   the PC**. Or type the server in by hand.
3. The phone makes a key of its own, asks for the server's password once to add it there, and doesn't keep the
   password. The key stays locked on the phone by Android.

A newer version installs over the one you have; its servers and settings stay.

## What it does

- **Files:** open folders, copy, move, rename, duplicate, new folders and files, upload from the phone and save to it,
  search, Properties. Deleting is off until you allow it in Settings, and then goes to the server's Trash.
- **Config Files:** finds `docker-compose.yml`, `.env` and similar files, and edits them with a row of the keys the
  phone's keyboard hides. **Save** keeps the version before it (**Undo the Last Save**) and offers to apply the change.
- **[Docker](docker.md):** containers, stacks, images, volumes and networks: start, stop, update, logs, a console inside,
  and the compose files.
- **Services:** Docker containers and system services in one list: Restart, Stop, Start and their logs.
- **Console:** a terminal with Esc, Tab, Ctrl and arrow keys, and saved commands.
- **Network:** which way the server is reached, Tailscale on the phone and on the server, DuckDNS and Nginx Proxy Manager.
- **[Tailscale](tailscale.md):** your machines and who is connected; with a key from Tailscale's website, also what the
  website can do: rename or remove a machine, DNS, users, access rules, keys.
- **Settings:** themes, text size, and a lock with fingerprint or PIN.
- **Scrolling screenshots:** the phone's own (**Capture more**, or Samsung's **Scroll capture**) take in a whole list, log
  or file, not just what's on the screen.

What it keeps and what it sends: **[Privacy policy](../PRIVACY.md)**.
