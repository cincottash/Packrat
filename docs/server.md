# Files and your server

[← Guide](README.md)

![The Files page: tabs and a row of commands at the top, places at the left, a folder of films shown with their posters, and the details of the chosen one at the right](../.github/readme/server.png)

The Files page works on the server itself: a film that is copied there doesn't go through your PC. Its side bar shows how
the server is: the free space of its drive, how long it has been running, and whether Jellyfin runs.

## Adding a server

**Add a Server…** asks for a name, the address and your user name. **Set Up Key Sign-In…** (there, or offered by
**Connect**) then asks for the password once, adds this PC's key to the server and from then on signs in without a
password; it also gives WSL a copy for rsync. A server that your PC's OpenSSH already trusts isn't asked about; a new one
shows its key to trust.

If the server shows another key than before, Packrat sends it nothing and shows both fingerprints. That is normal after the
server was set up anew: **Trust the New Key…** asks once more, and the new key takes the old one's place at that address as
soon as the sign-in with it has worked. **Don't Connect** changes nothing.

A server can have two addresses, at home and in Tailscale: [Network](network.md#away-from-home-tailscale).

All servers are listed in **Settings ▸ Servers**: **Add…**, **Edit…**, **Remove…**, and **Use This Server** for the one
Packrat's pages start with. The menu of the server's name on the Files page has the same for the server shown there.

## Media folders

A server has as many media folders as it needs: films on one drive, shows on two because the first one is full. In the
server's settings, **Media Folders** lists them with what each one holds (movies, TV shows, music or everything) and the free
space of its drive. **Add…** takes a path, or **Choose…** shows the server's folders; what it holds is guessed from the name
and can be changed.

**Found on This Server** suggests folders that aren't in the list yet: the ones Jellyfin's libraries use, if you are signed in
there as an administrator, and folders with names such as `Movies`, `TV Shows` or `Music`, up to three levels deep on each
drive. Packrat looks when it is connected to that server, or when you press **Look for Folders**, and only reads.

A folder inside another one of the list is refused, because everything in it would count twice.

What uses them: [Media Inspection](library-check.md) looks through all of them, the [Storage Analyzer](space.md) and the
Files page list each one, [Transfer](staging-and-transfer.md) sends to where `Movies` and `TV` are, and **Add to Phone…** takes
them along.

## Read Only

**Read Only** (in the server's settings, or in the menu of the server's name on the Files page) lets the app look at a
server and copy from it, but not change or delete anything on it. The switch works at once, on every page: files, transfers
to the server and Docker; what changes something is greyed out, and a padlock marks the server in every list. What you type into
the Console isn't covered (saved commands that ask first are), and neither are changes made in Jellyfin.

## Views

Hold **Ctrl and turn the mouse wheel**: the pictures grow or shrink, and past the smallest the view changes to tiles, a list and
details, as in Windows. The buttons at the top right do the same. Folders of films and shows show their posters, pictures
show themselves, and each folder keeps the view you gave it.

![The same folder in the quiet look: the folder's name large, the films as posters, and a bar at the bottom with what can be done with the two chosen ones](../.github/readme/files-quiet.png)

**View ▸ Tabs and Commands** switches between two looks: with tabs, a row of commands and the details of what's chosen,
or a quiet one with just your files. In the quiet one a bar comes up when something is chosen.

## What it can do

- **Getting around:** a clickable path (Ctrl+L to type one), **Back** and **Forward** (the mouse's side buttons,
  Alt+Left / Alt+Right), tabs (a middle click opens a folder in a new one; they're back at the next start), and
  at the left Home, the Trash, and folders pinned or opened lately.
- **Drives:** every drive of the server with its free space, at the left. A new one appears automatically.
- **Finding:** a filter as you type (Ctrl+F); Enter searches every folder below; Ctrl+H shows hidden files.
- **Changing:** cut, copy, paste and duplicate, drag and drop onto folders, places or the path, Delete to the **Trash**
  (with **Restore**), Shift+Delete for good, **Undo** (Ctrl+Z), new folders and text files, **Compress** and
  **Extract**. Copies, uploads and downloads run in the background, with a list of them.
- **A name that is there already:** Packrat asks. **Replace** and **Merge** move what they replace to the Trash, and
  Undo brings it back. On a drive without a Trash the question says that it would be gone for good.
- **What always stays:** your own home folder, the key in it and the folders of the system can't be deleted, moved or
  renamed here. A folder that you may only empty in part isn't touched at all.
- **Renaming** (F2): the new name is typed right in the list, without the ending chosen first. Enter keeps it, Tab keeps it
  and goes on to the next name (Shift+Tab to the one before), Esc leaves it as it was. A name that is taken is said right
  there, and nothing is ever written over. With several chosen, F2 opens a window that renames them all at once:
  either all of them get their new names, or none does.
- **What is inside a film:** see [below](#media-info).
- **Trash:** each drive has its own, as Linux desktops keep it (`.Trash-1000` at its top, `~/.local/share/Trash` for the
  home folder's drive), so deleting a season takes no time and no room elsewhere. Where the user may not make a folder at
  a drive's top there can't be one: then the app says how much would have to be copied to the system drive, and asks.
  An administrator can make it once: `sudo install -d -m 700 -o USER /DRIVE/.Trash-$(id -u USER)`.
  **Restore** never writes over what has the name now: **Keep Both** puts the item beside it, with “from the Trash” in its name.
- **With Windows:** drop files and folders from Explorer to upload them, drag items onto Explorer to download them.
- **Playing:** opening a film or a song plays it in Packrat, straight from the server. More: [Playing](jellyfin.md#playing).
- **Details** (Alt+P): a picture, the text of a file, what is inside a film, what's in a folder and how big it is.
- **Properties** (Alt+Enter): the size of a folder and how many files it holds, dates, free space, and the permissions and
  owner, which can be changed.

## Media Info

In a folder with films or music the list has three more columns: **Picture** (4K, HDR10), **Sound** (TrueHD 7.1) and **Plays
On**: how many of three kinds of devices (TV, phone, browser) play the file as it is. For the others Jellyfin converts it
while it plays, which is a lot of work for the server. The rules are the ones of [Media Inspection](library-check.md). A
right-click on the headings, or **Tools ▸ Files ▸ View ▸ Columns in the List**, turns columns off and on.

**Media Info…** (Ctrl+I) shows everything about one file: size, length, container, chapters, every sound track and all
subtitles with their languages, and what exactly each device can't play. **Copy as Text** copies it all, for a forum or a bug
report. **Convert…** makes a film play everywhere, as in [Media Inspection](library-check.md#converting-a-film).
[Staging and Transfer](staging-and-transfer.md) have the window for the files on this computer too.

On a server, `ffprobe` reads the files: the one inside Jellyfin's Docker container, the one of an installed Jellyfin, or
the one that came with ffmpeg. The app installs nothing there, and says so if there is none. Only the files in view are read, a
few at a time and at a low priority, and only their beginning; what was found is forgotten when you disconnect. Files on a Read Only
server can be read too. On this computer the ffmpeg that also downloads videos from YouTube is used; if it isn't there yet,
the window offers to download it.

## Console

**Console** opens terminal tabs on your servers. A session that has ended connects again with Enter.

### Saved Commands

![The Console with a session open, and beside it the saved commands in folders: a shield marks those that ask first, a clock those with a schedule](../.github/readme/commands.png)

The list beside the session keeps commands to run again, in folders. Some come with it; they can be changed, removed and
brought back (**Tools ▸ Console ▸ Bring Back Packrat's Commands**).

- **Running one:** a click on its arrow, a double-click or Enter runs it in the session shown, or opens one first.
- **Asks First:** a command with a shield changes something, so it is only typed into the session, and runs when you press
  Enter there. Packrat ticks this automatically for every line it doesn't know as one that only reads; the tick in **Edit…** is
  yours. A line break in a value or a pasted command never runs anything.
- **Values:** `{Container}`, `{Drive}`, `{Service}`, `{Folder}`, `{Lines}` or any other name in braces is asked for first,
  with the server's own containers, drives, services and folders to choose from. What you enter is quoted for the shell, and
  the exact line is shown before it runs.
- **Folders and order:** drag commands to sort them and into folders, and folders as a whole. The field at the top searches
  names and commands; Enter runs the one chosen.

### Commands on a schedule

**On a Schedule…** in a command's menu lets the server run it automatically, also while this PC is off: every hour, every day, on
week days, every month, or any time written as a cron line, which is explained in words. The times are the server's; when
its time zone isn't this PC's, the window says so.

- Your own crontab on the server holds them. Packrat adds two lines for each command, a comment with its name and the line
  itself, shows them before it writes, and never touches a line that isn't its own. When the table was changed in the
  meantime, nothing is written. The last five tables as they were before are in `~/.local/share/packrat/crontab-before`.
- The command runs with the same surroundings as when you sign in, and never twice at once. How the last ten runs ended and
  the end of what they said stay on the server: **Show Output…**. A run that failed is told while Packrat
  runs: on the Console itself, or in the [list of jobs](jobs.md) while another page is open.
- A line that somebody took out or changed on the server is shown as such, not put back.
- **Turn Schedule Off** takes the lines out and keeps the times here. **Remove…** takes out the lines with the command.
- A command with `sudo` that needs a password can't run on a schedule; the window says so. A server without `crontab` needs
  the package `cron` (on Fedora and Arch `cronie`); nothing is installed automatically.

## On your phone

**Add to Phone…** (a click on the server's name) shows a code that the [phone app](phone.md) scans to know the server.
