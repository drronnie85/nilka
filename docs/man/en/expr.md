# expr

Evaluate an expression

```
expr ARG...
```

Numbers and signs are separate words: `+ - * / %`, comparison `= != < <= > >=`, `& |`, brackets. `*`, `<`, `>`, `|`, `&` and brackets go in quotes or after `\`. If the result is 0 or empty, `$?` = 1.

- `length S` — length of the string
- `substr S P N` — N characters from the position P
- `index S C` — where S has the first character from C

## Examples

```
expr 3 + 4 \* 2
```

See also: [bc](bc.md), [test](test.md).
