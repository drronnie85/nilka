# pkg

Встановити, оновити, видалити пакети

```
pkg update
pkg search [WORD]
pkg install [-f] [--nodeps] [--root] NAME|FILE.zip...
pkg upgrade [--root] [NAME...]
pkg remove|purge [-f] NAME...
pkg autoremove
pkg list
pkg info NAME|FILE.zip
pkg files NAME
pkg owner PATH
pkg sources
pkg source add|rm URL
```

Встановлювати й видаляти може лише root.

- `update` — оновити перелік того, що є в каталогах
- `search` — шукати; `[i]` — встановлено, `[u]` — є новіша версія
- `install` — поставити або оновити разом із залежностями; з каталогу — з перевіркою sha256
- `upgrade` — оновити все або лише NAME
- `remove` — видалити, дані застосунку лишити
- `purge` — видалити разом з даними всіх користувачів
- `autoremove` — прибрати бібліотеки, які вже нікому не потрібні
- `list`, `info`, `files`, `owner` — встановлені / опис / файли пакета / чий це файл
- `sources`, `source add|rm` — каталоги; зберігаються в `/etc/pkg/sources.list`

## Параметри

- `-f` — `install`: ту саму чи старішу версію або без потрібного заліза; `remove`: навіть якщо пакет потрібен іншим
- `--nodeps` — без залежностей
- `--root` — погодитись на сервіси від root без питання

Перед встановленням `pkg` показує дозволи, які просить пакет, а при оновленні — лише нові. Окремо питає про сервіси від root: такий сервіс може все.

## Приклади

```
sudo pkg install lc
```

Див. також: [perm](perm.md), [service](service.md).
