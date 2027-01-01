title: Download New Episodes Automatically
name: Automatic Downloads
info: Feeds, rules, limits
intro: Give Packrat a feed and a rule. It downloads what fits, once, and nothing before you turn the rule on.
minutes: 4
for: pc

## Before You Begin
- An engine is on: [qBittorrent](#qbittorrent), or Packrat's own with **Start Engine**.
- The address of an RSS or Atom feed with torrents: a site's own, or one from Jackett or Prowlarr.

## Steps
### Add a feed
Open **Torrents**, choose the tab **Automatic Downloads** and click **Add Feed…**. Paste the address and click **Look at Feed**. What is in it is shown before you add it.
open: torrents
### Make a rule
Click **New Rule…** and type the name of a show or a film. The rule is off: nothing is downloaded yet.
### Try it
**Tried on the Feeds** shows what would be downloaded while you type, and why the others don't fit. Set **Quality**, **Episodes**, **Size** and **Not With** until it's right.
### Turn it on
Click **Turn On Rule…**. It lists what is there now. **Only What Comes From Now On** leaves all of that alone.
tip: Right-click an entry and choose **Make a Rule Like This…** to begin with its name, quality and next episode.

## What Keeps It Safe
### The same thing never comes twice
Packrat remembers what came, also after you removed it. With Jellyfin signed in, it leaves out what is in the library already.
### There is a limit
At most 10 downloads a day, unless you choose another number under **Rules**. When a drive is nearly full, everything waits.
### Only through the VPN
With **Connection** set to **Only Through the VPN**, the feeds are read through it too, or not at all. See [Torrents Only Through the VPN](#vpn-only).

## If It Doesn't Work
### An entry fits, but doesn't come
**Jobs**, at the top of the window, says what it waits for: the engine, the VPN, the drive or the next day.
### A rule turned itself off
A rule that was changed is off again, so nothing comes that you haven't seen. Click **Turn On Rule…**.
### A feed says No answer
Packrat tries again automatically, less and less often. The three dots beside the feed have **Look Now** and **Edit Address…**.

## Next Steps
- staging
- vpn-only
