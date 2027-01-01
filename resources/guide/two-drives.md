title: Movies and TV on Different Drives
name: Movies and TV on Different Drives
info: Several folders, linked to each other
intro: Your films lie on one drive of the server and your shows on another, or on two because the first one is full. Link the folders once, and everything goes to the right place.
minutes: 4
for: pc

## Before You Begin
- [Your server](#server) opens in Packrat.
- On it, a folder for each kind and drive, such as `/drive1/Movies`, `/drive2/TV` and `/drive1/TV`.

## Steps
### Open the card Folders
It is at the top of **Staging** and of **Transfer**, and both show the same: downloads on the left, source folders on this computer in the middle, target folders on the server on the right.
open: staging
### Add a source folder for each kind
Click **Add Source Folder…** and choose your folder for films. Right-click it, and under **Takes** choose **Movies**. Do the same for your shows with **TV Shows**. New names then go to the right one of the two.
### Add the target folders
Click **Add Target Folder…**, then choose the server and one of its folders. Do it for all three.
### Link them
Draw a line from the dot of a source folder to its target folder: films to `/drive1/Movies`, shows to `/drive2/TV` and to `/drive1/TV`. **Link To** in the right-click menu does the same. To remove a line, click it and press **Del**.
tip: A target folder shows the free space of its drive once you have connected to the server.
### Send
Click **Start Transfer** on the Transfer page. Films have only one way to go. For each show Packrat asks **Where Should These Go?** and lists its target folders with their free space and the seasons that are there already. A folder without enough room can't be chosen.
open: transfer

## In Jellyfin
Both TV folders belong to one library there. On the [Jellyfin](#jellyfin) page, open **Libraries**, choose your library for shows and click **Add Folder…** for the second one. Jellyfin then shows them as one, whichever drive a season is on.

## If It Doesn't Work
### It asks about a show I have sent before
It asks for everything new, because the drive may be full by now. The list says where the other seasons are.
### I chose the wrong folder
Before it is sent, right-click the show in the list on the Transfer page and choose another **Target Folder**.
### A folder is red
It isn't there, or its drive isn't connected. Click it to choose another one.

## Next Steps
- transfer
- way
- jellyfin
