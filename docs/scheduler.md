# Task Scheduler

[← Guide](README.md)

![Task Scheduler: the jobs of a server with their times and how the last run went, and the next 24 hours as a strip](../.github/readme/scheduler.png)

Every Linux server has a clock that starts things at set times: cron. **Task Scheduler** (in the sidebar under Tools) shows what
runs on your server and when, how it went, and adds jobs of your own: checking films for damage every night, copying a folder to
a second drive, tidying up.

The server runs all of it. Packrat, this PC and the phone can be off.

## The page

- **The Next 24 Hours** has a row for each job that runs in them, and a bar where it runs, as long as the job usually takes. Blue
  are Packrat's jobs, gray are all others, red is a job whose last run failed. Times are on the server's clock. A bar says its
  time when the pointer is on it; a job that runs every few minutes is a row of marks.
- **Jobs** is the list. The box switches a job off and on. **Show** has more of them: **All Jobs** also has what the server's
  system does (`/etc/crontab`, `/etc/cron.d`, `/etc/cron.daily` and its like, systemd's timers). Those are only shown.
- **The card beside it** is about the chosen job: when it runs, how long it usually takes, its command, its last runs, and what
  each of them wrote.

The number beside Task Scheduler in the sidebar says how many jobs failed on their last run and weren't looked at yet.

| Source | What it is | What can be done |
|---|---|---|
| **Packrat** | A job added here, or a [saved command](server.md) with a schedule | Everything. Its last ten runs are kept |
| **Crontab** | A line of your own crontab that Packrat didn't write | Switching, editing its time and command, Run Now, deleting. Before the first change Packrat shows the line as it is and as it will be |
| **System** | What the server's system runs | Looking at it |
| **This PC** | The [Server Config Backup](backup.md), if it has a time. Packrat makes it itself, and only while it runs on this PC | Opening its page |

## A new job

**New Job…** starts with an empty job, a saved command, or an example. A job can have several lines; then the first one that
fails ends the job. The box at the bottom shows the next three runs and the line that goes into the crontab. Nothing is written before
**Add Job**.

- **Runs**: every few minutes or hours, every day, Monday to Friday, on a day of the week or of the month, at the server's start, or
  once on a date. **Custom (Cron Fields)…** takes the five fields of a cron line.
- **If Still Running**: when its time comes and the run before is still going on, the next start is left out, or comes as soon as that
  has ended.
- **Tell Me**: when a run fails, every time, or never. Packrat tells you the next time it looks at the server: every five minutes while
  it runs.
- **Try It Once…** runs the command on the server now and shows what it writes, without touching the crontab. Nothing of it is
  kept afterwards.

Packrat looks whether the server finds the commands the way cron runs them, and whether `sudo` would ask for a password.

A job for one date runs once. Afterwards it stays in the list as **Done** until it is deleted or gets another date.

### Checking films for damage

The example **Check Films for Damage** compares every film with a list of fingerprints (SHA-256). The list has to be made once, in the
Console:

```sh
cd /media/films && find . -type f \( -name "*.mkv" -o -name "*.mp4" \) -exec sha256sum {} + > films.sha256
```

That reads every film whole, and so does the job each night: about 2 hours per terabyte on a hard disk that reads 140 MB a second. If a film
differs, the job fails with **1 file differs**, and what it wrote has the film's name. Make the list anew after adding or changing
films.

## What happens to your crontab

- A job of Packrat's is two lines: a comment with its name, and the line that runs it. What it runs is in a file of its own in
  `~/.local/share/packrat/commands` on the server.
- Every other line stays as it is, byte for byte, whatever is in it.
- Switched off, a line becomes a comment: `# Packrat switched this off: ` stands before it. Switched on again it is what it was.
- The crontab is read again before every change and written in one step. If somebody changed it in the meantime, nothing is written.
- **Undo** takes the last change back. The last five crontabs as they were are kept in `~/.local/share/packrat/crontab-before`.

On a server that is [read only](server.md) everything is shown and nothing can be changed.
