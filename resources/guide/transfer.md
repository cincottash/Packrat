title: Send Files to Your Server
intro: Copy what's ready to your media server. What's already there is skipped.
minutes: 2
for: pc

## Before You Begin
- [Your server](#server) opens in Packrat.
- Something is in a source folder. [Staging](#staging) puts it there.

## Steps
### Choose what and where
Open **Transfer** on its tab **Send Files**. The card **Folders** links the source folders on this computer to the target folders on your server. With nothing chosen, the media folders from the server's settings are used. **Add Target Folder…** adds another one, and the list says for every file where it goes.
tip: Films and shows on different drives? [That takes four steps](#two-drives).
open: transfer
### Look first
Click **Preview** to see what would go where. Nothing is sent yet.
### Send
Click **Start Transfer**. Can a show go to more than one folder? Then you are asked which one it is. If the connection drops, start it again: it goes on where it stopped.
### Tell Jellyfin
On the [Jellyfin](#jellyfin) page, open **Libraries** and click **Scan All Libraries**. New films then appear.

## If It Doesn't Work
### rsync isn't there
rsync is the fastest way and runs through WSL, Windows' own Linux. Without it, choose **Built-In Copy (SFTP)** under **Method**.
### Start Transfer stays grey
The line beside it says why. A source folder and its target can't be the same folder, and with **Take Sent Files Out of the Source Folder** the files must be on a drive of this computer.
### Name Is Taken
Another file on the server has this name, with another size. It stays as it is, and yours isn't sent. To replace it, right-click yours and choose **Send Again**: the one there then goes to the server's Trash.
### Everything has been sent
Packrat remembers what it sent. To send a file once more, right-click it and choose **Send Again**.
### The server's drive is full
Packrat looks for room before it sends, and says how much is needed. Free some on the [Files](#files) page, or link a folder on another drive.
### Permission denied
Your user may not write to that folder. Choose another one, or give your user the right to it on the server.

## Next Steps
- sync
- jellyfin-wont
- files
