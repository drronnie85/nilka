# wait

Wait for background commands

```
wait [PID...]
```

Waits for what was started with `&` in this line or script. `wait PID` waits only for that command; its code is in `$?`.

## Examples

```
ping -c 3 a.com & ping -c 3 b.com & wait
```

See also: [jobs](jobs.md).
