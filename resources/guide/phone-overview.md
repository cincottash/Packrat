title: See How Your Server Is Doing
name: The Overview
info: What needs attention, load, drives
intro: One screen with everything that needs you, how busy the server is and how full its drives are.
minutes: 2
for: phone

## Before You Begin
- [Your server](#phone) is saved in the app. Nothing has to be installed on it.

## What Needs Attention
A drive that is over 90% full, a container that stopped on its own, a service that failed, security updates that have waited for a week: each has a line of its own here, with the buttons that help.
open: overview
- **Start** starts a container again, after a question. **Show Log** says why it stopped.
- **Show in Files** opens the drive that is getting full.
- **Start in the Console** and **Update in the Console** type the command in for you. It runs when you press Enter there.
note: What you stop yourself, here or under **Docker** and **Services**, isn't counted as trouble.

## Load and Drives
They are asked for every few seconds while the screen is open, and not at all when it isn't. Tap a drive to open it in Files.

## What Drives Say About Themselves
A drive counts its own faults, such as sectors it can't read. Packrat asks for them once a day and wakes no drive that sleeps. The server needs a small program for that, and your user name the right to run it: Packrat on your PC has the commands, under **Overview** and **Health and Alerts**.
important: A drive that is failing can stop at any time. Copy what matters from it first, and only then look for a new one.

## Next Steps
- docker
- server-wont
