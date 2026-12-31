title: Keep Two Folders the Same
intro: A folder on this PC and one on your server, in both directions or one way. Everything is shown before it runs.
minutes: 4
for: pc

## Before You Begin
- [Your server](#server) opens in Packrat.
- Both folders exist. The one on the server can be made while it is chosen.

## Steps
### Add a pair
Open **Transfer** and its tab **Sync Folders**, then click **Add Pair…**. Choose the folder on this PC, the server and the folder there.
open: transfer
### Set the rules
**Direction** says which side gets the other's files. **Deletions** starts as **Never Delete**: a file that is gone on one side stays on the other. **Changed on Both Sides** keeps the newer file, and the older one goes to the Trash.
### Compare
Click **Compare…**. Every file that differs is listed with an arrow for where it goes. Click an arrow to change it, and take the tick off what should wait. Nothing has been changed so far.
### Sync
Click the blue button (it says how many files are synced) and confirm. The card shows how far it is, with **Pause** and **Stop**. **Report…** then says what became of every file.
tip: The first sync never counts a file as deleted, because nothing is known about either folder yet.
### Let it run by itself
Choose a time under **When**, such as **Every Night at 3:00**. It runs while Packrat is open, and only after a first sync by hand.

## If It Doesn't Work
### A file was replaced by mistake
Nothing is written over. What a sync replaces is in the Recycle Bin of the PC or in the [Trash](#files) on the server. A drive without a Trash keeps the older file beside the new one, with its date in the name.
### It didn't run by itself
The card says why. A run that would move more than 20 files or a tenth of the folder to the Trash stops and waits for **Compare…**. So does one whose folder is empty all of a sudden, because a drive that isn't connected looks like that.
### Files are listed under Left Alone
They can't be the same on both sides: links, names Windows can't have, names that differ only in upper and lower case, or very long paths. Rename them, and the next sync takes them along.
### Compare… stays grey
Hold the pointer over it to see why. With a server that is **Read Only**, only **Server to PC** works.
### Every file counts as changed
The dates differ, and so do the contents. When only the dates differ, Packrat reads both files once and remembers that they are the same.

## Next Steps
- files
- transfer
