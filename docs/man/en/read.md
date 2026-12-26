# read

Read a line into variables

```
read [-p PROMPT] [NAME...]
```

Reads a line from the terminal or stdin. With several variables, words go to them in turn and the last one gets the rest.

- `-p PROMPT` — print a question first

## Examples

```
read -p "Name: " N; echo "Hi, $N"
```

See also: [sh](sh.md).
