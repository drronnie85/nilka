# trap

Дія при виході чи ^C

```
trap 'CMD' EXIT|INT
trap - EXIT|INT
trap
```

`EXIT` — вихід зі скрипта або сеансу, `INT` — ^C (потім ще й EXIT). `-` — скасувати, без аргументів — перелік.

## Приклади

```
trap 'rm -f /tmp/x' EXIT
```

Див. також: [set](set.md).
