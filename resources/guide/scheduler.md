title: Run Jobs on Your Server Automatically
name: Task Scheduler
info: Jobs that the server runs at set times
intro: Every server has a clock that starts things, called cron. Packrat shows what runs there and when, and adds jobs of your own, such as one that checks your films for damage every night.
minutes: 5
for: pc

## Before You Begin
- [Your server](#server) opens in Packrat.
- The server itself runs the jobs. Packrat and this PC can be off.

## Steps
### Make a list of your films
A film can go bad on an old drive without anybody noticing. A job that runs every night can compare each film with a list of fingerprints and tell you when one differs. That list is made once. Open the **Console**, and paste this line with your film folder in place of `/media/films`:
command: cd /media/films && find . -type f \( -name "*.mkv" -o -name "*.mp4" \) -exec sha256sum {} + > films.sha256
It reads every film from its first to its last byte. For each terabyte that is about 2 hours on a usual hard disk.
open: console
### Add the job
Open **Task Scheduler** and click **New Job…**. Beside **Start From**, choose the example **Check Films for Damage**. The folder in the command has to be the one of the list.
open: scheduler
### Choose the time
Beside **Runs**, **Every Day** at **3 AM** is there already. The box at the bottom says when it runs next. Click **Add Job**. Now the job is in the list, and the server runs it every night.

## What It Says
- **Done**: every film is as it was.
- **1 file differs**: a film isn't the one it was. Click the job, and under **What It Wrote** stands which one. Play it, or take it from a backup.
- **1 file is missing**: a film in the list was moved, renamed or deleted.
tip: Packrat tells you when it looks at the server the next time, and the number beside Task Scheduler in the sidebar says how many jobs failed.

## After New Films
The list only knows the films that were there when it was made. Make it anew with the same line after you add or change films. A film that is already damaged then goes into the list as it is, so look at the last result first.

## The Jobs That Are There Already
- **Crontab**: lines that you or a program wrote. Packrat changes one only when you ask for it, and shows you the line before the first time. The others stay as they are.
- **System**: what the server's system does. Choose **Show: All Jobs** to see them. They can't be changed here.
- The box at the left switches a job off and on again.

## If It Doesn't Work
### A job fails at once
Click it and read **What It Wrote**. Often a command isn't found: write it with its whole path, such as `/usr/sbin/smartctl`. **Try It Once…** in the job's window shows that before it is added.
### It asks for a password
At night nobody is there to type one. A command with `sudo` works only if your user may run it without a password.
### Nothing runs at all
The top of the page says so if cron isn't running. This line in the Console starts it on Debian and Ubuntu:
command: sudo systemctl enable --now cron
