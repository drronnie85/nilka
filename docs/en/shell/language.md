# Language and scripts

[Command line](README.md) · [Українською](../../shell/language.md)

The shell understands the usual `sh` syntax: the same things can be typed by hand or put in a file. For example, save this as `~/bin/photos.sh` and
run it with the command `photos`:

```sh
#!/bin/sh
# how many pictures are in each folder
for d in /sd/photos/*; do
    n=$(find "$d" -iname '*.jpg' | wc -l)
    [ $n -gt 0 ] && echo "$d: $n"
done
```

## Joining commands

| Written | What it does |
|---|---|
| `a \| b \| c` | the output of `a` goes to the input of `b` (stages run one after another, the data between them is in memory, up to 4 MB) |
| `a; b` | one after another |
| `a && b`, `a \|\| b` | `b` only if `a` succeeded / failed |
| `! a` | the opposite: success if `a` failed |
| `a &` | in the background: in a terminal, a job that prints to the terminal (`[1] PID`, and `[1] Done` at the end); in a script, in cron or inside a line (`a & b`), a separate task that prints to `dmesg` |
| `> F`, `>> F`, `< F` | stdout to a file / append / stdin from a file |
| `2> F`, `2>> F`, `2>&1` | errors to a file / append / to the same place as stdout |
| `/dev/null` | an empty file that swallows what is written: `cmd 2>/dev/null` |
| `$?` | exit code of the last command (0 success, 1 error, 127 no such command); `exit N` |
| `$!` | PID of the last command started with `&` |
| `# ...` | comment to the end of the line |

Errors go to the terminal past the pipeline (like stderr). A Lua script in a pipeline reads its input with `io.read`.

## Conditions, loops, variables

As in sh (POSIX), both in the terminal and in scripts. While a construct is unfinished (`if` without `fi`, open quotes, a here-doc,
`|` / `&&` at the end of the line), more lines are collected with the prompt `> `; ^C drops them.

| Written | What it does |
|---|---|
| `if CMD; then ...; elif CMD; then ...; else ...; fi` | the condition is an exit code (`[ ... ]`, `grep -q` and so on) |
| `for X in A B *.txt; do ...; done` | without `in`, over `$@` |
| `while CMD; do ...; done`, `until CMD; do ...; done` | `break [N]`, `continue [N]`; ^C interrupts |
| `case $X in a\|b) ...;; *.lua) ...;; *) ...;; esac` | patterns as in file masks |
| `f() { ...; }`, `function f { ...; }` | functions: `$1..$9 $# $@`, `return N`, `local X[=...]` lasts until the end of the function, then the previous value returns |
| `{ a; b; }` | a group: `{ a; b; } \| wc -l`, `> file` |
| `( a; b )` | a subshell: `cd`, variables and `exit` stay inside; `( ... ) \| cmd`, `cmd \| ( ... )` |
| `... done < F`, `... done \| cmd`, `cmd \| while read L; do ...; done` | redirections and pipelines for loops, if, groups; `read` reads line by line |
| `$(cmd)`, `` `cmd` `` | substitutes the output (without the final line breaks), also a subshell; after `X=$(cmd)`, `$?` is the exit code of `cmd` |
| `$((1 + x * 2))` | integer arithmetic: `+ - * / % **`, `<< >> & \| ~`, comparisons, `&& \|\| !`, `?:`, `x=...`, `x+=2`, `x++`, `--x` |
| `${X:-def}`, `${X:=def}`, `${X:+alt}`, `${#X}` | default value / assign it / alternative / length |
| `* ? [a-z] [!x]` | file name masks (outside quotes); without a match the text stays as it is; `.files` only with `.` in the mask |
| `cmd <<EOF` ... `EOF` | here-doc (with substitutions; `<<'EOF'` without them, `<<-EOF` strips tabs) |
| `shift [N]`, `$#`, `"$@"`, `set -- A B` | parameters of a script / function; `"$@"` keeps each as a separate word |
| `~`, `~/x`, `~bob` | home folder (`$HOME`) / that of user bob |
| `$RANDOM` | random 0..32767 |
| `set -e` / `-x` / `-u` (`+e` turns it off, `set -o` shows the state) | leave the script at the first failed command (except conditions of `if`/`while` and the left side of `&&`/`\|\|`) / print commands (`+ cmd args` to stderr) / an unset variable is an error |
| `trap 'CMD' EXIT`, `trap 'CMD' INT`, `trap - EXIT` | run when the script (or the session) exits / on ^C (then EXIT); `trap` lists them |
| `expr 3 + 4 \* 2`, `expr length S`, `expr substr S P N`, `expr index S C` | arithmetic and comparison (`= != < <= > >=`, `& \|`, parentheses as separate words); a result of 0 or empty gives `$?` 1 |
| `type NAME`, `command -v NAME`, `which NAME`, `command NAME ...` | what it is (alias, function, built-in, a file in PATH) / its path / where the command's file is in PATH / run it without aliases and functions |

In `"..."` a backslash is removed only before `$`, `` ` ``, `"`, `\`; in `'...'` everything is literal.

## Scripts

