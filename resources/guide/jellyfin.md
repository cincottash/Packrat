title: Use Jellyfin From Packrat
name: Use Jellyfin
info: Watching, users, libraries
intro: The Jellyfin page is your Jellyfin server inside Packrat, with its films and its admin panel.
minutes: 3
for: pc

## Before You Begin
- A Jellyfin server that runs, at home or [reached through Tailscale](#anywhere).

## Steps
### Find your server
Open **Jellyfin**. **Look on the Network** lists the servers at home. Or type the address yourself, such as `http://media:8096`.
open: jellyfin
### Sign in
Type your Jellyfin user name and password. **Use Quick Connect** does it without a password: type the code it shows into an app where you're signed in already.
note: The password goes only to your server. Packrat keeps the sign-in, not the password.
### Play something
Click a film, then **Play**. It plays right there, and goes on in a small player in the corner while you look at other pages. The first time, Packrat fetches its player: 50 MB, only once.
tip: Space pauses, the arrow keys go back and forward, and F fills the screen.
### Play it somewhere else
The arrow beside **Play** opens the film once in VLC, in the browser, or on a device where Jellyfin is open. **Settings**, **Playing** changes what **Play** does every time.
note: In VLC, Jellyfin doesn't learn how far you watched. Everywhere else it does.

## The Admin Panel
As an administrator you also have **Dashboard**, **Users**, **Libraries** and the other pages Jellyfin has in the browser. After sending new films, **Libraries** and **Scan All Libraries** makes them appear.

## If It Doesn't Work
### The server isn't found
It only finds servers on the same network. Type the address, with the port at its end: usually `:8096`.
### There is no admin panel
Your user isn't an administrator. Whoever set the server up can change that under **Users**.

## Next Steps
- jellyfin-wont
- transfer
