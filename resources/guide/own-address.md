title: Open Jellyfin at a Name of Your Own
name: Use Your Own Address
info: DuckDNS and Nginx Proxy Manager
intro: With DuckDNS and Nginx Proxy Manager, family and friends open Jellyfin in a browser, without Tailscale.
minutes: 15
chips: Free
for: pc, phone

## Before You Begin
- Nginx Proxy Manager runs on your server.
- You can sign in to your router.
- Every Jellyfin user has a good password: this page is on the open internet.
important: Do this only for Jellyfin's web page. For files, the console and Packrat itself, use [Tailscale](#anywhere).

## Steps
### Get a name
Sign in at duckdns.org, type a name and click **add domain**. Yours is then name.duckdns.org.
web: https://www.duckdns.org | Open DuckDNS
### Keep the name pointing home
Your home's address on the internet changes now and then. Under **Network**, type the name and the token from duckdns.org into the DuckDNS card and update it. A DuckDNS container on the server can do it automatically.
important: The token is a password. Whoever has it can point your name somewhere else. Don't show it in a screenshot.
open: network
### Let the router through
In your router, forward the ports **80** and **443** to your server's address. Nothing else: port 22, for sign-in, stays closed.
### Tell Nginx Proxy Manager where Jellyfin is
Open port 81 of your server in a browser. Under **Proxy Hosts**, add one: your name as the domain, your server's address, port **8096**, and **Websockets Support** on.
### Add the certificate
In the window of that proxy host, on the tab **SSL**, choose **Request a new certificate** and turn on **Force SSL**. The browser then shows a lock.
### Try it
Turn Wi-Fi off on your phone and open https://name.duckdns.org.

## If It Doesn't Work
### The certificate can't be made
Port 80 doesn't reach the server yet. Check the router's forwarding, and that duckdns.org shows your home's address.
### It says 502 Bad Gateway
Nginx Proxy Manager answers, Jellyfin doesn't. The address or port of the proxy host is wrong, or Jellyfin is off.
### It works outside, but not at home
Some routers can't go out and back in. At home, use the server's own address.

## Next Steps
- anywhere
- docker
