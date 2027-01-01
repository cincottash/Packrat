title: The Phone App Doesn't Connect
intro: Six things that get in the way, and how to get past them.
minutes: 2
for: pc, phone

## Away from Home Only
Turn on Tailscale on the phone. The Tailscale screen of the app says at the top whether it's on, and which other VPN is in its way. Android runs one at a time.
phone: open: tailscale
## The Code Can't Be Scanned
Make the window with the code bigger, or type the server in manually: its address and your user name are all it needs.
phone: open: add-server
## The Password Is Refused
It's the password of your user on the server, not Jellyfin's and not the phone's.
## Fingerprint Doesn't Work
The phone needs a screen lock first: Android's **Settings**, **Security**. Then turn on **Unlock With Fingerprint or PIN** in the app's settings.
## Everything That Changes Something Is Grey
**Read Only** is on for this server. Tap the padlock at the top and turn it off. An upload that waited goes on then.
phone: open: servers
## It Disconnects When I Leave the App
Android does that to save battery. Turn on **Stay Connected in the Background** in the app's settings.
phone: open: settings

## Next Steps
- server-wont
- anywhere
