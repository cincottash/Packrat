# Server Config Backup

[← Guide](README.md)

![Server Config Backup: what goes in, where and when, the backups made so far, and what changed on the server since the chosen one, line by line](../.github/readme/backup.png)

The films can be found again. The set-up of a server, its compose files, proxy hosts, shares and settings, is a few megabytes
and weeks of work. **Server Config Backup** (in the sidebar under Tools) copies those files to a folder on your PC, shows what
changed on the server since, and puts single files back.

A backup only reads from the server. Films and music aren't in it.

## What goes in

| Part | What it is |
|---|---|
| **Docker Compose Files** | The compose files of all stacks, the `.env` beside each and the files they name under `env_file` |
| **Nginx Proxy Manager** | Its hosts, redirections, streams, access lists and certificates as it lists them itself, if you're signed in to it on the Network page, and its config files for Nginx. The keys of the certificates are left out |
| **Jellyfin** | Jellyfin's own backup: its settings, users and what they have watched. Off at first, see below |
| **More Files on the Server** | `fstab`, `smb.conf`, `sshd_config`, your crontab, the systemd units somebody made on this server, and the files you choose with **Add Files…** |
| **Packrat's Settings** | Packrat's own settings and lists on this PC, without passwords |
| **Passwords and Keys** | The files above with their passwords, and the keys of the certificates, locked. Off until there is a backup password |

One file can have up to 10 MB, all of them together up to 100 MB (Jellyfin's backup doesn't count). Films, music and pictures
can't be added.

Files that only root may read are read with `sudo`, if your user may use it without a password. Where that isn't so, the line
says how many are missing, and its tip which ones.

### Jellyfin

Jellyfin 10.11 and newer makes a backup of itself, in its own folder on the server. That is the one thing this page has written
on the server without a restore, so its box isn't ticked at first. Packrat asks Jellyfin for it, copies it, and leaves it where
Jellyfin keeps it. Jellyfin wants 5 GB of free room there for that, and makes none otherwise: the rest of the backup is made all
the same. One that is less than six hours old is copied instead of making another. You have to be signed in on the
Jellyfin page as an administrator, and the server may not be [read only](server.md). Jellyfin's backup is its own file: it has
the users' passwords in it, scrambled, and the keys other programs use to reach Jellyfin.

To use it, open Jellyfin's dashboard and choose the backup there (**Backups**).

## Passwords are left out

Wherever a name says that its value is a secret (`DB_PASSWORD`, `api_key`, `WIREGUARD_PRIVATE_KEY`, a password within an
address), the value isn't copied. `PACKRAT_LEFT_OUT` stands in its place, and the name stays. That is so in `.env` and compose
files, in config files and in systemd units. What a value is can only be told by its name, so look through the files once before
you give a backup to somebody else.

**Set Backup Password…** adds a part with the whole files, locked with AES-256-GCM; the key is made from your password
with scrypt. Nobody can open it without the password, and Packrat can't bring the password back. To keep the password, tick
**Keep It in Windows Credential Manager**. Otherwise the password has to be set again after the next start of Packrat, and automatic
backups leave this part out until then, and say so.

**Save Passwords and Keys…** (a right-click on a backup) opens the part and writes its files into a new folder on the PC.

## Where and when

Each backup is a folder of its own, named by its date and time, with the files at their paths and a `manifest.json` that lists
them: path, size, SHA-256, rights, owner and when it was changed. Nothing in it needs Packrat to be read. A backup is written
into a folder that ends in `.part`, read back and compared, and only then gets its name.

**When** makes backups automatically: every day, once a week, or on a
[custom schedule](library-check.md#a-custom-schedule) with days from a calendar. Packrat has to run at that time, also
[beside the clock](jobs.md). One that was missed is made at the next start. If one fails, it is tried again every hour.

**Keep** says how many of those stay. Older ones go to the Recycle Bin of the PC. Backups made manually stay until you remove
them, and so do those made before a restore. The last good backup is never removed. Where a drive has no Recycle Bin, the older
ones stay, and the card says so: nothing is deleted for good.

**Tell** says when you get a notification: only when a backup fails, always, or never.

## What changed since

Choose a backup in the list. The card below compares it with the server as it is now. For a file that changed, the lines that
differ are shown: red as in the backup, green as on the server. A password that was left out doesn't count as a difference, and
is never shown.

A right-click on a backup has **Show in Folder**, **Compare with Now**, **Restore…**, **Check It** (are all files there, and as
they were written?), **Save Passwords and Keys…** and **Move to Recycle Bin…**.

## Putting files back

**Restore…** reads the server once more and lists every file that differs, each with a tick. Nothing is ticked but the files you
had chosen on the page.

1. First a backup of how it is now is made. If that doesn't work, nothing is changed.
2. Each ticked file is written beside the old one, checked, and only then takes its name, with the owner and the rights the
   old one has. A file that was gone gets those from the backup.
3. A file that somebody changed on the server after the window was opened is left alone, and named.
4. The compose files are checked with `docker compose config`. The containers run on as they are, unless you choose **Start Them
   Again Afterwards**. With a mistake in the files they aren't touched.

Passwords that were left out are taken from the file on the server, if it still has them, or from the locked part of the backup.
What is missing then is asked for.

If an old file has passwords, it also stays beside the new one as `name.before-restore-` with the date and time, because the
backup made before the restore leaves its passwords out.

Nothing on the server is deleted: a file that is new since the backup stays. **Take Back…** in the message after a restore opens
the window for the backup made just before it. On a server that is read only, nothing can be restored.

The parts of Nginx Proxy Manager, Jellyfin and Packrat aren't put back from here. **Show in Folder** has them.
