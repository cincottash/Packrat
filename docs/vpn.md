# VPN

[← Guide](README.md)

![The VPN page with ExpressVPN: the round button says Protected, with the chosen location, the time protected this week and a map](../.github/readme/vpn.png)

The **VPN** page turns a VPN on this PC on and off, and shows whether you're protected. The drop-down at its top chooses
which one it is about:

| Choice | What it is |
|---|---|
| **ExpressVPN** | The page looks and works like ExpressVPN's own app, in the colors of your theme. A paid plan is needed. |
| **Windscribe** | The same page for a VPN with a free plan: ten countries and 10 GB each month (with a confirmed email address). |
| **Custom VPNs** | Your own: WireGuard files, OpenVPN files, and the VPNs that are set up in Windows or in Linux' network settings. |

Packrat doesn't replace the VPNs' programs, it controls them: ExpressVPN, Windscribe, WireGuard and OpenVPN have to be
installed. When one is missing, the page says so and leads to its download. When ExpressVPN or Windscribe isn't running,
**Start** starts it in the background: its own window stays away, and **Account ▸ About** has a button that opens it. (On
Linux, Windscribe's window opens as well.)

## ExpressVPN and Windscribe

| Part | What it does |
|---|---|
| **VPN** | The round button connects and disconnects. Beside it: the chosen location, the fastest one, the one before, the time protected this week (Windscribe: the data left this month), a map, your address and the protocol |
| **Locations** | Every location with its flag, with a search and a map; the ones you used last |
| **Speed Test** | ExpressVPN: measures your connection with and without the VPN, and keeps the results |
| **Protection** | ExpressVPN: Network Lock, your own network, blocking of ads, trackers and bad sites, and the programs that go around the VPN |
| **Account** | Signing in and out. What you type goes to the VPN's own program; Packrat doesn't keep it. |
| **Settings** | The protocol, and whether ExpressVPN may connect without its own app |

Each part is made of cards: drag them, size them, lock them, and choose with **Customize** which ones there are.

**Network Lock** (Windscribe: **Firewall**) cuts the internet when the VPN drops, so that nothing goes out without it.

The built-in torrent engine can be kept [on the VPN only](torrents.md#the-engine), whichever VPN it is.

## Your own VPNs

**Add a VPN…** takes a WireGuard (`.conf`) or OpenVPN (`.ovpn`) file. The file stays where it is; Packrat remembers its
place. An OpenVPN file that names others (`ca ca.crt`) needs them beside it. OpenVPN reads its files from a folder of its
own, so Packrat copies them there when you connect; a file that is there already is never changed.

A VPN that is set up in Windows is in the list automatically.

WireGuard asks for Windows' permission each time: it adds a network adapter, and that takes an administrator.
