title: Sync Folders With Your Server
intro: New files go from a folder on this PC to your server, or both folders are kept the same. Everything is shown before it runs.
minutes: 4
for: pc

## Before You Begin
- [Your server](#server) opens in Packrat.
- Both folders exist. The one on the server can be made while it is chosen.

## Steps
### Add a pair
Open **Transfer** and its tab **Sync Folders**, then click **Add Pair…**. Choose the folder on this PC, the server and the folder there.
open: transfer
### Choose how to sync
**Send New Files Only** sends what the server doesn't have yet. It never changes or deletes anything, so you can clear files from the PC after they were sent. **Send New and Changed Files** also replaces older ones on the server, **Get New Files From the Server** goes the other way, and **Keep Both Sides the Same** does both. Deleted files go to the Trash on the other side only if you tick that.
### Compare
Click **Compare…**. Every file that differs is listed with an arrow for where it goes. Click an arrow to change it, and take the tick off what should wait. Nothing has been changed so far.
### Sync
Click the blue button (it says how many files are synced) and confirm. The card shows how far it is, with **Pause** and **Stop**. **Report…** then says what became of every file.
tip: The first sync never counts a file as deleted, because nothing is known about either folder yet.
### Let it run automatically
Choose a time under **When**, such as **Every Day at 3:00 AM**, or **Custom Schedule…** for days from a calendar. It runs while Packrat is open, and only after you have synced it once.

## If It Doesn't Work
### A file was replaced by mistake
Nothing is written over. What a sync replaces is in the Recycle Bin of the PC or in the [Trash](#files) on the server. A drive without a Trash keeps the older file beside the new one, with its date in the name.
### It didn't run automatically
The card says why. A run that would move more than 20 files or a tenth of the folder to the Trash stops and waits for **Compare…**. So does one whose folder is empty all of a sudden, because a drive that isn't connected looks like that. With **Send New Files Only** an empty folder on the PC is fine.
### A file isn't sent
With **Send New Files Only**, a file whose name is already on the server stays as it is on both sides. **Compare…** lists it under **Same Name, Different Content**. Rename one of them, or choose **Send New and Changed Files**.
### Files are listed under Left Alone
They can't be the same on both sides: links, names Windows can't have, names that differ only in upper and lower case, or very long paths. Rename them, and the next sync takes them along.
### Compare… stays grey
Hold the pointer over it to see why. With a server that is **Read Only**, only **Get New Files From the Server** works.
### Every file counts as changed
The dates differ, and so do the contents. When only the dates differ, Packrat reads both files once and remembers that they are the same.

## Next Steps
- files
- transfer
