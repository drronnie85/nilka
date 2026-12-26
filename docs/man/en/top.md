# top

What loads the processor

```
top [-d SEC] [-n N] [-o FIELD] [-r]
```

Tasks with their load (one core = 100 %) and stacks: STACK is the size, USED the most used, SPARE what is left, STK is RAM or PSRAM.

- `-d SEC` — pause between updates; 2 by default
- `-n N` — number of updates
- `-o FIELD` — sort by: `cpu name pri core stack used spare`
- `-r` — reversed

Keys: `P` cpu, `M` used, `N` name, `S` spare, `<` `>` neighbouring column, `R` reversed, `q` quit.

See also: [ps](ps.md), [free](free.md).
