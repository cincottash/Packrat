# Storage Analyzer

[← Guide](README.md)

![Storage Analyzer: the folders of a drive as a tree with their sizes, the file types beside it, and below them a map with a block for every file, colored by type](../.github/readme/space.png)

A drive fills up, and nobody knows with what. **Storage Analyzer** (under Tools, on the PC) adds up every folder of your
server in one go and shows it in three ways at once: as a tree with sizes, by file type, and as a map in which every file is
a block as large as the file is.

## Scanning

1. The server has to be in Packrat already: [Files and your server](server.md).
2. Choose the server, and beside it **Whole Server**, one of its drives, or **Choose Folder…**.
3. Press **Scan**. The files are counted while the scan runs, and **Stop** ends it.

A scan only reads: it's one `find` on the server, at the lowest priority, over the same SSH connection as everything else.
Nothing has to be installed. A film library takes seconds, a drive with a million small files some minutes.

A scan never starts automatically. The last one is kept in the [app data folder](reference.md#the-app-data-folder) and shown with
its age, also after a restart and while the server is off. If a scan is stopped or the connection breaks, the one before stays.

The drop-down beside the server lists the whole server, each drive and each [media folder](server.md#media-folders).
**Choose Folder…** scans any other folder.

## Tree View

| Part | What you can do |
|---|---|
| **Folders** | Every folder and file, the biggest first. **% of Parent** is its part of the folder around it; **Size** is what the files hold, **Allocated** what they take on the drive. Sort by any column, move and size the columns |
| **File Types** | What films, music, pictures and backups take up together. Click a type to light up its blocks in the map, and again for all of them |
| **Tree Map** | Point at a block for its path and size. A click chooses it in the list too, a double click (or Enter) goes into the folder, Backspace goes up, and the arrow keys go from block to block |

Drag the bars between the three to give one of them more room. Like all [cards](window.md) they can be moved, hidden and locked.

## File View

The 1,000 biggest files, wherever they are. **Filter by Name or Folder** and **Only** look through all files, not just these
1,000. Tick the ones you want to do something with.

## Storage Cleanup

The third tab looks for what can go without losing a film: half downloads, samples and second copies. Read more under
[Storage Cleanup](storage-cleanup.md).

## Making room

Right-click a file or a folder: **Show in Files** opens the file manager there, **Properties** says who may read and change it,
and **Move to Trash…** moves it to the Trash of its drive. Packrat asks first, with the names, the number of files and their
size, and **Undo** puts it back. The drive has the room once the Trash is emptied, on the [Files](server.md) page.

What belongs to the server's system (`/etc`, `/usr`, `/var` and the like) can't be moved from here, nor a whole drive, your
home folder or one of your media folders itself. On a server that's set to **Read Only** nothing can.

## Good to know

- **"3 folders couldn't be read"**: your user may not look into them. Click the line to see which ones. Their files aren't
  counted.
- **Hard links** (Sonarr and Radarr make them, so that a film can be seeded and in the library at once) take their space once.
  They're counted once, too; the other names say so.
- **Symbolic links** aren't followed, and other drives inside a folder aren't counted with it. **Whole Server** has them all.
- The scan needs GNU `find`, which every usual Linux has. On Alpine: `apk add findutils`.
