# The plan

Rewrite the command line tools that a person needs all the time, so that they pass typed data and not text.

- Tool to tool: CBOR, as a sequence of items (RFC 8742). The first item has tag 55799, so that the next tool sees that
  CBOR comes. With no item, a tool sends `55799(undefined)`.
- Tool to person, on a terminal and in a file: EDN, the diagnostic notation of CBOR.
- Person to tool: CBOR, EDN and JSON.
- Without the switch `TYPED_PIPE=cbor` and without the tag, each tool does what it always did: the original from
  `/usr/bin` runs. Scripts keep working.
- EDN starts with the same tag as text, `55799(`.
- `grep` stays as it is, and no tool has a regular expression: `where` compares values. `like` of SQL is the one
  pattern (asked for by the owner on 2026-12-31). For an address it is a network.
- A URL is shown as it is.
- No module for a shell: `values` gives what every shell understands.
- There is no negotiation of formats. Only the first tool of a pipe needs the switch.
- A source gives every record and every field that is cheap to get. The receiver chooses, with `where`, `show` and `cut`.
- A key and a value can be everything that CBOR has. Of a key that stands twice, the first counts.
- One tag for each output format and version of it, and in it a map with the names of the fields. No schema goes over the wire. A
  record of `cbor::schema`, with no names, was talked about and is a possible version 2: it is smaller, but `where` and `show`
  need the names.
- One program, `typed-userland`, holds all tools. Links give it their names, and `typed-userland ls` turns the switch on for one command.

## What lightning-cbor does here

All reading and writing of CBOR, EDN and JSON comes from lightning-cbor, branch `dev`. The last check ran with commit 5653011. Nothing in that repository was changed.

`cbor::data_item` holds an item of any kind, also a key. No code here names `cbor::detail`.

## `where` is the one filter

The owner decided on 2026-12-31: `grep` is not touched, also not with the switch. `where` does all of it: a text, a pattern, a network of
addresses, a range of the clock and a day of the calendar.

The language of `where` is SQL, and SQLite reads it (decided by the owner on 2026-12-31): `where "size > 1000000 and name like '%.log'"`.
No grammar of our own is built. A value can stand in EDN everywhere (asked for by the owner on 2026-12-31): `where` steps
over the SQL, the library reads the value, and SQLite gets a parameter in its place. Nothing is stored in SQLite, and the kinds of CBOR decide a comparison, because SQLite has only five.

## Open

- Asked for by the owner on 2026-12-31: a source finds out by itself that a typed tool reads it, also in `<( )`, and with no service beside
  the shell. A trial asked `/proc` which process has the other end of the pipe: right in every one of 720 runs with bash, zsh and dash,
  1.0 to 1.9 ms more for each source. ksh makes its `|` of a pair of sockets, which this does not find. A `TYPED_PIPE=cbor` before one
  command does not reach a source in `<( )`. The review found wrong answers: bash passes the pipe of one `<( )` on to the next one, and in
  `ps | { ls; cat; }` the reader changes. A program that wants text would get CBOR. Not built; the owner decides.
- Asked for by the owner on 2026-12-31: for a join, an argument of the tool for `select` starts a source itself, with the named tag `run` in EDN,
  such as `p=run'ps'`. The command in it can have arguments. As everywhere, a tool gives all that is fast and safe by itself, and an argument asks for
  more, such as `run'ps --secrets'`. The owner writes
  `"p=run(ps)"`; every shell but fish needs the quotes, and fish runs the command itself without them. `run` starts this program itself, with no shell and only
  its typed tools, never one in a `run`, and each table once. An option that the original takes over is an error: `git log --output=FILE`
  writes a file. `run` comes from the arguments only, never from a record or from the SQL. A source that fails makes the whole call fail.
  A sort or a join holds its rows in memory with a limit and writes no file. How an argument with a blank goes in is open.

- Asked for by the owner on 2026-12-31: a tool for `select`, which chooses the fields at the start of a pipe, beside `where` and `show`. It only
  reads. There is no file of settings. `select` is a word of bash itself, and `query` is a command
  of Nushell 0.118, so the owner chose `tuql` (Typed Userland Query Language). `where` is a word of zsh and tcsh too: `ps | where ...` does not reach this program there. The first version needs no `order by`, because `sort` does it: a sort in SQLite compares after the record is gone,
  and it can write files.

- Asked for by the owner on 2026-12-31: a filter that passes the lines of a text that fit, and then takes typed values out of
  them. The filter knows networks, a range of the clock (06:00 to 16:00), and one day with a range (the 17th of a month, 05:00 to
  05:15). `like`, `ip()`, `clock()` and `day()` are there and work on every field that is a text. A plain text goes
  into `where` with `<`. A typed `cat` was there, and the owner took it out on 2026-12-31: `cat` is for plain text only.
- The numbers of the formats (100000 to 109999) and of a secret (1397048146) are numbers for the trial. They are not registered at
  IANA yet.
- A short name for the program is open.
- An option that only the original knows, such as `ls -l` or `ps aux`, gives text, also with the switch.
- An exported switch breaks scripts that read the text of a plain `ls`. Set it before one command only.
- `time` is not there: in a shell it is a word of the shell.
- `systemctl` was not tested, because the test system runs no systemd.
- The names `TYPED_PIPE`, `TYPED_TERM`, `TYPED_FILE` and `--secrets` are working names.
- An idea: `where temperature as fahrenheit gt 70`, a field in another unit. Tag 44252 of IANA is a value with a unit.
- An idea: `values` could be an option of `show`.
- There is no license file yet.
