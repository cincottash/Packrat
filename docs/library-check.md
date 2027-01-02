# Media Inspection

[← Guide](README.md)

![The Media Inspection page: a card for each kind of finding, such as names Jellyfin can't match, missing episodes and left-over files, each with its number and its remedy](../.github/readme/library-check.png)

**Media Inspection** looks through your films and shows and lists what needs attention: names Jellyfin can't match, missing
posters and episodes, films and shows that are there twice, and what downloads left behind. Each kind has a card of its own, with the
remedy beside it.

A check only reads: one list of the files from the server, over SSH, and what Jellyfin knows about them.
Nothing changes until you choose a remedy and have seen what it will do.

The cards can be dragged, sized, folded and locked, as on the other pages. A taller one names more of what it found.

## Films and shows on several drives

Without Jellyfin, a check looks through all [media folders](server.md#media-folders) of the server, for films in those that hold
movies and for episodes in those that hold TV shows. With Jellyfin, it looks through the folders of its libraries.

A show with seasons in two of the folders is one show: nothing counts as missing that is on the other drive. An episode that is
in both folders is listed under [**Duplicates**](#duplicates). Giving files a better name leaves them on their drive.

## What it needs

| With this | What is found |
|---|---|
| **A server in Packrat** ([Files and your server](server.md)) | Names, left-over files, gaps in seasons, duplicates |
| **Jellyfin** ([signed in](jellyfin.md#signing-in)) | Missing posters and descriptions, subtitles, what has to be converted, gaps in seasons, duplicates |

One of them is enough to begin with. The cards then say **not checked** where the other one is needed.

## What it finds

| Card | What's in it | What you can do |
|---|---|---|
| **Names Jellyfin Can't Match** | Files whose name doesn't say which film or episode they are | **Rename…**, **Choose Match…** |
| **No Poster or Description** | Titles Jellyfin has no picture or no text for | **Look Up Again…** |
| **Missing Episodes** | Numbers left out in a season you have other episodes of | **Search Torrents…** |
| **Duplicates** | Films and shows that are there twice, a 4K film beside a smaller one too. Every copy has a line of its own | **Compare…**, **Move to Trash…** |
| **Left-Over Files** | Half downloads, samples, empty folders, pictures and texts that belong to no film | **Move to Trash…** |
| **Missing Subtitles** | Films and episodes without subtitles in your languages | **Find Subtitles…** |
| **Has to Be Converted** | Files most devices can't play as they are, so the server has to convert them while you watch | **Convert…** |

Every list also has **Show in Files**, **Open in Jellyfin**, **Copy Path** and **Ignore**.

**What to Check** has the choices: one library or all of them, the languages, and when: **Manually**, **Every Day**,
**Every Week** or a custom schedule. Automatically, it checks only while Packrat is open, and waits while files are sent to
the server.

### A custom schedule

**Custom Schedule…** under **When** opens a window with a calendar:

- **Repeat** goes from every day to every 4 weeks on chosen days of the week, or every month: on a day, or on one like the
  first Monday. The entries for a month follow the first day, and the 31st is the last day of a shorter month.
- **Time**, **Starting** and **Ending**. A click on a day in the calendar sets the first day, and **Choose in the Calendar…**
  under **Ending** takes the next click as the last one.
- The calendar marks the days it lands on, and a sentence says when the next one is.

A time that was missed because Packrat was closed is made up for at the next start, once. The schedule then stands in the
list in words, such as **Every 2 Weeks on Mon and Thu, 3:00 AM**, with **Change Custom Schedule…** under it.

## Before something changes

Every remedy shows the exact list first: each old name with its new one, each file that would go.

- **Nothing that goes to the Trash is ticked beforehand.** You tick it yourself.
- **Move to Trash…** moves files to the server's Trash, never further. **Undo** puts them back.
- Right before it moves something, Packrat looks once more whether it's still as the check found it. What changed meanwhile
  stays where it is, and you're told.
- A file that changed in the last few minutes can't be ticked: it may still be downloading.
- A copy only goes while the one that stays is really there.
- **Rename…** takes subtitles and pictures along and never writes over a file. **Undo** gives the old names back.
- **Undo** is in the message at the bottom, and in **Tools > Media Inspection** (**Ctrl+Z**) until the next check. After that
  the Trash on the Files page still has what went there.
- **Stop** ends it after what is being done right now. What is done stays done, and Undo takes it back.
- On a server that is **Read Only** in its settings a check works, and every remedy is greyed out.

**Look Up Again…** changes only what Jellyfin knows, not your files. Only an administrator of Jellyfin can do that.

## Duplicates

![The list of duplicates: every copy of a film or show on a line of its own, a bracket around the copies of one title, and what is only in one of them in yellow](../.github/readme/duplicates.png)

Each copy of a film or show has a line of its own, and a bracket holds the copies of one title together. The list says what
is in each copy, and what is **Only in This One**. Tick the copy you don't want and choose **Move to Trash…**.

- **Two folders are one title** when the name and the year are the same, also when one of them has an ID in its name, such as
  `[imdbid-tt0052451]`. Two different IDs are two titles.
- **A show on two drives is no duplicate.** Season 1 on one drive and Season 2 on the other aren't listed. Episodes that are
  on both are. Two folders for one show beside each other are listed too, whatever is in them.
- **One copy always stays.** The last one can't be ticked.
- **Nothing that is there only once gets lost.** An episode that is only in the copy you remove stays where it is. To move it
  too, tick **Also Move What Is Only in This Copy** in the window that shows every file.
- Subtitles, texts and pictures go along with their episode. When the copy that stays has no subtitles of its own, the list and
  the question say so first. A folder goes as a whole only when nothing else is in it.
- A file that changed in the last 10 minutes waits: something may still be writing it.
- A file that is the same one under a second name stays: removing it would free nothing.

**Compare…** shows the copies beside each other: folder, size, picture, sound and subtitles, and for a show every season. Blue
seasons are in another copy too, yellow ones are only in this copy. **Keep Both** takes the title off the list.

**Transfer** never puts two folders together. A show that arrives under another spelling stays a show of its own, and appears
here after the next check.

## Converting a film

**Convert…** makes a file that plays on most devices, once, so the server doesn't have to do it each time somebody watches.
The window shows the file now and after, how long it will take and how much room there is.

- **It runs on the server**, with Jellyfin's own ffmpeg, or with the server's if that one isn't there. Packrat installs
  nothing: where there is no ffmpeg, the window shows the command for it.
- **Only what doesn't play is made anew.** A film whose sound is the trouble keeps its picture as it is. Video becomes H.264,
  sound becomes AAC, and HDR becomes normal colors. An MKV stays an MKV, other files become MP4 where that can hold
  everything. Subtitles that are pictures stay pictures: **Find Subtitles…** gets them as text.
- **Server Load** says how much of the processor it may use. One film is converted at a time, the others wait.
- **It keeps running** when Packrat is closed or the connection breaks. The line at the top of the page shows how far it is,
  and is there again the next time Packrat connects. **Pause**, **Resume** and **Stop…** are beside it.
- **The old file stays until the new one was checked**: its length, its tracks, and whether it can be read to its end. Then
  the old one goes to the server's Trash. While somebody is watching the film, that waits.
- **Stop…**, a full drive or an error take away only the half new file. The film stays as it was.
- **Undo** brings the old file back and puts the new one into the Trash.

While it works, the new file is hidden beside the film, with a name that ends in `.packrat-convert`. Jellyfin doesn't pick
it up. What Packrat writes down about it is in `~/.cache/packrat/convert` on the server.

## Finding subtitles

**Find Subtitles…** uses Jellyfin's own search. Jellyfin needs a plugin for that, such as Open Subtitles, with an account
at its site. Without one the window says so and **Show Plugins** opens the right place.

| Match | What it means |
|---|---|
| ●●●●● Same File | Made for exactly this file |
| ●●●● Same Version | From the same release, or the same kind of source and as many pictures a second |
| ●●● Same Length | As many pictures a second, so they should run alongside |
| ●● Not Known | Nothing says whether they fit |
| ● Other Length, Other Version, Other Episode, Other Film | They most likely don't fit |

Only the first two are chosen for you. Where nothing fits for sure, nothing is chosen, and neither are ones that a machine
translated. **Play With These** shows the film with them, from a moment where somebody speaks.

The download is saved beside the film under its name, `Detour (1945).en.srt`, and never over a file that is there. **Undo**
moves it to the Trash. With several films chosen, one window has them all.

## Searching for missing episodes

**Search Torrents…** opens the [Torrents](torrents.md) page with the episode filled in, such as `dragnet s03e02`. Where more
than one is missing it asks which, or takes the whole season. The search starts when you press Enter there.

## What you ignore

**Ignore** takes something out of its list, and it isn't counted any more. The **Ignored** card has all of it, and **Stop
Ignoring** brings it back. What was found and what is ignored are kept in the app data folder.
