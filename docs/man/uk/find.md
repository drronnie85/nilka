# find

Шукати файли

```
find [PATH...] [CONDITION...] [ACTION]
```

Без PATH — у поточній папці, без умов — усе.

## Умови

- `-name GLOB`, `-iname GLOB` — ім'я за маскою; `-iname` — без різниці між великими й малими літерами
- `-path GLOB` — увесь шлях за маскою
- `-type f|d` — файл або папка
- `-size [+-]N[kM]` — розмір: `+1M` — більший за 1 МБ
- `-empty` — порожні
- `-mindepth N`, `-maxdepth N` — глибина
- `!`, `-not` — навпаки

## Дії

- `-print` — надрукувати шлях (типово)
- `-exec CMD {} ;` — виконати CMD для кожного, `{}` — шлях
- `-delete` — видалити знайдене

## Приклади

```
find /sd -iname '*.jpg' -size +1M
find ~ -name '*.tmp' -delete
```

Див. також: [grep](grep.md), [xargs](xargs.md), [ls](ls.md).
