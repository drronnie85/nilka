# timedatectl

Time and time zone

```
timedatectl [status]
timedatectl list-timezones
timedatectl set-timezone ZONE
```

Without arguments: time, UTC, zone and whether it is synchronized.

ZONE is a name from `list-timezones`, IANA (`Europe/Kyiv`, any case) or a POSIX TZ. From the screen: Settings → Device → Date and time.

See also: [date](date.md), [ntpdate](ntpdate.md).
