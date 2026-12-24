# Backup

[Command line](README.md) · [Українською](../../shell/backup.md)

`backup` packs the device into one `.zip` file, `restore` brings it back. The same from the screen: Settings → Device → Backup and reset. Both commands are for root only.

```
sudo backup                     # make a backup in /sd/backup
sudo backup -n                  # only show what would be saved and how much
sudo backup -l                  # which backups there are
sudo restore -r nilka-knob-20261217-030000.zip    # bring everything back and restart
```

> The archive contains WiFi passwords, SSH keys and the hashes of user passwords. On the device only root can read it; keep it safe on your computer too.

## What is saved

| In the backup | Not in it |
|---|---|
| users and passwords, services, schedule (`/etc`) | logs, `/tmp`, what is built into the firmware |
| everything in the home folders (`/home`): files, screenshots, app state and settings | caches: what an app can download again (map tiles) |
| the apps themselves (`/usr`), so restoring works without internet | folders attached with `mount` |
| system settings with WiFi passwords | music, video and the rest of the card's root, `/flash/lua`, the backups themselves |

If you need something that is not included, add it with `-i`.

## Commands

| Command | Description |
|---|---|
| `backup [FILE]` | make a backup. Without FILE: `/sd/backup/nilka-NAME-DATE-TIME.zip`, without a card `/flash/backup` |
| `backup -i PATH` | add a file or folder (from `/sd` or `/flash`); can be repeated |
| `backup -x PATTERN` | skip by pattern: `-x '*.gif'`, `-x /home/nilka/video`; can be repeated |
| `backup -k N` | afterwards keep the N newest backups and delete the older ones |
| `backup -n`, `-v`, `-q` | only show / name every file / stay silent if all is well |
| `backup -l` | list of backups |
| `restore FILE` | bring everything back; asks for confirmation. FILE without a path is also looked up in the backup folder |
| `restore FILE PATH...` | bring back only these files or folders; the rest is untouched |
| `restore -l FILE [PATH...]` | what is inside |
| `restore -y`, `-r`, `-n` | don't ask / restart at the end / only show |

A backup every night, keeping the last seven, is one line in the [schedule](system.md#schedule-cron): `0 3 * * * backup -q -k 7`.

## How restoring works

`restore FILE` **replaces, it does not merge**: first the whole archive is checked, then the device is [reset](system.md#reset), and only then the
files and settings come back. Everything that appeared after the backup is lost. A damaged archive is refused before the reset. To get back one file deleted by
accident no reset is needed, just name it: `restore FILE /home/nilka/notes.txt`.

## Moving to another device

A Knob backup can be restored on a Lilka and the other way round: users, files, apps, the theme and WiFi networks move over. The device keeps its own network
name, SSH keys and paired extension module, and on a different board also the brightness and screen rotation.

1. Copy the archive to the other device: as root, `scp nilka-….zip root@ADDRESS:/sd/backup/`, or just move the card.
2. `restore -r FILE`.
3. Choose the pins again in the apps that use them: the Knob has no pin `P3` like the Lilka.

`$?`: 0 is done, 1 is an error, cancelled or some files skipped, 2 is wrong arguments.
