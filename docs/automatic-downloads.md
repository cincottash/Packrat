# Automatic Downloads

[← Guide](README.md)

![Automatic Downloads: the feeds and the rules at the left, a rule with its fields, and below it every entry of the feeds with whether it would be downloaded, and why not](../.github/readme/automatic.png)

New episodes and films from torrent feeds, picked by your rules, and the times at which YouTube channels are checked.
**Nothing is downloaded before you turn a rule on**, and turning one on says first exactly what would come.

[Feeds](#feeds) · [Rules](#rules) · [Turning a rule on](#turning-a-rule-on) · [What waits, and why](#what-waits-and-why) ·
[Never twice](#never-twice) · [YouTube channels](#youtube-channels)

## Feeds

On the **Torrents** page, the tab **Automatic Downloads** has the card **Feeds**. **Add Feed…** takes the address of an RSS
or Atom feed: a site's own, or one of [Jackett](https://github.com/Jackett/Jackett) or
[Prowlarr](https://prowlarr.com). Packrat looks at the address and shows what is in it before the feed is added.

- Feeds are read every 30 minutes while Packrat runs, or as often as you choose (15 minutes to once a day, or
  **Manually**). A server that says nothing has changed sends nothing.
- One that doesn't answer is shown in yellow with the time since when, and is asked less and less often.
- An address often holds your own key. Packrat shows it shortened, keeps it with the passwords instead of in a file, and
  leaves it out of the Activity log and of notifications. **Copy Address** in the feed's menu copies the whole of it.

## Rules

| Field | What it does |
|---|---|
| **Look For** | Words that are all in the entry's name, in any order. Capitals, dots and accents don't matter. A comma means "or": `keaton, chaplin`. |
| **Not With** | An entry with one of these words isn't taken: `dubbed, cam, sample`. |
| **Quality** | The first one that comes, best first: *1080p or 720p*. **Repacks First** prefers a mended release (REPACK, PROPER). |
| **Episodes** | All, only new ones from an episode on, or only those missing in your library. |
| **Size** | What is larger isn't taken. The size in the `.torrent` file counts, not only what the feed says. |
| **Feeds** | All of them, one, or several. |
| **Save To** | The folder chosen under **Add Torrent**, or one for this rule. |

**Tried on the Feeds** shows every entry with its result while you type: *Would be downloaded*, *Over 3 GB*,
*Quality is 480p*, *In the library already*. A right-click downloads one manually, leaves one out for good, or makes a rule
like it.

What the library has comes from Jellyfin when you are signed in on the Jellyfin page. Otherwise the last
[Media Inspection](library-check.md) says which episodes are missing; the line under the rule tells which of the two it is.

## Turning a rule on

A new rule is off. **Turn On Rule…** lists what fits now, with its size, and asks:

- **Only What Comes From Now On** (chosen at first): nothing that is in the feeds now is downloaded, in no version.
- **These Now, and What Comes:** the listed ones, too.

A rule that is changed so that it finds something else turns itself off, with **Undo** beside the message. A feed you add
later brings nothing old either.

## What waits, and why

What fits goes to the engine chosen on the Torrents page, one after the other. It waits, and [Jobs](jobs.md) says for what,

- while the engine isn't running or connected,
- while **Only Through the VPN** is chosen and the VPN is off (the feeds aren't read then either),
- when the day's limit is reached (10 downloads for all rules together; another number, or gigabytes, under **Rules**),
- when the drive is nearly full: a twentieth of it stays free, at least 10 GB and at most 50 GB.

A magnet link doesn't say how large it is. When it turns out larger than the rule allows, Packrat pauses it and tells you.

## Never twice

Packrat writes down what it hands to the engine before it does so. The same episode or film doesn't come again: not from
another feed, not in another version, not by another rule, and not after you removed it. Manually you can still download
anything again.

## YouTube channels

**Tools ▸ YouTube ▸ Automatic Checks of Channels…** gives each channel a time of its own:

- **Check:** as in Settings, manually, every few hours, every day, every Sunday, or on a
  [custom schedule](library-check.md#a-custom-schedule) with days from a calendar.
- **New Videos:** **Only Tick** leaves them for **Start Download**. **Download** brings the new videos a check finds; an old
  video that is listed for the first time is only ticked.

Checks run while Packrat runs. One that was missed is made up for at the next start.
