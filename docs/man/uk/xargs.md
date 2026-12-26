# xargs

Слова зі stdin — аргументами команди

```
xargs [-n N] [COMMAND [ARG...]]
```

Без COMMAND — `echo`.

- `-n N` — не більше N слів на один запуск

## Приклади

```
find . -name '*.tmp' | xargs rm
```

Див. також: [find](find.md).
