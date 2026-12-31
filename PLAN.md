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
- `where` is a word of zsh, tcsh and Nushell too: `ps | where ...` does not reach this program there. `tuql` is free in every shell that was looked at.
  `query` was not, because Nushell 0.118 has it.
- A join of `tuql` with `<`, or between a text and an address or a time, has no index.
- `tuql` holds the whole input in memory (256 MiB). `where` does not, so it stays for long streams.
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

## Next: every record goes through `cbor::schema`

Asked for by the owner on 2026-12-31: no call of `cbor::structs` is left, each struct is registered with its tag, and a
reader knows the place of each field instead of looking for it.

Measured in a trial with one struct of 9 fields and 100000 records: writing 3.4 ms with structs and 1.8 ms with schema, reading all 5.4 and 1.3 ms, one
field 1.5 and 0.4 ms. The bytes are 12 % more. `tuql` takes 62 ms to load 100000 records today, most of it to find the kind of each
field of each record.

1. The wire of a record is the array of schema behind the tag of its format. It has no names of fields. `kinds.inc` has them, and `show`
   and the notation as text (EDN) put them back.
2. A table for each format, made while the program is compiled: the name of a field gives a function that reads it with
   `cbor::schema::at_path`. A tool looks the name up once and calls the function for each record. In the trial that takes 4 ns for each field.
3. 22 of the 26 structs are types of schema now. `process.arguments` and `variable.value` hold `undefined` for a secret, `socket.local` and
   `socket.remote` are `cbor::ip_address`, and `digest.digest` is any item. Schema takes none of the three. An address can be a variant of
   4 bytes behind tag 52 and 16 bytes behind tag 54. Schema will not get `undefined`: a secret is a tag around a `std::optional`, and
   a hidden one is `TAG(null)`. All decided by the owner. This item is built, on structs still.
   `thread` and `owner_of_a_socket` need a tag of their own.
4. The answer of `tuql`, `cut` and the like has fields that are known at the call only. By the owner: which fields go out is a tag too. The stream
   starts with one item behind a tag that names the fields and their types, and each row is its values only.
5. `tuql` keeps the input as one block of bytes with the place of each record, and reads a field where SQLite asks for it. The kind of a column
   comes from the format and not from the records.
6. Decided by the owner on 2026-12-31: whatever is foreign gets a wrapper that makes CBOR of it, and each kind of output has a struct and a tag of
   its own. So `lsblk`, `findmnt` and each output of `ip` (address, link, route, neighbour, rule and so on) get fixed fields in place of the
   `*` in `kinds.inc`. The same rule goes for `lscpu`, `journalctl` and `systemctl`, which have a `*` too. No `cbor::structs` stays for them. Where the
   kernel gives the data (`/proc/self/mountinfo`, `/sys/block`, netlink), the wrapper reads it there, as `lsmod` and `lspci` do.
   A log of somebody else in EDN or JSON has fields that nobody knew before. Its wrapper makes the form of 4 out of it: the names and the
   types in front, then the values.
7. The version of each format goes up by one, because the wire changes.

Found by a review of this plan on 2026-12-31, with a trial of its own:

- `at_path` of one field does not check the others, and with a changed table of places it read a field of the next record. So a reader takes the tag,
  runs the checked `cbor::schema::decode` once, takes its offset as the end, and calls `at_path` on exactly these bytes. For 100000 small records
  `decode` took 3.1 ms, and the walk to the end of any item took 13.6 ms.
- The notation as text loses the fixed widths, so schema refuses what a tool wrote as EDN itself. Each format needs a converter in both directions.
- One item in front with the names breaks with `cat` of two streams, `tail`, `tac`, `sort`, `shuf` and `>>`. Form to build instead: each row is
  `TAG([number of the shape, values])`, the number comes from the names and the types, and a writer gives the definition before the first row of a
  shape. A reader keeps all definitions, never counts them, and refuses a number that it does not know or that has two definitions. As EDN each row keeps
  its names. A `split` by bytes still loses the definition.