| Run | What happens |
|---|---|
| `sh FILE [ARG...]`, `./x.sh` | in a separate shell: its variables and `cd` stay inside |
| `source FILE`, `. FILE` | in the current one: the variables remain |
| `sh -c 'CMD'`, `exec CMD` | one line in a separate shell / run and exit |
| `lua FILE [ARG...]`, `./x.lua` | a Lua program |
| `lua`, `lua -e CODE` | try Lua line by line / one line |

A Lua program started from here does not reach the device's screen: its questions appear as text in the terminal, and graphics give an error.
To show it on the screen use `lua --screen FILE` (root only). How to write commands in Lua: [Console programs](../../lua/console.md).

## Variables and PATH

- `NAME=VALUE` (the value is not split into words: `X=$(ls)` keeps the line breaks), `NAME=VALUE cmd` for that command only, `export NAME=VALUE`, `unset NAME`, `env`; in a line `$NAME` / `${NAME}` (not in `'...'` and not after `\`).
  There are `HOME`, `PATH`, `USER`, `SHELL`, `PWD`. With `sh FILE` the script's variables stay inside, with `source` they come out.
- `PATH` = `/rom/bin:/usr/bin:$HOME/bin`: a command that is not a built-in is looked up there as `NAME`, `NAME.sh`,
  `NAME.lua`. `/usr/bin` holds the commands of packages (only root writes there), `/rom` the files built into the firmware (read-only):
  system Lua commands (`reset`, `pkg`, `service`, `wget`, `curl`, `ping`, `wifi`, `ext`, `top`, `less`, `md5sum`...;
  `help` shows the list) and libraries (`/rom/lua`: `getopt`, `termui`). Your own commands go to `~/bin`: it is last, so
  a system command can't be replaced (and someone else's file won't run as root under `sudo`); `sudo`/`su` set the target's PATH anew.
  `which NAME` tells where a command is. Tab completes them too.

## Conveniences

- `cd` without an argument goes home, `cd -` to the previous folder (`$OLDPWD`); `pushd DIR` / `popd` / `dirs [-c]` are a stack of folders.
- `alias ll='ls -l'`, `alias` lists them, `unalias NAME` / `-a`; `\ll` runs without the alias. Only the first word of a command is expanded.
- History in the line, as in bash: `!!` is the previous command, `!$` its last word, `!N` the Nth from `history`, `!-N` the Nth from the
  end, `!ech` the last one starting with `ech`; the expanded line is printed before it runs. Not in `'...'`.
- `PS1` is the prompt: `\u` user, `\h` name, `\w` folder (`~` is home), `\W` its last part, `\$` is `#` for root,
  `\n`, `\e` (ESC, for colours: `PS1='\e[32m\u\e[0m:\w\$ '`). The default is `\u@\h:\w\$ `.
- History (↑↓) is saved to a file, like `~/.bash_history`: `$HISTFILE`, by default `$HOME/.sh_history`
  (`HISTFILE=` in `/etc/profile` or `~/.profile` turns saving off). The last 64 commands are loaded at login; a file
  longer than 600 lines is cut to 300. A line that starts with a space is not written to the file; neither is the `lua` REPL.
  `history [N]` is a numbered list, `history -c` clears it.
- At login (SSH, telnet, USB) `/etc/profile`, `$HOME/.profile` and `$HOME/.shrc` are run (like `source`): for aliases, `PS1`,
  `export PATH=...`, `cd /sd`.

## Jobs

A long command can go to the background while you carry on.

| Action | What it does |
|---|---|
| ^Z | stop the foreground command (`[1]+ Stopped`) and return the prompt; Lua scripts and commands with loops really stand still |
| `fg [%N]` | continue a job in the foreground (the last one without a number) |
| `bg [%N]` | continue a stopped one in the background (it prints to the terminal) |
| `jobs` | jobs of this terminal (`[1]+ Stopped ...`), then background ones from elsewhere (`&` in scripts, `nohup`, cron) |
| `wait [PID...]` | wait for the background commands started with `&` in this line or script; `wait PID` waits for that one only and puts its exit code in `$?` |
| `kill PID` | interrupt a job (the PID is from `[1] PID` or `ps`), a stopped one too |
| `nohup CMD [ARGS]` | in the background, independent of the session (prints to `dmesg`) |

Every terminal command is a separate task; when the session closes, its jobs are interrupted (like SIGHUP), `nohup` ones are not.
A stopped job keeps its own copy of the shell: `cd` and variables in it don't affect the terminal.

### Not depending on the connection: screen

If SSH drops, the commands in it stop. `screen` keeps a shell on the device: disconnect and it goes on working, connect again and
everything is in place.

| Command | Description |
|---|---|
| `screen [-S NAME] [CMD...]` | a shell (or a command) that doesn't depend on the connection: **Ctrl-A d** detaches and it goes on by itself (the same if ssh / telnet drops); Ctrl-A k ends it, Ctrl-A a sends Ctrl-A itself |
| `screen -ls`, `screen -r [ID\|NAME]`, `screen -d -r ID` | list / attach (shows the last 16 KB of output) / take it from another session; `-d ID` detach, `-k ID` end, `-d -m CMD` start already detached. Up to 4 per device; other users see only their own, root sees all |

### Sessions

Up to three SSH sessions at a time, as many telnet ones, and one over USB. The device learns the window size by itself (`$COLUMNS`, `$LINES`).
`who` shows open sessions, `wall TEXT` (or `echo TEXT | wall`) sends a message to all of them.
