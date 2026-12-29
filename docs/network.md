# Network

[← Guide](README.md)

ExpressVPN, Tailscale, DuckDNS and Nginx Proxy Manager in one place.

## Away from home: Tailscale

[Tailscale](https://tailscale.com) connects your devices privately, so the server needs no port open to the internet. It
has a page of its own in Packrat, with everything its website can do: **[Tailscale](tailscale.md)**, which also tells how
to set it up.

A server then has two addresses. The home address is tried first; when it doesn't answer, or another machine answers
there, the Tailscale address is used. In the server's settings, **Connect Through** can force one of the two.

## The others

- **ExpressVPN:** its state, connect and disconnect. The built-in torrent engine can be kept
  [on the VPN only](torrents.md#the-engine).
- **DuckDNS:** points your domain at your address.
- **Nginx Proxy Manager:** its proxy hosts.

What has been tried of each so far: [Status](status.md).