- `uniq` and `sort` compare the values behind the shape, a choice such as `text|bytes` is unwrapped first, and a secret stays hidden in `cut` and `tuql`.
- The list `data/secrets.edn` is read with structs too.

Order, with the tests green after each step:

1. One layer that all tools use to read a field, still on structs.
2. The types for schema with new tags, the tables of names, the converter for EDN. Readers take both forms.
3. The writers, one format after the other, with the tests that hold numbers of tags.
4. The shapes for `cut` and `tuql`.
5. The wrappers for foreign input, and the list of the secrets.
6. `tuql` with one block of bytes.
7. No structs.

## Put off: the control channel of a pipeline

Decided by the owner on 2026-12-31: the variable says which form a tool gives, and a tool does not have to know who reads on the right. So nothing needs
this channel now, and nothing of it is built. The plan stays here for the day when a tool has something to say to another one.

Asked for by the owner on 2026-12-31: the tools of one pipeline tell each other that they are there, on which descriptor, and who their parent is. A
message can say that it goes before others. It is a control channel and nothing else: no record goes through it, there is no
daemon, and nobody stands in the middle.

1. A small opener makes it before the shell starts, because ksh hides a descriptor of its own from its children, and `mktemp` can give a file on a disk:
   `memfd_create`, the seals `F_SEAL_SHRINK` and `F_SEAL_SEAL`, a variable with the number and the inode, then `exec` of the shell. Nobody stays behind.
   In a unit file, it stands in front of the command. Proposed, not decided: `typed-userland bash`, and `TYPED_CONTROL` as the name.
   A tool takes the descriptor only where all of it is right: a regular file with no name, this inode, these seals. Else it works as today, with no message
   and no error. Without this check, a tool appended its message to a file of the user, because another program had the number by then.
2. It is a file in memory that each tool only appends to, with `pwritev2` and `RWF_APPEND`: `O_APPEND` would stay
   on the descriptor of everybody. So every tool sees every message. In a socket, only one reader gets each
   message.
3. The message is a type of `cbor::schema` with a fixed size and a tag of its own: process, parent, process group, the pipe on the input, the pipe on
   the output, priority, time, kind of the message, and what the tool speaks: the forms that it takes, the form that it gives (CBOR, EDN, text) and the
   tag of the records that it gives. No argument and no path stands in it, because they can hold a secret.
4. Two tools are neighbours where the output of one is the pipe on the input of the other (the number of the pipe from `fstat`). So two pipelines
   at the same time stay apart. A message has the start time of its process (field 22 of
   `/proc/self/stat`), so an old number of a process or of a pipe is told from a new one. ksh93 makes sockets and no pipes, so a tool knows no neighbour there.
   From neighbour to neighbour, each tool sees the whole chain and what each part of it speaks. A foreign program, such as `cat`, sends nothing. So
   it is a gap in the chain, and nobody knows what stands behind it.
5. A reader takes all messages that are there, those with a higher priority first, and in the order of the file where the priority is the same.
6. What another program writes into it is input that nobody trusts. Each message takes 64 bytes or a multiple of it. Where one does not decode,
   the reader looks for the next tag byte by byte, because 3 foreign bytes moved all later messages. A message never makes a tool give
   out a secret, start a program or write to another place.
7. No tool waits for a message. In a trial, a tool wrote its message in 8 to 83 microseconds, and the neighbour was seen 0 to 1.4 ms after that. So a tool cannot
   choose its output format by it without a wait at each start.

8. Above 1 MiB, a tool punches holes (`FALLOC_FL_PUNCH_HOLE`) into the pages whose senders have all ended, and a reader starts at the first data
   (`SEEK_DATA`). The write ignores `SIGXFSZ`.

Trials: in bash, zsh, dash and fish, each of three tools sees the whole chain and what each part speaks. A `cat` between them is seen as a gap. Two pipelines at
the same time stay apart. A number that belongs to another file now is refused, and the file stays as it is. `sudo` closes the descriptor, so there is no
channel behind it. Not tried: a unit of systemd, the holes with several tools at the same time. Open: the two names, and more kinds of messages.
