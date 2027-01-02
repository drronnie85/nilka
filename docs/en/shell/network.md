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
| [`wifi`](../../man/en/wifi.md) | wiFi networks |
| [`ifconfig`](../../man/en/ifconfig.md) | network state in short |
| [`hostname`](../../man/en/hostname.md) | the device's network name |
| [`ip`](../../man/en/ip.md) | addresses, interfaces, routes |
| [`iwlist`](../../man/en/iwlist.md) | details of the networks nearby |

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

### From nilka to another computer

The **SSH** app (Apps) lists the saved hosts: tap to connect; long tap or Menu to edit, delete or log in without a password.
The same with commands:

```
ssh pi@192.168.1.20                        # a terminal on a Raspberry Pi
ssh pi@192.168.1.20 uptime                 # one command
ssh-keygen                                 # your own key, once
ssh-copy-id pi@192.168.1.20                # no password from now on
scp -r pi@192.168.1.20:music /sd/          # fetch a directory
scp photo.jpg pi@192.168.1.20:             # send a file
sftp pi@192.168.1.20                       # browse: ls, cd, get, put
```

The hosts live in `~/.ssh/config`, as on a computer. `~.` after Enter breaks a stuck session. The host key and yours are ed25519, ecdsa or RSA; yours may have a passphrase (`ssh-keygen -p`).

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
| [`wget`](../../man/en/wget.md) | download a file |
| [`curl`](../../man/en/curl.md) | HTTP request |
| [`traceroute`](../../man/en/traceroute.md) | the hosts on the way to HOST |
| [`netstat`](../../man/en/netstat.md) | the device's TCP connections |
| [`httpd`](../../man/en/httpd.md) | share a folder with a browser |
| [`ping`](../../man/en/ping.md) | check whether a host answers |
| [`nslookup`](../../man/en/nslookup.md) | find an address by name |
| [`host`](../../man/en/host.md) | the same as `nslookup` |
| [`nc`](../../man/en/nc.md) | a plain TCP connection |

### MQTT

| Command | Description |
|---|---|
| [`mosquitto_pub`](../../man/en/mosquitto_pub.md) | publish an MQTT message |
| [`mosquitto_sub`](../../man/en/mosquitto_sub.md) | receive MQTT messages |
