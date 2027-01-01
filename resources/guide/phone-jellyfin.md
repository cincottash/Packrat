title: Jellyfin on Your Phone
name: Jellyfin on the Phone
info: Watching, new titles, libraries
intro: Who is watching, what is new and what is in your libraries. The movies themselves play in Jellyfin.
minutes: 2
for: phone

## Before You Begin
- [Your server](#phone) is saved in the app, and Jellyfin runs on it.

## Steps
### Sign in
Open **Jellyfin**. Packrat looks for it on your server and fills in the address. Type your Jellyfin user name and password.
open: jellyfin
note: The password goes only to your Jellyfin. The phone keeps the sign-in, locked away by Android, and not the password.
### Or sign in with a code
**Use Quick Connect** shows a code. Type it in Jellyfin on a device where you're signed in: tap your picture there, then **Quick Connect**.

## What It Shows
- **Watching Now**: who watches what, and how far. Pause it, or stop it after a question.
- **New**: what came last. **See All** has more of it.
- **Libraries**: tap one for its posters. The search button finds a title in all of them.
- A title's page has its picture, its sound, its subtitles and its size. **Open in Jellyfin** opens it in the browser, where it plays.
tip: New files don't show up in Jellyfin? **Scan the Libraries** makes it look for them. Only an administrator of Jellyfin can do that.

## If It Doesn't Work
### It wasn't found on my server
Type the address yourself, with the port at its end: usually `:8096`.
### It works at home, but nowhere else
Away from home the phone reaches your server through Tailscale, and Jellyfin with it. [Set up Tailscale](#anywhere) on both.
### Pause and stop are grey
That player can't be told anything from outside, or **Read Only** is on for this server.

## Next Steps
- phone-overview
- jellyfin-wont
