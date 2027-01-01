# Jellyfin

[← Guide](README.md)

![The Jellyfin page: what you were watching and the newest films, with Jellyfin's own menu at the left](../.github/readme/jellyfin.png)

The **Jellyfin** page is your Jellyfin server inside Packrat: your films and shows to look through and play, and for
administrators the whole admin panel.

## Signing in

Type the server's address (for example `http://media:8096`), your user name and your password. **Look on the Network** finds
Jellyfin servers at home automatically. **Use Quick Connect** signs you in without a password: you type the code it shows into
an app where you are signed in already.

The password goes only to your server. Packrat keeps the sign-in, not the password, in the system's own password store.

## Your media

| Part | What it does |
|---|---|
| **Home** | What you were watching, the next episodes, and what's new |
| **Libraries** | Every library with a filter, an order and a search |
| **A title** | Its picture, plot, cast, versions and episodes |
| **Favorites** | What you marked as one |

## Playing

**Play** plays the film on the page, with the sound and subtitles, the chapters and the next episodes in cards beside it.
Jellyfin learns how far you watched, so you can go on there on any device.

| To do this | Do that |
|---|---|
| Pause, or go on | Click the picture, or Space |
| 10 seconds back, 30 seconds on | Left, Right |
| Louder, quieter, no sound | Up, Down, M |
| Fill the screen, and leave it | Double-click or F; Esc |
| Keep watching beside other pages | Open one: the film goes on in the corner. Drag it anywhere; a click brings you back |

A film comes as it is on the server. When your line is too slow for that, choose a lower **Quality**: the server then converts
it while you watch.

The first film fetches the player, [mpv](https://mpv.io), once: 50 MB from this project's own releases, checked before it is
used. On Linux the system's `libmpv` is used.

The arrow beside **Play** opens a film once in VLC, in the browser, or on a device where Jellyfin is open. **Settings ▸
Playing** changes what **Play** always does. VLC gets the file as it is, so Jellyfin doesn't learn how far you watched.

The same player opens the films and songs in **Files**, straight from the server, and the downloads in **Staging** (right-click
one and choose **Play**).

## Pictures and Details

The page for a wrong poster or a wrong title. Right-click a title anywhere and choose **Pictures and Details…**, or open its page
and look under **More**. It is there for films, videos, shows, seasons, episodes, albums and collections, one at a time, and only
for administrators.

- **Pictures**: the poster, the backdrop and the logo that Jellyfin finds, by language and by size, with the one in use marked
  **Now**. **Own Picture…** takes a JPG, PNG or WebP of up to 20 MB from this computer, and so does dragging one file onto the
  pictures. A file of which only a part is there is refused. A new backdrop comes first, and those that were there stay behind it.
  A picture that is very small, or that has another shape than its place, says so under it.
- **Take This One Away**: right-click a picture that is in use (or press Delete on it). It goes when you save, one backdrop or
  several. Only pictures that Jellyfin has for this title can go. Jellyfin also deletes the picture's file when it lies beside the film
  (such as `poster.jpg`): the line at the bottom says so before you save. Undo brings the picture back, but Jellyfin then keeps it in
  its own folder, unless **Keep Pictures Beside the Media** is on for the library. If Jellyfin finds pictures for the title later, for example when it
  refreshes the library, it may put one there again.
- **Details**: the title, the original and the sorting title, the year, the overview and the tags. Seasons, episodes and albums
  have fewer of them.
- **Collections**: tick those it should be in. **New Collection…** makes one.

**Nothing is sent before you press Save** (`Ctrl+S`). A dot stands at everything you changed, and the line at the bottom says it in words.
Packrat then asks Jellyfin how the title is at that moment, puts in only what you changed, and sends everything else back
as it came. If somebody else changed the same title meanwhile, nothing is saved: you see both side by side and choose. If one part
can't be saved, the message says which, and what you chose for it stays on the page.

**Undo** brings back what was there before the last Save: the texts, the collections, and the old pictures themselves, which Packrat
keeps in memory until you quit. A picture that can't be fetched for that isn't replaced or taken away. What was changed again since
stays as it is now. A collection that you made stays in Jellyfin, empty, until you delete it.

**To delete a collection**, right-click it and choose **Delete Collection…**. Its films stay where they are, in Jellyfin and on the
disk. Right before that, Packrat asks Jellyfin what it is, and goes on only if it is a collection that was made in Jellyfin. A folder
of films whose name ends in `[boxset]` is a collection for Jellyfin too, but its films would be deleted with it: Packrat refuses that.
**Edit > Undo** makes the collection again, with the same films, its texts and its pictures. Packrat has no way to delete a film, a
show or a folder in Jellyfin.

**Keep This When Jellyfin Refreshes** locks what you changed, so that Jellyfin doesn't write over it when it looks for facts
again. It can lock the title, the overview and the tags one by one. For the original title, the sorting title and the year there is
no such lock: of a film or an episode, all facts are locked then, and the page says so. A show, a season, an album or a
collection isn't locked as a whole, because that would lock everything in it too.

**The film file is never touched.** But Jellyfin itself may write beside it: when **Keep Pictures Beside the Media** is
turned on for the library (under **Libraries**), or its **Nfo** saver in the browser, Jellyfin puts the pictures and an `.nfo` file
with the facts into the film's folder. The line at the bottom says so before you save.

Your Jellyfin server does the search for pictures, at the sources it knows (such as TMDb and OMDb), also at those that are turned off
for the library. It finds nothing for a title that isn't matched yet: **Fix Match…** comes first then. The small pictures to choose from
come straight from where it found them (such as `image.tmdb.org`), and only while the page is open. They are asked for without your
sign-in, but those sites see your address, as they do when you look at such a page in a browser. The one you choose is loaded by
your server.

## The admin panel

Dashboard, Watch Statistics, Users, Libraries, Playback, Devices, Activity, Tasks, Plugins, Network, API Keys, Backups, Logs and Settings: the
pages Jellyfin has in the browser, in the colors of your theme, and one it doesn't have. They are there when your user is an administrator.

What can't be taken back (removing a user, a library or a device, restoring a backup) asks first and says what goes. Removing
a library takes it out of Jellyfin only: its files stay where they are.

### Watch Statistics

Who watches now, the hours of each week, who watched what and how it ended, what is watched most, and the films nobody has ever
started, with how long they are there and how big they are. Packrat works it out from Jellyfin's own activity, which holds every
start and stop, and from what each user has watched. Nothing on the server changes, and nothing is kept on this PC.

- **How far back** depends on Jellyfin, which forgets its activity after 30 days unless you tell it otherwise. **Keep a Year…**
  shows what changes and asks before it does. It is the same setting as in **Settings** of the admin panel.
- **What is playing now** counts when it ends.
- **Finished** and **Left at 1:02:09** are there for the last time a user watched a film. Of the times before, Jellyfin keeps
  only when they began and ended.
- A film that was paused counts with its pause, but never for longer than the film and a quarter of an hour, or a quarter of its
  length if that is more.
- Music isn't counted.
- **Save as Table…** saves one of the four lists as a CSV file for a spreadsheet.

Every part is made of cards. Drag them, size them, lock them, and choose with **Customize** which ones there are.
