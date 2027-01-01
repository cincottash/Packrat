# Jobs and notifications

[← Guide](README.md)

![The list of jobs over the YouTube page: three running with their bars, two waiting, one that failed with Try Again, and those that finished today](../.github/readme/jobs.png)

Packrat does many things at once: a channel downloads, a season goes to the server, a sync starts at night. **Jobs**, at the
top of the window, has all of it in one list, whichever page it belongs to.

## The list

Click **Jobs**, or press **Ctrl+J** (View ▸ Jobs). The ring on the button shows how far everything is together.

| Part | What's in it |
|---|---|
| **Running** | What is at work, with its progress, speed and time left. The buttons pause or stop it. A paused job keeps its place |
| **Waiting** | What starts later, with its reason or its time. **Start Now** doesn't wait |
| **Failed** | What went wrong, and why. **Try Again** where that's possible. A failure stays until you've seen it, and for the rest of that day |
| **Finished Today** | The last jobs that worked. **Show All** has every one of today, **Clear** empties the list |

A click on a job opens its page. One that failed because something isn't set (a folder, an address, a password, a sign-in) has a
link behind what went wrong, such as **Add Media Folder…**: a click then opens exactly that setting, with the keyboard on it, and so does a click on its notification. A right-click has all of a job's commands, **Open Its Page** too. The pages show their work as before: the list only
reflects it, and its buttons do what the page's own buttons do.

**Pause All** pauses what can be paused, and says what goes on: transfers, copies on the server, scans and checks can only be
stopped. **Resume All** takes its place then.

| Key | What it does |
|---|---|
| Up, Down, Home, End | Go through the list |
| Enter | Opens the job's page |
| Space | Pauses it, lets it go on, starts it now or tries it again |
| Delete | Stops it, or takes an ended one out of the list |
| Escape | Closes the list |

## What counts as a job

| Page | Jobs |
|---|---|
| **YouTube** | Each download run, with its videos |
| **Torrents** | Downloads that move. Torrents that only share, are stopped or wait for their turn aren't listed |
| **Staging** | Copying into the Staging folder, adding to the Ready folder, the IMDb title list |
| **Transfer** | A transfer. **Sync Folders:** each run, and the next one that starts automatically |
| **Files** | Uploads, downloads, copies, moves to another drive, archives. A new name or the Trash takes a moment and isn't listed |
| **Docker** | Updating, downloading an image, cleaning up |
| **Media Inspection**, **Storage Analyzer** | A check, a scan |
| **Server Config Backup** | A backup, a restore. When they are told is set on that page |
| **Tools** | Downloads of yt-dlp, ffmpeg, Deno and the video player |

## Notifications

**Settings ▸ Notifications** says what is told beside the clock:

| Setting | At first |
|---|---|
| **Job Failed** | Always |
| **Job Finished** | Only after 5 minutes or more |
| **Files That Need a Look** (new files in the Staging folder without a match, a sync that waits for you) | Always |
| **Quiet Hours** | From 10 PM to 7 AM |

Nothing is told while the window is in front. Jobs that end at the same time are told in one notification. A click on it
opens the page, or the list if there were several. The same failure isn't told again every time a sync tries.

## Keep running beside the clock

With **Keep Running Beside the Clock** (off at first), closing the window leaves Packrat's icon beside the clock and
everything goes on. A click on the icon brings the window back; a right-click has **Open**, **Jobs…**, **Pause All**,
**Settings…** and **Quit**. The first time, a message says where it went. **File ▸ Quit** always quits.

With the box off, closing the window quits, and asks first when something isn't finished.

A second start of Packrat with the same app data folder brings the running window to the front instead.

Some Linux desktops have no place for such an icon. The box is grey there and says so.

## What is kept

The last 200 finished and failed jobs (their names, times, servers and folders) are in `jobs.json` in the
[app data folder](reference.md#the-app-data-folder). Nothing of it is sent anywhere. **Clear** removes the finished ones.
