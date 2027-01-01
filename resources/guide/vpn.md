title: Connect a VPN From Packrat
name: Connect a VPN
info: ExpressVPN, Windscribe, your own
intro: The VPN page turns ExpressVPN, the free Windscribe or a VPN of your own on and off.
minutes: 3
for: pc

## Before You Begin
- The VPN's own app on this computer: it does the connecting. If it's missing, the page has a button that leads to it.

## Steps
### Choose the VPN
Open **VPN** and pick one at the top: **ExpressVPN**, **Windscribe** or **Custom VPNs**.
open: vpn
### Sign in
Open **Account** at the page's left. ExpressVPN takes your activation code, or your email and password; Windscribe your user name and password. A free Windscribe account is made with **Create a Free Account**.
note: What you type goes to the VPN's own program. Packrat doesn't keep it.
### Connect
Click the big round button. It turns green once the connection stands. **Locations** lets you choose the country or city first.
note: One VPN at a time: if another one is on, Packrat asks before it switches.

## A VPN of Your Own
**Add a VPN** takes a WireGuard or OpenVPN file, as most VPN services and routers make them. It's then under **Custom VPNs**, together with the VPNs that are set up in Windows.
tip: An OpenVPN file may name others, such as ca.crt. Keep them in the same folder: Packrat hands them over together.

## If It Doesn't Work
### It says the app isn't running
ExpressVPN and Windscribe connect only while their app is open. Click **Start** under the round button: the app starts in the background, and Packrat's page is all you see of it. **About** has a button that opens its own window. For ExpressVPN, **Settings** has a card named **Without Its App** that lets it do without.
### Two VPNs are on
That often leaves a computer without internet. The top of the page names the second one, with a button that disconnects it.
### It says No Answer
The VPN's own app doesn't tell whether it's still connected. Look at its window, or start it again.
### No internet after the VPN dropped
**Network Lock** (Windscribe calls it **Firewall**) does that on purpose: nothing goes out without the VPN. Connect again, or switch it off.
### The server can't be reached while the VPN is on
Under **Protection**, turn on **Allow the Home Network**.

## Next Steps
- vpn-only
