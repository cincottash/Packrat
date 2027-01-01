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
The arrow beside **Play** opens the film once in VLC, in the browser, or on a device where Jellyfin is open. **Settings**, **Playback** changes what **Play** does every time.
note: In VLC, Jellyfin doesn't learn how far you watched. Everywhere else it does.

## Pictures and Details
Right-click a film, show, season, episode or album and choose **Pictures and Details…**. There you choose another poster, backdrop or logo, change its title, year, overview and tags, and tick the collections it is in. **Own Picture…** takes a picture from this computer; dragging the file onto the pictures does the same. To remove a picture that is in use, right-click it and choose **Take This One Away**.

Nothing is sent before you press **Save** (`Ctrl+S`). A dot marks what you changed, and **Undo** brings back what was there before, the old pictures too. The film file itself is never touched. Only administrators can do this.

To delete a collection, right-click it and choose **Delete Collection…**. Its films stay where they are, and **Undo** in the **Edit** menu makes it again. Packrat never deletes a film or a show in Jellyfin.

## The Admin Panel
As an administrator you also have **Dashboard**, **Users**, **Libraries** and the other pages Jellyfin has in the browser. After sending new films, **Libraries** and **Scan All Libraries** makes them appear.

**Watch Statistics** shows who watched what, the hours of each week, and the films nobody has ever started. Jellyfin remembers 30 days of it unless you choose **Keep a Year…** there.

## If It Doesn't Work
### The server isn't found
It only finds servers on the same network. Type the address, with the port at its end: usually `:8096`.
### There are no posters to choose from
Your Jellyfin server looks for them on the web. It finds none when it can't reach the internet, or when it doesn't know which film it has: **Fix Match…** in the film's menu tells it. **Own Picture…** works all the same.
### There is no admin panel
Your user isn't an administrator. Whoever set the server up can change that under **Users**.

## Next Steps
- jellyfin-wont
- transfer
