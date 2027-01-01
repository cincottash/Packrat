title: From Download to Jellyfin Automatically
name: On the Way to Jellyfin
info: Four steps, manually or automatically
intro: A finished download gets its name, goes to the server and shows up in Jellyfin. You choose which steps go automatically.
minutes: 3
for: pc

## Before You Begin
- A target folder in the card **Folders**, on **Staging** or **Transfer**.
- For the last step, the sign-in on the **Jellyfin** page.

## Steps
### Open the second tab of Staging
**On the Way to Jellyfin** lists every new download and how far it is. Every step is set to **Manually** at first, so nothing happens yet.
open: staging
### Choose what goes automatically
Set a step to **Automatically**. Before the first time, Packrat says what it will then do without asking.
- **Downloaded** watches the staging folders. A file counts only when all of it is there.
- **Named** makes the Jellyfin names in the source folder, for sure matches only.
- **Sent** copies one file after another to the server, at any time or in the hours you choose.
- **Seen by Jellyfin** lets Jellyfin look for new files, then waits until the title is there.
### Look at what stopped
A file that needs you says why, and the others go on. Choose it, and the button at the bottom has what helps: **Choose Match…**, **Sign In…** or **Try Again**. When something can go to more than one target folder, **Choose Target Folder…** asks which one it is.
tip: Click **at any time** in the step **Sent** to choose the hours, such as 1 AM to 7 AM.

## What Never Happens
The downloads are never renamed, moved or deleted, so they go on seeding. On the server nothing is replaced or deleted: if another file of the same name is there, yours stops and says so.

## If It Doesn't Work
### My older files aren't on the list
What lay in the folder before the first time stays where it is. The line above the list says how many there are: **Show Them**, or **Put Them on Their Way…**.
### I don't want one of them in Jellyfin
Choose it and click **Leave Out**. Nothing is deleted, and it is remembered. **Show: Left Out** lists it again, with **Put Back**.
### Everything should stop
**Pause All** holds the whole way. **Resume** goes on where it was, also after a restart.

## Next Steps
- staging
- transfer
- jellyfin-wont
