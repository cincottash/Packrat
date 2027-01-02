# Storage Cleanup

[← Guide](README.md)

![Storage Cleanup: two kinds of files that can go, a list of second copies with ticks, and what is in the Trash](../.github/readme/storage-cleanup.png)

A drive that is nearly full holds things nobody would miss: half downloads, samples, and second copies of films.
**Storage Cleanup** is the third tab of [Storage Analyzer](space.md), beside Tree View and File View, and adds up what can go
from one drive of the server without losing a film. You tick what goes, read the exact list, and it moves to the Trash of its
drive. After 7 days it can be deleted for good, by a click.

Nothing is ticked beforehand. Nothing is ever deleted automatically.

## What it knows

The page starts no check automatically and works with what the last [Media Inspection](library-check.md) of the server found.
Without one it says so and offers **Check Now**; a check only reads.

| Recoverable space | What it is |
|---|---|
| **Left-Over Files** | Half downloads, samples and packed downloads that the check found |
| **Duplicates** | The lesser copy of a film or show that is there twice. The better one stays, and so does an episode that only the lesser copy has. Subtitles go along with their episode, and the list says when the copy that stays has none |

At the top, choose the drive. The bar shows how much of what can go is ticked. **Worth Knowing** says which copy of a film
stays, or why a file can't go now.

## Free up

**Free Up…** looks at every chosen file once more, asks Jellyfin who is watching, and shows the exact list: each file with its
folder, size and reason, which copy stays, how many there are, how large they are together and on which drive. **Save the List…** writes it into
a text file.

After **Move … to Trash** the files go to the Trash of their own drive, a few at a time. Right before each few are moved they
are looked at again: one that was changed, that somebody watches now, or that is being converted stays where it is, and a
window says which and why. **Undo** (Ctrl+Z) brings everything back. **Stop** ends it after the few that are being worked on.

Files in the Trash still take up room. That is why the page says how much is free *once the Trash is emptied*.

## In the Trash

Packrat remembers what this page moved: where from, how large, and when. After 7 days the card says "28 files can go for good
(57.1 GB)", and so does the number beside Storage Analyzer in the sidebar.

- **Empty…** shows the list of exactly those files and asks once. Then they are gone.
- **Put Back…** brings back all that this page moved to the Trash.
- What was put back, changed or replaced since then is left alone, and this page forgets it: from then on only the Files page
  has it. Everything else in the Trash is left alone too.
- When the drive isn't there (unplugged, not mounted), nothing is deleted and nothing is forgotten.
- The 7 days are counted by the clock of this PC and by the server's. Both have to agree.
- To empty the Trash sooner, or to put back single files, open the Trash on the [Files](server.md) page.

## What is never offered

- a library's own folder, a download folder, and anything outside of them
- a file that is being watched, sent, converted, downloaded or seeded, and one that was changed in the last 10 minutes
- the only copy of a film
- a left-over that has a film of Jellyfin's in it
- a file with a second name on the drive (a hard link, as Sonarr and Radarr make them): deleting one of the two frees nothing
- anything on a server that is **Read Only**

If Packrat isn't signed in to Jellyfin, or not connected to qBittorrent, it can't see whether a file is being watched or
seeded. The list says so before you agree.

## What it doesn't do

Films aren't converted to make them smaller: a film converted so that every device plays it often gets larger. Nor are they
moved to another drive; the Files page does that. Logs and caches of the server aren't touched.
