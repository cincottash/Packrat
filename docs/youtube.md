# YouTube

[← Guide](README.md)

![Two videos downloading at once: their progress in the list, the speed, the time left and the total in the Download Progress card](../.github/readme/download.png)

Several videos download at once, with the speed, the time left and retries.

## A channel, step by step

1. Paste a channel's link (`https://www.youtube.com/@name`, or any page of the channel) into **Add Channel** and
   press **Add**. Its videos, Shorts and live streams are listed.
2. In **Channel Settings**, choose where it goes (**Save To**, a folder on this PC), the **Quality**,
   **Format** (MKV or MP4), **Naming**, **Subtitles** and **Sponsor Segments** (kept, marked as chapters, or cut,
   from SponsorBlock).
3. Choose what the channel includes with **Include**, above its videos: Videos, Shorts, Live Streams, **Shorts
   Only** or **Everything**. Kinds left out are hidden and never downloaded (files already downloaded stay); the
   **Type** column shows each video's kind.
4. Tick the videos you want, or use **Uploaded** and the search box to narrow the list, then press **Start Download**.

**Keep Only the Newest** keeps a channel's newest videos only, as many as you say.

## A look at a video

Point at a video in the list to see its thumbnail, date and size, without opening YouTube.

![The pointer on a video in the list: its thumbnail, title, date, kind and size beside the list](../.github/readme/hover.png)

## Naming

Chosen for each channel:

| Naming | Where a video goes | Use with |
|---|---|---|
| **Video Title** (the default) | `Library\Channel\Video Title\Video Title.mkv`, its thumbnail as that folder's `poster.jpg` | a Jellyfin *Movies* or *Home Videos* library |
| **TV Episodes** | `Library\Channel\Season 2026\Channel - S2026E121401 - Video Title.mkv` (a season per year, episodes by upload date) | a Jellyfin *Shows* library |

When two videos of a channel share a title, the later one gets its upload date: `Livestream (2024-06-12)`.
Each video's `.nfo` file holds its title, description, date and YouTube ID, so Jellyfin shows them without
looking anything up, and the app recognizes videos that are already there.

New channels start with the folder and the naming set in **Settings ▸ YouTube ▸ Folder on This PC**. YouTube downloads go to
that folder on this PC; it isn't a folder on the server:

![The Settings window, YouTube, Folder on This PC: the folder, the naming for new channels with an example, and what to save for Jellyfin](../.github/readme/settings-library.png)

## Shorts

YouTube lists a channel's Shorts without their length or date, so the app looks them up one by one after the listing
(about a minute for 100 Shorts); the list fills in as they come.

## Deleted a video?

The app notices when a downloaded video's file is gone from the library folder (at the start, when you pick a channel,
when you come back to the window, or with **Refresh From Disk**): it's marked **Deleted** and unticked, so it isn't
downloaded again unless you tick it. A file put back is found again. **Clear Status** (a right-click on selected videos)
blanks a Failed, Unavailable or Deleted status.

## Keeping channels up to date

**Check for New Videos** finds new uploads; those of the kinds a channel includes are ticked automatically. The Settings
window can check every few hours while the app runs, and `Packrat --update-all` does a whole round without a window, for
Windows Task Scheduler ([command line](reference.md#command-line)). **Tools ▸ YouTube ▸ Automatic Checks of Channels…**
gives a channel [a time of its own](automatic-downloads.md#youtube-channels), and downloads its new videos if you like.

## Members-only or age-restricted videos

Choose a browser you're signed in to YouTube with in **Settings ▸ YouTube ▸ Sign-In**.
