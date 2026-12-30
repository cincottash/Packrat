# Staging and Transfer

[← Guide](README.md)

## Staging

![The Staging page: downloaded release files, the movie or episode each one was matched to, and the new Jellyfin name](../.github/readme/staging.png)

Staging reads the folder your torrents download into, recognizes movies and episodes from their release names (with
IMDb's own title list, kept on your PC), and makes Jellyfin-named copies in a Ready folder: `Movie (Year)` and
`Show S01E02`, with IMDb IDs. The copies are hard links on the same drive, so they take no extra space and the originals
keep seeding.

1. It starts from qBittorrent's download folder, or any folder you choose.
2. Each file gets a match and a new name; **Choose Match** fixes a wrong one. **Download IMDb Titles** fetches IMDb's
   free title list once, for IMDb IDs in the folder names.
3. **Add to Ready Folder** makes the named copies; **Undo Last Run** takes them back.

The original files are never renamed or moved.

## Transfer

![The Transfer page: five named files ready to send to the media server with rsync](../.github/readme/transfer.png)

Transfer sends the Ready folder to a [saved server](server.md) (rsync through WSL, or SFTP) or to a folder such as a
mounted share. **Preview** shows what would be sent.

**Folder on the Server** is the one that holds your `Movies` and `TV` folders. Left empty, it is the media folder from the
server's settings, or the folder above it when that is the `Movies` folder itself. The line under it says where films and
shows land.

What was sent is remembered: Transfer doesn't count it again, and Staging shows it as **Sent** when it has left the Ready
folder. **Send Again** in the right-click menu makes a file count as new.

**Take Sent Files Out of the Folder** removes a file from the folder here once it has arrived. The downloads themselves stay
(the Ready folder holds second names of them). To keep every file safe:

- **Send From** and **Send To** can't be the same folder, by whatever name, and **Send To** can't lie inside **Send From**.
- To a server, files are only taken out from a drive of this computer: a network drive can be the server's own folder.
- Folders of the Ready folder that are left with nothing in them go too, never the Ready folder itself.
- A file whose download is gone stays in the Ready folder, also with **Undo Last Run** and **Take Out of Ready Folder**: it is
  the only one left.
- The built-in copy checks the file on the server first. A file that was there already stays in the folder here.

Setting up [key sign-in](server.md#adding-a-server) also gives WSL a copy of the key, for rsync.
