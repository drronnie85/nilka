# nc

A plain TCP connection

```
nc [-w SEC] HOST PORT
nc -l PORT
```

Lines from the terminal go to the connection, what comes back goes to the screen; ^C or ^D ends. In a pipeline it sends stdin and prints the reply.

- `-l` — wait for one incoming connection
- `-w SEC` — in a pipeline: quit after this many seconds of silence; 2 by default

## Examples

```
echo QUIT | nc host 21
```

See also: [curl](curl.md).
