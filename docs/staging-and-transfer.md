# Staging and Transfer

[← Guide](README.md)

## Folders

The card **Folders** is at the top of Staging and of Transfer, and shows the same on both: **staging folders**, where downloads
land; **source folders** on this PC, with the files named for Jellyfin; and **target folders** on a server, or on a mounted
share. Lines show what goes where.

- **Add Staging Folder…**, **Add Source Folder…** and **Add Target Folder…** add one; a folder can also be dropped on its column.
- Draw a line from the dot of one folder to another one to link them, or use **Link To** in the right-click menu. Click a line
  and press **Del** to remove it.
- **Takes** in the menu of a source folder says what it is for: **Movies**, **TV Shows** or **Both**. A folder for both has
  the folders `Movies` and `TV` in it, one for a single kind hasn't.
- **Remove from Packrat** takes a folder off the card. Nothing in it is touched.
- A folder that isn't there is red, and a click on it chooses another one.
- The free space of a server's drive is from the last time you were connected: the card never connects for it.

Until you choose something, the staging folder is the one your torrents download into, the source folder is beside it, and the
targets are the media folders in the server's settings.

With more than one target folder for the same kind, such as TV shows on two drives, you are asked where each show goes.

## Staging

![The Staging page: downloaded release files, the movie or episode each one was matched to, and the new Jellyfin name](../.github/readme/staging.png)

Staging reads the staging folders, recognizes movies and episodes from their release names (with
IMDb's own title list, kept on your PC), and makes Jellyfin-named copies in the source folder for their kind: `Movie (Year)`
and `Show S01E02`, with IMDb IDs. The copies are hard links on the same drive, so they take no extra space and the originals
keep seeding.

1. Start from qBittorrent's download folder, or the folders you choose.
2. Each file gets a match and a new name; **Choose Match** fixes a wrong one. **Download IMDb Titles** fetches IMDb's
   free title list once, for IMDb IDs in the folder names.
3. **Add to Source Folder** makes the named copies; **Undo Last Run** takes them back.

The original files are never renamed or moved.

The page's second tab, [On the Way to Jellyfin](on-the-way.md), does all of this automatically if you want it to.

## Transfer

![The Transfer page: five named files ready to send to the media server with rsync](../.github/readme/transfer.png)

The page has two tabs: **Send Files**, described here, and [Sync Folders](#sync-folders).

Transfer sends the source folders to their target folders: on a [saved server](server.md) (rsync through WSL, or SFTP), or a
folder such as a mounted share. **Preview** shows what would be sent, and the column **Target Folder** says where each file goes.

When something has more than one target folder, **Start Transfer** first asks **Where Should These Go?**: one line for each show or
film, with its target folders, their free space and the seasons that are there already. A folder without enough room can't be
chosen; what goes to the same drive is counted together. The choice can also be made in the list, with **Target Folder** in the
right-click menu. The choice is kept until everything has arrived, so a transfer that was cut off goes on to the same folder, and the next
episodes are asked about again.

One run can send to several folders, one after another. If one of them can't be reached, the others still get their files.

What was sent is remembered: Transfer doesn't count it again, and Staging shows it as **Sent** when it has left the
source folder. **Media Info…** there shows what is inside a film (see [Media Info](server.md#media-info)). **Send Again** in the right-click menu makes a file count as new.

What is there already is never written over. A file of the same name with another size stays as it is, and the one here says
**Name Is Taken**. **Send Again** replaces it: once the new file is complete, the one that was there goes to the server's
Trash (in a folder, to the Recycle Bin).

**Take Sent Files Out of the Source Folder** removes a file from the folder here once it has arrived. The downloads themselves
stay (the source folder holds second names of them). To keep every file safe:

- A source folder and its target can't be the same folder, by whatever name, and the target can't lie inside the source.
- To a server, files are only taken out from a drive of this computer: a network drive can be the server's own folder.
- Folders in it that are left with nothing in them go too, never the source folder itself.
- A file whose download is gone stays in the source folder, also with **Undo Last Run** and **Take Out of Source Folder**:
  it is the only one left.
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
