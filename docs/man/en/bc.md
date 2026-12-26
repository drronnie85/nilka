# bc

Arbitrary-precision calculator

```
bc [-l] [-e EXPR] [FILE...]
```

- `-e EXPR` — evaluate the expression and exit
- `-l` — `scale=20` and the functions `s() c() a() l() e()`

`scale=N` is the number of digits after the point. There is no `if`, `while` or functions of your own.

## Examples

```
echo "2^200" | bc
bc -e 'scale=10; 1/3'
```

See also: [expr](expr.md).
