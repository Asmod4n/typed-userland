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
- One tag for each output format and version of it, and in it the array of `cbor::schema` with no names. `kinds.inc` has the names, and EDN shows them.
- One program, `typed-userland`, holds all tools. Links give it their names, and `typed-userland ls` turns the switch on for one command.

## What lightning-cbor does here

All reading and writing of CBOR, EDN and JSON comes from lightning-cbor, branch `dev`. The last check ran with commit 0f0996a. Nothing in that repository was changed.

`cbor::data_item` holds an item of any kind, also a key. No code here names `cbor::detail`.

## `where` is the one filter

The owner decided on 2026-12-31: `grep` is not touched, also not with the switch. `where` does all of it: a text, a pattern, a network of
addresses, a range of the clock and a day of the calendar.

The language of `where` is SQL, and SQLite reads it (decided by the owner on 2026-12-31): `where "size > 1000000 and name like '%.log'"`.
No grammar of our own is built. A value can stand in EDN everywhere (asked for by the owner on 2026-12-31): `where` steps
over the SQL, the library reads the value, and SQLite gets a parameter in its place. Nothing is stored in SQLite, and the kinds of CBOR decide a comparison, because SQLite has only five.

## Open

- No typed tool for `apt` and `dpkg`, because nobody puts them into a pipe, and none that reads CSV or INI, because other programs do
  that. None for the messages of a compiler: GCC writes them as SARIF itself (`-fdiagnostics-format=sarif-stderr`). None for `blkid` and `fdisk -l`: `lsblk`
  has the partitions with `fstype`, `uuid`, `label`, `parttype`, `start` and `size`, and `sfdisk --json` has the table itself. The owner decided this.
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

## The Tab key gives everything that is legal here

Asked for by the owner on 2026-12-31: where the start of the line chooses CBOR or EDN, Tab gives all that can stand at this place, from the next command
on. Built for zsh and fish, which the owner chose first. bash waits.

- `src/completion.cpp` reads the line and follows it from stage to stage. The formats give the names, the types and the words of the fields while the
  program is compiled, so no second list of them exists.
- The shell says which names are links to this program, because only it knows aliases, functions and builtins.
- `tuql` has no `true` and `false` for a value of the shell, so Tab offers 1 and 0 there. `where` has them.
- Open: the fields behind a `tuql` with a `select`, the fields of foreign tools (they need a struct each), and `join`.
- bash 5.2, tried in a terminal on 2026-12-31: a completion gets the command behind the pipe only (`COMP_LINE` is `where s`), also with `complete -C`.
  A `bind -x` in front of `complete` on the Tab key saves `READLINE_LINE` first, and the completion of files works as before.
- 26 images of distributions were read, without running them: 23 have bash for root, alpine and chimera have `sh`, and for one (gentoo) nothing was found.
  Images are not installers: CachyOS gives a person fish, and Kali zsh.

## Every record goes through `cbor::schema`

Asked for by the owner on 2026-12-31: no call of `cbor::structs` is left, each struct is registered with its tag, and a
reader knows the place of each field instead of looking for it. As many fields as possible have a fixed size.

Built:

1. The wire of a record is the array of schema behind the tag of its format. The version of each format went up by one.
2. `src/format.cpp` is compiled once for each record. It has the check, a reader for each field, and the converter to EDN. In one large file, GCC did not
   put the small functions of the library into the large ones, and the check took up to ten times as long.
3. Numbers, times, addresses, words and optional values of these have a fixed size. `std::optional` has none in schema, so `fixed_optional` is a pair of
   a bool and the value. Texts with a fixed width were measured: more bytes, not faster, and a long name would be cut. So texts and lists stay dynamic.
4. A secret is a tag around a `std::optional`, and a hidden one is `TAG(null)`.
5. Fields that are known at the call only (`cut`, `tuql`, the outputs with `*`, a foreign log) go into `free_record`. The names stand once, before the
   first record of their shape.

Open:

1. `src/foreign.cpp` still calls `cbor::structs`: it is the one place that reads a map of any form, and schema reads only what it knows. The owner decides.
2. Decided by the owner on 2026-12-31: whatever is foreign gets a wrapper that makes CBOR of it, and each kind of output has a struct and a tag of
   its own. So `lsblk`, `findmnt`, `lscpu`, `journalctl`, `systemctl` and each output of `ip` get fixed fields in place of the `*` in `kinds.inc`.
3. `tuql` keeps the input as one block of bytes with the place of each record. Then `where` and `tuql` have to be faster than `grep`, `awk` and `rg`
   (asked for by the owner on 2026-12-31).

What the new form itself brings, tried on 2026-12-31, and not built:

- `sort` takes a file for a file, where its name is a field of a foreign record only, such as `ifname` of `ip`. The input cannot decide it, because the
  GNU tool must not wait. `sort size` waits for the first bytes where a file `size` exists.
- For the owner: an absent field fits neither a condition nor its opposite, and nothing says how many records that were.
- For the owner: a text that starts with `55799(` is taken as records without the switch, also where it is the name of a file in `ls | wc`.
- For the owner: the switch goes on into the programs that an original starts, such as the hooks of git.
- The words of `tuql` cannot name a place in a list, so the join of `ss` and `ps` needs a text of SQL: `"processes[0].id"`. No words group
  records either. Each of three tasks that compared one `tuql` with a line of the old tools on 2027-01-01 needed one of the two.
- `ss` gives the `send_queue` of a socket that listens as 0, because `/proc/net` says so. The original asks the kernel over netlink, and gives there
  how many connections may wait.
- `test/same.py` compares no `lsusb`, `lsmod`, `journalctl`, `systemctl`, `top` and `who`: the test system has nothing that they could show.
- A word that a field never has, as in `state EQ runing`, gives nothing and no error.
- A text behind CBOR in one pipe, as in `(ls; echo 12345)`, is read as numbers. Several writers on one pipe mix large records.

Known from the review of the code on 2026-12-31, and not built:

- A path such as `$.size` goes through the notation as text for each record: 190 ms for 20602 files, and 7 ms for `size`.
- One list of names under two numbers makes equal records different for `uniq`. These tools make it only when two texts have one hash.
- All names of fields together can take 256 MiB. A log with a new key in each line ends with an error there.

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
- `test/upstream.py` takes only ls, stat, du, wc and id from the suite of coreutils. Our digests, `date` and `env` with words start
  the original themselves, and a test of them tests the original. The filters take records and no lines. The suites of findutils
  and procps come next; they need `dejagnu`.
- lightning-cbor 10bb1b1 (branch `dev`, work goes on there) reads EDN faster: `where id EQ 5` on 300000 records (25 MB of EDN) takes
  204 ms and no more 327 ms, `sort size` 356 ms and no more 484 ms, with the same output. All tests are green with it, and no line of our
  source has to change. `cbor::structs::parse_edn` now reads EDN into a struct with no CBOR between them, which our tools do not use yet.
