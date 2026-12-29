title: The Phone App Doesn't Connect
intro: Four things that get in the way, and how to get past them.
minutes: 2
for: pc, phone

## Away from home only
Turn on Tailscale on the phone. The Tailscale screen of the app says at the top whether it's on, and which other VPN is in its way. Android runs one at a time.
phone: open: tailscale
## The code can't be scanned
Make the window with the code bigger, or type the server in by hand: its address and your user name are all it needs.
phone: open: add-server
## The password is refused
It's the password of your user on the server, not Jellyfin's and not the phone's.
## Fingerprint doesn't work
The phone needs a screen lock first: Android's **Settings**, **Security**. Then turn on **Unlock With Fingerprint or PIN** in the app's settings.
## It disconnects when I leave the app
Android does that to save battery. Turn on **Stay Connected in the Background** in the app's settings.
phone: open: settings

## Next Steps
- server-wont
- anywhere
