# Staging and Transfer

[← Guide](README.md)

## Staging

![The Staging page: downloaded release files, the movie or episode each one was matched to, and the new Jellyfin name](../.github/readme/staging.png)

Staging reads the folder your torrents download into, recognizes movies and episodes from their release names (with
IMDb's own title list, kept on your PC), and makes Jellyfin-named copies in a Ready folder: `Movie (Year)` and
`Show S01E02`, with IMDb IDs. The copies are hard links on the same drive, so they take no extra space and the originals
keep seeding.

1. It starts from qBittorrent's download folder, or any folder you choose.
2. Each file gets a match and a new name; **Choose Match** fixes a wrong one. **Download IMDb Titles** fetches IMDb's
   free title list once, for IMDb IDs in the folder names.
3. **Add to Ready Folder** makes the named copies; **Undo Last Run** takes them back.

The original files are never renamed or moved.

The page's second tab, [On the Way to Jellyfin](on-the-way.md), does all of this automatically if you want it to.

## Transfer

![The Transfer page: five named files ready to send to the media server with rsync](../.github/readme/transfer.png)

The page has two tabs: **Send Files**, described here, and [Sync Folders](#sync-folders).

Transfer sends the Ready folder to a [saved server](server.md) (rsync through WSL, or SFTP) or to a folder such as a
mounted share. **Preview** shows what would be sent.

**Folder on the Server** is the one that holds your `Movies` and `TV` folders. Left empty, it is the folder around
the server's [media folders](server.md#media-folders) `Movies` and `TV` (the drive that has both, if there are several), or the
media folder itself when that one holds everything. The line under it says where films and shows land.

What was sent is remembered: Transfer doesn't count it again, and Staging shows it as **Sent** when it has left the Ready
folder. **Media Info…** there shows what is inside a film (see [Media Info](server.md#media-info)). **Send Again** in the right-click menu makes a file count as new.

What is there already is never written over. A file of the same name with another size stays as it is, and the one here says
**Name Is Taken**. **Send Again** replaces it: once the new file is complete, the one that was there goes to the server's
Trash (in a folder, to the Recycle Bin).

**Take Sent Files Out of the Folder** removes a file from the folder here once it has arrived. The downloads themselves stay
(the Ready folder holds second names of them). To keep every file safe:

- **Send From** and **Send To** can't be the same folder, by whatever name, and **Send To** can't lie inside **Send From**.
- To a server, files are only taken out from a drive of this computer: a network drive can be the server's own folder.
- Folders of the Ready folder that are left with nothing in them go too, never the Ready folder itself.
- A file whose download is gone stays in the Ready folder, also with **Undo Last Run** and **Take Out of Ready Folder**: it is
  the only one left.
- The built-in copy checks the file on the server first. A file that was there already stays in the folder here.

Setting up [key sign-in](server.md#adding-a-server) also gives WSL a copy of the key, for rsync.

## Sync Folders

![Sync Folders: three pairs of folders, each on a card with what it does in words and when it runs](../.github/readme/sync.png)

Sync Folders copies between a folder on this PC and one on a server. Each pair has a card with its folders and with what it
does, in words. **How to Sync** has four choices:

| How to Sync | What it does |
|---|---|
| **Send New Files Only** (a new pair starts with it) | Sends what the server doesn't have yet. Nothing is ever changed, replaced or deleted on either side, and files cleared from the PC stay on the server. |
| **Send New and Changed Files** | Also replaces a file on the server when the one on the PC is newer. The older one goes to the server's Trash. |
| **Get New Files From the Server** | The other direction: the PC receives new and changed files, also those cleared from it, and the server stays as it is. |
| **Keep Both Sides the Same** | New and changed files go both ways. |

With **Send New Files Only**, a file that has the same name on both sides but different content is listed by **Compare…**
under **Same Name, Different Content** and left alone. An empty folder on the PC is fine, too: then there is nothing to send.

The other three have two more settings:

- **Move Deleted Files to the Trash on the Other Side** is off at first: a file that was deleted on one side stays on the
  other, or is copied again when it's missing on the side that receives.
- **Changed on Both Sides** is **Keep the Newer** (at first), **Ask Me** or **Keep Both**: the older one gets its date in its name.

**When** is **Manually**, or automatically from every 15 minutes to every Sunday, or a
[custom schedule](library-check.md#a-custom-schedule), while Packrat is running. Pairs made before there were these four
choices do exactly what they did, under the name that fits.

**Compare…** lists every difference before anything runs: what is new, changed or deleted, and on which side. Each file has
an arrow for where it goes, and a click changes it. Nothing that deletes is ticked beforehand. **Compare All…** does it for
every pair in one window. **Edit Pair…**, **Last Report…** and **Remove Pair…** are behind the **⋯** button of a card, and in its right-click menu.

What was the same after the last sync is remembered, so a deleted file can be told from a new one. In the first sync
nothing counts as deleted. Files of the same size with different dates are read on both sides to see if they are the same.

So that no file is lost:

- Nothing is written over or deleted for good. What is replaced goes to the Recycle Bin of the PC or to the Trash on the
  server first. A drive without one keeps the older file beside the new one, with its date in the name.
- A file is copied under another name, checked, given its date, and only then takes its place. A copy that was cut off is
  carried on with by the next sync.
- Nothing runs when a folder can't be reached, its drive isn't mounted, or it is empty although it had files last time.
- A run that starts automatically and would move more than 20 files or a tenth of the folder to the Trash stops and asks on the page.
- A file that changes while it is copied waits for the next sync.
- One way never changes the side the files come from, and never replaces a file that was changed on the other side.

Left alone and named in the list are links, names that Windows can't have, names that differ only in upper and lower case,
paths of more than 260 letters, and files that are still being downloaded. `Thumbs.db`, `desktop.ini`, `.DS_Store` and
unfinished downloads are skipped. Empty folders aren't copied.

With a server that is Read Only, only **Get New Files From the Server** works.
