# Files and your server

[← Guide](README.md)

![The Files page: tabs and a row of commands at the top, places at the left, a folder of films shown with their posters, and the details of the chosen one at the right](../.github/readme/server.png)

The Files page works on the server itself: a film that is copied there doesn't go through your PC. It also shows how the
server is: the free space of its drive, how long it has been running, and whether Jellyfin runs.

## Adding a server

**Add a Server…** asks for a name, the address and your user name. **Set Up Key Sign-In…** (there, or offered by
**Connect**) then asks for the password once, adds this PC's key to the server and from then on signs in without a
password; it also gives WSL a copy for rsync. A server that your PC's OpenSSH already trusts isn't asked about; a new one
shows its key to trust.

A server can have two addresses, at home and in Tailscale: [Network](network.md#away-from-home-tailscale).

## Read Only

**Read Only** (in the server's settings, or in the menu of the server's name on the Files page) lets the app look at a
server and copy from it, but not change or delete anything on it. It takes effect at once, on every page: files, transfers
to it and Docker; what changes something is greyed out, and a padlock marks the server in every list. What you type into
the Console isn't covered, and neither are changes made in Jellyfin.

## Views

Hold **Ctrl and turn the mouse wheel**: the pictures grow or shrink, and past the smallest the view changes to tiles, a list and
details, as in Windows. The buttons at the top right do the same. Folders of films and shows show their posters, pictures
show themselves, and each folder keeps the view you gave it.

![The same folder in the quiet look: the folder's name large, the films as posters, and a bar at the bottom with what can be done with the two chosen ones](../.github/readme/files-quiet.png)

**View ▸ Tabs and Commands** switches between two looks: with tabs, a row of commands and the details of what's chosen,
or a quiet one with just your files. In the quiet one a bar comes up when something is chosen.

## What it can do

- **Getting around:** a clickable path (Ctrl+L to type one), **Back** and **Forward** (the mouse's side buttons,
  Alt+Left / Alt+Right), tabs (a middle click opens a folder in a new one; they're back at the next start), and
  at the left Home, the Trash, and folders pinned or opened lately.
- **Drives:** every drive of the server with its free space, at the left. A new one appears by itself.
- **Finding:** a filter as you type (Ctrl+K); Enter searches every folder below; Ctrl+H shows hidden files.
- **Changing:** cut, copy, paste and duplicate, drag and drop onto folders, places or the path, Delete to the **Trash**
  (with **Restore**), Shift+Delete for good, **Undo** (Ctrl+Z), renaming several files at once (F2), new folders and
  text files, **Compress** and **Extract**. Copies, uploads and downloads run in the background, with a list of them.
- **Trash:** each drive has its own, as Linux desktops keep it (`.Trash-1000` at its top, `~/.local/share/Trash` for the
  home folder's drive), so deleting a season takes no time and no room elsewhere. Where the user may not make a folder at
  a drive's top there can't be one: then the app says how much would have to be copied to the system drive, and asks.
  An administrator can make it once: `sudo install -d -m 700 -o USER /DRIVE/.Trash-$(id -u USER)`.
- **With Windows:** drop files and folders from Explorer to upload them, drag items onto Explorer to download them.
- **Playing:** opening a film or a song plays it in Packrat, straight from the server. More: [Playing](jellyfin.md#playing).
- **Details** (Alt+P): a picture, the text of a file, a video's length, what's in a folder and how big it is.
- **Properties** (Alt+Enter): the size of a folder and how many files it holds, dates, free space, and the permissions and
  owner, which can be changed.

## Console

**Console** opens terminal tabs on your servers. A session that has ended connects again with Enter.

## On your phone

**Add to Phone…** (a click on the server's name) shows a code that the [phone app](phone.md) scans to know the server.
