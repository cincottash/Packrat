# Jellyfin

[← Guide](README.md)

![The Jellyfin page: what you were watching and the newest films, with Jellyfin's own menu at the left](../.github/readme/jellyfin.png)

The **Jellyfin** page is your Jellyfin server inside Packrat: your films and shows to look through and play, and for
administrators the whole admin panel.

## Signing in

Type the server's address (for example `http://media:8096`), your user name and your password. **Look on the Network** finds
Jellyfin servers at home by itself. **Use Quick Connect** signs you in without a password: you type the code it shows into
an app where you are signed in already.

The password goes only to your server. Packrat keeps the sign-in, not the password, in the system's own password store.

## Your media

| Part | What it does |
|---|---|
| **Home** | What you were watching, the next episodes, and what's new |
| **Libraries** | Every library with a filter, an order and a search |
| **A title** | Its picture, plot, cast, versions and episodes |
| **Favorites** | What you marked as one |

**Play** opens the file in VLC (or mpv) on this computer, plays it on a device where Jellyfin is open, or opens it in the
browser. VLC gets the file as it is, so Jellyfin doesn't learn how far you watched.

## The admin panel

Dashboard, Users, Libraries, Playback, Devices, Activity, Tasks, Plugins, Network, API Keys, Backups, Logs and Settings: the
pages Jellyfin has in the browser, in the colors of your theme. They are there when your user is an administrator.

What can't be taken back (removing a user, a library or a device, restoring a backup) asks first and says what goes. Removing
a library takes it out of Jellyfin only: its files stay where they are.

Every part is made of cards. Drag them, size them, lock them, and choose with **Customize** which ones there are.
