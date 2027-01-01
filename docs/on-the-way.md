# On the Way to Jellyfin

[← Guide](README.md)

![On the Way to Jellyfin: the four steps with their switches, and a list of downloads, each with a line of four signs that says how far it is](../.github/readme/way.png)

The second tab of [Staging](staging-and-transfer.md) follows every new download through four steps until Jellyfin shows
it. Each step is a switch of its own, **Manually** or **Automatically**. All of them are manual at first, and before a step is
set to **Automatically** for the first time, Packrat says what it will then do without asking.

| Step | Automatically |
|---|---|
| **Downloaded** | Watches the staging folders and puts new files on the list once they are complete |
| **Named** | Makes the Jellyfin name in the source folder, for sure matches only |
| **Sent** | Copies one file after another to the target folder of its source folder, with the method of the Transfer page |
| **Seen by Jellyfin** | Lets Jellyfin look through the libraries that got new files, then waits until each title is there |

## When a file counts as downloaded

A torrent of the running engine (qBittorrent or the built-in one) counts by its own state. Any other file counts when its
size and date have stood still for a minute, it has no name of an unfinished download, and no other program is writing it.
The folder is also looked at now and then, because network drives don't report new files.

What lay in the folder before the first time stays where it is. A line says how many files there are, with **Show Them** and
**Put Them on Their Way…**.

## What needs a look

A file that can't go on stops with its reason, and the others go on: two films of the same name, no match, another file of
that name on the server. The button at the bottom changes with the chosen file: **Choose Match…**, **Add to Source Folder**,
**Choose Target Folder…**, **Send Now**, **Sign In…**, **Try Again**, **Open in Jellyfin**.

A show or film that can go to several [target folders](staging-and-transfer.md#folders) waits until you choose one, for all of its
files at once. The Jobs menu and a notification say so, and a click on either asks. Packrat never guesses. A title has arrived once
Jellyfin shows it, in whichever folder of the library.

When the server doesn't answer or the connection breaks, the file is tried three times, with a pause of 1 minute and then
of 5. After that it needs a look, and is still tried again every 15 minutes. If the server is full, it is tried again every
10 minutes. While the server is Read Only the files wait, and go on when it isn't any more.

**Leave Out** takes a file off the way and is remembered; nothing is deleted. **Pause All** holds everything.

## So that no file is lost

- The downloads are never renamed, moved or deleted.
- Nothing on the server is replaced or deleted. A file of the same name and size counts as sent; a different one stops yours.
- A file is sent under another name and gets its real one when all of it is there. A copy that was cut off is carried on with.
- **Take Sent Files Out of the Source Folder** on the Transfer page counts here too, and the step **Sent** says so.

What you do manually counts as well: names made on the tab Files, files sent on the Transfer page, a scan in Jellyfin.

## What is kept

`way.json` in the app data folder has the files with their names, sizes, how far each is, where it was sent and its number in
Jellyfin, and the switches of the four steps. A restart goes on from there and sends nothing twice. Nothing of it leaves
this PC; only your own server and your own Jellyfin are asked.
