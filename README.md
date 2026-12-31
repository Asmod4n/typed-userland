# typed-userland

One program that wraps the command line tools that a person or an agent needs all the time, such as `ls`, `ps`, `df`, `ss`,
`git log` and `sort`. The tools pass typed records through a pipe, not text: a size is a number, a time is a time, and a name with
a space or the end of a line in it is one value.

```
typed-userland ps | where resident gt 100000000 | sort -r resident | show id name user resident
typed-userland ss | where local_port eq 8080
typed-userland git log -n 20 | where author eq Ann | show authored subject
```

- Scripts keep working: without a switch, every tool runs the original from `/usr/bin`.
- Between tools goes CBOR (RFC 8949), as a sequence of items (RFC 8742). A person gets EDN, its diagnostic notation.
- Each format has a tag of its own, so the reader knows from the first bytes what comes.
- Passwords in arguments and in the environment do not come out by accident.

It is written in C++23 and uses [lightning-cbor](https://github.com/Asmod4n/lightning-cbor), branch `dev`. The state of the work is in
[HANDOVER.md](HANDOVER.md), and the decisions are in [PLAN.md](PLAN.md).

## The formats

CBOR goes from program to program. A person gets text.

| Output | Format |
|---|---|
| a terminal | EDN, the diagnostic notation of CBOR, one record in each line |
| a pipe | CBOR |
| a file | EDN |

The variables `TYPED_PIPE`, `TYPED_TERM` and `TYPED_FILE` change this: each holds `cbor` or `edn`, for the results and for the
errors. A terminal takes EDN only. One of them is enough to turn the typed work on. An error is a record with the keys
`error` and `tool`, and with `path` where a file has the fault.

The first command of a pipeline chooses the format. Every other tool reads the tag at the start of its input and gives the same format to the next
pipe, so only the first command needs the variable. A tool with a `TYPED_PIPE` of its own does what that says.

The tools read CBOR, EDN, and JSON as one array, as one object or as lines.

A tool writes tag 55799 (self-described CBOR) before its first record in a pipe, so the next tool knows what comes. With
no record it writes `55799(undefined)`, 4 bytes. EDN has the same tag as text: it starts with `55799(`. The tag can stand before each record that a tool reads.

## The format of a record

Every record that a tool makes stands behind a tag that names its format and the version of it: `100202({"name": ...})` is a
file, version 2. The number belongs to the format and not to the name of the tool, so `ls`, `stat` and `find` give the same one,
and another program can give it too. Where the fields change, that is a new version with the next number.

- As CBOR, a record is the array of `cbor::schema`: the values only, each at its place. Numbers, times, addresses and words such as
  the type of a file have a fixed size. Texts and lists have the size that they need. As EDN, a record has the names of its fields. Each tool reads both.
- `src/records.hpp` has every record as a struct, each with its tag. A program in C++ includes it and reads the output with
  `cbor::schema::decode`.
- `src/kinds.inc` lists each number with the names and the types of the fields. The compiler compares the two, so a record that
  changed with no new version does not compile.
- For `ip`, `lsblk`, `findmnt`, `lscpu`, `journalctl` and `systemctl`, the original chooses the fields, and the list has `*`.
- `cut` and `tuql` make records that only this call has. Those, the foreign ones and the ones with `*` stand behind tag 104301. The names of their
  fields stand once, in an item with tag 104701 before the first record of a shape, and each record has the number of its shape. A part of such a
  stream that was cut off by bytes has no names, and a tool refuses it.

## One program

`typed-userland` holds every tool. A link with the name of a tool runs it (`ls -> typed-userland`), and `typed-userland ls` runs it with the switch
on, for this command only. Without the switch, and with an input that has no tag 55799, the GNU tool works.

## The switch

`TYPED_PIPE=cbor` makes a source such as `ls` give records. Without it, the GNU tool from `/usr/bin` runs.

```
TYPED_PIPE=cbor ls | where size gt 1000 | sort -r size | show name size user
```

Only the source needs it. An option that only the GNU tool has, such as `ls -l`, runs the GNU tool, also with the switch.
With records on its input, such an option is an error: `ls | wc -l` would count bytes. `ls | wc` counts the records.
Set it before one command and do not export it: a script that reads the output of a plain `ls` needs the text. A filter such as `sort` looks for the tag at the start of its input. EDN with no tag and JSON are text, so `sort` needs the switch for them. `where` and `show` have no GNU tool, so they
read them always.

## The Tab key

In zsh and fish, Tab gives every word that is legal at this place, with what it means: the fields of the records that arrive there, the comparisons for the
type of the field, its values where there are only a few, and the clauses of `tuql`.

![Tab behind where gives the fields of a file with their types, and behind state eq the states of a process](docs/tab.gif)

- zsh: `eval "$(typed-userland completion zsh)"` in `.zshrc`, behind `compinit`. `where` is a builtin of zsh. To reach this one, write
  `alias where='typed-userland where'`.
- fish: `typed-userland completion fish | source` in `config.fish`.
- Nothing on the line is run and no file is opened. The line goes through a pipe, so it is not in the list of the processes.
- Wherever the program does not know the place, the shell completes as it did before: a pipeline with no switch, an option of the GNU tool, the output of
  `git`, `ip`, `lsblk` and every other foreign tool, and what stands behind a `tuql` with a `select`.
- Where no field starts with the letters that stand there, fish offers names of files, and zsh nothing. fish has no names of tools behind the pipe
  but its own.

## Secrets

`ps`, `env` and `printenv` do not give out a password by accident. The key says that its value is a secret, and the whole
value goes behind the tag 1397048146 as `null`. With the option `--secrets`, the value stands in the tag. An
argument with a secret in it is the array of its pieces: `['--password=', 1397048146(null)]`.

- `data/secrets.edn` says which key of which program has a secret. The build makes `secrets.cbor` of it, and `SECRETS_FILE`
  names the place where the tools look for it. With no list there is no output.
- For a key that is not in the list, its name decides, such as `--api-token`.
- A URL is shown as it is, also with a password in it: whoever writes one there does so on purpose.
- The number of the tag is not registered at IANA yet.

## The tools

- `ls [folder]`: every entry with every field, always. The receiver chooses. The fields are `name` (bytes), `type`,
  `hidden`, `permissions` (a number), `user`, `group`, `user_id`, `group_id`, `size`, `allocated`, `links`, `inode`,
  `device`, `modified`, `accessed`, `changed`, `created` and `target` (of a link).
- `tuql`: a whole `select` of SQL (Typed Userland Query Language), which SQLite reads. Each table is a tool, and `tuql` starts it itself:
  `tuql select name, resident from ps where user = root order by resident desc limit 5`.
  - Behind a pipe, leave `from` out: `ps | tuql select name, resident where user = root order by resident desc limit 5`, and
    `ps | tuql 'select user, count(*) as n group by user'`. The lines of a text come in with `<`. For a join, the input has the name `stdin`:
    `ps | tuql select stdin.name, target from stdin join lsof on stdin.id = lsof.process`. A statement that starts with `from`, `where`, `order` or
    `limit` gets a `select *` in front. In a `while read` loop, a `tuql` with no `from` reads the input of the loop, as every filter does.
  - A command with arguments stands as it is where there are no quotes: `tuql select author from git log -n 20`. In one text of SQL it is
    `run('git log -n 20')`. A name of a file with a blank in it stands in double
    quotes there: `run('ls "my files"')`. Without quotes around the statement, the ones of the shell are enough: `from ls "my files"`.
  - `join`, `group by`, `with` and the functions of SQLite work: `tuql 'select user, count(*) as n from ps group by user'`. `all` stands for `*`,
    which the shell takes. A path into a record stands in double quotes: `"processes[0].id"`.
  - A field that stands as it is keeps its type. What a function makes is a number, a text or bytes: `max(started)` is a text, and behind
    `union` that is so for each field. To compare it as a time, write `max(started) collate typed_time > '2026-12-31T06:00:00Z'`. SQLite has no `NaN`, so such
    a number is not there in the answer. A field with no value
    is not there. `order by` puts such records first.
  - Only what stands in the list of `src/source.cpp` can start: tools that read, with the options that are harmless. No shell reads the command. There is
    no other statement than `select`, no file, and no function that does more than compute. A value goes in with `.param set`, as in `where`, and it
    is never a command. A text in the place of a number is an error.
  - In a statement of words, the program puts each name in double quotes and the name of a parameter in the place of each value, and SQLite reads that. So a value is never a name
    or SQL, whatever the shell does with quotes, and a number is no field: write `order by size`, not `order by 2`.
  - Behind `limit`, `group by` and `select`, a word is one name, so `"$name"` brings no SQL in. Without the double quotes the shell makes several
    words of it: write them in a script.
  - `tuql` holds all records of its tables in memory, 256 MiB at most together. A join with `=` between two fields of one kind
    makes an index in memory at the second search. Every other join, such as one with `<`, compares each record with each one. There is
    no limit for the time. `git status` is not in the list, because it runs programs that the settings of a repository name.
- `df`: every mount, with `source`, `target`, `type`, `device`, `covered`, `size`, `used`, `available` (bytes), `used_percent`, `inodes`,
  `inodes_used`, `inodes_available` and `inodes_used_percent`.
- `ps`: every process, from `/proc`. `src/records.hpp` lists the fields: names and arguments, users and groups, times, memory,
  scheduling, page faults, and the bytes that it read and wrote. What the kernel shows to the owner only can be absent.
- `git log` and `git status`: every commit with `commit`, `tree`, `parents`, `author`, `author_email`, `authored`, `committer`,
  `committer_email`, `committed`, `refs`, `subject` and `body`; every changed file with `path`, `original_path`, `staged` and
  `unstaged`. Options that choose commits work, such as `-n 5`, `--since=` and `--author=`, and so does `-C folder`. With any
  other option or command, git works alone.
- `ss`: every socket of TCP and UDP, with `protocol`, `state`, `local`, `local_port`, `remote`, `remote_port`, `receive_queue`,
  `send_queue`, `user`, `user_id`, `inode` and `processes`. An address is one of RFC 9164. The processes of other users are there for root only.
- `free`, `uptime`, `date`: one record. Sizes are in bytes.
- `sha256sum`, `md5sum`, `sha1sum`, `sha224sum`, `sha384sum`, `sha512sum`, `b2sum`: `path`, `algorithm` and `digest` (bytes).
- `ip`, `lsblk`, `findmnt`, `lscpu`, `journalctl`, `systemctl list-units|list-unit-files|list-timers|list-sockets`: the original
  writes JSON, and each element of its list is a record with the names that it has there. `ip` does so only for a command
  that shows something. `journalctl` takes the options that choose lines, such as `-u`, `-n`, `-f` and `--since`. Its times are
  times, and `--secrets` shows what the arguments and the environment of a process hide. The text of a message stays as it is.
- An original that works for one of these tools writes its errors as text. Its exit code comes in an error record.
- `ps` has the threads in `thread_list`, each with `id`, `name`, `state` and `cpu_seconds`; `threads` is their number.
- `top`: the records of `ps` and `cpu_percent`, which is the part of one processor that the process took in one second. It ends
  after one round: `typed-userland top | sort -r cpu_percent | head -n 5 | show id name cpu_percent`.
- `lsof`: every open file of every process, with its working folder, its root folder and its executable. A file that is only mapped
  is not there.
- `lspci`, `lsusb`, `lsmod`: every device and every module of the kernel. The names of devices come from `pci.ids` and `usb.ids`, where
  the system has them. `-DSYSTEM_ROOT=/some/folder` lets them read a copy of `/sys`, `/proc/modules` and the two lists.
- `vmstat`: one record with what the system has done since its start.
- `where "condition"`: a condition of SQL, which SQLite reads. Nothing is stored: a record passes or not, one after the other.
  - `where "size > 1000000 and name like '%.log'"`, `where "date(modified) = '2026-12-17' and time(modified) between '05:00' and '05:15:00'"`,
    `where "remote like '192.0.2.0/24' or remote = '198.51.100.1'"`
  - A name is a field. A path and a word of SQL need double quotes: `"user.name" = 'ann'`, `"group" = 1`. A text needs single ones.
  - The kind that the field has in CBOR decides: `size > 'big'` is an error, and a time compares as a time. `like` is the one below.
    That holds where the field stands directly beside the comparison, and not for `(select size) > 'big'` or `collate`.
  - A value can stand in EDN, which names its kind: `ip = IP'192.0.2.5'`, `digest = h'ff01'`, `tags = [1, 2]`,
    `t > DT'2026-12-17T05:00:00Z'`. Another kind than the one of the field is an error. It belongs beside a field: a function of SQLite
    such as `date()` does not know it.
  - A secret that is not shown is NULL. An address of version 6 that stands for one of version 4
    fits `like '192.0.2.0/24'`, and it is not equal to the one of version 4.
  - Times are in UTC. `time()`, `date()` and every other function of SQLite work, and what they give is a value of SQLite: it has
    numbers and texts only, and there `size * 2 > 'big'` is false and no error. So is `size = name`, two fields of different kinds.
  - A field has one kind in the whole input. A list and a map have the order of their bytes.
  - A plain text goes in with `<`: `where "text like '%ERROR%'" <app.log | show number text`. Each line is a record with `number` and
    `text`. A line that is no UTF-8 is a byte string, and a line of more than 960 KiB is an error. A text that starts with `{`, with
    the number of a tag and its bracket such as `100202(`, or with one of the two in an array, is records in EDN or JSON and not lines.
    Only `where` does this.
  - Without any quotes, each word is an argument: `where resident gt 100000000 and user = root and name like py%`. `>` and `<` belong to
    the shell, so `gt`, `ge`, `lt`, `le`, `eq` and `ne` stand for them, and also `-gt` as in `test`. What stands behind a comparison is always a
    value. The list of `in` is `state in listen, established`. Brackets need the one text in quotes.
  - In a script, a value goes in as an argument and never into the text. As in the shell of SQLite, it gets a name first, and the SQL stands
    last, as one text: `where .param set :name "$name" .param set :min 5 "name = :name and size > :min"`. It is a text like `'...'`, and nobody
    reads it as SQL. The shell of SQLite would compute `1+1` there. In `like :name` a `%` stays a `%` of the pattern. Write the comparison behind a field
    from a variable yourself: `where "$field" eq "$value"`.
  - `ip(text)` is the first address in a text, `clock(text)` the time of the day of its first time, and `day(text)` the day, as the
    text writes them, with no change of the zone: `where "ip(text) like '192.0.2.0/24' and clock(text) between '06:00' and
    '16:00'" <app.log`. A time is one of RFC 3339, also with a blank in the place of the `T`. The forms of syslog and Apache are not known yet.
    Where no text has one, that is an error.
  - A condition can only read the fields of the records: no file, no other table, no change, no loading of code, no function that does
    more than compute, no recursion, and not more than 64 MiB of memory for SQLite.
- `where field eq|ne|lt|le|gt|ge|has value`: the value is read as the type of the field. For every other kind of field it
  is EDN, which names the type: `where ip eq "IP'192.0.2.1'"`. `eq` and `ne` take every kind.
- `where field like pattern`: a pattern as in SQL for a text and a byte string: `%` is any number of characters, `_` is one, and `\`
  takes the next one as it is. Upper and lower case differ. An address takes a network: `ss | where remote like 192.0.2.0/24`. A
  network of version 4 has the addresses `::ffff:192.0.2.1` too, which a socket of version 6 has for a partner of version 4.
- `sort [-r] field`: records without the field stand last. A list, a map and a tag have no order.
- `field` is a name, or a path into a record: `size`, `user.name`, `$["a b"]`, `ages[-1]`. No wildcards. An argument that
  is no path is a key in EDN: `7`, `"h'ff'"`, `'[1, 2]'`.
- `show [field...]`: a table of these fields. `show`: files as with `ls -l`. `show --all`: every field. `show --raw`: the diagnostic notation of CBOR. Only `show` and `values` make text.

- `values field...`: only the values, each with a zero byte at its end, for every shell and for `xargs -0`. Numbers, times,
  addresses and texts come as they are, and every other value in EDN.

```
typed-userland ls | values name size | while IFS= read -r -d '' name && IFS= read -r -d '' size; do echo "$size $name"; done
```

A key and a value can be every item that CBOR has, and so can each item of the stream.

Of a key that stands twice, every tool reads the first.

## Build

It needs GCC 16, CMake, Ninja, lightning-cbor, SQLite (`libsqlite3-dev`) and [simdutf](https://github.com/simdutf/simdutf), for example the package
`libsimdutf-dev`.

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++-16 \
      -DLIGHTNING_CBOR_DIR=../lightning-cbor
cmake --build build
ctest --test-dir build --output-on-failure
```
