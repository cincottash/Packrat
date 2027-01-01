# Health and Alerts

[← Guide](README.md)

![Health and Alerts: what needs attention now, the drives with their age, temperature and state, the history, and the rules with when and how each one tells](../.github/readme/health.png)

While Packrat runs, it looks at your servers every 2 minutes and tells you when something needs you: a drive that fills up, a
container that stopped, a server that is gone. It is the second tab of the [Overview](overview.md) page. Nothing is installed
on a server or left there, and the looking only reads.

## The page

| Card | What's in it |
|---|---|
| **Now** | Each thing that needs attention, since when, and the buttons that help |
| **Drives** | Every drive with its size, how long it has been running, its temperature and its health |
| **Rules** | What is watched, how much is too much, and what is told |
| **History** | What happened and when it was over (at most 500 lines) |

The number of alerts stands on the tab, beside **Overview** in the sidebar, and in the state at the top right: yellow, or red
when a drive is failing, a drive is full or a server doesn't answer. **Look Now** at the bottom asks right away.

A right-click on an alert has **Hide Until It Happens Again**. The buttons that change something on a server (**Start** for a
container) are grey for a server that is **Read Only**. Commands that need the administrator are typed into the Console for you
and run when you press Enter there.

## Which servers

The button at the right of the tabs has all saved servers. At first those are watched that Packrat can sign in to without a
question: with a key, or a saved password. The watching never opens a window, never asks for a password and never trusts a new
key. A server that needs one of these is left alone until you click **Connect…**

It has a connection of its own for each server, one small question per look, and a time limit. A slow server never gets a
second question before it answered the first.

## The rules

| Rule | At first | Told |
|---|---|---|
| **Drive Almost Full** | Over 90% | Notification |
| **Drive About to Fail** | At the first sign | Notification, also in the quiet hours |
| **Container Stopped** (or keeps restarting) | After 2 minutes | Notification |
| **Service Failed** | At once | Notification |
| **Server Doesn't Answer** | After 5 minutes | Notification |
| **Jellyfin Doesn't Answer** | After 5 minutes | Notification |
| **Too Hot** | Over 80 °C | Only in the window |
| **Security Updates** | Over a week | Only in the window |
| **Sign-In That Failed** | Off (over 10 in an hour) | Only in the window |
| **Backup Too Old** | Over 10 days, once there is a [backup](backup.md) | Only in the window |

A rule that can't say anything is grey, and its line says why: no sensor on the server, no right to read its log.

- A container you stop in Packrat isn't an alert. One that stops on its own is.
- Something that comes and goes doesn't fill the history: a rule has to be broken for its whole time, a drive has to fall a bit
  below its limit again, and what is back within half an hour goes on as the same line.
- When this PC slept or has no network, nothing is said about the servers.
- In the **Quiet Hours** (10 PM to 7 AM at first, the same as for [jobs](jobs.md#notifications)) only a drive that is about to
  fail is told. The rest is told in the morning, if it is still so.

Packrat only watches while it runs. **Settings ▸ Notifications ▸ Keep Running Beside the Clock** lets it go on with the window
closed. **Watch the Servers While Packrat Runs**, in the same place, turns all of it off: then no connection is made for it.

## What drives say about themselves

Every drive keeps count of its own faults. Packrat reads that with `smartctl` once a day, after 3 AM, and with **Look Now**. It
doesn't wake a drive that sleeps. **Show Details…** has each value with a few words about it, and **Copy as Text** for a
warranty.

| What it says | Health |
|---|---|
| It says itself that it is failing, a value is under its maker's limit, or an SSD has gone read-only or used up its spare blocks | **Failing** |
| Sectors it had to replace or can't read, errors it couldn't correct, a self-test that failed | A warning with the number |
| Errors on the way to it that become more | A warning about the **cable**, not the drive |
| An SSD that has written 90% of what it was made for | A warning |

Only values that mean the same on every drive count. The rest are shown and not judged. A drive can still fail without a
warning, so this is no replacement for a backup.

`smartctl` needs the administrator. The **Drives** card has the commands to copy when something is missing: one that installs
it, and one that allows your user name exactly this question for exactly these drives, as a file in `/etc/sudoers.d`. Packrat
never runs them automatically. To take the right away again, run `sudo rm /etc/sudoers.d/packrat-drives` on the server.

## What is kept

The history, the alerts and what the drives said last are in `alerts.json` in the
[app data folder](reference.md#the-app-data-folder), with the names of your servers, containers and services. Nothing of it is
sent anywhere: the servers are asked, and nobody else. **Clear History…** in the right-click menu empties the list.
