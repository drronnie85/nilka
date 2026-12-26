# curl

HTTP-запит

```
curl [-o FILE] [-X METHOD] [-d DATA|@-] [-i] [-f] URL
```

Відповідь — у stdout.

- `-o FILE` — у файл
- `-X METHOD` — `GET`, `POST`, `PUT`, `DELETE`…
- `-d DATA` — тіло запиту, метод стає `POST`; `@-` — зі stdin
- `-i` — спершу код відповіді
- `-f` — код від 400 — помилка: `$?` = 22

## Приклади

```
curl -d '{"on":true}' http://192.168.1.20/api
```

Див. також: [wget](wget.md).
