title: qBittorrent Won't Connect
intro: Packrat talks to qBittorrent through its Web UI. The line under Connect says what went wrong.
minutes: 2
for: pc

tip: Test it first: open http://localhost:8080 in your browser. If qBittorrent's own page signs you in, the address and the password are right.

## It Says the Web UI Doesn't Answer
In qBittorrent, open **Tools**, **Options**, **Web UI**, tick **Web User Interface** and click **OK**. Leave qBittorrent open.
## It Says the User Name or Password Was Refused
Type both again as they are set under **Web UI**. You can set a new password there at any time.
## It Says This Computer Is Blocked for a While
Too many wrong passwords. Close qBittorrent, start it again and connect.
## It Says Another Program Answers
Two programs use the same port. Give the Web UI another one, such as 8090, and use it in Packrat's address too.
open: torrents

## Next Steps
- qbittorrent
