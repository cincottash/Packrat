title: Look After Your Containers
info: Docker: restart, update, logs
intro: See what runs, restart what's stuck, and update without typing a command.
minutes: 3
for: pc, phone

## Before You Begin
- Docker is installed on your server, and the server is in Packrat.

## Steps
### Open the page
Open **Docker** and connect. Your containers are listed; the ones in trouble are marked.
open: docker
done: docker
### See why one is in trouble
Choose it and open its **Log**. The last lines usually say it: a wrong password, a missing folder, a port that's taken.
### Restart it
**Restart** is the first thing to try. Whoever is watching something in it is interrupted for a moment.
### Update
**Check for Updates** looks for newer images and downloads nothing. **Update…** then gets one and makes the container again. Its settings stay.
### Change something
Open the container's stack and click **Edit File**. Packrat checks the file with Docker and saves it, with the old one beside it. **Start** then applies it.

## If It Doesn't Work
### It says my user may not use Docker
Run this once in the console, then connect again:
command: sudo usermod -aG docker $USER
### It says "Too many requests"
Docker Hub limits how often it can be asked. Wait a few hours; everything else goes on working.
### An update made it worse
In the stack's file, write the version that worked behind the image's name, such as `:10.10.3` instead of `:latest`, and start the stack.

## Next Steps
- console
- jellyfin-wont
