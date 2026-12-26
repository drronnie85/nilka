# prefs

Налаштування ОС в NVS

```
prefs [list [NS]]
prefs get NS KEY
prefs set NS KEY VALUE
prefs rm NS [KEY]
prefs reset [--keep-wifi]
```

Те, що змінюють Параметри: пари «простір / ключ» в окремій пам'яті чипа. Зазвичай руками їх не чіпають.

- `list` — усі або простору NS; паролі сховано
- `get`, `set`, `rm` — прочитати / записати / видалити; `get` показує й паролі
- `reset` — повне скидання пристрою, як `reset -y`

Див. також: [reset](reset.md).
