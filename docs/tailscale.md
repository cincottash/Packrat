# Tailscale

[← Guide](README.md)

[Tailscale](https://tailscale.com) connects your devices privately, wherever they are, so your server needs no port open
to the internet. Packrat shows that network and changes it: what Tailscale's website can do for your machines, users,
names and rules, the **Tailscale** page can do too, on the PC and on the phone.

![The Tailscale page: five machines with their address, version and state, and the chosen one's details with Open in Console, Test the Connection, Rename and Remove](../.github/readme/tailscale.png)

## Setting it up, once

1. **On the server**, in a terminal:

   ```sh
   curl -fsSL https://tailscale.com/install.sh | sh
   sudo tailscale up
   ```

   It prints a link. Open it in any browser and sign in: the server then belongs to your network.
2. **On the PC and the phone**, install Tailscale from [tailscale.com/download](https://tailscale.com/download) or the
   phone's store, and sign in to the **same account**.
3. **In Packrat**, give the server its Tailscale address: on the PC, right-click the machine on the Tailscale page and
   choose **Use for Server**. The phone app finds it automatically once it has reached the server at home.
4. **Keep the server signed in.** A sign-in ends after 180 days, and the server is then out of reach until somebody signs
   in on it again. **Sign-In Never Ends** in the server's menu (on the phone: a switch) prevents that.

To see that it works, turn Wi-Fi off on the phone and open the server's files.

A server has two addresses from then on. Packrat tries the home address first; when it doesn't answer, or another machine
answers there, it takes the Tailscale address.

## Without a key, and with one

Without a key the page shows your machines, their addresses and who is connected. For everything else Packrat needs a key
from Tailscale's website. **Connect With a Key…** leads there and says what to choose:

| Key | What it's for |
|---|---|
| **Look and Change** (an access token) | Everything on this page. The token runs out after 90 days at most; Packrat says so in time. |
| **Look Only** (a trust credential) | Shows everything, changes nothing, never runs out |

The PC keeps the key in Windows Credential Manager, the phone encrypts it with a key that Android's Keystore holds. It is
sent only to Tailscale (api.tailscale.com). **Forget the Key** takes it out of Packrat; on the website it can be taken back
at any time.

## What's on the page

| Part | What you can do |
|---|---|
| **Machines** | Rename, tag, share or remove one; approve it; its routes and exit node; its address; end its sign-in, or keep it from ending; test the connection |
| **Services** | Give a program on your machines a name and an address of its own |
| **DNS** | Names instead of addresses (MagicDNS), certificates, nameservers, search domains |
| **Users** | Invite somebody, change a role, approve, suspend or remove |
| **Access Rules** | Edit who may reach what, checked by Tailscale before it is saved |
| **Change Log** | Who changed what, and when |
| **Settings** | Approval, updates, how long a sign-in lasts, keys and webhooks |

Whatever takes something away asks first and says what it will do. If the rules were changed somewhere else while you were
editing, Packrat doesn't write over them.

## When something doesn't work

| What you see | What helps |
|---|---|
| The phone can't reach the server away from home | Tailscale may be off on the phone: the Tailscale screen says so at the top and turns it on. Android runs one VPN at a time, so another VPN app switches Tailscale off. |
| **Not Started** at the top of the page | Tailscale isn't running on this PC. **Start Tailscale** starts it in the background (only its icon beside the clock shows it) and connects. The same button is on the [Network](network.md) page, and where a server couldn't be reached because of it. Windows asks for permission only if Tailscale's service was stopped too. On Linux: `sudo systemctl start tailscaled`. |
| The server is grey on the page | Its sign-in ended, or it is off. On the server: `sudo tailscale up`, and open the link. |
| `tailscale up` asks to mention all non-default flags | The list holds the options the server already has. Run the suggested command, with all of them. |
| "Tailscale doesn't take the key" | The key ran out or was taken back. Make a new one and enter it with **Use Another Key…** in the key's menu. |
| A change is greyed out | The key may only look, or your Tailscale plan doesn't have it; the reason is beside it. |
