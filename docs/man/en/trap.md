# trap

An action on exit or ^C

```
trap 'CMD' EXIT|INT
trap - EXIT|INT
trap
```

`EXIT` is the end of a script or session, `INT` is ^C (then EXIT too). `-` cancels, without arguments it lists them.

## Examples

```
trap 'rm -f /tmp/x' EXIT
```

See also: [set](set.md).
