title: Reach Your Server From Anywhere
name: Reach It From Anywhere
info: Use Tailscale, with no open port on your router.
intro: Open your files, programs and console away from home. Nothing is opened to the internet.
minutes: 5
chips: Free
for: pc, phone

## Before You Begin
- A free Tailscale account. Signing in with Google, Microsoft or GitHub makes one.
- Your server already opens in Packrat at home.
- Your server's password. You type it once or twice.

## Steps
### pc: Install Tailscale on this computer
Get it from tailscale.com/download, install it and sign in.
web: https://tailscale.com/download | Get Tailscale
done: here
### phone: Install Tailscale on this phone
Get it from the Play Store, sign in, and allow the VPN connection it asks for.
web: https://play.google.com/store/apps/details?id=com.tailscale.ipn | Get Tailscale
done: here
### Put Tailscale on your server
Run this in Packrat's **Console**. It asks for your server's password.
command: curl -fsSL https://tailscale.com/install.sh | sh
note: Nothing shows while you type the password, not even dots. Type it and press Enter.
done: server-in
### Sign the server in
Run this in the same console:
command: sudo tailscale up
It prints a link. Open the link on any device and sign in with the **same account**. When the console says **Success**, your server is in your network.
done: server-in
### Give Packrat the new address
pc: Open **Tailscale**, right-click your server and choose **Use for Server**. Packrat still tries the home address first, so nothing gets slower at home.
pc: open: tailscale
phone: While the server is connected, Packrat finds the new address automatically. Tap **Use It for This Server** once it stands here. The home address is still tried first.
phone: open: network
done: server-address
### pc: Install Tailscale on your phone
Get it from the Play Store, sign in with the same account, and allow the VPN connection it asks for.
done: phone-in
### Keep the server signed in
A sign-in ends after about 180 days. The server can't be reached from outside then, until someone signs in on it again.
pc: On the Tailscale page, right-click your server and choose **Sign-In Never Ends**. That needs [a key from Tailscale's website](#tailscale-key).
phone: On the Tailscale screen, tap your server and turn on **Sign-In Never Ends**. That needs [a key from Tailscale's website](#tailscale-key).
open: tailscale
tip: Without a key, do it on the website: **Machines**, the three dots beside your server, **Disable key expiry**.
done: never-expires
### Try it
pc: Turn Wi-Fi off on your phone and open **Files** in the phone app. Your server's folders appear, through Tailscale.
phone: Turn Wi-Fi off and open **Files**. Your server's folders appear, through Tailscale.
phone: note: Android runs one VPN at a time. Turn another one off first.

## If It Doesn't Work
### The command seems to hang
It's waiting for your password. Type it and press Enter; nothing shows while you type.
pc: If you run it from this computer's PowerShell instead of Packrat's console, `ssh` needs `-t`, or the server can't ask you anything:
pc: copy: ssh -t you@192.168.1.50 "sudo tailscale up"
### It says I must mention all non-default flags
The server was set up before with an option that your command leaves out. Tailscale prints the whole command to use at the end of its message: run that one. If it only names `--ssh`, this switches that option off and signs in:
command: sudo tailscale up --ssh=false
### It says "Connection closed"
Tailscale's own SSH is on and answers instead of your server's. Packrat needs your server's. At home, in the console:
command: sudo tailscale set --ssh=false
### The phone doesn't connect
Android runs one VPN at a time. If another VPN app is on, turn it off and turn Tailscale on again. The top of the phone app's Tailscale screen says which one is on.
### It worked for months and stopped
The server's sign-in ended. At home, run `sudo tailscale up` on it, open the link, and then do the step **Keep the server signed in**.

## Next Steps
- phone
- tailscale-key
- own-address
