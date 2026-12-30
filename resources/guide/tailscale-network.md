title: Look After Your Tailscale Network
intro: Every machine, who may reach what, and the names in between.
minutes: 3
for: pc, phone

note: Changing something needs [a key](#tailscale-key). Without one, you see your machines and who is connected.

## Keep a Machine Signed In
pc: Right-click it and choose **Sign-In Never Ends**.
phone: Tap it and turn on **Sign-In Never Ends**.
Without this it drops out after about 180 days. Do it for your server; a laptop that could be lost is safer with the end date.
open: tailscale
## Remove an Old Machine
pc: Right-click it and choose **Remove**.
phone: Tap it and choose **Remove**.
It can't reach your network any more, and has to sign in anew to come back. Nothing on the machine itself is deleted.
## Give It a Better Name
**Rename** changes the name it's found by, such as `media`. With **MagicDNS** on (under **DNS**), you can type that name instead of numbers.
## Let Someone In
**Users** invites a person into your whole network. **Share** on a machine gives them just that one.
## See What Changed
**Change Log** lists who changed what, and when.

## Next Steps
- own-address
