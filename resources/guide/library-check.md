title: Find What's Wrong in Your Library
name: Media Inspection
info: Names, posters, gaps, left-over files
intro: One click lists the films without a poster, the missing episodes, the duplicates and what downloads left behind.
minutes: 5
for: pc

## Before You Begin
- Your server is in Packrat, for the names and the left-over files.
- You are [signed in to Jellyfin](#jellyfin), for posters, subtitles and what has to be converted.

One of the two is enough to begin with. The page says what it couldn't look at.

## Steps
### Check
Open **Media Inspection** and click **Check Now**. A check only reads. It changes nothing, on the server or in Jellyfin.
open: librarycheck
### Let it check automatically
**When** on the card **What to Check** has **Every Day**, **Every Week** and **Custom Schedule…**. The custom one has a calendar: choose how often, the days and the time, and click the day it starts on. It checks while Packrat is open, and makes up for a missed one at the next start.
### Look at a list
Each kind has a card with its number. **Show** opens the list. Right-click a line for everything you can do with it. Make a card taller and it names more of them.
### Give files a better name
**Rename…** shows every old name with its new one before anything happens. Subtitles and folders go along. Not the right film? **Choose Match…** looks for another one.
### Get missing posters
**Look Up Again…** lets Jellyfin search once more, and shows what it found first. You need to be an administrator of Jellyfin.
### Clear up duplicates
**Duplicates** lists every copy of a film or show on a line of its own, and a bracket holds the copies of one title together. **Only in This One** says what no other copy has. Tick the copy you don't want and click **Move to Trash…**. One copy always stays, and so does an episode that is only in the copy you remove. **Compare…** shows the copies side by side first, a show with all its seasons.
### Convert what most devices can't play
**Convert…** makes a new file on the server, one film after the other, and keeps going when Packrat is closed. Only what doesn't play is made anew. The old file goes to the Trash after the new one was checked, and not while somebody watches the film.
### Get missing subtitles
**Find Subtitles…** lets Jellyfin search, and shows how well each one fits, the best first. **Play With These** shows the film with them before you keep them.
### Look for missing episodes
**Search Torrents…** opens the Torrents page with the name of the episode filled in. Nothing is searched or downloaded automatically.
### Clear away what's left over
Tick what may go in **Left-Over Files** and click **Move to Trash…**. Nothing is ticked before, and the list of what goes comes first.
tip: Was it the wrong one? **Undo** puts it back. Until the next check it's in the **Tools** menu too, under **Media Inspection**. Later you find it in the Trash on the **Files** page.

## What Is Never Offered
- A file that changed in the last few minutes: it may still be on its way.
- A folder with anything in it that Packrat doesn't know.
- Something you chose **Ignore** for. **Ignored** has the list, and **Stop Ignoring** brings it back.

## If It Doesn't Work
### A show on two drives isn't in Duplicates
That's right when each season is on one drive only: then nothing is there twice. Episodes that are on both drives are listed.
### A film is in the list, but it's all right
Choose **Ignore**. It isn't counted any more.
### Missing episodes aren't found
Packrat finds gaps between the episodes you have. Whether a season goes on after your last one, only Jellyfin knows: switch on its missing episodes in the library's settings.
### Jellyfin can't search for subtitles
It needs a plugin for that, for example Open Subtitles, and an account at its site. **Find Subtitles…** says so and shows where to install one.
### Nothing can be converted
The server needs ffmpeg. Jellyfin brings its own, and Packrat uses that. If there is none, **Convert…** shows the command that installs it.
### Too many subtitles are missing
In **What to Check**, open **Subtitles** and tick only the languages you need. **Only Where the Sound Is in Another Language** leaves out the films you understand anyway.
### The buttons are grey
Point at one: it says why. Often the server is **Read Only** in its settings.

## Next Steps
- jellyfin-wont
- staging
- files
