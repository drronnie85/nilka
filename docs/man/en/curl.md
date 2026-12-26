# curl

HTTP request

```
curl [-o FILE] [-X METHOD] [-d DATA|@-] [-i] [-f] URL
```

The response goes to stdout.

- `-o FILE` — to a file
- `-X METHOD` — `GET`, `POST`, `PUT`, `DELETE`…
- `-d DATA` — request body, the method becomes `POST`; `@-` takes it from stdin
- `-i` — print the response code first
- `-f` — a code of 400 and above is an error: `$?` = 22

## Examples

```
curl -d '{"on":true}' http://192.168.1.20/api
```

See also: [wget](wget.md).
