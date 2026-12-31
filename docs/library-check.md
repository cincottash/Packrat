# Library Check

[← Guide](README.md)

![The Library Check page: a card for each kind of finding, such as names Jellyfin can't match, missing episodes and left-over files, each with its number and its remedy](../.github/readme/library-check.png)

**Library Check** looks through your films and shows and lists what needs attention: names Jellyfin can't match, missing
posters and episodes, the same film twice, and what downloads left behind. Each kind has a card of its own, with the
remedy beside it.

A check only reads. It asks the server for one list of its files, over SSH, and Jellyfin for what it knows about them.
Nothing changes until you choose a remedy and have seen what it will do.

The cards can be dragged, sized, folded and locked, as on the other pages. A taller one names more of what it found.

## What it needs

| With this | It finds |
|---|---|
| **A server in Packrat** ([Files and your server](server.md)) | Names, left-over files, gaps in seasons, films that are there twice |
| **Jellyfin** ([signed in](jellyfin.md#signing-in)) | Missing posters and descriptions, subtitles, what has to be converted, gaps in seasons, films that are there twice |

It works with only one of them too. The cards then say **not checked** where the other one is needed.

## What it finds

| Card | What's in it | What you can do |
|---|---|---|
| **Names Jellyfin Can't Match** | Files whose name doesn't say which film or episode they are | **Rename…**, **Choose Match…** |
| **No Poster or Description** | Titles Jellyfin has no picture or no text for | **Look Up Again…** |
| **Missing Episodes** | Numbers left out in a season you have other episodes of | |
| **Same Film Twice** | Films with more than one file, a 4K one beside a smaller one too | **Compare…** |
| **Left-Over Files** | Half downloads, samples, empty folders, pictures and texts that belong to no film | **Move to Trash…** |
| **Missing Subtitles** | Films and episodes without subtitles in your languages | |
| **Has to Be Converted** | Files most devices can't play as they are, so the server has to convert them while you watch | |

Every list also has **Show in Files**, **Open in Jellyfin**, **Copy Path** and **Ignore**.

**What to Check** has the choices: one library or all of them, the languages, and when. **Every Day** and **Every Week**
check by themselves while Packrat is open.

## Before something changes

Every remedy shows the exact list first: each old name with its new one, each file that would go.

- **Nothing that goes to the Trash is ticked beforehand.** You tick it yourself.
- **Move to Trash…** moves files to the server's Trash, never further. **Undo** puts them back.
- Right before it moves something, Packrat looks once more whether it's still as the check found it. What changed meanwhile
  stays where it is, and you're told.
- A file that changed in the last few minutes can't be ticked: it may still be downloading.
- Keeping one file of two only works while the kept one is really there.
- **Rename…** takes subtitles and pictures along and never writes over a file. **Undo** gives the old names back.
- **Undo** is in the message at the bottom, and in **Tools > Library Check** (**Ctrl+Z**) until the next check. After that
  the Trash on the Files page still has what went there.
- **Stop** ends it after what is being done right now. What is done stays done, and Undo takes it back.
- On a server that is **Read Only** in its settings a check works, and every remedy is greyed out.

**Look Up Again…** changes only what Jellyfin knows, not your files. It needs an administrator of Jellyfin.

## What you ignore

**Ignore** takes something out of its list, and it isn't counted any more. The **Ignored** card has all of it, and **Stop
Ignoring** brings it back. What was found and what is ignored are kept in the app data folder.
