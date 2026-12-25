# Users and rights

[Command line](README.md) · [Українською](../../shell/users.md)

It works as in Linux. Everyone has a name, a password and a home folder that others can't see; only the administrator, **root**, changes the system.

| User | Who it is | At first |
|---|---|---|
| `root` | administrator, can do anything | password `nilka` |
| `nilka` | a regular user with the right to `sudo`; the screen works as this user | password `nilka` |
| `service` | a system user: services of packages run as it | no password, can't log in |

`nilka` can be deleted once there is another user (`userdel`); `root` and `service` can't.

**Change the passwords of `nilka` and `root` right away**, they are the same on all devices: `passwd`, then `sudo passwd root`.

## Acting as the administrator

If a command answers `permission denied`, it needs root. Put `sudo` in front of it and enter **your own** password (it won't be asked again for 5 minutes):

```
sudo pkg install lc
```

| Command | Description |
|---|---|
| `su [-] [USER] [-c CMD]` | become USER (root by default; with USER's password, root needs none); `-c` only one command; `exit` goes back |
| `sudo CMD...`, `sudo -u USER CMD`, `sudo -s`, `sudo -k` | a command as root (for members of the group `sudo` or those with a line in `/etc/sudoers`; the password is your own, remembered for 5 min in the session); `-s` a root shell until `exit`; `-k` forget the password |
| `whoami`, `id [-u\|-g\|-G] [-n] [USER]`, `groups [USER]` | who am I / uid, gid, groups |

The same on the screen: for a user with `sudo` system sections open at once, for others after root's password.

**sudo without a password** is a line in `/etc/sudoers` or in a separate file in `/etc/sudoers.d/` (like `visudo`, only with an editor or `echo`):

```
sudo sh -c 'echo "nilka ALL=(ALL) NOPASSWD: ALL" >> /etc/sudoers'
```

(`/etc/sudoers.d/` doesn't exist by default; create it with `sudo mkdir /etc/sudoers.d` if you want separate files.)

The first word is a name or `%group`; `NOPASSWD:` in the line means no password. A line without `NOPASSWD:` just gives the right to `sudo`
(with a password), like the group `sudo`. The other fields are not parsed: a line allows everything. `#` is a comment. To undo it, delete the line or the file.

## Managing users

From the screen: Settings → Device → Users.

| Command | Description |
|---|---|
| `passwd [USER]` | change a password: your own with the old one, someone else's as root |
| `useradd [-G GROUP,...] NAME`, `userdel NAME` | add (then set the password with `passwd NAME`) / delete |
| `usermod -aG GROUP,... USER`, `usermod -rG GROUP,... USER` | add to groups / remove from groups |
| `usermod -L USER`, `usermod -U USER` | disable (no login) / enable |

A new user: `sudo useradd bob`, `sudo passwd bob`, and if needed `sudo usermod -aG sudo bob`. The last enabled user and the one now on the screen
can't be disabled; the one on the screen can't be deleted either. The home folder of a deleted user stays. Some names are taken (`public`, `admin`, `bin`…).

**Autologin** is who appears on the screen after power-on (`nilka` by default). "Off" means a list of users and a password every time.

## Who can do what

| | regular user | root |
|---|---|---|
| their home folder, `/sd`, `/flash`, `/tmp`, `/home/public` | read and write | + |
| other home folders, backups, `/etc/shadow` | no | + |
| `/etc`, `/var`, `/usr` | read only | + |
| WiFi, time, services, packages, system settings, restart | no | + |
| stop a process | only their own | any |
| update the firmware over WiFi | no | + |

The system itself checks this, so it is the same from SSH, from Lua and from the screen. Files on `/sd` and `/flash` are shared: the card's file
system has no rights for separate files.

**As whom programs run:** those opened on the screen, as whoever is on it; from the command line, as whoever typed them; services by `user=` in the description (root by default; services of packages as `service`); the schedule as root.

**What is yours and what is shared:** the theme, wallpaper, language, volume, status bar, app data and desktop are separate for everyone. WiFi, brightness, time, the
device name and installed apps are shared. Apps with a service (GPS, Air alert) also have one set of settings and data for the whole device: the service works for everyone,
whoever is on the screen. Their settings are changed by a user with `sudo`; others need root's password.

## App permissions

Your app runs as you, but not everything you may do is allowed to it. A Lua program that isn't part of the system (a package or
a script) asks before it takes something sensitive:

| Permission | What it gives |
|---|---|
| `net` | network: sites, MQTT, connections |
| `files` | files outside its own folder: home, `/sd`, `/flash`, `/etc`, `/var` |
| `wifi` | scanning for WiFi networks |
| `mic` | microphone |
| `ble` | Bluetooth |
| `pins` | pins, ports, the extension module, USB keyboard |
| `shell` | shell commands |

An installed package can add its own permission too: `gps` is GPS coordinates (no program gets them without it). Remove the package and both the
permission and the answers to it are gone.

The window has Yes and No. With **Remember** ticked the answer stays for good, without it until the program closes. On the command line the question is the same,
as text. The screen, sound, its own data and a file you chose yourself in a file picker need no permission.

**To look and take back:** Settings → Apps → Permissions, or a long press on a program → Permissions, or `perm`:

| Command | Description |
|---|---|
| `perm` | all apps and answers |
| `perm APP` | what an app asks for and why; APP is a package name or a script path |
| `perm allow\|deny\|ask APP PERMISSION...` | allow / deny / ask again |
| `perm forget APP` | forget all the answers |
| `perm dev [DIR [off]]` | development folder: an edited script there does not ask again; `off` removes it, no DIR lists them |
| `lua --trust FILE` | run your own script without restrictions |

A permission taken back stops working at once, from the next use.

**Writing your own script** and uploading it often? Make a development folder (or in Files: long press on a folder → For development):

```
mkdir ~/work
perm dev ~/work
```

A script there asks only once: answer with Remember, and the answer survives your edits. It must be a folder inside your home (not the home itself,
`appdata` or `desktop`). It does not apply to services.

**Services, widgets and the schedule ask no one.** Without the permission you get a notification; give it in advance:

```
perm allow airalert net
```

**What no permission gives:** `sudo` and `su`, SSH keys (`~/.ssh`), `~/.config`, `~/bin`, `~/.profile`, data of other apps, writing programs
(`.lua`, `.sh`) outside its own folder. A file manager needs that, so there is full trust for it: `perm allow lc '*'`. An app asks for administrator
rights in a separate window, every time.

What is part of the system (`/rom`), programs run by root and commands you typed yourself work without restrictions. A changed script asks again; an upgraded package doesn't.
The answers are in `/etc/permissions/USER.conf`; removing the package and `reset` erase them. An app with a service has shared answers (`service.conf`): only a user with `sudo`
saves them for good, for others they last until the program closes.

A refusal doesn't stop the program: it works without that access. Without `files` it sees only `/rom`, `/usr`, `/tmp`, `/proc`, `/sys`, its own folder and what
you named when starting it (`lc /sd/music`).

## Login protection

- After 5 wrong passwords from one address it is blocked for 30 seconds, then every mistake doubles the time (up to 15 minutes).
- While the password is the default one, logging in to the command line reminds you of it.
- The USB console doesn't ask for a password: whoever holds the device has access.
- Firmware uploaded over the web isn't checked for a signature, so only root can do it.

## Details

- The files are as in Linux: `/etc/passwd`, `/etc/group`, `/etc/shadow` (SHA-256 with a salt). They don't exist until something is changed; `reset` returns the initial users.
- Personal settings are in `~/.config/nilka/*.conf`, the icon is `~/.face`, app data is in `~/appdata` (with a service, in `/var/lib/service/appdata`, open only to the app itself and root), shortcuts in `~/desktop`.
- If the user in `user=` doesn't exist, the service doesn't start (`service` shows `unknown user`); it never runs as root instead.
- Programs of root (the interface, services of root) keep app data in the folder of whoever is on the screen.
- On FAT `/etc./shadow.` is the same file as `/etc/shadow`; the check takes that into account.
- Web refuses a firmware update sent from another site (CSRF); FTP accepts data only from the address of whoever logged in.
