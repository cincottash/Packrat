# Network

[← Guide](README.md)

ExpressVPN, Tailscale, DuckDNS and Nginx Proxy Manager in one place.

## Away from home: Tailscale

[Tailscale](https://tailscale.com) connects your devices privately, so the server needs no port open to the internet.
Install it on the server, and on the phone and PC you use, all signed in to the same account.

A server then has two addresses. The home address is tried first; when it doesn't answer, or another machine answers
there, the Tailscale address is used.

- **On the PC,** **Network ▸ Use for Server…** picks the server from your Tailscale devices (or type its address in the
  server's settings, where **Connect Through** can also force one of the two).
- **On the phone,** the **Network** screen finds the address once the server has Tailscale, and turns Tailscale on and
  off.

## The others

- **ExpressVPN:** its state, connect and disconnect. The built-in torrent engine can be kept
  [on the VPN only](torrents.md#the-engine).
- **DuckDNS:** points your domain at your address.
- **Nginx Proxy Manager:** its proxy hosts.

What has been tried of each so far: [Status](status.md).
