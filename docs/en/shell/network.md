# Network

[Command line](README.md) · [Українською](../../shell/network.md)

| I want to… | With |
|---|---|
| control the device from a computer | [SSH](#ssh) |
| copy files | [SSH](#ssh): `scp`, SFTP; or [FTP](#ftp) |
| update the firmware over WiFi | [Web](#web) |
| download a file to the device | `wget URL` |
| share a folder on the network | `httpd DIR` |

Servers are switched on in Settings → Apps → Servers or with `sudo service ftp start`. Only SSH runs by default.

## WiFi

| Command | Description |
|---|---|
| `wifi`, `wifi on\|off`, `wifi scan` | state / switch on, off / networks nearby |
| `wifi connect SSID [PASS]` | connect; the password is remembered, so it is not needed next time |
| `wifi disconnect`, `wifi forget SSID` | disconnect / forget |
| `wifi txpower [DBM\|default]` | transmitter power, 2 to 19.5 dBm |
| `wifi setup [on\|off]`, `wifi setup password [PASS]` | the device's [own network](../../hardware.md#перше-підключення-до-wifi) for setting it up from a phone |
| `wifi fallback on\|off` | start it by itself when no known network is around (by default only on boards without a screen) |
| `ifconfig` | addresses in short |
| `hostname [NAME]` | device name (mDNS, DHCP) |
| `ip [addr\|link\|route]` | addresses, interfaces, routes (like iproute2) |
| `iwlist [wlan0] scan` | networks nearby: ESSID, channel, quality, encryption |

While the setup network is running, the web server is silent: there is only one port 80.

The device name is `nilka-xxxxxx` by default (each device has its own); change it in Settings → Device → Name. Computers see it as `NAME.local`.

## SSH

```
ssh nilka@192.168.1.50                     # shell
ssh nilka@192.168.1.50 'df -h; ps'         # a command; $? is its exit code
ssh nilka@192.168.1.50 'cat > /tmp/a.txt' < a.txt
scp -r ./photos nilka@192.168.1.50:/sd/    # files and folders, both ways
sftp nilka@192.168.1.50                    # the same interactively: ls, get, put, rm, mkdir, rename
```

All traffic is encrypted. Up to three sessions at a time.

### Logging in with a key, without a password

No key yet? Create one on the computer: `ssh-keygen -t ed25519`. Then hand it to the device once (it asks for the password).

Linux, macOS, Git Bash:

```
ssh-copy-id nilka@192.168.1.50
```

Windows PowerShell:

```powershell
type $env:USERPROFILE\.ssh\id_ed25519.pub | ssh nilka@192.168.1.50 "mkdir -p ~/.ssh; cat >> ~/.ssh/authorized_keys"
```

The keys are on the device in `~/.ssh/authorized_keys`, one per line; delete a line to take the access away.

### Details

- SFTP (version 3): `scp`, `sftp`, WinSCP, psftp, FileZilla. The old `scp -O` works too. Files are accessed with the rights of the logged-in user;
  the file system has no file modes or owners, so `chmod`/`chown` change nothing (and give no error).
- Login keys are `ssh-ed25519` and `ecdsa-sha2-nistp256` (not RSA). Lines with options (`command=...`, `from=...`) don't work: such a key is refused.
- The device's own keys are created at first start and kept in the settings (prefs `ssh`, only root can read them); the fingerprints are
  in the log: `dmesg | grep ssh`. After `reset` they are new (the client will warn you: `ssh-keygen -R HOST`).
- A command without a terminal receives all of its stdin at once (up to 4 MB); for interactive programs use `ssh -t HOST lc`.
- Not available: port forwarding (`-L`/`-R`), agent, X11, several sessions in one connection (ControlMaster).
- To switch it off: `sudo service ssh stop`.

## FTP

For old programs; the password and files travel unencrypted, so SFTP is better. Off by default, port 21, passive mode only, one client at a time.
Log in as a user of the device, with that user's rights.

## Web

Off by default. The device's address in a browser opens a page with information and firmware update: choose `.pio/build/knob/firmware.bin`,
press Upload, wait for the restart. Log in as a user of the device; only `root` can update.

| Address | What |
|---|---|
| `/` | the page |
| `/info` | information as JSON |
| `/screenshot.png` | screenshot: for the user on the screen or an administrator |
| `/update` (POST) | firmware: `curl -u root:PASSWORD --data-binary @firmware.bin http://ADDRESS/update` |

## Commands

| Command | Description |
|---|---|
| `wget [-q] [-O FILE\|-] URL...` | download to a file (by default the name from the URL in the current folder), `-O -` to stdout; messages go to stderr; an error or a code >= 400 gives `$?` = 1 |
| `curl [-o FILE] [-X METHOD] [-d DATA\|@-] [-i] [-f] URL` | HTTP(S) request, the body goes to stdout; `-d @-` takes the body from stdin; `-i` prints the code and size; `-f` fails on a code >= 400 |
| `traceroute [-m HOPS] [-q N] [-w SEC] HOST` | the nodes on the way to HOST (ICMP) |
| `netstat [-a] [-l] [-n]` | the device's TCP connections; `-l` listening ports, `-a` everything |
| `httpd [-p PORT] [-q] [DIR]` | show a folder in a browser (port 8000, read-only) until ^C. No password: everyone on the network can see it |
| `ping [-c N] [-W SEC] HOST` | ICMP echo (`-c 0` runs until ^C) |
| `nslookup HOST...`, `host HOST...` | IPv4 address by name |
| `nc [-w SEC] HOST PORT`, `nc -l PORT` | TCP: lines from the terminal go to the socket, what arrives goes to the screen (^C / ^D ends); from stdin, send it and print the reply (`echo QUIT \| nc host 21`) |

### MQTT

| Command | Description |
|---|---|
| `mosquitto_pub [-h HOST] [-p PORT] [-u U -P P] -t TOPIC -m MSG [-q QOS] [-r]` | MQTT: publish (`-s` from stdin, `-n` an empty message) |
| `mosquitto_sub [-h HOST] ... -t TOPIC... [-v] [-C N] [-W SEC]` | MQTT: subscribe and print (`-v` with the topic; ^C to quit) |
