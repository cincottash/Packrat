title: Connect Your Server
info: Add it, sign in once, and open its files.
intro: Add your server once, and its files, programs and console open with a click.
minutes: 3
for: pc

## Before You Begin
- Your server is on, and in the same home network as this computer.
- You know its address (such as 192.168.1.50), your user name on it, and that user's password.

## Steps
### Add the server
Open **Files** and click **Add a Server…**. Type a name you like, the address, and your user name.
open: server
done: server-saved
### Set up sign-in without a password
In the window with your server's address, click **Set Up Key Sign-In…** and type your server's password once. Packrat makes a key for this computer and adds it to the server. The password isn't kept.
note: The first time, Packrat shows the server's own key and asks whether to trust it. On your home network, that's fine.
done: server-key
### Connect
Click **Connect** on the Files page. Your server's folders appear, and at the left every drive with its free space.
open: server
done: connected
### Add the media folders
Open **Settings**, **Servers** and choose **Edit…**. Under **Media Folders**, add every folder with films, shows or music, on whichever drive it is. **Look for Folders** suggests the ones it finds on the server, and **Add** puts them into the list.
note: Shows on two drives are two folders in the list. Packrat treats a show with seasons in both as one.
done: media-folder
### Protect the server, if you like
In the same window, turn on **Read Only**. Packrat can then look at this server and copy from it, but can't change or delete anything on it. It works at once, and the padlock beside the server's name shows that it's on.
note: What you type into the Console yourself isn't covered, and neither is what you change in Jellyfin.

## If It Doesn't Work
### Everything that changes something is grey
**Read Only** is on for this server. Click the server's name on the Files page and click **Read Only** to turn it off.
### I don't know the server's address
On the server, type `hostname -I`. The first number is the one to use. Your router's list of devices shows it too.
### It says the server refused the sign-in
The user name or password is another one than on the server. They are the ones you'd type at the server itself, not Jellyfin's.
### Nothing answers at the address
The server is off, in another network, or has no SSH. On Ubuntu and Debian, this adds it. Type it at the server itself:
copy: sudo apt install openssh-server

## Next Steps
- anywhere
- phone
- files
