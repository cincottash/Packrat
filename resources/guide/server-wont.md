title: The Server Doesn't Answer
intro: Find out in a minute where it stops.
minutes: 2
for: pc, phone

## Only Away from Home
Tailscale is off on one side. Open **Tailscale** and look for the dot beside your server. Grey means the server is off, or its sign-in ended.
pc: If Tailscale isn't started on this computer, **Start Tailscale** is on that page, and where the connection failed.
phone: Android runs one VPN at a time: another VPN app may have switched Tailscale off.
open: tailscale
## At Home Too
Is the server on? Does it have a new address? Routers hand out others now and then; `hostname -I` on the server shows the present one. Set a fixed address in your router to keep it.
## It Says the Server's Key Has Changed
You installed the server anew, or another device has its old address now. If neither is true, don't trust it: find out first who answers there.
phone: **Compare the Keys** shows the fingerprint from before and the one now. After a new installation, **Trust the New Key…** goes on with it.
## It Asks for the Password Again
This device's key was removed from the server, or belongs to another user.
pc: Click the server's name on the Files page, choose **Edit…**, then **Set Up Key Sign-In…**.
phone: Open **Servers**, tap **Edit**, type the password and connect. The key is added again.

## Next Steps
- anywhere
