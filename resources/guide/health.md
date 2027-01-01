title: Know When Something Is Wrong
name: Health and Alerts
info: Drives, containers, what is told
intro: While Packrat runs, it looks at your server every 2 minutes and tells you when a drive fills up, a container stops or the server is gone.
minutes: 3
for: pc

## Before You Begin
- [Your server](#server) is saved in Packrat, and you have connected to it once. Nothing has to be installed on it.

## Steps
### Open it
Open **Overview** and click **Health and Alerts** at the top. The number there says how many things need attention.
open: overview
### Look at what needs attention
**Now** says what is wrong and since when, with the buttons that help: a container's **Show Log** and **Start**, a drive's **Show Details…**
### Choose the servers
The button at the right of the tabs has your servers. Packrat watches those it can sign in to without asking you. Tick another one to add it.
### Choose what you are told
**Rules** has a line for everything Packrat watches. Untick what you don't care about. **When** says how much is too much, **Tell** whether a notification comes or it is only shown in the window.
A container that you stopped yourself is no problem: Packrat tells only of one that ended with an error or that keeps starting again.
### Set your quiet hours
They are under the rules. In that time only a drive that is about to fail is told. What still counts in the morning is told then.
tip: Packrat watches only while it runs. **Settings**, **Notifications**, **Keep Running Beside the Clock** lets it go on with the window closed.

## What Drives Say About Themselves
A drive counts its own faults: sectors it had to replace, sectors it can't read, how much of an SSD's life is used. Packrat reads that once a day and wakes no drive that sleeps. **Look Now** at the bottom asks right away.
The server needs a small program for it, and your user name the right to run it. The **Drives** card has the commands. You type them in the server's console yourself, once.
important: A drive that is failing can stop at any time. Copy what matters from it first, and only then look for a new one.
## Sign-Ins That Failed
Every server that can be reached from the internet is tried by strangers all day. Two things keep them out: sign in with a key and turn passwords off, and don't let your router pass SSH on from the internet. [Tailscale](#tailscale-key) reaches the server without that.

To count them, your user name needs the right to read the server's log. This gives it that right; click **Look Now** afterwards.
command: sudo usermod -aG systemd-journal $USER

## If It Doesn't Work
### A rule is grey
Its line says what is missing. Some servers have no sensor for the temperature, and others don't let your user name read the log.
### An alert doesn't matter
Right-click it and choose **Hide Until It Happens Again**, or change its rule.
### Nothing is told
Look at **Quiet Hours**, and at **Tell** beside the rule. While the window is in front, no notification comes: you see it there.
### It says the server can't be looked at yet
Packrat never asks for a password automatically. Click **Connect…** once, and it goes on.

## Next Steps
- overview
- jobs
- server-wont
