# less

Page through text

```
less [FILE...]
```

- `Space`, `b` — a page forward / back
- `j`, `k`, `↑`, `↓` — a line
- `g`, `G` — start / end
- `/` — search (a Lua pattern; an invalid one is taken as text), `n` for next
- `q` — quit

In a pipeline it prints everything at once, like `cat`.

See also: [cat](cat.md), [tail](tail.md).
