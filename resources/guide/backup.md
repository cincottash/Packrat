title: Back Up Your Server's Set-Up
name: Server Config Backup
info: The files that make your server what it is
intro: Compose files, proxy hosts and settings are small, and weeks of work. Packrat copies them to this PC and shows what changed since.
minutes: 4
for: pc

## Before You Begin
- [Your server](#server) opens in Packrat.
- A folder on this PC, best on another drive than Windows is on.

## Steps
### Choose what goes in
Open **Server Config Backup**. **What Goes In** has everything Packrat finds on the server, each with a tick. **Add Files…** takes others, such as your own scripts.
open: backup
### Choose the folder
Under **Where and When**, click **Choose…** beside **Folder**.
### Make the first one
Click **Back Up Now**. It takes a few seconds, and only reads from the server.
### Let it happen automatically
Choose a time beside **When**, such as **Every Sunday at 4:00 AM**, or **Custom Schedule…** for days from a calendar. Packrat has to run for that, also [beside the clock](#jobs). A backup that was missed is made at the next start.

## What Changed Since
Choose a backup in the list. The card under it compares it with the server as it is now: files that changed, are new or are gone. Click one to see its lines, red as they are in the backup, green as they are on the server.

## Passwords
A backup leaves them out: in the place of each one stands `PACKRAT_LEFT_OUT`, and its name stays. So the files can be looked at, and don't give anything away.
To have them too, click **Set Backup Password…** and tick **Passwords and Keys**. They go into a part of their own that is locked with this password.
note: Nobody can open that part without the backup password, and Packrat can't bring it back. Write it down in a place that isn't this PC or the server.

## Put Files Back
Choose a backup, then **Restore…**. The window lists every file that would change. Only what you tick is written.
- Before anything is written, Packrat makes a backup of how it is now. If that fails, nothing changes.
- Passwords come from the file on the server, from the locked part, or you type them.
- Nothing on the server is deleted. Files that are new since the backup stay.
- Containers run on as they are, unless you choose **Start Them Again Afterwards**.

## If It Doesn't Work
### Some files can't be read
Only root may read them. Packrat reads them too if your user may use `sudo` without a password. The rest of the backup is made all the same.
### Jellyfin is grey
Sign in on the [Jellyfin](#jellyfin) page as an administrator. Jellyfin 10.11 or newer makes the backup itself, on the server, so it can't be had while the server is set to **Read Only**.
### Older backups don't go away
Only those that were made automatically do, and only into the Recycle Bin. A USB drive or a network folder often has none: they stay there then, and the card says so.

## Next Steps
- docker
- jobs
