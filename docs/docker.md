# Docker

[← Guide](README.md)

[Docker](https://www.docker.com) runs a server's programs in containers: Jellyfin, Sonarr, a reverse proxy, each in a box
of its own. The **Docker** page shows them all and looks after them, on the PC and on the phone. Nothing has to be
installed or opened on the server for it: Packrat asks the server's own `docker` program over SSH.

![The Docker page: eight containers with their state, processor and memory use, ports and stack, and the chosen one's details with Open Web Page, Stop, Restart, Log, Console Inside and Update](../.github/readme/docker.png)

## Connecting

1. The server has to be in Packrat already: [Files and your server](server.md).
2. Open **Docker**, choose the server and press **Connect**. From then on the page connects automatically when you open it.
   The phone uses the server you're connected to.
3. If it says that your user name may not use Docker, run this once on the server, and connect again:

   ```sh
   sudo usermod -aG docker $USER
   ```

   Whoever may use Docker can do anything on that server, so give this only to a user you trust as much as yourself.

## What's on the page

| Part | What you can do |
|---|---|
| **Containers** | See which run, how busy they are and which are in trouble. Start, stop, restart, pause; read the log; open the program's web page; update; a console inside; its variables; when it starts again automatically; rename and remove |
| **Stacks** | What a compose file describes, as one thing: start, stop, restart, update or take down; edit its file; one log of all its containers; make a new one |
| **Images** | What's downloaded, how big it is and who uses it. Download, bring up to date, remove |
| **Volumes** | Where programs keep their own data: who uses them, their sizes. Make and remove |
| **Networks** | Which containers reach each other. Make and remove |

A container needs attention when it ended with an error, its own health check fails, or it keeps starting again; its log
usually says why. On the PC the number beside **Docker** counts them, and **Needs Attention** in the list's box shows only
those. On the phone they come first.

## Updating

**Check for Updates** asks where your images come from (Docker Hub and others) whether there's a newer one. It downloads
nothing. **Update…** on a container or a stack then downloads the newest image and makes the container again with it. Its
folders and volumes stay, so the program keeps its settings.

- An image with a fixed version, such as `gluetun:v3.40`, stays on that version until you change it in the stack's file.
- A container made manually, without a compose file, can't be updated here: only its maker knows how it was made.
- Docker Hub limits how often it can be asked. "Too many requests" goes away automatically within a few hours.

## Containers behind a VPN container

A download program often goes online through a VPN container such as gluetun (`network_mode: "container:gluetun"`). Docker
cuts it off when that one is updated or restarted. Packrat brings it back automatically: it restarts the containers behind it,
or makes them again when the VPN container is a new one, also when they belong to another stack. The question before it
names them. Only one made manually can't be made again here, and the question says so.

## If the connection breaks meanwhile

A change that has begun reaches its end on the server, also when the phone is locked, the Wi-Fi drops or the PC goes to
sleep. Once Packrat is connected again it shows how it went. **Stop** ends a download or a change that can be left where it
is. Once an update has begun to replace a container it isn't stopped any more, because that would leave the program off.

## Changing a stack's file

**Edit File** opens the compose file. **Check** has Docker look for mistakes without changing anything, and saving does
that automatically on the PC. The version before stays beside the file, so a save can be undone. Containers whose part changed
are made again when the stack starts; the others go on.

A `docker-compose.override.yml` beside the file counts too, as it does when you start the stack in a terminal.

**New Stack** makes a folder in `docker` in your home folder, with an example file to change. A file that's there is
never written over.

## Removing, and what it can't undo

Everything that stops or removes something asks first and says what follows: which containers go down with it, and
whether your own connection runs through it (a Tailscale container).

| What goes | What stays |
|---|---|
| **Remove** a container | Its volumes and folders. A stack makes it again when it starts. |
| **Take Down** a stack | Volumes, folders and its file. **Start** makes it again. |
| **Remove** an image | The image can be downloaded again. One that's in use can't be removed. |
| **Remove** a volume | **Nothing: the data in it is gone for good.** One at a time, never one that's in use, and you type its name first. |
| **Clean Up** | Only what you ticked in the list. Volumes are never in it. |

On the phone all of these stay off until you turn on **Allow Deleting From This Phone** in the app's settings.

## When something doesn't work

| What you see | What helps |
|---|---|
| "Docker isn't installed on this server" | Install it: [docs.docker.com/engine/install](https://docs.docker.com/engine/install/) |
| "Docker Compose isn't installed on the server" | Stacks need it. On Debian and Ubuntu: `sudo apt install docker-compose-plugin`, with Docker's own package source |
| A stack is missing from the list | Packrat finds running stacks, and files in your home folder, its `docker` and `stacks` folders, `/srv/docker`, `/opt/docker`, `/opt/stacks` and `/docker`. One that's elsewhere shows up as soon as it runs. |
| "The stack's file can't be read on the server" | Another program made the stack and keeps its file (Portainer, for example). Change it there. |
| **Open Web Page** opens nothing | The program may not be ready yet, or its port isn't a web page. Its port has to be published in the stack's file. |
