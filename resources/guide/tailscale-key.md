title: Give Packrat a Tailscale Key
info: See and change your whole network
intro: With a key, Packrat can do what Tailscale's website does: rename and remove machines, keep them signed in, change DNS, users and rules.
minutes: 2
for: pc, phone

## Before You Begin
- Tailscale is [set up](#anywhere).
- You are the owner or an admin of your Tailscale network. If you made the account, you are.

## Steps
### Open the keys page
Sign in with the account your machines are in.
web: https://console.tailscale.com/admin/settings/keys | Open the Keys Page
### Make the key
Under **API access tokens**, click **Generate access token**. Give it a name such as Packrat, choose how long it works (90 days at most) and generate it.
### Copy it
It starts with `tskey-api-`. Tailscale shows it only this once.
important: The key is a password to your network. Don't put it in a chat or a screenshot.
### Give it to Packrat
Open **Tailscale**, choose **Connect With a Key**, then **Look and Change**, and paste it.
open: tailscale
done: tailscale-key

## If It Doesn't Work
### It says that's an auth key
Those start with `tskey-auth-` and sign machines in. The one you need is under **API access tokens**, on the same page.
### It stopped working after three months
Such a key ends after 90 days at most. Packrat says so two weeks before. Make a new one and paste it with **Use Another Key…**.
### I only want to look
Choose **Look Only** instead. That key comes from another page, which Packrat opens for you, and never ends.

## Next Steps
- tailscale-network
- anywhere
