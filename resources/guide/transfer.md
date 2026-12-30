title: Send Files to Your Server
intro: Copy what's ready to your media server. What's already there is skipped.
minutes: 2
for: pc

## Before You Begin
- [Your server](#server) opens in Packrat.
- Something is in the Ready folder. [Staging](#staging) puts it there.

## Steps
### Choose what and where
Open **Transfer**. **Send From** is the Ready folder. Under **Send To**, choose your server and the folder on it, such as `/srv/media/Movies`.
open: transfer
### Look first
Click **Preview** to see what would go where. Nothing is sent yet.
### Send
Click **Start Transfer**. If the connection drops, start it again: it goes on where it stopped.
### Tell Jellyfin
On the [Jellyfin](#jellyfin) page, open **Libraries** and click **Scan All Libraries**. New films then appear.

## If It Doesn't Work
### rsync isn't there
rsync is the fastest way and runs through WSL, Windows' own Linux. Without it, choose **Built-In Copy (SFTP)** under **Method**.
### Start Transfer stays grey
The line beside it says why. **Send From** and **Send To** can't be the same folder, and with **Take Sent Files Out of the Folder** the files must be on a drive of this computer.
### Permission denied
Your user may not write to that folder. Choose another one, or give your user the right to it on the server.

## Next Steps
- jellyfin-wont
- files
