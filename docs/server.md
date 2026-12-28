# Server

[← Guide](README.md)

![The Server page connected: the status card, and the file manager with a clickable path, Places, the folder's list and a preview of the chosen folder](../.github/readme/server.png)

The Server page keeps your SSH servers and shows their status: disk space, uptime, and whether Jellyfin runs.

## Signing in

**Set Up Key Sign-In** (in a server's settings, or offered by **Connect**) asks for the password once, adds this PC's key
to the server and from then on signs in without a password; it also gives WSL a copy for rsync. A server your PC's
OpenSSH already trusts isn't asked about; a new one shows its key to trust.

A server can have two addresses, at home and in Tailscale: [Network](network.md#away-from-home-tailscale).

## The file manager

The Files card works on the server itself:

- **Getting around:** a clickable path (Ctrl+L to type one), **Back** and **Forward** (the mouse's side buttons,
  Alt+Left / Alt+Right), `..` for the folder above, and **Places**: Home, the Media Folder, Root, the Trash, and
  folders pinned or opened lately.
- **Finding:** a filter as you type (Ctrl+I); Enter searches every folder below; Ctrl+H shows hidden files; the
  preview pane (Alt+P) shows pictures, text and a video's length.
- **Changing:** cut, copy, paste and duplicate (done on the server, nothing goes through this PC), drag and drop
  onto folders, Places or the path, Delete to the **Trash** (with **Restore**), Shift+Delete for good, **Undo**
  (Ctrl+Z), renaming several files at once (F2), new folders and text files, **Compress** and **Extract**.
- **With Windows:** drop files and folders from Explorer to upload them, drag items onto Explorer to download them.
- **Properties** (Alt+Enter): a folder's size, how many files and folders it holds, dates, free space, and its
  permissions and owner, which can be changed.

## Console

**Console** opens terminal tabs on your servers.

## On your phone

**Add to Phone…** shows a code that the [phone app](phone.md) scans to know the server.
