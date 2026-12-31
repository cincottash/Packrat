title: Find What's Wrong in Your Library
name: Library Check
info: Names, posters, gaps, left-over files
intro: One click lists the films without a poster, the missing episodes, the doubles and what downloads left behind.
minutes: 4
for: pc

## Before You Begin
- Your server is in Packrat, for the names and the left-over files.
- You are [signed in to Jellyfin](#jellyfin), for posters, subtitles and what has to be converted.

One of the two is enough to begin with. The page says what it couldn't look at.

## Steps
### Check
Open **Library Check** and click **Check Now**. A check only reads. It changes nothing, on the server or in Jellyfin.
open: librarycheck
### Look at a list
Each kind has a card with its number. **Show** opens the list. Right-click a line for everything you can do with it. Make a card taller and it names more of them.
### Give files a better name
**Rename…** shows every old name with its new one before anything happens. Subtitles and folders go along. Not the right film? **Choose Match…** looks for another one.
### Get missing posters
**Look Up Again…** lets Jellyfin search once more, and shows what it found first. You need to be an administrator of Jellyfin.
### Keep one of two
**Compare…** puts the files of one film side by side. Choose the one to keep. The other one goes to the Trash.
### Clear away what's left over
Tick what may go in **Left-Over Files** and click **Move to Trash…**. Nothing is ticked before, and the list of what goes comes first.
tip: Was it the wrong one? **Undo** puts it back. Until the next check it's in the **Tools** menu too, under **Library Check**. Later you find it in the Trash on the **Files** page.

## What Is Never Offered
- A file that changed in the last few minutes: it may still be on its way.
- A folder with anything in it that Packrat doesn't know.
- Something you chose **Ignore** for. **Ignored** has the list, and **Stop Ignoring** brings it back.

## If It Doesn't Work
### A film is in the list, but it's all right
Choose **Ignore**. It isn't counted any more.
### Missing episodes aren't found
Packrat finds gaps between the episodes you have. Whether a season goes on after your last one, only Jellyfin knows: switch on its missing episodes in the library's settings.
### Too many subtitles are missing
In **What to Check**, open **Subtitles** and tick only the languages you need. **Only Where the Sound Is in Another Language** leaves out the films you understand anyway.
### The buttons are grey
Point at one: it says why. Often the server is **Read Only** in its settings.

## Next Steps
- jellyfin-wont
- staging
- files
