title: qBittorrent Won't Connect
intro: Packrat talks to qBittorrent through its Web UI. The line under Connect says what went wrong.
minutes: 2
for: pc

tip: Test it first: open http://localhost:8080 in your browser. If qBittorrent's own page signs you in, the address and the password are right.

## It says the Web UI doesn't answer
In qBittorrent, open **Tools**, **Options**, **Web UI**, tick **Web User Interface** and click **OK**. Leave qBittorrent open.
## It says the user name or password was refused
Type both again as they are set under **Web UI**. You can set a new password there at any time.
## It says this computer is blocked for a while
Too many wrong passwords. Close qBittorrent, start it again and connect.
## It says another program answers
Two programs use the same port. Give the Web UI another one, such as 8090, and use it in Packrat's address too.
open: torrents

## Next Steps
- qbittorrent
