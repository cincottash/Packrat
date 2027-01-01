# Overview

[← Guide](README.md)

![The Overview page: drives, processor, memory, what is happening now, the network, the hardware and what the server is connected to](../.github/readme/overview.png)

How your server is doing, on one page: its drives, how busy it is, what is being copied, who is watching. The SSH connection
you already have is enough. Nothing is installed on the server, and the page only reads.

Its second tab, **[Health and Alerts](health.md)**, says what needs attention.

## Your own dashboard

- **Customize** opens a list of all cards. Tick the ones you want; some have parts of their own (single drives, the busiest
  programs, every sensor).
- **Drag** a card by its top, where the pointer turns into a hand. The others make room, and close the gap it leaves.
- **Size** it at its lower right corner, where a small mark shows while the pointer is on the card.
- A card that is sized or moved jumps to the edges and sizes of the cards near it, and a thin line shows what it lines up
  with. **Snap Cards to Each Other** (in the View menu, in a card's right-click menu and in Customize) turns that off;
  holding Alt while dragging does the opposite for that moment.
- **Lock** it with its padlock, or all of them with **Lock Cards** in the header.
- **Reset Layout** beside Lock Cards brings the first layout back.

## The cards

| Group | Cards |
|---|---|
| **Server** | Drives, Processor, Memory, Temperature, Network Speed, Coming In, Going Out, Hardware, Up For, Updates |
| **Activity** | Happening Now, Transfers, Torrents, Who Is Watching, Signed In |
| **Services** | Connections, Docker Containers, Jellyfin, Tailscale, VPN |

**Drives** finds every drive automatically, also one you add later. A bar turns yellow at 85 % full and red when almost
nothing is left.

**Updates** counts what is waiting, and how much of it is for security. **Update in the Console…** types the command for you;
it runs when you press Enter there.

Temperatures and the graphics card need a sensor or a driver on the server that tells them. Without one, the card says so.
