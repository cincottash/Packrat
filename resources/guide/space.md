title: Find Out What Fills a Drive
intro: One scan adds up every folder of your server. You see the biggest ones, the file types, and a map of all files.
minutes: 3
for: pc

## Before You Begin
- [Your server](#server) opens in Packrat.

## Steps
### Choose what to scan
Open **Storage Analyzer** and choose the server. In the box beside it, take **Whole Server**, one of its drives, or **Choose Folder…** for a part of one.
open: space
### Scan
Click **Scan**. It only reads, and lets everything else on the server go first. A few thousand films take seconds; a drive with a million small files takes some minutes. You can go on with other pages meanwhile, and **Stop** ends it.
### Look at the map
Every block is a file, as large as the file is, in the color of its type. Blocks in one frame are in the same folder. Point at one to see its path and size; click it, and the list above shows where it is.

## Find the Big Ones
Double-click a folder in the map to fill the map with it. Backspace goes up again. In the list the biggest folder is always at the top, and **% of Parent** says how much of the folder around it that is.
Click a type under **File Types** to light up its files in the map. Click it again for all of them.
**File View** lists the 1,000 biggest files, wherever they are. Type a part of a name or folder to look for others, or choose one type beside **Only**.

## Make Room
Right-click a file or folder and choose **Move to Trash…**. Packrat first tells you what it is, how many files and how large, and asks. **Undo** puts it back.
The room is free once the Trash is emptied: the [Files](#files) page does that, and shows what is in it.

To let Packrat look for what can go, half downloads, samples and second copies, open the tab [Storage Cleanup](#storage-cleanup).

## The Last Scan Stays
Packrat keeps the last scan on this computer and shows it with its age the next time. A new one starts only when you click **Scan**.

## If It Doesn't Work
### Some folders couldn't be read
Your user may not look into them, so their files aren't counted. Click the line beside the scan's age to see which ones.
### Move to Trash stays grey
Its tip says why. What belongs to the server's system, such as `/etc`, `/usr` and `/var`, can't be moved from here, nor a whole drive, your home folder or a media folder itself. On a server that is set to **Read Only** nothing can.
### The sizes don't add up to what the drive says
**Size** is what the files hold, and **Allocated** what they take on the drive. A file with two names (a hard link, as Sonarr and Radarr make them) is counted once. Folders that couldn't be read are missing.

## Next Steps
- storage-cleanup
- files
- docker
